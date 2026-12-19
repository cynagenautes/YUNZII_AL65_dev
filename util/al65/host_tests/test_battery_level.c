/* Host tests for keyboards/yunzii/al65/battery_level.c, the port's battery
 * level and charge state. The expectations are those of test_battery.c for
 * the vendor's battery.c, except where the port fixes the vendor (marked). */
#include <stdint.h>
#include <stdio.h>

#include "check.h"
#include "battery_level.h"

#define BATT_OFF 3200
#define BATT_5 3300
#define BATT_10 3470
#define BATT_40 3630
#define BATT_60 3760
#define BATT_80 3930
#define BATT_85 3980
#define BATT_99 4150

static void test_value(void) {
    CHECK_EQ(battery_value(2000, 882), 2000 * 1764 / 882);
    CHECK_EQ(battery_value(3292, 1489), 3899);
    CHECK_EQ(battery_value(100, 0), 0);
    /* the same at 10 and 12 bits */
    CHECK_EQ(battery_value(3292 * 4, 1489 * 4), 3899);
}

static void test_level_breakpoints(void) {
    CHECK_EQ(battery_percent(BATT_99 + 1, false), 100);
    CHECK_EQ(battery_percent(BATT_99, false), 99);
    CHECK_EQ(battery_percent(BATT_85, false), 85);
    CHECK_EQ(battery_percent(BATT_80, false), 80);
    CHECK_EQ(battery_percent(BATT_60, false), 60);
    CHECK_EQ(battery_percent(BATT_40, false), 40);
    CHECK_EQ(battery_percent(BATT_10, false), 10);
    CHECK_EQ(battery_percent(BATT_5, false), 5);
    CHECK_EQ(battery_percent(BATT_OFF + 1, false), 0);
    CHECK_EQ(battery_percent(BATT_OFF - 1, false), 0);
    CHECK_EQ(battery_percent(0, false), 0);
    CHECK_EQ(battery_percent(3899, false), 76); // Renode's ADC model
}

/* fixed in the port: the vendor kept the previous level at exactly BATT_OFF */
static void test_level_exactly_batt_off(void) {
    CHECK_EQ(battery_percent(BATT_OFF, false), 0);
}

static void test_level_is_monotonic_and_in_range(void) {
    int prev = -1;
    for (uint16_t v = BATT_OFF; v <= BATT_99 + 200; v++) {
        int l = battery_percent(v, false);
        CHECK(l >= 0 && l <= 100);
        if (l < prev) {
            printf("  level drops at %u: %d -> %d\n", v, prev, l);
            check_failures++;
            break;
        }
        prev = l;
    }
}

static void test_level_plugged_low_reading_is_full(void) {
    CHECK_EQ(battery_percent(500, true), 100);
    CHECK_EQ(battery_percent(500, false), 0);
}

/* Readings from the keyboard (issue #10, 2026-12-18): raw B1 and VREFINT
 * while charging at 96 % and 100 %, then once the charger said full. */
static void test_measured_charge_and_full(void) {
    CHECK_EQ(battery_value(796, 341), 4117);
    CHECK_EQ(battery_value(803, 341), 4153);
    CHECK_EQ(battery_value(103, 341), 532);
    CHECK_EQ(battery_value(102, 341), 527);

    battery_charge_state_t s;
    battery_charge_init(&s);
    battery_charge_update(&s, true, 4117);
    CHECK_EQ(s.state, BATTERY_CHARGING);
    for (int i = 0; i < 100; i++) battery_charge_update(&s, true, 4153);
    CHECK_EQ(s.state, BATTERY_CHARGING);
    for (int i = 0; i < 100; i++) battery_charge_update(&s, true, 527);
    CHECK_EQ(s.state, BATTERY_FULL);
    CHECK_EQ(battery_percent(527, true), 100);
}

static void test_charge_status_debounce(void) {
    battery_charge_state_t s;
    battery_charge_init(&s);
    /* plugged in at boot: "charging" at once (counters start saturated) */
    battery_charge_update(&s, true, 3800);
    CHECK_EQ(s.state, BATTERY_CHARGING);

    /* the charger pulls B1 low: "full" only after 50 readings in a row */
    int n = 0;
    while (s.state != BATTERY_FULL && n < 200) {
        battery_charge_update(&s, true, 800);
        n++;
    }
    CHECK_EQ(n, 51);

    /* and back to "charging" also only after 50 in a row */
    n = 0;
    while (s.state != BATTERY_CHARGING && n < 200) {
        battery_charge_update(&s, true, 3800);
        n++;
    }
    CHECK_EQ(n, 51);

    /* unplugged: two readings are ignored, the third switches */
    battery_charge_update(&s, false, 3800);
    battery_charge_update(&s, false, 3800);
    CHECK_EQ(s.state, BATTERY_CHARGING);
    battery_charge_update(&s, false, 3800);
    CHECK_EQ(s.state, BATTERY_NOT_CHARGING);

    /* not charging and a low reading with USB: no "full" before "charging" */
    battery_charge_update(&s, true, 800);
    CHECK_EQ(s.state, BATTERY_CHARGING);
}

static void test_level_moves_one_step_per_3_readings(void) {
    battery_level_state_t s = {0};
    CHECK(battery_level_update(&s, 80, BATTERY_NOT_CHARGING)); // first reading: as measured
    CHECK_EQ(s.shown, 80);

    /* discharging: a sudden drop is followed 1 % every 3 readings */
    CHECK(!battery_level_update(&s, 50, BATTERY_NOT_CHARGING));
    CHECK(!battery_level_update(&s, 50, BATTERY_NOT_CHARGING));
    CHECK(battery_level_update(&s, 50, BATTERY_NOT_CHARGING));
    CHECK_EQ(s.shown, 79);

    /* a higher reading while not charging never raises it */
    CHECK(!battery_level_update(&s, 90, BATTERY_NOT_CHARGING));
    CHECK_EQ(s.shown, 79);

    /* charging: up 1 % every 3 readings */
    for (int i = 0; i < 3; i++) battery_level_update(&s, 95, BATTERY_CHARGING);
    CHECK_EQ(s.shown, 80);

    /* full: 100 after 2 readings */
    s.count = 0;
    CHECK(!battery_level_update(&s, 90, BATTERY_FULL));
    CHECK(battery_level_update(&s, 90, BATTERY_FULL));
    CHECK_EQ(s.shown, 100);
}

int main(void) {
    RUN(test_value);
    RUN(test_level_breakpoints);
    RUN(test_level_exactly_batt_off);
    RUN(test_level_is_monotonic_and_in_range);
    RUN(test_level_plugged_low_reading_is_full);
    RUN(test_charge_status_debounce);
    RUN(test_measured_charge_and_full);
    RUN(test_level_moves_one_step_per_3_readings);
    return check_summary("battery_level");
}
