/*
 * Copyright © 2017 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#include "wsi_common_private.h"
#include "wsi_common_entrypoints.h"
#ifdef VK_USE_PLATFORM_ANDROID_KHR
#include <android/native_window.h>
#endif
#include "util/u_debug.h"
#include "util/log.h"
#include "util/macros.h"
#include "util/os_file.h"
#include "util/os_time.h"
#include "util/xmlconfig.h"
#include "vk_device.h"
#include "vk_fence.h"
#include "vk_format.h"
#include "vk_image.h"
#include "vk_instance.h"
#include "vk_physical_device.h"
#include "vk_queue.h"
#include "vk_semaphore.h"
#include "vk_sync.h"
#include "vk_sync_dummy.h"
#include "vk_util.h"

#include <assert.h>
#include <time.h>
#include <stdlib.h>
#include <stdio.h>

#ifndef _WIN32
#include <unistd.h>
#endif

uint64_t WSI_DEBUG;

static const struct debug_control debug_control[] = {
   { "buffer",       WSI_DEBUG_BUFFER },
   { "sw",           WSI_DEBUG_SW },
   { "noshm",        WSI_DEBUG_NOSHM },
   { "linear",       WSI_DEBUG_LINEAR },
   { "dxgi",         WSI_DEBUG_DXGI },
   { "nowlts",       WSI_DEBUG_NOWLTS },
   { NULL, },
};

static bool present_false(VkPhysicalDevice pdevice, int fd) {
   return false;
}

VkResult
wsi_device_init(struct wsi_device *wsi,
                VkPhysicalDevice pdevice,
                WSI_FN_GetPhysicalDeviceProcAddr proc_addr,
                const VkAllocationCallbacks *alloc,
                int display_fd,
                const struct driOptionCache *dri_options,
                const struct wsi_device_options *device_options)
{
   const char *present_mode;
   UNUSED VkResult result;

   WSI_DEBUG = parse_debug_string(os_get_option("MESA_VK_WSI_DEBUG"), debug_control);

   util_cpu_trace_init();

   memset(wsi, 0, sizeof(*wsi));

   wsi->instance_alloc = *alloc;
   wsi->pdevice = pdevice;
   wsi->supports_scanout = true;
   wsi->sw = device_options->sw_device || (WSI_DEBUG & WSI_DEBUG_SW);
   wsi->wants_linear = (WSI_DEBUG & WSI_DEBUG_LINEAR) != 0;
   wsi->x11.extra_xwayland_image = device_options->extra_xwayland_image;
   wsi->wayland.disable_timestamps = (WSI_DEBUG & WSI_DEBUG_NOWLTS) != 0;
   wsi->wayland.dmabuf_with_cpu_sync =
      device_options->wayland_dmabuf_with_cpu_sync && !(WSI_DEBUG & WSI_DEBUG_SW);
   wsi->emulate_24as32 = device_options->emulate_24as32;
#define WSI_GET_CB(func) \
   PFN_vk##func func = (PFN_vk##func)proc_addr(pdevice, "vk" #func)
   WSI_GET_CB(GetPhysicalDeviceExternalSemaphoreProperties);
   WSI_GET_CB(GetPhysicalDeviceProperties2);
   WSI_GET_CB(GetPhysicalDeviceMemoryProperties);
   WSI_GET_CB(GetPhysicalDeviceQueueFamilyProperties);
   WSI_GET_CB(GetPhysicalDeviceProperties);
#undef WSI_GET_CB

   wsi->drm_info.sType =
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT;
   wsi->pci_bus_info.sType =
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PCI_BUS_INFO_PROPERTIES_EXT;
   wsi->pci_bus_info.pNext = &wsi->drm_info;
   VkPhysicalDeviceProperties2 pdp2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
      .pNext = &wsi->pci_bus_info,
   };
   GetPhysicalDeviceProperties2(pdevice, &pdp2);

   wsi->maxImageDimension2D = pdp2.properties.limits.maxImageDimension2D;
   assert(pdp2.properties.limits.optimalBufferCopyRowPitchAlignment <= UINT32_MAX);
   wsi->optimalBufferCopyRowPitchAlignment =
      pdp2.properties.limits.optimalBufferCopyRowPitchAlignment;
   wsi->override_present_mode = VK_PRESENT_MODE_MAX_ENUM_KHR;

   GetPhysicalDeviceMemoryProperties(pdevice, &wsi->memory_props);
   GetPhysicalDeviceQueueFamilyProperties(pdevice, &wsi->queue_family_count, NULL);

   assert(wsi->queue_family_count <= 64);
   VkQueueFamilyProperties queue_properties[64];
   GetPhysicalDeviceQueueFamilyProperties(pdevice, &wsi->queue_family_count, queue_properties);

   VkPhysicalDeviceProperties properties;
   GetPhysicalDeviceProperties(pdevice, &properties);
   wsi->timestamp_period = properties.limits.timestampPeriod;
   wsi->timestamp_bits = 64;

   for (unsigned i = 0; i < wsi->queue_family_count; i++) {
      VkFlags req_flags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
      if (queue_properties[i].queueFlags & req_flags)
         wsi->queue_supports_blit |= BITFIELD64_BIT(i);

      if (queue_properties[i].timestampValidBits >= 32) {
         wsi->queue_supports_timestamps |= BITFIELD64_BIT(i);
         wsi->timestamp_bits = MIN2(wsi->timestamp_bits, queue_properties[i].timestampValidBits);
      }
   }

   for (VkExternalSemaphoreHandleTypeFlags handle_type = 1;
        handle_type <= VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
        handle_type <<= 1) {
      VkPhysicalDeviceExternalSemaphoreInfo esi = {
         .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO,
         .handleType = handle_type,
      };
      VkExternalSemaphoreProperties esp = {
         .sType = VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES,
      };
      GetPhysicalDeviceExternalSemaphoreProperties(pdevice, &esi, &esp);

      if (esp.externalSemaphoreFeatures &
          VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT)
         wsi->semaphore_export_handle_types |= handle_type;

      VkSemaphoreTypeCreateInfo timeline_tci = {
         .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
         .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE_KHR,
      };
      esi.pNext = &timeline_tci;
      GetPhysicalDeviceExternalSemaphoreProperties(pdevice, &esi, &esp);

      if (esp.externalSemaphoreFeatures &
          VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT)
         wsi->timeline_semaphore_export_handle_types |= handle_type;
   }

   const struct vk_device_extension_table *supported_extensions =
      &vk_physical_device_from_handle(pdevice)->supported_extensions;
   wsi->has_import_memory_host =
      supported_extensions->EXT_external_memory_host;
   wsi->has_present_wait = supported_extensions->KHR_present_wait ||
                           supported_extensions->KHR_present_wait2;

   wsi->has_timeline_semaphore =
      supported_extensions->KHR_timeline_semaphore;
   wsi->has_host_query_reset =
      supported_extensions->EXT_host_query_reset;

   /* We cannot expose KHR_present_wait without timeline semaphores. */
   assert(!wsi->has_present_wait || wsi->has_timeline_semaphore);

   list_inithead(&wsi->hotplug_fences);

#define WSI_GET_CB(func) \
   wsi->func = (PFN_vk##func)proc_addr(pdevice, "vk" #func)
   WSI_GET_CB(AllocateMemory);
   WSI_GET_CB(AllocateCommandBuffers);
   WSI_GET_CB(BindBufferMemory);
   WSI_GET_CB(BindImageMemory);
   WSI_GET_CB(BeginCommandBuffer);
   WSI_GET_CB(CmdPipelineBarrier);
   WSI_GET_CB(CmdCopyImage);
   WSI_GET_CB(CmdCopyImageToBuffer);
   WSI_GET_CB(CmdResetQueryPool);
   WSI_GET_CB(ResetQueryPoolEXT);
   WSI_GET_CB(CmdWriteTimestamp);
   WSI_GET_CB(CreateBuffer);
   WSI_GET_CB(CreateCommandPool);
   WSI_GET_CB(CreateFence);
   WSI_GET_CB(CreateImage);
   WSI_GET_CB(CreateQueryPool);
   WSI_GET_CB(CreateSemaphore);
   WSI_GET_CB(DestroyBuffer);
   WSI_GET_CB(DestroyCommandPool);
   WSI_GET_CB(DestroyFence);
   WSI_GET_CB(DestroyImage);
   WSI_GET_CB(DestroyQueryPool);
   WSI_GET_CB(DestroySemaphore);
   WSI_GET_CB(EndCommandBuffer);
   WSI_GET_CB(FreeMemory);
   WSI_GET_CB(FreeCommandBuffers);
   WSI_GET_CB(GetBufferMemoryRequirements);
   WSI_GET_CB(GetFenceStatus);
   WSI_GET_CB(GetImageDrmFormatModifierPropertiesEXT);
   WSI_GET_CB(GetImageMemoryRequirements);
   WSI_GET_CB(GetImageSubresourceLayout);
   if (!wsi->sw || wsi->wayland.dmabuf_with_cpu_sync)
      WSI_GET_CB(GetMemoryFdKHR);
   WSI_GET_CB(GetPhysicalDeviceCalibrateableTimeDomainsKHR);
   WSI_GET_CB(GetPhysicalDeviceProperties);
   WSI_GET_CB(GetPhysicalDeviceFormatProperties);
   WSI_GET_CB(GetPhysicalDeviceFormatProperties2);
   WSI_GET_CB(GetPhysicalDeviceImageFormatProperties2);
   WSI_GET_CB(GetPhysicalDeviceQueueFamilyProperties);
   WSI_GET_CB(GetCalibratedTimestampsKHR);
   WSI_GET_CB(GetQueryPoolResults);
   WSI_GET_CB(GetSemaphoreFdKHR);
   WSI_GET_CB(ResetFences);
   WSI_GET_CB(QueueSubmit2);
   WSI_GET_CB(SetDebugUtilsObjectNameEXT);
   WSI_GET_CB(WaitForFences);
   WSI_GET_CB(MapMemory);
   WSI_GET_CB(UnmapMemory);
   WSI_GET_CB(InvalidateMappedMemoryRanges);
   if (wsi->has_present_wait)
      WSI_GET_CB(WaitSemaphores);
#undef WSI_GET_CB

#if defined(VK_USE_PLATFORM_XCB_KHR)
   result = wsi_x11_init_wsi(wsi, alloc, dri_options);
   if (result != VK_SUCCESS)
      goto fail;
#endif

#ifdef VK_USE_PLATFORM_WAYLAND_KHR
   result = wsi_wl_init_wsi(wsi, alloc, pdevice);
   if (result != VK_SUCCESS)
      goto fail;
#endif

#ifdef VK_USE_PLATFORM_WIN32_KHR
   result = wsi_win32_init_wsi(wsi, alloc, pdevice);
   if (result != VK_SUCCESS)
      goto fail;
#endif

#ifdef VK_USE_PLATFORM_DISPLAY_KHR
   result = wsi_display_init_wsi(wsi, alloc, display_fd);
   if (result != VK_SUCCESS)
      goto fail;
#endif

#ifdef VK_USE_PLATFORM_METAL_EXT
   result = wsi_metal_init_wsi(wsi, alloc, pdevice);
   if (result != VK_SUCCESS)
      goto fail;
#endif

#ifndef VK_USE_PLATFORM_WIN32_KHR
   result = wsi_headless_init_wsi(wsi, alloc, pdevice);
   if (result != VK_SUCCESS)
      goto fail;
#endif

   present_mode = os_get_option("MESA_VK_WSI_PRESENT_MODE");
   if (present_mode) {
      if (!strcmp(present_mode, "fifo")) {
         wsi->override_present_mode = VK_PRESENT_MODE_FIFO_KHR;
      } else if (!strcmp(present_mode, "relaxed")) {
          wsi->override_present_mode = VK_PRESENT_MODE_FIFO_RELAXED_KHR;
      } else if (!strcmp(present_mode, "mailbox")) {
         wsi->override_present_mode = VK_PRESENT_MODE_MAILBOX_KHR;
      } else if (!strcmp(present_mode, "immediate")) {
         wsi->override_present_mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
      } else {
         fprintf(stderr, "Invalid MESA_VK_WSI_PRESENT_MODE value!\n");
      }
   }

   wsi->force_headless_swapchain =
      debug_get_bool_option("MESA_VK_WSI_HEADLESS_SWAPCHAIN", false);

   if (dri_options) {
      if (driCheckOption(dri_options, "adaptive_sync", DRI_BOOL))
         wsi->enable_adaptive_sync = driQueryOptionb(dri_options,
                                                     "adaptive_sync");

      if (driCheckOption(dri_options, "vk_wsi_force_bgra8_unorm_first",  DRI_BOOL)) {
         wsi->force_bgra8_unorm_first =
            driQueryOptionb(dri_options, "vk_wsi_force_bgra8_unorm_first");
      }

      if (driCheckOption(dri_options, "vk_wsi_force_swapchain_to_current_extent",  DRI_BOOL)) {
         wsi->force_swapchain_to_currentExtent =
            driQueryOptionb(dri_options, "vk_wsi_force_swapchain_to_current_extent");
      }

      if (driCheckOption(dri_options, "vk_wsi_disable_unordered_submits",  DRI_BOOL)) {
         wsi->disable_unordered_submits =
            driQueryOptionb(dri_options, "vk_wsi_disable_unordered_submits");
      }

   }

   /* can_present_on_device is a function pointer used to determine if images
    * can be presented directly on a given device file descriptor (fd).
    * If HAVE_LIBDRM is defined, it will be initialized to a platform-specific
    * function (wsi_device_matches_drm_fd). Otherwise, it is initialized to
    * present_false to ensure that it always returns false, preventing potential
    * segmentation faults from unchecked calls.
    * Drivers for non-PCI based GPUs are expected to override this after calling
    * wsi_device_init().
    */
#ifdef HAVE_LIBDRM
   wsi->can_present_on_device = wsi_device_matches_drm_fd;
#else
   wsi->can_present_on_device = present_false;
#endif

   return VK_SUCCESS;
fail:
   wsi_device_finish(wsi, alloc);
   return result;
}

void
wsi_device_finish(struct wsi_device *wsi,
                  const VkAllocationCallbacks *alloc)
{
#ifndef VK_USE_PLATFORM_WIN32_KHR
   wsi_headless_finish_wsi(wsi, alloc);
#endif
#ifdef VK_USE_PLATFORM_DISPLAY_KHR
   wsi_display_finish_wsi(wsi, alloc);
#endif
#ifdef VK_USE_PLATFORM_WAYLAND_KHR
   wsi_wl_finish_wsi(wsi, alloc);
#endif
#ifdef VK_USE_PLATFORM_WIN32_KHR
   wsi_win32_finish_wsi(wsi, alloc);
#endif
#if defined(VK_USE_PLATFORM_XCB_KHR)
   wsi_x11_finish_wsi(wsi, alloc);
#endif
#if defined(VK_USE_PLATFORM_METAL_EXT)
   wsi_metal_finish_wsi(wsi, alloc);
#endif
}

VKAPI_ATTR void VKAPI_CALL
wsi_DestroySurfaceKHR(VkInstance _instance,
                      VkSurfaceKHR _surface,
                      const VkAllocationCallbacks *pAllocator)
{
   VK_FROM_HANDLE(vk_instance, instance, _instance);
   ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, _surface);

   if (!surface)
      return;

#ifdef VK_USE_PLATFORM_WAYLAND_KHR
   if (surface->platform == VK_ICD_WSI_PLATFORM_WAYLAND) {
      wsi_wl_surface_destroy(surface, _instance, pAllocator);
      return;
   }
#endif
#ifdef VK_USE_PLATFORM_XCB_KHR
   if (surface->platform == VK_ICD_WSI_PLATFORM_XCB ||
       surface->platform == VK_ICD_WSI_PLATFORM_XLIB) {
      wsi_x11_surface_destroy(surface, _instance, pAllocator);
      return;
   }
#endif
#ifdef VK_USE_PLATFORM_WIN32_KHR
   if (surface->platform == VK_ICD_WSI_PLATFORM_WIN32) {
      wsi_win32_surface_destroy(surface, _instance, pAllocator);
      return;
   }
#endif
#ifdef VK_USE_PLATFORM_ANDROID_KHR
   if (surface->platform == VK_ICD_WSI_PLATFORM_ANDROID) {
      VkIcdSurfaceAndroid *android_surface = (VkIcdSurfaceAndroid *)surface;
      if (android_surface->window)
         ANativeWindow_release(android_surface->window);
   }
#endif

   vk_free2(&instance->alloc, pAllocator, surface);
}

void
wsi_device_setup_syncobj_fd(struct wsi_device *wsi_device,
                            int fd)
{
#ifdef VK_USE_PLATFORM_DISPLAY_KHR
   wsi_display_setup_syncobj_fd(wsi_device, fd);
#endif
}

static enum wsi_swapchain_blit_type
get_blit_type(const struct wsi_device *wsi,
              const struct wsi_base_image_params *params,
              VkDevice device)
{
   switch (params->image_type) {
   case WSI_IMAGE_TYPE_CPU: {
      const struct wsi_cpu_image_params *cpu_params =
         container_of(params, const struct wsi_cpu_image_params, base);
      return wsi_cpu_image_needs_buffer_blit(wsi, cpu_params) ?
         WSI_SWAPCHAIN_BUFFER_BLIT : WSI_SWAPCHAIN_NO_BLIT;
   }
#ifdef HAVE_LIBDRM
   case WSI_IMAGE_TYPE_DRM: {
      const struct wsi_drm_image_params *drm_params =
         container_of(params, const struct wsi_drm_image_params, base);
      return wsi_drm_image_needs_buffer_blit(wsi, drm_params) ?
         WSI_SWAPCHAIN_BUFFER_BLIT : WSI_SWAPCHAIN_NO_BLIT;
   }
#endif
#ifdef _WIN32
   case WSI_IMAGE_TYPE_DXGI: {
      const struct wsi_dxgi_image_params *dxgi_params =
         container_of(params, const struct wsi_dxgi_image_params, base);
      return wsi_dxgi_image_needs_blit(wsi, dxgi_params, device);
   }
#endif
#if defined(VK_USE_PLATFORM_METAL_EXT)
   case WSI_IMAGE_TYPE_METAL: {
      /* Due to mismatches between WSI and Metal, we require rendering into an
       * intermediate texture and later blit that texture to the display
       * texture. There is not much we can do about this since users can get
       * the VkImages before acquiring the display image for command buffer
       * recording as long as they acquire the image before submission. Metal
       * on the other hand will only give us a texture handle after acquiring
       * which leads to us having to provide an intermediate texture just for
       * this. We could move the acquisition to the first usage of the VkImage
       * but that's something we can contemplate if the performace gain is
       * considerable. */
      return WSI_SWAPCHAIN_IMAGE_BLIT;
   }
#endif
   default:
      UNREACHABLE("Invalid image type");
   }
}

static VkResult
configure_image(const struct wsi_swapchain *chain,
                const VkSwapchainCreateInfoKHR *pCreateInfo,
                const struct wsi_base_image_params *params,
                struct wsi_image_info *info)
{
   info->image_type = params->image_type;
   info->color_space = pCreateInfo->imageColorSpace;

   switch (params->image_type) {
   case WSI_IMAGE_TYPE_CPU: {
      const struct wsi_cpu_image_params *cpu_params =
         container_of(params, const struct wsi_cpu_image_params, base);
      return wsi_configure_cpu_image(chain, pCreateInfo, cpu_params, info);
   }
#ifdef HAVE_LIBDRM
   case WSI_IMAGE_TYPE_DRM: {
      const struct wsi_drm_image_params *drm_params =
         container_of(params, const struct wsi_drm_image_params, base);
      return wsi_drm_configure_image(chain, pCreateInfo, drm_params, info);
   }
#endif
#ifdef _WIN32
   case WSI_IMAGE_TYPE_DXGI: {
      const struct wsi_dxgi_image_params *dxgi_params =
         container_of(params, const struct wsi_dxgi_image_params, base);
      return wsi_dxgi_configure_image(chain, pCreateInfo, dxgi_params, info);
   }
#endif
#if defined(VK_USE_PLATFORM_METAL_EXT)
   case WSI_IMAGE_TYPE_METAL: {
      const struct wsi_metal_image_params *metal_params =
         container_of(params, const struct wsi_metal_image_params, base);
      return wsi_metal_configure_image(chain, pCreateInfo, metal_params, info);
   }
#endif
   default:
      UNREACHABLE("Invalid image type");
   }
}

static void
wsi_surface_capabilities_add_present_stages(const struct wsi_device *wsi_device,
                                            VkPresentTimingSurfaceCapabilitiesEXT *present_timing);

VkResult
wsi_swapchain_init(const struct wsi_device *wsi,
                   struct wsi_swapchain *chain,
                   VkDevice _device,
                   const VkSwapchainCreateInfoKHR *pCreateInfo,
                   const struct wsi_base_image_params *image_params,
                   const VkAllocationCallbacks *pAllocator)
{
   VK_FROM_HANDLE(vk_device, device, _device);
   VkResult result;

   memset(chain, 0, sizeof(*chain));

   vk_object_base_init(device, &chain->base, VK_OBJECT_TYPE_SWAPCHAIN_KHR);

   chain->create_flags = pCreateInfo->flags;
   chain->wsi = wsi;
   chain->device = _device;
   chain->alloc = *pAllocator;
   chain->blit.type = get_blit_type(wsi, image_params, _device);
   chain->present_wait_enabled =
      device->enabled_features.presentWait ||
      (pCreateInfo->flags & VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR);

   chain->blit.queue = NULL;
   if (chain->blit.type != WSI_SWAPCHAIN_NO_BLIT ||
       (pCreateInfo->flags & VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT) ||
       device->enabled_extensions.GOOGLE_display_timing) {

      if (chain->blit.type != WSI_SWAPCHAIN_NO_BLIT && wsi->get_blit_queue) {
         chain->blit.queue = wsi->get_blit_queue(_device);
      }

      int cmd_pools_count = chain->blit.queue != NULL ? 1 : wsi->queue_family_count;

      chain->cmd_pools =
         vk_zalloc(pAllocator, sizeof(VkCommandPool) * cmd_pools_count, 8,
                  VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
      if (!chain->cmd_pools)
         return VK_ERROR_OUT_OF_HOST_MEMORY;

      const VkCommandPoolCreateFlags cmd_pool_flags =
         (pCreateInfo->flags & VK_SWAPCHAIN_CREATE_PROTECTED_BIT_KHR) ?
         VK_COMMAND_POOL_CREATE_PROTECTED_BIT : 0;
      for (uint32_t i = 0; i < cmd_pools_count; i++) {
         int queue_family_index = i;

         if (chain->blit.queue != NULL) {
            queue_family_index = chain->blit.queue->queue_family_index;
         } else {
            uint64_t effective_queues = wsi->queue_supports_blit;
            if ((pCreateInfo->flags & VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT) ||
                device->enabled_extensions.GOOGLE_display_timing)
               effective_queues &= wsi->queue_supports_timestamps;

            /* Fallback. If this happens we don't advertise support for queue complete times. */
            if (!effective_queues)
               effective_queues = wsi->queue_supports_blit;

            /* Queues returned by get_blit_queue() might not be listed in
            * GetPhysicalDeviceQueueFamilyProperties, so this check is skipped for those queues.
            */
            if (!(effective_queues & BITFIELD64_BIT(queue_family_index)))
               continue;
         }

         const VkCommandPoolCreateInfo cmd_pool_info = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .pNext = NULL,
            .flags = cmd_pool_flags,
            .queueFamilyIndex = queue_family_index,
         };
         result = wsi->CreateCommandPool(_device, &cmd_pool_info, &chain->alloc,
                                       &chain->cmd_pools[i]);
         if (result != VK_SUCCESS)
            goto fail;
      }
   }

   result = configure_image(chain, pCreateInfo, image_params,
                            &chain->image_info);
   if (result != VK_SUCCESS)
      goto fail;

#ifdef HAVE_LIBDRM
   result = wsi_drm_init_swapchain_implicit_sync(chain);
   if (result != VK_SUCCESS)
      goto fail;
#endif

   if ((pCreateInfo->flags & VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT) ||
       device->enabled_extensions.GOOGLE_display_timing) {
      ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, pCreateInfo->surface);
      struct wsi_interface *iface = wsi->wsi[surface->platform];

      VkPresentTimingSurfaceCapabilitiesEXT timing_caps = {
         .sType = VK_STRUCTURE_TYPE_PRESENT_TIMING_SURFACE_CAPABILITIES_EXT,
      };

      VkSurfaceCapabilities2KHR caps2 = {
         .sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR,
         .pNext = &timing_caps,
      };

      iface->get_capabilities2(surface, (struct wsi_device *)wsi, NULL, &caps2);
      wsi_surface_capabilities_add_present_stages(wsi, &timing_caps);
      chain->present_timing.supported_query_stages = timing_caps.presentStageQueries;
   }

   return VK_SUCCESS;

fail:
   wsi_swapchain_finish(chain);
   return result;
}

static bool
wsi_swapchain_is_present_mode_supported(struct wsi_device *wsi,
                                        const VkSwapchainCreateInfoKHR *pCreateInfo,
                                        VkPresentModeKHR mode)
{
      ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, pCreateInfo->surface);
      struct wsi_interface *iface = wsi->wsi[surface->platform];
      VkPresentModeKHR *present_modes;
      uint32_t present_mode_count;
      bool supported = false;
      VkResult result;

      result = iface->get_present_modes(surface, wsi, &present_mode_count, NULL);
      if (result != VK_SUCCESS)
         return supported;

      present_modes = malloc(present_mode_count * sizeof(*present_modes));
      if (!present_modes)
         return supported;

      result = iface->get_present_modes(surface, wsi, &present_mode_count,
                                        present_modes);
      if (result != VK_SUCCESS)
         goto fail;

      for (uint32_t i = 0; i < present_mode_count; i++) {
         if (present_modes[i] == mode) {
            supported = true;
            break;
         }
      }

fail:
      free(present_modes);
      return supported;
}

VkPresentModeKHR
wsi_swapchain_get_present_mode(struct wsi_device *wsi,
                               const VkSwapchainCreateInfoKHR *pCreateInfo)
{
   if (wsi->override_present_mode == VK_PRESENT_MODE_MAX_ENUM_KHR)
      return pCreateInfo->presentMode;

   if (!wsi_swapchain_is_present_mode_supported(wsi, pCreateInfo,
                                                wsi->override_present_mode)) {
      fprintf(stderr, "Unsupported MESA_VK_WSI_PRESENT_MODE value!\n");
      return pCreateInfo->presentMode;
   }

   return wsi->override_present_mode;
}

void
wsi_swapchain_finish(struct wsi_swapchain *chain)
{
   wsi_destroy_image_info(chain, &chain->image_info);

   if (chain->fences) {
      for (unsigned i = 0; i < chain->image_count; i++)
         chain->wsi->DestroyFence(chain->device, chain->fences[i], &chain->alloc);

      vk_free(&chain->alloc, chain->fences);
   }
   if (chain->blit.semaphores) {
      for (unsigned i = 0; i < chain->image_count; i++)
         chain->wsi->DestroySemaphore(chain->device, chain->blit.semaphores[i], &chain->alloc);

      vk_free(&chain->alloc, chain->blit.semaphores);
   }
   chain->wsi->DestroySemaphore(chain->device, chain->dma_buf_semaphore,
                                &chain->alloc);
   chain->wsi->DestroySemaphore(chain->device, chain->present_id_timeline,
                                &chain->alloc);

   if (chain->cmd_pools) {
      int cmd_pools_count = chain->blit.queue != NULL ?
         1 : chain->wsi->queue_family_count;
      for (uint32_t i = 0; i < cmd_pools_count; i++) {
         if (!chain->cmd_pools[i])
            continue;
         chain->wsi->DestroyCommandPool(chain->device, chain->cmd_pools[i],
                                       &chain->alloc);
      }
      vk_free(&chain->alloc, chain->cmd_pools);
   }

   if (chain->present_timing.active) {
      mtx_destroy(&chain->present_timing.lock);
      if (chain->present_timing.timings)
         vk_free(&chain->alloc, chain->present_timing.timings);
   }

   vk_object_base_finish(&chain->base);
}

VkResult
wsi_configure_image(const struct wsi_swapchain *chain,
                    const VkSwapchainCreateInfoKHR *pCreateInfo,
                    VkExternalMemoryHandleTypeFlags handle_types,
                    struct wsi_image_info *info)
{
   memset(info, 0, sizeof(*info));
   uint32_t queue_family_count = 1;

   if (pCreateInfo->imageSharingMode == VK_SHARING_MODE_CONCURRENT)
      queue_family_count = pCreateInfo->queueFamilyIndexCount;

   /*
    * TODO: there should be no reason to allocate this, but
    * 15331 shows that games crashed without doing this.
    */
   uint32_t *queue_family_indices =
      vk_alloc(&chain->alloc,
               sizeof(*queue_family_indices) *
               queue_family_count,
               8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!queue_family_indices)
      goto err_oom;

   if (pCreateInfo->imageSharingMode == VK_SHARING_MODE_CONCURRENT)
      for (uint32_t i = 0; i < pCreateInfo->queueFamilyIndexCount; i++)
         queue_family_indices[i] = pCreateInfo->pQueueFamilyIndices[i];

   const VkImageCreateFlags protected_flag =
      (pCreateInfo->flags & VK_SWAPCHAIN_CREATE_PROTECTED_BIT_KHR) ?
      VK_IMAGE_CREATE_PROTECTED_BIT : 0;

   const VkImageUsageFlags2KHR image_usage = vk_swapchain_usage_flags(pCreateInfo);

   info->create = (VkImageCreateInfo) {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .flags = VK_IMAGE_CREATE_ALIAS_BIT | protected_flag,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = pCreateInfo->imageFormat,
      .extent = {
         .width = pCreateInfo->imageExtent.width,
         .height = pCreateInfo->imageExtent.height,
         .depth = 1,
      },
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = image_usage,
      .sharingMode = pCreateInfo->imageSharingMode,
      .queueFamilyIndexCount = queue_family_count,
      .pQueueFamilyIndices = queue_family_indices,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
   };

   if (pCreateInfo->flags & VK_SWAPCHAIN_CREATE_MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED_BIT_EXT)
      info->create.flags |= VK_IMAGE_CREATE_MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED_BIT_EXT;

   info->color_space = pCreateInfo->imageColorSpace;

   if (handle_types != 0) {
      info->ext_mem = (VkExternalMemoryImageCreateInfo) {
         .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
         .handleTypes = handle_types,
      };
      __vk_append_struct(&info->create, &info->ext_mem);
   }

   const VkImageCompressionControlEXT *sc_compr_ctrl =
      vk_find_struct_const(pCreateInfo->pNext,
                           IMAGE_COMPRESSION_CONTROL_EXT);
   if (sc_compr_ctrl != NULL) {
      info->img_compr_ctrl = *sc_compr_ctrl;
      info->img_compr_ctrl.pNext = NULL;
      info->img_compr_ctrl.pFixedRateFlags = NULL;

      if (sc_compr_ctrl->pFixedRateFlags &&
          sc_compr_ctrl->compressionControlPlaneCount > 0) {
         VkImageCompressionFixedRateFlagsEXT *fixed_rate_flags =
            vk_alloc(&chain->alloc,
                     sizeof(*fixed_rate_flags) *
                     sc_compr_ctrl->compressionControlPlaneCount,
                     8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
         if (!fixed_rate_flags)
            goto err_oom;

         memcpy(fixed_rate_flags, sc_compr_ctrl->pFixedRateFlags,
                sizeof(*fixed_rate_flags) *
                sc_compr_ctrl->compressionControlPlaneCount);
         info->img_compr_fixed_rate_flags = fixed_rate_flags;
         info->img_compr_ctrl.pFixedRateFlags = fixed_rate_flags;
      }

      __vk_append_struct(&info->create, &info->img_compr_ctrl);
   }

   info->wsi = (struct wsi_image_create_info) {
      .sType = VK_STRUCTURE_TYPE_WSI_IMAGE_CREATE_INFO_MESA,
   };
   __vk_append_struct(&info->create, &info->wsi);

   if (pCreateInfo->flags & VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR) {
      info->create.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT |
                            VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;

      const VkImageFormatListCreateInfo *format_list_in =
         vk_find_struct_const(pCreateInfo->pNext,
                              IMAGE_FORMAT_LIST_CREATE_INFO);

      assume(format_list_in && format_list_in->viewFormatCount > 0);

      const uint32_t view_format_count = format_list_in->viewFormatCount;
      VkFormat *view_formats =
         vk_alloc(&chain->alloc, sizeof(VkFormat) * view_format_count,
                  8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
      if (!view_formats)
         goto err_oom;

      ASSERTED bool format_found = false;
      for (uint32_t i = 0; i < format_list_in->viewFormatCount; i++) {
         if (pCreateInfo->imageFormat == format_list_in->pViewFormats[i])
            format_found = true;
         view_formats[i] = format_list_in->pViewFormats[i];
      }
      assert(format_found);

      info->format_list = (VkImageFormatListCreateInfo) {
         .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO,
         .viewFormatCount = view_format_count,
         .pViewFormats = view_formats,
      };
      __vk_append_struct(&info->create, &info->format_list);
   }

   info->usage2 = (VkImageUsageFlags2CreateInfoKHR) {
      .sType = VK_STRUCTURE_TYPE_IMAGE_USAGE_FLAGS_2_CREATE_INFO_KHR,
      .usage = image_usage,
   };

   __vk_append_struct(&info->create, &info->usage2);

   return VK_SUCCESS;

err_oom:
   wsi_destroy_image_info(chain, info);
   return VK_ERROR_OUT_OF_HOST_MEMORY;
}

void
wsi_destroy_image_info(const struct wsi_swapchain *chain,
                       struct wsi_image_info *info)
{
   if (info->create.pQueueFamilyIndices != NULL) {
      vk_free(&chain->alloc, (void *)info->create.pQueueFamilyIndices);
      info->create.pQueueFamilyIndices = NULL;
   }
   if (info->format_list.pViewFormats != NULL) {
      vk_free(&chain->alloc, (void *)info->format_list.pViewFormats);
      info->format_list.pViewFormats = NULL;
   }
   if (info->img_compr_fixed_rate_flags != NULL) {
      vk_free(&chain->alloc, info->img_compr_fixed_rate_flags);
      info->img_compr_fixed_rate_flags = NULL;
   }
   if (info->drm_mod_list.pDrmFormatModifiers != NULL) {
      vk_free(&chain->alloc, (void *)info->drm_mod_list.pDrmFormatModifiers);
      info->drm_mod_list.pDrmFormatModifiers = NULL;
   }
   if (info->modifier_props != NULL) {
      vk_free(&chain->alloc, info->modifier_props);
      info->modifier_props = NULL;
   }
}

VkResult
wsi_create_image(const struct wsi_swapchain *chain,
                 const struct wsi_image_info *info,
                 struct wsi_image *image)
{
   const struct wsi_device *wsi = chain->wsi;
   VkResult result;

   memset(image, 0, sizeof(*image));

#ifndef _WIN32
   image->dma_buf_fd = -1;
   for (uint32_t i = 0; i < WSI_ES_COUNT; i++)
      image->explicit_sync[i].fd = -1;
#endif

   result = wsi->CreateImage(chain->device, &info->create,
                             &chain->alloc, &image->image);
   if (result != VK_SUCCESS)
      goto fail;

   result = info->create_mem(chain, info, image);
   if (result != VK_SUCCESS)
      goto fail;

   result = wsi->BindImageMemory(chain->device, image->image,
                                 image->memory, 0);
   if (result != VK_SUCCESS)
      goto fail;

   if (info->finish_create) {
      result = info->finish_create(chain, info, image);
      if (result != VK_SUCCESS)
         goto fail;
   }

   if (info->explicit_sync) {
#if HAVE_LIBDRM
      result = wsi_create_image_explicit_sync_drm(chain, image);
      if (result != VK_SUCCESS)
         goto fail;
#else
      result = VK_ERROR_FEATURE_NOT_PRESENT;
      goto fail;
#endif
   }

   return VK_SUCCESS;

fail:
   wsi_destroy_image(chain, image);
   return result;
}

/**
 * Creates the timestamp-query command buffers for the end of rendering, that
 * will be used to report QUEUE_COMPLETE timestamp for EXT_present_timing and
 * to compute the presentMargin of VkPastPresentationTimingGOOGLE.
 *
 * Unless the swapchain is blitting, we don't know what queue family a Present
 * will happen on.  So we make a timestamp command buffer for each so they're
 * ready to go at present time.
 */
VkResult
wsi_image_init_timestamp(const struct wsi_swapchain *chain,
                         struct wsi_image *image)
{
   const struct wsi_device *wsi = chain->wsi;
   VkResult result;
   /* Set up command buffer to get timestamp info */

   result = wsi->CreateQueryPool(
      chain->device,
      &(const VkQueryPoolCreateInfo){
         .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
         .queryType = VK_QUERY_TYPE_TIMESTAMP,
         .queryCount = 1,
      },
      NULL,
      &image->query_pool);

   if (result != VK_SUCCESS)
      goto fail;

   image->query_pool_busy = 0;

   uint32_t family_count = chain->blit.queue ? 1 : wsi->queue_family_count;

   if (!image->timestamp_cmd_buffers) {
      image->timestamp_cmd_buffers =
         vk_zalloc(&chain->alloc, sizeof(VkCommandBuffer) * family_count, 8,
                  VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
      if (!image->timestamp_cmd_buffers)
         return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   for (uint32_t i = 0; i < family_count; i++) {
      /* We can only use timestamps on a queue that reports timestamp bits != 0.
       * Since we don't consider device timestamp wrapping in this implementation (unclear how that would ever work),
       * only report queue done where timestamp bits == 64. */
      if (!chain->cmd_pools[i])
         continue;

      result = wsi->AllocateCommandBuffers(
         chain->device,
         &(const VkCommandBufferAllocateInfo){
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .pNext = NULL,
            .commandPool = chain->cmd_pools[i],
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
         }, &image->timestamp_cmd_buffers[i]);

      if (result != VK_SUCCESS)
         goto fail;

      wsi->BeginCommandBuffer(
         image->timestamp_cmd_buffers[i],
         &(VkCommandBufferBeginInfo) {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
         });

      if (!wsi->has_host_query_reset) {
         wsi->CmdResetQueryPool(image->timestamp_cmd_buffers[i],
                                image->query_pool,
                                0, 1);
      }

      wsi->CmdWriteTimestamp(image->timestamp_cmd_buffers[i],
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             image->query_pool,
                             0);

      wsi->EndCommandBuffer(image->timestamp_cmd_buffers[i]);
   }

   return VK_SUCCESS;
fail:
   return result;
}

void
wsi_destroy_image(const struct wsi_swapchain *chain,
                  struct wsi_image *image)
{
   const struct wsi_device *wsi = chain->wsi;

#ifndef _WIN32
   if (image->dma_buf_fd >= 0)
      close(image->dma_buf_fd);
#endif

   if (image->explicit_sync[WSI_ES_ACQUIRE].semaphore) {
#if HAVE_LIBDRM
      wsi_destroy_image_explicit_sync_drm(chain, image);
#endif
   }

   if (image->cpu_map != NULL) {
      wsi->UnmapMemory(chain->device, image->blit.buffer != VK_NULL_HANDLE ?
                                      image->blit.memory : image->memory);
   }

   if (image->blit.cmd_buffers) {
      int cmd_buffer_count =
         chain->blit.queue != NULL ? 1 : wsi->queue_family_count;

      for (uint32_t i = 0; i < cmd_buffer_count; i++) {
         if (!chain->cmd_pools[i])
            continue;
         wsi->FreeCommandBuffers(chain->device, chain->cmd_pools[i],
                                 1, &image->blit.cmd_buffers[i]);
      }
      vk_free(&chain->alloc, image->blit.cmd_buffers);
   }

   wsi->DestroyQueryPool(chain->device, image->query_pool, NULL);

   if (image->timestamp_cmd_buffers) {
      uint32_t family_count = chain->blit.queue ? 1 : wsi->queue_family_count;
      for (uint32_t i = 0; i < family_count; i++) {
         if (image->timestamp_cmd_buffers[i]) {
            wsi->FreeCommandBuffers(chain->device, chain->cmd_pools[i],
                                    1, &image->timestamp_cmd_buffers[i]);
         }
      }
      vk_free(&chain->alloc, image->timestamp_cmd_buffers);
   }

   wsi->FreeMemory(chain->device, image->memory, &chain->alloc);
   wsi->DestroyImage(chain->device, image->image, &chain->alloc);
   wsi->DestroyImage(chain->device, image->blit.image, &chain->alloc);
   wsi->FreeMemory(chain->device, image->blit.memory, &chain->alloc);
   wsi->DestroyBuffer(chain->device, image->blit.buffer, &chain->alloc);
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice physicalDevice,
                                       uint32_t queueFamilyIndex,
                                       VkSurfaceKHR _surface,
                                       VkBool32 *pSupported)
{
   VK_FROM_HANDLE(vk_physical_device, device, physicalDevice);
   ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, _surface);
   struct wsi_device *wsi_device = device->wsi_device;
   struct wsi_interface *iface = wsi_device->wsi[surface->platform];

   VkResult res = iface->get_support(surface, wsi_device,
                                     queueFamilyIndex, pSupported);
   if (res == VK_SUCCESS) {
      bool blit = (wsi_device->queue_supports_blit & BITFIELD64_BIT(queueFamilyIndex)) != 0;
      *pSupported = (bool)*pSupported && blit;
   }

   return res;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetPhysicalDeviceSurfaceCapabilitiesKHR(
   VkPhysicalDevice physicalDevice,
   VkSurfaceKHR _surface,
   VkSurfaceCapabilitiesKHR *pSurfaceCapabilities)
{
   VK_FROM_HANDLE(vk_physical_device, device, physicalDevice);
   ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, _surface);
   struct wsi_device *wsi_device = device->wsi_device;
   struct wsi_interface *iface = wsi_device->wsi[surface->platform];

   VkSurfaceCapabilities2KHR caps2 = {
      .sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR,
   };

   VkResult result = iface->get_capabilities2(surface, wsi_device, NULL, &caps2);

   if (result == VK_SUCCESS)
      *pSurfaceCapabilities = caps2.surfaceCapabilities;

   return result;
}

static void
wsi_surface_capabilities_add_present_stages(const struct wsi_device *wsi_device,
                                            VkPresentTimingSurfaceCapabilitiesEXT *present_timing)
{
   if (wsi_device->queue_supports_blit & wsi_device->queue_supports_timestamps) {
      /* Make sure the implementation is capable of calibrating timestamps. */
      if (wsi_device->GetPhysicalDeviceCalibrateableTimeDomainsKHR && wsi_device->GetCalibratedTimestampsKHR) {
         VkTimeDomainKHR domains[64];
         uint32_t count = ARRAY_SIZE(domains);
         wsi_device->GetPhysicalDeviceCalibrateableTimeDomainsKHR(wsi_device->pdevice, &count, domains);

         bool supports_device = false, supports_monotonic = false, supports_monotonic_raw = false;

         for (uint32_t i = 0; i < count; i++) {
            if (domains[i] == VK_TIME_DOMAIN_DEVICE_KHR)
               supports_device = true;
            else if (domains[i] == VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR)
               supports_monotonic = true;
            else if (domains[i] == VK_TIME_DOMAIN_CLOCK_MONOTONIC_RAW_KHR)
               supports_monotonic_raw = true;
         }

         /* Current present timing implementations do not use anything outside these.
          * QPC might be relevant for Dozen at some point, but for now, we only consider Linux-centric
          * platforms for present timing. */
         if (supports_device && supports_monotonic && supports_monotonic_raw)
            present_timing->presentStageQueries |= VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT;
      }
   }
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetPhysicalDeviceSurfaceCapabilities2KHR(
   VkPhysicalDevice physicalDevice,
   const VkPhysicalDeviceSurfaceInfo2KHR *pSurfaceInfo,
   VkSurfaceCapabilities2KHR *pSurfaceCapabilities)
{
   VK_FROM_HANDLE(vk_physical_device, device, physicalDevice);
   ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, pSurfaceInfo->surface);
   struct wsi_device *wsi_device = device->wsi_device;
   struct wsi_interface *iface = wsi_device->wsi[surface->platform];

   VkResult vr = iface->get_capabilities2(surface, wsi_device, pSurfaceInfo->pNext,
                                          pSurfaceCapabilities);
   if (vr != VK_SUCCESS)
      return vr;

   VkPresentTimingSurfaceCapabilitiesEXT *present_timing =
         vk_find_struct(pSurfaceCapabilities, PRESENT_TIMING_SURFACE_CAPABILITIES_EXT);

   if (present_timing && present_timing->presentTimingSupported) {
      wsi_surface_capabilities_add_present_stages(wsi_device, present_timing);
      if (!(present_timing->presentStageQueries & VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT)) {
         /* CTS and proposal document assert that QUEUE_OPERATIONS_END must be supported. */
         present_timing->presentTimingSupported = VK_FALSE;
         present_timing->presentAtAbsoluteTimeSupported = VK_FALSE;
         present_timing->presentAtRelativeTimeSupported = VK_FALSE;
         present_timing->presentStageQueries = 0;
      }
   }

   return vr;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetPhysicalDeviceSurfaceCapabilities2EXT(
   VkPhysicalDevice physicalDevice,
   VkSurfaceKHR _surface,
   VkSurfaceCapabilities2EXT *pSurfaceCapabilities)
{
   VK_FROM_HANDLE(vk_physical_device, device, physicalDevice);
   ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, _surface);
   struct wsi_device *wsi_device = device->wsi_device;
   struct wsi_interface *iface = wsi_device->wsi[surface->platform];

   assert(pSurfaceCapabilities->sType ==
          VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_EXT);

   struct wsi_surface_supported_counters counters = {
      .sType = VK_STRUCTURE_TYPE_WSI_SURFACE_SUPPORTED_COUNTERS_MESA,
      .pNext = pSurfaceCapabilities->pNext,
      .supported_surface_counters = 0,
   };

   VkSurfaceCapabilities2KHR caps2 = {
      .sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR,
      .pNext = &counters,
   };

   VkResult result = iface->get_capabilities2(surface, wsi_device, NULL, &caps2);

   if (result == VK_SUCCESS) {
      VkSurfaceCapabilities2EXT *ext_caps = pSurfaceCapabilities;
      VkSurfaceCapabilitiesKHR khr_caps = caps2.surfaceCapabilities;

      ext_caps->minImageCount = khr_caps.minImageCount;
      ext_caps->maxImageCount = khr_caps.maxImageCount;
      ext_caps->currentExtent = khr_caps.currentExtent;
      ext_caps->minImageExtent = khr_caps.minImageExtent;
      ext_caps->maxImageExtent = khr_caps.maxImageExtent;
      ext_caps->maxImageArrayLayers = khr_caps.maxImageArrayLayers;
      ext_caps->supportedTransforms = khr_caps.supportedTransforms;
      ext_caps->currentTransform = khr_caps.currentTransform;
      ext_caps->supportedCompositeAlpha = khr_caps.supportedCompositeAlpha;
      ext_caps->supportedUsageFlags = khr_caps.supportedUsageFlags;
      ext_caps->supportedSurfaceCounters = counters.supported_surface_counters;
   }

   return result;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice physicalDevice,
                                       VkSurfaceKHR _surface,
                                       uint32_t *pSurfaceFormatCount,
                                       VkSurfaceFormatKHR *pSurfaceFormats)
{
   VK_FROM_HANDLE(vk_physical_device, device, physicalDevice);
   ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, _surface);
   struct wsi_device *wsi_device = device->wsi_device;
   struct wsi_interface *iface = wsi_device->wsi[surface->platform];

   return iface->get_formats(surface, wsi_device,
                             pSurfaceFormatCount, pSurfaceFormats);
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetPhysicalDeviceSurfaceFormats2KHR(VkPhysicalDevice physicalDevice,
                                        const VkPhysicalDeviceSurfaceInfo2KHR * pSurfaceInfo,
                                        uint32_t *pSurfaceFormatCount,
                                        VkSurfaceFormat2KHR *pSurfaceFormats)
{
   VK_FROM_HANDLE(vk_physical_device, device, physicalDevice);
   ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, pSurfaceInfo->surface);
   struct wsi_device *wsi_device = device->wsi_device;
   struct wsi_interface *iface = wsi_device->wsi[surface->platform];

   VkResult result = iface->get_formats2(surface, wsi_device, pSurfaceInfo->pNext,
                                         pSurfaceFormatCount, pSurfaceFormats);

   if (result != VK_SUCCESS && result != VK_INCOMPLETE)
      return result;

   if (pSurfaceFormats &&
       device->supported_extensions.EXT_image_compression_control) {
      for (uint32_t i = 0; i < *pSurfaceFormatCount; i++) {
         VkImageCompressionPropertiesEXT *compression_props =
            vk_find_struct(pSurfaceFormats[i].pNext,
                           IMAGE_COMPRESSION_PROPERTIES_EXT);
         if (!compression_props)
            continue;

         VkPhysicalDeviceImageFormatInfo2 image_format_info = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
            .format = pSurfaceFormats[i].surfaceFormat.format,
            .type = VK_IMAGE_TYPE_2D,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
         };

         VkImageFormatProperties2 image_format_props = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,
            .pNext = compression_props,
         };
         VkResult format_result =
            wsi_device->GetPhysicalDeviceImageFormatProperties2(wsi_device->pdevice,
                                                                &image_format_info,
                                                                &image_format_props);
         if (format_result == VK_ERROR_OUT_OF_HOST_MEMORY ||
             format_result == VK_ERROR_OUT_OF_DEVICE_MEMORY)
            return format_result;
      }
   }

   return result;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice physicalDevice,
                                            VkSurfaceKHR _surface,
                                            uint32_t *pPresentModeCount,
                                            VkPresentModeKHR *pPresentModes)
{
   VK_FROM_HANDLE(vk_physical_device, device, physicalDevice);
   ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, _surface);
   struct wsi_device *wsi_device = device->wsi_device;
   struct wsi_interface *iface = wsi_device->wsi[surface->platform];

   return iface->get_present_modes(surface, wsi_device, pPresentModeCount,
                                   pPresentModes);
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetPhysicalDevicePresentRectanglesKHR(VkPhysicalDevice physicalDevice,
                                          VkSurfaceKHR _surface,
                                          uint32_t *pRectCount,
                                          VkRect2D *pRects)
{
   VK_FROM_HANDLE(vk_physical_device, device, physicalDevice);
   ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, _surface);
   struct wsi_device *wsi_device = device->wsi_device;
   struct wsi_interface *iface = wsi_device->wsi[surface->platform];

   return iface->get_present_rectangles(surface, wsi_device,
                                        pRectCount, pRects);
}

/* VK_GOOGLE_display_timing */
VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetRefreshCycleDurationGOOGLE(VkDevice _device,
                                  VkSwapchainKHR _swapchain,
                                  VkRefreshCycleDurationGOOGLE *pDisplayTimingProperties)
{
   VK_FROM_HANDLE(wsi_swapchain, swapchain, _swapchain);
   VK_FROM_HANDLE(vk_device, device, _device);

   if (!swapchain->present_timing.active ||
       !device->enabled_extensions.GOOGLE_display_timing)
      return VK_ERROR_UNKNOWN;

   mtx_lock(&swapchain->present_timing.lock);
   pDisplayTimingProperties->refreshDuration = swapchain->present_timing.refresh_duration;
   mtx_unlock(&swapchain->present_timing.lock);

   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetPastPresentationTimingGOOGLE(VkDevice _device,
                                    VkSwapchainKHR _swapchain,
                                    uint32_t *pPresentationTimingCount,
                                    VkPastPresentationTimingGOOGLE *pPresentationTimings)
{
   VK_FROM_HANDLE(wsi_swapchain, swapchain, _swapchain);
   VkResult vr = VK_SUCCESS;

   if (!swapchain->present_timing.active || !swapchain->present_timing.google_timing_mode)
      return VK_ERROR_UNKNOWN;

   if (swapchain->poll_timing_request)
      swapchain->poll_timing_request(swapchain);

   mtx_lock(&swapchain->present_timing.lock);

   uint32_t done_count = 0;
   for (uint32_t i = 0; i < swapchain->present_timing.timings_count; i++) {
      if (swapchain->present_timing.timings[i].complete)
         done_count++;
      else
         break;
   }

   /* We don't remove timing info from queue until it is consumed. */
   if (!pPresentationTimings) {
      *pPresentationTimingCount = done_count;
      mtx_unlock(&swapchain->present_timing.lock);
      return VK_SUCCESS;
   }

   VK_OUTARRAY_MAKE_TYPED(VkPastPresentationTimingGOOGLE, timings, pPresentationTimings,
                          pPresentationTimingCount);

   uint32_t new_timings_count = 0;
   bool stop_timing_removal = false;

   for (uint32_t i = 0; i < swapchain->present_timing.timings_count; i++) {
      struct wsi_presentation_timing *in_timing = &swapchain->present_timing.timings[i];
      VkPastPresentationTimingGOOGLE *timing = NULL;

      /* As in wsi_GetPastPresentationTimingEXT, a record that does not fit stays queued. */
      if (in_timing->complete && !stop_timing_removal)
         timing = vk_outarray_next_typed(VkPastPresentationTimingGOOGLE, &timings);

      if (!timing) {
         /* Keep output ordered to be compliant without having to re-sort every time.
          * Queue depth for timestamps is expected to be small. */
         swapchain->present_timing.timings[new_timings_count++] = swapchain->present_timing.timings[i];
         stop_timing_removal = true;
         continue;
      }

      /* For consistency with VK_EXT_present_timing approach: In some odd cases,
       * completions can happen out of order, and CTS tests that completion times
       * for IMMEDIATE/MAILBOX are monotonic. We always retire in-order, so this is fine.
       */
      if (in_timing->complete_time) {
         in_timing->complete_time = MAX2(in_timing->complete_time,
                                         swapchain->present_timing.minimum_complete_time + 1);
         swapchain->present_timing.minimum_complete_time = in_timing->complete_time;
      }

      timing->presentID = in_timing->present_id;
      timing->desiredPresentTime = in_timing->target_time;
      timing->actualPresentTime = in_timing->complete_time;
      timing->earliestPresentTime = in_timing->earliest_present_time;
      timing->presentMargin = in_timing->present_margin;
   }

   swapchain->present_timing.timings_count = new_timings_count;
   vr = vk_outarray_status(&timings);

   /* This function is fully atomic within implementation, so have to be thread safe. */
   mtx_unlock(&swapchain->present_timing.lock);
   return vr;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_CreateSwapchainKHR(VkDevice _device,
                       const VkSwapchainCreateInfoKHR *pCreateInfo,
                       const VkAllocationCallbacks *pAllocator,
                       VkSwapchainKHR *pSwapchain)
{
   MESA_TRACE_FUNC();
   VK_FROM_HANDLE(vk_device, device, _device);
   ICD_FROM_HANDLE(VkIcdSurfaceBase, surface, pCreateInfo->surface);
   struct wsi_device *wsi_device = device->physical->wsi_device;
   struct wsi_interface *iface = wsi_device->force_headless_swapchain ?
      wsi_device->wsi[VK_ICD_WSI_PLATFORM_HEADLESS] :
      wsi_device->wsi[surface->platform];
   const VkAllocationCallbacks *alloc;
   struct wsi_swapchain *swapchain;

   if (pAllocator)
     alloc = pAllocator;
   else
     alloc = &device->alloc;

   VkSwapchainCreateInfoKHR info = *pCreateInfo;

   if (wsi_device->force_swapchain_to_currentExtent) {
      VkSurfaceCapabilities2KHR caps2 = {
         .sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR,
      };
      iface->get_capabilities2(surface, wsi_device, NULL, &caps2);

      /* 0xffffffff (UINT32_MAX) indicates that the surface has no intrinsic extent, so the size of the
       * surface will be the size of the swapchain. In this case, overriding the swapchain size makes
       * no sense.
       */
      if (caps2.surfaceCapabilities.currentExtent.width != UINT32_MAX)
         info.imageExtent = caps2.surfaceCapabilities.currentExtent;
   }

   /* Ignore DEFERRED_MEMORY_ALLOCATION_BIT. Would require deep plumbing to be able to take advantage of it.
    * bool deferred_allocation = pCreateInfo->flags & VK_SWAPCHAIN_CREATE_DEFERRED_MEMORY_ALLOCATION_BIT_EXT;
    */

   /* MESA_VK_WSI_CREATE_LOG=1 (diagnostics): the create info and its pNext
    * chain, before and after the platform's create_swapchain. */
   const bool create_log = debug_get_bool_option("MESA_VK_WSI_CREATE_LOG", false);
   if (create_log) {
      char chain_str[256] = "";
      int o = 0;
      vk_foreach_struct_const(stype, ext, info.pNext) {
         if (o < (int)sizeof(chain_str))
            o += snprintf(chain_str + o, sizeof(chain_str) - o, " %d", stype);
         (void)ext;
      }
      mesa_logi("wsi: CreateSwapchain enter platform=%d minImages=%u format=%d "
                "extent=%ux%u usage=0x%x mode=%d flags=0x%x old=%p pNext:%s",
                surface->platform, info.minImageCount, info.imageFormat,
                info.imageExtent.width, info.imageExtent.height,
                info.imageUsage, info.presentMode, info.flags,
                (void *)(uintptr_t)info.oldSwapchain, chain_str);
   }

   VkResult result = iface->create_swapchain(surface, _device, wsi_device,
                                             &info, alloc,
                                             &swapchain);
   if (create_log)
      mesa_logi("wsi: CreateSwapchain platform create result=%d", result);
   if (result != VK_SUCCESS)
      return result;

   swapchain->fences = vk_zalloc(alloc,
                                 sizeof (*swapchain->fences) * swapchain->image_count,
                                 sizeof (*swapchain->fences),
                                 VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!swapchain->fences) {
      swapchain->destroy(swapchain, alloc);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   if (swapchain->present_wait_enabled) {
      assert(wsi_device->has_present_wait);
      const VkSemaphoreTypeCreateInfo type_info = {
         .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
         .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
      };

      const VkSemaphoreCreateInfo sem_info = {
         .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
         .pNext = &type_info,
         .flags = 0,
      };

      /* We assume here that a driver exposing present_wait also exposes VK_KHR_timeline_semaphore. */
      result = wsi_device->CreateSemaphore(_device, &sem_info, alloc, &swapchain->present_id_timeline);
      if (result != VK_SUCCESS) {
         swapchain->destroy(swapchain, alloc);
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      }
   }

   if (swapchain->blit.queue != NULL) {
      swapchain->blit.semaphores = vk_zalloc(alloc,
                                         sizeof (*swapchain->blit.semaphores) * swapchain->image_count,
                                         sizeof (*swapchain->blit.semaphores),
                                         VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
      if (!swapchain->blit.semaphores) {
         swapchain->destroy(swapchain, alloc);
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      }
   }

   *pSwapchain = wsi_swapchain_to_handle(swapchain);

   if ((pCreateInfo->flags & VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT) ||
       device->enabled_extensions.GOOGLE_display_timing) {
      swapchain->present_timing.active = true;
      mtx_init(&swapchain->present_timing.lock, 0);

      if (swapchain->present_timing.supported_query_stages & VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT) {
         for (uint32_t i = 0; i < swapchain->image_count; i++) {
            struct wsi_image *image = swapchain->get_wsi_image(swapchain, i);
            result = wsi_image_init_timestamp(swapchain, image);
            if (result != VK_SUCCESS) {
               swapchain->destroy(swapchain, alloc);
               return result;
            }
         }
      }

      if (swapchain->poll_early_refresh) {
         /* If we can query the display directly, we should report something reasonable on first query
          * before we even present the first time. */
         uint64_t interval;
         uint64_t refresh_ns = swapchain->poll_early_refresh(swapchain, &interval);
         if (refresh_ns) {
            swapchain->present_timing.refresh_duration = refresh_ns;
            swapchain->present_timing.refresh_interval = interval;
            swapchain->present_timing.refresh_counter++;
         }
      }

      if (!(pCreateInfo->flags & VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT)) {
         /* Set up fixed size timing history queue for GOOGLE_display_timing.
          * Use 60 as the minimum size that the only known desktop implementation
          * of this extension (the Khronos MoltenVK Vulkan ICD for macOS) to date
          * uses since many years. We allocate more if the client uses many swapchain
          * images, to allow for efficient time-stamped "burst presentation" of a large
          * batch of prerendered swapchain images.
          */
         result = wsi_SetSwapchainPresentTimingQueueSizeEXT(_device, *pSwapchain,
                                                            MAX2(60, swapchain->image_count));
         if (result != VK_SUCCESS) {
            swapchain->destroy(swapchain, alloc);
            return result;
         }

         /* Timing history queue shall work in google timing mode, as ringbuffer. */
         swapchain->present_timing.google_timing_mode = true;
      }
   }

   return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL
wsi_DestroySwapchainKHR(VkDevice _device,
                        VkSwapchainKHR _swapchain,
                        const VkAllocationCallbacks *pAllocator)
{
   MESA_TRACE_FUNC();
   VK_FROM_HANDLE(vk_device, device, _device);
   VK_FROM_HANDLE(wsi_swapchain, swapchain, _swapchain);
   const VkAllocationCallbacks *alloc;

   if (!swapchain)
      return;

   if (pAllocator)
     alloc = pAllocator;
   else
     alloc = &device->alloc;

   swapchain->destroy(swapchain, alloc);
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_ReleaseSwapchainImagesKHR(VkDevice _device,
                              const VkReleaseSwapchainImagesInfoKHR *pReleaseInfo)
{
   VK_FROM_HANDLE(wsi_swapchain, swapchain, pReleaseInfo->swapchain);

   for (uint32_t i = 0; i < pReleaseInfo->imageIndexCount; i++) {
      uint32_t index = pReleaseInfo->pImageIndices[i];
      assert(index < swapchain->image_count);
      struct wsi_image *image = swapchain->get_wsi_image(swapchain, index);
      assert(image->acquired);
      image->acquired = false;
   }

   VkResult result = swapchain->release_images(swapchain,
                                               pReleaseInfo->imageIndexCount,
                                               pReleaseInfo->pImageIndices);

   if (result != VK_SUCCESS)
      return result;

   if (swapchain->wsi->set_memory_ownership) {
      for (uint32_t i = 0; i < pReleaseInfo->imageIndexCount; i++) {
         uint32_t image_index = pReleaseInfo->pImageIndices[i];
         VkDeviceMemory mem = swapchain->get_wsi_image(swapchain, image_index)->memory;
         swapchain->wsi->set_memory_ownership(swapchain->device, mem, false);
      }
   }

   return VK_SUCCESS;
}

static uint64_t
wsi_swapchain_present_convert_device_to_cpu(struct wsi_swapchain *chain,
                                            uint64_t device_timestamp,
                                            bool is_nanoseconds_scaled)
{
   if (device_timestamp == 0)
      return 0;

   /* This is only relevant if application is requesting that QUEUE_DONE present stage
    * is used as target time domain (targetTimeDomainPresentStage). */

   /* We have already made sure that the implementation supports these. */
   const VkCalibratedTimestampInfoKHR infos[2] = {
      {
         .sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR,
         .timeDomain = VK_TIME_DOMAIN_DEVICE_KHR,
      },
      {
         .sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR,
         .timeDomain = chain->present_timing.time_domain,
      },
   };

   uint64_t timestamps[2];
   uint64_t max_deviation;

   /* Ignore target time if this fails for whatever reason. */
   if (chain->wsi->GetCalibratedTimestampsKHR(chain->device, 2, infos, timestamps, &max_deviation) != VK_SUCCESS)
      return 0;

   if (is_nanoseconds_scaled) {
      /* PRESENT_STAGE_LOCAL_EXT is in terms of nanoseconds, so we don't scale that. */
      assert(chain->wsi->timestamp_bits == 64);
      timestamps[0] = (uint64_t)((double)chain->wsi->timestamp_period * (double)timestamps[0]);
      int64_t device_delta_ns = (int64_t)device_timestamp - (int64_t)timestamps[0];
      uint64_t target_timestamp = timestamps[1] + device_delta_ns;
      return target_timestamp;
   } else {
      int64_t ticks_delta = util_mask_sign_extend(device_timestamp - timestamps[0], chain->wsi->timestamp_bits);
      uint64_t adjusted = (uint64_t)((double)timestamps[1] + (double)ticks_delta * chain->wsi->timestamp_period);
      return adjusted;
   }
}

static bool
wsi_swapchain_present_timing_sample_query_pool(struct wsi_swapchain *chain,
                                               struct wsi_presentation_timing *timing,
                                               struct wsi_image *image,
                                               uint64_t upper_bound,
                                               bool want_host_timedomain)
{
   /* Application can query for stages which are not supported. We need to return 0 here. */
   if (!(timing->requested_feedback & VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT) ||
       !(chain->present_timing.supported_query_stages & VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT))
      return true;

   /* The GPU really should be done by now, and we should be able to read the timestamp,
    * but it's possible that the present was discarded and we have a 0 timestamp here for the present.
    * In this case, we should not block to wait on the queue dispatch timestamp. */
   uint64_t queue_ts;

   if (chain->wsi->GetQueryPoolResults(chain->device, image->query_pool, 0, 1, sizeof(uint64_t),
                                       &queue_ts, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
      /* This is still reported in nanoseconds.
       * If timestampBits == 64, we don't have to consider wrapping, and we can hand an unperturbed timestamp to application.
       * If < 64, it's unsafe to let application do any math on it, so we have to normalize it to same time domain
       * as host. This will lead to double calibration error, but nothing we can do about it.
       */

      if (!want_host_timedomain && chain->wsi->timestamp_bits == 64)
         timing->queue_done_time = (uint64_t)((double)queue_ts * (double)chain->wsi->timestamp_period);
      else
         timing->queue_done_time = wsi_swapchain_present_convert_device_to_cpu(chain, queue_ts, false);

      if (want_host_timedomain && timing->queue_done_time > upper_bound)
         timing->queue_done_time = upper_bound;

      return true;
   } else {
      return false;
   }
}

static void
wsi_swapchain_present_timing_notify_recycle_locked(struct wsi_swapchain *chain,
                                                   struct wsi_image *image)
{
   assert(chain->present_timing.active);

   for (size_t i = 0; i < chain->present_timing.timings_count; i++) {
      if (chain->present_timing.timings[i].image == image) {
         /* A different present takes ownership of the image's query pool index now. */
         chain->present_timing.timings[i].image = NULL;
         chain->present_timing.timings[i].queue_done_time = 0;

         /* We waited on progress fence, so the timestamp query is guaranteed to be done. */
         wsi_swapchain_present_timing_sample_query_pool(chain, &chain->present_timing.timings[i], image, 0, false);
         break;
      }
   }
}

static VkResult wsi_common_allocate_timing_request(
      struct wsi_swapchain *swapchain, const VkPresentTimingInfoEXT *timing,
      uint64_t present_id, struct wsi_image *image)
{
   VkResult vr = VK_SUCCESS;
   mtx_lock(&swapchain->present_timing.lock);

   if (swapchain->present_timing.timings_count >= swapchain->present_timing.timings_capacity) {
      if (!swapchain->present_timing.google_timing_mode) {
         /* VK_EXT_present_timing "growing queue until selectable max capacity" semantics. */
         vr = VK_ERROR_PRESENT_TIMING_QUEUE_FULL_EXT;
         goto err;
      } else {
         /* VK_GOOGLE_display_timing "fifo buffer growing to fixed max capacity" semantics. Shift
          * all elements one slot down, to push out oldest "fifo" entry and make room at the end.
          */
         memmove(&swapchain->present_timing.timings[0], &swapchain->present_timing.timings[1],
                 sizeof(swapchain->present_timing.timings[0]) * (swapchain->present_timing.timings_capacity - 1));
         swapchain->present_timing.timings_count--;
      }
   }

   /* It's possible that wsi_swapchain_present_timing_notify_completion needs to block on a query.
    * This can only happen in rare situations on native X11 in windowed mode when transitioning from FLIP to COPY.
    *
    * To avoid temporarily blocking progress of QueuePresentKHR which would manifest as a stutter,
    * we will drop the present timing lock while waiting for the query to complete.
    *
    * When we hit this code path we have already waited for the fence,
    * so the actual time we block here is infinitesimal. At the same time the fence is signaled,
    * the query pool should get signaled too, and we expect the blocking operation completes immediately as well.
    * We just spin here to avoid a race condition
    * where this thread clobbers the query pool before the present thread has a chance to complete its blocking wait.
    * A full condition variable was considered a bit overkill to deal with this very rare edge case.
    */
   while (p_atomic_read(&image->query_pool_busy)) {}

   wsi_swapchain_present_timing_notify_recycle_locked(swapchain, image);

   struct wsi_presentation_timing *wsi_timing =
         &swapchain->present_timing.timings[swapchain->present_timing.timings_count++];

   memset(wsi_timing, 0, sizeof(*wsi_timing));
   wsi_timing->serial = ++swapchain->present_timing.serial;
   wsi_timing->target_time = timing->targetTime;
   wsi_timing->present_id = present_id;

   /* It is allowed to ask for more stages than is supported, but we need to ignore them later. */
   wsi_timing->requested_feedback = timing->presentStageQueries;

   wsi_timing->image = image;

   /* Allows timestamp queries to fail if GPU is not done with current submission.
    * Resetting on queue will not work. */
   if (swapchain->wsi->has_host_query_reset && image->query_pool)
      swapchain->wsi->ResetQueryPoolEXT(swapchain->device, image->query_pool, 0, 1);

   /* Ignore the time domain since we have a static domain. */

err:
   mtx_unlock(&swapchain->present_timing.lock);
   return vr;
}

static void
wsi_google_display_timing_process(struct wsi_swapchain *chain,
                                    struct wsi_presentation_timing *wsi_timing,
                                    uint64_t timestamp,
                                    uint64_t refresh_duration)
{
   uint64_t render_time = wsi_timing->queue_done_time ? wsi_timing->queue_done_time : timestamp;
   uint64_t estimated_margin_cycles = refresh_duration ? (timestamp - render_time) / refresh_duration : 0;
   uint64_t earliest_time = timestamp - estimated_margin_cycles * refresh_duration;

   /* Use the presentation mode to figure out when the image could have been
    * displayed. It couldn't have been displayed before the previous image, so
    * use that as a lower bound possible_frame. If we're in a vsync'ed FIFO mode,
    * then it couldn't have been displayed before one frame *after* the previous image.
    */
   uint64_t possible_frame = chain->present_timing.latest_present_time;

   switch (chain->present_mode) {
      case VK_PRESENT_MODE_FIFO_KHR:
      case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
      case VK_PRESENT_MODE_FIFO_LATEST_READY_KHR:
      case VK_PRESENT_MODE_MAILBOX_KHR:
         possible_frame += refresh_duration;
         break;
      default:
         break;
   }

   earliest_time = MAX2(earliest_time, possible_frame);

   /* Theoretically impossible, but small errors in refresh_duration and other
    * timestamp noise may just make it possible, if if just only by a few nsecs.
    */
   earliest_time = MIN2(earliest_time, timestamp);

   wsi_timing->earliest_present_time = earliest_time;
   wsi_timing->present_margin = earliest_time - render_time;
}

static struct wsi_presentation_timing *
wsi_swapchain_find_present_timing_serial_locked(struct wsi_swapchain *chain, uint64_t timing_serial)
{
   for (size_t i = 0; i < chain->present_timing.timings_count; i++)
      if (chain->present_timing.timings[i].serial == timing_serial)
         return &chain->present_timing.timings[i];
   return NULL;
}

void
wsi_swapchain_present_timing_notify_completion(struct wsi_swapchain *chain,
                                               uint64_t timing_serial,
                                               uint64_t timestamp,
                                               struct wsi_image *image)
{
   assert(chain->present_timing.active);
   mtx_lock(&chain->present_timing.lock);

   struct wsi_presentation_timing *timings = wsi_swapchain_find_present_timing_serial_locked(chain, timing_serial);

   /* Prevent re-processing old records if same timing_serial is passed in multiple times. This
    * is prep for future work and a safe-guard that should not get hit in the current state of
    * things.
    */
   if (timings && !timings->complete) {
      timings->complete_time = timestamp;

      /* It's possible that QueuePresentKHR already handled the queue done timestamp for us,
       * since the image was recycled before presentation could fully complete.
       * In this case, we no longer own the timestamp query pool index, so just skip. */

      if (timings->image == image) {
         timings->queue_done_time = 0;

         bool success = wsi_swapchain_present_timing_sample_query_pool(
            chain, timings, image, timestamp, chain->present_timing.google_timing_mode);

         if (!success) {
            /* This can happen on native X11 in windowed mode in some cases.
             * We try to mitigate this effect as much as possible, but transitions between FLIP and COPY can trigger this.
             * While returning a 0 timestamp in this situation should be legal in EXT_present_timing,
             * it likely is not compatible with GOOGLE_display_timing, and if we can get the timestamp,
             * we should go the extra mile to not surprise applications. */
            p_atomic_set(&image->query_pool_busy, 1);
            mtx_unlock(&chain->present_timing.lock);

            /* Block until the GPU is done. We cannot block on the present fence,
             * since we would violate external-sync rules. */
            uint64_t dummy_ts;
            chain->wsi->GetQueryPoolResults(
               chain->device, image->query_pool, 0, 1, sizeof(uint64_t),
               &dummy_ts, sizeof(uint64_t),
               VK_QUERY_RESULT_WAIT_BIT | VK_QUERY_RESULT_64_BIT);

            /* Need to release this before taking the present lock since QueuePresentKHR() might
             * be spinning on this while holding the present timing lock. */
            p_atomic_set(&image->query_pool_busy, 0);

            /* wsi_common_allocate_timing_request can be unblocked in this window and complete the timestamp query. */
            mtx_lock(&chain->present_timing.lock);

            /* After retaking the lock, the struct might have moved around, but it cannot have been removed. */
            timings = wsi_swapchain_find_present_timing_serial_locked(chain, timing_serial);
            assert(timings);

            if (timings->image == image) {
               /* If this still fails somehow, then something has gone very wrong, and we just let the 0 result through. */
               wsi_swapchain_present_timing_sample_query_pool(
                  chain, timings, image, timestamp, chain->present_timing.google_timing_mode);
            }
         }

         timings->image = NULL;
      }

      /* Compute additional fields needed for GOOGLE_display_timing. */
      if (chain->present_timing.google_timing_mode)
         wsi_google_display_timing_process(chain, timings, timestamp, chain->present_timing.refresh_duration);

      /* Don't mark the present complete until we have properly observed the timing. */
      timings->complete = VK_TRUE;
   }

   /* Keep track of timestamp of latest presented frame, regardless if it was a
    * timing extension timed present, or a standard one. Needed for GOOGLE_display_timing.
    */
   chain->present_timing.latest_present_time = timestamp;

   mtx_unlock(&chain->present_timing.lock);
}

void
wsi_swapchain_present_timing_update_refresh_rate(struct wsi_swapchain *chain,
                                                 uint64_t refresh_duration,
                                                 uint64_t refresh_interval,
                                                 int minimum_delta_for_update)
{
   mtx_lock(&chain->present_timing.lock);

   int64_t duration_delta = llabs((int64_t)refresh_duration - (int64_t)chain->present_timing.refresh_duration);
   int64_t interval_delta = llabs((int64_t)refresh_interval - (int64_t)chain->present_timing.refresh_interval);

   /* When the refresh rate is an estimate, the value may fluctuate slightly frame to frame,
    * don't spam refresh counter updates unless there is a meaningful delta.
    * Applications that use absolute timings are expected to recalibrate based on feedback. */
   if (duration_delta > minimum_delta_for_update || interval_delta > minimum_delta_for_update ||
       chain->present_timing.refresh_counter == 0) {
      /* We'll report this updated refresh counter in feedback,
       * so that application knows to requery the refresh rate. */
      chain->present_timing.refresh_counter++;
      chain->present_timing.refresh_duration = refresh_duration;
      chain->present_timing.refresh_interval = refresh_interval;
   }

   mtx_unlock(&chain->present_timing.lock);
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetPastPresentationTimingEXT(
      VkDevice                                    device,
      const VkPastPresentationTimingInfoEXT*      pPastPresentationTimingInfo,
      VkPastPresentationTimingPropertiesEXT*      pPastPresentationTimingProperties)
{
   VK_FROM_HANDLE(wsi_swapchain, swapchain, pPastPresentationTimingInfo->swapchain);
   VkResult vr = VK_SUCCESS;
   bool out_of_order = (pPastPresentationTimingInfo->flags &
         VK_PAST_PRESENTATION_TIMING_ALLOW_OUT_OF_ORDER_RESULTS_BIT_EXT) != 0;

   if (!swapchain->present_timing.active || swapchain->present_timing.google_timing_mode)
      return VK_ERROR_UNKNOWN;

   if (swapchain->poll_timing_request)
      swapchain->poll_timing_request(swapchain);

   mtx_lock(&swapchain->present_timing.lock);

   pPastPresentationTimingProperties->timingPropertiesCounter = swapchain->present_timing.refresh_counter;
   pPastPresentationTimingProperties->timeDomainsCounter = 1;

   /* This implementation always returns results in-order, so can ignore the out-of-order flag.
    * TODO: Honor the partial results flag. */

   uint32_t done_count = 0;
   for (uint32_t i = 0; i < swapchain->present_timing.timings_count; i++) {
      /* If different presents request different kinds of state, we may get completion out of order.
       * If flag is not set, we cannot report frame N until we have completed all frames M < N. */
      if (swapchain->present_timing.timings[i].complete)
         done_count++;
      else if (!out_of_order)
         break;
   }

   /* We don't remove timing info from queue until it is consumed. */
   if (!pPastPresentationTimingProperties->pPresentationTimings) {
      pPastPresentationTimingProperties->presentationTimingCount = done_count;
      mtx_unlock(&swapchain->present_timing.lock);
      return VK_SUCCESS;
   }

   VK_OUTARRAY_MAKE_TYPED(VkPastPresentationTimingEXT, timings,
                          pPastPresentationTimingProperties->pPresentationTimings,
                          &pPastPresentationTimingProperties->presentationTimingCount);

   uint32_t new_timings_count = 0;
   bool stop_timing_removal = false;

   for (uint32_t i = 0; i < swapchain->present_timing.timings_count; i++) {
      struct wsi_presentation_timing *in_timing = &swapchain->present_timing.timings[i];
      VkPastPresentationTimingEXT *timing = NULL;

      /* Only a record written out frees its slot. A complete record that does not fit stays
       * queued for a later call, and the outarray reports VK_INCOMPLETE for it. */
      if (in_timing->complete && !stop_timing_removal)
         timing = vk_outarray_next_typed(VkPastPresentationTimingEXT, &timings);

      if (!timing) {
         /* Keep output ordered to be compliant without having to re-sort every time.
          * Queue depth for timestamps is expected to be small. */
         swapchain->present_timing.timings[new_timings_count++] = swapchain->present_timing.timings[i];
         if (!out_of_order)
            stop_timing_removal = true;
         continue;
      }

      /* In some odd cases, completions can happen out of order,
       * and CTS tests that completion times for IMMEDIATE/MAILBOX are monotonic.
       * We always retire in-order, so this is fine. */
      if (in_timing->queue_done_time) {
         /* CTS questionably checks that timing is strictly increasing in places.
          * Bumping times by one nanosecond works around this.
          * In practice, the only scenario where this happens is when
          * there is calibration jitter or multiple images are retired
          * at exact same time due to MAILBOX/IMMEDIATE. */
         in_timing->queue_done_time = MAX2(in_timing->queue_done_time,
            swapchain->present_timing.minimum_queue_done_time + 1);
         swapchain->present_timing.minimum_queue_done_time = in_timing->queue_done_time;
      }

      if (in_timing->complete_time) {
         in_timing->complete_time = MAX2(in_timing->complete_time,
            swapchain->present_timing.minimum_complete_time + 1);
         swapchain->present_timing.minimum_complete_time = in_timing->complete_time;
      }

      timing->targetTime = swapchain->present_timing.timings[i].target_time;
      timing->presentId = in_timing->present_id;
      timing->timeDomain = VK_TIME_DOMAIN_PRESENT_STAGE_LOCAL_EXT;
      timing->timeDomainId = 0;
      timing->reportComplete = in_timing->complete;

      /* No INCOMPLETE is reported here. Failures are silent.
       * However, application already knows upper bound for stage count based on the query,
       * so this should never fail. */

      /* CTS expects that presentStageCount is overwritten (from 0 to something), not checked as an upper bound.
       * VUID 12230 and 12231 require that presentStageCount is conservatively allocated.
       * However, given the VUs, this is invalid usage. */
      timing->presentStageCount = UINT32_MAX;

      VK_OUTARRAY_MAKE_TYPED(VkPresentStageTimeEXT, stages, timing->pPresentStages, &timing->presentStageCount);

      if (in_timing->requested_feedback & VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT) {
         vk_outarray_append_typed(VkPresentStageTimeEXT, &stages, stage) {
            stage->stage = VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT;
            stage->time = in_timing->queue_done_time;
         }
      }

      /* CTS expects that we are able to return something for all stages, even if they are not supported. */
      static const VkPresentStageFlagBitsEXT candidate_stages[] = {
         VK_PRESENT_STAGE_REQUEST_DEQUEUED_BIT_EXT,
         VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT,
         VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_VISIBLE_BIT_EXT,
      };

      for (int stage_index = 0; stage_index < ARRAY_SIZE(candidate_stages); stage_index++) {
         bool requested = (in_timing->requested_feedback & candidate_stages[stage_index]) != 0;
         bool supported = (swapchain->present_timing.supported_query_stages & candidate_stages[stage_index]) != 0;

         if (requested) {
            vk_outarray_append_typed(VkPresentStageTimeEXT, &stages, stage) {
               stage->stage = candidate_stages[stage_index];
               /* It is expected that implementation will only expose one timing value. */
               stage->time = supported ? in_timing->complete_time : 0;
            }
         }
      }
   }

   swapchain->present_timing.timings_count = new_timings_count;
   vr = vk_outarray_status(&timings);

   /* This function is fully atomic within implementation, so have to be thread safe. */
   mtx_unlock(&swapchain->present_timing.lock);
   return vr;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetSwapchainTimeDomainPropertiesEXT(
      VkDevice                                    device,
      VkSwapchainKHR                              swapchain_,
      VkSwapchainTimeDomainPropertiesEXT*         pSwapchainTimeDomainProperties,
      uint64_t*                                   pTimeDomainsCounter)
{
   /* We don't change time domains. Everything is static. */
   if (pTimeDomainsCounter)
      *pTimeDomainsCounter = 1;

   /* This style is a bit goofy and doesn't map cleanly to anything. */
   if (!pSwapchainTimeDomainProperties->pTimeDomainIds && !pSwapchainTimeDomainProperties->pTimeDomains) {
      pSwapchainTimeDomainProperties->timeDomainCount = 1;
      return VK_SUCCESS;
   } else if (pSwapchainTimeDomainProperties->timeDomainCount == 0) {
      return VK_INCOMPLETE;
   }

   /* The proposal document requires that this domain is supported, but the spec does not make that clear.
    * CTS also tests that. */
   pSwapchainTimeDomainProperties->timeDomainCount = 1;
   if (pSwapchainTimeDomainProperties->pTimeDomains)
      *pSwapchainTimeDomainProperties->pTimeDomains = VK_TIME_DOMAIN_PRESENT_STAGE_LOCAL_EXT;
   if (pSwapchainTimeDomainProperties->pTimeDomainIds)
      *pSwapchainTimeDomainProperties->pTimeDomainIds = 0;

   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetSwapchainTimingPropertiesEXT(
      VkDevice                                    device,
      VkSwapchainKHR                              swapchain_,
      VkSwapchainTimingPropertiesEXT*             pSwapchainTimingProperties,
      uint64_t*                                   pSwapchainTimingPropertiesCounter)
{
   VK_FROM_HANDLE(wsi_swapchain, swapchain, swapchain_);

   mtx_lock(&swapchain->present_timing.lock);
   /* If we don't have data yet (i.e., counter is 0), should return VK_NOT_READY.
    * CTS does not like that however, so just return VK_SUCCESS. */
   pSwapchainTimingProperties->refreshInterval = swapchain->present_timing.refresh_interval;
   pSwapchainTimingProperties->refreshDuration = swapchain->present_timing.refresh_duration;
   if (pSwapchainTimingPropertiesCounter)
      *pSwapchainTimingPropertiesCounter = swapchain->present_timing.refresh_counter;
   mtx_unlock(&swapchain->present_timing.lock);
   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_SetSwapchainPresentTimingQueueSizeEXT(
      VkDevice                                    device,
      VkSwapchainKHR                              swapchain_,
      uint32_t                                    size)
{
   VK_FROM_HANDLE(wsi_swapchain, swapchain, swapchain_);
   assert(swapchain->present_timing.active);
   VkResult vr = VK_SUCCESS;

   mtx_lock(&swapchain->present_timing.lock);

   if (size < swapchain->present_timing.timings_count) {
      vr = VK_NOT_READY;
      goto error;
   }

   if (size > swapchain->present_timing.timings_capacity) {
      void *new_ptr = vk_realloc(&swapchain->alloc, swapchain->present_timing.timings,
                 sizeof(*swapchain->present_timing.timings) * size, 8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
      if (new_ptr) {
         swapchain->present_timing.timings = new_ptr;
         swapchain->present_timing.timings_capacity = size;
      } else {
         vr = VK_ERROR_OUT_OF_HOST_MEMORY;
         goto error;
      }
   } else {
      swapchain->present_timing.timings_capacity = size;
   }

error:
   mtx_unlock(&swapchain->present_timing.lock);
   return vr;
}

VkDeviceMemory
wsi_common_get_memory(VkSwapchainKHR _swapchain, uint32_t index)
{
   VK_FROM_HANDLE(wsi_swapchain, swapchain, _swapchain);
   assert(index < swapchain->image_count);
   return swapchain->get_wsi_image(swapchain, index)->memory;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetSwapchainImagesKHR(VkDevice device,
                          VkSwapchainKHR _swapchain,
                          uint32_t *pSwapchainImageCount,
                          VkImage *pSwapchainImages)
{
   MESA_TRACE_FUNC();
   VK_FROM_HANDLE(wsi_swapchain, swapchain, _swapchain);
   VK_OUTARRAY_MAKE_TYPED(VkImage, images, pSwapchainImages, pSwapchainImageCount);

   for (uint32_t i = 0; i < swapchain->image_count; i++) {
      vk_outarray_append_typed(VkImage, &images, image) {
         *image = swapchain->get_wsi_image(swapchain, i)->image;
      }
   }

   return vk_outarray_status(&images);
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_AcquireNextImageKHR(VkDevice _device,
                        VkSwapchainKHR swapchain,
                        uint64_t timeout,
                        VkSemaphore semaphore,
                        VkFence fence,
                        uint32_t *pImageIndex)
{
   MESA_TRACE_FUNC();
   VK_FROM_HANDLE(vk_device, device, _device);

   const VkAcquireNextImageInfoKHR acquire_info = {
      .sType = VK_STRUCTURE_TYPE_ACQUIRE_NEXT_IMAGE_INFO_KHR,
      .swapchain = swapchain,
      .timeout = timeout,
      .semaphore = semaphore,
      .fence = fence,
      .deviceMask = 0,
   };

   return device->dispatch_table.AcquireNextImage2KHR(_device, &acquire_info,
                                                      pImageIndex);
}

static VkResult
wsi_signal_semaphore_for_image(struct vk_device *device,
                               const struct wsi_swapchain *chain,
                               const struct wsi_image *image,
                               VkSemaphore _semaphore)
{
   if (device->physical->supported_sync_types == NULL)
      return VK_SUCCESS;

   VK_FROM_HANDLE(vk_semaphore, semaphore, _semaphore);

   vk_semaphore_reset_temporary(device, semaphore);

#ifdef HAVE_LIBDRM
   VkResult result = chain->image_info.explicit_sync ?
      wsi_create_sync_for_image_syncobj(chain, image,
                                        VK_SYNC_FEATURE_GPU_WAIT,
                                        &semaphore->temporary) :
      wsi_create_sync_for_dma_buf_wait(chain, image,
                                       VK_SYNC_FEATURE_GPU_WAIT,
                                       &semaphore->temporary);
   if (result != VK_ERROR_FEATURE_NOT_PRESENT)
      return result;
#endif

   return vk_sync_create(device, &vk_sync_dummy_type,
                         0 /* flags */, 0 /* initial_value */,
                         &semaphore->temporary);
}

static VkResult
wsi_signal_fence_for_image(struct vk_device *device,
                           const struct wsi_swapchain *chain,
                           const struct wsi_image *image,
                           VkFence _fence)
{
   if (device->physical->supported_sync_types == NULL)
      return VK_SUCCESS;

   VK_FROM_HANDLE(vk_fence, fence, _fence);

   vk_fence_reset_temporary(device, fence);

#ifdef HAVE_LIBDRM
   VkResult result = chain->image_info.explicit_sync ?
      wsi_create_sync_for_image_syncobj(chain, image,
                                        VK_SYNC_FEATURE_CPU_WAIT,
                                        &fence->temporary) :
      wsi_create_sync_for_dma_buf_wait(chain, image,
                                       VK_SYNC_FEATURE_CPU_WAIT,
                                       &fence->temporary);
   if (result != VK_ERROR_FEATURE_NOT_PRESENT)
      return result;
#endif

   return vk_sync_create(device, &vk_sync_dummy_type,
                         0 /* flags */, 0 /* initial_value */,
                         &fence->temporary);
}

VkResult
wsi_common_acquire_next_image2(const struct wsi_device *wsi,
                               VkDevice _device,
                               const VkAcquireNextImageInfoKHR *pAcquireInfo,
                               uint32_t *pImageIndex)
{
   VK_FROM_HANDLE(wsi_swapchain, swapchain, pAcquireInfo->swapchain);
   VK_FROM_HANDLE(vk_device, device, _device);

   VkResult result = swapchain->acquire_next_image(swapchain, pAcquireInfo,
                                                   pImageIndex);
   if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
      return result;
   struct wsi_image *image =
      swapchain->get_wsi_image(swapchain, *pImageIndex);

   image->acquired = true;

   if (pAcquireInfo->semaphore != VK_NULL_HANDLE) {
      VkResult signal_result =
         wsi_signal_semaphore_for_image(device, swapchain, image,
                                        pAcquireInfo->semaphore);
      if (signal_result != VK_SUCCESS)
         return signal_result;
   }

   if (pAcquireInfo->fence != VK_NULL_HANDLE) {
      VkResult signal_result =
         wsi_signal_fence_for_image(device, swapchain, image,
                                    pAcquireInfo->fence);
      if (signal_result != VK_SUCCESS)
         return signal_result;
   }

   if (wsi->set_memory_ownership)
      wsi->set_memory_ownership(swapchain->device, image->memory, true);

   return result;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_AcquireNextImage2KHR(VkDevice _device,
                         const VkAcquireNextImageInfoKHR *pAcquireInfo,
                         uint32_t *pImageIndex)
{
   MESA_TRACE_FUNC();
   VK_FROM_HANDLE(vk_device, device, _device);

   return wsi_common_acquire_next_image2(device->physical->wsi_device,
                                         _device, pAcquireInfo, pImageIndex);
}

static VkResult
handle_trace(struct vk_queue *queue, struct vk_device *device,
             uint32_t current_frame)
{
   struct vk_instance *instance = device->physical->instance;
   if (!instance->trace_mode)
      return VK_SUCCESS;

   simple_mtx_lock(&device->trace_mtx);

   bool frame_trigger = device->current_frame == instance->trace_frame;

   bool file_trigger = false;
#ifndef _WIN32
   if (instance->trace_trigger_file && access(instance->trace_trigger_file, W_OK) == 0) {
      if (unlink(instance->trace_trigger_file) == 0) {
         file_trigger = true;
      } else {
         /* Do not enable tracing if we cannot remove the file,
          * because by then we'll trace every frame ... */
         fprintf(stderr, "Could not remove trace trigger file, ignoring\n");
      }
   }
#endif

   VkResult result = VK_SUCCESS;
   if (frame_trigger || file_trigger || device->trace_hotkey_trigger)
      result = device->capture_trace(vk_queue_to_handle(queue));

   device->trace_hotkey_trigger = false;

   simple_mtx_unlock(&device->trace_mtx);

   return result;
}

/* You can treat this like vkQueueSubmit2() except that it doesn't obey the
 * implicit ordering of submits to queues.  Instead, each submit needs
 * explicit semaphores to ensure ordering.
 */
static VkResult
wsi_queue_submit2_unordered(const struct wsi_device *wsi,
                            struct vk_queue *queue,
                            const VkSubmitInfo2 *info,
                            uint32_t fence_count,
                            const VkFence *fences)
{
   if (!wsi->disable_unordered_submits &&
       info->commandBufferInfoCount == 0 &&
       queue->base.device->copy_sync_payloads != NULL) {
      /* This helper is unordered so if there are no command buffers, we can
       * just signal the signal semaphores and fences with the wait semaphores
       * and skip the queue entirely.
       */
      return vk_device_copy_semaphore_payloads(queue->base.device,
                                               info->waitSemaphoreInfoCount,
                                               info->pWaitSemaphoreInfos,
                                               info->signalSemaphoreInfoCount,
                                               info->pSignalSemaphoreInfos,
                                               fence_count, fences);
   }

   VkResult result = wsi->QueueSubmit2(vk_queue_to_handle(queue), 1, info,
                                       fence_count > 0 ? fences[0]
                                                       : VK_NULL_HANDLE);
   if (result != VK_SUCCESS)
      return result;

   for (uint32_t i = 1; i < fence_count; i++) {
      const VkSubmitInfo2 submit_info = {
         .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
      };
      result = wsi->QueueSubmit2(vk_queue_to_handle(queue),
                                 1, &submit_info, fences[i]);
      if (result != VK_SUCCESS)
         return result;
   }

   return VK_SUCCESS;
}

struct wsi_image_signal_info {
   uint64_t present_id;
   uint32_t semaphore_count;
   VkSemaphoreSubmitInfo semaphore_infos[2];
   uint32_t fence_count;
   VkFence fences[2];
};

static void
wsi_image_signal_info_init(struct wsi_image_signal_info *info)
{
   memset(info, 0, sizeof(*info));
}

static void
wsi_image_signal_info_add_semaphore(struct wsi_image_signal_info *info,
                                    VkSemaphoreSubmitInfo sem_info)
{
   assert(info->semaphore_count < ARRAY_SIZE(info->semaphore_infos));
   info->semaphore_infos[info->semaphore_count++] = sem_info;
}

static void
wsi_image_signal_info_add_fence(struct wsi_image_signal_info *info,
                                VkFence fence)
{
   assert(info->fence_count < ARRAY_SIZE(info->fences));
   info->fences[info->fence_count++] = fence;
}

VkResult
wsi_common_queue_present(const struct wsi_device *wsi,
                         struct vk_queue *queue,
                         const VkPresentInfoKHR *pPresentInfo)
{
   struct vk_device *dev = queue->base.device;
   uint32_t current_frame = p_atomic_fetch_add(&dev->current_frame, 1);
   VkResult final_result = handle_trace(queue, dev, current_frame);

   STACK_ARRAY(VkResult, results, pPresentInfo->swapchainCount);
   for (uint32_t i = 0; i < pPresentInfo->swapchainCount; i++)
      results[i] = VK_SUCCESS;

   /* First, do the throttle waits, creating the throttle fences if needed */
   for (uint32_t i = 0; i < pPresentInfo->swapchainCount; i++) {
      VK_FROM_HANDLE(wsi_swapchain, swapchain, pPresentInfo->pSwapchains[i]);
      uint32_t image_index = pPresentInfo->pImageIndices[i];

      if (swapchain->fences[image_index] == VK_NULL_HANDLE) {
         const VkFenceCreateInfo fence_info = {
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .pNext = NULL,
         };
         results[i] = wsi->CreateFence(vk_device_to_handle(dev), &fence_info,
                                       &swapchain->alloc,
                                       &swapchain->fences[image_index]);
         if (results[i] != VK_SUCCESS)
            continue;
      } else {
         MESA_TRACE_SCOPE("throttle");
         results[i] = wsi->WaitForFences(vk_device_to_handle(dev),
                                         1, &swapchain->fences[image_index],
                                         true, ~0ull);
         if (results[i] != VK_SUCCESS)
            continue;

         results[i] = wsi->ResetFences(vk_device_to_handle(dev),
                                       1, &swapchain->fences[image_index]);
         if (results[i] != VK_SUCCESS)
            continue;
      }
   }

   /* Gather up all the semaphores we need to wait on */
   STACK_ARRAY(VkSemaphoreSubmitInfo, semaphore_wait_infos,
               pPresentInfo->waitSemaphoreCount);
   for (uint32_t i = 0; i < pPresentInfo->waitSemaphoreCount; i++) {
      semaphore_wait_infos[i] = (VkSemaphoreSubmitInfo) {
         .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
         .semaphore = pPresentInfo->pWaitSemaphores[i],
         /* From the Vulkan 1.4.325 spec:
          *
          *    "Semaphore Waiting
          *
          *    In the case of vkQueueSubmit, the second synchronization scope
          *    is limited to operations on the pipeline stages determined by
          *    the destination stage mask specified by the corresponding
          *    element of pWaitDstStageMask. In the case of vkQueueSubmit2,
          *    the second synchronization scope is limited to the pipeline
          *    stage specified by VkSemaphoreSubmitInfo::stageMask."
          *
          * So the stageMask controls not what we're waiting on but who on
          * this queue is waiting.  Since we only ever either submit nothing
          * or submit a blit, the only thing that needs to block on the wait
          * semaphores are blits (which are transfer ops) and other semaphores
          * and fences.  Therefore, it's safe to always use TRANSFER_BIT as
          * long as we use it for all the semaphore ops on queues (to ensure
          * transitivity).
          */
         .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
      };
   }

   const VkPresentIdKHR *present_ids =
      vk_find_struct_const(pPresentInfo->pNext, PRESENT_ID_KHR);
   const VkPresentId2KHR *present_ids2 =
      vk_find_struct_const(pPresentInfo->pNext, PRESENT_ID_2_KHR);
   const VkSwapchainPresentFenceInfoKHR *present_fence_info =
      vk_find_struct_const(pPresentInfo->pNext, SWAPCHAIN_PRESENT_FENCE_INFO_KHR);
   const VkPresentTimingsInfoEXT *present_timings_info =
         vk_find_struct_const(pPresentInfo->pNext, PRESENT_TIMINGS_INFO_EXT);
   const VkPresentTimesInfoGOOGLE *present_times_info =
         vk_find_struct_const(pPresentInfo->pNext, PRESENT_TIMES_INFO_GOOGLE);

   bool needs_timing_command_buffer = false;

   if ((present_timings_info && present_timings_info->pTimingInfos) ||
       dev->enabled_extensions.GOOGLE_display_timing) {
      /* If we fail a present due to full queue, it's a little unclear from
       * spec if we should treat it as OUT_OF_DATE or OUT_OF_HOST_MEMORY for
       * purposes of signaling. Validation layers and at least one other implementation
       * in the wild seems to treat it as OUT_OF_DATE, so do that. */
      for (uint32_t i = 0; i < pPresentInfo->swapchainCount; i++) {
         uint64_t present_id = 0;
         VkPresentTimingInfoEXT google_timing_info = { 0 };
         const VkPresentTimingInfoEXT *info = NULL;
         VK_FROM_HANDLE(wsi_swapchain, swapchain, pPresentInfo->pSwapchains[i]);
         if (results[i] != VK_SUCCESS || !swapchain->set_timing_request)
            continue;

         assert(swapchain->present_timing.active);

         if (swapchain->present_timing.google_timing_mode) {
            info = &google_timing_info;

            if (present_times_info && present_times_info->pTimes) {
               const VkPresentTimeGOOGLE *present_time = &present_times_info->pTimes[i];

               /* presentID is only used when reporting back timings. */
               present_id = present_time->presentID;

               /* All other fields in google_timing_info beyond the following must be zero. */
               google_timing_info.targetTime = present_time->desiredPresentTime;

               /* We don't support PIXEL_VISIBLE_BIT on any backend, so flag the output stage that is relevant.
                * Xwl would report in DEQUEUED stage currently, but the backend doesn't change its behavior
                * based on what feedback we're requesting, and GOOGLE_display_timing cannot be exposed by
                * default on any backend that's not KHR_display anyway. */
               google_timing_info.presentStageQueries = VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT |
                   VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT;
            }
         } else {
            /* VK_EXT_present_timing mode, and present_timings_info->pTimingInfos is valid. */
            info = &present_timings_info->pTimingInfos[i];
            present_id = present_ids2 ? present_ids2->pPresentIds[i] : 0;
         }

         /* Only alloc timing record if present timing feedback is requested. */
         if (info->presentStageQueries) {
            uint32_t image_index = pPresentInfo->pImageIndices[i];

            /* EXT_present_timing is defined to only work with present_id2.
            * It's only used when reporting back timings. */
            results[i] = wsi_common_allocate_timing_request(
                  swapchain, info, present_id,
                  swapchain->get_wsi_image(swapchain, image_index));
         } else {
            /* Make sure it is non-zero / incrementing, to keep wsi backends happy. */
            ++swapchain->present_timing.serial;
         }

         /* Application is responsible for allocating sufficient size here.
          * We fail with VK_ERROR_PRESENT_TIMING_QUEUE_FULL_EXT if application is bugged. */
         if (results[i] == VK_SUCCESS) {
            /* We may have to rewrite the timestamp if application requests to use timestamps
             * in terms of the QUEUE_OPERATIONS_END time domain, which is actually DEVICE. */
            uint64_t target_time = info->targetTime;

            /* If timestamp_bits < 64, we have to do time wrapping ourselves at GetPastPresentTimings time,
             * and there is nothing to do here. */
            if (info->targetTimeDomainPresentStage == VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT &&
                wsi->timestamp_bits == 64 && target_time != 0 &&
                !(info->flags & VK_PRESENT_TIMING_INFO_PRESENT_AT_RELATIVE_TIME_BIT_EXT)) {
               /* For relative, it's all nanoseconds anyway, so no need to do anything. */
               target_time = wsi_swapchain_present_convert_device_to_cpu(swapchain, target_time, true);
            }

            swapchain->set_timing_request(swapchain, &(struct wsi_image_timing_request) {
               .serial = swapchain->present_timing.serial,
               .time = target_time,
               .flags = info->flags,
               .feedback = info->presentStageQueries,
            });

            if (info->presentStageQueries & swapchain->present_timing.supported_query_stages &
                VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT) {
               /* It's not a problem if we redundantly submit timing command buffers.
                * VUID-12234 also says all swapchains in this present must have been
                * created with present timing enabled. */
               needs_timing_command_buffer = true;
            }
         }
      }
   }

   /* Gather up all the semaphores and fences we need to signal per-image */
   STACK_ARRAY(struct wsi_image_signal_info, image_signal_infos,
               pPresentInfo->swapchainCount);
   for (uint32_t i = 0; i < pPresentInfo->swapchainCount; i++) {
      VK_FROM_HANDLE(wsi_swapchain, swapchain, pPresentInfo->pSwapchains[i]);
      uint32_t image_index = pPresentInfo->pImageIndices[i];
      struct wsi_image *image =
         swapchain->get_wsi_image(swapchain, image_index);

      wsi_image_signal_info_init(&image_signal_infos[i]);

      wsi_image_signal_info_add_fence(&image_signal_infos[i],
                                      swapchain->fences[image_index]);

      if (swapchain->image_info.explicit_sync) {
         /* We will signal this acquire value ourselves when GPU work is done. */
         image->explicit_sync[WSI_ES_ACQUIRE].timeline++;
         /* The compositor will signal this value when it is done with the image. */
         image->explicit_sync[WSI_ES_RELEASE].timeline++;

         const VkSemaphoreSubmitInfo sem_info = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            .semaphore = image->explicit_sync[WSI_ES_ACQUIRE].semaphore,
            .value = image->explicit_sync[WSI_ES_ACQUIRE].timeline,
         };
         wsi_image_signal_info_add_semaphore(&image_signal_infos[i], sem_info);
      } else if (swapchain->dma_buf_semaphore != VK_NULL_HANDLE) {
         const VkSemaphoreSubmitInfo sem_info = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            .semaphore = swapchain->dma_buf_semaphore,
         };
         wsi_image_signal_info_add_semaphore(&image_signal_infos[i], sem_info);
      }

      uint64_t present_id = 0;
      if (present_ids && present_ids->pPresentIds)
         present_id = present_ids->pPresentIds[i];
      if (present_ids2 && present_ids2->pPresentIds) {
         assert(present_id == 0);
         present_id = present_ids2->pPresentIds[i];
      }
      if (present_id > 0) {
         image_signal_infos[i].present_id = present_id;

         if (swapchain->present_wait_enabled) {
            const VkSemaphoreSubmitInfo sem_info = {
               .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
               .semaphore = swapchain->present_id_timeline,
               .value = present_id,
               .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            };
            wsi_image_signal_info_add_semaphore(&image_signal_infos[i],
                                                sem_info);
         }
      }

      /* The present fence guards all client-allocated resources and GPU
       * execution that may be in use by the swapchain.  Since everything tied
       * to the swapchain itself is managed by us, this really just means the
       * execution of blits on the GPU and the client-provided wait semaphores.
       * Therefore, it's valid to signal the present fence at the end of the
       * per-image GPU work.
       */
      if (present_fence_info && present_fence_info->pFences &&
          present_fence_info->pFences[i] != VK_NULL_HANDLE) {
         wsi_image_signal_info_add_fence(&image_signal_infos[i],
                                         present_fence_info->pFences[i]);
      }
   }

   /* Wait on the semaphores from the client, do any blits on this queue, and
    * signal the per-image semaphores/fences.  If a swapchain uses a separate
    * blit queue, we just signal the blit semaphores here and wait to signal
    * the per-image semaphores and fences with the blit.
    */
   {
      STACK_ARRAY(VkCommandBufferSubmitInfo, command_buffer_infos,
                  pPresentInfo->swapchainCount * 2);
      STACK_ARRAY(VkSemaphoreSubmitInfo, signal_semaphore_infos,
                  pPresentInfo->swapchainCount *
                  ARRAY_SIZE(image_signal_infos[0].semaphore_infos));
      STACK_ARRAY(VkFence, fences,
                  pPresentInfo->swapchainCount *
                  ARRAY_SIZE(image_signal_infos[0].fences));
      uint32_t command_buffer_count = 0, signal_semaphore_count = 0, fence_count = 0;

      for (uint32_t i = 0; i < pPresentInfo->swapchainCount; i++) {
         VK_FROM_HANDLE(wsi_swapchain, swapchain, pPresentInfo->pSwapchains[i]);
         uint32_t image_index = pPresentInfo->pImageIndices[i];
         struct wsi_image *image =
            swapchain->get_wsi_image(swapchain, image_index);

         bool separate_queue_blit = swapchain->blit.type != WSI_SWAPCHAIN_NO_BLIT &&
                                    swapchain->blit.queue != NULL;

         /* For TIMING_QUEUE_FULL_EXT, ensure sync objects are signaled,
          * but don't do any real work. */
         if (results[i] == VK_ERROR_PRESENT_TIMING_QUEUE_FULL_EXT ||
               (!separate_queue_blit && results[i] == VK_SUCCESS)) {
            for (uint32_t j = 0; j < image_signal_infos[i].semaphore_count; j++) {
               signal_semaphore_infos[signal_semaphore_count++] =
                     image_signal_infos[i].semaphore_infos[j];
            }
            for (uint32_t j = 0; j < image_signal_infos[i].fence_count; j++)
               fences[fence_count++] = image_signal_infos[i].fences[j];
         }

         if (results[i] != VK_SUCCESS)
            continue;

         /* If we're blitting on another swapchain, just signal the blit
          * semaphore for now.
          */
         if (separate_queue_blit) {
            /* Create the blit semaphore if needed */
            if (swapchain->blit.semaphores[image_index] == VK_NULL_HANDLE) {
               const VkSemaphoreCreateInfo sem_info = {
                  .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
                  .pNext = NULL,
                  .flags = 0,
               };
               results[i] = wsi->CreateSemaphore(vk_device_to_handle(dev),
                                                 &sem_info,
                                                 &swapchain->alloc,
                                                 &swapchain->blit.semaphores[image_index]);
               if (results[i] != VK_SUCCESS)
                  continue;
            }

            signal_semaphore_infos[signal_semaphore_count++] = (VkSemaphoreSubmitInfo) {
               .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
               .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
               .semaphore = swapchain->blit.semaphores[image_index],
            };
            continue;
         }

         if (swapchain->blit.type != WSI_SWAPCHAIN_NO_BLIT) {
            command_buffer_infos[command_buffer_count++] = (VkCommandBufferSubmitInfo) {
               .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
               .commandBuffer =
                  image->blit.cmd_buffers[queue->queue_family_index],
            };
         }

         if (needs_timing_command_buffer) {
            command_buffer_infos[command_buffer_count++] = (VkCommandBufferSubmitInfo) {
               .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
               .commandBuffer = image->timestamp_cmd_buffers[queue->queue_family_index],
            };
         }
      }

      const VkSubmitInfo2 submit_info = {
         .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
         .waitSemaphoreInfoCount = pPresentInfo->waitSemaphoreCount,
         .pWaitSemaphoreInfos = semaphore_wait_infos,
         .commandBufferInfoCount = command_buffer_count,
         .pCommandBufferInfos = command_buffer_infos,
         .signalSemaphoreInfoCount = signal_semaphore_count,
         .pSignalSemaphoreInfos = signal_semaphore_infos,
      };
      VkResult result = wsi_queue_submit2_unordered(wsi, queue, &submit_info,
                                                    fence_count, fences);
      if (result != VK_SUCCESS) {
         /* If this failed, everything failed */
         for (uint32_t i = 0; i < pPresentInfo->swapchainCount; i++) {
            if (results[i] == VK_SUCCESS)
               results[i] = result;
         }
      }

      STACK_ARRAY_FINISH(fences);
      STACK_ARRAY_FINISH(signal_semaphore_infos);
      STACK_ARRAY_FINISH(command_buffer_infos);
   }

   /* Now do blits on any blit queues */
   for (uint32_t i = 0; i < pPresentInfo->swapchainCount; i++) {
      VK_FROM_HANDLE(wsi_swapchain, swapchain, pPresentInfo->pSwapchains[i]);
      uint32_t image_index = pPresentInfo->pImageIndices[i];
      struct wsi_image *image =
         swapchain->get_wsi_image(swapchain, image_index);

      if (results[i] != VK_SUCCESS)
         continue;

      bool separate_queue_blit = swapchain->blit.type != WSI_SWAPCHAIN_NO_BLIT &&
                                 swapchain->blit.queue != NULL;

      if (!separate_queue_blit)
         continue;

      const VkSemaphoreSubmitInfo blit_semaphore_info = {
         .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
         .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
         .semaphore = swapchain->blit.semaphores[image_index],
      };

      VkCommandBufferSubmitInfo command_buffer_infos[2];
      uint32_t command_buffer_count = 0;

      command_buffer_infos[command_buffer_count++] = (VkCommandBufferSubmitInfo) {
         .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
         .commandBuffer = image->blit.cmd_buffers[0],
      };

      if (needs_timing_command_buffer) {
         command_buffer_infos[command_buffer_count++] = (VkCommandBufferSubmitInfo) {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
            .commandBuffer = image->timestamp_cmd_buffers[0],
         };
      }

      const VkSubmitInfo2 submit_info = {
         .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
         .waitSemaphoreInfoCount = 1,
         .pWaitSemaphoreInfos = &blit_semaphore_info,
         .commandBufferInfoCount = command_buffer_count,
         .pCommandBufferInfos = command_buffer_infos,
         .signalSemaphoreInfoCount = image_signal_infos[i].semaphore_count,
         .pSignalSemaphoreInfos = image_signal_infos[i].semaphore_infos,
      };
      results[i] = wsi_queue_submit2_unordered(wsi, swapchain->blit.queue,
                                               &submit_info,
                                               image_signal_infos[i].fence_count,
                                               image_signal_infos[i].fences);
   }

   /* Finally, we can present */
   const VkPresentRegionsKHR *regions =
      vk_find_struct_const(pPresentInfo->pNext, PRESENT_REGIONS_KHR);
   const VkSwapchainPresentModeInfoKHR *present_mode_info =
      vk_find_struct_const(pPresentInfo->pNext, SWAPCHAIN_PRESENT_MODE_INFO_KHR);

   for (uint32_t i = 0; i < pPresentInfo->swapchainCount; i++) {
      VK_FROM_HANDLE(wsi_swapchain, swapchain, pPresentInfo->pSwapchains[i]);
      uint32_t image_index = pPresentInfo->pImageIndices[i];
      struct wsi_image *image =
         swapchain->get_wsi_image(swapchain, image_index);

      if (results[i] != VK_SUCCESS)
         continue;

      /* Update the present mode for this present and any subsequent present.
       * Only update the present mode when MESA_VK_WSI_PRESENT_MODE is not used.
       * We should also turn any VkSwapchainPresentModesCreateInfoEXT into a nop,
       * but none of the WSI backends use that currently. */
      if (present_mode_info && present_mode_info->pPresentModes &&
          swapchain->set_present_mode && wsi->override_present_mode == VK_PRESENT_MODE_MAX_ENUM_KHR) {
         swapchain->set_present_mode(swapchain, present_mode_info->pPresentModes[i]);
      }

      /* The app can only submit images they have acquired. */
      assert(image->acquired);
      image->acquired = false;
      image->present_serial = ++swapchain->present_serial;

      /* If we updated the signal_dma_buf semaphore, extract its syncobj and
       * attach it to the dma-buf before we present so that the present
       * implicitly syncs on it.
       */
      if (swapchain->dma_buf_semaphore != VK_NULL_HANDLE) {
#ifdef HAVE_LIBDRM
         assert(!swapchain->image_info.explicit_sync);
         results[i] = wsi_signal_dma_buf_from_semaphore(swapchain, image);
         if (results[i] != VK_SUCCESS)
            continue;
#else
         UNREACHABLE("We shouldn't have a dma-buf semaphore without libdrm");
#endif
      }

      if (wsi->sw && !swapchain->sw_fence_wait_in_present_thread) {
         results[i] = wsi->WaitForFences(vk_device_to_handle(dev),
                                         1, &swapchain->fences[image_index], true, ~0ull);
         if (results[i] != VK_SUCCESS)
            continue;
      }

      const VkPresentRegionKHR *region = NULL;
      if (regions && regions->pRegions)
         region = &regions->pRegions[i];

      results[i] = swapchain->queue_present(swapchain, image_index,
                                            image_signal_infos[i].present_id,
                                            region);
      if (results[i] != VK_SUCCESS && results[i] != VK_SUBOPTIMAL_KHR)
         continue;

      if (wsi->set_memory_ownership) {
         VkDeviceMemory mem = swapchain->get_wsi_image(swapchain, image_index)->memory;
         wsi->set_memory_ownership(swapchain->device, mem, false);
      }
   }

   for (uint32_t i = 0; i < pPresentInfo->swapchainCount; i++) {
      if (pPresentInfo->pResults != NULL)
         pPresentInfo->pResults[i] = results[i];

      /* Let the final result be our first unsuccessful result */
      if (final_result == VK_SUCCESS)
         final_result = results[i];
   }

   STACK_ARRAY_FINISH(image_signal_infos);
   STACK_ARRAY_FINISH(semaphore_wait_infos);
   STACK_ARRAY_FINISH(results);

   return final_result;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_QueuePresentKHR(VkQueue _queue, const VkPresentInfoKHR *pPresentInfo)
{
   MESA_TRACE_FUNC();
   VK_FROM_HANDLE(vk_queue, queue, _queue);

   return wsi_common_queue_present(queue->base.device->physical->wsi_device,
                                   queue, pPresentInfo);
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetDeviceGroupPresentCapabilitiesKHR(VkDevice device,
                                         VkDeviceGroupPresentCapabilitiesKHR *pCapabilities)
{
   memset(pCapabilities->presentMask, 0,
          sizeof(pCapabilities->presentMask));
   pCapabilities->presentMask[0] = 0x1;
   pCapabilities->modes = VK_DEVICE_GROUP_PRESENT_MODE_LOCAL_BIT_KHR;

   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_GetDeviceGroupSurfacePresentModesKHR(VkDevice device,
                                         VkSurfaceKHR surface,
                                         VkDeviceGroupPresentModeFlagsKHR *pModes)
{
   *pModes = VK_DEVICE_GROUP_PRESENT_MODE_LOCAL_BIT_KHR;

   return VK_SUCCESS;
}

VkResult
wsi_common_create_swapchain_image(const struct wsi_device *wsi,
                                  const VkImageCreateInfo *pCreateInfo,
                                  VkImage *pImage)
{
   const VkImageSwapchainCreateInfoKHR *swapchain_info =
      vk_find_struct_const(pCreateInfo->pNext, IMAGE_SWAPCHAIN_CREATE_INFO_KHR);
   assert(swapchain_info);

   VK_FROM_HANDLE(wsi_swapchain, chain, swapchain_info->swapchain);

#ifndef NDEBUG
   const VkImageUsageFlags2KHR image_usage = vk_image_usage_flags(pCreateInfo);
   const VkImageCreateInfo *swcInfo = &chain->image_info.create;
   assert(pCreateInfo->flags == 0);
   assert(pCreateInfo->imageType == swcInfo->imageType);
   assert(pCreateInfo->format == swcInfo->format);
   assert(pCreateInfo->extent.width == swcInfo->extent.width);
   assert(pCreateInfo->extent.height == swcInfo->extent.height);
   assert(pCreateInfo->extent.depth == swcInfo->extent.depth);
   assert(pCreateInfo->mipLevels == swcInfo->mipLevels);
   assert(pCreateInfo->arrayLayers == swcInfo->arrayLayers);
   assert(pCreateInfo->samples == swcInfo->samples);
   assert(pCreateInfo->tiling == VK_IMAGE_TILING_OPTIMAL);
   assert(!(image_usage & ~chain->image_info.usage2.usage));

   vk_foreach_struct_const(sType, ext, pCreateInfo->pNext) {
      switch (sType) {
      case VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO: {
         const VkImageFormatListCreateInfo *iflci = ext;
         const VkImageFormatListCreateInfo *swc_iflci =
            &chain->image_info.format_list;

         for (uint32_t i = 0; i < iflci->viewFormatCount; i++) {
            bool found = false;
            for (uint32_t j = 0; j < swc_iflci->viewFormatCount; j++) {
               if (iflci->pViewFormats[i] == swc_iflci->pViewFormats[j]) {
                  found = true;
                  break;
               }
            }
            assert(found);
         }
         break;
      }

      case VK_STRUCTURE_TYPE_IMAGE_SWAPCHAIN_CREATE_INFO_KHR:
         break;

      default:
         assert(!"Unsupported image create extension");
      }
   }
#endif

   return wsi->CreateImage(chain->device, &chain->image_info.create,
                           &chain->alloc, pImage);
}

VkResult
wsi_swapchain_wait_for_present_semaphore(const struct wsi_swapchain *chain,
                                         uint64_t present_id, uint64_t timeout)
{
   assert(chain->present_id_timeline);
   const VkSemaphoreWaitInfo wait_info = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
      .semaphoreCount = 1,
      .pSemaphores = &chain->present_id_timeline,
      .pValues = &present_id,
   };

   return chain->wsi->WaitSemaphores(chain->device, &wait_info, timeout);
}

uint32_t
wsi_select_memory_type(const struct wsi_device *wsi,
                       VkMemoryPropertyFlags req_props,
                       VkMemoryPropertyFlags deny_props,
                       uint32_t type_bits)
{
   assert(type_bits != 0);

   VkMemoryPropertyFlags common_props = ~0;
   u_foreach_bit(t, type_bits) {
      const VkMemoryType type = wsi->memory_props.memoryTypes[t];

      common_props &= type.propertyFlags;

      if (deny_props & type.propertyFlags)
         continue;

      if (!(req_props & ~type.propertyFlags))
         return t;
   }

   if ((deny_props & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) &&
       (common_props & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
      /* If they asked for non-device-local and all the types are device-local
       * (this is commonly true for UMA platforms), try again without denying
       * device-local types
       */
      deny_props &= ~VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
      return wsi_select_memory_type(wsi, req_props, deny_props, type_bits);
   }

   if (req_props & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) {
      req_props &= ~VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
      // fallback to coherent if cached-coherent is requested but not found
      return wsi_select_memory_type(wsi, req_props, deny_props, type_bits);
   }

   UNREACHABLE("No memory type found");
}

uint32_t
wsi_select_device_memory_type(const struct wsi_device *wsi,
                              uint32_t type_bits)
{
   return wsi_select_memory_type(wsi, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                                 0 /* deny_props */, type_bits);
}

static uint32_t
wsi_select_host_memory_type(const struct wsi_device *wsi,
                            uint32_t type_bits)
{
   VkMemoryPropertyFlags req_props = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

   if (wsi->sw)
      req_props |= VK_MEMORY_PROPERTY_HOST_CACHED_BIT;

   return wsi_select_memory_type(wsi, req_props, 0 /* deny_props */, type_bits);
}

/* Memory only this process reads, through wsi_image::cpu_map, after the
 * blit fence (no alloc_shm: no other process maps it). */
static uint32_t
wsi_select_cpu_readback_memory_type_mode(const struct wsi_device *wsi,
                                         uint32_t type_bits, bool cached_mode)
{
   if (wsi->sw && cached_mode) {
      /* The CPU reads every frame back: a cached type that needs an
       * invalidate beats an uncached coherent one, but a cached coherent
       * type beats both. */
      const VkMemoryPropertyFlags cached_coherent =
         VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
         VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
      const VkMemoryPropertyFlags cached =
         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
         VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
      u_foreach_bit(t, type_bits) {
         const VkMemoryPropertyFlags flags =
            wsi->memory_props.memoryTypes[t].propertyFlags;
         if ((flags & cached_coherent) == cached_coherent)
            return t;
      }
      u_foreach_bit(t, type_bits) {
         const VkMemoryPropertyFlags flags =
            wsi->memory_props.memoryTypes[t].propertyFlags;
         if ((flags & cached) == cached)
            return t;
      }
   }

   return wsi_select_host_memory_type(wsi, type_bits);
}

static uint32_t
wsi_select_cpu_readback_memory_type(const struct wsi_device *wsi,
                                    uint32_t type_bits)
{
   return wsi_select_cpu_readback_memory_type_mode(wsi, type_bits,
                                                   wsi->sw_cached_noncoherent);
}

static bool
wsi_memory_type_is_noncoherent(const struct wsi_device *wsi, uint32_t type)
{
   return !(wsi->memory_props.memoryTypes[type].propertyFlags &
            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
}

static void
wsi_image_free_blit_cmd_buffers(const struct wsi_swapchain *chain,
                                VkCommandBuffer *cmd_buffers)
{
   const struct wsi_device *wsi = chain->wsi;

   if (!cmd_buffers)
      return;
   const int cmd_buffer_count =
      chain->blit.queue != NULL ? 1 : wsi->queue_family_count;
   for (int i = 0; i < cmd_buffer_count; i++) {
      if (chain->cmd_pools[i] && cmd_buffers[i])
         wsi->FreeCommandBuffers(chain->device, chain->cmd_pools[i], 1,
                                 &cmd_buffers[i]);
   }
   vk_free(&chain->alloc, cmd_buffers);
}

/* 0171: move the CPU readback buffer of a buffer-blit CPU image (no
 * alloc_shm) to the cached (cached = true) or the uncached readback memory
 * type: a new buffer, memory, mapping and blit command buffers, then the
 * old ones are freed. The image must be idle (blit done, no CPU read in
 * flight, not acquired). On failure the image keeps its old buffer. */
VkResult
wsi_image_set_cpu_readback_cached(const struct wsi_swapchain *chain,
                                  struct wsi_image *image, bool cached)
{
   const struct wsi_device *wsi = chain->wsi;
   const struct wsi_image_info *info = &chain->image_info;

   if (chain->blit.type != WSI_SWAPCHAIN_BUFFER_BLIT || info->alloc_shm ||
       !image->cpu_map || image->blit.buffer == VK_NULL_HANDLE ||
       (chain->create_flags & VK_SWAPCHAIN_CREATE_PROTECTED_BIT_KHR))
      return VK_ERROR_FEATURE_NOT_PRESENT;

   const VkBuffer old_buffer = image->blit.buffer;
   const VkDeviceMemory old_memory = image->blit.memory;
   VkCommandBuffer *const old_cmd_buffers = image->blit.cmd_buffers;
   void *const old_map = image->cpu_map;
   const bool old_noncoherent = image->cpu_map_noncoherent;

   image->blit.buffer = VK_NULL_HANDLE;
   image->blit.memory = VK_NULL_HANDLE;
   image->blit.cmd_buffers = NULL;
   image->cpu_map = NULL;

   const VkBufferCreateInfo buffer_info = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = info->linear_size,
      .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   VkResult result = wsi->CreateBuffer(chain->device, &buffer_info,
                                       &chain->alloc, &image->blit.buffer);
   if (result != VK_SUCCESS)
      goto fail;

   VkMemoryRequirements reqs;
   wsi->GetBufferMemoryRequirements(chain->device, image->blit.buffer, &reqs);
   const VkMemoryDedicatedAllocateInfo dedicated_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .buffer = image->blit.buffer,
   };
   const VkMemoryAllocateInfo mem_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &dedicated_info,
      .allocationSize = reqs.size,
      .memoryTypeIndex = wsi_select_cpu_readback_memory_type_mode(
         wsi, reqs.memoryTypeBits, cached),
   };
   result = wsi->AllocateMemory(chain->device, &mem_info, &chain->alloc,
                                &image->blit.memory);
   if (result != VK_SUCCESS)
      goto fail;
   image->cpu_map_noncoherent =
      wsi_memory_type_is_noncoherent(wsi, mem_info.memoryTypeIndex);

   result = wsi->BindBufferMemory(chain->device, image->blit.buffer,
                                  image->blit.memory, 0);
   if (result == VK_SUCCESS)
      result = wsi->MapMemory(chain->device, image->blit.memory, 0,
                              VK_WHOLE_SIZE, 0, &image->cpu_map);
   if (result == VK_SUCCESS)
      result = wsi_finish_create_blit_context(chain, info, image);
   if (result != VK_SUCCESS)
      goto fail;

   wsi->UnmapMemory(chain->device, old_memory);
   wsi_image_free_blit_cmd_buffers(chain, old_cmd_buffers);
   wsi->DestroyBuffer(chain->device, old_buffer, &chain->alloc);
   wsi->FreeMemory(chain->device, old_memory, &chain->alloc);
   return VK_SUCCESS;

fail:
   wsi_image_free_blit_cmd_buffers(chain, image->blit.cmd_buffers);
   if (image->cpu_map)
      wsi->UnmapMemory(chain->device, image->blit.memory);
   wsi->DestroyBuffer(chain->device, image->blit.buffer, &chain->alloc);
   wsi->FreeMemory(chain->device, image->blit.memory, &chain->alloc);
   image->blit.buffer = old_buffer;
   image->blit.memory = old_memory;
   image->blit.cmd_buffers = old_cmd_buffers;
   image->cpu_map = old_map;
   image->cpu_map_noncoherent = old_noncoherent;
   return result;
}

void
wsi_image_invalidate_cpu_map(const struct wsi_swapchain *chain,
                             const struct wsi_image *image)
{
   if (!image->cpu_map || !image->cpu_map_noncoherent)
      return;

   const VkMappedMemoryRange range = {
      .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
      .memory = image->blit.buffer != VK_NULL_HANDLE ? image->blit.memory
                                                     : image->memory,
      .offset = 0,
      .size = VK_WHOLE_SIZE,
   };
   chain->wsi->InvalidateMappedMemoryRanges(chain->device, 1, &range);
}

VkResult
wsi_create_buffer_blit_context(const struct wsi_swapchain *chain,
                               const struct wsi_image_info *info,
                               struct wsi_image *image,
                               VkExternalMemoryHandleTypeFlags handle_types)
{
   assert(chain->blit.type == WSI_SWAPCHAIN_BUFFER_BLIT);

   const struct wsi_device *wsi = chain->wsi;
   VkResult result;

   const VkBufferUsageFlags create_flags =
      (chain->create_flags & VK_SWAPCHAIN_CREATE_PROTECTED_BIT_KHR) ?
      VK_BUFFER_CREATE_PROTECTED_BIT : 0;
   const VkExternalMemoryBufferCreateInfo buffer_external_info = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
      .pNext = NULL,
      .handleTypes = handle_types,
   };
   const VkBufferCreateInfo buffer_info = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .pNext = &buffer_external_info,
      .flags = create_flags,
      .size = info->linear_size,
      .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   result = wsi->CreateBuffer(chain->device, &buffer_info,
                              &chain->alloc, &image->blit.buffer);
   if (result != VK_SUCCESS)
      return result;

   VkMemoryRequirements reqs;
   wsi->GetBufferMemoryRequirements(chain->device, image->blit.buffer, &reqs);
   assert(reqs.size >= info->linear_size);

   struct wsi_memory_allocate_info memory_wsi_info = {
      .sType = VK_STRUCTURE_TYPE_WSI_MEMORY_ALLOCATE_INFO_MESA,
      .pNext = NULL,
      .implicit_sync = info->image_type == WSI_IMAGE_TYPE_DRM &&
                       !info->explicit_sync && !chain->dma_buf_semaphore,
      .dma_buf_sync_file = chain->dma_buf_semaphore,
   };
   VkMemoryDedicatedAllocateInfo buf_mem_dedicated_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .pNext = &memory_wsi_info,
      .image = VK_NULL_HANDLE,
      .buffer = image->blit.buffer,
   };
   VkMemoryAllocateInfo buf_mem_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &buf_mem_dedicated_info,
      .allocationSize = reqs.size,
      .memoryTypeIndex =
         info->select_blit_dst_memory_type(wsi, reqs.memoryTypeBits),
   };

   void *sw_host_ptr = NULL;
   if (info->alloc_shm)
      sw_host_ptr = info->alloc_shm(image, reqs.size);

   VkExportMemoryAllocateInfo memory_export_info;
   VkImportMemoryHostPointerInfoEXT host_ptr_info;
   if (sw_host_ptr != NULL) {
      image->blit.to_foreign_queue = true;
      host_ptr_info = (VkImportMemoryHostPointerInfoEXT) {
         .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,
         .pHostPointer = sw_host_ptr,
         .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT,
      };
      __vk_append_struct(&buf_mem_info, &host_ptr_info);
   } else if (handle_types != 0) {
      image->blit.to_foreign_queue = true;
      memory_export_info = (VkExportMemoryAllocateInfo) {
         .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
         .handleTypes = handle_types,
      };
      __vk_append_struct(&buf_mem_info, &memory_export_info);
   }

   result = wsi->AllocateMemory(chain->device, &buf_mem_info,
                                &chain->alloc, &image->blit.memory);
   if (result != VK_SUCCESS)
      return result;

   /* Only consulted when the CPU image path maps the buffer (cpu_map). */
   image->cpu_map_noncoherent =
      wsi_memory_type_is_noncoherent(wsi, buf_mem_info.memoryTypeIndex);

   result = wsi->BindBufferMemory(chain->device, image->blit.buffer,
                                  image->blit.memory, 0);
   if (result != VK_SUCCESS)
      return result;

   wsi->GetImageMemoryRequirements(chain->device, image->image, &reqs);

   const VkMemoryDedicatedAllocateInfo memory_dedicated_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .pNext = NULL,
      .image = image->image,
      .buffer = VK_NULL_HANDLE,
   };
   const VkMemoryAllocateInfo memory_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &memory_dedicated_info,
      .allocationSize = reqs.size,
      .memoryTypeIndex =
         info->select_image_memory_type(wsi, reqs.memoryTypeBits),
   };

   result = wsi->AllocateMemory(chain->device, &memory_info,
                                &chain->alloc, &image->memory);
   if (result != VK_SUCCESS)
      return result;

   image->num_planes = 1;
   image->sizes[0] = info->linear_size;
   image->row_pitches[0] = info->linear_stride;
   image->offsets[0] = 0;

   return VK_SUCCESS;
}

static void
wsi_label_cmd_buffer(const struct wsi_device *wsi, VkDevice device, VkCommandBuffer cmd_buffer, const char *name)
{
   VkDebugUtilsObjectNameInfoEXT name_info = {
      .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT,
      .pNext = NULL,
      .objectType = VK_OBJECT_TYPE_COMMAND_BUFFER,
      .objectHandle = (uintptr_t)cmd_buffer,
      .pObjectName = name,
   };

   wsi->SetDebugUtilsObjectNameEXT(device, &name_info);
}

static void
wsi_cmd_blit_image_to_buffer(VkCommandBuffer cmd_buffer,
                             const struct wsi_device *wsi,
                             const struct wsi_image_info *info,
                             struct wsi_image *image,
                             uint32_t qfi)
{
   assert(info->image_type == WSI_IMAGE_TYPE_CPU ||
          info->image_type == WSI_IMAGE_TYPE_DRM);

   VkImageMemoryBarrier img_mem_barrier = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .pNext = NULL,
      .srcAccessMask = 0,
      .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
      .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = image->image,
      .subresourceRange = {
         .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
         .baseMipLevel = 0,
         .levelCount = 1,
         .baseArrayLayer = 0,
         .layerCount = 1,
      },
   };
   wsi->CmdPipelineBarrier(cmd_buffer,
                           VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT,
                           0,
                           0, NULL,
                           0, NULL,
                           1, &img_mem_barrier);

   struct VkBufferImageCopy buffer_image_copy = {
      .bufferOffset = 0,
      .bufferRowLength = info->linear_stride /
                         vk_format_get_blocksize(info->create.format),
      .bufferImageHeight = 0,
      .imageSubresource = {
         .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
         .mipLevel = 0,
         .baseArrayLayer = 0,
         .layerCount = 1,
      },
      .imageOffset = { .x = 0, .y = 0, .z = 0 },
      .imageExtent = info->create.extent,
   };
   wsi->CmdCopyImageToBuffer(cmd_buffer,
                             image->image,
                             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             image->blit.buffer,
                             1, &buffer_image_copy);

   img_mem_barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   img_mem_barrier.dstAccessMask = 0;
   img_mem_barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   img_mem_barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

   const VkBufferMemoryBarrier buf_mem_barrier = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
      .pNext = NULL,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
      .srcQueueFamilyIndex =
         image->blit.to_foreign_queue ? qfi : VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = image->blit.to_foreign_queue
                                ? VK_QUEUE_FAMILY_FOREIGN_EXT
                                : VK_QUEUE_FAMILY_IGNORED,
      .buffer = image->blit.buffer,
      .offset = 0,
      .size = VK_WHOLE_SIZE,
   };
   wsi->CmdPipelineBarrier(cmd_buffer,
                           VK_PIPELINE_STAGE_TRANSFER_BIT,
                           image->blit.to_foreign_queue
                              ? VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT
                              : VK_PIPELINE_STAGE_HOST_BIT,
                           0,
                           0, NULL,
                           1, &buf_mem_barrier,
                           1, &img_mem_barrier);
}

static void
wsi_cmd_blit_image_to_image(VkCommandBuffer cmd_buffer,
                            const struct wsi_device *wsi,
                            const struct wsi_image_info *info,
                            struct wsi_image *image)
{
   assert(info->image_type == WSI_IMAGE_TYPE_DXGI);

   VkImageMemoryBarrier img_mem_barriers[2] = {
      {
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
         .pNext = NULL,
         .srcAccessMask = 0,
         .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
         .oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
         .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .image = image->image,
         .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
         },
      },
      {
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
         .pNext = NULL,
         .srcAccessMask = 0,
         .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
         .oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
         .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .image = image->blit.image,
         .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
         },
      },
   };
   wsi->CmdPipelineBarrier(cmd_buffer,
                           VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT,
                           0,
                           0, NULL,
                           0, NULL,
                           2, img_mem_barriers);

   const struct VkImageCopy image_copy = {
      .srcSubresource = {
         .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
         .mipLevel = 0,
         .baseArrayLayer = 0,
         .layerCount = 1,
      },
      .srcOffset = { .x = 0, .y = 0, .z = 0 },
      .dstSubresource = {
         .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
         .mipLevel = 0,
         .baseArrayLayer = 0,
         .layerCount = 1,
      },
      .dstOffset = { .x = 0, .y = 0, .z = 0 },
      .extent = info->create.extent,
   };
   wsi->CmdCopyImage(cmd_buffer,
                     image->image,
                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     image->blit.image,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     1, &image_copy);

   img_mem_barriers[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   img_mem_barriers[0].dstAccessMask = 0;
   img_mem_barriers[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   img_mem_barriers[0].newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
   img_mem_barriers[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
   img_mem_barriers[1].dstAccessMask = 0;
   img_mem_barriers[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
   img_mem_barriers[1].newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
   wsi->CmdPipelineBarrier(cmd_buffer,
                           VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                           0,
                           0, NULL,
                           0, NULL,
                           2, img_mem_barriers);
}

VkResult
wsi_finish_create_blit_context(const struct wsi_swapchain *chain,
                               const struct wsi_image_info *info,
                               struct wsi_image *image)
{
   const struct wsi_device *wsi = chain->wsi;
   VkResult result;

   int cmd_buffer_count =
      chain->blit.queue != NULL ? 1 : wsi->queue_family_count;
   image->blit.cmd_buffers =
      vk_zalloc(&chain->alloc,
                sizeof(VkCommandBuffer) * cmd_buffer_count, 8,
                VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!image->blit.cmd_buffers)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   for (uint32_t i = 0; i < cmd_buffer_count; i++) {
      if (!chain->cmd_pools[i])
         continue;

      const VkCommandBufferAllocateInfo cmd_buffer_info = {
         .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
         .pNext = NULL,
         .commandPool = chain->cmd_pools[i],
         .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
         .commandBufferCount = 1,
      };
      VkCommandBuffer cmd_buffer;
      result = wsi->AllocateCommandBuffers(chain->device, &cmd_buffer_info,
                                           &cmd_buffer);
      if (result != VK_SUCCESS)
         return result;

      image->blit.cmd_buffers[i] = cmd_buffer;

      wsi_label_cmd_buffer(wsi, chain->device, cmd_buffer, "wsi blit");

      const VkCommandBufferBeginInfo begin_info = {
         .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      };
      wsi->BeginCommandBuffer(cmd_buffer, &begin_info);

      switch (chain->blit.type) {
      case WSI_SWAPCHAIN_BUFFER_BLIT: {
         wsi_cmd_blit_image_to_buffer(
            cmd_buffer, wsi, info, image,
            chain->blit.queue ? chain->blit.queue->queue_family_index : i);
         break;
      }
      case WSI_SWAPCHAIN_IMAGE_BLIT:
         wsi_cmd_blit_image_to_image(cmd_buffer, wsi, info, image);
         break;
      default:
         UNREACHABLE("Invalid wsi_swapchain_blit_type");
      }

      result = wsi->EndCommandBuffer(cmd_buffer);
      if (result != VK_SUCCESS)
         return result;
   }

   return VK_SUCCESS;
}

void
wsi_configure_buffer_image(UNUSED const struct wsi_swapchain *chain,
                           const VkSwapchainCreateInfoKHR *pCreateInfo,
                           uint32_t stride_align, uint32_t size_align,
                           struct wsi_image_info *info)
{
   const struct wsi_device *wsi = chain->wsi;

   assert(util_is_power_of_two_nonzero(stride_align));
   assert(util_is_power_of_two_nonzero(size_align));

   info->create.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
   info->usage2.usage |= VK_IMAGE_USAGE_2_TRANSFER_SRC_BIT_KHR;
   info->wsi.blit_src = true;

   const uint32_t cpp = vk_format_get_blocksize(pCreateInfo->imageFormat);
   info->linear_stride = pCreateInfo->imageExtent.width * cpp;
   info->linear_stride = align(info->linear_stride, stride_align);

   /* Since we can pick the stride to be whatever we want, also align to the
    * device's optimalBufferCopyRowPitchAlignment so we get efficient copies.
    */
   assert(wsi->optimalBufferCopyRowPitchAlignment > 0);
   info->linear_stride = align(info->linear_stride,
                               wsi->optimalBufferCopyRowPitchAlignment);

   info->linear_size = (uint64_t)info->linear_stride *
                       pCreateInfo->imageExtent.height;
   info->linear_size = align64(info->linear_size, size_align);

   info->finish_create = wsi_finish_create_blit_context;
}

void
wsi_configure_image_blit_image(UNUSED const struct wsi_swapchain *chain,
                               struct wsi_image_info *info)
{
   info->create.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
   info->usage2.usage |= VK_IMAGE_USAGE_2_TRANSFER_SRC_BIT_KHR;
   info->wsi.blit_src = true;
   info->finish_create = wsi_finish_create_blit_context;
}

static VkResult
wsi_create_cpu_linear_image_mem(const struct wsi_swapchain *chain,
                                const struct wsi_image_info *info,
                                struct wsi_image *image)
{
   const struct wsi_device *wsi = chain->wsi;
   VkResult result;

   VkMemoryRequirements reqs;
   wsi->GetImageMemoryRequirements(chain->device, image->image, &reqs);

   VkSubresourceLayout layout;
   wsi->GetImageSubresourceLayout(chain->device, image->image,
                                  &(VkImageSubresource) {
                                     .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                     .mipLevel = 0,
                                     .arrayLayer = 0,
                                  }, &layout);
   assert(layout.offset == 0);

   const VkMemoryDedicatedAllocateInfo memory_dedicated_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .image = image->image,
      .buffer = VK_NULL_HANDLE,
   };
   VkMemoryAllocateInfo memory_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &memory_dedicated_info,
      .allocationSize = reqs.size,
      .memoryTypeIndex = info->alloc_shm ?
         wsi_select_host_memory_type(wsi, reqs.memoryTypeBits) :
         wsi_select_cpu_readback_memory_type(wsi, reqs.memoryTypeBits),
   };

   void *sw_host_ptr = NULL;
   if (info->alloc_shm)
      sw_host_ptr = info->alloc_shm(image, layout.size);

   VkImportMemoryHostPointerInfoEXT host_ptr_info;
   if (sw_host_ptr != NULL) {
      host_ptr_info = (VkImportMemoryHostPointerInfoEXT) {
         .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,
         .pHostPointer = sw_host_ptr,
         .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT,
      };
      __vk_append_struct(&memory_info, &host_ptr_info);
   }

   result = wsi->AllocateMemory(chain->device, &memory_info,
                                &chain->alloc, &image->memory);
   if (result != VK_SUCCESS)
      return result;

   image->cpu_map_noncoherent =
      wsi_memory_type_is_noncoherent(wsi, memory_info.memoryTypeIndex);

   result = wsi->MapMemory(chain->device, image->memory,
                           0, VK_WHOLE_SIZE, 0, &image->cpu_map);
   if (result != VK_SUCCESS)
      return result;

   image->num_planes = 1;
   image->sizes[0] = reqs.size;
   image->row_pitches[0] = layout.rowPitch;
   image->offsets[0] = 0;

   return VK_SUCCESS;
}

static VkResult
wsi_create_cpu_buffer_image_mem(const struct wsi_swapchain *chain,
                                const struct wsi_image_info *info,
                                struct wsi_image *image)
{
   VkResult result;

   result = wsi_create_buffer_blit_context(chain, info, image, 0);
   if (result != VK_SUCCESS)
      return result;

   result = chain->wsi->MapMemory(chain->device, image->blit.memory,
                                  0, VK_WHOLE_SIZE, 0, &image->cpu_map);
   if (result != VK_SUCCESS)
      return result;

   return VK_SUCCESS;
}

bool
wsi_cpu_image_needs_buffer_blit(const struct wsi_device *wsi,
                                const struct wsi_cpu_image_params *params)
{
   if (WSI_DEBUG & WSI_DEBUG_BUFFER)
      return true;

   if (wsi->wants_linear)
      return false;

   return true;
}

VkResult
wsi_configure_cpu_image(const struct wsi_swapchain *chain,
                        const VkSwapchainCreateInfoKHR *pCreateInfo,
                        const struct wsi_cpu_image_params *params,
                        struct wsi_image_info *info)
{
   assert(params->base.image_type == WSI_IMAGE_TYPE_CPU);
   assert(chain->blit.type == WSI_SWAPCHAIN_NO_BLIT ||
          chain->blit.type == WSI_SWAPCHAIN_BUFFER_BLIT);

   VkExternalMemoryHandleTypeFlags handle_types = 0;
   if (params->alloc_shm && chain->blit.type != WSI_SWAPCHAIN_NO_BLIT)
      handle_types = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;

   VkResult result = wsi_configure_image(chain, pCreateInfo,
                                         handle_types, info);
   if (result != VK_SUCCESS)
      return result;

   if (chain->blit.type != WSI_SWAPCHAIN_NO_BLIT) {
      wsi_configure_buffer_image(chain, pCreateInfo,
                                 1 /* stride_align */,
                                 1 /* size_align */,
                                 info);

      info->select_blit_dst_memory_type = params->alloc_shm ?
         wsi_select_host_memory_type : wsi_select_cpu_readback_memory_type;
      info->select_image_memory_type = wsi_select_device_memory_type;
      info->create_mem = wsi_create_cpu_buffer_image_mem;
   } else {
      /* Force the image to be linear */
      info->create.tiling = VK_IMAGE_TILING_LINEAR;

      info->create_mem = wsi_create_cpu_linear_image_mem;
   }

   info->alloc_shm = params->alloc_shm;

   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_WaitForPresentKHR(VkDevice device, VkSwapchainKHR _swapchain,
                      uint64_t presentId, uint64_t timeout)
{
   VK_FROM_HANDLE(wsi_swapchain, swapchain, _swapchain);
   assert(swapchain->wait_for_present);
   return swapchain->wait_for_present(swapchain, presentId, timeout);
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_WaitForPresent2KHR(VkDevice device, VkSwapchainKHR _swapchain,
                       const VkPresentWait2InfoKHR *info)
{
   VK_FROM_HANDLE(wsi_swapchain, swapchain, _swapchain);
   assert(swapchain->wait_for_present2);
   return swapchain->wait_for_present2(swapchain, info->presentId, info->timeout);
}

VkImageUsageFlags
wsi_caps_get_image_usage(void)
{
   return VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
          VK_IMAGE_USAGE_SAMPLED_BIT |
          VK_IMAGE_USAGE_TRANSFER_DST_BIT |
          VK_IMAGE_USAGE_STORAGE_BIT |
          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
          VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
}

bool
wsi_device_supports_explicit_sync(struct wsi_device *device)
{
   return !device->sw && device->has_timeline_semaphore &&
      (device->timeline_semaphore_export_handle_types &
       VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT);
}

/**
 * Returns true if at least one enabled WSI surface extension supports
 * VK_GOOGLE_display_timing, and none of the enabled surfaces *don't* support it
 * (since the device extension lacks per-surface feature flags).
 * Also returns true for mixed supported + (maybe) unsupported cases if user
 * opts in via dri config option vk_google_display_timing = true
 */
bool
wsi_instance_supports_google_display_timing(const struct vk_instance *instance,
                                            const struct driOptionCache *dri_options)
{
   /* Surfaces requested where extension is definitely supported in a compliant way? */
   bool req_supported = instance->enabled_extensions.KHR_display;

   /* Surfaces requested where extension is definitely not supported? */
   bool req_unsupported = instance->enabled_extensions.EXT_headless_surface ||
                           instance->enabled_extensions.KHR_win32_surface ||
                           instance->enabled_extensions.EXT_metal_surface ||
                           instance->enabled_extensions.KHR_android_surface;

   /* Surfaces requested where extension is maybe supported, but we can't be certain at this point? */
   bool req_maybe = instance->enabled_extensions.KHR_wayland_surface ||
                     instance->enabled_extensions.KHR_xcb_surface ||
                     instance->enabled_extensions.KHR_xlib_surface;

   /* Only fully supported ones requested, a clear yes. */
   if (req_supported && !req_unsupported && !req_maybe)
      return true;

   /* Only definitely unsupported ones requested, a clear no. */
   if (req_unsupported && !req_supported && !req_maybe)
      return false;

   /* Completely unknown surface extension requested, or none requested at all, a clear no. */
   if (!req_unsupported && !req_supported && !req_maybe)
      return false;

   /* Unclear mixed situation. Enabling the extension may or may not work well,
    * depending on the applications use and specific platform support, which we can't
    * determine at this point. Let user decide to opt-in via dri config option.
    */
   if (dri_options && driCheckOption(dri_options, "vk_google_display_timing", DRI_BOOL) &&
       driQueryOptionb(dri_options, "vk_google_display_timing"))
      return true;

   return false;
}

VKAPI_ATTR void VKAPI_CALL
wsi_SetHdrMetadataEXT(VkDevice device, uint32_t swapchainCount,
                      const VkSwapchainKHR* pSwapchains,
                      const VkHdrMetadataEXT* pMetadata)
{
   for (uint32_t i = 0; i < swapchainCount; i++) {
      VK_FROM_HANDLE(wsi_swapchain, swapchain, pSwapchains[i]);
      if (swapchain->set_hdr_metadata)
         swapchain->set_hdr_metadata(swapchain, pMetadata);
   }
}
