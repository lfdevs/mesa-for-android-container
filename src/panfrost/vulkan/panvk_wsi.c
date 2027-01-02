/*
 * Copyright © 2021 Collabora Ltd.
 * Copyright © 2025 Arm Ltd.
 *
 * Derived from tu_wsi.c:
 * Copyright © 2016 Red Hat
 * Copyright © 2015 Intel Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "panvk_wsi.h"
#include "panvk_instance.h"
#include "panvk_perf_knobs.h"
#include "panvk_physical_device.h"

#include <stdlib.h>
#include <string.h>

#include "util/u_debug.h"

#if defined(HAVE_PAN_KMOD_KBASE)
#include "lib/kmod/kbase_kmod.h"
#endif

#include "vk_util.h"
#include "wsi_common.h"

static VKAPI_PTR PFN_vkVoidFunction
panvk_wsi_proc_addr(VkPhysicalDevice physicalDevice, const char *pName)
{
   VK_FROM_HANDLE(panvk_physical_device, pdevice, physicalDevice);
   struct panvk_instance *instance = to_panvk_instance(pdevice->vk.instance);

   return vk_instance_get_proc_addr_unchecked(&instance->vk, pName);
}

static bool
panvk_can_present_on_device(VkPhysicalDevice pdevice, int fd)
{
   drmDevicePtr device;
   if (drmGetDevice2(fd, 0, &device) != 0)
      return false;
   /* Allow on-device presentation for all devices with bus type PLATFORM.
    * Other device types such as PCI or USB should use the PRIME blit path. */
   bool match = device->bustype == DRM_BUS_PLATFORM;

   drmFreeDevice(&device);

   return match;
}

#ifdef VK_USE_PLATFORM_ANDROID_KHR
#include <android/native_window.h>
#include <android/hardware_buffer.h>
#include "util/log.h"
#include "util/os_time.h"
#include "util/timespec.h"
#include "util/u_atomic.h"
#include "util/u_thread.h"
#include "wsi_common_private.h"
#include "wsi_common_queue.h"
#include "panvk_android.h"
#include "panvk_device.h"
#include "panvk_entrypoints.h"
#include "panvk_image.h"
#include "vk_object.h"
#include "vk_android.h"

struct panvk_android_swapchain_image {
   struct wsi_image base;
   AHardwareBuffer *ahb;
};

struct panvk_android_swapchain {
   struct wsi_swapchain base;
   ANativeWindow *window;
   uint32_t next_image;
   uint64_t completed_present_id;
   struct panvk_android_swapchain_image images[4];

   /* PANVK_ANDROID_PRESENT_THREAD: vkQueuePresentKHR queues the image and
    * returns.  The present thread waits for the image's present fence,
    * copies it to the window, posts it and gives it back to
    * vkAcquireNextImageKHR through acquire_queue.
    */
   bool has_present_thread;
   thrd_t present_thread;
   struct wsi_queue present_queue;
   struct wsi_queue acquire_queue;
   uint64_t present_ids[4];
   /* Guards completed_present_id while the present thread runs. */
   mtx_t present_mutex;
   struct u_cnd_monotonic present_cond;
};

static VkResult
panvk_wsi_android_get_support(VkIcdSurfaceBase *surface,
                              struct wsi_device *wsi_device,
                              uint32_t queueFamilyIndex,
                              VkBool32 *pSupported)
{
   *pSupported = VK_TRUE;
   return VK_SUCCESS;
}

static VkResult
panvk_wsi_android_get_capabilities2(VkIcdSurfaceBase *surface,
                                    struct wsi_device *wsi_device,
                                    const void *info_next,
                                    VkSurfaceCapabilities2KHR *pSurfaceCapabilities)
{
   VkIcdSurfaceAndroid *s = (VkIcdSurfaceAndroid *)surface;
   int w = s->window ? ANativeWindow_getWidth(s->window) : 64;
   int h = s->window ? ANativeWindow_getHeight(s->window) : 64;
   if (w <= 0) w = 64;
   if (h <= 0) h = 64;

   pSurfaceCapabilities->surfaceCapabilities = (VkSurfaceCapabilitiesKHR){
      .minImageCount = 2,
      .maxImageCount = 4,
      .currentExtent = {(uint32_t)w, (uint32_t)h},
      .minImageExtent = {1, 1},
      .maxImageExtent = {4096, 4096},
      .maxImageArrayLayers = 1,
      .supportedTransforms = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
      .currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
      .supportedCompositeAlpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR |
                                 VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
      .supportedUsageFlags = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                             VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                             VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                             VK_IMAGE_USAGE_SAMPLED_BIT,
   };

   const VkSurfacePresentModeKHR *mode =
      vk_find_struct_const(info_next, SURFACE_PRESENT_MODE_KHR);
   vk_foreach_struct(sType, ext, pSurfaceCapabilities->pNext) {
      if (sType == VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_COMPATIBILITY_KHR) {
         VkSurfacePresentModeCompatibilityKHR *compat = (void *)ext;
         const VkPresentModeKHR present_mode =
            mode ? mode->presentMode : VK_PRESENT_MODE_FIFO_KHR;
         VK_OUTARRAY_MAKE_TYPED(VkPresentModeKHR, out,
                                compat->pPresentModes,
                                &compat->presentModeCount);
         vk_outarray_append_typed(VkPresentModeKHR, &out, compatible_mode) {
            *compatible_mode = present_mode;
         }
      }
   }
   return VK_SUCCESS;
}

static VkResult
panvk_wsi_android_get_formats(VkIcdSurfaceBase *surface,
                              struct wsi_device *wsi_device,
                              uint32_t *pSurfaceFormatCount,
                              VkSurfaceFormatKHR *pSurfaceFormats)
{
   static const VkSurfaceFormatKHR formats[] = {
      { VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR },
      { VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR },
      { VK_FORMAT_R8G8B8A8_SRGB,  VK_COLOR_SPACE_SRGB_NONLINEAR_KHR },
   };
   VK_OUTARRAY_MAKE_TYPED(VkSurfaceFormatKHR, out, pSurfaceFormats, pSurfaceFormatCount);
   for (unsigned i = 0; i < ARRAY_SIZE(formats); i++) {
      vk_outarray_append_typed(VkSurfaceFormatKHR, &out, f) {
         *f = formats[i];
      }
   }
   return vk_outarray_status(&out);
}

static VkResult
panvk_wsi_android_get_formats2(VkIcdSurfaceBase *surface,
                               struct wsi_device *wsi_device,
                               const void *info_next,
                               uint32_t *pSurfaceFormatCount,
                               VkSurfaceFormat2KHR *pSurfaceFormats)
{
   static const VkSurfaceFormatKHR formats[] = {
      { VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR },
      { VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR },
      { VK_FORMAT_R8G8B8A8_SRGB,  VK_COLOR_SPACE_SRGB_NONLINEAR_KHR },
   };
   VK_OUTARRAY_MAKE_TYPED(VkSurfaceFormat2KHR, out, pSurfaceFormats, pSurfaceFormatCount);
   for (unsigned i = 0; i < ARRAY_SIZE(formats); i++) {
      vk_outarray_append_typed(VkSurfaceFormat2KHR, &out, f) {
         f->surfaceFormat = formats[i];
      }
   }
   return vk_outarray_status(&out);
}

static VkResult
panvk_wsi_android_get_present_modes(VkIcdSurfaceBase *surface,
                                    struct wsi_device *wsi_device,
                                    uint32_t *pPresentModeCount,
                                    VkPresentModeKHR *pPresentModes)
{
   static const VkPresentModeKHR modes[] = {
      VK_PRESENT_MODE_FIFO_KHR,
      VK_PRESENT_MODE_MAILBOX_KHR,
      VK_PRESENT_MODE_IMMEDIATE_KHR,
   };
   VK_OUTARRAY_MAKE_TYPED(VkPresentModeKHR, out, pPresentModes, pPresentModeCount);
   for (unsigned i = 0; i < ARRAY_SIZE(modes); i++) {
      vk_outarray_append_typed(VkPresentModeKHR, &out, m) {
         *m = modes[i];
      }
   }
   return vk_outarray_status(&out);
}

static VkResult
panvk_wsi_android_get_present_rectangles(VkIcdSurfaceBase *surface,
                                         struct wsi_device *wsi_device,
                                         uint32_t *pRectCount,
                                         VkRect2D *pRects)
{
   VkIcdSurfaceAndroid *s = (VkIcdSurfaceAndroid *)surface;
   int w = s->window ? ANativeWindow_getWidth(s->window) : 64;
   int h = s->window ? ANativeWindow_getHeight(s->window) : 64;
   if (w <= 0) w = 64;
   if (h <= 0) h = 64;

   VK_OUTARRAY_MAKE_TYPED(VkRect2D, out, pRects, pRectCount);
   vk_outarray_append_typed(VkRect2D, &out, r) {
      r->offset.x = 0;
      r->offset.y = 0;
      r->extent.width = (uint32_t)w;
      r->extent.height = (uint32_t)h;
   }
   return vk_outarray_status(&out);
}

static struct wsi_image *
panvk_android_swapchain_get_wsi_image(struct wsi_swapchain *swapchain,
                                     uint32_t image_index)
{
   struct panvk_android_swapchain *chain = (struct panvk_android_swapchain *)swapchain;
   return &chain->images[image_index].base;
}

static VkResult
panvk_android_swapchain_acquire_next_image(
   struct wsi_swapchain *swapchain,
   const VkAcquireNextImageInfoKHR *info,
   uint32_t *image_index)
{
   struct panvk_android_swapchain *chain = (struct panvk_android_swapchain *)swapchain;

   if (chain->has_present_thread) {
      /* Only images the present thread is done with come back. */
      VkResult result =
         wsi_queue_pull(&chain->acquire_queue, image_index, info->timeout);
      if (result == VK_TIMEOUT && info->timeout == 0)
         return VK_NOT_READY;
      return result;
   }

    uint32_t idx = chain->next_image;
    chain->next_image = (chain->next_image + 1) % chain->base.image_count;
    *image_index = idx;
    return VK_SUCCESS;
}

static VkResult
panvk_android_swapchain_release_images(struct wsi_swapchain *swapchain,
                                       uint32_t count,
                                       const uint32_t *indices)
{
   struct panvk_android_swapchain *chain =
      (struct panvk_android_swapchain *)swapchain;

   for (uint32_t i = 0; i < count; i++) {
      if (indices[i] >= swapchain->image_count)
         return VK_ERROR_OUT_OF_DATE_KHR;

      swapchain->get_wsi_image(swapchain, indices[i])->acquired = false;
      if (chain->has_present_thread)
         wsi_queue_push(&chain->acquire_queue, indices[i]);
   }

   return VK_SUCCESS;
}

static VkResult
panvk_android_swapchain_wait_for_present2(struct wsi_swapchain *swapchain,
                                          uint64_t present_id,
                                          uint64_t timeout)
{
   struct panvk_android_swapchain *chain =
      (struct panvk_android_swapchain *)swapchain;

   if (!chain->has_present_thread)
      return present_id <= chain->completed_present_id ? VK_SUCCESS : VK_TIMEOUT;

   struct timespec abs_timespec;
   timespec_from_nsec(&abs_timespec, os_time_get_absolute_timeout(timeout));

   VkResult result = VK_SUCCESS;
   mtx_lock(&chain->present_mutex);
   while (chain->completed_present_id < present_id) {
      int ret = u_cnd_monotonic_timedwait(&chain->present_cond,
                                          &chain->present_mutex,
                                          &abs_timespec);
      if (ret == thrd_timedout) {
         result = VK_TIMEOUT;
         break;
      }
      if (ret != thrd_success) {
         result = VK_ERROR_DEVICE_LOST;
         break;
      }
   }
   mtx_unlock(&chain->present_mutex);

   return result;
}

/* Item 16 (perf plan): present-thread time per post, split into the window
 * dequeue (ANativeWindow_lock), the copy (AHB lock + rows) and the queue
 * (unlockAndPost), reported on the PANVK_FPS_LOG lines. */
static uint64_t panvk_post_ns[3], panvk_post_n;

/* Copies the image into the window and posts it.  The image's present
 * fence has signalled. */
static void
panvk_android_swapchain_post(struct panvk_android_swapchain *chain,
                             uint32_t image_index)
{
   if (chain->window && chain->images[image_index].ahb) {
      ANativeWindow_Buffer win_buf;
      const uint64_t t0 = os_time_get_nano();
      if (ANativeWindow_lock(chain->window, &win_buf, NULL) == 0) {
         const uint64_t t1 = os_time_get_nano();
         void *ahb_data = NULL;
         AHardwareBuffer_Desc desc;
         AHardwareBuffer_describe(chain->images[image_index].ahb, &desc);
         /* The copy writes 4 bytes per pixel.  The window format is not
          * ours: ANativeWindow_setBuffersGeometry(w, h, 0) from the app
          * (a resize before it recreates the swapchain) resets it to the
          * Surface default, e.g. RGB_565, while the present thread still
          * posts the old swapchain's queued frames.  A 4-byte row stride
          * then writes past the end of the 2-byte buffer.  Post such a
          * buffer unchanged. */
         const bool bpp4 = win_buf.format == WINDOW_FORMAT_RGBA_8888 ||
                           win_buf.format == WINDOW_FORMAT_RGBX_8888;
         if (!bpp4) {
            static bool warned;
            if (!warned) {
               warned = true;
               mesa_logw("panvk: window buffer format %d is not 4 bytes per "
                         "pixel, frame not copied", win_buf.format);
            }
         } else if (AHardwareBuffer_lock(chain->images[image_index].ahb,
                                         AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, -1, NULL, &ahb_data) == 0) {
            uint32_t copy_h = win_buf.height < (int)desc.height ? (uint32_t)win_buf.height : desc.height;
            uint32_t copy_w = win_buf.width < (int)desc.width ? (uint32_t)win_buf.width : desc.width;
            for (uint32_t y = 0; y < copy_h; y++) {
               memcpy((char *)win_buf.bits + y * win_buf.stride * 4,
                      (char *)ahb_data + y * desc.stride * 4,
                      copy_w * 4);
            }
            AHardwareBuffer_unlock(chain->images[image_index].ahb, NULL);
         }
         const uint64_t t2 = os_time_get_nano();
         ANativeWindow_unlockAndPost(chain->window);
         const uint64_t t3 = os_time_get_nano();
         p_atomic_add(&panvk_post_ns[0], t1 - t0);
         p_atomic_add(&panvk_post_ns[1], t2 - t1);
         p_atomic_add(&panvk_post_ns[2], t3 - t2);
         p_atomic_inc(&panvk_post_n);
      }
   }
}

static int
panvk_android_swapchain_present_main(void *data)
{
   struct panvk_android_swapchain *chain = data;

   u_thread_setname("panvk present");

   for (;;) {
      uint32_t image_index;
      VkResult result =
         wsi_queue_pull(&chain->present_queue, &image_index, INT64_MAX);
      if (result != VK_SUCCESS || image_index == UINT32_MAX)
         break;

      /* sw_fence_wait_in_present_thread: wsi_common_queue_present() left
       * this wait to us. */
      result = chain->base.wsi->WaitForFences(chain->base.device, 1,
                                              &chain->base.fences[image_index],
                                              true, UINT64_MAX);
      if (result == VK_SUCCESS)
         panvk_android_swapchain_post(chain, image_index);

      mtx_lock(&chain->present_mutex);
      chain->completed_present_id =
         MAX2(chain->completed_present_id, chain->present_ids[image_index]);
      u_cnd_monotonic_broadcast(&chain->present_cond);
      mtx_unlock(&chain->present_mutex);

      wsi_queue_push(&chain->acquire_queue, image_index);
   }

   return 0;
}

/* On failure the swapchain keeps presenting on the application thread. */
static void
panvk_android_swapchain_start_present_thread(
   struct panvk_android_swapchain *chain)
{
   if (wsi_queue_init(&chain->present_queue, chain->base.image_count + 1) !=
       VK_SUCCESS)
      return;
   if (wsi_queue_init(&chain->acquire_queue, chain->base.image_count + 1) !=
       VK_SUCCESS)
      goto fail_acquire_queue;
   if (mtx_init(&chain->present_mutex, mtx_plain) != thrd_success)
      goto fail_mutex;
   if (u_cnd_monotonic_init(&chain->present_cond) != thrd_success)
      goto fail_cond;

   for (uint32_t i = 0; i < chain->base.image_count; i++)
      wsi_queue_push(&chain->acquire_queue, i);

   if (thrd_create(&chain->present_thread,
                   panvk_android_swapchain_present_main, chain) != thrd_success)
      goto fail_thread;

   chain->has_present_thread = true;
   chain->base.sw_fence_wait_in_present_thread = true;
   return;

fail_thread:
   u_cnd_monotonic_destroy(&chain->present_cond);
fail_cond:
   mtx_destroy(&chain->present_mutex);
fail_mutex:
   wsi_queue_destroy(&chain->acquire_queue);
fail_acquire_queue:
   wsi_queue_destroy(&chain->present_queue);
}

static VkResult
panvk_android_swapchain_queue_present(
   struct wsi_swapchain *swapchain,
   uint32_t image_index,
   uint64_t present_id,
   const VkPresentRegionKHR *damage)
{
   struct panvk_android_swapchain *chain = (struct panvk_android_swapchain *)swapchain;
   if (image_index >= chain->base.image_count)
      return VK_ERROR_OUT_OF_DATE_KHR;

   if (chain->has_present_thread) {
      chain->present_ids[image_index] = present_id;
      wsi_queue_push(&chain->present_queue, image_index);
      return VK_SUCCESS;
   }

   if (PANVK_PERF(ANDROID_PRESENT_FENCE)) {
      /* The image's present fence covers the semaphores this present
       * waits on and all earlier work on the queue.  On a sw WSI device
       * wsi_common_queue_present() has already waited for it.
       */
      swapchain->wsi->WaitForFences(swapchain->device, 1,
                                    &swapchain->fences[image_index], true,
                                    UINT64_MAX);
   } else {
      VK_FROM_HANDLE(vk_device, dev, swapchain->device);
      dev->dispatch_table.DeviceWaitIdle(swapchain->device);
   }

   panvk_android_swapchain_post(chain, image_index);

   chain->completed_present_id = MAX2(chain->completed_present_id, present_id);

   return VK_SUCCESS;
}

static VkResult
panvk_android_swapchain_destroy(
   struct wsi_swapchain *swapchain,
   const VkAllocationCallbacks *pAllocator)
{
   struct panvk_android_swapchain *chain = (struct panvk_android_swapchain *)swapchain;
   VK_FROM_HANDLE(vk_device, dev, swapchain->device);

   if (chain->has_present_thread) {
      /* The thread posts the presents still queued, then exits. */
      wsi_queue_push(&chain->present_queue, UINT32_MAX);
      thrd_join(chain->present_thread, NULL);
      wsi_queue_destroy(&chain->present_queue);
      wsi_queue_destroy(&chain->acquire_queue);
      mtx_destroy(&chain->present_mutex);
      u_cnd_monotonic_destroy(&chain->present_cond);
      chain->has_present_thread = false;
   }

   vk_android_set_owned_ahb(NULL);
   for (uint32_t i = 0; i < chain->base.image_count; i++) {
      if (chain->images[i].base.image != VK_NULL_HANDLE)
         dev->dispatch_table.DestroyImage(swapchain->device, chain->images[i].base.image, pAllocator);
      if (chain->images[i].base.memory != VK_NULL_HANDLE)
         dev->dispatch_table.FreeMemory(swapchain->device, chain->images[i].base.memory, pAllocator);
      if (chain->images[i].ahb)
         AHardwareBuffer_release(chain->images[i].ahb);
   }

   wsi_swapchain_finish(&chain->base);
   vk_free2(&dev->alloc, pAllocator, chain);
   return VK_SUCCESS;
}

static VkResult
panvk_wsi_android_create_swapchain(
   VkIcdSurfaceBase *surface,
   VkDevice device,
   struct wsi_device *wsi_device,
   const VkSwapchainCreateInfoKHR *pCreateInfo,
   const VkAllocationCallbacks *pAllocator,
   struct wsi_swapchain **swapchain_out)
{
    VK_FROM_HANDLE(vk_device, dev, device);
    VkResult result;
    uint32_t num_images = pCreateInfo->minImageCount < 2 ? 2 : pCreateInfo->minImageCount;
    if (num_images > 4) num_images = 4;

    struct panvk_android_swapchain *chain = vk_zalloc2(
       &dev->alloc, pAllocator, sizeof(*chain), 8,
       VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
    if (!chain)
       return VK_ERROR_OUT_OF_HOST_MEMORY;

    vk_object_base_init(dev, &chain->base.base, VK_OBJECT_TYPE_SWAPCHAIN_KHR);
    chain->base.wsi = wsi_device;
    chain->base.device = device;
    chain->base.alloc = *pAllocator;
    chain->base.blit.type = WSI_SWAPCHAIN_NO_BLIT;
    chain->base.destroy = panvk_android_swapchain_destroy;
    chain->base.get_wsi_image = panvk_android_swapchain_get_wsi_image;
   chain->base.acquire_next_image = panvk_android_swapchain_acquire_next_image;
   chain->base.queue_present = panvk_android_swapchain_queue_present;
   chain->base.wait_for_present = panvk_android_swapchain_wait_for_present2;
   chain->base.wait_for_present2 = panvk_android_swapchain_wait_for_present2;
   chain->base.release_images = panvk_android_swapchain_release_images;
   chain->base.image_count = num_images;
   chain->next_image = 0;

   VkIcdSurfaceAndroid *android_surface = (VkIcdSurfaceAndroid *)surface;
   chain->window = android_surface->window;
   if (chain->window) {
      ANativeWindow_setBuffersGeometry(chain->window,
                                       pCreateInfo->imageExtent.width,
                                       pCreateInfo->imageExtent.height,
                                       WINDOW_FORMAT_RGBA_8888);
   }

   for (uint32_t i = 0; i < num_images; i++) {
      AHardwareBuffer_Desc desc = {
         .width = pCreateInfo->imageExtent.width,
         .height = pCreateInfo->imageExtent.height,
         .layers = 1,
         .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
         .usage = AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT |
                  AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                  AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN,
      };
      if (AHardwareBuffer_allocate(&desc, &chain->images[i].ahb) != 0 || !chain->images[i].ahb) {
         panvk_android_swapchain_destroy(&chain->base, pAllocator);
         return VK_ERROR_INITIALIZATION_FAILED;
      }
      /* Ours and still undefined: the no-mapper linear probe may write it. */
      vk_android_set_owned_ahb(chain->images[i].ahb);

      VkExternalMemoryImageCreateInfo emici = {
         .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
         .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID,
      };
      VkImageCreateInfo ici = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
         .pNext = &emici,
         .imageType = VK_IMAGE_TYPE_2D,
         .format = pCreateInfo->imageFormat,
         .extent = {pCreateInfo->imageExtent.width, pCreateInfo->imageExtent.height, 1},
         .mipLevels = 1,
         .arrayLayers = 1,
         .samples = VK_SAMPLE_COUNT_1_BIT,
         .tiling = VK_IMAGE_TILING_OPTIMAL,
         .usage = pCreateInfo->imageUsage,
         .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
         .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      };
      result = dev->dispatch_table.CreateImage(device, &ici, pAllocator, &chain->images[i].base.image);
      if (result != VK_SUCCESS) {
         panvk_android_swapchain_destroy(&chain->base, pAllocator);
         return result;
      }

      VkAndroidHardwareBufferPropertiesANDROID ahb_props = {
         .sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID,
      };
      result = panvk_GetAndroidHardwareBufferPropertiesANDROID(device, chain->images[i].ahb, &ahb_props);
      if (result != VK_SUCCESS) {
         panvk_android_swapchain_destroy(&chain->base, pAllocator);
         return result;
      }

      uint32_t chosen_mi = 0;
      for (uint32_t m = 0; m < 32; m++) {
         if (ahb_props.memoryTypeBits & (1u << m)) {
            chosen_mi = m;
            break;
         }
      }

      VkImportAndroidHardwareBufferInfoANDROID imp = {
         .sType = VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID,
         .buffer = chain->images[i].ahb,
      };
      VkMemoryDedicatedAllocateInfo dai = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
         .pNext = &imp,
         .image = chain->images[i].base.image,
      };
      VkMemoryAllocateInfo mai = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
         .pNext = &dai,
         .allocationSize = ahb_props.allocationSize,
         .memoryTypeIndex = chosen_mi,
      };
      result = dev->dispatch_table.AllocateMemory(device, &mai, pAllocator, &chain->images[i].base.memory);
      if (result != VK_SUCCESS) {
         panvk_android_swapchain_destroy(&chain->base, pAllocator);
         return result;
      }

      VkBindImageMemoryInfo bmi = {
         .sType = VK_STRUCTURE_TYPE_BIND_IMAGE_MEMORY_INFO,
         .image = chain->images[i].base.image,
         .memory = chain->images[i].base.memory,
         .memoryOffset = 0,
      };
      result = dev->dispatch_table.BindImageMemory2(device, 1, &bmi);
      if (result != VK_SUCCESS) {
         panvk_android_swapchain_destroy(&chain->base, pAllocator);
         return result;
      }
   }
   vk_android_set_owned_ahb(NULL);

   if (PANVK_PERF(ANDROID_PRESENT_THREAD))
      panvk_android_swapchain_start_present_thread(chain);

   *swapchain_out = &chain->base;
   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
panvk_CreateAndroidSurfaceKHR(
   VkInstance _instance,
   const VkAndroidSurfaceCreateInfoKHR *pCreateInfo,
   const VkAllocationCallbacks *pAllocator,
   VkSurfaceKHR *pSurface)
{
   VK_FROM_HANDLE(vk_instance, instance, _instance);
   if (!pCreateInfo || !pCreateInfo->window)
      return VK_ERROR_INITIALIZATION_FAILED;

   VkIcdSurfaceAndroid *surface = vk_alloc2(
      &instance->alloc, pAllocator, sizeof(*surface), 8,
      VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!surface)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   surface->base.platform = VK_ICD_WSI_PLATFORM_ANDROID;
   surface->window = pCreateInfo->window;
   ANativeWindow_acquire(surface->window);

   *pSurface = VkIcdSurfaceBase_to_handle(&surface->base);
   return VK_SUCCESS;
}

static struct wsi_interface panvk_android_wsi_interface = {
   .get_support = panvk_wsi_android_get_support,
   .get_capabilities2 = panvk_wsi_android_get_capabilities2,
   .get_formats = panvk_wsi_android_get_formats,
   .get_formats2 = panvk_wsi_android_get_formats2,
   .get_present_modes = panvk_wsi_android_get_present_modes,
   .get_present_rectangles = panvk_wsi_android_get_present_rectangles,
   .create_swapchain = panvk_wsi_android_create_swapchain,
};
#endif /* VK_USE_PLATFORM_ANDROID_KHR */

VkResult
panvk_wsi_init(struct panvk_physical_device *physical_device)
{
   struct panvk_instance *instance =
      to_panvk_instance(physical_device->vk.instance);
   const bool uses_kbase = physical_device->kbase_node_path[0] != '\0';
   const char *dri3_option = getenv("PANVK_KBASE_DRI3");
   /* The proprietary Termux:X11 layer uses WSI_X11_TERMUX=1 as its
    * process-wide switch.  Accept the same switch here when no explicit
    * PanVK override is present, so both ICDs exercise the same raw-FD DRI3
    * transport instead of silently falling back to the slower SHM path. */
   const char *termux_wsi = getenv("WSI_X11_TERMUX");
   const bool termux_raw_dri3 =
      uses_kbase && !dri3_option && termux_wsi && strcmp(termux_wsi, "0") != 0;
   const bool kbase_raw_dri3 =
      termux_raw_dri3 ||
      (uses_kbase && dri3_option &&
       (!strcmp(dri3_option, "raw") || !strcmp(dri3_option, "termux")));
   const bool kbase_dmabuf =
#if defined(HAVE_PAN_KMOD_KBASE)
      uses_kbase &&
      ((!dri3_option && termux_raw_dri3) ||
       (dri3_option && strcmp(dri3_option, "0") != 0)) &&
      kbase_kmod_supports_dmabuf(physical_device->kmod.dev);
#else
      false;
#endif
   /* Keep the X11 SHM backend when opting into native Wayland presentation. */
   const bool wayland_dmabuf =
#if defined(HAVE_PAN_KMOD_KBASE) && defined(VK_USE_PLATFORM_WAYLAND_KHR)
      uses_kbase && !kbase_dmabuf &&
      debug_get_bool_option("PANVK_KBASE_WAYLAND_DMABUF", false) &&
      kbase_kmod_supports_dmabuf(physical_device->kmod.dev);
#else
      false;
#endif
   VkResult result;

   result = wsi_device_init(&physical_device->wsi_device,
                            panvk_physical_device_to_handle(physical_device),
                            panvk_wsi_proc_addr, &instance->vk.alloc, -1,
                            &instance->drirc.options,
                            &(struct wsi_device_options){
                               .sw_device = uses_kbase && !kbase_dmabuf,
                               .wayland_dmabuf_with_cpu_sync = wayland_dmabuf,
                               /* Only the raw-FD DRI3 path asks for the
                                * fourth image when the server is Xwayland. */
                               .extra_xwayland_image =
                                  kbase_dmabuf && kbase_raw_dri3,
                            });
   if (result != VK_SUCCESS)
      return result;

   /* kbase syncs carry GPU seqno state in userspace and cannot be copied via
    * DRM syncobj fd payloads.  Keep even empty WSI submits on the real queue
    * so present fences are backed by the kbase submission timeline.
    */
   physical_device->wsi_device.disable_unordered_submits = uses_kbase;

   /* kbase is not a DRM fd.  The default CPU WSI path presents through
    * MIT-SHM.  Android dma-heaps can also provide shareable
    * allocations, but some Android X servers advertise DRI3 while rejecting
    * standard PixmapFromBuffer.  PANVK_KBASE_DRI3=raw (or termux) uses the
    * Termux:X11/Winlator private raw-FD modifier instead of DRM modifiers.
    */
   physical_device->wsi_device.supports_modifiers =
      !uses_kbase || (kbase_dmabuf && !kbase_raw_dri3) ||
      physical_device->wsi_device.wayland.dmabuf_with_cpu_sync;
   physical_device->wsi_device.can_present_on_device =
      panvk_can_present_on_device;

   /* The sw path reads every frame back on the CPU.  Without IO coherency
    * the only coherent host-visible type is the uncached one.  Reading
    * through the cached type needs a DC CIVAC over the whole frame before
    * each read, and on kbase (X6 Pro, v11) that costs more than the
    * uncached read it saves: D3D11 FL 11_1 at 640x360 257 fps cached vs
    * 831 uncached, the cube 255 vs 271, SquidRoom equal.  So the uncached
    * buffer was the default again (0160).  On the MediaTek v14 SM-X946B the
    * opposite holds: D3D11 cube 258 fps uncached vs 733 cached (116: 766),
    * and v13 lost the same way from 120 on (cube 964 on 118, ~600 after).
    * An automatic choice (timing an invalidate + frame read of each type at
    * the first swapchain) picked cached on the X6 Pro too, where FL 11_1
    * runs 470 vs 800 fps, so the cost is not in the CPU read alone.  v9
    * lost the same way as v14 (TB336FU .so bisect, 119 -> 120: D3D12 gears
    * 259 -> 220 fps, D3D11 FL 11_0 214 -> 196).  So uncached only on v11,
    * the one arch where 0160 measured a gain; cached everywhere else, as
    * before 0160.  The arch default is only the starting mode now: with
    * MIT-SHM present each swapchain measures its frame rate in both modes
    * and keeps the faster (0171, wsi_common_x11.c x11_sw_ab_frame()).
    * PANVK_WSI_SW_CACHED=1/0 forces one mode.
    */
   physical_device->wsi_device.sw_cached_noncoherent = debug_get_bool_option(
      "PANVK_WSI_SW_CACHED",
      pan_arch(physical_device->kmod.dev->props.gpu_id) != 11);
   physical_device->wsi_device.sw_cached_auto =
      os_get_option("PANVK_WSI_SW_CACHED") == NULL;

   /* MIT-SHM sw present: the event thread collects each put's GetGeometry
    * reply, so the present thread copies and sends the next frame while
    * the X server handles this one.  PANVK_WSI_SW_DEFER_REPLY=0 keeps the
    * blocking round trip per present.
    */
   physical_device->wsi_device.x11.sw_defer_reply =
      PANVK_PERF(WSI_SW_DEFER_REPLY);

   physical_device->vk.wsi_device = &physical_device->wsi_device;

#ifdef VK_USE_PLATFORM_ANDROID_KHR
   physical_device->wsi_device.wsi[VK_ICD_WSI_PLATFORM_ANDROID] = &panvk_android_wsi_interface;
#endif

   return VK_SUCCESS;
}

void
panvk_wsi_finish(struct panvk_physical_device *physical_device)
{
   struct panvk_instance *instance =
      to_panvk_instance(physical_device->vk.instance);

   physical_device->vk.wsi_device = NULL;
   wsi_device_finish(&physical_device->wsi_device, &instance->vk.alloc);
}

/* ---- csf-v11 233: PANVK_FPS_LOG present counter ----
 *
 * PANVK_FPS_LOG=<path> (appended; a "%p" in the path becomes the pid)
 * counts the presents this driver sees:
 *  - vkQueuePresentKHR (wsi_common): the X11 swapchain that PanPlay's Wine
 *    games use (Xlib/XCB surface, software PutImage / MIT-SHM present to
 *    the built-in X server), Wayland, and the PanVK Android surface
 *    swapchain that PanProbe uses;
 *  - vkQueueSignalReleaseImageANDROID: the Android loader's own swapchain,
 *    when PanVK is loaded as the system driver.
 * After PANVK_FPS_LOG_MS (default 1000, at least 100) ms of presents, one
 * line:
 *
 *   fps t_ms=<ms since the first present> frames=<n> fps=<x.x>
 *       avg_ms=<x.xx> max_ms=<x.xx> total=<N>
 *
 * frames, avg_ms and max_ms are over the frame times (time between two
 * presents) of that interval, fps = frames / interval, total counts every
 * present so far. An "fps-summary" line with the same fields over the whole
 * run, plus reason=swapchain|exit, is written at vkDestroySwapchainKHR and
 * at driver unload or process exit, each only if there were presents since
 * the previous summary; the interval in progress is written first, so the
 * fps lines add up to the summary. A process that never presents writes
 * nothing: the file is opened at the first present and starts with a
 * "# panvk-fps" line (driver version, pid, interval, wall clock of the
 * first present). Counts are per process (all devices and swapchains).
 *
 * The variables are read once per process, at the first present (or
 * swapchain destroy). After that, with PANVK_FPS_LOG unset, the present path
 * reads one global and calls wsi_common as before.
 *
 * Only appended to this file (nothing above changes), so patches made
 * without it still apply to it without an offset.
 */
#include <inttypes.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "git_sha1.h"
#include "panvk_entrypoints.h"
#include "util/log.h"
#include "util/os_misc.h"
#include "util/os_time.h"
#include "util/simple_mtx.h"
#include "util/u_atomic.h"
#include "util/u_debug.h"
#include "util/u_math.h"
#include "vk_common_entrypoints.h"
#include "wsi_common_entrypoints.h"

/* 0 = not read yet, 1 = off, 2 = on. */
static int panvk_fps_state;
static simple_mtx_t panvk_fps_lock = SIMPLE_MTX_INITIALIZER;
static struct {
   bool opened, done;
   FILE *fp;
   char tmpl[512];
   uint64_t interval_ns;
   uint64_t first_ns, last_ns, win_start_ns, win_max_ns, run_max_ns;
   uint64_t win_frames, total, summary_total;
} panvk_fps;

static void panvk_fps_log_atexit(void);

static void
panvk_fps_log_init(void)
{
   simple_mtx_lock(&panvk_fps_lock);
   if (!p_atomic_read(&panvk_fps_state)) {
      const char *path = os_get_option("PANVK_FPS_LOG");
      int state = 1;

      if (path && path[0] && strlen(path) < sizeof(panvk_fps.tmpl)) {
         memcpy(panvk_fps.tmpl, path, strlen(path) + 1);
         panvk_fps.interval_ns =
            (uint64_t)MAX2(debug_get_num_option("PANVK_FPS_LOG_MS", 1000), 100) *
            1000000ull;
         atexit(panvk_fps_log_atexit);
         state = 2;
      } else if (path && path[0]) {
         mesa_logw("panvk: PANVK_FPS_LOG path too long, ignored");
      }
      p_atomic_set(&panvk_fps_state, state);
   }
   simple_mtx_unlock(&panvk_fps_lock);
}

/* True when PANVK_FPS_LOG is set; reads the variables at the first call. */
static inline bool
panvk_fps_enabled(void)
{
   int state = p_atomic_read_relaxed(&panvk_fps_state);

   if (unlikely(!state)) {
      panvk_fps_log_init();
      state = p_atomic_read(&panvk_fps_state);
   }
   return state == 2;
}

/* Lock held. The pid is the presenting process's (expanded at open). */
static void
panvk_fps_log_open(void)
{
   const char *t = panvk_fps.tmpl, *p = strstr(t, "%p");
   char path[600];
   struct timespec ts;

   panvk_fps.opened = true;
   if (p)
      snprintf(path, sizeof(path), "%.*s%d%s", (int)(p - t), t, (int)getpid(),
               p + 2);
   else
      snprintf(path, sizeof(path), "%s", t);

   panvk_fps.fp = fopen(path, "a");
   if (!panvk_fps.fp) {
      mesa_logw("panvk: PANVK_FPS_LOG=%s: cannot open, using mesa_log", path);
      return;
   }
   setvbuf(panvk_fps.fp, NULL, _IOLBF, 0);
   clock_gettime(CLOCK_REALTIME, &ts);
   fprintf(panvk_fps.fp,
           "# panvk-fps Mesa " PACKAGE_VERSION MESA_GIT_SHA1
           " pid=%d interval_ms=%" PRIu64
           " first_present_unix_ms=%" PRIu64 "\n",
           (int)getpid(), panvk_fps.interval_ns / 1000000,
           (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000);
   mesa_logi("panvk: PANVK_FPS_LOG=%s, one line per %" PRIu64 " ms", path,
             panvk_fps.interval_ns / 1000000);
}

/* Lock held. */
static void
panvk_fps_log_line(const char *kind, const char *reason, uint64_t span_ns,
                   uint64_t frames, uint64_t max_ns)
{
   char line[384];

   snprintf(line, sizeof(line),
            "%s t_ms=%" PRIu64 " frames=%" PRIu64
            " fps=%.1f avg_ms=%.2f max_ms=%.2f total=%" PRIu64 "%s%s",
            kind, (panvk_fps.last_ns - panvk_fps.first_ns) / 1000000, frames,
            span_ns ? (double)frames * 1e9 / (double)span_ns : 0.0,
            frames ? (double)span_ns / 1e6 / (double)frames : 0.0,
            (double)max_ns / 1e6, panvk_fps.total, reason ? " reason=" : "",
            reason ? reason : "");
#ifdef VK_USE_PLATFORM_ANDROID_KHR
   /* Item 16: running averages of the Android present thread's post. */
   const uint64_t posts = p_atomic_read(&panvk_post_n);
   if (posts) {
      const size_t len = strlen(line);
      snprintf(line + len, sizeof(line) - len,
               " post_lock_ms=%.3f post_copy_ms=%.3f post_queue_ms=%.3f",
               p_atomic_read(&panvk_post_ns[0]) / 1e6 / posts,
               p_atomic_read(&panvk_post_ns[1]) / 1e6 / posts,
               p_atomic_read(&panvk_post_ns[2]) / 1e6 / posts);
   }
#endif
   if (panvk_fps.fp)
      fprintf(panvk_fps.fp, "%s\n", line);
   else
      mesa_logi("panvk: %s", line);
}

/* Lock held: the interval in progress, if it has frames. */
static void
panvk_fps_log_flush_window(void)
{
   if (!panvk_fps.win_frames)
      return;
   panvk_fps_log_line("fps", NULL, panvk_fps.last_ns - panvk_fps.win_start_ns,
                      panvk_fps.win_frames, panvk_fps.win_max_ns);
   panvk_fps.win_start_ns = panvk_fps.last_ns;
   panvk_fps.win_frames = 0;
   panvk_fps.win_max_ns = 0;
}

/* [now] is taken before the present call, so it is the time the
 * application presented. */
static void
panvk_fps_log_present(uint64_t now)
{
   simple_mtx_lock(&panvk_fps_lock);
   if (panvk_fps.done)
      goto out;
   if (!panvk_fps.opened)
      panvk_fps_log_open();

   if (!panvk_fps.total) {
      panvk_fps.first_ns = panvk_fps.win_start_ns = now;
   } else {
      /* Two presenting threads can take their times out of order. */
      if (now < panvk_fps.last_ns)
         now = panvk_fps.last_ns;
      const uint64_t dt = now - panvk_fps.last_ns;
      panvk_fps.win_frames++;
      panvk_fps.win_max_ns = MAX2(panvk_fps.win_max_ns, dt);
      panvk_fps.run_max_ns = MAX2(panvk_fps.run_max_ns, dt);
   }
   panvk_fps.last_ns = now;
   panvk_fps.total++;

   if (now - panvk_fps.win_start_ns >= panvk_fps.interval_ns)
      panvk_fps_log_flush_window();
out:
   simple_mtx_unlock(&panvk_fps_lock);
}

static void
panvk_fps_log_summary(const char *reason, bool last)
{
   simple_mtx_lock(&panvk_fps_lock);
   if (!panvk_fps.done && panvk_fps.total > panvk_fps.summary_total) {
      panvk_fps_log_flush_window();
      panvk_fps_log_line("fps-summary", reason,
                         panvk_fps.last_ns - panvk_fps.first_ns,
                         panvk_fps.total - 1, panvk_fps.run_max_ns);
      panvk_fps.summary_total = panvk_fps.total;
   }
   if (last) {
      /* Driver unload or exit: nothing is written after this. */
      panvk_fps.done = true;
      if (panvk_fps.fp)
         fclose(panvk_fps.fp);
      panvk_fps.fp = NULL;
   }
   simple_mtx_unlock(&panvk_fps_lock);
}

/* Registered once, when PANVK_FPS_LOG is set. A shared library's atexit
 * handler also runs at its dlclose (bionic and glibc). */
static void
panvk_fps_log_atexit(void)
{
   panvk_fps_log_summary("exit", true);
}

VKAPI_ATTR VkResult VKAPI_CALL
panvk_QueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *pPresentInfo)
{
   if (likely(!panvk_fps_enabled()))
      return wsi_QueuePresentKHR(queue, pPresentInfo);

   const uint64_t now = os_time_get_nano();
   VkResult result = wsi_QueuePresentKHR(queue, pPresentInfo);

   /* VK_SUCCESS or VK_SUBOPTIMAL_KHR: the image was queued for display. */
   if (result >= 0)
      panvk_fps_log_present(now);
   return result;
}

VKAPI_ATTR void VKAPI_CALL
panvk_DestroySwapchainKHR(VkDevice device, VkSwapchainKHR swapchain,
                          const VkAllocationCallbacks *pAllocator)
{
   if (swapchain != VK_NULL_HANDLE && unlikely(panvk_fps_enabled()))
      panvk_fps_log_summary("swapchain", false);

   wsi_DestroySwapchainKHR(device, swapchain, pAllocator);
}

#ifdef VK_USE_PLATFORM_ANDROID_KHR
VKAPI_ATTR VkResult VKAPI_CALL
panvk_QueueSignalReleaseImageANDROID(VkQueue queue,
                                     uint32_t waitSemaphoreCount,
                                     const VkSemaphore *pWaitSemaphores,
                                     VkImage image, int *pNativeFenceFd)
{
   if (likely(!panvk_fps_enabled()))
      return vk_common_QueueSignalReleaseImageANDROID(
         queue, waitSemaphoreCount, pWaitSemaphores, image, pNativeFenceFd);

   const uint64_t now = os_time_get_nano();
   VkResult result = vk_common_QueueSignalReleaseImageANDROID(
      queue, waitSemaphoreCount, pWaitSemaphores, image, pNativeFenceFd);

   if (result == VK_SUCCESS)
      panvk_fps_log_present(now);
   return result;
}
#endif
