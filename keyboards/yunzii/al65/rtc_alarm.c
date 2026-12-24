// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * The RTC alarm that ends the first-level sleep (sleep.c), as the vendor
 * firmware sets it up (keyboards/smart_kb16/mk650/rtc.c): the RTC on the
 * LSI (about 40 kHz) counting seconds, an alarm after RTC_ALARM_SECONDS,
 * and the alarm through EXTI line 17, which can end STOP mode.
 *
 * Registers directly: ChibiOS' RTC driver for the F1 serves the alarm
 * through the global RTC interrupt, which does not end STOP mode, and has
 * no handler for the EXTI 17 one (VectorE4). The same code ran on the
 * keyboard as the vendor firmware's (issue #21).
 */

#include "al65.h"

/* 26 minutes from the first-level sleep (the LSI is not precise: 20 to
 * 40 kHz). A test build can shorten it (util/al65/TESTING.md). */
#ifndef RTC_ALARM_SECONDS
#    define RTC_ALARM_SECONDS 0x618
#endif

#define RTC_ALARM_IRQ 41 // RTCAlarm_IRQn, EXTI line 17
#define LSI_WAIT_STEPS 250

volatile bool al65_rtc_alarm_fired;

static void wait_rtc_off(void) {
    while (!(RTC->CRL & RTC_CRL_RTOFF)) {
    }
}

static void backup_domain_access(void) {
    RCC->APB1ENR |= RCC_APB1ENR_BKPEN | RCC_APB1ENR_PWREN;
    PWR->CR |= PWR_CR_DBP;
}

static void counter_reset(void) {
    wait_rtc_off();
    RTC->CRL |= RTC_CRL_CNF;
    RTC->CNTL = 0;
    RTC->CNTH = 0;
    RTC->CRL &= ~RTC_CRL_CNF;
    wait_rtc_off();
}

static void exti17(bool on) {
    EXTI->EMR &= ~EXTI_EMR_MR17;
    EXTI->FTSR &= ~EXTI_FTSR_TR17;
    if (on) {
        EXTI->RTSR |= EXTI_RTSR_TR17;
        EXTI->IMR |= EXTI_IMR_MR17;
    } else {
        EXTI->RTSR &= ~EXTI_RTSR_TR17;
        EXTI->IMR &= ~EXTI_IMR_MR17;
    }
}

/* The alarm: acknowledge it, restart the count, tell sleep.c. */
OSAL_IRQ_HANDLER(VectorE4) {
    OSAL_IRQ_PROLOGUE();
    if (RTC->CRL & RTC_CRL_ALRF) {
        RTC->CRL &= ~RTC_CRL_ALRF;
        EXTI->PR = EXTI_PR_PR17;
        backup_domain_access();
        counter_reset();
    }
    al65_rtc_alarm_fired = true;
    OSAL_IRQ_EPILOGUE();
}

bool al65_rtc_alarm_init(void) {
    backup_domain_access();
    RCC->CSR |= RCC_CSR_LSION;
    for (uint16_t i = 0; !(RCC->CSR & RCC_CSR_LSIRDY); i++) {
        if (i >= LSI_WAIT_STEPS) {
            return false; // no LSI: no alarm, the first-level sleep lasts
        }
        wait_ms(10);
    }
    RCC->BDCR |= RCC_BDCR_RTCSEL_1 | RCC_BDCR_RTCEN; // RTC on the LSI
    RTC->CRL &= ~RTC_CRL_RSF;
    while (!(RTC->CRL & RTC_CRL_RSF)) {
    }
    wait_rtc_off();
    RTC->CRH |= RTC_CRH_ALRIE;
    RTC->CRL |= RTC_CRL_CNF;
    RTC->PRLL = 40000 - 1; // 1 Hz from the LSI's nominal 40 kHz
    RTC->ALRH = 0;
    RTC->ALRL = RTC_ALARM_SECONDS;
    RTC->CRL &= ~RTC_CRL_CNF;
    wait_rtc_off();
    counter_reset();
    exti17(false);
    return true;
}

/* The RTC counts on while the alarm is not armed, and sets its flag 26 minutes
 * after the last reset of the counter, with no interrupt to clear it. Deep-sleep
 * (STOP) is not entered while it is set: "all EXTI line pending status and
 * related peripheral flags must be reset", or the program "will skip the entry
 * process" (GD32F30x User Manual, 3.3.4; RM0008 names the RTC alarm flag). An
 * RTC without a clock (no LSI) never sets it: nothing to wait for then. */
void al65_rtc_alarm_clear_flag(void) {
    if (!(RTC->CRL & RTC_CRL_ALRF)) return;
    wait_rtc_off();
    RTC->CRL = RTC_CRL_RSF | RTC_CRL_OWF | RTC_CRL_SECF; // a 1 leaves a flag as it is
}

/* Count from 0 to the alarm from now on. */
void al65_rtc_alarm_arm(void) {
    backup_domain_access();
    counter_reset();
    al65_rtc_alarm_clear_flag();
    al65_rtc_alarm_fired = false;
    exti17(true);
    /* ChibiOS' priority for EXTI 17 (the vendor used 0, above the kernel's
     * interrupts, where the OSAL prologue / epilogue must not run) */
    nvicEnableVector(RTC_ALARM_IRQ, STM32_IRQ_EXTI17_PRIORITY);
}

void al65_rtc_alarm_disarm(void) {
    exti17(false);
    backup_domain_access();
    counter_reset();
}
