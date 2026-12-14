#include "adc.h"

#include <libretiny.h>
#include <sdk_private.h>

#include "saradc_pub.h"
#include "ts.h"

/* One conversion. The BK7238 driver (saradc_bk7238.c) runs in FIFO mode and
 * powers the ADC down after a few samples, so open/close per sample. */
/* BDK defaults are 0x10 / 0x20 (6.6 ms per reading). 4 / 4 gives the same
 * result (+-5 mV over 3 samples, docs/decisions.md) in 0.3 ms. */
uint8_t adc_pre_div = 4, adc_samp_rate = 4;

static int adc_one(uint8_t channel) {
    static uint16_t buf[1];
    UINT32 status;
    saradc_desc_t adc;
    DD_HANDLE h;
    saradc_config_param_init(&adc);
    adc.channel = channel;
    adc.pre_div = adc_pre_div;
    adc.samp_rate = adc_samp_rate;
    adc.mode = ADC_CONFIG_MODE_CONTINUE;
    adc.pData = buf;
    adc.data_buff_size = 1;
    h = ddev_open(SARADC_DEV_NAME, &status, (uint32_t)&adc);
    if (h == DD_HANDLE_UNVALID || status != SARADC_SUCCESS) {
        if (h != DD_HANDLE_UNVALID) ddev_close(h);
        return -1;
    }
    uint32_t t0 = ts_us();
    while (!(adc.has_data && adc.current_sample_data_cnt >= 1)) {
        if (ts_us() - t0 > 30000) {
            ddev_close(h);
            return -2;
        }
    }
    ddev_close(h);
    saradc_ensure_close();
    return buf[0];
}

/* Returns averaged raw ADC code, or <0 on error/timeout. */
int adc_read_raw(uint8_t channel, int samples) {
    uint32_t sum = 0;
    for (int i = 0; i < samples; i++) {
        int v = adc_one(channel);
        if (v < 0) return v;
        sum += v;
    }
    return (int)(sum / samples);
}

/* Calibrated voltage at the pin in millivolts. */
int adc_raw_to_mv(int raw) {
    if (raw < 0) return raw;
    return (int)(saradc_calculate((UINT16)raw) * 1000.0f);
}
