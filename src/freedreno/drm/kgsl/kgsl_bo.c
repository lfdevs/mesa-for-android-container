#include "kgsl_priv.h"
#include "util/os_file.h"
#include "util/os_mman.h"

#include <linux/dma-heap.h>
#include <poll.h>

/* ION UAPI headers shared with the Turnip KGSL backend (tu_knl_kgsl.cc).
 * ion.h is the legacy (msm-4.9) 32-byte ion_allocation_data + ION_IOC_SHARE
 * ABI; ion_4.19.h is the newer ION_IOC_NEW_ALLOC (fd-returning) ABI. */
#include "../../vulkan/ion/ion.h"
#include "../../vulkan/ion/ion_4.19.h"

/* System heap id used by the msm KGSL ION heaps (same as Turnip). */
#define KGSL_ION_SYSTEM_HEAP_MASK (1u << 25)

static uint64_t
kgsl_bo_iova(struct fd_bo *bo)
{
    struct kgsl_bo *kgsl_bo = to_kgsl_bo(bo);
    return kgsl_bo->iova;
}

static void
kgsl_bo_set_name(struct fd_bo *bo, const char *fmt, va_list ap)
{
    /* This function is a no op for KGSL */
    return;
}

static int
kgsl_bo_offset(struct fd_bo *bo, uint64_t *offset)
{
    /* from tu_kgsl.c - offset for mmap needs to be */
    /* the returned alloc id shifted over 12 */
    *offset = bo->handle << 12;
    return 0;
}

static int
kgsl_bo_madvise(struct fd_bo *bo, int willneed)
{
    /* KGSL does not support this, so simply return willneed */
    return willneed;
}

int
kgsl_bo_wait_dmabuf(struct fd_bo *bo, uint32_t op)
{
    struct kgsl_bo *kgsl_bo = to_kgsl_bo(bo);
    if (kgsl_bo->bo_type != KGSL_BO_IMPORT)
        return 0;
    if (kgsl_bo->import_fd < 0)
        return -EBADF;

    struct pollfd pfd = {
        .fd = kgsl_bo->import_fd,
        .events = (op & FD_BO_PREP_WRITE) ? POLLOUT : POLLIN,
    };
    int ret;
    do {
        ret = poll(&pfd, 1, (op & FD_BO_PREP_NOSYNC) ? 0 : -1);
    } while (ret < 0 && errno == EINTR);

    if (ret < 0)
        return -errno;
    if (!ret)
        return -EBUSY;
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
        return -EIO;

    return (pfd.revents & pfd.events) ? 0 : -EIO;
}

static int
kgsl_bo_cpu_prep(struct fd_bo *bo, struct fd_pipe *pipe, uint32_t op)
{
    return kgsl_bo_wait_dmabuf(bo, op);
}

void
kgsl_bo_close_handle(struct fd_bo *bo)
{
    struct kgsl_bo *kgsl_bo = to_kgsl_bo(bo);
    if (kgsl_bo->bo_type == KGSL_BO_IMPORT) {
       close(kgsl_bo->import_fd);
    }

    struct kgsl_gpumem_free_id req = {
        .id = bo->handle
    };

    kgsl_pipe_safe_ioctl(bo->dev->fd, IOCTL_KGSL_GPUMEM_FREE_ID, &req);
}

static void
kgsl_bo_destroy(struct fd_bo *bo)
{
    /* KGSL will immediately delete the BO when we close
     * the handle, so wait on all fences to ensure
     * the GPU is done using it before we destory it
     */
    for (uint32_t i = 0; i < bo->nr_fences; i++) {
        struct fd_pipe *pipe = bo->fences[i]->pipe;
        pipe->funcs->wait(pipe, bo->fences[i], ~0);
    }

    fd_bo_fini_common(bo);
}

static void *
kgsl_bo_map(struct fd_bo *bo)
{
    struct kgsl_bo *kgsl_bo = to_kgsl_bo(bo);
    if (!bo->map) {
        if (kgsl_bo->bo_type == KGSL_BO_IMPORT) {
            /* in `fd_bo_map` if it tries to mmap this BO. mmap logic is copied from
             * https://android.googlesource.com/platform/hardware/libhardware/+/master/modules/gralloc/mapper.cpp#44
             */
            bo->map = os_mmap(0, bo->size, PROT_READ | PROT_WRITE, MAP_SHARED, kgsl_bo->import_fd, 0);
        } else {
            uint64_t offset;
            int ret;

            ret = bo->funcs->offset(bo, &offset);
            if (ret) {
                return NULL;
            }

            bo->map = os_mmap(0, bo->size, PROT_READ | PROT_WRITE, MAP_SHARED,
                    bo->dev->fd, offset);
            if (bo->map == MAP_FAILED) {
                ERROR_MSG("mmap failed: %s", strerror(errno));
                bo->map = NULL;
            }
        }

        if (bo->map == MAP_FAILED) {
            ERROR_MSG("mmap failed: %s", strerror(errno));
            bo->map = NULL;
        }
    }
    return bo->map;
}

static int kgsl_bo_dmabuf(struct fd_bo *bo) {
    struct kgsl_bo *kgsl_bo = to_kgsl_bo(bo);

    if (kgsl_bo->bo_type != KGSL_BO_IMPORT || kgsl_bo->import_fd < 0)
        return -1;

    return os_dupfd_cloexec(kgsl_bo->import_fd);
}

static int
kgsl_bo_sync_to_gpu(struct fd_bo *bo)
{
    /* The legacy GPUOBJ_SYNC path is not implemented consistently by all
     * Android KGSL kernels.  Try the explicit cache ioctl first; this is the
     * operation that tells the dma-buf exporter to clean CPU lines for a GPU
     * consumer. */
    struct kgsl_gpumem_sync_cache cache = {
        .gpuaddr = 0,
        .id = bo->handle,
        .op = KGSL_GPUMEM_CACHE_FLUSH,
        .offset = 0,
        .length = bo->size,
    };
    int cache_ret = kgsl_pipe_safe_ioctl(bo->dev->fd,
                                         IOCTL_KGSL_GPUMEM_SYNC_CACHE,
                                         &cache);

    struct kgsl_gpuobj_sync_obj sync_obj = {
        .offset = 0,
        .length = bo->size,
        .id = bo->handle,
        .op = KGSL_GPUMEM_CACHE_FLUSH,
    };
    struct kgsl_gpuobj_sync sync = {
        .objs = (uintptr_t)&sync_obj,
        .obj_len = sizeof(sync_obj),
        .count = 1,
    };

    int obj_ret = kgsl_pipe_safe_ioctl(bo->dev->fd,
                                       IOCTL_KGSL_GPUOBJ_SYNC, &sync);
    if (getenv("DMD_VA_LOG"))
        fprintf(stderr, "kgsl: sync-to-gpu id=%u size=%u cache=%d/%d obj=%d/%d\n",
                bo->handle, bo->size, cache_ret, cache_ret ? errno : 0,
                obj_ret, obj_ret ? errno : 0);

    if (cache_ret == 0 || obj_ret == 0)
        return 0;
    return obj_ret;
}

static const struct fd_bo_funcs bo_funcs = {
    .iova = kgsl_bo_iova,
    .set_name = kgsl_bo_set_name,
    .offset = kgsl_bo_offset,
    .map = kgsl_bo_map,
    .madvise = kgsl_bo_madvise,
    .cpu_prep = kgsl_bo_cpu_prep,
    .destroy = kgsl_bo_destroy,
    .dmabuf = kgsl_bo_dmabuf,
    .sync_to_gpu = kgsl_bo_sync_to_gpu,
};

/* Size is not used by KGSL */
struct fd_bo *
kgsl_bo_from_handle(struct fd_device *dev, uint32_t size, uint32_t handle)
{
    struct fd_bo *bo;
    int ret;
    struct kgsl_gpuobj_info req = {
        .id = handle,
    };

    ret = kgsl_pipe_safe_ioctl(dev->fd,
            IOCTL_KGSL_GPUOBJ_INFO, &req);

    if (ret) {
        ERROR_MSG("Failed to get handle info (%s)", strerror(errno));
        return NULL;
    }

    struct kgsl_bo *kgsl_bo = calloc(1, sizeof(*kgsl_bo));
    if (!kgsl_bo)
        return NULL;

    bo = &kgsl_bo->base;
    bo->dev = dev;
    bo->size = req.size;
    bo->handle = req.id;
    bo->funcs = &bo_funcs;

    kgsl_bo->iova = req.gpuaddr;

    fd_bo_init_common(bo, dev);

    return bo;
}

struct fd_bo *
kgsl_bo_from_dmabuf(struct fd_device *dev, int fd)
{
    struct fd_bo *bo;
    struct kgsl_gpuobj_import_dma_buf import_dmabuf = {
        .fd = fd,
    };
    struct kgsl_gpuobj_import req = {
        .priv = (uintptr_t)&import_dmabuf,
        .priv_len = sizeof(import_dmabuf),
        .flags = 0,
        .type = KGSL_USER_MEM_TYPE_DMABUF,
    };
    int ret;

    ret = kgsl_pipe_safe_ioctl(dev->fd,
            IOCTL_KGSL_GPUOBJ_IMPORT, &req);

    if (ret) {
        ERROR_MSG("Failed to import dma-buf (%s)", strerror(errno));
        return NULL;
    }

    bo = fd_bo_from_handle(dev, req.id, 0);

    struct kgsl_bo *kgsl_bo = to_kgsl_bo(bo);
    kgsl_bo->bo_type = KGSL_BO_IMPORT;
    kgsl_bo->import_fd = os_dupfd_cloexec(fd);

    /* A dma-buf may have been populated through a cached CPU mapping in
     * another API (for example the termux-va VA bridge).  KGSL does not
     * infer that CPU-to-GPU transition from the dma-buf import itself.  Flush
     * the imported object before the first GPU read, matching Turnip's KGSL
     * import path.  Keep import successful on kernels which do not implement
     * GPUOBJ_SYNC; those kernels still retain the historical behaviour. */
    struct kgsl_gpuobj_sync_obj sync_obj = {
        .offset = 0,
        .length = bo->size,
        .id = bo->handle,
        .op = KGSL_GPUMEM_CACHE_FLUSH,
    };
    struct kgsl_gpuobj_sync sync = {
        .objs = (uintptr_t)&sync_obj,
        .obj_len = sizeof(sync_obj),
        .count = 1,
    };
    if (kgsl_pipe_safe_ioctl(dev->fd, IOCTL_KGSL_GPUOBJ_SYNC, &sync) != 0 &&
        getenv("DMD_VA_LOG"))
        fprintf(stderr, "kgsl: dma-buf GPU cache sync failed id=%u errno=%d\n",
                bo->handle, errno);

    return bo;
}

/* Allocate a dma-buf from /dev/ion, handling both Android ION ABIs:
 *  - legacy (msm-4.9): 32-byte ion_allocation_data at ION_IOC_ALLOC returns a
 *    handle (ion_user_handle_t) and ION_IOC_SHARE turns it into a dma-buf fd;
 *    the handle is freed with ION_IOC_FREE afterwards.
 *  - 4.19+: ION_IOC_NEW_ALLOC returns the dma-buf fd directly.
 * ABI probe matches bo_init_new_ion_fallback() in tu_knl_kgsl.cc: on the
 * legacy ABI ION_IOC_FREE is implemented (returns 0 or a non-ENOTTY error)
 * whereas the 4.19+ ioctl table has no ION_IOC_FREE and returns ENOTTY.
 */
static int
ion_dma_buf_alloc(uint64_t size)
{
   int ion_heap = open("/dev/ion", O_RDONLY);
   if (ion_heap < 0)
      return -1;

   struct ion_handle_data free = { .handle = 0 };
   int legacy = kgsl_pipe_safe_ioctl(ion_heap, ION_IOC_FREE, &free) >= 0 ||
                errno != ENOTTY;

   if (legacy) {
      struct ion_allocation_data alloc = {
         .len = size,
         .align = 4096,
         .heap_id_mask = KGSL_ION_SYSTEM_HEAP_MASK,
         .flags = 0, /* uncached */
         .handle = -1,
      };

      if (kgsl_pipe_safe_ioctl(ion_heap, ION_IOC_ALLOC, &alloc)) {
         int err = errno;
         close(ion_heap);
         errno = err;
         return -1;
      }

      struct ion_fd_data share = {
         .handle = alloc.handle,
         .fd = -1,
      };
      if (kgsl_pipe_safe_ioctl(ion_heap, ION_IOC_SHARE, &share)) {
         int err = errno;
         struct ion_handle_data free_handle = { .handle = alloc.handle };
         kgsl_pipe_safe_ioctl(ion_heap, ION_IOC_FREE, &free_handle);
         close(ion_heap);
         errno = err;
         return -1;
      }

      struct ion_handle_data free_handle = { .handle = alloc.handle };
      if (kgsl_pipe_safe_ioctl(ion_heap, ION_IOC_FREE, &free_handle)) {
         int err = errno;
         close(share.fd);
         close(ion_heap);
         errno = err;
         return -1;
      }

      close(ion_heap);
      return share.fd;
   } else {
      struct ion_new_allocation_data alloc = {
         .len = size,
         .heap_id_mask = KGSL_ION_SYSTEM_HEAP_MASK,
         .flags = 0,
         .fd = -1,
      };

      if (kgsl_pipe_safe_ioctl(ion_heap, ION_IOC_NEW_ALLOC, &alloc)) {
         int err = errno;
         close(ion_heap);
         errno = err;
         return -1;
      }

      close(ion_heap);
      return alloc.fd;
   }
}

static int
dma_heap_alloc(uint64_t size)
{
   int dma_heap = open("/dev/dma_heap/system", O_RDONLY);

   if (dma_heap >= 0) {
      int ret;
      int dma_heap_errno;
      struct dma_heap_allocation_data alloc_data = {
         .len = size,
         .fd_flags = O_RDWR | O_CLOEXEC,
      };

      ret = kgsl_pipe_safe_ioctl(dma_heap, DMA_HEAP_IOCTL_ALLOC, &alloc_data);
      dma_heap_errno = errno;
      close(dma_heap);

      if (ret == 0)
         return alloc_data.fd;

      /* dma-heap exists but failed: still try ION, then report the
       * dma-heap error if the fallback does not work either. */
      int fd = ion_dma_buf_alloc(size);
      if (fd >= 0)
         return fd;
      errno = dma_heap_errno;
      return -1;
   }

   /* No /dev/dma_heap/system (e.g. msm-4.9 kernels): use /dev/ion. */
   return ion_dma_buf_alloc(size);
}

static struct fd_bo *
kgsl_bo_new_dmabuf(struct fd_device *dev, uint32_t size)
{
   int fd;
   struct fd_bo *bo;

   fd = dma_heap_alloc(size);
   if (fd < 0) {
      ERROR_MSG("Failed to allocate dma-buf (%s)", strerror(errno));
      return NULL;
   }

   bo = kgsl_bo_from_dmabuf(dev, fd);

   close(fd);
   return bo;
}

struct fd_bo *
kgsl_bo_new(struct fd_device *dev, uint32_t size, uint32_t flags)
{
    if (flags & (FD_BO_SHARED | FD_BO_SCANOUT)) {
       return kgsl_bo_new_dmabuf(dev, size);
    }

    int ret;
    struct fd_bo *bo;
    struct kgsl_gpumem_alloc_id req = {
        .size = size,
    };

    if (flags & FD_BO_GPUREADONLY)
        req.flags |= KGSL_MEMFLAGS_GPUREADONLY;

    ret = kgsl_pipe_safe_ioctl(dev->fd, IOCTL_KGSL_GPUMEM_ALLOC_ID, &req);

    if (ret) {
        ERROR_MSG("GPUMEM_ALLOC_ID failed (%s)", strerror(errno));
        return NULL;
    }

    bo = kgsl_bo_from_handle(dev, size, req.id);

    struct kgsl_bo *kgsl_bo = to_kgsl_bo(bo);
    kgsl_bo->bo_type = KGSL_BO_NATIVE;

    if (!bo) {
        ERROR_MSG("Failed to allocate buffer object");
        return NULL;
    }

    return bo;
}
