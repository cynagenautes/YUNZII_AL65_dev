/* Host tests for keyboards/smart_kb16/mk650/battery.c: ADC reading to
 * percentage, charge state debouncing and the slow-moving reported level. */
#include <stdint.h>

#include "check.h"
#include "fakes.h"
#include "battery.h"

extern enum batt_charge_status_t batt_charge_status;
extern uint8_t                   battery_level;
extern uint8_t                   temp;
extern uint8_t                   last_temp;
extern uint8_t                   temp_change_count;
extern uint16_t                  battery_value;
extern bool                      battery_level_report_flag;

static uint8_t level_at(uint16_t v) {
    battery_value = v;
    return batt_level();
}

static void test_level_breakpoints(void) {
    fake_plug_in = false;
    CHECK_EQ(level_at(BATT_99 + 1), 100);
    CHECK_EQ(level_at(BATT_99), 99);
    CHECK_EQ(level_at(BATT_85), 85);
    CHECK_EQ(level_at(BATT_80), 80);
    CHECK_EQ(level_at(BATT_60), 60);
    CHECK_EQ(level_at(BATT_40), 40);
    CHECK_EQ(level_at(BATT_10), 10);
    CHECK_EQ(level_at(BATT_5), 5);
    CHECK_EQ(level_at(BATT_OFF + 1), 0);
    CHECK_EQ(level_at(BATT_OFF - 1), 0);
    CHECK_EQ(level_at(0), 0);
}

static void test_level_is_monotonic_and_in_range(void) {
    fake_plug_in = false;
    int prev = -1;
    for (uint16_t v = BATT_OFF + 1; v <= BATT_99 + 200; v++) {
        int l = level_at(v);
        CHECK(l >= 0 && l <= 100);
        if (l < prev) {
            printf("  level drops at %u: %d -> %d\n", v, prev, l);
            check_failures++;
            break;
        }
        prev = l;
    }
}

static void test_level_exactly_batt_off(void) {
    fake_plug_in = false;
    level_at(BATT_40); /* 40 % */
    uint8_t l = level_at(BATT_OFF);
    /* every range is (low, high] and the last check is "< BATT_OFF", so
     * exactly BATT_OFF matches nothing and the previous level is returned */
    KNOWN_BUG(l == 0, "batt_level(): a reading of exactly BATT_OFF (3200) keeps the previous percentage");
}

static void test_level_plugged_low_reading_is_full(void) {
    /* with USB in, a reading under 900 counts as full (charger output) */
    fake_plug_in = true;
    CHECK_EQ(level_at(500), 100);
    fake_plug_in = false;
    CHECK_EQ(level_at(500), 0);
}

static void test_charge_status_debounce(void) {
    /* unplugged: two readings are ignored, the third switches */
    batt_charge_status = batt_is_charging;
    fake_plug_in       = false;
    battery_charge_status();
    battery_charge_status();
    CHECK_EQ(batt_charge_status, batt_is_charging);
    battery_charge_status();
    CHECK_EQ(batt_charge_status, batt_no_charge);

    /* plugged in: "charging" at once (unplugging left the counters saturated) */
    fake_plug_in  = true;
    fake_pin_b1   = true;
    battery_value = 3800;
    battery_charge_status();
    CHECK_EQ(batt_charge_status, batt_is_charging);

    /* charger reports standby (pin low, reading low): "full" only after
     * 50 readings in a row (5 s) */
    fake_pin_b1   = false;
    battery_value = 800;
    int n         = 0;
    while (batt_charge_status != batt_charge_full && n < 200) {
        battery_charge_status();
        n++;
    }
    CHECK_EQ(batt_charge_status, batt_charge_full);
    CHECK_EQ(n, 51);

    /* and back to "charging" also only after 50 in a row */
    fake_pin_b1   = true;
    battery_value = 3800;
    n             = 0;
    while (batt_charge_status != batt_is_charging && n < 200) {
        battery_charge_status();
        n++;
    }
    CHECK_EQ(n, 51);

    fake_plug_in = false;
    for (int i = 0; i < 3; i++) battery_charge_status();
    CHECK_EQ(batt_charge_status, batt_no_charge);
}

static void test_reported_level_moves_one_step_per_3_readings(void) {
    /* discharging: a sudden drop is followed 1 % every 3 readings (30 s) */
    batt_charge_status = batt_no_charge;
    last_temp          = 80;
    temp_change_count  = 0;
    for (int i = 0; i < 3; i++) {
        temp = 50;
        battery_calibration();
    }
    CHECK_EQ(temp, 79);
    CHECK_EQ(last_temp, 79);

    /* a higher reading while not charging never raises it */
    temp = 90;
    battery_calibration();
    CHECK_EQ(temp, 79);

    /* charging: up 1 % every 3 readings */
    batt_charge_status = batt_is_charging;
    temp_change_count  = 0;
    for (int i = 0; i < 3; i++) {
        temp = 95;
        battery_calibration();
    }
    CHECK_EQ(temp, 80);

    /* full: jumps to 100 after 2 readings */
    batt_charge_status        = batt_charge_full;
    temp_change_count         = 0;
    battery_level_report_flag = false;
    battery_calibration();
    battery_calibration();
    CHECK_EQ(temp, 100);
    CHECK(battery_level_report_flag);
}

static void test_first_reading(void) {
    /* battery_value = adc * 1764 / vref */
    fake_plug_in   = false;
    fake_adc_value = 2000;
    fake_adc_vref  = 882;
    battery_level_test();
    CHECK_EQ(battery_value, 2000 * 1764 / 882);
    CHECK_EQ(temp, level_at(2000 * 1764 / 882));
}

int main(void) {
    RUN(test_level_breakpoints);
    RUN(test_level_is_monotonic_and_in_range);
    RUN(test_level_exactly_batt_off);
    RUN(test_level_plugged_low_reading_is_full);
    RUN(test_charge_status_debounce);
    RUN(test_reported_level_moves_one_step_per_3_readings);
    RUN(test_first_reading);
    return check_summary("battery");
}
