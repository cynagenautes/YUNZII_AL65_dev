// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

/* BAND_VAL as the vendor firmware drew it: the band peaks at the set
 * brightness. QMK's BAND_VAL starts from hsv.v and scales by it again, so
 * its peak is v * v / 255 (81 at the 144 maximum). The vendor edited the
 * QMK effect (quantum/rgb_matrix/animations/colorband_val_anim.h); here it
 * is a keyboard effect in place of QMK's, which is left out. */
RGB_MATRIX_EFFECT(AL65_BAND_VAL)

#ifdef RGB_MATRIX_CUSTOM_EFFECT_IMPLS

static hsv_t AL65_BAND_VAL_math(hsv_t hsv, uint8_t i, uint8_t time) {
    int16_t v = 255 - abs(scale8(g_led_config.point[i].x, 228) + 28 - time) * 8;
    hsv.v     = scale8(v < 0 ? 0 : v, hsv.v);
    return hsv;
}

bool AL65_BAND_VAL(effect_params_t *params) {
    return effect_runner_i(params, &AL65_BAND_VAL_math);
}

#endif
