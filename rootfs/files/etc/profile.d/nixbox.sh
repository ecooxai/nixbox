export LANG=C.UTF-8 XDG_RUNTIME_DIR=/run/user/1000 DISPLAY=${DISPLAY:-:0} DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus
# As on any Linux, programs may not raise their own priority. Android lets apps do it, and Chromium's helper threads then take the fast cores from the page
ulimit -e 20 2>/dev/null
# The app says what can draw: a Qualcomm GPU that Linux drives itself, Android's OpenGL, Mali Vulkan (experimental), or only the CPU
[ -n "$NIXBOX_GPU" ] || NIXBOX_GPU=$(sed -n 's/^NIXBOX_GPU=//p' /run/nixbox/env 2>/dev/null); export NIXBOX_GPU
[ -n "${NIXBOX_VK_LEGACY_PROPS:-}" ] || NIXBOX_VK_LEGACY_PROPS=$(sed -n 's/^NIXBOX_VK_LEGACY_PROPS=//p' /run/nixbox/env 2>/dev/null); export NIXBOX_VK_LEGACY_PROPS
export DISABLE_WSI_LAYER=1   # native-env unsets this only for the experimental native Vulkan path
case $NIXBOX_GPU in
    native) . /usr/lib/nixbox/native-env;;
    virgl) export LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=virpipe MESA_GL_VERSION_OVERRIDE=3.3 MESA_GLSL_VERSION_OVERRIDE=330 VTEST_SOCKET_NAME=/run/nixbox/gpu VK_DRIVER_FILES=/dev/null;;
    cpu) export LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=softpipe VK_DRIVER_FILES=/dev/null
        for f in {~/.local/pkg,}/usr/lib/chromium/vk_swiftshader_icd.json; do [ ! -e $f ] || VK_DRIVER_FILES=$f; done;;   # Chromium's own, for WebGL
    *) export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/freedreno_icd.aarch64.json MESA_LOADER_DRIVER_OVERRIDE=zink;;
esac
export MOZ_DISABLE_CONTENT_SANDBOX=1 MOZ_DISABLE_GMP_SANDBOX=1 MOZ_DISABLE_RDD_SANDBOX=1 MOZ_DISABLE_SOCKET_PROCESS_SANDBOX=1 MOZ_DISABLE_UTILITY_SANDBOX=1 MOZ_DISABLE_GPU_SANDBOX=1 MOZ_USE_XINPUT2=1
export XDG_DATA_DIRS=/home/nixbox/.local/pkg/usr/share:/usr/local/share:/usr/share
