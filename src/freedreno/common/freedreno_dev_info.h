/*
 * Copyright © 2020 Valve Corporation
 * SPDX-License-Identifier: MIT
 *
 */

#ifndef FREEDRENO_DEVICE_INFO_H
#define FREEDRENO_DEVICE_INFO_H

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Freedreno hardware description and quirks
 */

struct fd_dev_info {
   uint8_t chip;

   /* alignment for size of tiles */
   uint32_t tile_align_w, tile_align_h;
   /* gmem load/store granularity */
   uint32_t gmem_align_w, gmem_align_h;
   /* max tile size */
   uint32_t tile_max_w, tile_max_h;

   uint32_t num_vsc_pipes;

   /* The size of local memory in bytes */
   uint32_t cs_shared_mem_size;

   /* On at least a6xx, waves are always launched in pairs. In calculations
    * about occupancy, we pretend that each wave pair is actually one wave,
    * which simplifies many of the calculations, but means we have to
    * multiply threadsize_base by this number.
    */
   int wave_granularity;

   /* These are fallback values that should match what drm/msm programs, for
    * kernels that don't support returning them. Newer devices should not set
    * them and just use the value from the kernel.
    */
   uint32_t highest_bank_bit;
   uint32_t ubwc_swizzle;
   uint32_t macrotile_mode;
   /* For the drm-shim, which has no kernel to ask. */
   uint32_t gmem_size;

   /* Information for private memory calculations */
   uint32_t fibers_per_sp;

   /* The base number of threads per wave. Some stages may be able to double
    * this.
    */
   uint32_t threadsize_base;

   /* The maximum number of simultaneous waves per core. */
   uint32_t max_waves;

   /* Local Memory (i.e. shared memory in GL/Vulkan) and compute shader
    * const registers, as well as other things not relevant here, share the
    * same storage space, called the Local Buffer or LB. This is the size of
    * the part of the LB used for consts and LM. Consts are duplicated
    * wavesize_granularity times, and the size of duplicated consts + local
    * memory must not exceed it. If it is left 0, assume that it is
    * compute constlen + wavesize_granularity * cs_shared_mem_size, which is
    * enough to hold both the maximum possible compute consts and local
    * memory at the same time.
    */
   uint32_t compute_lb_size;

   /* number of CCU is always equal to the number of SP */
   union {
      uint32_t num_sp_cores;
      uint32_t num_ccu;
   };

   uint32_t num_slices;    /* gen8+ */

   struct {
         uint32_t reg;
         uint32_t value;
   } magic_raw[64];

   struct {
      /*
       * A6XX / gen6
       */
      uint32_t reg_size_vec4;

      /* The size (in instrlen units (128 bytes)) of instruction cache where
       * we preload a shader. Loading more than this could trigger a hang
       * on gen3 and later.
       */
      uint32_t instr_cache_size;

      bool has_hw_multiview;

      bool has_fs_tex_prefetch;

      /* Whether the PC_MULTIVIEW_MASK register exists. */
      bool supports_multiview_mask;

      /* info for setting RB_CCU_CNTL */
      bool concurrent_resolve;
      bool has_z24uint_s8uint;

      /* on a650, vertex shader <-> tess control io uses LDL/STL */
      bool tess_use_shared;

      /* Does the hw support GL_QCOM_shading_rate? */
      bool has_legacy_pipeline_shading_rate;

      /* Whether a 16-bit descriptor can be used */
      bool storage_16bit;

      /* The latest known a630_sqe.fw fails to wait for WFI before
       * reading the indirect buffer when using CP_DRAW_INDIRECT_MULTI,
       * so we have to fall back to CP_WAIT_FOR_ME except for a650
       * which has a fixed firmware.
       *
       * TODO: There may be newer a630_sqe.fw released in the future
       * which fixes this, if so we should detect it and avoid this
       * workaround.  Once we have uapi to query fw version, we can
       * replace this with minimum fw version.
       */
      bool indirect_draw_wfm_quirk;

      /* The latest a630_sqe.fw can access PC_AUTO_VERTEX_STRIDE before it's
       * being written by CP, so we have to write it manually before using
       * CP_DRAW_AUTO.
       *
       * TODO: There may be newer a630_sqe.fw released in the future
       * which fixes this, if so we should detect it and avoid this
       * workaround.  Once we have uapi to query fw version, we can
       * replace this with minimum fw version.
       */
      bool draw_auto_stale_stride_quirk;

      /* Many A6XX GEN1/GEN2 devices have a newer a630_sqe.fw in which, only in CP_DRAW_INDX and
       * CP_DRAW_INDX_OFFSET, visibility-based skipping happens *before* predication-based skipping.
       * It seems this breaks predication, because draws skipped by predication will not be executed
       * in the binning phase, and therefore won't have an entry in the draw stream, but the
       * visibility-based skipping will expect it to have an entry. The result is a GPU hang when
       * actually executing the first non-predicated draw. However, it seems that things still work
       * if the whole renderpass is predicated. Affected tests (with hw binning) are:
       *   dEQP-VK.conditional_rendering.draw_clear.draw.case_*_host_memory
       *   dEQP-VK.conditional_rendering.draw_clear.draw.maintenance5
       *
       * linux-firmware (working) FW version: 016ee176
       * Last known working FW version: 016ee17a
       * Latest known broken FW version: 016ee207 (linux-firmware)
       */
      bool predicated_binning_quirk;

      /* On some GPUs, the depth test needs to be enabled when the
       * depth bounds test is enabled and the depth attachment uses UBWC.
       */
      bool depth_bounds_require_depth_test_quirk;

      bool has_tex_filter_cubic;

      /* The blob driver does not support SEPARATE_RECONSTRUCTION_FILTER_BIT
       * before a6xx_gen3.  It still sets CHROMA_LINEAR bit according to
       * chromaFilter, but the bit has no effect before a6xx_gen3.
       */
      bool has_separate_chroma_filter;

      bool has_sample_locations;

      /* The firmware on newer a6xx drops CP_REG_WRITE support as we
       * can now use direct register writes for these regs.
       */
      bool has_cp_reg_write;

      bool has_8bpp_ubwc;

      bool has_lpac;

      /* True if getfiberid, getlast.w8, brcst.active, and quad_shuffle
       * instructions are supported which are necessary to support
       * subgroup quad and arithmetic operations.
       */
      bool has_getfiberid;

      /* Whether movs is supported for subgroupBroadcast. */
      bool has_movs;

      bool has_dp2acc;
      bool has_dp4acc;

      /* LRZ fast-clear works on all gens, however blob disables it on
       * gen1 and gen2. We also elect to disable fast-clear on these gens
       * because for close to none gains it adds complexity and seem to work
       * a bit differently from gen3+. Which creates at least one edge case:
       * if first draw which uses LRZ fast-clear doesn't lock LRZ direction
       * the fast-clear value is undefined. For details see
       * https://gitlab.freedesktop.org/mesa/mesa/-/issues/6829
       */
      bool enable_lrz_fast_clear;
      bool has_lrz_dir_tracking;
      bool lrz_track_quirk;
      bool has_lrz_feedback;

      /* Some generations have a bit to add the multiview index to the
       * viewport index, which lets us implement different scaling for
       * different views.
       */
      bool has_per_view_viewport;
      bool has_gmem_fast_clear;

      /* Per CCU GMEM amount reserved for color cache used by GMEM resolves
       * which require color cache (non-BLIT event case).
       * The size is expressed as a fraction of ccu cache used by sysmem
       * rendering. If a GMEM resolve requires color cache, the driver needs
       * to make sure it will not overwrite pixel data in GMEM that is still
       * needed.
       */
      /* see enum a6xx_ccu_cache_size */
      uint32_t gmem_ccu_color_cache_fraction;
      uint32_t gmem_per_ccu_color_cache_size;

      /* Custom shader resolves can write depth through the CCU while input
       * attachments are still in GMEM, so the driver needs to make sure it will
       * not overwrite pixel data in GMEM that is still needed.
       */
      uint32_t gmem_ccu_depth_cache_fraction;
      uint32_t gmem_per_ccu_depth_cache_size;
      uint32_t sysmem_ccu_color_cache_fraction;
      uint32_t sysmem_per_ccu_color_cache_size;
      uint32_t sysmem_ccu_depth_cache_fraction;
      uint32_t sysmem_per_ccu_depth_cache_size;

      /* Size of various in-gmem caches: */
      uint32_t sysmem_vpc_attr_buf_size;
      uint32_t sysmem_vpc_pos_buf_size;
      uint32_t sysmem_vpc_bv_pos_buf_size;
      uint32_t gmem_vpc_attr_buf_size;
      uint32_t gmem_vpc_pos_buf_size;
      uint32_t gmem_vpc_bv_pos_buf_size;

      /* Corresponds to SP_LB_PARAM_LIMIT::PRIMALLOCTHRESHOLD */
      uint32_t prim_alloc_threshold;

      uint32_t vs_max_inputs_count;

      bool supports_double_threadsize;

      /* Dual-wave dispatch replaces THREAD128 (supports_double_threadsize)
       * on newer devices.
       *
       * This has some implications for marking join-points (jp), because
       * while a wave may not diverge, a pair of waves might, for example
       * subgroup-ops.
       */
      bool has_dual_wave_dispatch;

      bool has_sampler_minmax;

      bool has_astc_hdr;

      bool broken_ds_ubwc_quirk;

      /* True if there is a scalar ALU capable of executing a subset of
       * cat2-cat4 instructions with a shared register destination. This also
       * implies expanded MOV/COV capability when writing to shared registers,
       * as MOV/COV is now executed on the scalar ALU except when reading from a
       * normal register, as well as the ability for ldc to write to a shared
       * register.
       */
      bool has_scalar_alu;

      /* True if cat2 instructions can write predicate registers from the scalar
       * ALU.
       */
      bool has_scalar_predicates;

      /* On all generations that support scalar ALU, there is also a copy of the
       * scalar ALU and some other HW units in HLSQ that can execute preambles
       * before work is dispatched to the SPs, called "early preamble". We detect
       * whether the shader can use early preamble in ir3.
       */
      bool has_early_preamble;

      /* Whether isam.v is supported to sample multiple components from SSBOs */
      bool has_isam_v;

      /* Whether isam/stib/ldib have immediate offsets. */
      bool has_ssbo_imm_offsets;

      /* Whether writing to UBWC attachment and reading the same image as input
       * attachment or as a texture reads correct values from the image.
       * If this is false, we may read stale values from the flag buffer,
       * thus reading incorrect values from the image.
       * Happens with VK_EXT_attachment_feedback_loop_layout.
       */
      bool has_coherent_ubwc_flag_caches;

      bool has_attachment_shading_rate;

      /* Whether mipmaps below certain threshold can use LINEAR tiling when higher
       * levels use UBWC,
       */
      bool has_ubwc_linear_mipmap_fallback;

      /* Whether threshold for linear mipmaps for compressed textures is in
       * blocks, if false then threshold is in texels.
       */
      bool supports_linear_mipmap_threshold_in_blocks;

      /* Whether 4 nops are needed after the second pred[tf] of a
       * pred[tf]/pred[ft] pair to work around a hardware issue.
       */
      bool predtf_nop_quirk;

      /* Whether 6 nops are needed after prede to work around a hardware
       * issue.
       */
      bool prede_nop_quirk;

      /* Whether the sad instruction (iadd3) is supported. */
      bool has_sad;

      /* A702 cuts A LOT of things.. */
      bool is_a702;

      /* Number of transform feedback streams supported. */
      uint32_t num_xfb_streams;

      /* maximum number of descriptor sets */
      uint32_t max_sets;

      float line_width_min;
      float line_width_max;

      bool has_bin_mask;

      /* On a618 at least, there seems to be an errata where a 3D draw
       * followed by an A2D blit without any event or wait in between hangs
       * waiting for the draw to complete. Seen on
       * dEQP-VK.renderpass2.dedicated_allocation.attachment_allocation.grow.17
       * with sysmem.
       */
      bool blit_wfi_quirk;

      /* True if sel.b supports (neg) that behaves as fneg. */
      bool has_sel_b_fneg;

      /* Whether CP_REG_TEST::PRED_BIT exists so that there are 32 predicates
       * that can be written by CP_REG_TEST instead of just 1.
       */
      bool has_pred_bit;

      /* True if PC_DGEN_SO_CNTL is present. */
      bool has_pc_dgen_so_cntl;

      /* Some GPUs have an errata where fair scheduling in round-robin mode is
       * not guaranteed unless at most 8 waves are resident, out of a maximum
       * of 16.
       */
      bool round_robin_errata;

      /*
       * A7XX / gen7
       */

      /* Whether there is CP_EVENT_WRITE7::WRITE_SAMPLE_COUNT */
      bool has_event_write_sample_count;

      bool has_64b_ssbo_atomics;
      bool has_64b_image_atomics;

      bool load_inline_uniforms_via_preamble_ldgk;
      bool load_shader_consts_via_preamble;

      bool has_gmem_vpc_attr_buf;

      /* Whether UBWC is supported on all UAVs. Prior to this, only readonly
       * or writeonly UAVs could use UBWC and mixing reads and writes was not
       * permitted.
       */
      bool supports_uav_ubwc;

      /* Whether the UBWC fast-clear values for snorn, unorm, and int formats
       * are the same. This is the case from a740 onwards. These formats were
       * already otherwise UBWC-compatible, so this means that they are now
       * fully compatible.
       */
      bool ubwc_unorm_snorm_int_compatible;

      /* On a750 there is a hardware bug where certain VPC sizes in a GS with
       * an input primitive type that is a triangle with adjacency can hang
       * with a high enough vertex count.
       */
      bool gs_vpc_adjacency_quirk;

      /* On a740 TPL1_DBG_ECO_CNTL1.TP_UBWC_FLAG_HINT must be the same between
       * all drivers in the system, somehow having different values affects
       * BLIT_OP_SCALE. We cannot automatically match blob's value, so the
       * best thing we could do is a toggle.
       */
      bool enable_tp_ubwc_flag_hint;

      /* Whether SP_CHICKEN_BITS_2.INDEPENDENT_ICACHE_MISS exists, A750 only.
       * It helps some workloads and hurts others, so it is only set when
       * the tu_independent_icache_miss driconf option asks for it.
       */
      bool has_independent_icache_miss;

      bool storage_8bit;

      /* A750+ added a special flag that allows HW to correctly interpret UBWC, including
       * UBWC fast-clear when casting image to a different format permitted by Vulkan.
       * So it's possible to have UBWC enabled for image that has e.g. R32_UINT and
       * R8G8B8A8_UNORM in the mutable formats list.
       */
      bool ubwc_all_formats_compatible;

      bool has_compliant_dp4acc;

      /* Whether a single clear blit could be used for both sysmem and gmem.*/
      bool has_generic_clear;

      /* a750 has a bug where writing and then reading a UBWC-compressed UAV
       * requires flushing UCHE. This is reproducible in many CTS tests, for
       * example dEQP-VK.image.load_store.with_format.2d.*.
       */
      bool ubwc_coherency_quirk;

      /* Whether CP_ALWAYS_ON_COUNTER only resets on device loss rather than
       * on every suspend/resume.
       */
      bool has_persistent_counter;

      bool has_primitive_shading_rate;

      /* If true, the hw shading rate value matches vk/gl rather than dx.
       *
       *   dx:  (width_log2 << 2) | height_log2
       *   vk:  (height_log2 << 2) | width_log2
       */
      bool shading_rate_matches_vk;

      /* A7XX gen1 and gen2 seem to require declaring SAMPLEMASK input
       * for fragment shading rate to be read correctly.
       * This workaround was seen in the prop driver v512.762.12.
       */
      bool reading_shading_rate_requires_smask_quirk;

      /* Whether the ray_intersection instruction is present. */
      bool has_ray_intersection;

      /* Whether features may be fused off by the SW_FUSE. So far, this is
       * just raytracing.
       */
      bool has_sw_fuse;

      /* Whether alias.rt is supported. */
      bool has_alias_rt;

      /* Whether CP_SET_BIN_DATA5::ABS_MASK exists */
      bool has_abs_bin_mask;

      /* On a750 the control register layout is rearranged. */
      bool new_control_regs;

      /* a740+ support a per-view list of bin scales in GRAS which can be used
       * to modify the viewport, rather than manually patching it in the
       * driver.
       */
      bool has_hw_bin_scaling;

      /* Whether the (eolm) and (eogm) nop flags are supported. */
      bool has_eolm_eogm;

      /* integer narrowing convert from GPR to uGPR does not behave as
       * expected:
       */
      bool has_salu_int_narrowing_quirk;

      /* Whether the device supports the image processing opcode */
      bool has_image_processing;

      /* The amount of valid draw state IDs. */
      uint32_t max_draw_states;

      /* Whether GRAS_CL_INTERP_CNTL has FACENESS/CENTERRHW and thus
       * being able to avoid setting ij_linear_sample for FragFace/FragCoord.
       */
      bool has_implicit_fragface_fragcoord_ij_linear;

      uint32_t max_texel_buffer_range_elements;
      uint32_t max_storage_buffer_range_bytes;

      bool has_fdm_offset_gmem_clamping_disable;

      /* There seems to be a HW bug where a dummy prefetch sam.s2en always
       * reads its src2 from fiber 0. This may cause faults when fiber 0 is a
       * helper and helpers are disabled. We work around this by keeping
       * helpers enabled until after such sam.s2en.
       */
      bool prefetch_sam_helpers_quirk;

      /* How many descriptors of each kind (texture/SSBO, sampler/UBO) ir3 may
       * prefetch in the preamble of a fragment shader, of a shader of any
       * other stage, and of a binning VS (which runs without a FS, so it
       * can prefetch more).
       *
       * How we think descriptor caching behaves (A7XX+):
       *
       *    sample(set, index):                  // in any shader stage
       *       desc = l1_desc_cache[type].lookup(set.address, index)
       *       if not found:
       *          desc = l2_state_cache.lookup(...)    // A750+ only
       *          if not found:
       *             desc = memory.read(...)           // slow
       *          l1_desc_cache[type].insert(desc)
       *       return fetch_texels(desc)
       *
       * l1_desc_cache: 32 texture/SSBO, 32 sampler/UBO
       *                (on A7XX gen1 it's probably 16 tex/SSBO, 16 sampler/UBO).
       * l2_state_cache: shared by all descriptor types.
       *
       * The compiler doesn't know which shaders run together, so each stage
       * gets a fixed limit.
       */
      uint32_t max_desc_prefetches_fs;
      uint32_t max_desc_prefetches_non_fs;
      uint32_t max_desc_prefetches_binning_vs;

      /* Whether resbase can be used. It doesn't exist on a6xx, and on
       * a7xx gen1 it hangs the GPU, even when its result is unused.
       */
      bool has_resbase;

      /* On a750+ SUBPASS_FENCE also implicitly does CCU_RESOLVE_CLEAN */
      bool subpass_fence_cleans_resolve;
   } props;

#define FD_QUIRK(info, name) (info)->quirks.name
   struct {
      /* Set RB_DBG_ECO_CNTL b24 for 2d blits
       */
      bool QCTDD04536579 : 1;
      /* movs performs half->full conversion if src_type is half, regardless
       * of dst_type
       */
      bool QCTDD06363318_movs_half : 1;
      /* On a7xx gen1/gen2, when the FS varyings in VPC take an odd number of
       * vec4 slots (+ some conditions about number of contexts and visible
       * prims that are impossible to detect), VPC_PS_CNTL::NUMNONPOSVAR has to
       * be padded by one more vec4. Otherwise something goes wrong with varying
       * storage alloc/dealloc: sometimes we get garbage in loaded varyings,
       * unless (ei) is removed or moved much later. The padding of
       * ::NUMNONPOSVAR is what prop driver is doing on a7xx gen1/gen2 and
       * doesn't do on gen3.
       */
      bool QCTDD08049535_numnonposvar_alignment : 1;
      /* Is lock/unlock sequence needed at end of compute shader? */
      bool QCTDD08407086_cs_lock_unlock : 1;
      /* Having zero consts in one FS may corrupt consts in follow up FSs,
       * on such GPUs blob never has zero consts in FS. The mechanism of
       * corruption is unknown.
       */
      bool QCTDD08517960_fs_constlen : 1;
      /* The last stsc before a consumer should be repeated to ensure
       * the following (ss) waits for the stsc to complete.  The inserted
       * stsc need only have a length of 1.
       */
      bool QCTDD08901551_stsc_ss : 1;
      /* Blob executes a special compute dispatch at the start of each
       * command buffers. We copy this dispatch as is.
       */
      bool QCTDD09112208_cmdbuf_start_cs : 1;
      /* Need fake bary.f for (ei) if last input is flat: */
      bool QCTDD10204462_flat_ei : 1;
      /* a750-specific HW bug workaround for ray tracing */
      bool QCTDD10497382_rt_workaround;
      /* Do not use a0 in early preamble. */
      bool QCTDD10789828_no_a0_ep : 1;
      /* Hw calculates pvtmem address using wave128, so driver needs
       * to account for this by doubling the pvtmem size in per-wave
       * layout.
       */
      bool QCTDD10982019_double_pvtmem_size : 1;
      /* On a7xx alias.tex may hang when in between mova and (ul). */
      bool QCTDD11147232_alias_mova : 1;
      /* On some HW alias.tex may hang when predicated (i.e. between
       * predt/predf and prede).
       */
      bool QCTDD11183148_alias_pred : 1;
      /* Whether r8g8 UBWC fast-clear work correctly. */
      bool QCTDD12766770_r8g8_fc_alignment : 1;
      /* When there is a main shader with single ALU instruction
       * which has CONST access, insert dummy ALU.
       */
      bool QCTDD13523866_dummy_alu : 1;
   } quirks;
};

struct fd_dev_id {
   uint32_t gpu_id;
   uint64_t chip_id;
};

/**
 * Note that gpu-id should be considered deprecated.  For newer a6xx, if
 * there is no gpu-id, this attempts to generate one from the chip-id.
 * But that may not work forever, so avoid depending on this for newer
 * gens
 */
static inline uint32_t
fd_dev_gpu_id(const struct fd_dev_id *id)
{
   assert(id->gpu_id || id->chip_id);
   if (!id->gpu_id) {
      return ((id->chip_id >> 24) & 0xff) * 100 +
             ((id->chip_id >> 16) & 0xff) * 10 +
             ((id->chip_id >>  8) & 0xff);

   }
   return id->gpu_id;
}

/**
 * Table entry for a single GPU version
 */
struct fd_dev_rec {
   struct fd_dev_id id;
   const char *name;
   const struct fd_dev_info *info;
};

const struct fd_dev_rec *fd_dev_rec_at(unsigned index);
const struct fd_dev_rec *fd_dev_rec_find(const struct fd_dev_id *id);

/* Unmodified dev info as defined in freedreno_devices.py */
const struct fd_dev_info *fd_dev_info_raw(const struct fd_dev_id *id);

/* Complain where the table disagrees with the kernel, which knows. */
void fd_dev_check_gmem_size(const struct fd_dev_id *id, uint32_t gmem_size);

/* Helper to check if GPU is known before going any further */
static inline uint8_t
fd_dev_is_supported(const struct fd_dev_id *id) {
   assert(id);
   assert(id->gpu_id || id->chip_id);
   return fd_dev_info_raw(id) != NULL;
}

/* Final dev info with dbg options and everything else applied.  */
struct fd_dev_info fd_dev_info(const struct fd_dev_id *id);

const struct fd_dev_info *fd_dev_info_raw_by_name(const char *name);

static uint8_t
fd_dev_gen(const struct fd_dev_id *id)
{
   return fd_dev_info_raw(id)->chip;
}

static inline bool
fd_dev_64b(const struct fd_dev_id *id)
{
   return fd_dev_gen(id) >= 5;
}

/* per CCU GMEM amount reserved for depth cache for direct rendering */
#define A6XX_CCU_DEPTH_SIZE (64 * 1024)
/* per CCU GMEM amount reserved for color cache used by GMEM resolves
 * which require color cache (non-BLIT event case).
 * this is smaller than what is normally used by direct rendering
 * (RB_CCU_CNTL.GMEM bit enables this smaller size)
 * if a GMEM resolve requires color cache, the driver needs to make sure
 * it will not overwrite pixel data in GMEM that is still needed
 */
#define A6XX_CCU_GMEM_COLOR_SIZE (16 * 1024)

const char * fd_dev_name(const struct fd_dev_id *id);

void
fd_dev_info_apply_dbg_options(struct fd_dev_info *info);

#ifdef __cplusplus
} /* end of extern "C" */
#endif

#endif /* FREEDRENO_DEVICE_INFO_H */
