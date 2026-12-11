/**************************************************************************
 *
 * Copyright 2015, 2018 Collabora
 * All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sub license, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial portions
 * of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 *
 **************************************************************************/

#ifdef HAVE_LIBDRM
#include <xf86drm.h>
#endif

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include "util/compiler.h"
#include "util/macros.h"
#include "util/u_debug.h"

#include "eglcurrent.h"
#include "egldevice.h"
#include "eglglobals.h"
#include "egllog.h"
#include "egldriver.h"

struct _egl_device {
   struct _egl_device *Next;

   const char *extensions;

   EGLBoolean MESA_device_software;
   EGLBoolean EXT_device_drm;
   EGLBoolean EXT_device_drm_render_node;
   EGLBoolean EXT_device_query_name;
   EGLBoolean EXT_device_persistent_id;
   EGLBoolean EXT_device_type;
   EGLBoolean KGSL_device;
   dev_t kgsl_rdev;

#ifdef HAVE_LIBDRM
   drmDevicePtr device;
#endif

   /* Cache for EGL_EXT_device_query_name and EXT_device_persistent_id. */
   struct egl_device_info device_info;
};

void
_eglFiniDevice(void)
{
   struct _egl_device *dev_list, *dev;

   /* atexit function is called with global mutex locked */

   dev_list = _eglGlobal.DeviceList;

   /* The first device is static allocated SW device */
   assert(dev_list);
   assert(_eglDeviceSupports(dev_list, _EGL_DEVICE_SOFTWARE));
   dev_list = dev_list->Next;

   while (dev_list) {
      /* pop list head */
      dev = dev_list;
      dev_list = dev_list->Next;

#ifdef HAVE_LIBDRM
      if (_eglDeviceSupports(dev, _EGL_DEVICE_DRM))
         drmFreeDevice(&dev->device);
      else
         assert(_eglDeviceSupports(dev, _EGL_DEVICE_KGSL));
#else
      assert(_eglDeviceSupports(dev, _EGL_DEVICE_KGSL));
#endif
      free(dev->device_info.vendor_name);
      free(dev->device_info.renderer_name);
      free(dev->device_info.driver_name);
      free(dev);
   }

   _eglGlobal.DeviceList = NULL;
}

EGLBoolean
_eglCheckDeviceHandle(EGLDeviceEXT device)
{
   struct _egl_device *cur;

   simple_mtx_lock(_eglGlobal.Mutex);
   cur = _eglGlobal.DeviceList;
   while (cur) {
      if (cur == (struct _egl_device *)device)
         break;
      cur = cur->Next;
   }
   simple_mtx_unlock(_eglGlobal.Mutex);
   return (cur != NULL);
}

struct _egl_device _eglSoftwareDevice = {
   /* TODO: EGL_EXT_device_drm support for KMS + llvmpipe */
   .extensions = "EGL_MESA_device_software EGL_EXT_device_drm_render_node EGL_EXT_device_type",
   .MESA_device_software = EGL_TRUE,
   .EXT_device_drm_render_node = EGL_TRUE,
   .EXT_device_type = EGL_TRUE,
};

#ifdef HAVE_LIBDRM
/*
 * Negative value on error, zero if newly added, one if already in list.
 */
static int
_eglAddDRMDevice(drmDevicePtr device)
{
   struct _egl_device *dev;

   assert(device->available_nodes & ((1 << DRM_NODE_RENDER)));

   /* TODO: uncomment this assert, which is a sanity check.
    *
    * assert(device->available_nodes & ((1 << DRM_NODE_PRIMARY)));
    *
    * DRM shim does not expose a primary node, so the CI would fail if we had
    * this assert. DRM shim is being used to run shader-db. We need to
    * investigate what should be done (probably fixing DRM shim).
    */

   dev = _eglGlobal.DeviceList;

   /* The first device is always software */
   assert(dev);
   assert(_eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE));

   while (dev->Next) {
      dev = dev->Next;

      if (_eglDeviceSupports(dev, _EGL_DEVICE_DRM) &&
          drmDevicesEqual(device, dev->device) != 0)
         return 1;
   }

   dev->Next = calloc(1, sizeof(struct _egl_device));
   if (!dev->Next)
      return -1;

   dev = dev->Next;

   /* Need to have render node for query to work. */
   bool supports_info_query =
      device->available_nodes & (1 << DRM_NODE_RENDER) &&
      Driver.QueryDeviceInfo;

   if (supports_info_query)
      dev->extensions =
         "EGL_EXT_device_drm EGL_EXT_device_drm_render_node "
         "EGL_EXT_device_query_name EGL_EXT_device_persistent_id EGL_EXT_device_type";
   else
      dev->extensions = "EGL_EXT_device_drm EGL_EXT_device_drm_render_node";
   dev->EXT_device_drm = EGL_TRUE;
   dev->EXT_device_drm_render_node = EGL_TRUE;
   if (supports_info_query) {
      dev->EXT_device_query_name = EGL_TRUE;
      dev->EXT_device_persistent_id = EGL_TRUE;
      dev->EXT_device_type = EGL_TRUE;
   }
   dev->device = device;

   return 0;
}
#endif


/*
 * Negative value on error, zero if newly added, one if already present.
 */
static int
_eglAddKGSLDevice(void)
{
   const char *node = "/dev/kgsl-3d0";
   struct stat st;
   struct _egl_device *dev;
   int fd = open(node, O_RDWR | O_CLOEXEC);

   if (fd < 0)
      return -1;

   if (fstat(fd, &st) != 0 || !S_ISCHR(st.st_mode)) {
      close(fd);
      return -1;
   }

   close(fd);

   dev = _eglGlobal.DeviceList;

   /* The first device is always software. */
   assert(dev);
   assert(_eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE));

   while (dev->Next) {
      dev = dev->Next;

      if (_eglDeviceSupports(dev, _EGL_DEVICE_KGSL) &&
          dev->kgsl_rdev == st.st_rdev)
         return 1;
   }

   dev->Next = calloc(1, sizeof(struct _egl_device));
   if (!dev->Next)
      return -1;

   dev = dev->Next;
   dev->extensions = "EGL_EXT_device_type";
   dev->EXT_device_type = EGL_TRUE;
   dev->KGSL_device = EGL_TRUE;
   dev->kgsl_rdev = st.st_rdev;

   return 0;
}

/* Finds a device in DeviceList, for the given fd.
 *
 * The fd must be of a render-capable device, as there are only render-capable
 * devices in DeviceList.
 *
 * If a software device, the fd is ignored.
 */
struct _egl_device *
_eglFindDevice(int fd, bool software)
{
   struct _egl_device *dev;

   simple_mtx_lock(_eglGlobal.Mutex);
   dev = _eglGlobal.DeviceList;

   /* The first device is always software */
   assert(dev);
   assert(_eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE));
   if (software)
      goto out;

   /* Match Android KGSL character device before trying DRM. */
   {
      struct stat st;

      if (fstat(fd, &st) == 0 && S_ISCHR(st.st_mode)) {
         struct _egl_device *iter = _eglGlobal.DeviceList;

         while (iter) {
            if (_eglDeviceSupports(iter, _EGL_DEVICE_KGSL) &&
                iter->kgsl_rdev == st.st_rdev) {
               dev = iter;
               goto out;
            }
            iter = iter->Next;
         }
      }
   }

   dev = _eglGlobal.DeviceList;

#ifdef HAVE_LIBDRM
   drmDevicePtr device;

   if (drmGetDevice2(fd, 0, &device) != 0) {
      dev = NULL;
      goto out;
   }

   while (dev->Next) {
      dev = dev->Next;

      if (_eglDeviceSupports(dev, _EGL_DEVICE_DRM) &&
          drmDevicesEqual(device, dev->device) != 0) {
         goto cleanup_drm;
      }
   }

   /* Couldn't find an EGLDevice for the device. */
   dev = NULL;

cleanup_drm:
   drmFreeDevice(&device);

#else
   _eglLog(_EGL_FATAL,
           "Driver bug: Built without libdrm, yet looking for HW device");
   dev = NULL;
#endif

out:
   simple_mtx_unlock(_eglGlobal.Mutex);
   return dev;
}

#ifdef HAVE_LIBDRM
drmDevicePtr
_eglDeviceDrm(struct _egl_device *dev)
{
   if (!dev)
      return NULL;

   return dev->device;
}
#endif

struct _egl_device *
_eglDeviceNext(struct _egl_device *dev)
{
   if (!dev)
      return NULL;

   return dev->Next;
}

EGLBoolean
_eglDeviceSupports(struct _egl_device *dev, enum _egl_device_extension ext)
{
   switch (ext) {
   case _EGL_DEVICE_SOFTWARE:
      return dev->MESA_device_software;
   case _EGL_DEVICE_DRM:
      return dev->EXT_device_drm;
   case _EGL_DEVICE_DRM_RENDER_NODE:
      return dev->EXT_device_drm_render_node;
   case _EGL_DEVICE_QUERY_NAME:
      return dev->EXT_device_query_name;
   case _EGL_DEVICE_PERSISTENT_ID:
      return dev->EXT_device_persistent_id;
   case _EGL_DEVICE_TYPE:
      return dev->EXT_device_type;
   case _EGL_DEVICE_KGSL:
      return dev->KGSL_device;
   default:
      assert(0);
      return EGL_FALSE;
   };
}

EGLBoolean
_eglQueryDeviceAttribEXT(struct _egl_device *dev, EGLint attribute, EGLAttrib *value)
{
   switch (attribute) {
   case EGL_DEVICE_TYPE_EXT:
      if (!_eglDeviceSupports(dev, _EGL_DEVICE_TYPE))
         break;
      if (_eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE)) {
         *value = EGL_DEVICE_TYPE_CPU_EXT;
         return EGL_TRUE;
      }

      if (_eglDeviceSupports(dev, _EGL_DEVICE_KGSL)) {
         *value = EGL_DEVICE_TYPE_OTHER_EXT;
         return EGL_TRUE;
      }

#ifdef HAVE_LIBDRM
      drmDevice *device = _eglDeviceDrm(dev);
      const char *render_node = device->nodes[DRM_NODE_RENDER];
      if (!Driver.QueryDeviceInfo(render_node, &dev->device_info)) {
         _eglError(EGL_BAD_DEVICE_EXT, "eglQueryDeviceAttribEXT");
         return EGL_FALSE;
      }
      *value = dev->device_info.device_type;
      return EGL_TRUE;
#else
      break;
#endif
   }
   _eglError(EGL_BAD_ATTRIBUTE, "eglQueryDeviceAttribEXT");
   return EGL_FALSE;
}

EGLBoolean
_eglQueryDeviceBinaryEXT(struct _egl_device *dev, EGLint name, EGLint max_size,
                         void *value, EGLint *size)
{
   if (!_eglDeviceSupports(dev, _EGL_DEVICE_DRM) ||
       !_eglDeviceSupports(dev, _EGL_DEVICE_PERSISTENT_ID) ||
       !(name == EGL_DEVICE_UUID_EXT || name == EGL_DRIVER_UUID_EXT) ||
       (value != NULL && max_size < EGL_UUID_SIZE) ||
       size == NULL) {
      _eglError(EGL_BAD_ATTRIBUTE, "eglQueryDeviceBinaryEXT");
      return EGL_FALSE;
   }

#ifdef HAVE_LIBDRM
   drmDevicePtr device = _eglDeviceDrm(dev);
   /* Software device does not have render node. */
   const char *render_node =
      _eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE) ?
      "" : device->nodes[DRM_NODE_RENDER];
   if (!Driver.QueryDeviceInfo(render_node, &dev->device_info)) {
      _eglError(EGL_BAD_DEVICE_EXT, "eglQueryDeviceBinaryEXT");
      return EGL_FALSE;
   }
   if (value && name == EGL_DEVICE_UUID_EXT) {
      memcpy(value, dev->device_info.device_uuid, EGL_UUID_SIZE);
   }
   if (value && name == EGL_DRIVER_UUID_EXT) {
      memcpy(value, dev->device_info.driver_uuid, EGL_UUID_SIZE);
   }
   *size = EGL_UUID_SIZE;
   return EGL_TRUE;
#else
   /* This should never happen: we don't yet support EGL_DEVICE_DRM nor
    * EGL_DEVICE_PERSISTENT_ID for the software device, and physical devices are
    * only exposed when libdrm is available. */
   assert(0);
   _eglError(EGL_BAD_ATTRIBUTE, "eglQueryDeviceBinaryEXT");
   return EGL_FALSE;
#endif
}

const char *
_eglQueryDeviceStringEXT(struct _egl_device *dev, EGLint name)
{
#ifdef HAVE_LIBDRM
   const char *render_node = NULL;

   if (_eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE)) {
      render_node = "";
   } else if (_eglDeviceSupports(dev, _EGL_DEVICE_DRM)) {
      drmDevicePtr device = _eglDeviceDrm(dev);
      render_node = device->nodes[DRM_NODE_RENDER];
   }
#endif

   switch (name) {
   case EGL_EXTENSIONS:
      return dev->extensions;
   case EGL_DRM_DEVICE_FILE_EXT:
      if (!_eglDeviceSupports(dev, _EGL_DEVICE_DRM))
         break;
#ifdef HAVE_LIBDRM
      return dev->device->nodes[DRM_NODE_PRIMARY];
#else
      /* This should never happen: we don't yet support EGL_DEVICE_DRM for the
       * software device, and physical devices are only exposed when libdrm is
       * available. */
      assert(0);
      break;
#endif
   case EGL_DRM_RENDER_NODE_FILE_EXT:
      if (!_eglDeviceSupports(dev, _EGL_DEVICE_DRM_RENDER_NODE))
         break;
#ifdef HAVE_LIBDRM
      /* EGLDevice represents a software device, so no render node
       * should be advertised. */
      if (_eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE))
         return NULL;
      /* We create EGLDevice's only for render capable devices. */
      assert(dev->device->available_nodes & (1 << DRM_NODE_RENDER));
      return dev->device->nodes[DRM_NODE_RENDER];
#else
      /* Physical devices are only exposed when libdrm is available. */
      assert(_eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE));
      return NULL;
#endif
   /* EGL_EXT_device_query_name */
   case EGL_VENDOR:
      if (!_eglDeviceSupports(dev, _EGL_DEVICE_QUERY_NAME))
         break;
#ifdef HAVE_LIBDRM
      if (!Driver.QueryDeviceInfo(render_node, &dev->device_info)) {
         _eglError(EGL_BAD_DEVICE_EXT, "eglQueryDeviceStringEXT");
         return NULL;
      }
      return dev->device_info.vendor_name;
#else
      /* Physical devices are only exposed when libdrm is available. */
      assert(_eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE));
      return NULL;
#endif
   case EGL_RENDERER_EXT:
      if (!_eglDeviceSupports(dev, _EGL_DEVICE_QUERY_NAME))
         break;
#ifdef HAVE_LIBDRM
      if (!Driver.QueryDeviceInfo(render_node, &dev->device_info)) {
         _eglError(EGL_BAD_DEVICE_EXT, "eglQueryDeviceStringEXT");
         return NULL;
      }
      return dev->device_info.renderer_name;
#else
      /* Physical devices are only exposed when libdrm is available. */
      assert(_eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE));
      return NULL;
#endif
   /* EGL_EXT_device_persistent_id */
   case EGL_DRIVER_NAME_EXT:
      if (!_eglDeviceSupports(dev, _EGL_DEVICE_PERSISTENT_ID))
         break;
#ifdef HAVE_LIBDRM
      if (!Driver.QueryDeviceInfo(render_node, &dev->device_info)) {
         _eglError(EGL_BAD_DEVICE_EXT, "eglQueryDeviceStringEXT");
         return NULL;
      }
      return dev->device_info.driver_name;
#else
      /* Physical devices are only exposed when libdrm is available. */
      assert(_eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE));
      return NULL;
#endif
   }
   _eglError(EGL_BAD_PARAMETER, "eglQueryDeviceStringEXT");
   return NULL;
}

/* Do a fresh lookup for devices.
 *
 * Walks through the DeviceList, discarding no longer available ones
 * and adding new ones as applicable.
 *
 * Must be called with the global lock held.
 */
int
_eglDeviceRefreshList(void)
{
   ASSERTED struct _egl_device *dev;
   int count = 0;

   dev = _eglGlobal.DeviceList;

   /* The first device is always software */
   assert(dev);
   assert(_eglDeviceSupports(dev, _EGL_DEVICE_SOFTWARE));
   count++;

#ifdef HAVE_LIBDRM
   drmDevicePtr devices[64];
   int num_devs, ret;

   num_devs = drmGetDevices2(0, devices, ARRAY_SIZE(devices));
   for (int i = 0; i < num_devs; i++) {
      if (!(devices[i]->available_nodes & (1 << DRM_NODE_RENDER))) {
         drmFreeDevice(&devices[i]);
         continue;
      }

      ret = _eglAddDRMDevice(devices[i]);

      /* Device is not added - error or already present */
      if (ret != 0)
         drmFreeDevice(&devices[i]);

      if (ret >= 0)
         count++;
   }
#endif

   /* Enumerate the Android KGSL device. */
   {
      int ret = _eglAddKGSLDevice();

      if (ret >= 0)
         count++;
   }

   return count;
}

EGLBoolean
_eglQueryDevicesEXT(EGLint max_devices, struct _egl_device **devices,
                    EGLint *num_devices)
{
   struct _egl_device *dev, *devs, *swrast;
   int i = 0, num_devs;
   bool request_software =
      debug_get_bool_option("LIBGL_ALWAYS_SOFTWARE", false);

   if ((devices && max_devices <= 0) || !num_devices)
      return _eglError(EGL_BAD_PARAMETER, "eglQueryDevicesEXT");

   simple_mtx_lock(_eglGlobal.Mutex);

   num_devs = _eglDeviceRefreshList();
   devs = _eglGlobal.DeviceList;

#ifdef HAVE_SWRAST
   swrast = devs;
#else
   swrast = NULL;
   num_devs--;
#endif

   /* The first device is swrast. Start with the non-swrast device. */
   devs = devs->Next;

   /* bail early if we only care about the count */
   if (!devices) {
      *num_devices = request_software ? !!swrast : num_devs;
      goto out;
   }

   if (request_software) {
      *num_devices = !!swrast;
      devices[0] = swrast;
      goto out;
   }

   *num_devices = MIN2(num_devs, max_devices);

   /* Add non-swrast devices first and add swrast last.
    *
    * By default, the user is likely to pick the first device so having the
    * software (aka least performant) one is not a good idea.
    */
   for (i = 0, dev = devs; dev && i < max_devices; i++) {
      devices[i] = dev;
      dev = dev->Next;
   }

   /* User requested the full device list, add the software device. */
   if (max_devices >= num_devs && swrast) {
      assert(_eglDeviceSupports(swrast, _EGL_DEVICE_SOFTWARE));
      devices[num_devs - 1] = swrast;
   }

out:
   simple_mtx_unlock(_eglGlobal.Mutex);

   return EGL_TRUE;
}
