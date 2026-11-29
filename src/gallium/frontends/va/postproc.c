/**************************************************************************
 *
 * Copyright 2015 Advanced Micro Devices, Inc.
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
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT.
 * IN NO EVENT SHALL THE COPYRIGHT HOLDER(S) OR AUTHOR(S) BE LIABLE FOR
 * ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 **************************************************************************/

#include "util/u_handle_table.h"
#include "util/u_memory.h"

#include <stdlib.h>

#include "vl/vl_defines.h"
#include "vl/vl_video_buffer.h"
#include "vl/vl_deint_filter.h"
#include "vl/vl_winsys.h"
#include "vl/vl_proc.h"

#include "va_private.h"

static VAProcColorStandardType vpp_color_standards[] = {
   VAProcColorStandardBT601,
   VAProcColorStandardBT709,
   VAProcColorStandardBT2020,
   VAProcColorStandardExplicit
};

static const struct {
   enum pipe_video_vpp_filter filter;
   VAProcColorBalanceType type;
} color_balance_filters[] = {
   { PIPE_VIDEO_VPP_FILTER_BRIGHTNESS, VAProcColorBalanceBrightness },
   { PIPE_VIDEO_VPP_FILTER_CONTRAST, VAProcColorBalanceContrast },
   { PIPE_VIDEO_VPP_FILTER_HUE, VAProcColorBalanceHue },
   { PIPE_VIDEO_VPP_FILTER_SATURATION, VAProcColorBalanceSaturation },
};

static VAProcFilterValueRange
vlVaVideoFilterRange(const struct pipe_video_vpp_filter_range *range)
{
   return (VAProcFilterValueRange) {
      .min_value = range->min_value,
      .max_value = range->max_value,
      .default_value = range->default_value,
      .step = range->step,
   };
}

VAStatus
vlVaQueryVideoProcPipelineCaps(VADriverContextP ctx, VAContextID context,
                               VABufferID *filters, unsigned int num_filters,
                               VAProcPipelineCaps *pipeline_cap)
{
   unsigned int i = 0;

   if (!ctx)
      return VA_STATUS_ERROR_INVALID_CONTEXT;

   if (!pipeline_cap)
      return VA_STATUS_ERROR_INVALID_PARAMETER;

   if (num_filters && !filters)
      return VA_STATUS_ERROR_INVALID_PARAMETER;

   pipeline_cap->pipeline_flags = 0;
   pipeline_cap->filter_flags = 0;
   pipeline_cap->num_forward_references = 0;
   pipeline_cap->num_backward_references = 0;
   pipeline_cap->rotation_flags = VA_ROTATION_NONE;
   pipeline_cap->mirror_flags = VA_MIRROR_NONE;

   struct pipe_screen *pscreen = VL_VA_PSCREEN(ctx);
   bool media_only = !pscreen->caps.graphics && !pscreen->caps.compute;
   uint32_t pipe_orientation_flags = pscreen->get_video_param(pscreen,
                                                              PIPE_VIDEO_PROFILE_UNKNOWN,
                                                              PIPE_VIDEO_ENTRYPOINT_PROCESSING,
                                                              PIPE_VIDEO_CAP_VPP_ORIENTATION_MODES);

   if (!media_only || pipe_orientation_flags & PIPE_VIDEO_VPP_ROTATION_90)
      pipeline_cap->rotation_flags |= (1 << VA_ROTATION_90);
   if (!media_only || pipe_orientation_flags & PIPE_VIDEO_VPP_ROTATION_180)
      pipeline_cap->rotation_flags |= (1 << VA_ROTATION_180);
   if (!media_only || pipe_orientation_flags & PIPE_VIDEO_VPP_ROTATION_270)
      pipeline_cap->rotation_flags |= (1 << VA_ROTATION_270);

   if (!media_only || pipe_orientation_flags & PIPE_VIDEO_VPP_FLIP_HORIZONTAL)
      pipeline_cap->mirror_flags |= VA_MIRROR_HORIZONTAL;
   if (!media_only || pipe_orientation_flags & PIPE_VIDEO_VPP_FLIP_VERTICAL)
      pipeline_cap->mirror_flags |= VA_MIRROR_VERTICAL;

   pipeline_cap->input_color_standards = vpp_color_standards;
   pipeline_cap->num_input_color_standards = ARRAY_SIZE(vpp_color_standards);
   pipeline_cap->output_color_standards = vpp_color_standards;
   pipeline_cap->num_output_color_standards = ARRAY_SIZE(vpp_color_standards);

   pipeline_cap->max_input_width = pscreen->get_video_param(pscreen, PIPE_VIDEO_PROFILE_UNKNOWN,
                                                            PIPE_VIDEO_ENTRYPOINT_PROCESSING,
                                                            PIPE_VIDEO_CAP_VPP_MAX_INPUT_WIDTH);

   pipeline_cap->max_input_height = pscreen->get_video_param(pscreen, PIPE_VIDEO_PROFILE_UNKNOWN,
                                                             PIPE_VIDEO_ENTRYPOINT_PROCESSING,
                                                             PIPE_VIDEO_CAP_VPP_MAX_INPUT_HEIGHT);

   pipeline_cap->min_input_width = pscreen->get_video_param(pscreen, PIPE_VIDEO_PROFILE_UNKNOWN,
                                                            PIPE_VIDEO_ENTRYPOINT_PROCESSING,
                                                            PIPE_VIDEO_CAP_VPP_MIN_INPUT_WIDTH);

   pipeline_cap->min_input_height = pscreen->get_video_param(pscreen, PIPE_VIDEO_PROFILE_UNKNOWN,
                                                             PIPE_VIDEO_ENTRYPOINT_PROCESSING,
                                                             PIPE_VIDEO_CAP_VPP_MIN_INPUT_HEIGHT);

   pipeline_cap->max_output_width = pscreen->get_video_param(pscreen, PIPE_VIDEO_PROFILE_UNKNOWN,
                                                             PIPE_VIDEO_ENTRYPOINT_PROCESSING,
                                                             PIPE_VIDEO_CAP_VPP_MAX_OUTPUT_WIDTH);

   pipeline_cap->max_output_height = pscreen->get_video_param(pscreen, PIPE_VIDEO_PROFILE_UNKNOWN,
                                                              PIPE_VIDEO_ENTRYPOINT_PROCESSING,
                                                              PIPE_VIDEO_CAP_VPP_MAX_OUTPUT_HEIGHT);

   pipeline_cap->min_output_width = pscreen->get_video_param(pscreen, PIPE_VIDEO_PROFILE_UNKNOWN,
                                                             PIPE_VIDEO_ENTRYPOINT_PROCESSING,
                                                             PIPE_VIDEO_CAP_VPP_MIN_OUTPUT_WIDTH);

   pipeline_cap->min_output_height = pscreen->get_video_param(pscreen, PIPE_VIDEO_PROFILE_UNKNOWN,
                                                              PIPE_VIDEO_ENTRYPOINT_PROCESSING,
                                                              PIPE_VIDEO_CAP_VPP_MIN_OUTPUT_HEIGHT);

   uint32_t pipe_blend_modes = pscreen->get_video_param(pscreen, PIPE_VIDEO_PROFILE_UNKNOWN,
                                                        PIPE_VIDEO_ENTRYPOINT_PROCESSING,
                                                        PIPE_VIDEO_CAP_VPP_BLEND_MODES);

   pipeline_cap->blend_flags = 0;
   if (!media_only || pipe_blend_modes & PIPE_VIDEO_VPP_BLEND_MODE_GLOBAL_ALPHA)
      pipeline_cap->blend_flags |= VA_BLEND_GLOBAL_ALPHA;
   if (!media_only || pipe_blend_modes & PIPE_VIDEO_VPP_BLEND_MODE_PREMULTIPLIED_ALPHA)
      pipeline_cap->blend_flags |= VA_BLEND_PREMULTIPLIED_ALPHA;
   if (pipe_blend_modes & PIPE_VIDEO_VPP_BLEND_MODE_LUMA_KEY)
      pipeline_cap->blend_flags |= VA_BLEND_LUMA_KEY;

   vlVaDriver *drv = VL_VA_DRIVER(ctx);

   mtx_lock(&drv->mutex);
   for (i = 0; i < num_filters; i++) {
      vlVaBuffer *buf = handle_table_get(drv->htab, filters[i]);
      VAProcFilterParameterBufferBase *filter;

      if (!buf || buf->type != VAProcFilterParameterBufferType) {
         mtx_unlock(&drv->mutex);
         return VA_STATUS_ERROR_INVALID_BUFFER;
      }

      filter = buf->data;
      switch (filter->type) {
      case VAProcFilterDeinterlacing: {
         VAProcFilterParameterBufferDeinterlacing *deint = buf->data;
         if (deint->algorithm == VAProcDeinterlacingMotionAdaptive) {
            pipeline_cap->num_forward_references = 2;
            pipeline_cap->num_backward_references = 1;
         }
         break;
      }
      case VAProcFilterSharpening:
      case VAProcFilterColorBalance:
      case VAProcFilterHighDynamicRangeToneMapping:
         break;
      default:
         mtx_unlock(&drv->mutex);
         return VA_STATUS_ERROR_UNIMPLEMENTED;
      }
   }
   mtx_unlock(&drv->mutex);

   return VA_STATUS_SUCCESS;
}

VAStatus
vlVaQueryVideoProcFilters(VADriverContextP ctx, VAContextID context_id,
                          VAProcFilterType *filters, unsigned int *num_filters)
{
   vlVaDriver *drv;
   vlVaContext *context;
   unsigned int num = 0;

   if (!ctx)
      return VA_STATUS_ERROR_INVALID_CONTEXT;

   if (!num_filters || !filters)
      return VA_STATUS_ERROR_INVALID_PARAMETER;

   struct pipe_screen *pscreen = VL_VA_PSCREEN(ctx);
   drv = VL_VA_DRIVER(ctx);

   mtx_lock(&drv->mutex);
   context = handle_table_get(drv->htab, context_id);
   if (!context) {
      mtx_unlock(&drv->mutex);
      return VA_STATUS_ERROR_INVALID_CONTEXT;
   }

   if (context->templat.entrypoint != PIPE_VIDEO_ENTRYPOINT_ENCODE &&
       context->templat.entrypoint != PIPE_VIDEO_ENTRYPOINT_BITSTREAM)
      filters[num++] = VAProcFilterDeinterlacing;

   if (pscreen->video_caps.vpp.hdr_tone_mapping_modes)
      filters[num++] = VAProcFilterHighDynamicRangeToneMapping;
   if (pscreen->video_caps.vpp.color_balance)
      filters[num++] = VAProcFilterColorBalance;
   if (pscreen->video_caps.vpp.sharpening)
      filters[num++] = VAProcFilterSharpening;

   mtx_unlock(&drv->mutex);

   *num_filters = num;

   return VA_STATUS_SUCCESS;
}

VAStatus
vlVaQueryVideoProcFilterCaps(VADriverContextP ctx, VAContextID context_id,
                             VAProcFilterType type, void *filter_caps,
                             unsigned int *num_filter_caps)
{
   vlVaDriver *drv;
   vlVaContext *context;
   unsigned int i;
   bool supports_filters;

   if (!ctx)
      return VA_STATUS_ERROR_INVALID_CONTEXT;

   if (!filter_caps || !num_filter_caps)
      return VA_STATUS_ERROR_INVALID_PARAMETER;

   drv = VL_VA_DRIVER(ctx);

   mtx_lock(&drv->mutex);
   context = handle_table_get(drv->htab, context_id);
   if (!context) {
      mtx_unlock(&drv->mutex);
      return VA_STATUS_ERROR_INVALID_CONTEXT;
   }

   supports_filters = context->templat.entrypoint != PIPE_VIDEO_ENTRYPOINT_ENCODE &&
                      context->templat.entrypoint != PIPE_VIDEO_ENTRYPOINT_BITSTREAM;

   mtx_unlock(&drv->mutex);

   struct pipe_screen *pscreen = VL_VA_PSCREEN(ctx);
   i = 0;

   switch (type) {
   case VAProcFilterNone:
      break;
   case VAProcFilterDeinterlacing: {
      VAProcFilterCapDeinterlacing *deint = filter_caps;

      if (!supports_filters)
         return VA_STATUS_ERROR_UNIMPLEMENTED;

      if (*num_filter_caps < 3) {
         *num_filter_caps = 3;
         return VA_STATUS_ERROR_MAX_NUM_EXCEEDED;
      }

      deint[i++].type = VAProcDeinterlacingBob;
      deint[i++].type = VAProcDeinterlacingWeave;
      deint[i++].type = VAProcDeinterlacingMotionAdaptive;
      break;
   }
   case VAProcFilterHighDynamicRangeToneMapping: {
      VAProcFilterCapHighDynamicRange *tm = filter_caps;
      unsigned hdrtm_support_mode = pscreen->video_caps.vpp.hdr_tone_mapping_modes;

      if (!supports_filters)
         return VA_STATUS_ERROR_UNIMPLEMENTED;

      if (*num_filter_caps < 1) {
         *num_filter_caps = 1;
         return VA_STATUS_ERROR_MAX_NUM_EXCEEDED;
      }

      if (!hdrtm_support_mode)
         return VA_STATUS_ERROR_UNIMPLEMENTED;

      tm[i].metadata_type = VAProcHighDynamicRangeMetadataHDR10;
      tm[i].caps_flag = 0;
      if (hdrtm_support_mode & PIPE_VIDEO_VPP_TONE_MAPPING_HDR_TO_HDR)
         tm[i].caps_flag |= VA_TONE_MAPPING_HDR_TO_HDR;
      if (hdrtm_support_mode & PIPE_VIDEO_VPP_TONE_MAPPING_HDR_TO_SDR)
         tm[i].caps_flag |= VA_TONE_MAPPING_HDR_TO_SDR;
      if (hdrtm_support_mode & PIPE_VIDEO_VPP_TONE_MAPPING_HDR_TO_EDR)
         tm[i].caps_flag |= VA_TONE_MAPPING_HDR_TO_EDR;
      if (hdrtm_support_mode & PIPE_VIDEO_VPP_TONE_MAPPING_SDR_TO_HDR)
         tm[i].caps_flag |= VA_TONE_MAPPING_SDR_TO_HDR;
      i++;
      break;
   }
   case VAProcFilterSharpening: {
      VAProcFilterCap *sharpening = filter_caps;

      if (!supports_filters || !pscreen->video_caps.vpp.sharpening)
         return VA_STATUS_ERROR_UNIMPLEMENTED;

      if (*num_filter_caps < 1) {
         *num_filter_caps = 1;
         return VA_STATUS_ERROR_MAX_NUM_EXCEEDED;
      }

      sharpening[i].range = vlVaVideoFilterRange(
         &pscreen->video_caps.vpp.filter_range[PIPE_VIDEO_VPP_FILTER_SHARPENING]);
      i++;
      break;
   }
   case VAProcFilterColorBalance: {
      VAProcFilterCapColorBalance *color_balance_caps = filter_caps;

      if (!supports_filters || !pscreen->video_caps.vpp.color_balance)
         return VA_STATUS_ERROR_UNIMPLEMENTED;

      unsigned int num = ARRAY_SIZE(color_balance_filters);
      if (*num_filter_caps < num) {
         *num_filter_caps = num;
         return VA_STATUS_ERROR_MAX_NUM_EXCEEDED;
      }

      for (unsigned int j = 0; j < ARRAY_SIZE(color_balance_filters); j++) {
         color_balance_caps[i].type = color_balance_filters[j].type;
         color_balance_caps[i].range = vlVaVideoFilterRange(
            &pscreen->video_caps.vpp.filter_range[color_balance_filters[j].filter]);
         i++;
      }
      break;
   }
   case VAProcFilterNoiseReduction:
   case VAProcFilterSkinToneEnhancement:
      return VA_STATUS_ERROR_UNIMPLEMENTED;
   default:
      assert(0);
   }

   *num_filter_caps = i;

   return VA_STATUS_SUCCESS;
}

static const VARectangle *
vlVaRegionDefault(const VARectangle *region, vlVaSurface *surf,
                  VARectangle *def)
{
   if (region)
      return region;

   def->x = 0;
   def->y = 0;
   def->width = surf->templat.width;
   def->height = surf->templat.height;

   return def;
}

VAStatus
vlVaPostProc(vlVaDriver *drv, vlVaContext *context, struct pipe_video_buffer *src,
             struct pipe_video_buffer *dst, struct pipe_vpp_desc *param)
{
   struct pipe_video_codec *proc = NULL;

   if (context) {
      assert(context->templat.entrypoint == PIPE_VIDEO_ENTRYPOINT_PROCESSING);
      proc = context->decoder;
   } else {
      if (!drv->proc) {
         struct pipe_video_codec templat = {
            .profile = PIPE_VIDEO_PROFILE_UNKNOWN,
            .entrypoint = PIPE_VIDEO_ENTRYPOINT_PROCESSING,
         };
         drv->proc = vl_create_proc(drv->pipe, &templat);
         if (drv->proc)
            pipe_reference_init(&drv->proc->reference, 1);
      }
      proc = drv->proc;
   }

   if (!proc)
      return VA_STATUS_ERROR_UNSUPPORTED_ENTRYPOINT;

   if (!context || context->needs_begin_frame) {
      proc->begin_frame(proc, dst, &param->base);
      if (context)
         context->needs_begin_frame = false;
   }

   proc->process_frame(proc, src, param);

   if (!context) {
      if (proc->end_frame(proc, dst, &param->base) != 0)
         return VA_STATUS_ERROR_OPERATION_FAILED;

      if (proc->flush &&
          drv->pipe->screen->get_video_param(drv->pipe->screen,
                                             proc->profile,
                                             proc->entrypoint,
                                             PIPE_VIDEO_CAP_REQUIRES_FLUSH_ON_END_FRAME))
         proc->flush(proc);
   }

   return VA_STATUS_SUCCESS;
}

static struct pipe_video_buffer *
vlVaApplyDeint(vlVaDriver *drv, vlVaContext *context,
               VAProcPipelineParameterBuffer *param,
               struct pipe_video_buffer *current,
               unsigned field)
{
   vlVaSurface *prevprev, *prev, *next;

   if (param->num_forward_references < 2 ||
       param->num_backward_references < 1)
      return current;

   prevprev = handle_table_get(drv->htab, param->forward_references[1]);
   prev = handle_table_get(drv->htab, param->forward_references[0]);
   next = handle_table_get(drv->htab, param->backward_references[0]);

   if (!prevprev || !prev || !next)
      return current;

   if (context->deint && (context->deint->video_width != current->width ||
       context->deint->video_height != current->height ||
       context->deint->interleaved != !current->interlaced)) {
      vl_deint_filter_cleanup(context->deint);
      FREE(context->deint);
      context->deint = NULL;
   }

   if (!context->deint) {
      context->deint = MALLOC(sizeof(struct vl_deint_filter));
      if (!vl_deint_filter_init(context->deint, drv->pipe, current->width,
                                current->height, false, false, !current->interlaced)) {
         FREE(context->deint);
         context->deint = NULL;
         return current;
      }
   }

   if (!vl_deint_filter_check_buffers(context->deint, prevprev->buffer,
                                      prev->buffer, current, next->buffer))
      return current;

   vl_deint_filter_render(context->deint, prevprev->buffer, prev->buffer,
                          current, next->buffer, field);

   return context->deint->video_buffer;
}

static void
vlVaGetColorProperties(VAProcColorStandardType standard,
                       enum pipe_video_vpp_color_primaries *primaries,
                       enum pipe_video_vpp_transfer_characteristic *trc,
                       enum pipe_video_vpp_matrix_coefficients *coeffs)
{
   switch (standard) {
   case VAProcColorStandardBT601:
      *primaries = PIPE_VIDEO_VPP_PRI_SMPTE170M;
      *trc = PIPE_VIDEO_VPP_TRC_SMPTE170M;
      *coeffs = PIPE_VIDEO_VPP_MCF_SMPTE170M;
      break;
   case VAProcColorStandardBT709:
      *primaries = PIPE_VIDEO_VPP_PRI_BT709;
      *trc = PIPE_VIDEO_VPP_TRC_BT709;
      *coeffs = PIPE_VIDEO_VPP_MCF_BT709;
      break;
   case VAProcColorStandardBT2020:
      *primaries = PIPE_VIDEO_VPP_PRI_BT2020;
      *trc = PIPE_VIDEO_VPP_TRC_SMPTE2084;
      *coeffs = PIPE_VIDEO_VPP_MCF_BT2020_NCL;
      break;
   default:
      *primaries = PIPE_VIDEO_VPP_PRI_UNSPECIFIED;
      *trc = PIPE_VIDEO_VPP_TRC_UNSPECIFIED;
      *coeffs = PIPE_VIDEO_VPP_MCF_UNSPECIFIED;
      break;
   }
}

VAStatus
vlVaHandleVAProcPipelineParameterBufferType(vlVaDriver *drv, vlVaContext *context, vlVaBuffer *buf)
{
   VARectangle def_src_region, def_dst_region;
   const VARectangle *src_region, *dst_region;
   VAProcPipelineParameterBuffer *param;
   struct pipe_video_buffer *src, *dst;
   vlVaSurface *src_surface, *dst_surface;
   unsigned i;
   struct pipe_vpp_desc vpp = {0};

   if (!drv || !context)
      return VA_STATUS_ERROR_INVALID_CONTEXT;

   if (!buf || !buf->data)
      return VA_STATUS_ERROR_INVALID_BUFFER;

   if (!context->target)
      return VA_STATUS_ERROR_INVALID_SURFACE;

   param = buf->data;

   src_surface = handle_table_get(drv->htab, param->surface);
   dst_surface = handle_table_get(drv->htab, context->target_id);
   if (!src_surface || !dst_surface)
      return VA_STATUS_ERROR_INVALID_SURFACE;

   /* Encode/Decode processing */
   if (context->templat.entrypoint == PIPE_VIDEO_ENTRYPOINT_ENCODE ||
       context->templat.entrypoint == PIPE_VIDEO_ENTRYPOINT_BITSTREAM) {
      if (param->num_additional_outputs < 1 || !param->additional_outputs)
         return VA_STATUS_ERROR_INVALID_PARAMETER;

      dst_surface = handle_table_get(drv->htab, param->additional_outputs[0]);
      if (!dst_surface)
         return VA_STATUS_ERROR_INVALID_SURFACE;
   }

   src_region = vlVaRegionDefault(param->surface_region, src_surface, &def_src_region);
   dst_region = vlVaRegionDefault(param->output_region, dst_surface, &def_dst_region);

   src = vlVaGetSurfaceBuffer(drv, src_surface);
   dst = vlVaGetSurfaceBuffer(drv, dst_surface);
   if (!src || !dst)
      return VA_STATUS_ERROR_INVALID_SURFACE;

   if (getenv("DMD_VA_PROBE"))
      fprintf(stderr, "tva-proc: source surface=%#x surf=%p codec=%p "
              "fence=%p pipe=%p dst_surface=%p dst_codec=%p\n",
              param->surface, (void *)src_surface, (void *)src_surface->codec,
              (void *)src_surface->fence, (void *)src_surface->pipe_fence,
              (void *)dst_surface, (void *)dst_surface->codec);

   /* The termux-va decoder publishes frames asynchronously from a reader
    * thread.  Gallium's compositor does not consume pipe_vpp_desc::in_fence,
    * so wait for the source surface before sampling it.  Without this wait a
    * decode+VPP submission can render the cleared (green) contents of a
    * recycled NV12 surface. */
   /* PRIME imports do not carry the decoder's VA fence.  Resolve the
    * producer from the shared dma-buf just before sampling it, and wait only
    * on that producer.  This avoids blocking PRIME creation before Chromium
    * has filled its decode pipeline. */
   vlVaSurface *producer = NULL;
   uint64_t sync_timeout = VA_TIMEOUT_INFINITE;
   /* The decoder and VPP calls are made on Chromium's single VA thread.
    * Waiting indefinitely for a producer fence here can deadlock that same
    * thread before it submits the next temporal unit.  Keep the diagnostic
    * no-wait mode consistent for both the public vaSyncSurface entry point
    * and this internal VPP synchronization path. */
   if (vlVaSurfaceNoWait())
      sync_timeout = 0;
   if (src_surface->is_prime_import) {
      if (src_surface->sync_surface &&
          src_surface->prime_fence &&
          src_surface->sync_surface->fence == src_surface->prime_fence) {
         producer = src_surface->sync_surface;
      } else if (!src_surface->sync_surface) {
         /* No producer was visible at import time.  Retry only in that case;
         * if the snapshot became stale, the dma-buf already belongs to an
         * older frame and waiting on the replacement fence would deadlock. */
         producer = surface_find_prime_producer_for_surface(drv, src_surface);
         /* A producer found only at sampling time may still be waiting for
          * the decoder pipeline to accept more input.  Do not block the
          * application thread on that unverified generation: a later VPP
          * submission will retry and copy it once the fence is ready. */
         if (producer)
            sync_timeout = 0;
      }
   }
   VAStatus sync_status = vlVaSyncSurfaceObjectLocked(
      drv, producer ? producer : src_surface, sync_timeout);
   if (sync_timeout == 0 && sync_status == VA_STATUS_ERROR_TIMEDOUT)
      sync_status = VA_STATUS_SUCCESS;
   if (getenv("DMD_VA_PROBE"))
      fprintf(stderr, "tva-proc: source sync status=%d surf=%p producer=%p "
              "codec=%p fence=%p\n",
              sync_status, (void *)src_surface, (void *)producer,
              (void *)src_surface->codec,
              (void *)src_surface->fence);
   if (sync_status != VA_STATUS_SUCCESS)
      return sync_status;

   for (i = 0; i < param->num_filters; i++) {
      vlVaBuffer *buf = handle_table_get(drv->htab, param->filters[i]);
      VAProcFilterParameterBufferBase *filter;

      if (!buf || buf->type != VAProcFilterParameterBufferType)
         return VA_STATUS_ERROR_INVALID_BUFFER;

      filter = buf->data;
      switch (filter->type) {
      case VAProcFilterDeinterlacing: {
         VAProcFilterParameterBufferDeinterlacing *deint = buf->data;
         switch (deint->algorithm) {
         case VAProcDeinterlacingBob:
         case VAProcDeinterlacingWeave:
            break;

         case VAProcDeinterlacingMotionAdaptive:
            src = vlVaApplyDeint(drv, context, param, src,
                                 !!(deint->flags & VA_DEINTERLACING_BOTTOM_FIELD));
            break;

         default:
            return VA_STATUS_ERROR_UNIMPLEMENTED;
         }
         break;
      }

      case VAProcFilterSharpening: {
         VAProcFilterParameterBuffer *sharpening = buf->data;

         if (VAProcFilterSharpening != sharpening->type)
            return VA_STATUS_ERROR_UNIMPLEMENTED;

         vpp.sharpening.valid = true;
         vpp.sharpening.strength = sharpening->value;
         break;
      }

      case VAProcFilterColorBalance: {
         unsigned j;
         VAProcFilterParameterBufferColorBalance *color_balance = buf->data;

         for (j = 0; j < buf->num_elements; j++, color_balance++) {
            if (VAProcFilterColorBalance != color_balance->type)
               return VA_STATUS_ERROR_UNIMPLEMENTED;

            switch (color_balance->attrib) {
            case VAProcColorBalanceBrightness:
               vpp.color_balance_brightness.valid = true;
               vpp.color_balance_brightness.strength = color_balance->value;
               break;
            case VAProcColorBalanceContrast:
               vpp.color_balance_contrast.valid = true;
               vpp.color_balance_contrast.strength = color_balance->value;
               break;
            case VAProcColorBalanceHue:
               vpp.color_balance_hue.valid = true;
               vpp.color_balance_hue.strength = color_balance->value;
               break;
            case VAProcColorBalanceSaturation:
               vpp.color_balance_saturation.valid = true;
               vpp.color_balance_saturation.strength = color_balance->value;
               break;
            default:
               return VA_STATUS_ERROR_UNIMPLEMENTED;
            }
         }
         break;
      }

      case VAProcFilterHighDynamicRangeToneMapping: {
         VAProcFilterParameterBufferHDRToneMapping *tm = buf->data;

         if (VAProcFilterHighDynamicRangeToneMapping != tm->type)
            return VA_STATUS_ERROR_UNIMPLEMENTED;

         switch (tm->data.metadata_type) {
         case VAProcHighDynamicRangeMetadataHDR10: {
            if (!tm->data.metadata)
               return VA_STATUS_ERROR_INVALID_PARAMETER;

            VAHdrMetaDataHDR10 *in_hdr10_metadata = tm->data.metadata;
            vpp.in_hdr10metadata.valid = true;
            vpp.in_hdr10metadata.display_primaries_x[0] = in_hdr10_metadata->display_primaries_x[0];
            vpp.in_hdr10metadata.display_primaries_x[1] = in_hdr10_metadata->display_primaries_x[1];
            vpp.in_hdr10metadata.display_primaries_x[2] = in_hdr10_metadata->display_primaries_x[2];
            vpp.in_hdr10metadata.display_primaries_y[0] = in_hdr10_metadata->display_primaries_y[0];
            vpp.in_hdr10metadata.display_primaries_y[1] = in_hdr10_metadata->display_primaries_y[1];
            vpp.in_hdr10metadata.display_primaries_y[2] = in_hdr10_metadata->display_primaries_y[2];
            vpp.in_hdr10metadata.white_point_x = in_hdr10_metadata->white_point_x;
            vpp.in_hdr10metadata.white_point_y = in_hdr10_metadata->white_point_y;
            vpp.in_hdr10metadata.max_display_mastering_luminance = in_hdr10_metadata->max_display_mastering_luminance;
            vpp.in_hdr10metadata.min_display_mastering_luminance = in_hdr10_metadata->min_display_mastering_luminance;
            vpp.in_hdr10metadata.max_content_light_level = in_hdr10_metadata->max_content_light_level;
            vpp.in_hdr10metadata.max_pic_average_light_level = in_hdr10_metadata->max_pic_average_light_level;

            /* Output surface hdr metadata */
            if (param->output_hdr_metadata && param->output_hdr_metadata->metadata_type == VAProcHighDynamicRangeMetadataHDR10) {
               if (!param->output_hdr_metadata->metadata)
                  return VA_STATUS_ERROR_INVALID_PARAMETER;

               VAHdrMetaDataHDR10 *out_hdr10_metadata = param->output_hdr_metadata->metadata;
               vpp.out_hdr10metadata.valid = true;
               vpp.out_hdr10metadata.display_primaries_x[0] = out_hdr10_metadata->display_primaries_x[0];
               vpp.out_hdr10metadata.display_primaries_x[1] = out_hdr10_metadata->display_primaries_x[1];
               vpp.out_hdr10metadata.display_primaries_x[2] = out_hdr10_metadata->display_primaries_x[2];
               vpp.out_hdr10metadata.display_primaries_y[0] = out_hdr10_metadata->display_primaries_y[0];
               vpp.out_hdr10metadata.display_primaries_y[1] = out_hdr10_metadata->display_primaries_y[1];
               vpp.out_hdr10metadata.display_primaries_y[2] = out_hdr10_metadata->display_primaries_y[2];
               vpp.out_hdr10metadata.white_point_x = out_hdr10_metadata->white_point_x;
               vpp.out_hdr10metadata.white_point_y = out_hdr10_metadata->white_point_y;
               vpp.out_hdr10metadata.max_display_mastering_luminance = out_hdr10_metadata->max_display_mastering_luminance;
               vpp.out_hdr10metadata.min_display_mastering_luminance = out_hdr10_metadata->min_display_mastering_luminance;
               vpp.out_hdr10metadata.max_content_light_level = out_hdr10_metadata->max_content_light_level;
               vpp.out_hdr10metadata.max_pic_average_light_level = out_hdr10_metadata->max_pic_average_light_level;
            }
            break;
         }
         default:
            return VA_STATUS_ERROR_UNIMPLEMENTED;
         }
         break;
      }

      default:
         return VA_STATUS_ERROR_UNIMPLEMENTED;
      }
   }

   vpp.src_region.x0 = src_region->x;
   vpp.src_region.y0 = src_region->y;
   vpp.src_region.x1 = src_region->x + src_region->width;
   vpp.src_region.y1 = src_region->y + src_region->height;

   vpp.dst_region.x0 = dst_region->x;
   vpp.dst_region.y0 = dst_region->y;
   vpp.dst_region.x1 = dst_region->x + dst_region->width;
   vpp.dst_region.y1 = dst_region->y + dst_region->height;

   switch (param->rotation_state) {
   case VA_ROTATION_90:
      vpp.orientation = PIPE_VIDEO_VPP_ROTATION_90;
      break;
   case VA_ROTATION_180:
      vpp.orientation = PIPE_VIDEO_VPP_ROTATION_180;
      break;
   case VA_ROTATION_270:
      vpp.orientation = PIPE_VIDEO_VPP_ROTATION_270;
      break;
   default:
      vpp.orientation = PIPE_VIDEO_VPP_ORIENTATION_DEFAULT;
      break;
   }

   switch (param->mirror_state) {
   case VA_MIRROR_HORIZONTAL:
      vpp.orientation |= PIPE_VIDEO_VPP_FLIP_HORIZONTAL;
      break;
   case VA_MIRROR_VERTICAL:
      vpp.orientation |= PIPE_VIDEO_VPP_FLIP_VERTICAL;
      break;
   default:
      break;
   }

   if (param->blend_state) {
      vpp.blend.enabled = true;
      vpp.blend.global_alpha = param->blend_state->global_alpha;
      if (param->blend_state->flags & VA_BLEND_GLOBAL_ALPHA)
         vpp.blend.mode |= PIPE_VIDEO_VPP_BLEND_MODE_GLOBAL_ALPHA;
      if (param->blend_state->flags & VA_BLEND_PREMULTIPLIED_ALPHA)
         vpp.blend.mode |= PIPE_VIDEO_VPP_BLEND_MODE_PREMULTIPLIED_ALPHA;
      if (param->blend_state->flags & VA_BLEND_LUMA_KEY) {
         vpp.blend.mode |= PIPE_VIDEO_VPP_BLEND_MODE_LUMA_KEY;
         vpp.blend.min_luma = param->blend_state->min_luma;
         vpp.blend.max_luma = param->blend_state->max_luma;
      }
   }

   /* Output background color */
   vpp.background_color = param->output_background_color;

   if (param->surface_color_standard == VAProcColorStandardExplicit) {
      vpp.in_color_primaries = param->input_color_properties.colour_primaries;
      vpp.in_transfer_characteristics = param->input_color_properties.transfer_characteristics;
      vpp.in_matrix_coefficients = param->input_color_properties.matrix_coefficients;
   } else {
      vlVaGetColorProperties(param->surface_color_standard, &vpp.in_color_primaries,
                             &vpp.in_transfer_characteristics, &vpp.in_matrix_coefficients);
   }

   if (vpp.in_color_primaries == PIPE_VIDEO_VPP_PRI_RESERVED0 ||
       vpp.in_color_primaries == PIPE_VIDEO_VPP_PRI_UNSPECIFIED)
      vpp.in_color_primaries = PIPE_VIDEO_VPP_PRI_BT709;

   if (vpp.in_transfer_characteristics == PIPE_VIDEO_VPP_TRC_RESERVED0 ||
       vpp.in_transfer_characteristics == PIPE_VIDEO_VPP_TRC_UNSPECIFIED)
      vpp.in_transfer_characteristics = PIPE_VIDEO_VPP_TRC_GAMMA22;

   if (vpp.in_matrix_coefficients == PIPE_VIDEO_VPP_MCF_UNSPECIFIED ||
       (vpp.in_matrix_coefficients == PIPE_VIDEO_VPP_MCF_RGB &&
        util_format_is_yuv(src->buffer_format)))
      vpp.in_matrix_coefficients = PIPE_VIDEO_VPP_MCF_BT709;

   /* Input surface color range */
   switch (param->input_color_properties.color_range) {
   case VA_SOURCE_RANGE_REDUCED:
      vpp.in_color_range = PIPE_VIDEO_VPP_CHROMA_COLOR_RANGE_REDUCED;
      break;
   case VA_SOURCE_RANGE_FULL:
      vpp.in_color_range = PIPE_VIDEO_VPP_CHROMA_COLOR_RANGE_FULL;
      break;
   default:
      vpp.in_color_range = util_format_is_yuv(src->buffer_format) ?
         PIPE_VIDEO_VPP_CHROMA_COLOR_RANGE_REDUCED : PIPE_VIDEO_VPP_CHROMA_COLOR_RANGE_FULL;
      break;
   }

   /* Input surface chroma sample location */
   vpp.in_chroma_siting = PIPE_VIDEO_VPP_CHROMA_SITING_NONE;
   if (param->input_color_properties.chroma_sample_location & VA_CHROMA_SITING_VERTICAL_TOP)
      vpp.in_chroma_siting |= PIPE_VIDEO_VPP_CHROMA_SITING_VERTICAL_TOP;
   else if (param->input_color_properties.chroma_sample_location & VA_CHROMA_SITING_VERTICAL_CENTER)
      vpp.in_chroma_siting |= PIPE_VIDEO_VPP_CHROMA_SITING_VERTICAL_CENTER;
   else if (param->input_color_properties.chroma_sample_location & VA_CHROMA_SITING_VERTICAL_BOTTOM)
      vpp.in_chroma_siting |= PIPE_VIDEO_VPP_CHROMA_SITING_VERTICAL_BOTTOM;
   if (param->input_color_properties.chroma_sample_location & VA_CHROMA_SITING_HORIZONTAL_LEFT)
      vpp.in_chroma_siting |= PIPE_VIDEO_VPP_CHROMA_SITING_HORIZONTAL_LEFT;
   else if (param->input_color_properties.chroma_sample_location & VA_CHROMA_SITING_HORIZONTAL_CENTER)
      vpp.in_chroma_siting |= PIPE_VIDEO_VPP_CHROMA_SITING_HORIZONTAL_CENTER;

   if (param->output_color_standard == VAProcColorStandardExplicit) {
      vpp.out_color_primaries = param->output_color_properties.colour_primaries;
      vpp.out_transfer_characteristics = param->output_color_properties.transfer_characteristics;
      vpp.out_matrix_coefficients = param->output_color_properties.matrix_coefficients;
   } else {
      vlVaGetColorProperties(param->output_color_standard, &vpp.out_color_primaries,
                             &vpp.out_transfer_characteristics, &vpp.out_matrix_coefficients);
   }

   if (vpp.out_color_primaries == PIPE_VIDEO_VPP_PRI_RESERVED0 ||
       vpp.out_color_primaries == PIPE_VIDEO_VPP_PRI_UNSPECIFIED)
      vpp.out_color_primaries = PIPE_VIDEO_VPP_PRI_BT709;

   if (vpp.out_transfer_characteristics == PIPE_VIDEO_VPP_TRC_RESERVED0 ||
       vpp.out_transfer_characteristics == PIPE_VIDEO_VPP_TRC_UNSPECIFIED)
      vpp.out_transfer_characteristics = PIPE_VIDEO_VPP_TRC_GAMMA22;

   if (vpp.out_matrix_coefficients == PIPE_VIDEO_VPP_MCF_UNSPECIFIED ||
       (vpp.out_matrix_coefficients == PIPE_VIDEO_VPP_MCF_RGB &&
        util_format_is_yuv(dst->buffer_format)))
      vpp.out_matrix_coefficients = PIPE_VIDEO_VPP_MCF_BT709;

   /* Output surface color range */
   switch (param->output_color_properties.color_range) {
   case VA_SOURCE_RANGE_REDUCED:
      vpp.out_color_range = PIPE_VIDEO_VPP_CHROMA_COLOR_RANGE_REDUCED;
      break;
   case VA_SOURCE_RANGE_FULL:
      vpp.out_color_range = PIPE_VIDEO_VPP_CHROMA_COLOR_RANGE_FULL;
      break;
   default:
      vpp.out_color_range = util_format_is_yuv(dst->buffer_format) ?
         PIPE_VIDEO_VPP_CHROMA_COLOR_RANGE_REDUCED : PIPE_VIDEO_VPP_CHROMA_COLOR_RANGE_FULL;
      break;
   }

   /* Output surface chroma sample location */
   vpp.out_chroma_siting = PIPE_VIDEO_VPP_CHROMA_SITING_NONE;
   if (param->output_color_properties.chroma_sample_location & VA_CHROMA_SITING_VERTICAL_TOP)
      vpp.out_chroma_siting |= PIPE_VIDEO_VPP_CHROMA_SITING_VERTICAL_TOP;
   else if (param->output_color_properties.chroma_sample_location & VA_CHROMA_SITING_VERTICAL_CENTER)
      vpp.out_chroma_siting |= PIPE_VIDEO_VPP_CHROMA_SITING_VERTICAL_CENTER;
   else if (param->output_color_properties.chroma_sample_location & VA_CHROMA_SITING_VERTICAL_BOTTOM)
      vpp.out_chroma_siting |= PIPE_VIDEO_VPP_CHROMA_SITING_VERTICAL_BOTTOM;
   if (param->output_color_properties.chroma_sample_location & VA_CHROMA_SITING_HORIZONTAL_LEFT)
      vpp.out_chroma_siting |= PIPE_VIDEO_VPP_CHROMA_SITING_HORIZONTAL_LEFT;
   else if (param->output_color_properties.chroma_sample_location & VA_CHROMA_SITING_HORIZONTAL_CENTER)
      vpp.out_chroma_siting |= PIPE_VIDEO_VPP_CHROMA_SITING_HORIZONTAL_CENTER;

   if (param->filter_flags & VA_FILTER_SCALING_FAST)
      vpp.filter_flags |= PIPE_VIDEO_VPP_FILTER_FLAG_SCALING_FAST;

   vpp.base.in_fence = src_surface->fence;

   /* Encode/Decode processing */
   if (context->templat.entrypoint == PIPE_VIDEO_ENTRYPOINT_ENCODE ||
       context->templat.entrypoint == PIPE_VIDEO_ENTRYPOINT_BITSTREAM) {
      vpp.dst = dst;
      vpp.base.out_fence = &dst_surface->fence;
      context->proc.vpp = vpp;
      context->proc.dst_surface = dst_surface;
      dst_surface->entrypoint = context->templat.entrypoint;
      pipe_video_codec_reference(&dst_surface->codec, context->decoder);
      return VA_STATUS_SUCCESS;
   }

   return vlVaPostProc(drv, context, src, dst, &vpp);
}
