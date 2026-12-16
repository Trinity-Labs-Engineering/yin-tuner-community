set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(PI_SYSROOT "/opt/pi-sysroot" CACHE PATH "Path to the Raspberry Pi sysroot")

set(CMAKE_SYSROOT "${PI_SYSROOT}")

set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)

set(PI_MULTIARCH_LIBDIR "${PI_SYSROOT}/lib/aarch64-linux-gnu")
set(PI_MULTIARCH_USR_LIBDIR "${PI_SYSROOT}/usr/lib/aarch64-linux-gnu")
set(PI_MULTIARCH_INCLUDEDIR "${PI_SYSROOT}/usr/include/aarch64-linux-gnu")

set(ENV{PKG_CONFIG_DIR} "")
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${PI_SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR}
    "${PI_SYSROOT}/usr/lib/aarch64-linux-gnu/pkgconfig:${PI_SYSROOT}/usr/lib/pkgconfig:${PI_SYSROOT}/usr/share/pkgconfig:${PI_SYSROOT}/lib/aarch64-linux-gnu/pkgconfig:${PI_SYSROOT}/lib/pkgconfig")

# Tell CMake to resolve headers and libraries from the target sysroot.
set(CMAKE_FIND_ROOT_PATH "${PI_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Prevent host x86 headers and libraries from leaking into the ARM64 build.
set(CMAKE_IGNORE_PATH /usr/include /usr/local/include /usr/lib /usr/local/lib)

# Ensure GNU ld can resolve the target's multiarch glibc objects and libraries.
string(APPEND CMAKE_EXE_LINKER_FLAGS_INIT " -L${PI_MULTIARCH_LIBDIR} -L${PI_MULTIARCH_USR_LIBDIR}")
string(APPEND CMAKE_SHARED_LINKER_FLAGS_INIT " -L${PI_MULTIARCH_LIBDIR} -L${PI_MULTIARCH_USR_LIBDIR}")
string(APPEND CMAKE_MODULE_LINKER_FLAGS_INIT " -L${PI_MULTIARCH_LIBDIR} -L${PI_MULTIARCH_USR_LIBDIR}")
string(APPEND CMAKE_EXE_LINKER_FLAGS_INIT " -Wl,-rpath-link,${PI_MULTIARCH_LIBDIR} -Wl,-rpath-link,${PI_MULTIARCH_USR_LIBDIR}")
string(APPEND CMAKE_SHARED_LINKER_FLAGS_INIT " -Wl,-rpath-link,${PI_MULTIARCH_LIBDIR} -Wl,-rpath-link,${PI_MULTIARCH_USR_LIBDIR}")
string(APPEND CMAKE_MODULE_LINKER_FLAGS_INIT " -Wl,-rpath-link,${PI_MULTIARCH_LIBDIR} -Wl,-rpath-link,${PI_MULTIARCH_USR_LIBDIR}")
# The cross compiler supplies a matched set of glibc headers.  Do not prepend
# the synced system's multiarch headers: doing so combines the compiler's
# pthread.h with a potentially different-version bits/ directory.
