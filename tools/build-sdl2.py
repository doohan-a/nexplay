# build-sdl2: SDL2 for the Linux packages, cross-built with Zig's C compiler, so a machine without SDL2 can still run
# nexplay (it takes libSDL2-2.0.so.0 from its own folder when the system has none). Every backend (X11, KMS/DRM, ALSA,
# PulseAudio, OpenGL, OpenGL ES) is loaded at run time, so the library itself needs only glibc 2.27 or later.
#   python tools/build-sdl2.py <SDL2 source> <headers> <zig> <out>
#     <SDL2 source>  SDL2-2.32.10.tar.gz unpacked (github.com/libsdl-org/SDL/releases)
#     <headers>      a folder with usr/include from Debian/Ubuntu's -dev packages (only the headers are used). In WSL:
#                      apt-get download libx11-dev x11proto-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev \
#                        libxfixes-dev libxrender-dev libxss-dev libxkbcommon-dev libasound2-dev libpulse-dev libdrm-dev \
#                        libgbm-dev libgl-dev libglx-dev mesa-common-dev libegl-dev libgles-dev
#                      for f in *.deb; do dpkg-deb -x $f headers; done
#   gives <out>/x86_64, <out>/arm64 and <out>/arm, each with libSDL2-2.0.so.0 (and <out>/include/SDL_config.h)
import glob, os, re, subprocess, sys
src, sysroot, zig, out = sys.argv[1:5]
os.makedirs(out, exist_ok=True)

on = {
 # glibc's (2.28)
 **{k: 1 for k in """HAVE_GCC_ATOMICS HAVE_GCC_SYNC_LOCK_TEST_AND_SET HAVE_LIBC STDC_HEADERS HAVE_ALLOCA_H HAVE_CTYPE_H
 HAVE_FLOAT_H HAVE_ICONV_H HAVE_INTTYPES_H HAVE_LIMITS_H HAVE_MALLOC_H HAVE_MATH_H HAVE_MEMORY_H HAVE_SIGNAL_H HAVE_STDARG_H
 HAVE_STDDEF_H HAVE_STDINT_H HAVE_STDIO_H HAVE_STDLIB_H HAVE_STRINGS_H HAVE_STRING_H HAVE_SYS_TYPES_H HAVE_WCHAR_H
 HAVE_LINUX_INPUT_H HAVE_DLOPEN HAVE_MALLOC HAVE_CALLOC HAVE_REALLOC HAVE_FREE HAVE_ALLOCA HAVE_GETENV HAVE_SETENV
 HAVE_PUTENV HAVE_UNSETENV HAVE_QSORT HAVE_BSEARCH HAVE_ABS HAVE_BCOPY HAVE_MEMSET HAVE_MEMCPY HAVE_MEMMOVE HAVE_MEMCMP
 HAVE_WCSLEN HAVE_WCSDUP HAVE_WCSSTR HAVE_WCSCMP HAVE_WCSNCMP HAVE_WCSCASECMP HAVE_WCSNCASECMP HAVE_STRLEN HAVE_INDEX
 HAVE_RINDEX HAVE_STRCHR HAVE_STRRCHR HAVE_STRSTR HAVE_STRTOK_R HAVE_STRTOL HAVE_STRTOUL HAVE_STRTOLL HAVE_STRTOULL
 HAVE_STRTOD HAVE_ATOI HAVE_ATOF HAVE_STRCMP HAVE_STRNCMP HAVE_STRCASECMP HAVE_STRNCASECMP HAVE_STRCASESTR HAVE_SSCANF
 HAVE_VSSCANF HAVE_VSNPRINTF HAVE_M_PI HAVE_ACOS HAVE_ACOSF HAVE_ASIN HAVE_ASINF HAVE_ATAN HAVE_ATANF HAVE_ATAN2
 HAVE_ATAN2F HAVE_CEIL HAVE_CEILF HAVE_COPYSIGN HAVE_COPYSIGNF HAVE_COS HAVE_COSF HAVE_EXP HAVE_EXPF HAVE_FABS HAVE_FABSF
 HAVE_FLOOR HAVE_FLOORF HAVE_FMOD HAVE_FMODF HAVE_LOG HAVE_LOGF HAVE_LOG10 HAVE_LOG10F HAVE_LROUND HAVE_LROUNDF HAVE_POW
 HAVE_POWF HAVE_ROUND HAVE_ROUNDF HAVE_SCALBN HAVE_SCALBNF HAVE_SIN HAVE_SINF HAVE_SQRT HAVE_SQRTF HAVE_TAN HAVE_TANF
 HAVE_TRUNC HAVE_TRUNCF HAVE_FOPEN64 HAVE_FSEEKO HAVE_FSEEKO64 HAVE_MEMFD_CREATE HAVE_POSIX_FALLOCATE HAVE_SIGACTION
 HAVE_SIGTIMEDWAIT HAVE_SA_SIGACTION HAVE_SETJMP HAVE_NANOSLEEP HAVE_SYSCONF HAVE_CLOCK_GETTIME HAVE_GETPAGESIZE
 HAVE_MPROTECT HAVE_ICONV HAVE_PTHREAD_SETNAME_NP HAVE_SEM_TIMEDWAIT HAVE_GETAUXVAL HAVE_POLL HAVE__EXIT
 HAVE_SYS_INOTIFY_H HAVE_INOTIFY_INIT HAVE_INOTIFY_INIT1 HAVE_INOTIFY HAVE_O_CLOEXEC""".split()},
 # the drivers
 **{k: 1 for k in """SDL_AUDIO_DRIVER_ALSA SDL_AUDIO_DRIVER_PULSEAUDIO SDL_AUDIO_DRIVER_DISK SDL_AUDIO_DRIVER_DUMMY
 SDL_INPUT_LINUXEV SDL_INPUT_LINUXKD SDL_JOYSTICK_LINUX SDL_JOYSTICK_VIRTUAL SDL_HAPTIC_LINUX SDL_SENSOR_DUMMY
 SDL_LOADSO_DLOPEN SDL_THREAD_PTHREAD SDL_THREAD_PTHREAD_RECURSIVE_MUTEX SDL_TIMER_UNIX SDL_VIDEO_DRIVER_DUMMY
 SDL_VIDEO_DRIVER_OFFSCREEN SDL_VIDEO_DRIVER_X11 SDL_VIDEO_DRIVER_X11_XCURSOR SDL_VIDEO_DRIVER_X11_XDBE
 SDL_VIDEO_DRIVER_X11_XINPUT2 SDL_VIDEO_DRIVER_X11_XINPUT2_SUPPORTS_MULTITOUCH SDL_VIDEO_DRIVER_X11_XFIXES
 SDL_VIDEO_DRIVER_X11_XRANDR SDL_VIDEO_DRIVER_X11_XSCRNSAVER SDL_VIDEO_DRIVER_X11_XSHAPE
 SDL_VIDEO_DRIVER_X11_SUPPORTS_GENERIC_EVENTS SDL_VIDEO_DRIVER_KMSDRM SDL_VIDEO_RENDER_OGL SDL_VIDEO_RENDER_OGL_ES2
 SDL_VIDEO_OPENGL SDL_VIDEO_OPENGL_ES SDL_VIDEO_OPENGL_ES2 SDL_VIDEO_OPENGL_GLX SDL_VIDEO_OPENGL_EGL SDL_POWER_LINUX
 SDL_FILESYSTEM_UNIX SDL_HIDAPI_DISABLED DYNAPI_NEEDS_DLOPEN""".split()},
 "SDL_AUDIO_DRIVER_ALSA_DYNAMIC": '"libasound.so.2"',
 "SDL_AUDIO_DRIVER_PULSEAUDIO_DYNAMIC": '"libpulse.so.0"',
 "SDL_VIDEO_DRIVER_X11_DYNAMIC": '"libX11.so.6"',
 "SDL_VIDEO_DRIVER_X11_DYNAMIC_XEXT": '"libXext.so.6"',
 "SDL_VIDEO_DRIVER_X11_DYNAMIC_XCURSOR": '"libXcursor.so.1"',
 "SDL_VIDEO_DRIVER_X11_DYNAMIC_XINPUT2": '"libXi.so.6"',
 "SDL_VIDEO_DRIVER_X11_DYNAMIC_XFIXES": '"libXfixes.so.3"',
 "SDL_VIDEO_DRIVER_X11_DYNAMIC_XRANDR": '"libXrandr.so.2"',
 "SDL_VIDEO_DRIVER_X11_DYNAMIC_XSS": '"libXss.so.1"',
 "SDL_VIDEO_DRIVER_KMSDRM_DYNAMIC": '"libdrm.so.2"',
 "SDL_VIDEO_DRIVER_KMSDRM_DYNAMIC_GBM": '"libgbm.so.1"',
}
tpl = open(os.path.join(src, "include/SDL_config.h.cmake")).read()
cfg = re.sub(r"#cmakedefine (\w+)(?: .*)?", lambda m: "#define %s %s" % (m.group(1), on[m.group(1)]) if m.group(1) in on else "/* #undef %s */" % m.group(1), tpl)
cfg = re.sub(r"@\w+@", "", cfg.replace("#if @SDL_DEFAULT_ASSERT_LEVEL_CONFIGURED@", "#if 0"))
inc = os.path.join(out, "include"); os.makedirs(inc, exist_ok=True)
open(os.path.join(inc, "SDL_config.h"), "w", newline="\n").write(cfg)

dirs = """src src/atomic src/audio src/audio/alsa src/audio/pulseaudio src/audio/disk src/audio/dummy src/core/unix
src/cpuinfo src/dynapi src/events src/file src/filesystem/unix src/haptic src/haptic/linux src/joystick src/joystick/linux
src/joystick/virtual src/joystick/steam src/libm src/loadso/dlopen src/locale src/locale/unix src/misc src/misc/unix
src/power src/power/linux src/render src/render/opengl src/render/opengles2 src/render/software src/sensor src/sensor/dummy
src/stdlib src/thread src/thread/pthread src/timer src/timer/unix src/video src/video/yuv2rgb src/video/x11
src/video/kmsdrm src/video/dummy src/video/offscreen""".split()
files = [f for d in dirs for f in sorted(glob.glob(os.path.join(src, d, "*.c")))]
files += [os.path.join(src, "src/core/linux", f) for f in ("SDL_evdev.c", "SDL_evdev_capabilities.c", "SDL_evdev_kbd.c", "SDL_threadprio.c", "SDL_sandbox.c")]
files.append(os.path.join(src, "src/hidapi/SDL_hidapi.c"))     # (HIDAPI off: its stubs)
for arch, tgt in (("x86_64", ["-target", "x86_64-linux-gnu.2.28"]), ("arm64", ["-target", "aarch64-linux-gnu.2.28"]),
                  ("arm", ["-target", "arm-linux-gnueabihf.2.28", "-mcpu=cortex_a7"])):
    od = os.path.join(out, arch); os.makedirs(od, exist_ok=True)
    so = os.path.join(od, "libSDL2-2.0.so.0")
    cmd = [zig, "cc"] + tgt + ["-O2", "-fPIC", "-shared", "-s", "-fvisibility=hidden", "-w", "-D_REENTRANT", "-DUSING_GENERATED_CONFIG_H",
           "-I" + inc, "-I" + os.path.join(src, "include"), "-I" + os.path.join(src, "src"), "-I" + os.path.join(src, "src/video/khronos"),
           "-idirafter", os.path.join(sysroot, "usr/include"), "-idirafter", os.path.join(sysroot, "usr/include/libdrm"),
           "-Wl,-soname,libSDL2-2.0.so.0", "-Wl,-z,defs", "-o", so] + files + ["-ldl", "-lpthread", "-lm"]
    print(arch, len(files), "files", flush=True)
    if subprocess.run(cmd).returncode: sys.exit(1)
    print(so, os.path.getsize(so))
