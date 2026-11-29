Environment Variables
=====================

Normally, no environment variables need to be set. Most of the
environment variables used by Mesa/Gallium are for debugging purposes,
but they can sometimes be useful for debugging end-user issues.

Android System Properties
-------------------------

Android (generally) uses system properties rather than environment variables to
control Mesa/Gallium behavior, although there are some exceptions to this. See
:ref:`Android System Properties <android-android-system-properties>` for
details on naming and how to set and get system property values.

LibGL environment variables
---------------------------

.. envvar:: LIBGL_DEBUG

   If defined debug information will be printed to stderr. If set to
   ``verbose`` additional information will be printed.

.. envvar:: LIBGL_ALWAYS_INDIRECT

   if set to ``true``, forces an indirect rendering context/connection.

.. envvar:: LIBGL_ALWAYS_SOFTWARE

   if set to ``true``, always use software rendering

.. envvar:: LIBGL_NO_DRAWARRAYS

   if set to ``true``, do not use DrawArrays GLX protocol (for
   debugging)

.. envvar:: LIBGL_KOPPER_DISABLE

   disable Vulkan swapchains with Zink if set to ``true``.
   In general, this should not be used unless you know what you are
   doing. Some examples of "knowing what you are doing" include:
   - using a VK driver which has no WSI implementation for your display server
   - profiling the DRI frontend against your VK driver's WSI implementation

.. envvar:: LIBGL_KOPPER_DRI2

   if set to ``true``, allow loading Zink even if X11 does not support
   explicit DRM format modifiers. In general, this should not be used
   unless you know what you are doing. Some examples of "knowing what you
   are doing" include:
   - running xrdp
   - using a VK driver which doesn't support modifiers

Core Mesa environment variables
-------------------------------

.. envvar:: MESA_NO_ERROR

   if set to 1, error checking is disabled as per :ext:`GL_KHR_no_error`.
   This will result in undefined behavior for invalid use of the API, but
   can reduce CPU use for apps that are known to be error free.

.. envvar:: MESA_DEBUG

   if set, error messages are printed to stderr. For example, if the
   application generates a ``GL_INVALID_ENUM`` error, a corresponding
   error message indicating where the error occurred, and possibly why,
   will be printed to stderr. For release builds, :envvar:`MESA_DEBUG`
   defaults to off (no debug output). :envvar:`MESA_DEBUG` accepts the
   following comma-separated list of named flags, which adds extra
   behavior to just set :envvar:`MESA_DEBUG` to ``1``:

   ``silent``
      turn off debug messages. Only useful for debug builds.
   ``flush``
      flush after each drawing command
   ``incomplete_tex``
      extra debug messages when a texture is incomplete
   ``incomplete_fbo``
      extra debug messages when a FBO is incomplete
   ``context``
      create a debug context (see ``GLX_CONTEXT_DEBUG_BIT_ARB``) and
      print error and performance messages to stderr (or
      ``MESA_LOG_FILE``).

.. envvar:: MESA_PROCESS_NAME

   if set, overrides the process name string used internally for various
   purposes (e.g. for driconf option matching, logging, artifact storage,
   etc.).

.. envvar:: MESA_LOG_LEVEL

   specifies the maximum log level

.. envvar:: MESA_LOG_FILE

   specifies a file name for logging all errors, warnings, etc., rather
   than stderr

.. envvar:: MESA_LOG_FILE_AUTO

   if set, creates a file in /tmp folder with mesa_<process_name>_<pid>_XXXXXX.log
   logging all errors, warnings, etc., rather than stderr. The XXXXXX will be replaced
   with alpha numeric character so for each run of the app a new log file will be
   created guaranteed.

.. envvar:: MESA_LOG_PREFIX

   specifies what to to include in the log prefix (linux only) - default is ``tag,level``

.. envvar:: MESA_EXTENSION_OVERRIDE

   can be used to enable/disable extensions. A value such as
   ``GL_EXT_foo -GL_EXT_bar`` will enable the ``GL_EXT_foo`` extension
   and disable the ``GL_EXT_bar`` extension. Note that this will override
   extensions override configured using driconf.

.. envvar:: MESA_EXTENSION_MAX_YEAR

   The ``GL_EXTENSIONS`` string returned by Mesa is sorted by extension
   year. If this variable is set to year X, only extensions defined on
   or before year X will be reported. This is to work-around a bug in
   some games where the extension string is copied into a fixed-size
   buffer without truncating. If the extension string is too long, the
   buffer overrun can cause the game to crash. This is a work-around for
   that.

.. envvar:: MESA_GL_VERSION_OVERRIDE

   changes the value returned by ``glGetString(GL_VERSION)`` and
   possibly the GL API type.

   -  The format should be ``MAJOR.MINOR[FC|COMPAT]``
   -  ``FC`` is an optional suffix that indicates a forward compatible
      context. This is only valid for versions >= 3.0.
   -  ``COMPAT`` is an optional suffix that indicates a compatibility
      context or :ext:`GL_ARB_compatibility` support. This is only valid
      for versions >= 3.1.
   -  GL versions <= 3.0 are set to a compatibility (non-Core) profile
   -  GL versions = 3.1, depending on the driver, it may or may not have
      the :ext:`GL_ARB_compatibility` extension enabled.
   -  GL versions >= 3.2 are set to a Core profile
   -  Examples:

      ``2.1``
         select a compatibility (non-Core) profile with GL version 2.1.
      ``3.0``
         select a compatibility (non-Core) profile with GL version 3.0.
      ``3.0FC``
         select a Core+Forward Compatible profile with GL version 3.0.
      ``3.1``
         select GL version 3.1 with :ext:`GL_ARB_compatibility` enabled
         per the driver default.
      ``3.1FC``
         select GL version 3.1 with forward compatibility and
         :ext:`GL_ARB_compatibility` disabled.
      ``3.1COMPAT``
         select GL version 3.1 with :ext:`GL_ARB_compatibility` enabled.
      ``X.Y``
         override GL version to X.Y without changing the profile.
      ``X.YFC``
         select a Core+Forward Compatible profile with GL version X.Y.
      ``X.YCOMPAT``
         select a Compatibility profile with GL version X.Y.

   -  Mesa may not really implement all the features of the given
      version. (for developers only)

.. envvar:: MESA_GLES_VERSION_OVERRIDE

   changes the value returned by ``glGetString(GL_VERSION)`` for OpenGL
   ES.

   -  The format should be ``MAJOR.MINOR``
   -  Examples: ``2.0``, ``3.0``, ``3.1``
   -  Mesa may not really implement all the features of the given
      version. (for developers only)

.. envvar:: MESA_GLSL_VERSION_OVERRIDE

   changes the value returned by
   ``glGetString(GL_SHADING_LANGUAGE_VERSION)``. Valid values are
   integers, such as ``130``. Mesa will not really implement all the
   features of the given language version if it's higher than what's
   normally reported. (for developers only)

.. envvar:: MESA_DRICONF_EXECUTABLE_OVERRIDE

   if set, overrides the "executable" string used specifically for driconf
   option matching. This takes higher precedence over more general process
   name override (e.g. MESA_PROCESS_NAME).

.. envvar:: MESA_SHADER_CACHE_DISABLE

   if set to ``true``, disables the on-disk shader cache. If set to
   ``false``, enables the on-disk shader cache when it is disabled by
   default.  Note that EGL_ANDROID_blob_cache is still enabled even
   if on-disk shader cache is disabled.

.. envvar:: MESA_SHADER_CACHE_MAX_SIZE

   if set, determines the maximum size of the on-disk cache of compiled
   shader programs. Should be set to a number optionally followed by
   ``K``, ``M``, or ``G`` to specify a size in kilobytes, megabytes, or
   gigabytes. By default, gigabytes will be assumed. And if unset, a
   maximum size of 1GB will be used.

   .. note::

      A separate cache might be created for each architecture that Mesa is
      installed for on your system. For example under the default settings
      you may end up with a 1GB cache for x86_64 and another 1GB cache for
      i386.

.. envvar:: MESA_SHADER_CACHE_DIR

   if set, determines the directory to be used for the on-disk cache of
   compiled shader programs. If set then the cache will be stored in
   ``$MESA_SHADER_CACHE_DIR/mesa_shader_cache``. If this variable is not
   set, then the cache will be stored in
   ``$XDG_CACHE_HOME/mesa_shader_cache`` (if that variable is set), or else
   within ``.cache/mesa_shader_cache`` within the user's home directory.

.. envvar:: MESA_SHADER_CACHE_SHOW_STATS

   if set to ``true``, keeps hit/miss statistics for the shader cache.
   These statistics are printed when the app terminates.

.. envvar:: MESA_DISK_CACHE_SINGLE_FILE

   if set to 1, enables the single file Fossilize DB on-disk shader
   cache implementation instead of the default Mesa-DB cache
   implementation. This implementation allows for loading of precompiled
   cache DBs via :envvar:`MESA_DISK_CACHE_READ_ONLY_FOZ_DBS` or
   :envvar:`MESA_DISK_CACHE_READ_ONLY_FOZ_DBS_DYNAMIC_LIST`. This
   implementation does not support cache size limits via
   :envvar:`MESA_SHADER_CACHE_MAX_SIZE`. If :envvar:`MESA_SHADER_CACHE_DIR`
   is set, the cache will be stored in
   ``$MESA_SHADER_CACHE_DIR/mesa_shader_cache_sf``, or else within
   ``$XDG_CACHE_HOME/mesa_shader_cache_sf`` (if that variable is set)
   or else within ``.cache/mesa_shader_cache_sf`` within the user's home
   directory.

.. envvar:: MESA_DISK_CACHE_MULTI_FILE

   if set to 1 (set by default), enables the multi file on-disk
   shader cache implementation. This implementation increases the overall
   disk usage.
   If :envvar:`MESA_SHADER_CACHE_DIR` is set, the cache will be stored in
   ``$MESA_SHADER_CACHE_DIR/mesa_shader_cache``, or else within
   ``$XDG_CACHE_HOME/mesa_shader_cache`` (if that variable is set)
   or else within ``.cache/mesa_shader_cache`` within the user's home
   directory.

.. envvar:: MESA_DISK_CACHE_READ_ONLY_FOZ_DBS

   if set with :envvar:`MESA_DISK_CACHE_SINGLE_FILE` enabled, references
   a string of comma separated file paths to read only Fossilize DB
   shader caches for loading at initialization. The file paths are
   relative to the cache directory and do not include suffixes,
   referencing both the cache DB and its index file. E.g.
   ``MESA_DISK_CACHE_SINGLE_FILE=filename1`` refers to ``filename1.foz``
   and ``filename1_idx.foz``. A limit of 8 DBs can be loaded and this limit
   is shared with :envvar:`MESA_DISK_CACHE_READ_ONLY_FOZ_DBS_DYNAMIC_LIST`.

.. envvar:: MESA_DISK_CACHE_DATABASE

   if set to 1, enables the Mesa-DB single file on-disk shader cache
   implementation instead of the default multi-file cache implementation.
   Like :envvar:`MESA_DISK_CACHE_SINGLE_FILE`, Mesa-DB reduces overall
   disk usage but Mesa-DB supports cache size limits via
   :envvar:`MESA_SHADER_CACHE_MAX_SIZE`. If
   :envvar:`MESA_SHADER_CACHE_DIR` is not set, the cache will be stored
   in ``$XDG_CACHE_HOME/mesa_shader_cache_db`` (if that variable is set)
   or else within ``.cache/mesa_shader_cache_db`` within the user's home
   directory.

.. envvar:: MESA_DISK_CACHE_DATABASE_NUM_PARTS

   specifies number of mesa-db cache parts, default is 50.

.. envvar:: MESA_DISK_CACHE_DATABASE_EVICTION_SCORE_2X_PERIOD

   Mesa-DB cache eviction algorithm calculates weighted score for the
   cache items. The weight is doubled based on the last access time of
   cache entry. By default period of weight doubling is set to one month.
   Period value is given in seconds.

.. envvar:: MESA_DISK_CACHE_READ_ONLY_FOZ_DBS_DYNAMIC_LIST

   if set with :envvar:`MESA_DISK_CACHE_SINGLE_FILE` enabled, references
   a text file that contains a new-line separated list of read only
   Fossilize DB shader caches to load. The list file is modifiable at
   runtime to allow for loading read only caches after initialization
   unlike :envvar:`MESA_DISK_CACHE_READ_ONLY_FOZ_DBS`. This variable
   takes an absolute path to the list file. The list file must exist at
   initialization for updating to occur. Cache files in the list take
   relative paths to the current cache directory like
   :envvar:`MESA_DISK_CACHE_READ_ONLY_FOZ_DBS`. A limit of 8 DBs can be
   loaded and this limit is shared with
   :envvar:`MESA_DISK_CACHE_READ_ONLY_FOZ_DBS`.

.. envvar:: MESA_DISK_CACHE_COMBINE_RW_WITH_RO_FOZ

   if set to 1, enables simultaneous use of :abbr:`RW (read-write)` and
   :abbr:`RW (read-write)` Fossilize DB caches. At first, data will be
   retrieved from the RO Fossilize cache. If data isn't found in the RO
   cache, then it will be retrieved from the RW cache.

.. envvar:: MESA_GLSL

   :ref:`shading language compiler options <envvars>`

.. envvar:: MESA_NO_MINMAX_CACHE

   when set, the minmax index cache is globally disabled.

.. envvar:: MESA_SHADER_CAPTURE_PATH

   see :ref:`Capturing Shaders <capture>`

.. envvar:: MESA_SHADER_DUMP_PATH

   see :ref:`Experimenting with Shader Replacements <replacement>`

.. envvar:: MESA_SHADER_READ_PATH

   see :ref:`Experimenting with Shader Replacements <replacement>`

.. envvar:: MESA_SPIRV_DUMP_PATH

   see :ref:`SPIR-V Shader Capture <spirv_capture>`

.. envvar:: MESA_SPIRV_READ_PATH

   see :ref:`SPIR-V Shader Replacement <spirv_replacement>`

.. envvar:: MESA_APITRACE

   if set to 1, records the GL, GLES, EGL, GLX, and WGL calls of the
   process in an apitrace trace. Needs a build with ``-Dapitrace=true``. The
   decision is made per process, so a forked child decides again, and
   Android zygote processes are never traced.

.. envvar:: MESA_GL_TRACE_FILE

   the file :envvar:`MESA_APITRACE` writes to. If it names an existing
   directory, each process writes ``<process>.<pid>.trace`` there. If it
   is unset, apitrace picks a name from the process name. If the file
   can't be opened, an error is logged and the process runs untraced.

.. envvar:: MESA_APITRACE_FLUSH_MS

   flushes the trace to the file at most this often, in milliseconds,
   and at every swap. 0 flushes only when the buffer fills or the
   process exits. The default is 100 on Android and 0 elsewhere.

.. envvar:: MESA_APITRACE_SIGNALS

   if set to 0, apitrace installs no signal handlers, or exception
   handler on Windows, so the trace isn't flushed when the process
   crashes. The default is 1.

.. envvar:: MESA_APITRACE_IMAGE_DEDUP

   if set to 0, records the contents of an EGLImage at every bind to
   ``GL_TEXTURE_EXTERNAL_OES``, even when they didn't change since the
   last bind. The default is 1.

.. envvar:: MESA_APITRACE_PRESENT

   if set to 0, doesn't record presents for processes that never swap.
   By default, until the first real swap, a blit of the largest shared
   texture to the window and an ``eglSwapBuffers`` or ``wglSwapBuffers``
   are recorded each time the process stops drawing to the framebuffer
   holding it, so replays show what was drawn.

.. envvar:: MESA_VK_VERSION_OVERRIDE

   changes the Vulkan physical device version as returned in
   ``VkPhysicalDeviceProperties::apiVersion``.

   -  The format should be ``MAJOR.MINOR[.PATCH]``
   -  This will not let you force a version higher than the driver's
      instance version as advertised by ``vkEnumerateInstanceVersion``
   -  This can be very useful for debugging but some features may not be
      implemented correctly. (For developers only)

.. envvar:: MESA_VK_WSI_PRESENT_MODE

   overrides the WSI present mode clients specify in
   ``VkSwapchainCreateInfoKHR::presentMode``. Values can be ``fifo``,
   ``relaxed``, ``mailbox`` or ``immediate``.

.. envvar:: MESA_VK_WSI_HEADLESS_SWAPCHAIN

   Forces all swapchains to be headless (no rendering will be display
   in the swapchain's window).

.. envvar:: MESA_VK_ABORT_ON_DEVICE_LOSS

   causes the Vulkan driver to call abort() immediately after detecting a
   lost device.  This is extremely useful when testing as it prevents the
   test suite from continuing on with a lost device.

.. envvar:: MESA_VK_VALIDATE_SHADER_BINARIES

   enables extra validation of shader and pipeline binaries to ensure
   consistency of driver binaries.

.. envvar:: MESA_VK_ENABLE_SUBMIT_THREAD

   for Vulkan drivers which support real timeline semaphores, this forces
   them to use a submit thread from the beginning, regardless of whether or
   not they ever see a wait-before-signal condition.

.. envvar:: MESA_VK_DEVICE_SELECT_DEBUG

   print debug info about device selection decision-making

.. envvar:: MESA_VK_TRACE

   A comma-separated list of trace types used for offline analysis. The
   option names are equal to the file extension. Traces are dumped into ``/tmp``.
   Captures can be triggered by pressing ``F1`` with the application window
   focused (Currently X11 only) or via :envvar:`MESA_VK_TRACE_FRAME` and
   :envvar:`MESA_VK_TRACE_TRIGGER`.

   .. list-table::
      :header-rows: 1

      * - File extension
        - Offline analysis tool
        - Supported drivers
      * - ``rmv``
        - Radeon Memory Visualizer
        - ``RADV``
      * - ``rgp``
        - Radeon GPU Profiler
        - ``RADV``
      * - ``rra``
        - Radeon Raytracing Analyzer
        - ``RADV``
      * - ``ctxroll``
        - Context rolls
        - ``RADV``
      * - ``rdp``
        - Radeon Developer Panel connection. Implicitly enables ``rgp``.
        - ``RADV``

   - Creating RMV captures requires the ``scripts/setup.sh`` script in the
     Radeon Developer Tools folder to be run beforehand

.. envvar:: MESA_VK_TRACE_PER_SUBMIT

   Enables per-submit capture which may be helpful for compute-only workloads.
   Disabled by default and only valid with MESA_VK_TRACE=rgp.

.. envvar:: MESA_VK_TRACE_FRAME

   Specifies a frame index at which a trace capture is automatically triggered.
   Ignored when MESA_VK_TRACE_PER_SUBMIT is enabled.

.. envvar:: MESA_VK_TRACE_TRIGGER

   Specifies a trigger file. Creating the file triggers the capture. (e.g.
   ``export MESA_VK_TRACE_TRIGGER=/tmp/trigger`` and then ``touch /tmp/trigger``)
   Ignored when MESA_VK_TRACE_PER_SUBMIT is enabled.

.. envvar:: MESA_LOADER_DRIVER_OVERRIDE

   chooses a different driver binary such as ``etnaviv`` or ``zink``.

.. envvar:: DRI_PRIME_DEBUG

   print debug info about device selection decision-making

.. envvar:: DRI_PRIME

   the default GPU is the one used by Wayland/Xorg or the one connected to a
   display. This variable allows to select a different GPU. It applies to OpenGL
   and Vulkan (in this case "select" means the GPU will be first in the reported
   physical devices list). The supported syntaxes are:

   - ``DRI_PRIME=N``: selects the Nth non-default GPU (N > 0).
   - ``DRI_PRIME=pci-0000_02_00_0``: selects the GPU connected to this PCIe bus
   - ``DRI_PRIME=vendor_id:device_id``: selects the first GPU matching these ids.

   For Vulkan it's possible to append ``!``, in which case only the selected GPU
   will be exposed to the application (e.g.: DRI_PRIME=1!).

   .. note::

      ``lspci -nn | grep VGA`` can be used to know the PCIe bus or ids to use.

.. envvar:: DRIRC_CONFIGDIR

   If set, overrides the global search-directories used when searching for
   drirc config files. The user-local one will still be used. Mostly useful for
   internal debugging. Multiple entries must be separated by ``:``.

NIR passes environment variables
--------------------------------

The following are only applicable for drivers that uses NIR, as they
modify the behavior for the common ``NIR_PASS`` and ``NIR_PASS_V`` macros,
that wrap calls to NIR lowering/optimizations.

.. envvar:: NIR_DEBUG

   a comma-separated list of debug options to apply to NIR
   shaders. Use ``NIR_DEBUG=help`` to print a list of available options.

.. envvar:: NIR_SKIP

   a comma-separated list of optimization/lowering passes to skip.

Mesa WGL driver environment variables
-------------------------------------

The following are only applicable to the Mesa WGL driver, which is in use
on Windows.

.. envvar:: WGL_FORCE_MSAA

   if set to a positive value, specifies the number of MSAA samples to
   force when choosing the display configuration.

.. envvar:: WGL_DISABLE_ERROR_DIALOGS

   if set to 1, true or yes, disables Win32 error dialogs. Useful for
   automated test-runs.

.. envvar:: WGL_SWAP_INTERVAL

   to set a swap interval, equivalent to calling
   ``wglSwapIntervalEXT()`` in an application. If this environment
   variable is set, application calls to ``wglSwapIntervalEXT()`` will
   have no effect.

Intel driver environment variables
----------------------------------------------------

.. envvar:: INTEL_BLACKHOLE_DEFAULT

   if set to 1, true or yes, then the OpenGL implementation will
   default ``GL_BLACKHOLE_RENDER_INTEL`` to true, thus disabling any
   rendering.

.. envvar:: INTEL_DEBUG

   a comma-separated list of named flags, which do various things:

   ``ann``
      annotate IR in assembly dumps
   ``bat``
      emit batch information. Can control in which frames batches
      get dumped using ``INTEL_DEBUG_BATCH_FRAME_*``, where
      ``INTEL_DEBUG_BATCH_FRAME_START`` <= frame < ``INTEL_DEBUG_BATCH_FRAME_STOP``
   ``blit``
      emit messages about blit operations
   ``blorp``
      emit messages about the blorp operations (blits & clears)
   ``buf``
      emit messages about buffer objects
   ``bt``
      emit messages binding tables
   ``capture-all``
      flag all buffers to be captured by the kernel driver when
      generating an error stage after a GPU hang
   ``clip``
      emit messages about the clip unit (for old gens, includes the CLIP
      program)
   ``color``
      use color in output
   ``cs``
      dump shader assembly for compute shaders
   ``dispatch_bkp``
      Add semaphore wait before/after dispatch call count.
      ``INTEL_DEBUG_BKP_BEFORE_DISPATCH_COUNT`` or
      ``INTEL_DEBUG_BKP_AFTER_DISPATCH_COUNT`` can control dispatch call number.
   ``do32``
      generate compute shader SIMD32 programs even if workgroup size
      doesn't exceed the SIMD16 limit
   ``draw_bkp``
      Add semaphore wait before/after draw call count.
      ``INTEL_DEBUG_BKP_BEFORE_DRAW_COUNT`` or
      ``INTEL_DEBUG_BKP_AFTER_DRAW_COUNT`` can control draw call number.
      To make test wait forever, we need to set preempt_timeout_ms and
      i915.enable_hangcheck to zero.
   ``fall``
      emit messages about performance issues (same as ``perf``)
   ``fs``
      dump shader assembly for fragment shaders
   ``gs``
      dump shader assembly for geometry shaders
   ``heaps``
      print information about the driver's heaps (ANV only)
   ``hex``
      print instruction hex dump with the disassembly
   ``l3``
      emit messages about the new L3 state during transitions
   ``mda``
      generate mda.tar files containing shader at each optimization
      pass and iteration that make progress (Gfx >= 9)
   ``mesh``
      dump shader assembly for mesh shaders
   ``no-oaconfig``
      disable HW performance metric configuration, and anything
      related to i915-perf (useful when running on simulation)
   ``nocompact``
      disable instruction compaction
   ``nodualobj``
      suppress generation of dual-object geometry shader code
   ``nofc``
      disable fast clears
   ``noccs``
      disable lossless color compression
   ``no-resource-barrier``
      disable RENDER_BARRIER instruction usage by falling back to
      PIPE_CONTROL
   ``no-jay``
      disable the Jay compiler and fall back to the older brw compiler
   ``optimizer``
      dump shader assembly to files at each optimization pass and
      iteration that make progress (Gfx < 9)
   ``pc``
      emit messages about PIPE_CONTROL instruction usage
   ``perf``
      emit messages about performance issues
   ``perfmon``
      emit messages about :ext:`GL_AMD_performance_monitor`
   ``perf-symbol-names``
      use performance counter symbols instead of the counter name
      (counter symbols are like variable names, it's sometimes easier
      to work with when you have lots of metrics to collect)
   ``reemit``
      mark all state dirty on each draw call
   ``rt``
      dump shader assembly for ray tracing shaders
   ``rt_notrace``
      skip trace rays operation (does not disable AS generation; see bvh_no_build)
   ``sf``
      emit messages about the strips & fans unit (for old gens, includes
      the SF program)
   ``shader-hash``
      emit dummy MOV instructions at the end of shaders with the shader hash
   ``soft64``
      enable implementation of software 64bit floating point support
   ``sparse``
      dump usage of sparse resources
   ``spill_fs``
      force spilling of all registers in the scalar backend (useful to
      debug spilling code)
   ``spill_vec4``
      force spilling of all registers in the vec4 backend (useful to
      debug spilling code)
   ``stall``
      inserts a stall on the GPU after each draw/dispatch command to
      wait for it to finish before starting any new work.
   ``submit``
      emit batchbuffer usage statistics
   ``sync``
      after sending each batch, wait on the CPU for that batch to
      finish rendering
   ``swsb-stall``
      Insert sync NOP after each instruction. This is only valid for Gfx12+.
   ``task``
      dump shader assembly for task shaders
   ``tcs``
      dump shader assembly for tessellation control shaders
   ``tcs8``
      force usage of 8-patches tessellation control shaders (only
      for gfx 9-11)
   ``tes``
      dump shader assembly for tessellation evaluation shaders
   ``tex``
      emit messages about textures.
   ``urb``
      emit messages about URB setup
   ``vs``
      dump shader assembly for vertex shaders
   ``wm``
      dump shader assembly for fragment shaders (same as ``fs``)
   ``cl-quiet``
      quiets the OpenCL warnings recommending use of Intel compute-runtime

.. envvar:: INTEL_DECODE

   a comma-separated list of enable/disable flags configuring the
   output produced by ``INTEL_DEBUG=bat`` (use with
   ``INTEL_DECODE=+color,-floats``) :

   ``color``
      print colored output

   ``floats``
      try to decode floating point data in buffers

   ``full``
      print additional custom information for instructions (usually
      pulling more information by inspecting memory)

   ``offsets``
      print offsets of instructions

.. envvar:: INTEL_EXTENDED_METRICS

   By default, only a standard set of GPU metrics are advertised. This
   reduces time to collect metrics and hides infrequently used metrics.
   To enable all metrics, set value to 1.

.. envvar:: INTEL_FORCE_PROBE

   A comma-separated list of device probe override values. The basic
   format is ``<pci-id>[,<pci-id>,...]``. The wildcard value of ``*``
   will specify all known PCI IDs. If ``!`` precedes a PCI ID, or the
   wildcard value, then the device support will be disabled. All
   numbers are interpreted in base 16, and a ``0x`` prefix is
   optional. Values specified later take precedence, so the wildcard
   probably should only be used at the beginning.

   Some examples :

   ``1234,!abcd``
      Device 0x1234 would be forced on and 0xabcd would be disabled.

   ``1234,!*``
      All devices are disabled since the wildcard appears later.

   ``!*,0x1234``
      All devices disabled except 0x1234 which is forced on.

   ``*,!0x1234``
      All devices are forced on, except 0x1234 which is disabled.

   ``!0x1234,1234``
      Support for device 0x1234 is forced on since the enable appears
      later.

   .. note::
      If a device requires using :envvar:`INTEL_FORCE_PROBE` to force
      it to load, then Mesa does not have full support for the device.
      It may have limited, or possibly no functionality within Mesa at
      this point. It is recommended to upgrade to a Mesa which does
      not require :envvar:`INTEL_FORCE_PROBE` for the device as soon
      as it is available.

.. envvar:: INTEL_MEASURE

   Collects GPU timestamps over common intervals, and generates a CSV report
   to show how long rendering took.  The overhead of collection is limited to
   the flushing that is required at the interval boundaries for accurate
   timestamps. By default, timing data is sent to ``stderr``.  To direct output
   to a file:

   ``INTEL_MEASURE=file=/tmp/measure.csv {workload}``

   To begin capturing timestamps at a particular frame:

   ``INTEL_MEASURE=file=/tmp/measure.csv,start=15 {workload}``

   To capture only 23 frames:

   ``INTEL_MEASURE=count=23 {workload}``

   To capture frames 15-37, stopping before frame 38:

   ``INTEL_MEASURE=start=15,count=23 {workload}``

   Designate an asynchronous control file with:

   ``INTEL_MEASURE=control=path/to/control.fifo {workload}``

   As the workload runs, enable capture for 5 frames with:

   ``$ echo 5 > path/to/control.fifo``

   Enable unbounded capture:

   ``$ echo -1 > path/to/control.fifo``

   and disable with:

   ``$ echo 0 > path/to/control.fifo``

   Select the boundaries of each snapshot with:

   ``INTEL_MEASURE=draw``
      Collects timings for every render (DEFAULT)

   ``INTEL_MEASURE=rt``
      Collects timings when the render target changes

   ``INTEL_MEASURE=batch``
      Collects timings when batches are submitted

   ``INTEL_MEASURE=frame``
      Collects timings at frame boundaries

   With ``INTEL_MEASURE=interval=5``, the duration of 5 events will be
   combined into a single record in the output.  When possible, a single
   start and end event will be submitted to the GPU to minimize
   stalling.  Combined events will not span batches, except in
   the case of ``INTEL_MEASURE=frame``.

   Collect CPU timestamps instead of GPU timestamps.  Prints results
   immediately instead of waiting for GPU execution.  Useful when used
   with interactive debug to know which frame, or where in frame, you
   are currently in.

   ``INTEL_MEASURE=cpu {workload}``

.. envvar:: INTEL_MODIFIER_OVERRIDE

   if set, determines the single DRM modifier reported back to (Vulkan)
   applications, in order to make selecting modifier deterministic
   between Vulkan driver and applications. The value can be one of the
   supported modifiers on a platform, but other values are also acceptable
   for debug purposes.

.. envvar:: INTEL_NO_HW

   if set to 1, true or yes, prevents batches from being submitted to the
   hardware. This is useful for debugging hangs, etc.

.. envvar:: INTEL_PRECISE_TRIG

   if set to 1, true or yes, then the driver prefers accuracy over
   performance in trig functions.

.. envvar:: INTEL_SHADER_OPTIMIZER_PATH

   if set, determines the directory to be used for overriding shader
   assembly. The binaries with custom assembly should be placed in
   this folder and have a name formatted as ``sha1_of_assembly.bin``.
   The SHA-1 of a shader assembly is printed when assembly is dumped via
   corresponding :envvar:`INTEL_DEBUG` flag (e.g. ``vs`` for vertex shader).
   A binary could be generated from a dumped assembly by ``brw_asm`` or ``elk_asm``.
   For :envvar:`INTEL_SHADER_ASM_READ_PATH` to work it is necessary to enable
   dumping of corresponding shader stages via :envvar:`INTEL_DEBUG`.
   It is advised to use ``nocompact`` flag of :envvar:`INTEL_DEBUG` when
   dumping and overriding shader assemblies.
   The success of assembly override would be signified by "Successfully
   overrode shader with sha1 <SHA-1>" in stderr replacing the original
   assembly.

.. envvar:: INTEL_SHADER_ASM_READ_PATH

   if set, determines the directory to be used for overriding shader
   assembly. The binaries with custom assembly should be placed in
   this folder and have a name formatted as ``sha1_of_assembly.bin``.
   The SHA-1 of a shader assembly is printed when assembly is dumped via
   corresponding :envvar:`INTEL_DEBUG` flag (e.g. ``vs`` for vertex shader).
   A binary could be generated from a dumped assembly by ``brw_asm`` or ``elk_asm``.
   For :envvar:`INTEL_SHADER_ASM_READ_PATH` to work it is necessary to enable
   dumping of corresponding shader stages via :envvar:`INTEL_DEBUG`.
   It is advised to use ``nocompact`` flag of :envvar:`INTEL_DEBUG` when
   dumping and overriding shader assemblies.
   The success of assembly override would be signified by "Successfully
   overrode shader with sha1 <SHA-1>" in stderr replacing the original
   assembly.

.. envvar:: INTEL_SHADER_BIN_DUMP_PATH

   if set, determines the directory to which the compiled shaders will be
   dumped. They will be dumped as ``sha1_of_assembly.bin``, where the sha1
   values will be the same as can be found in the :envvar:`INTEL_DEBUG`
   output, and can be used for :envvar:`INTEL_SHADER_ASM_READ_PATH` input.

   .. note::
      Unlike the text form of shader dumping, :envvar:`INTEL_DEBUG`
      does not affect on the list of shaders to dump. All generated shaders
      are always dumped if :envvar:`INTEL_SHADER_BIN_DUMP_PATH` variable is
      set.

.. envvar:: INTEL_SHADER_DUMP_FILTER

   Only dump information about shaders that match the specified hexadecimal
   source hash.

.. envvar:: INTEL_SIMD_DEBUG

   a comma-separated list of named flags, which control simd dispatch widths:

   ``fs8``
      allow generation of SIMD8 fragment shader
   ``fs16``
      allow generation of SIMD16 fragment shader
   ``fs32``
      allow generation of SIMD32 fragment shader
   ``cs8``
      allow generation of SIMD8 compute shader
   ``cs16``
      allow generation of SIMD16 compute shader
   ``cs32``
      allow generation of SIMD32 compute shader
   ``ts8``
      allow generation of SIMD8 task shader
   ``ts16``
      allow generation of SIMD16 task shader
   ``ts32``
      allow generation of SIMD32 task shader
   ``ms8``
      allow generation of SIMD8 mesh shader
   ``ms16``
      allow generation of SIMD16 mesh shader
   ``ms32``
      allow generation of SIMD32 mesh shader
   ``rt8``
      allow generation of SIMD8 ray-tracing shader
   ``rt16``
      allow generation of SIMD16 ray-tracing shader
   ``rt32``
      allow generation of SIMD32 ray-tracing shader

   If none of widths for particular shader stage was specified, then all
   widths are allowed.

.. envvar:: INTEL_THREADS_PER_EU_MIN

   Allows the user to specify the minimum number of threads per execution unit (EU).
   This environment variable affects brw and jay backends on Xe3+ platforms.
   The only valid entries for this setting are integers within the range [4, 10].
   The reason for this is that the hardware only supports specific per-thread
   chunks in multiples of 32 (with the exception of 224 GRFs):

   Supported per-thread chunk sizes::

      32 | 64 | 96 | 128 | 160 | 192 | 256

   Then we have the hardware constraints of 10 threads max per EU and a max size
   of 1024 GRFs that an EU can support.

   With number of threads (T), the per-thread GRF size (G) can be determined by
   the following equation, where we are rounding down to the nearest multiple
   of 32::

      ROUND_DOWN_TO(1024 / T, 32) = G

      T = 10, G = 96  (maximum threads per EU)
      T = 9,  G = 96  (9 threads will become 10)
      T = 8,  G = 128
      T = 7,  G = 128 (7 threads will become 8)
      T = 6,  G = 160
      T = 5,  G = 192
      T = 4,  G = 256 (minimum threads per EU)

   Note that 7 and 9 threads aren't really supported either due to the per-thread
   chunk size constraints, so the GRF sizes will round down to the nearest size
   32 chunk, which means that 7 threads become 8, while 9 threads become 10.

   Note this variable should be used with ``MESA_SHADER_CACHE_DISABLE=true`` to
   avoid conflicting with existing shader cache entries.

.. envvar:: INTEL_THREADS_PER_EU_SET

   Forces a set number of threads per EU. This overrides the default number of
   threads per EU to the specified value, including overriding :envvar:`INTEL_THREADS_PER_EU_MIN`.
   Otherwise, this behaves exactly as :envvar:`INTEL_THREADS_PER_EU_MIN`.

.. envvar:: INTEL_THREADS_PER_EU_SRCHASH

   Limits the usage of :envvar:`INTEL_THREADS_PER_EU_MIN` and :envvar:`INTEL_THREADS_PER_EU_SET` to
   a specified shader hash. Requires ``0x`` prefix in the hash value.
   For example: ``0xFFFFFFFF``

.. envvar:: MDA_OUTPUT_DIR

   Directory where the mda.tar files generated when using INTEL_DEBUG=mda or ANV_DEBUG=shader-dump are
   going to be written to. If set, use that directory. If not set, create and
   use a ``NAME_PID_mda`` subdirectory, where ``NAME`` is the process name and
   ``PID`` is the process ID. If directory creation fails, use the current
   directory.

   Archives being written have a unique ``.tmp-XXXXXX`` suffix before
   ``.mda.tar`` and are renamed to their final names when closed. Incomplete
   archives keep their temporary names and can still be inspected with ``mda``.

.. envvar:: MDA_PREFIX

   Prefix added to the mda.tar filenames generated when using INTEL_DEBUG=mda.
   If set to ``timestamp`` it will generate the current time/date as prefix.

.. envvar:: MDA_FILTER

   When set, will only generate mda.tar files which names contain any of the
   comma-separated filter values as substrings.

Anvil(ANV) driver environment variables
---------------------------------------

.. envvar:: ANV_DEBUG

  Accepts the following comma-separated list of flags:

  ``desc-dirty``
    Print out what dirties descriptors
  ``experimental``
    Enable experimental features
  ``no-gpl``
    Disables `VK_EXT_graphics_pipeline_library` support
  ``no-sparse``
    Disables sparse support
  ``sparse-trtt``
    Forces use of TR-TT hardware for sparse support
  ``video-decode``
    Enables video decoding support
  ``video-encode``
    Enables video encoding support
  ``shader-hash``
    Emits dummy (MI_STORE_DATA_IMM) instructions containing the shader
    source hash, preceding shader programming instructions (internal
    shaders & ray-tracing shaders are omitted)
  ``no-slab``
    Disables the slab subsystem, which optimizes memory usage by allowing
    application buffers to share GEM buffers.
  ``shader-print``
    Allow developer print traces added by `brw_nir_printf` to be
    printed out on the console

   If defined to ``1`` or ``true``, this will prevent usage of self
   modifying command buffers to implement ``vkCmdExecuteCommands``. As
   a result of this, it will also disable :ext:`VK_KHR_performance_query`.

.. envvar:: ANV_DEBUG_WAIT_FOR_ATTACH

   If defined, the value is parsed as a regular expression. If the current
   process name matches the regex, ANV will wait 30 seconds for a debugger
   to attach before starting device creation.

.. envvar:: ANV_PRIMITIVE_REPLICATION_MAX_VIEWS

   Specifies up to how many view shaders can be lowered to handle
   :ext:`VK_KHR_multiview`. Beyond this number, multiview is implemented
   using instanced rendering. If unspecified, the value default to
   ``2``.

.. envvar:: ANV_PRINTF_BUFFER_SIZE

   Specifies the size of the printf buffer.

.. envvar:: anv_queue_override

   Override exposed queue families & counts. The variable is a comma
   separated list of queue overrides. To override the number queues:

   - ``gc`` is for graphics queues with compute support
   - ``g`` is for graphics queues with no compute support
   - ``c`` is for compute queues with no graphics support
   - ``v`` is for video queues with no graphics support
   - ``b`` is for copy (blitter) queues with no graphics support

   For example, ``anv_queue_override=gc=2,c=1`` would override the number
   of advertised queues to be 2 queues with graphics+compute support,
   and 1 queue with compute-only support.

   ``anv_queue_override=c=1`` would override the number of advertised
   queues to include 1 queue with compute-only support, but it will
   not change the number of graphics+compute queues.

   ``anv_queue_override=gc=0,c=1`` would override the number of
   advertised queues to include 1 queue with compute-only support, and
   it would override the number of graphics+compute queues to be 0.

.. envvar:: ANV_SYS_MEM_LIMIT

   Changes the amount of system memory that is available for graphics usage in
   the Vulkan system memory heap. The variable accepts an integer from 10 to
   100, which represents the percentage of system memory that will be used as
   the host memory heap size. The default value is 75 if the system has more
   than 4GB of system RAM, 50 otherwise.

   Note that this memory is shared between the application's Vulkan allocations
   and the system's general needs. If a value too close to 100 is set and fully
   used, the driver may not have enough memory for its data structures and the
   application may fail to perform system allocations (e.g., malloc()), which
   may lead to errors or excessive memory swapping.

   This option can also be used to limit memory usage by memory-hungry
   applications.

Hasvk driver environment variables
---------------------------------------

.. envvar:: HASVK_DISABLE_SECONDARY_CMD_BUFFER_CALLS

   If defined to ``1`` or ``true``, this will prevent usage of self
   modifying command buffers to implement ``vkCmdExecuteCommands``. As
   a result of this, it will also disable :ext:`VK_KHR_performance_query`.

.. envvar:: HASVK_ALWAYS_BINDLESS

   If defined to ``1`` or ``true``, this forces all descriptor sets to
   use the internal :ref:`Bindless model`.

.. envvar:: HASVK_QUEUE_OVERRIDE

   Override exposed queue families & counts. The variable is a comma
   separated list of queue overrides. To override the number queues:

   - ``gc`` is for graphics queues with compute support
   - ``g`` is for graphics queues with no compute support
   - ``c`` is for compute queues with no graphics support
   - ``v`` is for video queues with no graphics support
   - ``b`` is for copy (blitter) queues with no graphics support

   For example, ``HASVK_QUEUE_OVERRIDE=gc=2,c=1`` would override the
   number of advertised queues to be 2 queues with graphics+compute
   support, and 1 queue with compute-only support.

   ``HASVK_QUEUE_OVERRIDE=c=1`` would override the number of
   advertised queues to include 1 queue with compute-only support, but
   it will not change the number of graphics+compute queues.

   ``HASVK_QUEUE_OVERRIDE=gc=0,c=1`` would override the number of
   advertised queues to include 1 queue with compute-only support, and
   it would override the number of graphics+compute queues to be 0.

.. envvar:: HASVK_USERSPACE_RELOCS

   If defined to ``1`` or ``true``, this forces ANV to always do
   kernel relocations in command buffers. This should only have an
   effect on hardware that doesn't support soft-pinning (Ivybridge,
   Haswell, Cherryview).

DRI environment variables
-------------------------

.. envvar:: MESA_DRI3_DISABLE_PRESENT_WAIT_FENCE

   Controls the X11 Present wait-fence bridge and the shared KGSL
   presentation-completion wait. The default is ``false`` for native
   Wayland EGL contexts using KGSL on Adreno 740 (Snapdragon 8 Gen 2)
   and for X11 contexts, including Xwayland and Termux:X11. Other
   native Wayland EGL contexts default to ``true``.

   Set ``1`` to disable both presentation mechanisms, or ``0`` to keep
   them enabled, including the conservative KGSL completion wait on
   native Wayland. This does not disable resource submission, OpenGL
   synchronization objects, or EGL native fences. Disabling the wait
   does not add an asynchronous fence handoff to the compositor; visual
   correctness still depends on the existing buffer synchronization.

.. envvar:: DRI_NO_MSAA

   disable MSAA for GLX/EGL MSAA visuals


Vulkan mesa device select layer environment variables
-----------------------------------------------------

.. envvar:: MESA_VK_DEVICE_SELECT

   when set to "list" prints the list of devices.
   when set to "vid:did" number from PCI device. That PCI device is
   selected as default. The default device is returned as the first
   device in vkEnumeratePhysicalDevices API.
   Using "vid:did!" will have the same effect as using the
   ``MESA_VK_DEVICE_SELECT_FORCE_DEFAULT_DEVICE`` variable.

.. envvar:: MESA_VK_DEVICE_SELECT_FORCE_DEFAULT_DEVICE

   when set to 1, the device identified as default will be the only
   one returned in vkEnumeratePhysicalDevices API.


EGL environment variables
-------------------------

Mesa EGL supports different sets of environment variables. See the
:doc:`Mesa EGL <egl>` page for the details.

Gallium environment variables
-----------------------------

.. envvar:: GALLIUM_HUD

   draws various information on the screen, like framerate, CPU load,
   driver statistics, performance counters, etc. Set
   :envvar:`GALLIUM_HUD` to ``help`` and run e.g. ``glxgears`` for more info.

.. envvar:: GALLIUM_HUD_PERIOD

   sets the HUD update rate in seconds (float). Use zero to update every
   frame. The default period is 1/2 second.

.. envvar:: GALLIUM_HUD_VISIBLE

   control default visibility, defaults to true.

.. envvar:: GALLIUM_HUD_OPACITY

   control background opacity as an integer percentage (1-100), defaults to 66%.

.. envvar:: GALLIUM_HUD_TOGGLE_SIGNAL

   toggle visibility via user specified signal. Especially useful to
   toggle HUD at specific points of application and disable for
   unencumbered viewing the rest of the time. For example, set
   :envvar:`GALLIUM_HUD_VISIBLE` to ``false`` and
   :envvar:`GALLIUM_HUD_TOGGLE_SIGNAL` to ``10`` (``SIGUSR1``). Use
   ``kill -10 <pid>`` to toggle the HUD as desired.

.. envvar:: GALLIUM_HUD_SCALE

   Scale HUD by an integer factor, for high DPI displays. Default is 1.

.. envvar:: GALLIUM_HUD_ROTATION

   Rotate the HUD by an integer number of degrees, the specified value must be
   a multiple of 90. Default is 0.

.. envvar:: GALLIUM_HUD_DUMP_DIR

   specifies a directory for writing the displayed HUD values into
   files.

.. envvar:: GALLIUM_DRIVER

   useful in combination with :envvar:`LIBGL_ALWAYS_SOFTWARE` = ``true`` for
   choosing one of the software renderers ``softpipe`` or ``llvmpipe``.

.. envvar:: GALLIUM_LOG_FILE

   specifies a file for logging all errors, warnings, etc. rather than
   stderr.

.. envvar:: GALLIUM_PRINT_OPTIONS

   if non-zero, print all the Gallium environment variables which are
   used, and their current values.

.. envvar:: GALLIUM_TRACE

   If set, this variable will cause the trace output to be written to the
   specified file. Paths may be relative or absolute; relative paths are relative
   to the working directory.  For example, setting it to "trace.xml" will cause
   the trace to be written to a file of the same name in the working directory.

.. envvar:: GALLIUM_TRACE_TC

   If enabled while trace is active, this variable specifies that the threaded context
   should be traced for drivers which implement it. By default, the driver thread is traced,
   which will include any reordering of the command stream from threaded context.

.. envvar:: GALLIUM_TRACE_TRIGGER

   If set while trace is active, this variable specifies a filename to monitor.
   Once the file exists (e.g., from the user running 'touch /path/to/file'), a single
   frame will be recorded into the trace output.
   Paths may be relative or absolute; relative paths are relative to the working directory.

.. envvar:: GALLIUM_DUMP_CPU

   if non-zero, print information about the CPU on start-up

.. envvar:: TGSI_PRINT_SANITY

   if set, do extra sanity checking on TGSI shaders and print any errors
   to stderr.

.. envvar:: DRAW_FSE

   Enable fetch-shade-emit middle-end even though its not correct (e.g.
   for Softpipe)

.. envvar:: DRAW_NO_FSE

   Disable fetch-shade-emit middle-end even when it is correct

.. envvar:: DRAW_USE_LLVM

   if set to zero, the draw module will not use LLVM to execute shaders,
   vertex fetch, etc.

.. envvar:: ST_DEBUG

   controls debug output from the Mesa/Gallium state tracker. Setting to
   ``tgsi``, for example, will print all the TGSI shaders. See
   :file:`src/mesa/state_tracker/st_debug.c` for other options.

.. envvar:: GALLIUM_OVERRIDE_CPU_CAPS

   Override CPU capabilities for LLVMpipe and Softpipe, possible values for x86:
   ``nosse``
   ``sse``
   ``sse2``
   ``sse3``
   ``ssse3``
   ``sse4.1``
   ``avx``

.. _rusticl-env-var:

Rusticl environment variables
-----------------------------

.. envvar:: RUSTICL_DEVICE_TYPE

   allows to overwrite the device type of devices. Possible values are
   ``accelerator``, ``cpu``, ``custom`` and ``gpu``

.. envvar:: RUSTICL_CL_VERSION

   overwrites the auto detected OpenCL version of all devices. Specified as
   ``major.minor``.

.. envvar:: RUSTICL_ENABLE

   a comma-separated list of drivers to enable CL on. An optional list of
   comma-separated integers can be passed per driver to specify which devices
   to enable. Examples:

   -  ``RUSTICL_ENABLE=iris`` (enables all iris devices)
   -  ``RUSTICL_ENABLE=iris:1,radeonsi:0,2`` (enables second iris and first
      and third radeonsi device)

   Supported drivers (decent support with maybe a few conformance issues or bugs):
   ``iris``,
   ``llvmpipe``,
   ``nouveau``,
   ``panfrost``,
   ``radeonsi``,
   Experimental drivers (unknown level of support, expect conformance issues or major bugs):
   ``r600``

.. envvar:: RUSTICL_FEATURES

   a comma-separated list of features to enable. Those are disabled by default
   as they might not be stable enough or break OpenCL conformance.

   - ``fp64`` enables OpenCL double support
   - ``intel`` enables various Intel OpenCL extensions

.. envvar:: RUSTICL_DEBUG

   a comma-separated list of debug channels to enable.

   - ``allow_invalid_spirv`` disables validation of any input SPIR-V
   - ``clc`` dumps all OpenCL C source being compiled
   - ``memory`` enables debugging of memory objects
   - ``nir`` dumps nirs in various compilation stages. Might print nothing if shader caching is
             enabled.
   - ``no_reuse_context`` pipe_contexts are not recycled
   - ``no_variants`` disable kernel variants (e.g. specialized binaries for offsets == 0)
   - ``perf`` prints a warning when hitting slow paths once
   - ``perfspam`` same as perf, but doesn't skip same warnings
   - ``program`` dumps compilation logs to stderr
   - ``sync`` waits on the GPU to complete after every event
   - ``untyped_pointers`` enables support for SPV_KHR_untyped_pointers
   - ``use_llvm_spirv_target`` uses the LLVM SPIR-V target instead of the SPIRV-LLVM-Translator
   - ``validate`` validates any internally generated SPIR-Vs, e.g. through compiling OpenCL C code

.. envvar:: RUSTICL_MAX_WORK_GROUPS

   Limits the amount of threads per dimension in a work-group. Useful for splitting up long running
   tasks to increase responsiveness or to simulate the lowering of huge global sizes for testing.

.. _teflon-env-var:

Teflon environment variables
-----------------------------

.. envvar:: TEFLON_DEBUG

   If set to ``verbose``, debug information is printed to stdout.

.. envvar:: TEFLON_DUMP_OUTPUT

   Dumps the output buffers to a file on disk. Useful for comparing the outputs
   from the CPU, proprietary drivers, and Mesa to check for convergence.

.. envvar:: TEFLON_ENABLE_CACHE

   If set, the models generated by ``test_teflon`` are stored in an on-disk cache.

.. envvar:: TEFLON_TEST_DATA

   Points to a directory containing models (``.tflite`` files) to be executed by
   `test_teflon`. Usually, this is set to ``$BUILD/src/gallium/targets/teflon/tests``.

.. envvar:: TEFLON_TEST_DELEGATE

   Points to the external delegate library path. Usually, this is set to
   ``libteflon.so``.

.. _clc-env-var:

clc environment variables
-----------------------------

.. envvar:: CLC_DEBUG

   a comma-separated list of debug channels to enable.

   - ``dump_llvm`` Dumps all generated LLVM IRs
   - ``dump_spirv`` Dumps all compiled, linked and specialized SPIR-Vs
   - ``verbose`` Enable debug logging of clc code

Softpipe driver environment variables
-------------------------------------

.. envvar:: SOFTPIPE_DEBUG

   a comma-separated list of named flags, which do various things:

   ``vs``
      Dump vertex shader assembly to stderr
   ``fs``
      Dump fragment shader assembly to stderr
   ``gs``
      Dump geometry shader assembly to stderr
   ``cs``
      Dump compute shader assembly to stderr
   ``no_rast``
      rasterization is disabled. For profiling purposes.
   ``use_llvm``
      the Softpipe driver will try to use LLVM JIT for vertex
      shading processing.

LLVMpipe driver environment variables
-------------------------------------

.. envvar:: LP_NO_RAST

   if set LLVMpipe will no-op rasterization

.. envvar:: LP_DEBUG

   a comma-separated list of debug options is accepted. See the source
   code for details.

.. envvar:: LP_PERF

   a comma-separated list of options to selectively no-op various parts
   of the driver. See the source code for details.

.. envvar:: LP_NUM_THREADS

   an integer indicating how many threads to use for rendering. Zero
   turns off threading completely. The default value is the number of
   CPU cores present.

.. envvar:: LP_CONTEXT_RESET_FILE

   a file path. If set, contexts using the LOSE_CONTEXT_ON_RESET strategy will
   check it for the presence and modification time of a file and trigger an
   emulated device reset if they were created before the last modification time.

   Currently not available on Windows.

VMware SVGA driver environment variables
----------------------------------------

.. envvar:: SVGA_FORCE_SWTNL

   force use of software vertex transformation

.. envvar:: SVGA_NO_SWTNL

   don't allow software vertex transformation fallbacks (will often
   result in incorrect rendering).

.. envvar:: SVGA_DEBUG

   for dumping shaders, constant buffers, etc. See the code for details.

.. envvar:: SVGA_EXTRA_LOGGING

   if set, enables extra logging to the ``vmware.log`` file, such as the
   OpenGL program's name and command line arguments.

.. envvar:: SVGA_NO_LOGGING

   if set, disables logging to the ``vmware.log`` file. This is useful
   when using Valgrind because it otherwise crashes when initializing
   the host log feature.

See the driver code for other, lesser-used variables.

VA-API environment variables
----------------------------

.. envvar:: VAAPI_MPEG4_ENABLED

   enable MPEG4 for VA-API, disabled by default.

termux-va bridge environment variables
--------------------------------------

The termux-va bridge forwards VA-API video decoding over a Unix socket to
the termux-va daemon running in Termux (Android MediaCodec hardware
decode).  See :doc:`termux-va`.

.. envvar:: TERMUX_VA_BRIDGE

   ``1``/``true`` forces the bridge on, ``0``/``false`` forces it off.
   When unset, the bridge activates automatically if ``TERMUX_VA_SOCKET``
   or ``TERMUX_VA_SOCKET_DIR`` is set, or if the default endpoint exists
   as a socket.

.. envvar:: TERMUX_VA_SOCKET

   Full path of the daemon's Unix socket file, overriding the default
   ``/tmp/termux-va/termux-va.sock`` (the container-side view of the
   Termux ``$TMPDIR/termux-va/`` shared-tmp directory).

.. envvar:: TERMUX_VA_SOCKET_DIR

   Directory containing the socket; ``termux-va.sock`` is appended.
   Takes effect when ``TERMUX_VA_SOCKET`` is unset.  The same two
   variables are understood by the daemon itself, so one setting covers
   both ends.

.. envvar:: TERMUX_VA_GPU_BACKEND

   selects how the bridge creates the underlying screen that hosts the
   decode surfaces:

   - ``auto`` (default): try the stock loader and fall back to llvmpipe.  The KGSL alias is not attempted automatically.
   - ``kgsl``: force the KGSL Freedreno alias.  GPU submission uses
     ``/dev/kgsl-3d0`` while the handed fd remains the control/identity fd.
     EGL and GLX loader selection follows this value, so
     ``MESA_LOADER_DRIVER_OVERRIDE=kgsl`` and ``FD_FORCE_KGSL=1`` are not
     required separately.
   - ``drm``: use stock loader selection only.
   - ``sw``: use llvmpipe only; no GPU is needed for the CPU frame-copy paths.

.. envvar:: TERMUX_VA_X11_DRI3

   set to ``1``, ``true`` or ``on`` to enable the process-local DRI3 Open
   fallback in ``libtva_drm_shim_wayland.so`` when it is preloaded. This
   requires an X11-enabled shim build. If an X server returns ``BadMatch``
   for a checked DRI3 Open request, the shim supplies a real descriptor for
   ``/dev/kgsl-3d0`` so Chromium can initialize its X11 GBM device. Successful
   replies and unrelated requests are passed through. This is disabled by
   default and does not expose a DRM node system-wide.

   On Termux:X11, use ``--use-angle=gles-egl`` to import the resulting
   DMA-BUFs through EGL. The GLX-backed ``--use-angle=gles`` path may display
   black native-pixmap contents even after GBM initialization succeeds.

.. envvar:: TERMUX_VA_DISABLE_AVC

   set to ``1``, ``true`` or ``on`` to hide the H.264/AVC profiles from
   libva.  ``TERMUX_VA_DISABLE_H264`` is accepted as a compatibility alias.

.. envvar:: TERMUX_VA_DISABLE_HEVC

   set to ``1``, ``true`` or ``on`` to hide the HEVC Main profile from libva.

.. envvar:: TERMUX_VA_DISABLE_VP9

   set to ``1``, ``true`` or ``on`` to hide the VP9 Profile 0 profile from
   libva.

.. envvar:: TERMUX_VA_DISABLE_AV1

   set to ``1``, ``true`` or ``on`` to hide the AV1 Main profile from libva.
   This is useful when Android exposes only a software MediaCodec component
   for AV1, so applications can use their native software decoder instead.

.. envvar:: DMD_WANT_SHM

   set to ``0`` to disable the memfd shared-memory frame transport
   (zero-copy) and always receive frames inline on the socket.  The
   ``DMD_`` prefix is kept for compatibility with the upstream protocol
   tooling.

.. envvar:: TERMUX_VA_PIPELINE_DEPTH

   sets the bridge's normal pending-picture depth to a value from 2 to 32
   (default 6).
   When shared-memory transport is enabled, the value is clamped to the
   daemon's ``SHM_SLOTS`` limit.

.. envvar:: DMD_VA_CPU_COPY

   controls how staged frames are copied into bridge surfaces.  On the KGSL
   backend CPU-mapped writes are enabled by default to make the cache handoff
   to a separate Vulkan/KGSL importer explicit.  Set to ``0``, ``false`` or
   ``off`` to retain the asynchronous Gallium ``texture_subdata`` path; set
   to any other non-empty value to force CPU copies.

.. envvar:: DMD_VA_CONTIGUOUS_DMABUF

   controls the NV12 surface layout exported to consumers.  Set to ``1``,
   ``true`` or ``on`` to place both planes in one dma-buf, or to ``0`` (or any
   other value) to retain separate plane objects.  When unset, the bridge
   automatically selects the single-object layout for a KGSL-only container
   that has no DRM render node; this is required by Chromium's current native
   pixmap importer.  ``TERMUX_VA_CONTIGUOUS_DMABUF`` is an alias.

.. envvar:: DMD_VA_LOG

   set to ``1`` to enable the bridge's daemon-client logging on stderr.

.. envvar:: LIBVA_DRIVER_NAME

   set to ``termuxva`` to make libva load the bridge through the
   ``termuxva_drv_video.so`` megadriver symlink (recommended; automatic
   driver discovery does not know the bridge).

VC4 driver environment variables
--------------------------------

.. envvar:: VC4_DEBUG

   a comma-separated list of named flags, which do various things. Use
   ``VC4_DEBUG=help`` to print a list of available options.

V3D/V3DV driver environment variables
-------------------------------------

.. envvar:: V3D_DEBUG

   a comma-separated list of debug options. Use ``V3D_DEBUG=help`` to
   print a list of available options.

.. envvar:: V3D_MAX_BO_CACHE_SIZE

   if set, determines the maximum size (in Mb) of the cache with free BOs that
   can be reused in v3d. Default value is 64Mb.

.. envvar:: V3DV_MAX_BO_CACHE_SIZE

   if set, determines the maximum size (in Mb) of the cache with free BOs that
   can be reused in v3dv. Default value is 64Mb.

.. _radv env-vars:

RADV driver environment variables
---------------------------------

.. envvar:: RADV_DEBUG

   a comma-separated list of named flags, which do various things:

   ``llvm``
      enable LLVM compiler backend. Only available in debug builds.
   ``allbos``
      force all allocated buffers to be referenced in submissions
   ``bo_history``
      dump the BO history to /tmp/radv_bo_history.log after each BO operations
   ``checkir``
      validate the LLVM IR before LLVM compiles the shader
   ``dumpibs``
     dump IBs (command streams)
   ``dump_trap_handler``
      dump the trap handler shader
   ``epilogs``
      dump fragment shader epilogs
   ``extra_md``
      add extra information in bo metadata to help tools (umr)
   ``fullsync``
      synchronize all pending work after all draws/dispatches (this includes
      syncshaders but also flushes all caches)
   ``hang``
      enable GPU hangs detection and dump a report to
      $HOME/radv_dumps_<pid>_<time> if a GPU hang is detected
   ``img``
      Print image info
   ``info``
      show GPU-related information
   ``metashaders``
      dump internal meta shaders
   ``noatocdithering``
      disable dithering for alpha to coverage
   ``nobinning``
      disable primitive binning
   ``nocache``
      disable shaders cache
   ``nodcc``
      disable Delta Color Compression (DCC) on images
   ``nodisplaydcc``
      disable Delta Color Compression (DCC) on displayable images
   ``noeso``
      disable VK_EXT_shader_object
   ``nofastclears``
      disable fast color/depthstencil clears
   ``nofmask``
      disable FMASK compression on MSAA images (GFX6-GFX10.3)
   ``nogpl``
      disable VK_EXT_graphics_pipeline_library
   ``nohiz``
      disable HIZ for depthstencil images
   ``noibchaining``
      disable chaining IB buffers
   ``nomeshshader``
      disable mesh shader support on GFX10.3+
   ``nongg``
      disable NGG for GFX10 and GFX10.3
   ``nonggc``
      disable NGG culling for GFX10 and GFX10.3
   ``nort``
      skip executing vkCmdTraceRays and ray queries (RT extensions will still be
      advertised)
   ``nosmemmitigation``
      don't mitigate SMEM memory access issues on GFX6-7
   ``notccompatcmask``
      disable TC-compat CMASK for MSAA surfaces
   ``notmz``
      disable TMZ (trusted memory zone) support
   ``noumr``
      disable UMR dumps during GPU hang detection (only with
      :envvar:`RADV_DEBUG` = ``hang``)
   ``novideo``
      disable all video extensions
   ``novrsflatshading``
      disable VRS for flat shading (only on GFX10.3+)
   ``preoptir``
      Dump backend IR (ACO or LLVM) before any optimizations.
   ``prologs``
      dump vertex shader prologs
   ``psocachestats``
     dump PSO cache stats (hits/misses) to verify precompilation of shaders
   ``pso_history``
     dump PSO history (pipeline hash + shader VA) to /tmp/radv_pso_history.log.
     Useful for debugging GPU hangs with UMR and Fossilize.
   ``shaders``
      dump shaders
   ``shaderstats``
      dump shader statistics
   ``shadowregs``
      enable register shadowing
   ``spirv``
      dump SPIR-V
   ``startup``
      display info at startup
   ``syncshaders``
      synchronize shaders after all draws/dispatches
   ``vs``
      Dump vertex shaders.
   ``tcs``
      Dump tessellation control shaders.
   ``tes``
      Dump tessellation evaluation shaders.
   ``gs``
      Dump geometry shaders.
   ``ps``
      Dump fragment shaders.
   ``task``
      Dump task shaders.
   ``mesh``
      Dump mesh shaders.
   ``cs``
      Dump compute (and ray tracing) shaders.
   ``nir``
      Dump NIR for selected shader stages.
   ``ir``
      Dump backend IR (ACO or LLVM) for selected shader stages.
   ``asm``
      Dump shader disassembly for selected shader stages.
   ``bvh4``
      Use bvh4 encoding on GPUs that support bvh8 encoding.
   ``validatevas``
      Enable tracking of VA ranges for radv_build_is_valid_va.
   ``vm``
      add a gap between all VA allocations to check for page faults
   ``nocachecompat``
      disable changes to code generation which increases shader cache compatiblity
      between devices
   ``noheap``
      disable VK_EXT_descriptor_heap

.. envvar:: RADV_QUEUE_DISABLE

   a comma-separated list of named queues to disable for testing purposes:

   ``gfx``
      disable the general/gfx queue
   ``compute``
      disable the compute queue
   ``vdec``
      disable the video decode queue
   ``venc``
      disable the video encode queue
   ``transfer``
      disable the transfer queue
   ``sparse``
      disable the sparse queue

.. envvar:: RADV_FORCE_VRS

   allow to force per-pipeline vertex VRS rates on GFX10.3+. This is only
   forced for pipelines that don't explicitly use VRS or flat shading.
   The supported values are 2x2, 1x2, 2x1 and 1x1. Only for testing purposes.

.. envvar:: RADV_FORCE_VRS_CONFIG_FILE

   similar to ``RADV_FORCE_VRS`` but allow to configure from a file. If present,
   this supersedes ``RADV_FORCE_VRS``. This only affects GFX10.3 APUs.

.. envvar:: RADV_PERFTEST

   a comma-separated list of named flags, which do various things:

   ``cswave32``
      enable wave32 for compute shaders (GFX10+)
   ``dccmsaa``
      enable DCC for MSAA images
   ``dmashaders``
      upload shaders to invisible VRAM (might be useful for non-resizable BAR systems)
   ``gewave32``
      enable wave32 for vertex/tess/geometry shaders (GFX10+)
   ``localbos``
      enable local BOs
   ``lowlatencydec``
      Enable low latency decoding
   ``lowlatencyenc``
      Enable low latency encoding
   ``nggc``
      enable NGG culling for GFX11+
   ``nircache``
      cache per-stage NIR for graphics pipelines
   ``nogttspill``
      disable GTT spilling when allocating memory
   ``nosam``
      disable optimizations that get enabled when all VRAM is CPU visible.
   ``pswave32``
      enable wave32 for pixel shaders (GFX10+)
   ``rtcps``
      enable CPS lowering mode instead of function calls for RT
   ``rtwave64``
      enable wave64 for ray tracing shaders (GFX10+)
   ``sam``
      enable optimizations to move more driver internal objects to VRAM.

.. envvar:: RADV_EXPERIMENTAL

   a comma-separated list of named flags, which do various things:

   ``bfloat16``
      enable bfloat16 cooperative matrix support on GFX11-11.5
   ``emulate_rt``
      forces ray-tracing to be emulated in software on GFX10_3+ and enables
      rt extensions with older hardware.
   ``hic``
      enable experimental implementation of VK_EXT_host_image_copy on GFX9
   ``msrtss``
      enable experimental implementation of
      VK_EXT_multisampled_render_to_single_sampled
   ``sparse``
      enable experimental sparse binding and sparse residency on GPUs where we don't support it by default (GFX6, GFX7-8 APUs)
   ``transfer_queue``
      enable experimental transfer queue support (GFX9+, not yet spec compliant)
   ``video_decode``
      enable experimental video decoding support on GFX6-9
   ``video_encode``
      enable experimental video encoding support on GFX6-9
   ``elf``
      Use the ELF format internally for shader binaries. Requires RADV to be compiled with LLVM support.

.. envvar:: RADV_TEX_ANISO

   force anisotropy filter (up to 16)

.. envvar:: RADV_THREAD_TRACE_BUFFER_SIZE

   set the SQTT/RGP buffer size in bytes (default value is 32MiB, the buffer is
   automatically resized if too small, except for per-submit captures)

.. envvar:: RADV_THREAD_TRACE_CACHE_COUNTERS

   enable/disable SQTT/RGP cache counters on GFX10+ (enabled by default)

.. envvar:: RADV_THREAD_TRACE_INSTRUCTION_TIMING

   enable/disable SQTT/RGP instruction timing (enabled by default)

.. envvar:: RADV_THREAD_TRACE_INSTRUCTION_TIMING_SE_MASK

   set the SQTT/RGP instruction timing SE mask (default value is 0xFFFFFFFF,
   which means all SE are included)

.. envvar:: RADV_THREAD_TRACE_QUEUE_EVENTS

   enable/disable SQTT/RGP queue events (enabled by default)

.. envvar:: RADV_CACHE_COUNTERS_BUFFER_SIZE

   set the SQTT/RGP cache counters buffer size in bytes (default value is
   32MiB, the buffer is automatically resized if too small, except for
   per-submit captures)

.. envvar:: RADV_SPM_COUNTERS_CONFIG

   path to a config file listing custom SPM counters to collect when
   capturing an RGP trace (``MESA_VK_TRACE=rgp``). Supported on
   GFX10 and newer. The user is responsible for selecting block and
   event IDs that are valid on the target ASIC.

   File format (line-based)::

      # comments start with '#'; C-style /* ... */ blocks are also allowed

      [NAME]
      # one or more HW counter lines:
      COUNTER_NAME=BLOCK,EVENT_ID,INSTANCE,OP
      ...

   Section header:

   * ``[NAME]`` opens a new group named ``NAME``.

   ``NAME`` may optionally be wrapped in double or single quotes, which
   lets it contain ``]`` or other characters that would otherwise be
   reserved::

      ["Memory (%)"]

   HW counter line (``COUNTER_NAME=BLOCK,EVENT_ID,INSTANCE,OP``):

   * ``BLOCK`` is the textual block name (e.g. ``SQ_WGP``, ``GL2C``).
   * ``EVENT_ID`` is decimal or hex (``0x...``).
   * ``INSTANCE`` is a decimal index or the keyword ``ALL`` to expand to
     every hardware instance of the block.
   * ``OP`` (``sum``, ``max`` or ``avg``) selects how the per-instance
     values are aggregated for that counter. ``avg`` first sums the
     per-instance values like ``sum`` and then divides by the number
     of instances the line expanded to, which is useful when the
     resulting value is later compared against a single-instance
     baseline (e.g. ``CPF_PERF_SEL_STAT_BUSY``).

   Each HW counter is auto-promoted to a pass-through derived item
   shown in RGP under its group, with the same name as the counter.

   Example (one group, one counter per HW instance)::

      [Cache]
      TCP_PERF_SEL_REQ=SQ_WGP,0x3,ALL,sum
      TCP_PERF_SEL_REQ_MISS=SQ_WGP,0x12,ALL,sum
      GL2C_PERF_SEL_REQ=GL2C,0x3,ALL,sum
      GL2C_PERF_SEL_MISS=GL2C,0x2b,ALL,sum

   Limits (per trace): up to 8 groups and 48 items total; up to 16
   items per group.

.. envvar:: RADV_TRAP_HANDLER

   enable/disable the experimental trap handler for debugging GPU hangs on GFX8
   (disabled by default)

.. envvar:: RADV_TRAP_HANDLER_EXCP

  a comma-separated list of named flags to configure the trap handler
  exceptions, see the list below:

  ``mem_viol``
    enable memory violation exception
  ``float_div_by_zero``
    enable floating point division by zero exception
  ``float_overflow``
    enable floating point overflow exception
  ``float_underflow``
    enable floating point underflow exception

.. envvar:: RADV_RRA_TRACE_VALIDATE

   enable validation of captured acceleration structures. Can be
   useful if RRA crashes upon opening a trace.

.. envvar:: RADV_RRA_TRACE_HISTORY_SIZE

   set the ray history buffer size when capturing RRA traces (default value is 100MiB,
   small buffers may result in incomplete traces)

.. envvar:: RADV_RRA_TRACE_RESOLUTION_SCALE

   decrease the resolution used for dumping the ray history resolution when capturing
   RRA traces. This allows for dumping every Nth invocation along each dispatch dimension.

.. envvar:: RADV_PROFILE_PSTATE

   choose the specific pstate to enter when using thread tracing or when acquiring the
   profiling lock for performance queries.

   ``standard``
      force GPU clocks to an arbitrary fixed level
   ``min_sclk``
      force the shader clock to its minimum level
   ``min_mclk``
      force the memory clock to its minimum level
   ``peak``
      force GPU clocks to their maximum level, this is the default value

.. envvar:: ACO_DEBUG

   a comma-separated list of named flags, which do various things:

   ``validateir``
      validate the ACO IR at various points of compilation (enabled by
      default for debug/debugoptimized builds)
   ``novalidate``
      don't enable some ACO validation by default in debug/debugoptimized builds
   ``validatera``
      validate register assignment of ACO IR and catches many RA bugs
   ``force-waitcnt``
      force emitting waitcnt states if there is something to wait for
   ``force-waitdeps``
     force emitting waitcnt dependencies for debugging hazards on GFX10+
   ``novn``
      disable value numbering
   ``noopt``
      disable various optimizations
   ``nosched``
      disable pre-RA, ILP and VOPD instruction scheduling
   ``nosched-ilp``
      disable ILP instruction scheduling
   ``nosched-vopd``
      disable VOPD instruction scheduling
   ``perfinfo``
      print information used to calculate some pipeline statistics
   ``liveinfo``
      print liveness and register demand information before scheduling

.. envvar:: radv_gfx12_hiz_wa

   choose the specific HiZ workaround to apply on GFX12 (RDNA4). The possible
   values are:

   ``disabled``
     no HiZ workaround is enabled, use at your own risk but optimal for performance
   ``partial``
     mitigate the issue partially, potentially risky but performance should be
     mostly optimal
   ``full``
     mitigate the issue completely, no risk but performance might be decreased
     (default value)
   ``full_rez``
     mitigate the issue completely and force early-Z-then-ReZ to recover some
     of the early-Z rejection lost by disabling HiZ

RadeonSI driver environment variables
-------------------------------------

.. envvar:: radeonsi_no_infinite_interp

   Kill PS with infinite interp coeff (might fix hangs)

.. envvar:: radeonsi_clamp_div_by_zero

   Clamp div by zero (x / 0 becomes FLT_MAX instead of NaN) (might fix rendering corruptions)

.. envvar:: AMD_DEBUG

   a comma-separated list of named flags, which do various things:

   ``nodcc``
      Disable DCC.
   ``nodccclear``
      Disable DCC fast clear
   ``nodisplaydcc``
      disable Delta Color Compression (DCC) on displayable images
   ``nodccmsaa``
      Disable DCC for MSAA
   ``nodpbb``
      Disable DPBB. Overrules the dpbb enable option.
   ``noefc``
      Disable hardware based encoder color format conversion
   ``lowlatencydec``
      Enable low latency decoding
   ``lowlatencyenc``
      Enable low latency encoding
   ``notiling``
      Disable tiling
   ``nofmask``
      Disable MSAA compression
   ``nohyperz``
      Disable Hyper-Z
   ``no2d``
      Disable 2D tiling
   ``info``
      Print driver information
   ``tex``
      Print texture info
   ``compute``
      Print compute info
   ``vm``
      Print virtual addresses when creating resources
   ``vs``
      Print vertex shaders
   ``ps``
      Print pixel shaders
   ``gs``
      Print geometry shaders
   ``tcs``
      Print tessellation control shaders
   ``tes``
      Print tessellation evaluation shaders
   ``cs``
      Print compute shaders
   ``noir``
      Don't print the LLVM IR
   ``nonir``
      Don't print NIR when printing shaders
   ``noasm``
      Don't print disassembled shaders
   ``preoptir``
      Print the LLVM IR before initial optimizations
   ``w32ge``
      Use Wave32 for vertex, tessellation, and geometry shaders.
   ``w32ps``
      Use Wave32 for pixel shaders.
   ``w32cs``
      Use Wave32 for computes shaders.
   ``w64ge``
      Use Wave64 for vertex, tessellation, and geometry shaders.
   ``w64ps``
      Use Wave64 for pixel shaders.
   ``w64cs``
      Use Wave64 for computes shaders.
   ``checkir``
      Enable additional sanity checks on shader IR
   ``mono``
      Use old-style monolithic shaders compiled on demand
   ``nooptvariant``
      Disable compiling optimized shader variants.
   ``usellvm``
      Use LLVM as shader compiler when possible
   ``nowc``
      Disable GTT write combining
   ``check_vm``
      Check VM faults and dump debug info.
   ``reserve_vmid``
      Force VMID reservation per context.
   ``nongg``
      Disable NGG and use the legacy pipeline.
   ``nggc``
      Always use NGG culling even on GPUs where it is disabled by default.
   ``nonggc``
      Disable NGG culling.
   ``switch_on_eop``
      Program WD/IA to switch on end-of-packet.
   ``nooutoforder``
      Disable out-of-order rasterization
   ``dpbb``
      Enable DPBB. Enable DPBB for gfx9 dGPU. Default enabled for gfx9 APU and >= gfx10.
   ``extra_md``
      add extra information in bo metadata to help tools (umr)
   ``shadowregs``
      Enable CP register shadowing in kernel queue.
   ``userqnoshadowregs``
      Disable register shadowing in userqueue. This will also disable userqueue mcbp.
   ``userqjoblog``
      Print submitted, completed... job info for userqueues.
   ``novideotiling``
      Disable tiling for video.
   ``nodectier1``
      Disable tier1 for video decode.
   ``nodectier2``
      Disable tier2 for video decode.
   ``nodectier3``
      Disable tier3 for video decode.
   ``noenctier2``
      Disable tier2 for video encode.
   ``export_modifier``
      Export real modifier instead of DRM_FORMAT_MOD_INVALID to user. For example
      by eglExportDMABUFImageQueryMESA.
   ``safe``
      Disable basic optimizations.
   ``safer``
      Disable basic and medium optimizations.
   ``safest``
      Disable all optimizations.
   ``ibcachesflush``
      Flush all caches at the beginning of IBs.
   ``bo_history``
      Logs BO VA operations and CS flushes.
   ``bo_all``
      Always add all BOs to CS. Useful to debug VM FAULT issues.
   ``nodma``
      Disable SDMA-copy for DRI_PRIME.
   ``nocompute``
      Disable compute queues use.

r600 driver environment variables
---------------------------------

.. envvar:: R600_DEBUG

   a comma-separated list of named flags, which do various things:

   ``nocpdma``
      Disable CP DMA
   ``tex``
      Print texture info
   ``nir``
      Enable experimental NIR shaders
   ``compute``
      Print compute info
   ``vm``
      Print virtual addresses when creating resources
   ``info``
      Print driver information
   ``fs``
      Print fetch shaders
   ``vs``
      Print vertex shaders
   ``gs``
      Print geometry shaders
   ``ps``
      Print pixel shaders
   ``cs``
      Print compute shaders
   ``tcs``
      Print tessellation control shaders
   ``tes``
      Print tessellation evaluation shaders
   ``noir``
      Don't print the LLVM IR
   ``notgsi``
      Don't print the TGSI
   ``noasm``
      Don't print disassembled shaders
   ``preoptir``
      Print the LLVM IR before initial optimizations
   ``checkir``
      Enable additional sanity checks on shader IR
   ``nooptvariant``
      Disable compiling optimized shader variants.
   ``testdma``
      Invoke SDMA tests and exit.
   ``testvmfaultcp``
      Invoke a CP VM fault test and exit.
   ``testvmfaultsdma``
      Invoke a SDMA VM fault test and exit.
   ``testvmfaultshader``
      Invoke a shader VM fault test and exit.
   ``nodma``
      Disable asynchronous DMA
   ``nohyperz``
      Disable Hyper-Z
   ``noinvalrange``
      Disable handling of INVALIDATE_RANGE map flags
   ``no2d``
      Disable 2D tiling
   ``notiling``
      Disable tiling
   ``switch_on_eop``
      Program WD/IA to switch on end-of-packet.
   ``forcedma``
      Use asynchronous DMA for all operations when possible.
   ``precompile``
      Compile one shader variant at shader creation.
   ``nowc``
      Disable GTT write combining
   ``check_vm``
      Check VM faults and dump debug info.

.. envvar:: R600_DEBUG_COMPUTE

   if set to ``true``, various compute-related debug information will
   be printed to stderr. Defaults to ``false``.

.. envvar:: R600_DUMP_SHADERS

   if set to ``true``, NIR shaders will be printed to stderr. Defaults
   to ``false``.

.. envvar:: R600_HYPERZ

   If set to ``false``, disables HyperZ optimizations. Defaults to ``true``.

.. envvar:: R600_TRACE

   If set to a file, print a trace of the commmand stream.
   For debugging only. The file will quickly become huge.

.. envvar:: R600_NIR_DEBUG

   a comma-separated list of named flags, which do various things:

   ``instr``
      Log all consumed nir instructions
   ``ir``
      Log created R600 IR
   ``cc``
      Log R600 IR to assembly code creation
   ``noerr``
      Don't log shader conversion errors
   ``si``
      Log shader info (non-zero values)
   ``reg``
      Log register allocation and lookup
   ``io``
      Log shader in and output
   ``ass``
      Log IR to assembly conversion
   ``flow``
      Log control flow instructions
   ``merge``
      Log register merge operations
   ``nomerge``
      Skip register merge step
   ``tex``
      Log texture ops
   ``trans``
      Log generic translation messages

.. envvar:: RADEON_VA

   If set to ``true``, enables virtual memory.
   Only supprted on Cayman and Aruba.
   May reduce CPU overhead but have known issues.

r300 driver environment variables
---------------------------------

.. envvar:: RADEON_DEBUG

   a comma-separated list of named flags, which do various things:

   ``info``
      Print hardware info (printed by default on debug builds
   ``fp``
      Log fragment program compilation
   ``vp``
      Log vertex program compilation
   ``draw``
      Log draw calls
   ``swtcl``
      Log SWTCL-specific info
   ``rsblock``
      Log rasterizer registers
   ``psc``
      Log vertex stream registers
   ``tex``
      Log basic info about textures
   ``texalloc``
      Log texture mipmap tree info
   ``rs``
      Log rasterizer
   ``fb``
      Log framebuffer
   ``cbzb``
      Log fast color clear info
   ``hyperz``
      Log HyperZ info
   ``scissor``
      Log scissor info
   ``msaa``
      Log MSAA resources
   ``anisohq``
      Use high quality anisotropic filtering
   ``notiling``
      Disable tiling
   ``noimmd``
      Disable immediate mode
   ``noopt``
      Disable shader optimizations
   ``nocbzb``
      Disable fast color clear
   ``nozmask``
      Disable zbuffer compression
   ``nohiz``
      Disable hierarchical zbuffer
   ``nocmask``
      Disable AA compression and fast AA clear
   ``notcl``
      Disable hardware accelerated Transform/Clip/Lighting
   ``ieeemath``
      Force IEEE versions of VS math opcodes where applicable
      and also IEEE handling of multiply by zero (R5xx only)
   ``ffmath``
      Force FF versions of VS math opcodes where applicable
      and 0 * anything = 0 rules in FS


Asahi driver environment variables
----------------------------------

.. envvar:: ASAHI_MESA_DEBUG

   a comma-separated list of named flags, which do various things:

   ``trace``
      Trace work submitted to the GPU to files, using the agxdecode
      infrastructure. This produces a large volume of data, so should be used
      with caution. The traces are written to ``agxdecode.dump``,
      but this can be overridden using ``AGXDECODE_DUMP_FILE``.
   ``no16``
      Disable 16-bit floating point support. This may workaround application
      bugs in certain OpenGL ES applications originally written for desktops. If
      such applications are found in the wild, they should be fixed upstream (if
      possible) or added in the Mesa-wide driconf (if closed source).
   ``dirty``
      In debug builds only: disable dirty tracking optimizations.
   ``nowc``
      Disable write-combining (force all allocations to be write-through). This
      may be useful for diagnosing certain performance issues. Note imported
      buffers may still be write-combined.

.. envvar:: AGX_MESA_DEBUG

   a comma-separated list of named flags, which do various things:

   ``shaders``
      Print shaders being compiled at various stages in the pipeline.
   ``shaderdb``
      Print statistics about compiled shaders.
   ``verbose``
      Disassemble in verbose mode, including additional information that may be
      useful for debugging.
   ``internal``
      Include even internal shaders (as produced for clears, blits, and such)
      when printing shaders. Without this flag, internal shaders are ignored by
      the shaders and shaderdb flags.
   ``novalidate``
      In debug builds only: skip internal intermediate representation validation.
   ``noopt``
      Disable various backend optimizations.

.. _imagination env-vars:

PowerVR driver environment variables
------------------------------------------------

.. envvar:: PVR_DEBUG

   A comma-separated list of debug options. Use ``PVR_DEBUG=help`` to
   print a list of available options.

.. envvar:: PCO_DEBUG

   A comma-separated list of named flags for the PCO compiler,
   which control various compilation options:

   ``val_skip``
      Skip IR validation.

   ``reindex``
      Reindex IR at the end of each pass.

   ``no_pred_cf``
      No predicated execution in CF.

   ``alloc_extra_vtxins``
      Allocates additional vertex input registers.

   ``int_smp``
      Enable integer coordinate support for sampler instructions.

   ``global_shmem``
      Force spill shared memory to global memory.

   ``ra_force_spill``
      Force spilling of temps during register allocation.

   ``ra_skip_opt``
      Skip attempting to allocate temps with the optimal amount during RA.

   ``no_dma_cache``
      Disable DMA cache.

   ``preamble``
      Enable preamble shader.

.. envvar:: PCO_SKIP_PASSES

   A comma-separated list of passes to skip.

.. envvar:: PCO_DEBUG_PRINT

   A comma-separated list of named flags for the PCO compiler,
   which control debug printing options:

   ``vs``
      Print the IR for vertex shaders.
   ``fs``
      Print the IR for fragment shaders.
   ``cs``
      Print the IR for compute shaders.
   ``all``
      Print the IR for all shaders.
   ``internal``
      Print the IR for internal shader types.
   ``passes``
      Print the IR after each pass.
   ``nir``
      Print the resulting NIR.
   ``binary``
      Print the resulting binary.
   ``verbose``
      Print verbose IR.
   ``ra``
      Print register alloc info.
   ``stats``
      Print shader stats.

.. envvar:: PCO_COLOR

   if set to ``auto`` PCO IR will be colorized if stdout is not a pipe.
   Color is forced off if set to ``off``/``0`` or on if set to ``on``/``1``.
   Defaults to ``auto``.

.. envvar:: PDSC_DEBUG

   A comma-separated list of named flags for the PDS compiler,
   which control various compilation options:

   ``val_skip``
      Skip IR validation.

   ``print``
      Print the PDS IR.

   ``raw_regs``
      Print raw regs, not names.

   ``print_binary``
      Print the PDS binary.

.. envvar:: PDSC_COLOR

   if set to ``auto`` PDSC IR will be colorized if stdout is not a pipe.
   Color is forced off if set to ``off``/``0`` or on if set to ``on``/``1``.
   Defaults to ``auto``.

i915 driver environment variables
---------------------------------

.. envvar:: I915_DEBUG

   Debug flags for the i915 driver.

.. envvar:: I915_NO_HW

   Stop the i915 driver from submitting commands to the hardware.

.. envvar:: I915_DUMP_CMD

   Dump all commands going to the hardware.

Turnip driver environment variables
-----------------------------------

.. envvar:: TU_DEBUG

   A comma-separated list of named flags for the Turnip driver:

   ``nobin``
      Disable hardware binning.
   ``sysmem``
      Force sysmem rendering.
   ``gmem``
      Force gmem rendering.
   ``forcebin``
      Force hardware binning.
   ``noubwc``
      Disable UBWC compression.
   ``perfc``
      Enable ``VK_KHR_performance_query`` support.
   ``nolrz``
      Disable LRZ.
   ``nolrzfc``
      Disable LRZ fast-clear.
   ``flushall``
      Flush all caches before each draw, dispatch, blit, etc.
   ``syncdraw``
      Wait for GPU to finish after each draw, dispatch, blit, etc.
   ``rast_order``
      Force enable rast order access as described in ``VK_EXT_rasterization_order_attachment_access``.
   ``unaligned_store``
      Force all GMEM stores to be unaligned.
   ``dynamic``
      Force translate old renderpasses into dynamic renderpasses.
   ``3d_load``
      Force GMEM loads via 3D engine.
   ``fdm``
      Force enable fragment density map for all renderpasses.
   ``noconcurrentresolves``
      Disable concurrent resolves.
   ``noconcurrentunresolves``
      Disable concurrent unresolves.
   ``nobinmerging``
      Disable bin merging (used for FDM).
   ``perfcraw``
      Enable raw performance counters.
   ``fdmoffset``
      Force enable FDM offset (set to 0).
   ``check_cmd_buffer_status``
      Check that command buffers are done executing on destruction.
   ``nofdm``
      Force disable FDM.
   ``nocb``
      Disable concurrent binning.
   ``forcecb``
      Force enable concurrent binning.

Freedreno driver environment variables
--------------------------------------

.. envvar:: FD_MESA_DEBUG

   Debug flags for the Freedreno driver.

IR3 shader debug environment variables
--------------------------------------

.. envvar:: IR3_SHADER_DEBUG

   A comma-separated list of named flags for the IR3 shader compiler:

   ``nouboopt``
      Disable lowering UBO to uniform.
   ``nofp16``
      Don't lower mediump to fp16.
   ``nocache``
      Disable shader cache.
   ``spillall``
      Spill as much as possible to test the spiller.
   ``nopreamble``
      Disable the preamble pass.
   ``fullsync``
      Add (sy) + (ss) after each cat5/cat6.
   ``fullnop``
      Add nops before each instruction.
   ``nopreamble``
      Disable the preamble pass.
   ``noearlypreamble``
      Disable early preambles.
   ``nodescprefetch``
      Disable descriptor prefetch optimization.
   ``expandrpt``
      Expand rptN instructions.
   ``noaliastex``
      Don't use alias.tex
   ``noaliasrt``
      Don't use alias.rt

Earthqaic driver environment variables
--------------------------------------

.. envvar:: EARTHQAIC_DEBUG

   Debug flags for the Earthqaic driver.

.. envvar:: EARTHQAIC_PATH

   Earthqaic contains build artifacts that are required at runtime. These
   artifacts are stored in the build directoy: build/src/gallium/drivers/earthqaic.
   This environment variable overrides the baked-in build directory.

----

Other Gallium drivers have their own environment variables. These may
change frequently so the source code should be consulted for details.


Vulkan loader environment variables
-----------------------------------

These variable are handled by `Khronos' Vulkan loader
<https://github.com/KhronosGroup/Vulkan-Loader>`__, *not by Mesa*, but they
are documented here as we reference them in other places in our docs.

.. envvar:: VK_DRIVER_FILES

   Force the loader to use the specific driver JSON files. The value contains
   a list of delimited full path listings to driver JSON Manifest files
   and/or paths to folders containing driver JSON files.

   See `Vulkan loader docs on environment variables`_.

.. envvar:: VK_LOADER_LAYERS_ENABLE

    A comma-delimited list of globs to search for in known layers and used to
    select only the layers whose layer name matches one or more of the
    provided globs.
    Known layers are those which are found by the loader taking into account
    default search paths and other environment variables (like VK_LAYER_PATH).

   See `Vulkan loader docs on environment variables`_.

.. envvar:: VK_ICD_FILENAMES

   `Deprecated`_, replaced by :envvar:`VK_DRIVER_FILES`.

.. envvar:: VK_INSTANCE_LAYERS

   `Deprecated`_, replaced by :envvar:`VK_LOADER_LAYERS_ENABLE`.

.. _Vulkan loader docs on environment variables: https://github.com/KhronosGroup/Vulkan-Loader/blob/main/docs/LoaderInterfaceArchitecture.md#table-of-debug-environment-variables
.. _Deprecated: https://github.com/KhronosGroup/Vulkan-Loader/blob/main/docs/LoaderInterfaceArchitecture.md#deprecated-environment-variables
