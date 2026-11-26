/*
 * ps3recomp - the calling thread's name for the host's tools (ps3_host_thread_name). On the PS4 the kernel's
 * (ps4-kit: its kernel view, starvation guard and hang dumps; 16 characters there; win32_compat.c defines it);
 * on Windows nothing (an inline no-op). Included by win32_compat.h and by the files that name threads on every
 * host (their Windows builds see no win32_compat.h).
 */
#ifndef PS3RECOMP_HOST_THREAD_NAME_H
#define PS3RECOMP_HOST_THREAD_NAME_H
#ifdef _WIN32
static __inline void ps3_host_thread_name(const char* name) { (void)name; }
#else
#ifdef __cplusplus
extern "C"
#endif
void ps3_host_thread_name(const char* name);
#endif
#endif
