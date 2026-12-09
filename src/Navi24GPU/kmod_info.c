/* SPDX-License-Identifier: MIT */
#include <mach/mach_types.h>
#include <mach/kmod.h>

extern kern_return_t _start(kmod_info_t *ki, void *data);
extern kern_return_t _stop(kmod_info_t *ki, void *data);
extern kern_return_t Navi24GPU_kern_start(kmod_info_t *ki, void *data);
extern kern_return_t Navi24GPU_kern_stop(kmod_info_t *ki, void *data);

KMOD_EXPLICIT_DECL(com.z16.Navi24GPU, PLUGIN_VERSION, _start, _stop)
__private_extern__ kmod_start_func_t *_realmain = Navi24GPU_kern_start;
__private_extern__ kmod_stop_func_t *_antimain = Navi24GPU_kern_stop;
__private_extern__ int _kext_apple_cc = __APPLE_CC__;
