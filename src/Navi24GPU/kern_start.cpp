/* SPDX-License-Identifier: MIT */
/* Navi24GPU.kext v0.1.3 - Lilu plugin + Navi24Peer IOService for AMD Radeon RX 6500M
 * (Navi 24 / Beige Goby, 1002:743f) on macOS Tahoe via com.apple.kext.AMDRadeonX6810HWLibs.
 *
 * v0.1.3 adds Navi24Peer (IOService matching 0x743f1002 in private IOMatchCategory):
 *   - Injects device-id=0x73ff + model/ATY name properties on IOPCIDevice and calls
 *     provider->registerService() so AMDRadeonX6000HWServices + AMDRadeonX6810HWLibs +
 *     AMDRadeonX6000_AMDNavi23GraphicsAccelerator match reliably (OpenCore DeviceProperties
 *     does not override device-id on Z16's GPP0/SWUS/SWDS/VGA@0).
 *   - Publishes live IORegistry telemetry on Navi24Peer so hook status and call counters
 *     are always inspectable via `ioreg -r -c Navi24Peer -l` even if dmesg wraps.
 *
 * Boot-arg switches:
 *   -navi24off  : disable plugin and Navi24Peer completely
 *   -navi24dry  : observe-only dry-run (log hooks & firmware slices, abort _ttl_hw_init cleanly)
 *   -navi24nohw : probe/hook only without executing _ttl_hw_init
 *   -navi24dbg  : verbose kernel logging
 */
#include <Headers/plugin_start.hpp>
#include <Headers/kern_api.hpp>
#include <Headers/kern_util.hpp>
#include <Headers/kern_patcher.hpp>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOService.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <kern/clock.h>
#include <kern/thread_call.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSSymbol.h>
#include <pexpert/pexpert.h>
#include <string.h>

#include "n24_fwhdr.h"

extern "C" {
extern const uint8_t  bg_ce_file[],   bg_pfp_file[],  bg_me_file[];
extern const uint8_t  bg_mec_file[],  bg_rlc_file[],  bg_sdma_file[];
extern const uint8_t  bg_smc_file[],  bg_sos_file[],  bg_ta_file[], n24_vbios_file[];
extern const uint32_t bg_ce_file_len,   bg_pfp_file_len,  bg_me_file_len;
extern const uint32_t bg_mec_file_len,  bg_rlc_file_len,  bg_sdma_file_len;
extern const uint32_t bg_smc_file_len,  bg_sos_file_len,  bg_ta_file_len, n24_vbios_file_len;
}

static bool g_dry_run = false;
static bool g_no_hw   = false;
static bool g_debug   = false;
static bool g_psp_skip_patched[4] = { false, false, false, false };

/* Live telemetry counters published to Navi24Peer in IORegistry */
static volatile uint32_t g_stat_plugin_init    = 0;
static volatile uint32_t g_stat_x6810_loaded   = 0;
static volatile uint32_t g_stat_hooks_ok       = 0;
static volatile uint32_t g_stat_psp_skip_ok    = 0;
static volatile uint32_t g_stat_gc_calls       = 0;
static volatile uint32_t g_stat_gc_mapped      = 0;
static volatile uint32_t g_stat_sdma_calls     = 0;
static volatile uint32_t g_stat_sdma_mapped    = 0;
static volatile uint32_t g_stat_smu_ver_calls  = 0;
static volatile uint32_t g_stat_smu_ver_mapped = 0;
static volatile uint32_t g_stat_smu_ucode_ok   = 0;
static volatile uint32_t g_stat_psp_asic_mapped = 0;
static volatile uint32_t g_stat_psp_kdb        = 0;
static volatile uint32_t g_stat_psp_sysdrv     = 0;
static volatile uint32_t g_stat_psp_sos        = 0;
static volatile uint32_t g_stat_psp_spl        = 0;
static volatile int32_t  g_stat_psp_kdb_ret    = -1;
static volatile int32_t  g_stat_psp_spl_ret    = -1;
static volatile int32_t  g_stat_psp_sysdrv_ret = -1;
static volatile int32_t  g_stat_psp_sos_ret    = -1;
static volatile int32_t  g_stat_psp_ring_ret   = -1;
static volatile int32_t  g_stat_psp_tmr_ret    = -1;
static volatile int32_t  g_stat_psp_asd_ret    = -1;
static volatile int32_t  g_stat_psp_dtm_ret    = -1;
static volatile uint32_t g_stat_psp_npfw_calls = 0;
static volatile int32_t  g_stat_psp_npfw_ret   = -1;
static volatile uint32_t g_stat_pci_quiesced   = 0;
static char              g_psp_last_step[128]  = { 0 };
static char              g_psp_last_err[256]   = { 0 };
static volatile uint32_t g_stat_psp_err_code   = 0;
static volatile uint32_t g_stat_ipi_swaps      = 0;
static volatile uint64_t g_stat_ipi_pass_mask  = 0;
static volatile uint32_t g_stat_ttl_calls      = 0;
static volatile int32_t  g_stat_ttl_last_ret   = -1;
static volatile uint32_t g_stat_gate_ms        = 0;
static volatile uint32_t g_stat_accel_pub      = 0;
static volatile uint32_t g_stat_accel_reg      = 0;
static volatile uint32_t g_stat_ret_06         = 0xFFFFFFFFu;
static volatile uint32_t g_stat_ret_1b         = 0xFFFFFFFFu;
static volatile uint32_t g_stat_devtable_ok    = 0;
static volatile uint32_t g_stat_vbios_len      = 0;
static volatile uint32_t g_stat_ttlsvc_calls   = 0;
static volatile uint32_t g_stat_ttlsvc_ret     = 0xFFFFFFFFu;
static volatile uint32_t g_stat_smu_exit_calls = 0;
static volatile uint32_t g_stat_smu_chk_calls  = 0;
static volatile uint32_t g_stat_smu_if_ver     = 0xFFFFFFFFu;
static volatile uint32_t g_stat_smu_tbl_calls  = 0;
static volatile uint32_t g_stat_smu_pp_sz      = 0;
static volatile uint32_t g_stat_smu_tbl_sz_ok  = 0;
static volatile uint32_t g_stat_smu_append_ok  = 0;
static volatile uint32_t g_stat_smu_wr_calls   = 0;
static volatile uint32_t g_stat_smu_wr_mask    = 0;
static volatile int32_t  g_stat_smu_wr_ret     = -1;
static void * volatile   g_n24_smu_ctx         = nullptr;
static int (*g_n24_smu_sys_feat)(void *, uint8_t *) = nullptr;
static int (*g_n24_smu_send_msg)(void *, uint32_t)  = nullptr;
static volatile uint32_t g_stat_smu_dpm_solved = 0;
static volatile int32_t  g_stat_smu_dpm_ret    = -1;
static volatile int32_t  g_stat_smu_go_dis_ret = -1;
static volatile uint32_t g_stat_smu_dismask_lo = 0;
static volatile uint32_t g_stat_smu_dismask_hi = 0;
static volatile uint64_t g_stat_smu_feat_mask  = 0;
static volatile uint32_t g_stat_pmcsr          = 0xFFFFu;
static volatile uint32_t g_stat_memsize_mb     = 0;
static volatile uint32_t g_stat_psp_c2p35      = 0;
static volatile uint32_t g_stat_psp_c2p81      = 0;
static volatile uint32_t g_stat_m1r_attempted  = 0;
static volatile uint32_t g_stat_m1r_done       = 0;
static volatile uint32_t g_stat_m1r_pre_c2p81  = 0;
static volatile uint32_t g_stat_m1r_post_c2p35 = 0;
static volatile uint32_t g_stat_m1r_post_c2p81 = 0;
static volatile uint32_t g_stat_m1r_wait_ms    = 0;
static volatile uint32_t g_stat_m1r_smu_resp   = 0;
static char              g_abort_reason[64]    = { 0 };
static volatile uint32_t g_stat_smu_hwi_calls  = 0;
static volatile uint32_t g_stat_smu_ctx_hwver  = 0xFFFFFFFFu;
static volatile uint32_t g_stat_smu_ctx_tmout  = 0xFFFFFFFFu;
static volatile uint32_t g_stat_smu_ctx_fwflg  = 0xFFFFFFFFu;
static volatile uint32_t g_stat_smu_ctx_base0  = 0xFFFFFFFFu;
static volatile uint32_t g_stat_smu_ctx_mmio   = 0xFFFFFFFFu;
static volatile uint32_t g_stat_pci_cmd_before = 0xFFFFu;
static volatile uint32_t g_stat_pci_cmd_after  = 0xFFFFu;
static volatile uint32_t g_stat_mmr_nonnull    = 0;
static volatile uint32_t g_stat_visfb_nonnull  = 0;
static volatile uint32_t g_stat_x6000_loaded   = 0;
static volatile uint32_t g_stat_accelfam_loaded = 0;
static volatile uint32_t g_stat_n23_powerup_ret = 0xFFFFFFFFu;
static volatile uint32_t g_stat_sdma1_zeroed   = 0;
static volatile uint32_t g_stat_sdma_remaps    = 0;
static volatile uint32_t g_stat_ea_solved      = 0;
static volatile uint32_t g_stat_ea_called      = 0;
static volatile uint32_t g_stat_ea_before      = 0xFFFFFFFFu;
static volatile uint32_t g_stat_ea_after       = 0xFFFFFFFFu;
static volatile uint32_t g_stat_ea_now         = 0xFFFFFFFFu;
static volatile uint32_t g_stat_ea_reenabled   = 0;
static volatile uint32_t g_stat_da_hook_ok     = 0;
static volatile uint32_t g_stat_da_blocked     = 0;
static void (*g_n24_enableAccelerator)(void *) = nullptr;
static void (*orig_disableAccelerator)(void *) = nullptr;
static void (*g_n24_checkTimestamps)(void *)   = nullptr;
static void (*g_n24_schedReset)(void *)        = nullptr;
static void * volatile   g_n24_accel           = nullptr;
static void * volatile   g_n24_hw              = nullptr;
static void * volatile   g_n24_sched           = nullptr;
static volatile uint32_t g_stat_sched_solved   = 0;
static volatile uint32_t g_stat_sched_reset    = 0;
static volatile uint32_t g_stat_sched_armed    = 0;
static volatile uint32_t g_stat_sched_ticks    = 0;
static volatile uint32_t g_stat_hw_polls       = 0;
static volatile uint32_t g_stat_sched_refuse   = 0;
static volatile uint32_t g_stat_sched_why      = 0;
static volatile uint32_t g_stat_sched_stopped  = 0;
static volatile uint32_t g_sched_in_flight     = 0;
static volatile uint32_t g_diag_snap_done      = 0;
static volatile uint32_t g_diag_sdma0_f32      = 0xFFFFFFFFu;
static volatile uint32_t g_diag_sdma0_stat     = 0xFFFFFFFFu;
static volatile uint32_t g_diag_sdma0_stat1    = 0xFFFFFFFFu;
static volatile uint32_t g_diag_sdma0_rb_cntl  = 0xFFFFFFFFu;
static volatile uint32_t g_diag_sdma0_rb_base  = 0xFFFFFFFFu;
static volatile uint32_t g_diag_sdma0_rb_rptr  = 0xFFFFFFFFu;
static volatile uint32_t g_diag_sdma0_rb_wptr  = 0xFFFFFFFFu;
static volatile uint32_t g_diag_sdma0_db       = 0xFFFFFFFFu;
static volatile uint32_t g_diag_sdma0_dboff    = 0xFFFFFFFFu;
static volatile uint32_t g_diag_gc_vm_fault    = 0xFFFFFFFFu;
static volatile uint32_t g_diag_gc_base0       = 0xFFFFFFFFu;
static volatile uint32_t g_diag_gc_base1       = 0xFFFFFFFFu;
static volatile uint64_t g_diag_ring0_db_ptr   = 0;
static volatile uint32_t g_diag_vmpt_ring_idx  = 0xFFFFFFFFu;
static volatile uint32_t g_diag_page_rb_cntl   = 0xFFFFFFFFu;
static volatile uint32_t g_diag_page_rb_rptr   = 0xFFFFFFFFu;
static volatile uint32_t g_diag_page_rb_wptr   = 0xFFFFFFFFu;
static volatile uint32_t g_diag_page_db        = 0xFFFFFFFFu;
static volatile uint32_t g_diag_page_dboff     = 0xFFFFFFFFu;
static volatile uint32_t g_diag_page_rb_base   = 0xFFFFFFFFu;
static volatile uint32_t g_diag_page_rb_basehi = 0xFFFFFFFFu;
static volatile uint32_t g_diag_vmf_cntl       = 0xFFFFFFFFu;
static volatile uint32_t g_diag_vmf_status     = 0xFFFFFFFFu;
static volatile uint32_t g_diag_vmf_addr_lo    = 0xFFFFFFFFu;
static volatile uint32_t g_diag_vmf_addr_hi    = 0xFFFFFFFFu;
static volatile uint32_t g_diag_ctx0_cntl      = 0xFFFFFFFFu;
static volatile uint32_t g_diag_ctx0_ptb_lo    = 0xFFFFFFFFu;
static volatile uint32_t g_diag_ctx0_ptb_hi    = 0xFFFFFFFFu;
static volatile uint32_t g_diag_gc_fb_base     = 0xFFFFFFFFu;
static volatile uint32_t g_diag_gc_fb_top      = 0xFFFFFFFFu;
static volatile uint32_t g_diag_gc_fb_off      = 0xFFFFFFFFu;
static volatile uint32_t g_diag_vmpt_sub       = 0xFFFFFFFFu;
static volatile uint32_t g_diag_vmpt_cmp       = 0xFFFFFFFFu;
static volatile uint64_t g_diag_vmpt_fence_cpu = 0;
static volatile uint32_t g_diag_vmpt_fence_val = 0xFFFFFFFFu;
static volatile uint64_t g_diag_vmpt_fence_gpu = 0;
static volatile uint32_t g_diag_vmpt_sched_idx = 0xFFFFFFFFu;

static bool n24_sched_sane(void *s) {
    constexpr uintptr_t kFloor = 0xffffff8000000000ULL;
    if (reinterpret_cast<uintptr_t>(s) < kFloor) { g_stat_sched_why = 2; return false; }
    auto *b = static_cast<uint8_t *>(s);
    void *arr = *reinterpret_cast<void **>(b + 0x58);
    uint64_t cnt = *reinterpret_cast<uint64_t *>(b + 0x60);
    void *src = *reinterpret_cast<void **>(b + 0x30);
    void *lck = *reinterpret_cast<void **>(b + 0x48);
    if (reinterpret_cast<uintptr_t>(arr) < kFloor) { g_stat_sched_why = 3; return false; }
    if (cnt == 0 || cnt > 64)                      { g_stat_sched_why = 4; return false; }
    if (reinterpret_cast<uintptr_t>(src) < kFloor) { g_stat_sched_why = 5; return false; }
    if (reinterpret_cast<uintptr_t>(lck) < kFloor) { g_stat_sched_why = 6; return false; }
    return true;
}
static volatile uint32_t g_stat_devtype        = 0xFFFFFFFFu;
static volatile uint32_t g_stat_icm_injected   = 0;
static volatile uint32_t g_stat_icm_reg_calls  = 0;
static volatile uint32_t g_stat_icm_unreg_calls = 0;
static volatile uint32_t g_stat_captable_ok    = 0;
static volatile uint32_t g_stat_swip_calls     = 0;
static volatile uint32_t g_stat_fail_client    = 0xFFFFFFFFu;
static volatile uint32_t g_stat_fail_event     = 0xFFFFFFFFu;
static uint16_t          g_swip_ring[64]       = { 0 };
static volatile uint32_t g_swip_ring_n         = 0;
static char              g_swip_trace[512]     = { 0 };

class Navi24Peer : public IOService {
    OSDeclareDefaultStructors(Navi24Peer)
private:
    IOService      *pciDev           = nullptr;
    IOService      *accelerator      = nullptr;
    const OSSymbol *symSpecialAMDKey = nullptr;
    thread_call_t   hwlibsGateCall   = nullptr;
    thread_call_t   postRegisterCall = nullptr;
    thread_call_t   schedTickCall    = nullptr;
    thread_call_t   diagSnapCall     = nullptr;
    uint32_t        gateElapsedMs    = 0;
    uint32_t        schedRefuseRun   = 0;
    bool            gateDone         = false;

    static void hwlibsGateAction(thread_call_param_t p0, thread_call_param_t p1);
    static void postRegisterAction(thread_call_param_t p0, thread_call_param_t p1);
    static void schedTickAction(thread_call_param_t p0, thread_call_param_t p1);
    static void diagSnapAction(thread_call_param_t p0, thread_call_param_t p1);
    void pollHwlibsGate();
    void handlePostRegister();
    void handleSchedTick();
    void handleDiagSnap();
    void armSchedTick(uint32_t delay_us = 2000u);

public:
    bool init(OSDictionary *dictionary = nullptr) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;
    IOReturn callPlatformFunction(const OSSymbol *functionName, bool waitForFunction,
                                  void *p1, void *p2, void *p3, void *p4) override;
    void publishTelemetry();
    void quiescePci();
};

OSDefineMetaClassAndStructors(Navi24Peer, IOService)

static Navi24Peer *g_peer = nullptr;

static void n24_publish_telemetry() {
    if (g_peer) {
        g_peer->publishTelemetry();
    }
}

void Navi24Peer::publishTelemetry() {
    setProperty("N24_Version", PLUGIN_VERSION);
    setProperty("N24_DryRun", g_dry_run ? 1ULL : 0ULL, 32);
    setProperty("N24_PluginInit", static_cast<uint64_t>(g_stat_plugin_init), 32);
    setProperty("N24_X6810Loaded", static_cast<uint64_t>(g_stat_x6810_loaded), 32);
    setProperty("N24_HooksOK", static_cast<uint64_t>(g_stat_hooks_ok), 32);
    setProperty("N24_PspSkipOK", static_cast<uint64_t>(g_stat_psp_skip_ok), 32);
    setProperty("N24_GcCalls", static_cast<uint64_t>(g_stat_gc_calls), 32);
    setProperty("N24_GcMapped", static_cast<uint64_t>(g_stat_gc_mapped), 32);
    setProperty("N24_SdmaCalls", static_cast<uint64_t>(g_stat_sdma_calls), 32);
    setProperty("N24_SdmaMapped", static_cast<uint64_t>(g_stat_sdma_mapped), 32);
    setProperty("N24_SmuVerCalls", static_cast<uint64_t>(g_stat_smu_ver_calls), 32);
    setProperty("N24_SmuVerMapped", static_cast<uint64_t>(g_stat_smu_ver_mapped), 32);
    setProperty("N24_SmuUcodeOK", static_cast<uint64_t>(g_stat_smu_ucode_ok), 32);
    setProperty("N24_PspAsicMapped", static_cast<uint64_t>(g_stat_psp_asic_mapped), 32);
    setProperty("N24_PspKdb", static_cast<uint64_t>(g_stat_psp_kdb), 32);
    setProperty("N24_PspSysdrv", static_cast<uint64_t>(g_stat_psp_sysdrv), 32);
    setProperty("N24_PspSos", static_cast<uint64_t>(g_stat_psp_sos), 32);
    setProperty("N24_PspSpl", static_cast<uint64_t>(g_stat_psp_spl), 32);
    setProperty("N24_PspKdbRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_psp_kdb_ret)), 32);
    setProperty("N24_PspSplRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_psp_spl_ret)), 32);
    setProperty("N24_PspSysdrvRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_psp_sysdrv_ret)), 32);
    setProperty("N24_PspSosRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_psp_sos_ret)), 32);
    setProperty("N24_PspRingRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_psp_ring_ret)), 32);
    setProperty("N24_PspTmrRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_psp_tmr_ret)), 32);
    setProperty("N24_PspAsdRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_psp_asd_ret)), 32);
    setProperty("N24_PspDtmRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_psp_dtm_ret)), 32);
    setProperty("N24_PspNpfwCalls", static_cast<uint64_t>(g_stat_psp_npfw_calls), 32);
    setProperty("N24_PspNpfwRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_psp_npfw_ret)), 32);
    setProperty("N24_PciQuiesced", static_cast<uint64_t>(g_stat_pci_quiesced), 32);
    setProperty("N24_PspErrCode", static_cast<uint64_t>(g_stat_psp_err_code), 32);
    if (g_psp_last_step[0]) setProperty("N24_PspLastStep", g_psp_last_step);
    if (g_psp_last_err[0])  setProperty("N24_PspLastErr", g_psp_last_err);
    setProperty("N24_IpiSwaps", static_cast<uint64_t>(g_stat_ipi_swaps), 32);
    setProperty("N24_IpiPassMask", static_cast<uint64_t>(g_stat_ipi_pass_mask), 64);
    setProperty("N24_TtlCalls", static_cast<uint64_t>(g_stat_ttl_calls), 32);
    setProperty("N24_TtlLastRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_ttl_last_ret)), 32);
    setProperty("N24_GateMs", static_cast<uint64_t>(g_stat_gate_ms), 32);
    setProperty("N24_AccelPublished", static_cast<uint64_t>(g_stat_accel_pub), 32);
    setProperty("N24_AccelRegistered", static_cast<uint64_t>(g_stat_accel_reg), 32);
    setProperty("N24_Ret06", static_cast<uint64_t>(g_stat_ret_06), 32);
    setProperty("N24_Ret1B", static_cast<uint64_t>(g_stat_ret_1b), 32);
    setProperty("N24_X6000Loaded", static_cast<uint64_t>(g_stat_x6000_loaded), 32);
    setProperty("N24_PowerUpRet", static_cast<uint64_t>(g_stat_n23_powerup_ret), 32);
    setProperty("N24_Sdma1Zeroed", static_cast<uint64_t>(g_stat_sdma1_zeroed), 32);
    setProperty("N24_SdmaRemaps", static_cast<uint64_t>(g_stat_sdma_remaps), 32);
    setProperty("N24_EaSolved", static_cast<uint64_t>(g_stat_ea_solved), 32);
    setProperty("N24_EaCalled", static_cast<uint64_t>(g_stat_ea_called), 32);
    setProperty("N24_EaBefore", static_cast<uint64_t>(g_stat_ea_before), 32);
    setProperty("N24_EaAfter", static_cast<uint64_t>(g_stat_ea_after), 32);
    setProperty("N24_EaNow", static_cast<uint64_t>(g_stat_ea_now), 32);
    setProperty("N24_EaReenabled", static_cast<uint64_t>(g_stat_ea_reenabled), 32);
    setProperty("N24_DaHookOK", static_cast<uint64_t>(g_stat_da_hook_ok), 32);
    setProperty("N24_DaBlocked", static_cast<uint64_t>(g_stat_da_blocked), 32);
    setProperty("N24_SchedSolved", static_cast<uint64_t>(g_stat_sched_solved), 32);
    setProperty("N24_SchedReset", static_cast<uint64_t>(g_stat_sched_reset), 32);
    setProperty("N24_SchedArmed", static_cast<uint64_t>(g_stat_sched_armed), 32);
    setProperty("N24_SchedTicks", static_cast<uint64_t>(g_stat_sched_ticks), 32);
    setProperty("N24_HwPolls", static_cast<uint64_t>(g_stat_hw_polls), 32);
    setProperty("N24_SchedRefuse", static_cast<uint64_t>(g_stat_sched_refuse), 32);
    setProperty("N24_SchedWhy", static_cast<uint64_t>(g_stat_sched_why), 32);
    setProperty("N24_SchedStopped", static_cast<uint64_t>(g_stat_sched_stopped), 32);
    setProperty("N24_DiagSnap", static_cast<uint64_t>(g_diag_snap_done), 32);
    setProperty("N24_Sdma0F32", static_cast<uint64_t>(g_diag_sdma0_f32), 32);
    setProperty("N24_Sdma0Stat", static_cast<uint64_t>(g_diag_sdma0_stat), 32);
    setProperty("N24_Sdma0Stat1", static_cast<uint64_t>(g_diag_sdma0_stat1), 32);
    setProperty("N24_Sdma0RbCntl", static_cast<uint64_t>(g_diag_sdma0_rb_cntl), 32);
    setProperty("N24_Sdma0RbBase", static_cast<uint64_t>(g_diag_sdma0_rb_base), 32);
    setProperty("N24_Sdma0RbRptr", static_cast<uint64_t>(g_diag_sdma0_rb_rptr), 32);
    setProperty("N24_Sdma0RbWptr", static_cast<uint64_t>(g_diag_sdma0_rb_wptr), 32);
    setProperty("N24_Sdma0Db", static_cast<uint64_t>(g_diag_sdma0_db), 32);
    setProperty("N24_Sdma0DbOff", static_cast<uint64_t>(g_diag_sdma0_dboff), 32);
    setProperty("N24_GcVmFault", static_cast<uint64_t>(g_diag_gc_vm_fault), 32);
    setProperty("N24_GcBase0", static_cast<uint64_t>(g_diag_gc_base0), 32);
    setProperty("N24_GcBase1", static_cast<uint64_t>(g_diag_gc_base1), 32);
    setProperty("N24_Ring0DbPtr", g_diag_ring0_db_ptr, 64);
    setProperty("N24_VmptRingIdx", static_cast<uint64_t>(g_diag_vmpt_ring_idx), 32);
    setProperty("N24_PageRbCntl", static_cast<uint64_t>(g_diag_page_rb_cntl), 32);
    setProperty("N24_PageRbRptr", static_cast<uint64_t>(g_diag_page_rb_rptr), 32);
    setProperty("N24_PageRbWptr", static_cast<uint64_t>(g_diag_page_rb_wptr), 32);
    setProperty("N24_PageDb", static_cast<uint64_t>(g_diag_page_db), 32);
    setProperty("N24_PageDbOff", static_cast<uint64_t>(g_diag_page_dboff), 32);
    setProperty("N24_PageRbBase", static_cast<uint64_t>(g_diag_page_rb_base), 32);
    setProperty("N24_PageRbBaseHi", static_cast<uint64_t>(g_diag_page_rb_basehi), 32);
    setProperty("N24_VmfCntl", static_cast<uint64_t>(g_diag_vmf_cntl), 32);
    setProperty("N24_VmfStatus", static_cast<uint64_t>(g_diag_vmf_status), 32);
    setProperty("N24_VmfAddrLo", static_cast<uint64_t>(g_diag_vmf_addr_lo), 32);
    setProperty("N24_VmfAddrHi", static_cast<uint64_t>(g_diag_vmf_addr_hi), 32);
    setProperty("N24_Ctx0Cntl", static_cast<uint64_t>(g_diag_ctx0_cntl), 32);
    setProperty("N24_Ctx0PtbLo", static_cast<uint64_t>(g_diag_ctx0_ptb_lo), 32);
    setProperty("N24_Ctx0PtbHi", static_cast<uint64_t>(g_diag_ctx0_ptb_hi), 32);
    setProperty("N24_GcFbBase", static_cast<uint64_t>(g_diag_gc_fb_base), 32);
    setProperty("N24_GcFbTop", static_cast<uint64_t>(g_diag_gc_fb_top), 32);
    setProperty("N24_GcFbOff", static_cast<uint64_t>(g_diag_gc_fb_off), 32);
    setProperty("N24_VmptSub", static_cast<uint64_t>(g_diag_vmpt_sub), 32);
    setProperty("N24_VmptCmp", static_cast<uint64_t>(g_diag_vmpt_cmp), 32);
    setProperty("N24_VmptFenceCpu", g_diag_vmpt_fence_cpu, 64);
    setProperty("N24_VmptFenceVal", static_cast<uint64_t>(g_diag_vmpt_fence_val), 32);
    setProperty("N24_VmptFenceGpu", g_diag_vmpt_fence_gpu, 64);
    setProperty("N24_VmptSchedIdx", static_cast<uint64_t>(g_diag_vmpt_sched_idx), 32);
    setProperty("N24_DevTableOK", static_cast<uint64_t>(g_stat_devtable_ok), 32);
    setProperty("N24_VbiosLen", static_cast<uint64_t>(g_stat_vbios_len), 32);
    setProperty("N24_TtlSvcCalls", static_cast<uint64_t>(g_stat_ttlsvc_calls), 32);
    setProperty("N24_TtlSvcRet", static_cast<uint64_t>(g_stat_ttlsvc_ret), 32);
    setProperty("N24_SmuExitCalls", static_cast<uint64_t>(g_stat_smu_exit_calls), 32);
    setProperty("N24_SmuChkCalls", static_cast<uint64_t>(g_stat_smu_chk_calls), 32);
    setProperty("N24_SmuIfVer", static_cast<uint64_t>(g_stat_smu_if_ver), 32);
    setProperty("N24_SmuTblCalls", static_cast<uint64_t>(g_stat_smu_tbl_calls), 32);
    setProperty("N24_SmuPpSz", static_cast<uint64_t>(g_stat_smu_pp_sz), 32);
    setProperty("N24_SmuTblSzPatched", static_cast<uint64_t>(g_stat_smu_tbl_sz_ok), 32);
    setProperty("N24_SmuAppendShiftOK", static_cast<uint64_t>(g_stat_smu_append_ok), 32);
    setProperty("N24_SmuWriteCalls", static_cast<uint64_t>(g_stat_smu_wr_calls), 32);
    setProperty("N24_SmuWriteMask", static_cast<uint64_t>(g_stat_smu_wr_mask), 32);
    setProperty("N24_SmuWriteRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_smu_wr_ret)), 32);
    setProperty("N24_SmuDpmSolved", static_cast<uint64_t>(g_stat_smu_dpm_solved), 32);
    setProperty("N24_SmuDpmRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_smu_dpm_ret)), 32);
    setProperty("N24_SmuGfxOffDisRet", static_cast<uint64_t>(static_cast<uint32_t>(g_stat_smu_go_dis_ret)), 32);
    setProperty("N24_SmuDisMaskLo", static_cast<uint64_t>(g_stat_smu_dismask_lo), 32);
    setProperty("N24_SmuDisMaskHi", static_cast<uint64_t>(g_stat_smu_dismask_hi), 32);
    setProperty("N24_SmuFeatMask", g_stat_smu_feat_mask, 64);
    setProperty("N24_Pmcsr", static_cast<uint64_t>(g_stat_pmcsr), 32);
    setProperty("N24_MemSizeMB", static_cast<uint64_t>(g_stat_memsize_mb), 32);
    setProperty("N24_PspC2p35", static_cast<uint64_t>(g_stat_psp_c2p35), 32);
    setProperty("N24_PspC2p81", static_cast<uint64_t>(g_stat_psp_c2p81), 32);
    setProperty("N24_M1rAttempted", static_cast<uint64_t>(g_stat_m1r_attempted), 32);
    setProperty("N24_M1rDone", static_cast<uint64_t>(g_stat_m1r_done), 32);
    setProperty("N24_M1rPreC2p81", static_cast<uint64_t>(g_stat_m1r_pre_c2p81), 32);
    setProperty("N24_M1rPostC2p35", static_cast<uint64_t>(g_stat_m1r_post_c2p35), 32);
    setProperty("N24_M1rPostC2p81", static_cast<uint64_t>(g_stat_m1r_post_c2p81), 32);
    setProperty("N24_M1rWaitMs", static_cast<uint64_t>(g_stat_m1r_wait_ms), 32);
    setProperty("N24_M1rSmuResp", static_cast<uint64_t>(g_stat_m1r_smu_resp), 32);
    if (g_abort_reason[0]) setProperty("N24_AbortReason", g_abort_reason);
    setProperty("N24_SmuHwiCalls", static_cast<uint64_t>(g_stat_smu_hwi_calls), 32);
    setProperty("N24_SmuCtxHwVer", static_cast<uint64_t>(g_stat_smu_ctx_hwver), 32);
    setProperty("N24_SmuCtxTmout", static_cast<uint64_t>(g_stat_smu_ctx_tmout), 32);
    setProperty("N24_SmuCtxFwFlg", static_cast<uint64_t>(g_stat_smu_ctx_fwflg), 32);
    setProperty("N24_SmuCtxBase0", static_cast<uint64_t>(g_stat_smu_ctx_base0), 32);
    setProperty("N24_SmuCtxMmio", static_cast<uint64_t>(g_stat_smu_ctx_mmio), 32);
    setProperty("N24_PciCmdBefore", static_cast<uint64_t>(g_stat_pci_cmd_before), 32);
    setProperty("N24_PciCmdAfter", static_cast<uint64_t>(g_stat_pci_cmd_after), 32);
    setProperty("N24_MmrNonNull", static_cast<uint64_t>(g_stat_mmr_nonnull), 32);
    setProperty("N24_VisFbNonNull", static_cast<uint64_t>(g_stat_visfb_nonnull), 32);
    setProperty("N24_DevType", static_cast<uint64_t>(g_stat_devtype), 32);
    setProperty("N24_IcmInjected", static_cast<uint64_t>(g_stat_icm_injected), 32);
    setProperty("N24_IcmRegCalls", static_cast<uint64_t>(g_stat_icm_reg_calls), 32);
    setProperty("N24_IcmUnregCalls", static_cast<uint64_t>(g_stat_icm_unreg_calls), 32);
    setProperty("N24_CapTableOK", static_cast<uint64_t>(g_stat_captable_ok), 32);
    setProperty("N24_SwipCalls", static_cast<uint64_t>(g_stat_swip_calls), 32);
    setProperty("N24_FailClient", static_cast<uint64_t>(g_stat_fail_client), 32);
    setProperty("N24_FailEvent", static_cast<uint64_t>(g_stat_fail_event), 32);
    if (g_swip_trace[0]) {
        setProperty("N24_SwipTrace", g_swip_trace);
    }
}

#define n24_log(fmt, ...) IOLog("Navi24GPU: " fmt "\n", ##__VA_ARGS__)
#define n24_dbg(fmt, ...) do { if (g_debug) IOLog("Navi24GPU[dbg]: " fmt "\n", ##__VA_ARGS__); } while (0)

bool Navi24Peer::init(OSDictionary *dictionary) {
    if (!IOService::init(dictionary)) {
        return false;
    }
    symSpecialAMDKey = OSSymbol::withCString("SpecialAMDKey");
    hwlibsGateCall   = thread_call_allocate(hwlibsGateAction, this);
    postRegisterCall = thread_call_allocate(postRegisterAction, this);
    schedTickCall    = thread_call_allocate(schedTickAction, this);
    diagSnapCall     = thread_call_allocate(diagSnapAction, this);
    return symSpecialAMDKey != nullptr && hwlibsGateCall != nullptr &&
           postRegisterCall != nullptr && schedTickCall != nullptr &&
           diagSnapCall != nullptr;
}

void Navi24Peer::hwlibsGateAction(thread_call_param_t p0, thread_call_param_t) {
    if (auto *self = static_cast<Navi24Peer *>(p0)) {
        self->pollHwlibsGate();
    }
}

void Navi24Peer::quiescePci() {
    if (auto *pci = OSDynamicCast(IOPCIDevice, pciDev)) {
        pci->setBusMasterEnable(false);
        pci->setMemoryEnable(false);
        g_stat_pci_quiesced = 1;
        n24_log("Navi24Peer: quiesced RX 6500M PCIe (BusMaster=0, Memory=0) for clean warm reboot");
    }
}

void Navi24Peer::pollHwlibsGate() {
    if (gateDone || !pciDev) return;
    if (g_stat_hooks_ok >= 26) {
        gateDone = true;
        g_stat_gate_ms = gateElapsedMs;
        g_stat_accel_pub = 1;
        pciDev->setProperty("LoadAccelerator", kOSBooleanTrue);
        pciDev->registerService();
        n24_log("Navi24Peer: HWLibs gate passed at %u ms (hooks=%u, psp=%u) -> published LoadAccelerator",
                gateElapsedMs, g_stat_hooks_ok, g_stat_psp_skip_ok);
        publishTelemetry();
        return;
    }
    if (gateElapsedMs >= 60000u) {
        gateDone = true;
        g_stat_gate_ms = gateElapsedMs;
        n24_log("Navi24Peer: HWLibs gate TIMED OUT at %u ms (hooks=%u) -> NOT publishing LoadAccelerator",
                gateElapsedMs, g_stat_hooks_ok);
        publishTelemetry();
        return;
    }
    gateElapsedMs += 25u;
    uint64_t deadline = 0;
    clock_interval_to_deadline(25u, kMillisecondScale, &deadline);
    thread_call_enter_delayed(hwlibsGateCall, deadline);
}

void Navi24Peer::postRegisterAction(thread_call_param_t p0, thread_call_param_t) {
    if (auto *self = static_cast<Navi24Peer *>(p0)) {
        self->handlePostRegister();
    }
}

void Navi24Peer::schedTickAction(thread_call_param_t p0, thread_call_param_t) {
    if (auto *self = static_cast<Navi24Peer *>(p0)) {
        self->handleSchedTick();
    }
}

void Navi24Peer::diagSnapAction(thread_call_param_t p0, thread_call_param_t) {
    if (auto *self = static_cast<Navi24Peer *>(p0)) {
        self->handleDiagSnap();
    }
}

void Navi24Peer::handleDiagSnap() {
    constexpr uintptr_t kFloor = 0xffffff8000000000ULL;
    if (reinterpret_cast<uintptr_t>(g_n24_hw) >= kFloor) {
        auto *hb = reinterpret_cast<const uint8_t *>(g_n24_hw);
        g_diag_gc_base0 = *reinterpret_cast<const uint32_t *>(hb + 0x206c4);
        g_diag_gc_base1 = *reinterpret_cast<const uint32_t *>(hb + 0x206c8);
        void *sdma0 = *reinterpret_cast<void * const *>(hb + 0x3b8);
        if (reinterpret_cast<uintptr_t>(sdma0) >= kFloor) {
            auto *s0b = reinterpret_cast<const uint8_t *>(sdma0);
            void *ring0 = *reinterpret_cast<void * const *>(s0b + 0x50);
            if (reinterpret_cast<uintptr_t>(ring0) >= kFloor) {
                g_diag_ring0_db_ptr = *reinterpret_cast<const uint64_t *>(reinterpret_cast<const uint8_t *>(ring0) + 0xc0);
            }
            void *ch = *reinterpret_cast<void * const *>(s0b + (g_diag_vmpt_ring_idx == 1u ? 0xc8u : 0xc0u));
            if (reinterpret_cast<uintptr_t>(ch) >= kFloor) {
                auto *cb = reinterpret_cast<const uint8_t *>(ch);
                g_diag_vmpt_sub       = *reinterpret_cast<const volatile uint32_t *>(cb + 0x80u);
                g_diag_vmpt_cmp       = *reinterpret_cast<const volatile uint32_t *>(cb + 0x84u);
                uint64_t fcpu         = *reinterpret_cast<const volatile uint64_t *>(cb + 0xc0u);
                g_diag_vmpt_fence_cpu = fcpu;
                if (fcpu >= kFloor) {
                    g_diag_vmpt_fence_val = *reinterpret_cast<const volatile uint32_t *>(static_cast<uintptr_t>(fcpu));
                }
                g_diag_vmpt_fence_gpu = *reinterpret_cast<const volatile uint64_t *>(cb + 0xc8u);
                g_diag_vmpt_sched_idx = *reinterpret_cast<const volatile uint32_t *>(cb + 0xe0u);
            }
        }
    }
    if (auto *pci = OSDynamicCast(IOPCIDevice, pciDev)) {
        if (IOMemoryMap *mmio_map = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress5, kIOMapInhibitCache)) {
            auto *mmio = reinterpret_cast<const volatile uint32_t *>(mmio_map->getVirtualAddress());
            uint32_t len = static_cast<uint32_t>(mmio_map->getLength());
            if (mmio && len >= 0x20000u) {
                uint32_t sb = (g_diag_gc_base0 && g_diag_gc_base0 < 0x10000u) ? g_diag_gc_base0 : 0x1260u;
                if ((sb + 0x120u) * 4u <= len) {
                    g_diag_sdma0_f32     = mmio[sb + 0x2au];
                    g_diag_sdma0_stat    = mmio[sb + 0x34u];
                    g_diag_sdma0_stat1   = mmio[sb + 0x35u];
                    g_diag_sdma0_rb_cntl = mmio[sb + 0x80u];
                    g_diag_sdma0_rb_base = mmio[sb + 0x81u];
                    g_diag_sdma0_rb_rptr = mmio[sb + 0x83u];
                    g_diag_sdma0_rb_wptr = mmio[sb + 0x85u];
                    g_diag_sdma0_db      = mmio[sb + 0x92u];
                    g_diag_sdma0_dboff   = mmio[sb + 0xabu];
                    g_diag_page_rb_cntl  = mmio[sb + 0xd8u];
                    g_diag_page_rb_base  = mmio[sb + 0xd9u];
                    g_diag_page_rb_basehi= mmio[sb + 0xdau];
                    g_diag_page_rb_rptr  = mmio[sb + 0xdbu];
                    g_diag_page_rb_wptr  = mmio[sb + 0xddu];
                    g_diag_page_db       = mmio[sb + 0xeau];
                    g_diag_page_dboff    = mmio[sb + 0x103u];
                }
                if ((sb + 0x1710u) * 4u <= len) {
                    g_diag_gc_vm_fault = mmio[sb + 0x15d4u];
                    g_diag_vmf_cntl    = mmio[sb + 0x15c4u];
                    g_diag_vmf_status  = mmio[sb + 0x15c8u];
                    g_diag_vmf_addr_lo = mmio[sb + 0x15c9u];
                    g_diag_vmf_addr_hi = mmio[sb + 0x15cau];
                    g_diag_ctx0_cntl   = mmio[sb + 0x15fcu];
                    g_diag_ctx0_ptb_lo = mmio[sb + 0x1667u];
                    g_diag_ctx0_ptb_hi = mmio[sb + 0x1668u];
                    g_diag_gc_fb_base  = mmio[sb + 0x16fcu];
                    g_diag_gc_fb_top   = mmio[sb + 0x16fdu];
                    g_diag_gc_fb_off   = mmio[sb + 0x16e7u];
                }
            }
            mmio_map->release();
        }
    }
    if (accelerator && !checkKernelArgument("-navi24noea")) {
        uintptr_t a = reinterpret_cast<uintptr_t>(accelerator);
        volatile uint32_t *flags = reinterpret_cast<volatile uint32_t *>(a + 0xc78);
        uint32_t cur = *flags;
        if ((cur & 2u) == 0u && g_n24_enableAccelerator) {
            IOLock *l = *reinterpret_cast<IOLock **>(a + 0x88);
            if (reinterpret_cast<uintptr_t>(l) >= kFloor) {
                IOLockLock(l);
                g_n24_enableAccelerator(accelerator);
                IOLockWakeup(l, accelerator, false);
                IOLockUnlock(l);
                g_stat_ea_reenabled++;
                cur = *flags;
            }
        }
        g_stat_ea_now = cur;
    }
    g_diag_snap_done++;
    publishTelemetry();
    if (g_diag_snap_done == 1u && diagSnapCall) {
        uint64_t dl = 0;
        clock_interval_to_deadline(20u, kSecondScale, &dl);
        thread_call_enter_delayed(diagSnapCall, dl);
    }
    n24_log("DiagSnap #%u: gcBase=(0x%x,0x%x) f32=0x%x stat=0x%x rbCntl=0x%x rptr=0x%x wptr=0x%x db=0x%x dbOff=0x%x vmFault=0x%x ticks=%u",
            g_diag_snap_done, g_diag_gc_base0, g_diag_gc_base1, g_diag_sdma0_f32, g_diag_sdma0_stat,
            g_diag_sdma0_rb_cntl, g_diag_sdma0_rb_rptr, g_diag_sdma0_rb_wptr, g_diag_sdma0_db,
            g_diag_sdma0_dboff, g_diag_gc_vm_fault, g_stat_sched_ticks);
}

void Navi24Peer::armSchedTick(uint32_t delay_us) {
    if (!schedTickCall || g_stat_sched_stopped) return;
    uint64_t deadline = 0;
    clock_interval_to_deadline(delay_us, kMicrosecondScale, &deadline);
    thread_call_enter_delayed(schedTickCall, deadline);
}

/* Strictly allocation-free and lock-free on thread_call (no setProperty/IOLog).
 * Tracks in-flight execution atomically so stop()/free() can drain safely. */
void Navi24Peer::handleSchedTick() {
    __atomic_fetch_add(&g_sched_in_flight, 1u, __ATOMIC_ACQ_REL);
    if (!__atomic_load_n(&g_stat_sched_stopped, __ATOMIC_ACQUIRE)) {
        void *s = g_n24_sched;
        if (!s && reinterpret_cast<uintptr_t>(g_n24_hw) >= 0xffffff8000000000ULL) {
            s = *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(g_n24_hw) + 0x20648);
            if (n24_sched_sane(s)) {
                g_n24_sched = s;
            }
        }
        if (g_n24_checkTimestamps && n24_sched_sane(s)) {
            schedRefuseRun = 0;
            g_n24_checkTimestamps(s);
            g_stat_sched_ticks++;
        } else {
            g_stat_sched_refuse++;
            schedRefuseRun++;
            if (schedRefuseRun >= 16u) {
                __atomic_store_n(&g_stat_sched_stopped, 1u, __ATOMIC_RELEASE);
            }
        }
        if (!__atomic_load_n(&g_stat_sched_stopped, __ATOMIC_ACQUIRE)) {
            armSchedTick(2000u);
        }
    }
    __atomic_fetch_sub(&g_sched_in_flight, 1u, __ATOMIC_ACQ_REL);
}

void Navi24Peer::handlePostRegister() {
    if (!accelerator || !symSpecialAMDKey) return;
    uint32_t one = 1;
    uint32_t req06 = 0x06;
    n24_log("Navi24Peer: sending SpecialAMDKey 0x06 (PowerPlay Ready) to %s", accelerator->getName());
    IOReturn ret06 = accelerator->callPlatformFunction(symSpecialAMDKey, true, &req06, &one, nullptr, nullptr);
    g_stat_ret_06 = static_cast<uint32_t>(ret06);
    n24_log("Navi24Peer: Request 0x06 returned 0x%08x (powerUp=%u sdma1_zeroed=%u)",
            ret06, g_stat_n23_powerup_ret, g_stat_sdma1_zeroed);
    publishTelemetry();

    if (ret06 != kIOReturnSuccess || g_stat_n23_powerup_ret != 1u) {
        n24_log("Navi24Peer: skipping enableAccelerator because 0x06/powerUp did not succeed (ret06=0x%08x pu=%u)",
                ret06, g_stat_n23_powerup_ret);
        return;
    }

    /* Pre-retire any boot-time VMPT stamp before SpecialAMDKey 0x1B calls
     * finishAllStamps(): hardware has already written *fenceCpu, it only needs
     * AMDSWScheduler::checkTimestamps() to observe it. */
    void *sched_s = nullptr;
    if (g_n24_checkTimestamps &&
        reinterpret_cast<uintptr_t>(g_n24_hw) >= 0xffffff8000000000ULL) {
        void *s = *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(g_n24_hw) + 0x20648);
        if (n24_sched_sane(s)) {
            sched_s = s;
            g_n24_sched = s;
            for (int t = 0; t < 10; t++) {
                g_n24_checkTimestamps(s);
                g_stat_sched_ticks++;
                IOSleep(2);
            }
            n24_log("Navi24Peer: pre-0x1B checkTimestamps x10 done (sched=%p)", s);
        }
    }

    if (!checkKernelArgument("-navi24no1b")) {
        uint32_t req1B = 0x1B;
        n24_log("Navi24Peer: sending SpecialAMDKey 0x1B (hardwareDidStart + HWS SetResources) to %s",
                accelerator->getName());
        IOReturn ret1B = accelerator->callPlatformFunction(symSpecialAMDKey, true, &req1B, &one, nullptr, nullptr);
        g_stat_ret_1b = static_cast<uint32_t>(ret1B);
        n24_log("Navi24Peer: Request 0x1B returned 0x%08x", ret1B);
        publishTelemetry();
    } else {
        n24_log("Navi24Peer: skipping SpecialAMDKey 0x1B (-navi24no1b set)");
    }

    /* On headless RX 6500M (no AMDRadeonX6000Framebuffer / PPLib), SMU PPTable is
     * uploaded during c8e1 but EnableAllSmuFeatures (0x6) is never called, leaving
     * GFXCLK stuck at boot safe clock (~0.92 TFLOPS). Enable SMU DPM features now
     * and immediately disallow GFXOFF (0x29) to prevent idle power-gating hangs. */
    if (!checkKernelArgument("-navi24nodpm") && g_n24_smu_sys_feat &&
        reinterpret_cast<uintptr_t>(g_n24_smu_ctx) >= 0xffffff8000000000ULL) {
        void *sctx = g_n24_smu_ctx;
        auto *sb = reinterpret_cast<uint8_t *>(sctx);
        g_stat_smu_dismask_lo = *reinterpret_cast<uint32_t *>(sb + 0x2f8);
        g_stat_smu_dismask_hi = *reinterpret_cast<uint32_t *>(sb + 0x2fc);
        uint8_t en = 1u;
        int dpm_rc = g_n24_smu_sys_feat(sctx, &en);
        g_stat_smu_dpm_ret   = dpm_rc;
        g_stat_smu_feat_mask = *reinterpret_cast<uint64_t *>(sb + 0x18);
        if (dpm_rc == 0 && g_n24_smu_send_msg) {
            g_stat_smu_go_dis_ret = g_n24_smu_send_msg(sctx, 0x29u); /* PPSMC_MSG_DisallowGfxOff */
        }
        n24_log("Navi24Peer: SMU DPM enable rc=%d featMask=0x%016llx disMask=(0x%08x,0x%08x) disallowGfxOff=%d",
                dpm_rc, g_stat_smu_feat_mask, g_stat_smu_dismask_lo, g_stat_smu_dismask_hi,
                g_stat_smu_go_dis_ret);
        publishTelemetry();
    }

    if (!checkKernelArgument("-navi24noea") && g_n24_enableAccelerator && accelerator) {
        uintptr_t a = reinterpret_cast<uintptr_t>(accelerator);
        volatile uint32_t *flags = reinterpret_cast<volatile uint32_t *>(a + 0xc78);
        IOLock *l = *reinterpret_cast<IOLock **>(a + 0x88);
        uint32_t before = *flags;
        g_stat_ea_before = before;
        if (reinterpret_cast<uintptr_t>(l) >= 0xffffff8000000000ULL) {
            IOLockLock(l);
            if ((*flags & 2u) == 0u) {
                g_n24_enableAccelerator(accelerator);
                g_stat_ea_called = 1;
            }
            IOLockWakeup(l, accelerator, false);
            IOLockUnlock(l);
            uint32_t after = *flags;
            g_stat_ea_after = after;
            n24_log("Navi24Peer: enableAccelerator flags 0x%08x -> 0x%08x (called=%u)",
                    before, after, g_stat_ea_called);
        } else {
            n24_log("Navi24Peer: lock at accel+0x88 (%p) invalid -> skipping enableAccelerator", l);
        }
    }

    bool shouldArmTick = false;
    if (!checkKernelArgument("-navi24notick") && g_n24_checkTimestamps && schedTickCall &&
        reinterpret_cast<uintptr_t>(g_n24_hw) >= 0xffffff8000000000ULL) {
        void *s = sched_s ? sched_s
                          : *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(g_n24_hw) + 0x20648);
        if (n24_sched_sane(s)) {
            /* Do NOT call AMDSWScheduler::reset(s): it zeroes ctx[12].submitted
             * (0x6c) after channel 18 VMPT has already submitted stamp 1, causing
             * AMDSWScheduler::timestampUpdated() to reject *fenceCpu==1 forever! */
            g_n24_sched = s;
            g_stat_sched_armed = 1;
            shouldArmTick = true;
            n24_log("Navi24Peer: arming 500 Hz AMDSWScheduler::checkTimestamps tick in 15s (sched=%p, no reset)", s);
        } else {
            n24_log("Navi24Peer: sched at hw+0x20648 (%p) failed sanity check (why=%u)",
                    s, g_stat_sched_why);
        }
    }
    publishTelemetry();
    if (shouldArmTick) {
        armSchedTick(15000000u);
    }
    if (diagSnapCall) {
        uint64_t dl = 0;
        clock_interval_to_deadline(10u, kSecondScale, &dl);
        thread_call_enter_delayed(diagSnapCall, dl);
    }
}

IOReturn Navi24Peer::callPlatformFunction(const OSSymbol *functionName, bool waitForFunction,
                                          void *p1, void *p2, void *p3, void *p4) {
    if (functionName && symSpecialAMDKey && functionName->isEqualTo(symSpecialAMDKey)) {
        if (!p1) return kIOReturnBadArgument;
        uint32_t req = *reinterpret_cast<uint32_t *>(p1);
        switch (req) {
            case 0x00:
                if (p2) {
                    OSSafeReleaseNULL(accelerator);
                    accelerator = OSDynamicCast(IOService, reinterpret_cast<OSObject *>(p2));
                    if (accelerator) {
                        accelerator->retain();
                        g_n24_accel = accelerator;
                        g_stat_accel_reg++;
                        n24_log("Navi24Peer: SpecialAMDKey 0x00 registered accelerator %s",
                                accelerator->getName());
                        publishTelemetry();
                        if (postRegisterCall) {
                            thread_call_enter(postRegisterCall);
                        }
                    }
                }
                return kIOReturnSuccess;
            case 0x0B:
                g_n24_accel = nullptr;
                OSSafeReleaseNULL(accelerator);
                return kIOReturnSuccess;
            case 0x14:
                if (p2) {
                    *reinterpret_cast<uint32_t *>(p2) = 1;
                    return kIOReturnSuccess;
                }
                return kIOReturnBadArgument;
            default:
                n24_dbg("Navi24Peer: unhandled SpecialAMDKey 0x%02x", req);
                return kIOReturnUnsupported;
        }
    }
    return IOService::callPlatformFunction(functionName, waitForFunction, p1, p2, p3, p4);
}

bool Navi24Peer::start(IOService *provider) {
    if (checkKernelArgument("-navi24off")) {
        n24_log("Navi24Peer: disabled by -navi24off");
        return false;
    }
    if (!IOService::start(provider) || !provider) {
        return false;
    }

    g_peer = this;
    pciDev = provider;

    /* Headless/MUXless RX 6500M boots with PCI Command = 0x0000 (Memory & Bus Master
     * disabled by BIOS). Wake to D0 if needed, enable decoding, and verify BAR5 +
     * PSP bootloader readiness before arming HWServices/Accelerator so a dirty warm
     * reboot or Windows D3cold state fails closed in <1 ms instead of stalling VGA. */
    if (auto *pci = OSDynamicCast(IOPCIDevice, provider)) {
        uint16_t pmcsr = pci->configRead16(0x54);
        if ((pmcsr & 3u) != 0u) {
            pci->configWrite16(0x54, static_cast<uint16_t>(pmcsr & ~3u));
            IOSleep(10);
            pmcsr = pci->configRead16(0x54);
        }
        g_stat_pmcsr = pmcsr;

        g_stat_pci_cmd_before = pci->configRead16(kIOPCIConfigCommand);
        pci->setMemoryEnable(true);
        pci->setBusMasterEnable(true);
        g_stat_pci_cmd_after = pci->configRead16(kIOPCIConfigCommand);
        n24_log("Navi24Peer: PCI cmd 0x%04x -> 0x%04x pmcsr=0x%04x (D%u)",
                g_stat_pci_cmd_before, g_stat_pci_cmd_after, pmcsr, pmcsr & 3u);

        bool hw_clean = false;
        bool need_m1r = false;
        if ((pmcsr & 3u) != 0u) {
            snprintf(g_abort_reason, sizeof(g_abort_reason), "pmcsr_not_d0");
        } else if (IOMemoryMap *mmio_map = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress5, kIOMapInhibitCache)) {
            auto *mmio = reinterpret_cast<volatile uint32_t *>(mmio_map->getVirtualAddress());
            uint32_t len = static_cast<uint32_t>(mmio_map->getLength());
            if (mmio && len >= 0x60000u) {
                uint32_t mem_mb = mmio[0xde3];
                uint32_t c2p35  = mmio[0x16063];
                uint32_t c2p81  = mmio[0x16091];
                g_stat_memsize_mb = mem_mb;
                g_stat_psp_c2p35  = c2p35;
                g_stat_psp_c2p81  = c2p81;
                n24_log("Navi24Peer: preflight mem=%uMB c2p35=0x%08x c2p81=0x%08x",
                        mem_mb, c2p35, c2p81);
                if (mem_mb < 256u || mem_mb > 16384u) {
                    snprintf(g_abort_reason, sizeof(g_abort_reason), "bad_memsize_%u", mem_mb);
                } else if (c2p35 == 0xFFFFFFFFu || (c2p35 & 0x80000000u) == 0u) {
                    snprintf(g_abort_reason, sizeof(g_abort_reason), "psp_bl_not_ready");
                } else if (c2p81 != 0u) {
                    if (!checkKernelArgument("-navi24nom1r")) {
                        need_m1r = true;
                        g_stat_m1r_pre_c2p81 = c2p81;
                    } else {
                        snprintf(g_abort_reason, sizeof(g_abort_reason), "psp_sos_dirty_0x%x", c2p81);
                    }
                } else {
                    hw_clean = true;
                }
            } else {
                snprintf(g_abort_reason, sizeof(g_abort_reason), "bar5_too_small");
            }
            mmio_map->release();
        } else {
            snprintf(g_abort_reason, sizeof(g_abort_reason), "bar5_map_failed");
        }

        /* Warm reboot (macOS->macOS or Windows->macOS) leaves PSP SOS loaded (c2p81 != 0).
         * Trigger SMU Mode 1 Reset (PPSMC_MSG_Mode1Reset = 0x30 on mmMP1_SMN_C2PMSG_66 @ 0x16282),
         * wait >=500 ms for ASIC reset, restore PCI config space, and verify clean PSP BL state. */
        if (need_m1r) {
            g_stat_m1r_attempted = 1;
            n24_log("Navi24Peer: dirty PSP SOS (c2p81=0x%08x) -> executing SMU Mode 1 Reset",
                    g_stat_m1r_pre_c2p81);
            pci->saveDeviceState();
            uint32_t saved_bars[6];
            for (uint32_t b = 0; b < 6u; b++) {
                saved_bars[b] = pci->configRead32(static_cast<uint8_t>(0x10u + b * 4u));
            }
            uint32_t saved_clslat = pci->configRead32(0x0c);
            uint32_t saved_int    = pci->configRead32(0x3c);

            if (IOMemoryMap *m1 = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress5, kIOMapInhibitCache)) {
                auto *mmio = reinterpret_cast<volatile uint32_t *>(m1->getVirtualAddress());
                if (mmio && m1->getLength() >= 0x60000u) {
                    g_stat_m1r_smu_resp = mmio[0x1629a];
                    mmio[0x1629a] = 0u;     /* mmMP1_SMN_C2PMSG_90 (response) */
                    mmio[0x16282] = 0x30u;  /* mmMP1_SMN_C2PMSG_66 <- PPSMC_MSG_Mode1Reset */
                    (void)mmio[0x16282];
                }
                m1->release();
            }

            IOSleep(500);
            uint32_t waited_ms = 500u;
            while (waited_ms < 2000u) {
                uint16_t vid = pci->configRead16(0x00);
                if (vid == 0x1002u) break;
                IOSleep(20);
                waited_ms += 20u;
            }

            pci->restoreDeviceState();
            uint16_t pm2 = pci->configRead16(0x54);
            if ((pm2 & 3u) != 0u) {
                pci->configWrite16(0x54, static_cast<uint16_t>(pm2 & ~3u));
                IOSleep(10);
            }
            for (uint32_t b = 0; b < 6u; b++) {
                if (saved_bars[b] != 0u && pci->configRead32(static_cast<uint8_t>(0x10u + b * 4u)) != saved_bars[b]) {
                    pci->configWrite32(static_cast<uint8_t>(0x10u + b * 4u), saved_bars[b]);
                }
            }
            pci->configWrite32(0x0c, saved_clslat);
            pci->configWrite32(0x3c, saved_int);
            pci->setMemoryEnable(true);
            pci->setBusMasterEnable(true);

            if (IOMemoryMap *m2 = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress5, kIOMapInhibitCache)) {
                auto *mmio = reinterpret_cast<volatile uint32_t *>(m2->getVirtualAddress());
                if (mmio && m2->getLength() >= 0x60000u) {
                    uint32_t c2p35 = 0, c2p81 = 0xFFFFFFFFu, mem_mb = 0;
                    for (uint32_t p = 0; p < 50u; p++) {
                        c2p35  = mmio[0x16063];
                        c2p81  = mmio[0x16091];
                        mem_mb = mmio[0xde3];
                        if (c2p35 != 0xFFFFFFFFu && (c2p35 & 0x80000000u) != 0u && c2p81 == 0u &&
                            mem_mb >= 256u && mem_mb <= 16384u) {
                            break;
                        }
                        IOSleep(20);
                        waited_ms += 20u;
                    }
                    g_stat_m1r_wait_ms    = waited_ms;
                    g_stat_m1r_post_c2p35 = c2p35;
                    g_stat_m1r_post_c2p81 = c2p81;
                    g_stat_memsize_mb     = mem_mb;
                    g_stat_psp_c2p35      = c2p35;
                    g_stat_psp_c2p81      = c2p81;
                    n24_log("Navi24Peer: post-Mode1Reset (%u ms) mem=%uMB c2p35=0x%08x c2p81=0x%08x",
                            waited_ms, mem_mb, c2p35, c2p81);
                    if (mem_mb >= 256u && mem_mb <= 16384u &&
                        c2p35 != 0xFFFFFFFFu && (c2p35 & 0x80000000u) != 0u && c2p81 == 0u) {
                        g_stat_m1r_done = 1;
                        hw_clean = true;
                    } else {
                        snprintf(g_abort_reason, sizeof(g_abort_reason),
                                 "m1r_failed_35_%x_81_%x", c2p35, c2p81);
                    }
                } else {
                    snprintf(g_abort_reason, sizeof(g_abort_reason), "m1r_bar5_small");
                }
                m2->release();
            } else {
                snprintf(g_abort_reason, sizeof(g_abort_reason), "m1r_bar5_map_failed");
            }
        }

        if (!hw_clean) {
            n24_log("Navi24Peer: preflight ABORT (%s) -> failing closed without loading HWServices/Accelerator",
                    g_abort_reason);
            quiescePci();
            publishTelemetry();
            registerService();
            return true;
        }
    }

    /* Do NOT spoof device-id to 0x73ff: Apple's AMDRadeonX6000Framebuffer
     * (AMDRadeonNavi23Controller) matches 0x73ff1002 and will try to take over
     * the display on this headless/MUXless dGPU. Keep real 0x743f and match via
     * our explicit Navi24GPU personalities instead. */
    if (auto *atyName = OSString::withCString("ATY,Henbury")) {
        provider->setProperty("@0,name", atyName);
        atyName->release();
        setProperty("N24_AtyName", "ATY,Henbury");
        n24_log("Navi24Peer: set @0,name=ATY,Henbury on %s (routes HWServices -> Load6810)",
                provider->getName());
    }

    provider->setProperty("model", "AMD Radeon RX 6500M");
    provider->setProperty("ATY,FamilyName", "Radeon");
    provider->setProperty("ATY,DeviceName", "RX 6500M");
    if (n24_vbios_file_len >= 512 && n24_vbios_file[0] == 0x55 && n24_vbios_file[1] == 0xAA) {
        if (OSData *vb = OSData::withBytes(n24_vbios_file, n24_vbios_file_len)) {
            provider->setProperty("ATY,bin_image", vb);
            vb->release();
            g_stat_vbios_len = n24_vbios_file_len;
            n24_log("Navi24Peer: injected ATY,bin_image (%u bytes) on %s",
                    n24_vbios_file_len, provider->getName());
        }
    }
    provider->setProperty("N24Load", kOSBooleanTrue);
    provider->setProperty("LoadHWServices", kOSBooleanTrue);

    publishTelemetry();
    registerService();
    provider->registerService();

    /* Arm HWLibs gate: wait until all 9 hooks on AMDRadeonX6810HWLibs are
     * installed before publishing LoadAccelerator (fail-closed at 15 s). */
    if (hwlibsGateCall) {
        uint64_t deadline = 0;
        clock_interval_to_deadline(25u, kMillisecondScale, &deadline);
        thread_call_enter_delayed(hwlibsGateCall, deadline);
    }
    return true;
}

void Navi24Peer::stop(IOService *provider) {
    if (g_peer == this) {
        g_peer = nullptr;
    }
    if (hwlibsGateCall) thread_call_cancel(hwlibsGateCall);
    if (postRegisterCall) thread_call_cancel(postRegisterCall);
    if (diagSnapCall) thread_call_cancel(diagSnapCall);
    if (schedTickCall) {
        __atomic_store_n(&g_stat_sched_stopped, 1u, __ATOMIC_RELEASE);
        thread_call_cancel(schedTickCall);
        for (int w = 0; w < 100 && __atomic_load_n(&g_sched_in_flight, __ATOMIC_ACQUIRE) != 0u; w++) {
            IOSleep(1);
        }
    }
    g_n24_accel = nullptr;
    OSSafeReleaseNULL(accelerator);
    pciDev = nullptr;
    IOService::stop(provider);
}

void Navi24Peer::free() {
    if (g_peer == this) {
        g_peer = nullptr;
    }
    if (hwlibsGateCall) {
        thread_call_cancel(hwlibsGateCall);
        thread_call_free(hwlibsGateCall);
        hwlibsGateCall = nullptr;
    }
    if (postRegisterCall) {
        thread_call_cancel(postRegisterCall);
        thread_call_free(postRegisterCall);
        postRegisterCall = nullptr;
    }
    if (diagSnapCall) {
        thread_call_cancel(diagSnapCall);
        thread_call_free(diagSnapCall);
        diagSnapCall = nullptr;
    }
    if (schedTickCall) {
        g_stat_sched_stopped = 1;
        thread_call_cancel(schedTickCall);
        thread_call_free(schedTickCall);
        schedTickCall = nullptr;
    }
    OSSafeReleaseNULL(symSpecialAMDKey);
    OSSafeReleaseNULL(accelerator);
    IOService::free();
}

static const char *kextPathX6810 =
    "/System/Library/Extensions/AMDRadeonX6000HWServices.kext/Contents/PlugIns/"
    "AMDRadeonX6810HWLibs.kext/Contents/MacOS/AMDRadeonX6810HWLibs";
static const char *kextPathX6000 =
    "/System/Library/Extensions/AMDRadeonX6000.kext/Contents/MacOS/AMDRadeonX6000";
static const char *kextPathAccelFam =
    "/System/Library/Extensions/IOAcceleratorFamily2.kext/Contents/MacOS/IOAcceleratorFamily2";

static KernelPatcher::KextInfo kextList[] = {
    { "com.apple.kext.AMDRadeonX6810HWLibs", &kextPathX6810, 1, {true}, {},
      KernelPatcher::KextInfo::Unloaded },
    { "com.apple.kext.AMDRadeonX6000", &kextPathX6000, 1, {true}, {},
      KernelPatcher::KextInfo::Unloaded },
    { "com.apple.iokit.IOAcceleratorFamily2", &kextPathAccelFam, 1, {true}, {},
      KernelPatcher::KextInfo::Unloaded },
};

typedef bool  (*n23_powerup_t)(void *hw);
typedef void *(*rt_get_hw_channel_t)(void *hw, uint32_t ch_type, uint32_t prio, uint32_t idx);
static n23_powerup_t       orig_n23_powerup       = nullptr;
static rt_get_hw_channel_t orig_rt_get_hw_channel = nullptr;

static inline bool n24_is_navi23_hw(const void *hw) {
    if (reinterpret_cast<uintptr_t>(hw) < 0xffffff8000000000ULL) return false;
    auto *o = reinterpret_cast<const OSObject *>(hw);
    const OSMetaClass *mc = o->getMetaClass();
    if (!mc) return false;
    const char *cn = mc->getClassName();
    return cn && strstr(cn, "Navi23") != nullptr;
}

/* Navi 24 (RX 6500M / Beige Goby) has ONLY 1 SDMA engine (SDMA0), whereas Apple's
 * AMDNavi23Hardware::allocateHWEngines allocates 2 (hw+0x3b8 = SDMA0, hw+0x3c0 = SDMA1).
 * Zero SDMA1's queue count (+0x48) before powerUp so AMDGFX10SDMAEngine::start()
 * returns true cleanly without requesting nonexistent SDMA instance 1 from TTL. */
static bool hooked_n23_powerUp(void *hw) {
    if (hw && reinterpret_cast<uintptr_t>(hw) >= 0xffffff8000000000ULL) {
        g_n24_hw = hw;
        void *sdma1 = *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(hw) + 0x3c0);
        if (reinterpret_cast<uintptr_t>(sdma1) >= 0xffffff8000000000ULL) {
            auto *qcnt = reinterpret_cast<volatile uint32_t *>(reinterpret_cast<uintptr_t>(sdma1) + 0x48);
            if (*qcnt != 0u) {
                n24_log("AMDNavi23Hardware::powerUp: pruning nonexistent SDMA1 queues (%u -> 0) for Navi 24", *qcnt);
                *qcnt = 0u;
                g_stat_sdma1_zeroed++;
            }
        }
    }
    bool ret = orig_n23_powerup ? orig_n23_powerup(hw) : false;
    g_stat_n23_powerup_ret = ret ? 1u : 0u;
    n24_log("AMDNavi23Hardware::powerUp(hw=%p) -> %d (sdma1_zeroed=%u)",
            hw, ret ? 1 : 0, g_stat_sdma1_zeroed);
    n24_publish_telemetry();
    return ret;
}

/* Route all AMDRTHardware::getHWChannel(type=2 SDMA) calls on Navi 23/24 to SDMA0
 * (engine 1): Apple's prio=0 (VMPT) hardcodes idx=1 -> engine 2 (SDMA1) and selects
 * ring via capabilities+0x8f & 1 (PAGE ring when set). Passing prio=1, idx=0 keeps
 * engine=1 (SDMA0) while preserving Apple's native VMPT ring selection. */
static void *hooked_rt_getHWChannel(void *hw, uint32_t ch_type, uint32_t prio, uint32_t idx) {
    if (ch_type == 2u && n24_is_navi23_hw(hw)) {
        if (prio == 0u) {
            g_stat_sdma_remaps++;
            void *ch = orig_rt_get_hw_channel ? orig_rt_get_hw_channel(hw, 2u, 1u, 0u) : nullptr;
            constexpr uintptr_t kFloor = 0xffffff8000000000ULL;
            void *sdma0 = *reinterpret_cast<void * const *>(reinterpret_cast<const uint8_t *>(hw) + 0x3b8);
            if (reinterpret_cast<uintptr_t>(sdma0) >= kFloor && ch) {
                auto *sb = reinterpret_cast<const uint8_t *>(sdma0);
                void *c0 = *reinterpret_cast<void * const *>(sb + 0xc0);
                void *c1 = *reinterpret_cast<void * const *>(sb + 0xc8);
                g_diag_vmpt_ring_idx = (ch == c0) ? 0u : ((ch == c1) ? 1u : 0xFFu);
            }
            return ch;
        }
        if (idx != 0u) {
            g_stat_sdma_remaps++;
            idx = 0u;
        }
    }
    return orig_rt_get_hw_channel ? orig_rt_get_hw_channel(hw, ch_type, prio, idx) : nullptr;
}

/* Original function pointers */
typedef int      (*ttl_svc_init_t)(void *self, void *input);
typedef int      (*ttl_hw_init_t)(void *ctx);
typedef int      (*smu_internal_sw_exit_t)(void *ctx);
typedef int      (*smu_check_fw_ver_t)(void *ctx);
typedef int      (*gc_set_fw_entry_info_t)(void *gc_buf, uint64_t ver_q0, uint64_t ver_q1, void *out_buf);
typedef int      (*sdma_init_pfn_t)(void *ctx, uint32_t major, uint32_t minor, uint32_t rev);
typedef uint32_t (*smu_get_hw_version_t)(uint64_t ver, uint64_t rev);
typedef int      (*psp_asic_type_init_t)(void *psp_ctx, void *info);
typedef int      (*psp_bl_load_t)(void *psp_ctx);
typedef uint8_t  (*ipi_set_fw_entry_t)(void *instance, void *fw_entry);
typedef uint8_t  (*ipi_exec_swip_t)(void *instance, uint32_t client_id, uint32_t event_id, void *ctx);

static ttl_svc_init_t         orig_ttl_svc_init         = nullptr;
static ipi_exec_swip_t        orig_ipi_exec_swip        = nullptr;
static ttl_hw_init_t          orig_ttl_hw_init          = nullptr;
static smu_internal_sw_exit_t orig_smu_internal_sw_exit = nullptr;
static smu_check_fw_ver_t     orig_smu_check_fw_ver     = nullptr;
typedef int      (*smu_ctx_fn_t)(void *ctx);
typedef int      (*smu_write_tbl_t)(void *ctx, uint32_t table_id);
static smu_ctx_fn_t           orig_smu_core_init_tables = nullptr;
static smu_ctx_fn_t           orig_smu_append_vbios_pp  = nullptr;
static smu_write_tbl_t        orig_smu_write_smc_table  = nullptr;
static gc_set_fw_entry_info_t orig_gc_set_fw_entry_info = nullptr;
static sdma_init_pfn_t        orig_sdma_init_pfn        = nullptr;
static smu_get_hw_version_t   orig_smu_get_hw_version   = nullptr;
static psp_asic_type_init_t   orig_psp_asic_type_init   = nullptr;
typedef int      (*psp_ring_create_t)(void *psp_ctx, uint32_t ring_type);
static psp_bl_load_t          orig_psp_load_kdb         = nullptr;
static psp_bl_load_t          orig_psp_load_sysdrv      = nullptr;
static psp_bl_load_t          orig_psp_load_sos         = nullptr;
static psp_bl_load_t          orig_psp_load_spl         = nullptr;
static psp_ring_create_t      orig_psp_ring_create      = nullptr;
typedef int      (*psp_np_fw_svc_t)(void *psp_ctx, void *fw_info);
static psp_bl_load_t          orig_psp_tmr_load         = nullptr;
static psp_bl_load_t          orig_psp_asd_load         = nullptr;
static psp_bl_load_t          orig_psp_dtm_load         = nullptr;
typedef void     (*psp_log_fn_t)(void *psp_ctx, uint32_t a, uint32_t b, uint32_t c, const char *msg);
static psp_np_fw_svc_t        orig_psp_np_fw_svc        = nullptr;
static psp_log_fn_t           orig_psp_runtime_log      = nullptr;
static psp_log_fn_t           orig_psp_cos_log          = nullptr;
static ipi_set_fw_entry_t     orig_ipi_set_fw_entry     = nullptr;

/* 1. Map GC 10.3.5 (Navi 24) -> 10.3.4 (Navi 23) for firmware table registration. */
static int hooked_gc_set_fw_entry_info(void *gc_buf, uint64_t ver_q0, uint64_t ver_q1, void *out_buf) {
    g_stat_gc_calls++;
    uint32_t major = static_cast<uint32_t>(ver_q0 & 0xFFFFFFFFULL);
    uint32_t minor = static_cast<uint32_t>(ver_q0 >> 32);
    uint32_t rev   = static_cast<uint32_t>(ver_q1 & 0xFFFFFFFFULL);
    if (major == 10u && minor == 3u && rev == 5u) {
        g_stat_gc_mapped++;
        n24_log("_gc_set_fw_entry_info: mapping GC 10.3.5 -> 10.3.4");
        ver_q1 = (ver_q1 & ~0xFFFFFFFFULL) | 4ULL;
    }
    int ret = orig_gc_set_fw_entry_info ? orig_gc_set_fw_entry_info(gc_buf, ver_q0, ver_q1, out_buf) : 2;
    n24_dbg("_gc_set_fw_entry_info(GC %u.%u.%u) -> %d", major, minor, rev, ret);
    n24_publish_telemetry();
    return ret;
}

/* 2. Map SDMA 5.2.5 (Navi 24) -> 5.2.4 (Navi 23) so _sdma_5_2_4_get_fw_constants binds. */
static int hooked_sdma_init_pfn(void *ctx, uint32_t major, uint32_t minor, uint32_t rev) {
    g_stat_sdma_calls++;
    uint32_t eff_rev = rev;
    if (major == 5u && minor == 2u && rev == 5u) {
        g_stat_sdma_mapped++;
        n24_log("_sdma_init_function_pointer_list: mapping SDMA 5.2.5 -> 5.2.4");
        eff_rev = 4u;
    }
    int ret = orig_sdma_init_pfn ? orig_sdma_init_pfn(ctx, major, minor, eff_rev) : 2;
    n24_dbg("_sdma_init_function_pointer_list(%u.%u.%u) -> %d", major, minor, rev, ret);
    n24_publish_telemetry();
    return ret;
}

/* 3. Map SMU 11.0.13 (0xA) -> 11.0.12 (0x9) so _smu_11_0_12_get_ucode_consts binds. */
static uint32_t hooked_smu_get_hw_version(uint64_t ver, uint64_t rev) {
    g_stat_smu_ver_calls++;
    uint32_t hw = orig_smu_get_hw_version ? orig_smu_get_hw_version(ver, rev) : 0;
    if (hw == 0xAu) {
        g_stat_smu_ver_mapped++;
        n24_log("_smu_get_hw_version: mapping SMU 11.0.13 (0xA) -> 11.0.12 (0x9)");
        n24_publish_telemetry();
        return 0x9u;
    }
    n24_dbg("_smu_get_hw_version(ver=0x%llx rev=0x%llx) -> 0x%x", ver, rev, hw);
    return hw;
}

/* 4. Supply beige_goby_smc.bin payload to _smu_11_0_12_get_ucode_consts (wrapper-less route).
 * Verified in AMDRadeonX6810HWLibs @ 0x131f6efe: +0x0 = ptr, +0x8 = uint64_t size. */
struct N24SmuUcodeConsts {
    const uint8_t *ptr;
    uint64_t       size;
};

static int hooked_smu_11_0_12_ucode_consts(void * /*ctx*/, void *out) {
    if (!out) return 2;
    uint32_t off = 0, sz = 0, ver = 0;
    int rc = n24_fw_payload(bg_smc_file, bg_smc_file_len, &off, &sz, &ver);
    if (rc != N24_FW_OK) {
        n24_log("_smu_11_0_12_get_ucode_consts: beige_goby_smc.bin slice failed rc=%d", rc);
        return 2;
    }
    auto *dst = reinterpret_cast<N24SmuUcodeConsts *>(out);
    dst->ptr  = bg_smc_file + off;
    dst->size = sz;
    g_stat_smu_ucode_ok++;
    n24_log("_smu_11_0_12_get_ucode_consts: supplied beige_goby_smc ver=0x%08x size=0x%x ptr=%p",
            ver, sz, dst->ptr);
    n24_publish_telemetry();
    return 0;
}

/* 4b. Wrap _smu_11_0_7_check_fw_version (162B, 13B clean prologue): let real SMU
 * mailbox GetDriverIfVersion run, record its original return in N24_SmuIfVer,
 * and accept Navi 24's Driver-IF version (override 2 -> 0). */
static int hooked_smu_11_0_7_check_fw_version(void *ctx) {
    g_stat_smu_chk_calls++;
    int rc = orig_smu_check_fw_ver ? orig_smu_check_fw_ver(ctx) : 2;
    g_stat_smu_if_ver = static_cast<uint32_t>(rc);
    return 0;
}

/* 4c. Resize TABLE_PPTABLE DMA transfer size from Navi 23 PPTable_t (0x684 = 1668B)
 * to Navi 24 PPTable_beige_goby_t (0x760 = 1888B, +220B) when VBIOS powerplayinfo is 0xA82. */
static int hooked_smu_11_0_7_core_initialize_smc_tables(void *ctx) {
    int rc = orig_smu_core_init_tables ? orig_smu_core_init_tables(ctx) : 2;
    if (rc == 0 && ctx) {
        auto *table_ctx = *reinterpret_cast<uint8_t **>(reinterpret_cast<uint8_t *>(ctx) + 0x3d0);
        if (table_ctx) {
            uint32_t pp_sz = *reinterpret_cast<uint32_t *>(table_ctx + 0x8);
            uint64_t *tbl0_sz = reinterpret_cast<uint64_t *>(table_ctx + 0x78);
            g_stat_smu_pp_sz = pp_sz;
            if (pp_sz == 0xA82u && *tbl0_sz == 0x684ULL) {
                *tbl0_sz = 0x760ULL;
                g_stat_smu_tbl_sz_ok = 1;
            }
        }
    }
    return rc;
}

/* 4d. Shift driver_pptable base by +0xDC (+220B) around _smu_11_0_7_append_vbios_pptable
 * so Apple's 0x862..0x95A writes land on Navi 24 PPTable_beige_goby_t::I2cControllers
 * at 0x93E..0xA36 (verified exact against Linux smu11_driver_if_sienna_cichlid.h). */
static int hooked_smu_11_0_7_append_vbios_pptable(void *ctx) {
    g_stat_smu_tbl_calls++;
    uint8_t **pp_slot = nullptr;
    bool shifted = false;
    if (ctx) {
        auto *table_ctx = *reinterpret_cast<uint8_t **>(reinterpret_cast<uint8_t *>(ctx) + 0x3d0);
        if (table_ctx) {
            uint32_t pp_sz = *reinterpret_cast<uint32_t *>(table_ctx + 0x8);
            pp_slot = reinterpret_cast<uint8_t **>(table_ctx);
            if (*pp_slot && pp_sz == 0xA82u) {
                *pp_slot += 0xDC;
                shifted = true;
            }
        }
    }
    int rc = orig_smu_append_vbios_pp ? orig_smu_append_vbios_pp(ctx) : 2;
    if (shifted && pp_slot) {
        *pp_slot -= 0xDC;
        if (rc == 0) g_stat_smu_append_ok = 1;
    }
    return rc;
}

/* 4e. Observe _smu_11_0_7_write_smc_table calls and return codes during c8e1. */
static int hooked_smu_11_0_7_write_smc_table(void *ctx, uint32_t table_id) {
    g_stat_smu_wr_calls++;
    if (table_id < 32u) g_stat_smu_wr_mask |= (1u << table_id);
    int rc = orig_smu_write_smc_table ? orig_smu_write_smc_table(ctx, table_id) : 2;
    g_stat_smu_wr_ret = rc;
    if (table_id == 0u && rc == 0 && ctx) {
        g_n24_smu_ctx = ctx;
    }
    return rc;
}

static int hooked_smu_11_0_7_internal_hw_exit(void * /*ctx*/) {
    return 0;
}

/* 5. Pre-fill *(psp_ctx + 0xb48) with beige_goby_sos.bin bootloader slices (sysdrv / sos / spl)
 * while the patched `je -> jmp` skips Apple's built-in Navi 23 memcpy.
 */
static void prefill_psp_slice(void *psp_ctx, int slot_idx, int sub, const char *name,
                              bool check_flag2, volatile uint32_t *counter) {
    if (!psp_ctx || !g_psp_skip_patched[slot_idx]) return;
    auto *base = reinterpret_cast<const uint8_t *>(psp_ctx);
    if (check_flag2 && ((base[0x28] & 0x2u) != 0)) {
        n24_dbg("PSP %s skipped (flag2 set)", name);
        return;
    }
    void *dst_buf = *reinterpret_cast<void * const *>(base + 0xb48);
    if (!dst_buf) {
        n24_log("PSP %s: dst_buf at +0xb48 is null", name);
        return;
    }
    uint32_t off = 0, sz = 0;
    int rc = n24_fw_psp_sub(bg_sos_file, bg_sos_file_len, sub, &off, &sz);
    if (rc == N24_FW_OK && sz > 0 && sz <= 0x40000u) {
        memcpy(dst_buf, bg_sos_file + off, sz);
        (*counter)++;
        n24_log("PSP load %s -> beige_goby_sos sub=%d off=0x%x size=0x%x dst=%p",
                name, sub, off, sz, dst_buf);
        n24_publish_telemetry();
    } else {
        n24_log("PSP load %s slice failed rc=%d sz=0x%x", name, rc, sz);
    }
}

/* 5a. Map PSP 11.0.13 (asic_type 0xf) -> PSP 11.0.12 (0xe, Navi 23) so all 11_0
 * bootloader & TA loaders accept Navi 24 instead of failing hardware-revision checks. */
static int hooked_psp_asic_type_init(void *psp_ctx, void *info) {
    int ret = orig_psp_asic_type_init ? orig_psp_asic_type_init(psp_ctx, info) : 1;
    if (ret == 0 && psp_ctx) {
        auto *asic_slot = reinterpret_cast<uint32_t *>(reinterpret_cast<uint8_t *>(psp_ctx) + 0x7d94);
        if (*asic_slot == 0xfu) {
            *asic_slot = 0xeu;
            g_stat_psp_asic_mapped++;
            n24_log("_psp_asic_type_init: mapped PSP 11.0.13 (0xf) -> 11.0.12 (0xe)");
        }
    }
    return ret;
}

static int hooked_psp_load_kdb(void *psp_ctx) {
    prefill_psp_slice(psp_ctx, 3, N24_PSP_KDB, "kdb", true, &g_stat_psp_kdb);
    int ret = orig_psp_load_kdb ? orig_psp_load_kdb(psp_ctx) : 2;
    g_stat_psp_kdb_ret = ret;
    return ret;
}

static int hooked_psp_load_sysdrv(void *psp_ctx) {
    prefill_psp_slice(psp_ctx, 0, N24_PSP_SYSDRV, "sysdrv", true, &g_stat_psp_sysdrv);
    int ret = orig_psp_load_sysdrv ? orig_psp_load_sysdrv(psp_ctx) : 2;
    g_stat_psp_sysdrv_ret = ret;
    return ret;
}

static int hooked_psp_load_sos(void *psp_ctx) {
    prefill_psp_slice(psp_ctx, 1, N24_PSP_SOS, "sos", true, &g_stat_psp_sos);
    int ret = orig_psp_load_sos ? orig_psp_load_sos(psp_ctx) : 2;
    g_stat_psp_sos_ret = ret;
    return ret;
}

static int hooked_psp_load_spl(void *psp_ctx) {
    prefill_psp_slice(psp_ctx, 2, N24_PSP_SPL, "spl", false, &g_stat_psp_spl);
    int ret = orig_psp_load_spl ? orig_psp_load_spl(psp_ctx) : 2;
    g_stat_psp_spl_ret = ret;
    return ret;
}

static int hooked_psp_ring_create(void *psp_ctx, uint32_t ring_type) {
    int ret = orig_psp_ring_create ? orig_psp_ring_create(psp_ctx, ring_type) : 2;
    g_stat_psp_ring_ret = ret;
    return ret;
}

static int hooked_psp_tmr_load(void *psp_ctx) {
    int ret = orig_psp_tmr_load ? orig_psp_tmr_load(psp_ctx) : 2;
    g_stat_psp_tmr_ret = ret;
    return ret;
}

static int hooked_psp_asd_load(void *psp_ctx) {
    int ret = orig_psp_asd_load ? orig_psp_asd_load(psp_ctx) : 2;
    g_stat_psp_asd_ret = ret;
    return ret;
}

static int hooked_psp_dtm_load(void *psp_ctx) {
    int ret = orig_psp_dtm_load ? orig_psp_dtm_load(psp_ctx) : 2;
    g_stat_psp_dtm_ret = ret;
    return ret;
}

static int hooked_psp_np_fw_svc(void *psp_ctx, void *fw_info) {
    g_stat_psp_npfw_calls++;
    int ret = orig_psp_np_fw_svc ? orig_psp_np_fw_svc(psp_ctx, fw_info) : 2;
    if (ret != 0 || g_stat_psp_npfw_ret == -1) {
        g_stat_psp_npfw_ret = ret;
    }
    return ret;
}

static void copy_cstr_safe(char *dst, size_t cap, const char *src) {
    if (!src || !cap) return;
    size_t i = 0;
    while (i + 1 < cap && src[i] != '\0' && src[i] != '\n' && src[i] != '\r') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void hooked_psp_runtime_log(void *psp_ctx, uint32_t tag, uint32_t err, uint32_t phase, const char *msg) {
    if (msg) copy_cstr_safe(g_psp_last_step, sizeof(g_psp_last_step), msg);
    if (err != 0) g_stat_psp_err_code = err;
    if (orig_psp_runtime_log) orig_psp_runtime_log(psp_ctx, tag, err, phase, msg);
}

static void hooked_psp_cos_log(void *psp_ctx, uint32_t event_id, uint32_t err, uint32_t level, const char *msg) {
    if (msg) copy_cstr_safe(g_psp_last_err, sizeof(g_psp_last_err), msg);
    if (err != 0) g_stat_psp_err_code = err;
    if (orig_psp_cos_log) orig_psp_cos_log(psp_ctx, event_id, err, level, msg);
}

/* 6. Swap GC / RLC / SDMA / TOC firmware blobs in _IpiSetFwEntry with beige_goby_*.bin. */
static uint8_t hooked_IpiSetFwEntry(void *instance, void *fw_entry) {
    if (fw_entry) {
        auto *d = reinterpret_cast<uint32_t *>(fw_entry);
        /* Navi 24 (Beige Goby) is a 1-SE GPU (SE0 only); skip Navi 23's SE1/SE2/SE3
         * Tap Delays (CGS IDs 33/34/35 -> PSP FW types 32/33/34) so PSP does not fail. */
        if (d[0] == 33u || d[0] == 34u || d[0] == 35u) {
            n24_log("_IpiSetFwEntry: skipping SE%u Tap Delays id=%u (1-SE Navi 24)", d[0] - 32u, d[0]);
            return 1;
        }
        const uint8_t *file = nullptr;
        uint32_t file_len = 0;
        int rlc_sub = -1;
        int psp_sub = -1;

        switch (d[0]) {
            case 0:  file = bg_smc_file;  file_len = bg_smc_file_len;  break;
            case 1:  file = bg_ce_file;   file_len = bg_ce_file_len;   break;
            case 2:  file = bg_pfp_file;  file_len = bg_pfp_file_len;  break;
            case 3:  file = bg_me_file;   file_len = bg_me_file_len;   break;
            case 6:  file = bg_mec_file;  file_len = bg_mec_file_len;  break;
            case 9:  file = bg_rlc_file;  file_len = bg_rlc_file_len;  break;
            case 14: file = bg_sdma_file; file_len = bg_sdma_file_len; break;
            case 26: file = bg_rlc_file;  file_len = bg_rlc_file_len;  rlc_sub = N24_RLC_SRLIST_CNTL; break;
            case 27: file = bg_rlc_file;  file_len = bg_rlc_file_len;  rlc_sub = N24_RLC_SRLIST_GPM;  break;
            case 28: file = bg_rlc_file;  file_len = bg_rlc_file_len;  rlc_sub = N24_RLC_SRLIST_SRM;  break;
            case 29: file = bg_rlc_file;  file_len = bg_rlc_file_len;  rlc_sub = N24_RLC_LX6_IRAM;           break;
            case 30: file = bg_rlc_file;  file_len = bg_rlc_file_len;  rlc_sub = N24_RLC_LX6_DRAM;           break;
            case 31: file = bg_rlc_file;  file_len = bg_rlc_file_len;  rlc_sub = N24_RLC_GLOBAL_TAP_DELAYS;  break;
            case 32: file = bg_rlc_file;  file_len = bg_rlc_file_len;  rlc_sub = N24_RLC_SE0_TAP_DELAYS;     break;
            case 36: file = bg_sos_file;  file_len = bg_sos_file_len;  psp_sub = N24_PSP_TOC;                break;
            default: break;
        }

        if (file) {
            uint32_t off = 0, sz = 0;
            int rc;
            if (rlc_sub >= 0) {
                rc = n24_fw_rlc_sub(file, file_len, rlc_sub, &off, &sz);
            } else if (psp_sub >= 0) {
                rc = n24_fw_psp_sub(file, file_len, psp_sub, &off, &sz);
            } else {
                rc = n24_fw_payload(file, file_len, &off, &sz, nullptr);
            }
            if (rc == N24_FW_OK) {
                const uint8_t *img = file + off;
                uint64_t addr = reinterpret_cast<uintptr_t>(img);
                d[2] = static_cast<uint32_t>(addr & 0xFFFFFFFFULL);
                d[3] = static_cast<uint32_t>(addr >> 32);
                d[4] = sz;
                g_stat_ipi_swaps++;
                n24_log("_IpiSetFwEntry swap id=%u -> ptr=%p off=0x%x size=0x%x",
                        d[0], img, off, sz);
                n24_publish_telemetry();
            } else {
                n24_log("_IpiSetFwEntry swap id=%u REFUSED rc=%d", d[0], rc);
            }
        } else {
            if (d[0] < 64u) g_stat_ipi_pass_mask |= (1ULL << d[0]);
            n24_dbg("_IpiSetFwEntry passthrough id=%u size=0x%x", d[0], d[4]);
        }
    }
    return orig_ipi_set_fw_entry ? orig_ipi_set_fw_entry(instance, fw_entry) : 0;
}

/* 7a. Inject headless FbIcmCbInfo at AmdTtlServices+0x578 when no framebuffer
 * pre-registered it, and observe AmdTtlServices::initialize(_TtlLibraryInitializationInput*). */
struct N24IcmCbInfo {
    void *icmHandle;
    int (*pIcmRegisterInterrupt)(void *handle, void *in, void **out);
    int (*pIcmUnregisterInterrupt)(void *handle, void *in);
};

static int n24_icm_register_interrupt(void * /*handle*/, void * /*in*/, void **out) {
    uint32_t seq = ++g_stat_icm_reg_calls;
    if (out) {
        *out = reinterpret_cast<void *>(static_cast<uintptr_t>(0x4E323400ULL + seq));
    }
    n24_dbg("ICM register_interrupt #%u -> ok", seq);
    return 0;
}

static int n24_icm_unregister_interrupt(void * /*handle*/, void * /*in*/) {
    g_stat_icm_unreg_calls++;
    return 0;
}

static N24IcmCbInfo g_n24_icm_cb = {
    &g_n24_icm_cb,
    n24_icm_register_interrupt,
    n24_icm_unregister_interrupt
};

static int hooked_ttl_svc_init(void *self, void *input) {
    g_stat_ttlsvc_calls++;
    if (self) {
        auto *sb = reinterpret_cast<uint8_t *>(self);
        g_stat_mmr_nonnull   = (*reinterpret_cast<void **>(sb + 0x1a0) != nullptr) ? 1u : 0u;
        g_stat_visfb_nonnull = (*reinterpret_cast<void **>(sb + 0x4e0) != nullptr) ? 1u : 0u;
        g_stat_devtype       = *reinterpret_cast<uint32_t *>(sb + 0x968);
        void *in_icm = input ? *reinterpret_cast<void **>(reinterpret_cast<uint8_t *>(input) + 0x10) : nullptr;
        void **slot  = reinterpret_cast<void **>(sb + 0x578);
        if (*slot == nullptr && in_icm == nullptr) {
            *slot = &g_n24_icm_cb;
            g_stat_icm_injected = 1;
            n24_log("AmdTtlServices::initialize: injected headless ICM callbacks at +0x578 (mmr=%u visfb=%u devtype=%u)",
                    g_stat_mmr_nonnull, g_stat_visfb_nonnull, g_stat_devtype);
        }
    }
    n24_publish_telemetry();
    int ret = orig_ttl_svc_init ? orig_ttl_svc_init(self, input) : static_cast<int>(0xe00002bc);
    g_stat_ttlsvc_ret = static_cast<uint32_t>(ret);
    n24_log("AmdTtlServices::initialize(self=%p, in=%p) -> 0x%08x", self, input, g_stat_ttlsvc_ret);
    if (ret != 0 && g_peer) {
        g_peer->quiescePci();
    }
    n24_publish_telemetry();
    return ret;
}

/* 6b. Observe _IpiExecuteSwipEntryPoint lock-free / allocation-free to trace
 * exact SWIP client/event pass & fail without touching IORegistry inside HWLibs. */
static uint8_t hooked_ipi_exec_swip(void *instance, uint32_t client_id, uint32_t event_id, void *ctx) {
    uint32_t idx = __atomic_fetch_add(&g_swip_ring_n, 1u, __ATOMIC_RELAXED);
    g_stat_swip_calls = idx + 1u;
    uint8_t ret = orig_ipi_exec_swip ? orig_ipi_exec_swip(instance, client_id, event_id, ctx) : 0;
    if (ret == 0 && g_stat_fail_client == 0xFFFFFFFFu) {
        g_stat_fail_client = client_id;
        g_stat_fail_event  = event_id;
    }
    if (idx < 64u) {
        g_swip_ring[idx] = static_cast<uint16_t>(((client_id & 0x7Fu) << 8) | ((event_id & 0x7Fu) << 1) | (ret & 1u));
    }
    return ret;
}

static void format_swip_trace() {
    uint32_t n = g_swip_ring_n;
    if (n > 64u) n = 64u;
    size_t pos = 0;
    g_swip_trace[0] = '\0';
    for (uint32_t i = 0; i < n && pos + 16 < sizeof(g_swip_trace); i++) {
        uint16_t v = g_swip_ring[i];
        uint32_t c = (v >> 8) & 0x7Fu;
        uint32_t e = (v >> 1) & 0x7Fu;
        uint32_t r = v & 1u;
        int w = snprintf(g_swip_trace + pos, sizeof(g_swip_trace) - pos,
                         "%sc%ue%u=%u", pos ? " " : "", c, e, r);
        if (w > 0) pos += static_cast<size_t>(w);
    }
}

/* 6b. Prevent kernel panic in _smu_internal_sw_exit (+0x32) during _ttl_uninitialize:
 * ctx+0x390 and ctx+0x3b0 are passed unconditionally to _sdma_cos_release_mem_handle ->
 * AmdTtlServices::cosReleaseMemoryHandle without a valid-handle check. */
static int hooked_smu_internal_sw_exit(void *ctx) {
    uint32_t n = ++g_stat_smu_exit_calls;
    if (n > 1u) return 0; /* guard against double sw_exit from hw_init fail + ttl_uninit */
    if (ctx) {
        *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(ctx) + 0x390) = nullptr;
        *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(ctx) + 0x3b0) = nullptr;
    }
    return orig_smu_internal_sw_exit ? orig_smu_internal_sw_exit(ctx) : 0;
}

/* 7. Dry-run / no-hw gate on _ttl_hw_init. */
static int hooked_ttl_hw_init(void *ctx) {
    g_stat_ttl_calls++;
    if (g_dry_run || g_no_hw) {
        g_stat_ttl_last_ret = 2;
        n24_log("_ttl_hw_init: %s active -> aborting cleanly before hardware writes",
                g_no_hw ? "-navi24nohw" : "-navi24dry");
        n24_publish_telemetry();
        return 2;
    }
    n24_log("_ttl_hw_init: ENTER (ctx=%p)", ctx);
    int ret = orig_ttl_hw_init ? orig_ttl_hw_init(ctx) : 0;
    g_stat_ttl_last_ret = ret;
    format_swip_trace();
    n24_log("_ttl_hw_init: EXIT real_ret=%d swip=%u fail=c%ue%u trace=%s",
            ret, g_stat_swip_calls, g_stat_fail_client, g_stat_fail_event, g_swip_trace);
    n24_publish_telemetry();
    return ret;
}

static void patchPspSkipJe(KernelPatcher &patcher, size_t id,
                           int slot_idx, const char *sym, size_t je_off, uint8_t expected_disp) {
    mach_vm_address_t fn = patcher.solveSymbol(id, sym);
    if (!fn) {
        n24_log("PSP skip patch: failed to solve %s", sym);
        patcher.clearError();
        return;
    }
    const uint8_t *p = reinterpret_cast<const uint8_t *>(fn + je_off - 2);
    if (p[0] == 0x85u && p[1] == 0xc0u && p[2] == 0x74u && p[3] == expected_disp) {
        const uint8_t jmp_op = 0xebu;
        if (patcher.routeBlock(fn + je_off, &jmp_op, 1, false, true) == 0) {
            g_psp_skip_patched[slot_idx] = true;
            g_stat_psp_skip_ok++;
            n24_log("PSP skip patch: %s +0x%zx (74 %02x -> eb %02x) OK",
                    sym, je_off, expected_disp, expected_disp);
        } else {
            n24_log("PSP skip patch: routeBlock failed on %s", sym);
            patcher.clearError();
        }
    } else {
        n24_log("PSP skip patch: %s +0x%zx mismatch (%02x %02x %02x %02x), skipped",
                sym, je_off, p[0], p[1], p[2], p[3]);
    }
}

static void onKextLoad(void * /*user*/, KernelPatcher &patcher, size_t id,
                       mach_vm_address_t address, size_t size) {
    if (kextList[1].loadIndex == id) {
        g_stat_x6000_loaded = 1;
        KernelPatcher::RouteRequest x6k[] = {
            { "__ZN32AMDRadeonX6000_AMDNavi23Hardware7powerUpEv",
              hooked_n23_powerUp, orig_n23_powerup },
            { "__ZN28AMDRadeonX6000_AMDRTHardware12getHWChannelE18_eAMD_CHANNEL_TYPE11SS_PRIORITYj",
              hooked_rt_getHWChannel, orig_rt_get_hw_channel },
        };
        if (patcher.routeMultiple(id, x6k, arrsize(x6k), address, size)) {
            n24_log("AMDRadeonX6000: routed AMDNavi23Hardware::powerUp + AMDRTHardware::getHWChannel (Navi 24 single-SDMA)");
        } else {
            n24_log("WARNING: failed to route Navi23 X6000 hooks");
            patcher.clearError();
        }
        auto ct = patcher.solveSymbol(id, "__ZN29AMDRadeonX6000_AMDSWScheduler15checkTimestampsEv", address, size);
        if (ct) {
            g_n24_checkTimestamps = reinterpret_cast<void (*)(void *)>(ct);
            g_stat_sched_solved = 1;
            n24_log("AMDRadeonX6000: solved AMDSWScheduler::checkTimestamps at %p", reinterpret_cast<void *>(ct));
        } else {
            patcher.clearError();
            n24_log("WARNING: failed to solve AMDSWScheduler::checkTimestamps");
        }
        auto sr = patcher.solveSymbol(id, "__ZN29AMDRadeonX6000_AMDSWScheduler5resetEv", address, size);
        if (sr) {
            g_n24_schedReset = reinterpret_cast<void (*)(void *)>(sr);
            n24_log("AMDRadeonX6000: solved AMDSWScheduler::reset at %p", reinterpret_cast<void *>(sr));
        } else {
            patcher.clearError();
        }
        n24_publish_telemetry();
        return;
    }
    if (kextList[2].loadIndex == id) {
        g_stat_accelfam_loaded = 1;
        auto ea = patcher.solveSymbol(id, "__ZN22IOGraphicsAccelerator217enableAcceleratorEv", address, size);
        if (ea) {
            g_n24_enableAccelerator = reinterpret_cast<void (*)(void *)>(ea);
            g_stat_ea_solved = 1;
            n24_log("IOAcceleratorFamily2: solved enableAccelerator at %p", reinterpret_cast<void *>(ea));
        } else {
            patcher.clearError();
            n24_log("WARNING: failed to solve IOGraphicsAccelerator2::enableAccelerator");
        }
        static void (*const da_hook)(void *) = [](void *accel) {
            if (accel && accel == g_n24_accel && !checkKernelArgument("-navi24noea")) {
                g_stat_da_blocked++;
                n24_log("IOGraphicsAccelerator2::disableAccelerator(%p) BLOCKED for headless RX 6500M (count=%u)",
                        accel, g_stat_da_blocked);
                return;
            }
            if (orig_disableAccelerator) orig_disableAccelerator(accel);
        };
        KernelPatcher::RouteRequest af[] = {
            { "__ZN22IOGraphicsAccelerator218disableAcceleratorEv",
              da_hook,
              orig_disableAccelerator },
        };
        if (patcher.routeMultiple(id, af, arrsize(af), address, size)) {
            g_stat_da_hook_ok = 1;
            n24_log("IOAcceleratorFamily2: routed disableAccelerator (guard headless RX 6500M fEnabled)");
        } else {
            patcher.clearError();
            n24_log("WARNING: failed to route IOGraphicsAccelerator2::disableAccelerator");
        }
        n24_publish_telemetry();
        return;
    }
    if (kextList[0].loadIndex != id) return;
    g_stat_x6810_loaded = 1;
    n24_log("AMDRadeonX6810HWLibs loaded at %p (size=0x%zx, dry_run=%d)",
            reinterpret_cast<void *>(address), size, g_dry_run ? 1 : 0);

    KernelPatcher::RouteRequest reqs[] = {
        { "_gc_set_fw_entry_info",             hooked_gc_set_fw_entry_info,     orig_gc_set_fw_entry_info },
        { "_sdma_init_function_pointer_list",  hooked_sdma_init_pfn,            orig_sdma_init_pfn        },
        { "_smu_get_hw_version",               hooked_smu_get_hw_version,       orig_smu_get_hw_version   },
        { "_smu_11_0_12_get_ucode_consts",     hooked_smu_11_0_12_ucode_consts                            },
        { "_smu_11_0_7_check_fw_version",      hooked_smu_11_0_7_check_fw_version, orig_smu_check_fw_ver  },
        { "_smu_11_0_7_core_initialize_smc_tables",
                                               hooked_smu_11_0_7_core_initialize_smc_tables,
                                               orig_smu_core_init_tables                                  },
        { "_smu_11_0_7_append_vbios_pptable",  hooked_smu_11_0_7_append_vbios_pptable,
                                               orig_smu_append_vbios_pp                                   },
        { "_smu_11_0_7_write_smc_table",       hooked_smu_11_0_7_write_smc_table,
                                               orig_smu_write_smc_table                                   },
        { "_smu_11_0_7_internal_hw_exit",      hooked_smu_11_0_7_internal_hw_exit                         },
        { "_psp_asic_type_init",               hooked_psp_asic_type_init,       orig_psp_asic_type_init   },
        { "_psp_bootloader_load_11_0",         hooked_psp_load_kdb,             orig_psp_load_kdb         },
        { "_psp_bootloader_load_sysdrv_11_0",  hooked_psp_load_sysdrv,          orig_psp_load_sysdrv      },
        { "_psp_bootloader_load_sos_11_0",     hooked_psp_load_sos,             orig_psp_load_sos         },
        { "_psp_bootloader_load_spl_11_0",     hooked_psp_load_spl,             orig_psp_load_spl         },
        { "_psp_ring_create",                  hooked_psp_ring_create,          orig_psp_ring_create      },
        { "_psp_tmr_load",                     hooked_psp_tmr_load,             orig_psp_tmr_load         },
        { "_psp_asd_load",                     hooked_psp_asd_load,             orig_psp_asd_load         },
        { "_psp_dtm_load",                     hooked_psp_dtm_load,             orig_psp_dtm_load         },
        { "_psp_np_fw_load_service",           hooked_psp_np_fw_svc,            orig_psp_np_fw_svc        },
        { "_psp_runtime_log",                  hooked_psp_runtime_log,          orig_psp_runtime_log      },
        { "_psp_cos_log",                      hooked_psp_cos_log,              orig_psp_cos_log          },
        { "_IpiSetFwEntry",                    hooked_IpiSetFwEntry,            orig_ipi_set_fw_entry     },
        { "_IpiExecuteSwipEntryPoint",         hooked_ipi_exec_swip,            orig_ipi_exec_swip        },
        { "__ZN14AmdTtlServices10initializeEP30_TtlLibraryInitializationInput",
                                               hooked_ttl_svc_init,             orig_ttl_svc_init         },
        { "_smu_internal_sw_exit",             hooked_smu_internal_sw_exit,     orig_smu_internal_sw_exit },
        { "_ttl_hw_init",                      hooked_ttl_hw_init,              orig_ttl_hw_init          },
    };

    if (!patcher.routeMultiple(id, reqs, arrsize(reqs), 0, 0)) {
        n24_log("ERROR: routeMultiple failed on AMDRadeonX6810HWLibs");
        patcher.clearError();
        n24_publish_telemetry();
        return;
    }

    patchPspSkipJe(patcher, id, 0, "_psp_bootloader_load_sysdrv_11_0", 0x6e, 0x1a);
    patchPspSkipJe(patcher, id, 1, "_psp_bootloader_load_sos_11_0",    0xa8, 0x1a);
    patchPspSkipJe(patcher, id, 2, "_psp_bootloader_load_spl_11_0",    0x42, 0x3a);
    patchPspSkipJe(patcher, id, 3, "_psp_bootloader_load_11_0",        0xdc, 0x1a);

    /* Patch __ZL15deviceTypeTable in AMDRadeonX6810HWLibs: map 0x743f -> type 8 (Navi 23)
     * by replacing unused Navi 23 SKU 0x73e2, so AMDNavi23GraphicsAccelerator::createHWInterface
     * accepts real PCI ID 0x743f without spoofing device-id. */
    if (mach_vm_address_t tbl_addr = patcher.solveSymbol(id, "__ZL15deviceTypeTable")) {
        struct DevEntry { uint32_t did; uint32_t type; };
        auto *tbl = reinterpret_cast<volatile DevEntry *>(tbl_addr);
        for (size_t i = 0; i < 84; i++) {
            if (tbl[i].did == 0x743fu) {
                g_stat_devtable_ok = 1;
                break;
            }
            if (tbl[i].did == 0x73e2u && tbl[i].type == 8u) {
                if (MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) == KERN_SUCCESS) {
                    tbl[i].did = 0x743fu;
                    MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
                    if (tbl[i].did == 0x743fu) {
                        g_stat_devtable_ok = 1;
                        n24_log("Patched __ZL15deviceTypeTable[%zu]: 0x73e2 -> 0x743f (type 8) OK", i);
                    }
                }
                break;
            }
        }
    } else {
        n24_log("WARNING: failed to solve __ZL15deviceTypeTable");
        patcher.clearError();
    }

    /* Patch _DeviceCapabilityTbl in AMDRadeonX6810HWLibs: replace unused Navi 23 SKU
     * 0x73e3 (family=0x8f, eRev=0x3c) with 0x743f + wildcard ext_rev/pci_rev (0xdeadcafe)
     * so _DevIsSupportedDevice and _DevGetDeviceInfoEntry accept RX 6500M. */
    if (mach_vm_address_t cap_addr = patcher.solveSymbol(id, "_DeviceCapabilityTbl")) {
        struct CapEntry {
            uint64_t family;
            uint64_t eRev;
            uint64_t did;
            uint64_t extRev;
            uint64_t pciRev;
            uint64_t rest[5];
        };
        static_assert(sizeof(CapEntry) == 0x50, "CapEntry must be 0x50 bytes");
        auto *caps = reinterpret_cast<volatile CapEntry *>(cap_addr);
        for (size_t i = 0; i < 128; i++) {
            if (caps[i].family == 0) break;
            if (caps[i].did == 0x743fu) {
                g_stat_captable_ok = 1;
                break;
            }
            if (caps[i].family == 0x8fu && caps[i].eRev == 0x3cu && caps[i].did == 0x73e3u) {
                if (MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) == KERN_SUCCESS) {
                    caps[i].did    = 0x743fu;
                    caps[i].extRev = 0xdeadcafeu;
                    caps[i].pciRev = 0xdeadcafeu;
                    MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
                    if (caps[i].did == 0x743fu) {
                        g_stat_captable_ok = 1;
                        n24_log("Patched _DeviceCapabilityTbl[%zu]: 0x73e3 -> 0x743f (wildcard rev) OK", i);
                    }
                }
                break;
            }
        }
    } else {
        n24_log("WARNING: failed to solve _DeviceCapabilityTbl");
        patcher.clearError();
    }

    auto sfc = patcher.solveSymbol(id, "_smu_11_0_7_system_features_control");
    auto sms = patcher.solveSymbol(id, "_smu_11_0_7_send_message");
    if (sfc && sms) {
        g_n24_smu_sys_feat = reinterpret_cast<int (*)(void *, uint8_t *)>(sfc);
        g_n24_smu_send_msg = reinterpret_cast<int (*)(void *, uint32_t)>(sms);
        g_stat_smu_dpm_solved = 1;
        n24_log("AMDRadeonX6810HWLibs: solved SMU DPM symbols (sys_feat=%p send_msg=%p)",
                reinterpret_cast<void *>(sfc), reinterpret_cast<void *>(sms));
    } else {
        patcher.clearError();
        n24_log("WARNING: failed to solve SMU DPM symbols (sfc=%p sms=%p)",
                reinterpret_cast<void *>(sfc), reinterpret_cast<void *>(sms));
    }

    g_stat_hooks_ok = static_cast<uint32_t>(arrsize(reqs));
    n24_log("Successfully installed %zu Navi 24 hooks on AMDRadeonX6810HWLibs (devtable=%u captable=%u)",
            arrsize(reqs), g_stat_devtable_ok, g_stat_captable_ok);
    n24_publish_telemetry();
}

static void pluginStart() {
    g_dry_run = checkKernelArgument("-navi24dry");
    g_no_hw   = checkKernelArgument("-navi24nohw");
    g_debug   = checkKernelArgument("-navi24dbg");
    g_stat_plugin_init = 1;
    n24_log("v%s init (dry_run=%d, no_hw=%d, dbg=%d)",
            PLUGIN_VERSION, g_dry_run ? 1 : 0, g_no_hw ? 1 : 0, g_debug ? 1 : 0);

    lilu.onKextLoadForce(kextList, arrsize(kextList), onKextLoad, nullptr);
    n24_publish_telemetry();
}

static const char *bootargOff[]   = { "-navi24off" };
static const char *bootargDebug[] = { "-navi24dbg" };
static const char *bootargBeta[]  = { "-navi24beta" };

PluginConfiguration ADDPR(config) = {
    xStringify(PRODUCT_NAME),
    parseModuleVersion(xStringify(MODULE_VERSION)),
    LiluAPI::AllowNormal,
    bootargOff,
    arrsize(bootargOff),
    bootargDebug,
    arrsize(bootargDebug),
    bootargBeta,
    arrsize(bootargBeta),
    KernelVersion::Ventura,
    KernelVersion::Tahoe,
    pluginStart
};
