/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef EVIST_BOOST_H
#define EVIST_BOOST_H
#include <stdbool.h>
#include <stdint.h>
#include "dpc245_keys.h"
#include "dpc245_app.h"
typedef struct { uint8_t flags, seconds, strength, current, persisted; } boost_settings_t;
typedef struct { uint8_t state, reason, seconds; bool fresh; } boost_status_t;
typedef enum { BOOST_VIEW_NONE, BOOST_VIEW_CUE, BOOST_VIEW_RUN, BOOST_VIEW_REFUSED } boost_view_mode_t;
typedef struct { boost_view_mode_t mode; uint8_t seconds; bool frame_yellow; const char *text; } boost_view_t;
boost_view_t boost_view(const dpc245_app_t *app, uint32_t now_ms);
typedef enum { BOOST_NONE, BOOST_AS_UP_SHORT, BOOST_REQUEST, BOOST_CUE } boost_decision_t;
bool boost_decode(const uint8_t *data, uint8_t len, boost_settings_t *out);
void boost_encode(const boost_settings_t *settings, uint8_t data[8]);
/* Version 2, given only to a service tool (node 5) by motor 0.800 and newer: "current" is then
 * the battery current above the normal limit, in 0.1 A. */
#define BOOST_EXTRA_MAX 200u
bool boost_decode_extra(const uint8_t *data, uint8_t len, boost_settings_t *out);
void boost_encode_extra(const boost_settings_t *settings, uint8_t data[8]);
/* The extra current is written as node 5, the node of service tools. Their frames are visible on
 * the bus (our own are not received), so the display keeps out while such a tool is talking. */
#define BOOST_TOOL_QUIET_MS 3000u
void boost_tool_seen(uint32_t now_ms);
bool boost_tool_active(uint32_t now_ms);
/* Frames of such tools since power-on: a save compares it, so that none passes unseen however long it takes. */
uint32_t boost_tool_frames(void);
bool boost_available(void);
const boost_settings_t *boost_settings(void);
void boost_set_settings(const boost_settings_t *settings);
void boost_reset(void);
/* When to read 0x6038 (again): after a start, a loss of status, or an explicit refresh. */
void boost_refresh(void);
bool boost_read_due(uint32_t now_ms);
void boost_read_started(uint32_t now_ms);
void boost_receive_status(const uint8_t *data, uint8_t len, uint32_t now_ms);
boost_status_t boost_status(uint32_t now_ms);
boost_decision_t boost_decide(dpc245_key_event_t event, uint8_t level, bool dashboard,
                              bool walk, bool pending, bool available, const boost_settings_t *settings);
void boost_set_cue(bool cue);
bool boost_request_cue(void);
/* The motor accepts a request only as a rising bit after 0.5 s of an unchanged level and light in
 * the heartbeats it received. A request therefore waits here until that is true, then sends its
 * two pulses. It is dropped when the level changes, the dashboard is left or after 2 s. */
#define BOOST_STABLE_MS       600u
/* Counted from the gesture, never renewed: room for one wait, one light change and one repeat. */
#define BOOST_REQUEST_AGE_MS 2500u
#define BOOST_CONFIRM_MS      500u
/* Only the 2 s UP hold requests Boost, on every mode alike. A short UP on B does nothing. */
void boost_request(uint8_t level, uint32_t now_ms);
/* Every loop, before the heartbeat is built. */
void boost_request_tick(uint8_t level, bool dashboard, uint32_t now_ms);
uint8_t boost_pulse_bits(void);
/* Call with every heartbeat (0x6300) really handed to CAN, whoever built it. */
void boost_heartbeat_sent(const uint8_t data[4], uint32_t now_ms);
void boost_stop(void);
#endif
