# Cross-compilation for aarch64 Linux handhelds (R36S and friends).
#
#   cmake -S . -B build/r36s -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-aarch64-portmaster.cmake
#
# It uses the distribution's aarch64 cross compiler (Debian/Ubuntu package
# gcc-aarch64-linux-gnu) and the aarch64 SDL2/OpenGL ES libraries installed
# with multiarch (libsdl2-dev:arm64, libgles2-mesa-dev:arm64). No custom
# toolchain or sysroot is needed.
#
# If PORTMASTER_SYSROOT is set (environment or -D), the build is done against
# that root instead: it is how the official packages are cross-compiled with the
# glibc 2.31 of the PortMaster builder image. It is optional.

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

if(NOT PORTMASTER_SYSROOT AND DEFINED ENV{PORTMASTER_SYSROOT})
    set(PORTMASTER_SYSROOT "$ENV{PORTMASTER_SYSROOT}")
endif()

set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)

set(_PM_CPU_FLAGS "-mcpu=cortex-a53 -mtune=cortex-a53")

if(PORTMASTER_SYSROOT)
    message(STATUS "Cross build against sysroot: ${PORTMASTER_SYSROOT}")
    set(CMAKE_SYSROOT "${PORTMASTER_SYSROOT}")
    # A Fedora cross gcc does not search Ubuntu's multiarch prefix inside the
    # sysroot: point it at the headers and libraries there.
    set(_PM_LIBDIR "${PORTMASTER_SYSROOT}/usr/lib/aarch64-linux-gnu")
    set(_PM_INCDIR "${PORTMASTER_SYSROOT}/usr/include/aarch64-linux-gnu")
    set(CMAKE_C_FLAGS_INIT "-I${_PM_INCDIR} -B${_PM_LIBDIR} -L${_PM_LIBDIR} -Wl,-rpath-link,${_PM_LIBDIR} ${_PM_CPU_FLAGS}")
    set(CMAKE_CXX_FLAGS_INIT "-I${_PM_INCDIR} -B${_PM_LIBDIR} -L${_PM_LIBDIR} -Wl,-rpath-link,${_PM_LIBDIR} ${_PM_CPU_FLAGS}")
    set(CMAKE_EXE_LINKER_FLAGS_INIT "-B${_PM_LIBDIR} -L${_PM_LIBDIR} -Wl,-rpath-link,${_PM_LIBDIR}")
    set(CMAKE_SHARED_LINKER_FLAGS_INIT "-B${_PM_LIBDIR} -L${_PM_LIBDIR} -Wl,-rpath-link,${_PM_LIBDIR}")
    # Search only inside the sysroot: do not mix the host's libraries.
    set(CMAKE_FIND_ROOT_PATH "${PORTMASTER_SYSROOT}")
    set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
    set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
    set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
    set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
else()
    message(STATUS "Cross build with the system aarch64-linux-gnu-gcc (multiarch SDL2/GLES)")
    # The cross compiler finds the libc of its own sysroot (/usr/aarch64-linux-gnu
    # on Debian/Ubuntu). SDL2 and OpenGL ES for arm64 live in the multiarch
    # directories, which a cross compiler does not search by default.
    set(_PM_LIBDIR "/usr/lib/aarch64-linux-gnu")
    set(_PM_INCDIR "/usr/include/aarch64-linux-gnu")
    set(CMAKE_C_FLAGS_INIT "${_PM_CPU_FLAGS}")
    set(CMAKE_CXX_FLAGS_INIT "${_PM_CPU_FLAGS}")
    set(CMAKE_EXE_LINKER_FLAGS_INIT "-L${_PM_LIBDIR} -Wl,-rpath-link,${_PM_LIBDIR}")
    set(CMAKE_SHARED_LINKER_FLAGS_INIT "-L${_PM_LIBDIR} -Wl,-rpath-link,${_PM_LIBDIR}")
    # Let find_library()/find_path() see the multiarch copies.
    list(APPEND CMAKE_LIBRARY_PATH "${_PM_LIBDIR}")
    list(APPEND CMAKE_INCLUDE_PATH "/usr/include" "${_PM_INCDIR}")
endif()
