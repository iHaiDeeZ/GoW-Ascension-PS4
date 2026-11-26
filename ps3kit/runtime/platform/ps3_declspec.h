/*
 * ps3recomp - __declspec on Clang/GCC hosts, force-included into every file
 * (CMakeLists.txt: -include, non-MSVC compilers only)
 *
 * The tree spells thread-locals, alignment and linkage as MSVC does. Clang's
 * own -fdeclspec takes the keyword but IGNORES __declspec(thread) on ELF
 * targets ("'thread' attribute ignored"): the variable silently becomes one
 * global that every thread shares. Each form is mapped here instead -- the same
 * mapping as msvc_compat.h, which keeps its definitions when both are seen.
 * Only this, so that no system header (<sys/stat.h>'s st_atime macros would
 * rewrite CellFsStat's fields) comes in with it.
 */
#ifndef PS3RECOMP_DECLSPEC_H
#define PS3RECOMP_DECLSPEC_H
#if !defined(_MSC_VER) && !defined(__declspec)
#  define __declspec(x)              PS3__DECLSPEC_##x
#  define PS3__DECLSPEC_thread       __thread
#  define PS3__DECLSPEC_noinline     __attribute__((noinline))
#  define PS3__DECLSPEC_noreturn     __attribute__((noreturn))
#  define PS3__DECLSPEC_deprecated   __attribute__((deprecated))
#  define PS3__DECLSPEC_selectany    __attribute__((weak))
#  define PS3__DECLSPEC_dllimport
#  define PS3__DECLSPEC_dllexport    __attribute__((visibility("default")))
#  define PS3__DECLSPEC_restrict
#  define PS3__DECLSPEC_align(n)     __attribute__((aligned(n)))
#endif
#endif
