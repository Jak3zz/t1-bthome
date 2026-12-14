/* Re-implementation of the BDK's calibration_main() (libcal_bk7238.a,
 * bk7238_cal.o, closed source) so that individual steps can be timed and
 * skipped. Translated 1:1 from the disassembly of BDK 3.0.78; see
 * docs/decisions.md ("RF-kalibrointi").
 *
 * The library keeps its register shadows (BK7238_TRX_RAM, BK7238_RC_RAM,
 * gcali_context, ...) in file-local symbols. Their addresses are taken at run
 * time from calibration_main()'s literal pool, whose offsets are fixed by the
 * object file (the linker never rearranges a function's body). rf_cal_init()
 * sanity-checks every pointer and refuses to run if the library differs. */
#include "rf_cal.h"

#include <stdint.h>
#include <string.h>

#include "ts.h"

/* --- library functions (declared here: the public header lacks most) --- */
extern void calibration_main(void);
extern int bk7011_get_rfcali_mode(void);
extern uint32_t sctrl_ctrl(uint32_t cmd, void *param);
extern void rwnx_cal_load_trx_rcbekn_reg_val(void);
extern void bk7011_cal_ready(void);
extern void bk7011_cal_bias(void);
extern void bk7011_cal_dpll(void);
extern void sctrl_dpll_int_open(void);
extern void CAL_WR_TRXREGS(int reg);
extern void delay100us(int n);
extern void bk7011_tx_cal_en(void);
extern int bk7011_cal_tx_dc(int mode);
extern int get_ate_mode_state(void);
extern int bk7011_cal_tx_output_power(int mode, int target);
extern void bk7011_cal_tx_gain_imbalance(int mode, int gold);
extern void bk7011_cal_tx_phase_imbalance(int mode, int gold);
extern void bk7011_cal_rx_adc_dlym(void);
extern void bk7011_cal_tx_filter_corner(void);
extern void bk7011_get_txpwr_config_reg(void);
extern void bk7011_cal_auto_tx_power(void);
extern void bk7011_set_tx_after_cal(void);
extern void rwnx_tx_cal_save_cal_result(void);
extern void bk7011_rx_cal_en(void);
extern void bk7011_cal_rx_dc(void);
extern void bk7011_cal_pll(void);
extern void bk7011_load_calibration_cfg(void);
extern void bk7011_set_rx_after_cal(void);
extern void rwnx_cal_load_default_result(void);
extern void bk7011_cal_saradc_close(uint32_t h);
extern int32_t bias_shift;
extern uint8_t gi_dc_tx_pa_dgainPA30;

#define REG32(a) (*(volatile uint32_t *)(a))

static volatile uint32_t *TRX;   /* BK7238_TRX_RAM (shadow of 0x01050080...) */
static volatile uint32_t *RC;    /* BK7238_RC_RAM  (shadow of 0x01050000...) */
static const uint32_t *TRX_ROM;
static const uint32_t *RC_ROM;
static volatile uint32_t *CTX;   /* gcali_context */
static volatile uint32_t *RES;   /* gcali_result */
static volatile uint32_t *SADC;  /* cali_saradc_desc */

static uint32_t pool(uint32_t off) {
    uintptr_t base = (uintptr_t)&calibration_main & ~(uintptr_t)1;
    return *(const uint32_t *)(base + off);
}

static int in_ram(uint32_t a) { return a >= 0x00400000 && a < 0x00440000; }

int rf_cal_init(void) {
    /* constants in the pool prove it is the expected build of the function */
    if (pool(0x224) != 0x01003000 || pool(0x240) != 0x01050130 || pool(0x260) != 0x00880880 ||
        pool(0x274) != 0x1b20040a || pool(0x284) != 0x0105010c)
        return -1;
    CTX = (volatile uint32_t *)pool(0x230);
    TRX = (volatile uint32_t *)pool(0x238);
    TRX_ROM = (const uint32_t *)pool(0x23c);
    RC_ROM = (const uint32_t *)pool(0x244);
    RC = (volatile uint32_t *)pool(0x248);
    SADC = (volatile uint32_t *)pool(0x268);
    RES = (volatile uint32_t *)pool(0x28c);
    if (!in_ram((uint32_t)CTX) || !in_ram((uint32_t)TRX) || !in_ram((uint32_t)RC) ||
        !in_ram((uint32_t)SADC) || !in_ram((uint32_t)RES) ||
        pool(0x25c) != (uint32_t)&bias_shift || pool(0x264) != (uint32_t)&gi_dc_tx_pa_dgainPA30)
        return -2;
    return 0;
}

#define TRX_SET_TOP7(v) (TRX[5] = (TRX[5] & 0x01FFFFFFu) | (v))

/* skip: bitmask of RF_CAL_SKIP_* (0 = identical to calibration_main) */
void rf_cal_run(uint32_t skip) {
    bk7011_get_rfcali_mode();
    REG32(0x01003000) = (REG32(0x01003000) & 0xFFFFF3FFu) | 0x800;
    CTX[9] = sctrl_ctrl(0x0c123002, 0) & 0xFFFF0000u;
    memcpy((void *)TRX, TRX_ROM, 116);
    memcpy((void *)RC, RC_ROM, 136);
    REG32(0x01050130) &= 0xDFFFFFFFu;
    rwnx_cal_load_trx_rcbekn_reg_val();
    bk7011_cal_ready();
    bk7011_cal_bias();
    bk7011_cal_dpll();
    sctrl_dpll_int_open();
    TMARK("cal: ready/bias/dpll");
    TRX[10] = 0xa93f80ff; CAL_WR_TRXREGS(10);
    TRX[12] = 0xc785278c; CAL_WR_TRXREGS(12);
    REG32(0x010500f0) |= 0x10000000u;
    TRX_SET_TOP7(0); CAL_WR_TRXREGS(5);
    delay100us(1);

    bk7011_tx_cal_en();
    bias_shift = 4;
    bk7011_cal_bias();
    TMARK("cal: tx_cal_en/bias");
    if (!(skip & RF_CAL_SKIP_TX_DC)) {
        if (bk7011_cal_tx_dc(0) == 0x00880880) {
            gi_dc_tx_pa_dgainPA30 = 1;
            bk7011_cal_tx_dc(0);
        }
        TMARK("cal: tx_dc");
    }
    if (get_ate_mode_state()) {
        bk7011_cal_tx_dc(3);
    } else {
        RES[3] = RES[1];
        RES[4] = RES[2];
    }
    int gold = 0;
    if (!(skip & RF_CAL_SKIP_TX_PWR)) {
        gold = bk7011_cal_tx_output_power(1, 0x680);
        TMARK("cal: tx_output_power");
    }
    if (!(skip & RF_CAL_SKIP_TX_IQ)) {
        bk7011_cal_tx_gain_imbalance(0, gold);
        TMARK("cal: tx_gain_imb");
    }
    bias_shift = -4;
    bk7011_cal_bias();
    if (!(skip & RF_CAL_SKIP_TX_IQ)) {
        bk7011_cal_tx_phase_imbalance(0, gold);
        TMARK("cal: tx_phase_imb");
    }
    bias_shift = 4;
    bk7011_cal_bias();
    if (!(skip & RF_CAL_SKIP_RX_DLYM)) {
        bk7011_cal_rx_adc_dlym();
        TMARK("cal: rx_adc_dlym");
    }
    if (!(skip & RF_CAL_SKIP_TX_FILT)) {
        bk7011_cal_tx_filter_corner();
        TMARK("cal: tx_filter_corner");
    }
    if (CTX[3] == 0 && !(skip & RF_CAL_SKIP_AUTO_PWR)) {
        bk7011_get_txpwr_config_reg();
        bk7011_cal_auto_tx_power();
        TMARK("cal: auto_tx_power");
    }
    bk7011_set_tx_after_cal();
    rwnx_tx_cal_save_cal_result();
    TRX_SET_TOP7(0xB4000000u); CAL_WR_TRXREGS(5);
    delay100us(1);
    bk7011_rx_cal_en();
    if (!(skip & RF_CAL_SKIP_RX_DC)) {
        bk7011_cal_rx_dc();
        TMARK("cal: rx_dc");
    }
    bk7011_tx_cal_en();
    TRX_SET_TOP7(0x18000000u); CAL_WR_TRXREGS(5);
    delay100us(1);
    bk7011_cal_bias();
    bk7011_cal_pll();
    delay100us(1);
    TMARK("cal: bias/pll");
    bk7011_load_calibration_cfg();
    bk7011_set_rx_after_cal();
    rwnx_cal_load_default_result();
    REG32(0x01050130) &= 0xDFFFFFFFu;
    rwnx_tx_cal_save_cal_result();
    rwnx_cal_load_trx_rcbekn_reg_val();
    bk7011_cal_dpll();
    sctrl_dpll_int_open();
    bk7011_cal_saradc_close(SADC[0]);
    TRX[0] = 0x1b20040a; CAL_WR_TRXREGS(0);
    TRX[7] = 0xf2246a6b; CAL_WR_TRXREGS(7);
    TRX[12] = 0xc785278c; CAL_WR_TRXREGS(12);
    TRX[13] = 0xddf90339; CAL_WR_TRXREGS(13);
    REG32(0x01050068) = TRX[13];
    RC[17] = (RC[17] & ~0x3FFu) | 0x300;
    REG32(0x0105010c) = (REG32(0x0105010c) & ~0x3FFu) | 0x300;
    TRX[9] |= 0x01000000u;
    if (get_ate_mode_state()) TRX[9] &= 0xF7FFFFFFu;
    CAL_WR_TRXREGS(9);
    TMARK("cal: done");
}
