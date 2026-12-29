/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef EVIST_BXCAN_RAW_H
#define EVIST_BXCAN_RAW_H
#include "bafang_can.h"
#include <stdbool.h>

/* DPC245 V3: CAN1 is STM32F1-compatible bxCAN at 0x40006400.
   Pin mux and bit timing are set up in dpc245_can_init.c. */
void dpc245_can_filter_accept_all(void);
bool dpc245_can_receive_poll(bafang_can_frame_t *out);
bool dpc245_can_transmit(const bafang_can_frame_t *f);
/* Nonblocking ABRQ. True only when no matching mailbox remains pending. */
bool dpc245_can_abort_id(uint32_t id);
typedef enum { DPC245_START_NONE, DPC245_START_PENDING, DPC245_START_SENT,
    DPC245_START_ABORTED, DPC245_START_UNKNOWN,
    DPC245_START_LOST /* mailbox empty without TXOK or our abort: nothing can leave any more */ } dpc245_start_tx_t;
/* Send a frame that must not leave late: calibration START and every write to the motor.
 * One at a time; false while the previous one is unresolved. */
bool dpc245_can_transmit_start(const bafang_can_frame_t *f, uint32_t now);
/* Abort after 200 ms or on cancel. Continue polling UNKNOWN until resolved. */
dpc245_start_tx_t dpc245_can_start_service(uint32_t now, bool cancel);
/* True when all three bxCAN transmit mailboxes are empty. */
bool dpc245_can_tx_idle(void);
#endif
