# Changelog

## 10.40

- `BATTERY SETUP` and `BIKE SETUP` save the battery type, capacity and current again. After every motor restart the display refused its own save (`SAVE FAILED - RETRY`) without sending anything, because the motor reports assist levels it does not use as 0. The motor was not at fault.
- New battery type `43 V / 12S` (43 V nominal, 52 V maximum). After a read, `TYPE` shows the battery stored in the motor instead of `CUSTOM`.
- New row `BOOST EXTRA A` next to `MAX CURRENT A`: 0-20 A that Boost may take above the normal limit, step 0.5 A. It needs EVistDrive motor firmware 0.801 or newer; with an older motor the row is grey and shows `OLD FW` or `NO REPLY`. `VERIFIED` appears only when the motor has stored the value; if a service tool talks to the motor just before the write, nothing is written; if it does so later in the save, the display asks to unplug it and save again.
- `EVISTDRIVE`: the speed limit ends at 60 km/h, the most this motor accepts. With 60.5-70 km/h it refused the whole wheel setting, wheel size included.
- `EVISTDRIVE`: saving the `ASSIST` page no longer reports an error when the motor fills in levels it does not use. Other motor types are unchanged.
- `HMI INFO`: the version fits the line.

## 10.39

- On mode B, Boost now starts and ends only with the same 2-second `UP` hold as on every other mode. A short `UP` on B does nothing; before, it switched Boost on by accident while riding.
- A position calibration START still waiting to be sent is withdrawn at once when the wheel or crank moves, Walk is on or the motor data is old. Before, it could still leave for up to 0.2 s.
- Torque-sensor zero first asks the motor what it is. An EVistDrive motor takes the same command as a reset of all its settings, so the display sends nothing to it and shows `NOT FOR THIS MOTOR`, whatever `PROFILE` is selected. No answer also means nothing is sent.
- Error Code page: a gap between `CTRL` / `SENS` / `BATT` and the code.
- The torque-sensor zero page now reads `BAFANG OR FT MOTOR ONLY`.

## 10.38

- Show both digits of each CAN status byte in Error Code history and live fields, including leading zeroes.

## 10.37

- `EVISTDRIVE`: the calibration ends with a clear result: green `OK`, red `FAULT` with the reason in words, or yellow `CANCELLED`. The screen closes by itself (5 s, a fault 15 s) and returns to the ride screen; `POWER` closes it at once. While it runs, `STEP 1 OF 3` shows the progress. Other motor types keep the previous screen.
- A small screen change, such as the yellow Boost colour or the digits, is sent to the panel when the whole frame is ready and appears at once instead of strip by strip. A large change, such as opening a menu, is still drawn in parts. Only changed 16 x 10 pixel tiles are sent, as before.
- The mode stays yellow from the Boost gesture until the motor answers; before, the colour went back for a moment.

## 10.36

- Calibration no longer shows NO MOTOR DATA while the motor is sending normally. Cadence arrives only every 2 seconds, so its age limit is now 3 seconds (speed keeps 1 second); before, the 2-second UP hold was reset over and over. The torque-sensor zero uses the same check.
- The motor type (`PROFILE`) survives a display update; other options still return to defaults. Before, EVISTDRIVE silently became BAFANG, which hid BOOST and BIKE SETUP.
- A Boost gesture waits until the motor can accept it (0.6 s of unchanged level and light really sent) instead of being lost. The 0.5 s guard against a short UP too many when stepping up to B stays. A second press before the motor has taken the first is ignored; a light change repeats the request; a request expires 2.5 s after the press.
- Writes that no motor acknowledged are withdrawn from the CAN mailbox after 200 ms, torque zero also at once when the bike moves. They can no longer be applied late, after SAVE FAILED.
- A frame that cannot be sent ends the operation after 2 s, so SAVING cannot stay forever.
- After the motor restarts, its stored-data state is read again. Rejected position-sensor data also raise SETUP NEEDED, with a direct way to the calibration. A calibration running while the display restarts is taken over; any key stops it.
- A cancelled calibration countdown names its real reason. UP held while the display starts is ignored until released.

## 10.35

- EVISTDRIVE profile only: UP held for 2–5 seconds requests timed BOOST and the light toggles at 5 seconds. Compatible controllers are detected automatically.
- BAFANG and FAKE TAXI profiles keep the 10.34 button timing (light at 4 seconds) and show no BOOST option.
- All four themes show remaining Boost seconds, the release cue and refusal reason; Walk takes priority and the final three seconds blink.
- BIKE → BOOST offers ENABLE, TIME (10–60 seconds) and MODES. SAVE reads fresh settings, preserves controller strength/current/autoboost and verifies the write before accepting it.
- Host tests and simulator previews cover transactions, menu visibility and strip rendering on DPC245 V2/V3. Physical CAN and motor validation remains required.

## 10.34

- Clarify calibration confirmation with the UP button, hold progress, and specific safety interlock reasons.

## 10.33

- Bike setup: added the 11S battery preset. Battery values are shown as a list.

## 10.32

- Safety fixes: lost calibration START ACK keeps NO REPLY / PRESS ANY KEY TO STOP active without retrying START. STOP holds the new assist level until a fresh inactive EVISTDRIVE report or 2 s of fresh zero speed/cadence on BAFANG/FAKE TAXI. After 5 s without confirmation, STOP NOT CONFIRMED / SWITCH OFF BIKE stays visible while STOP continues.
- Pending START has a 200 ms mailbox lifetime and bxCAN ABRQ cancellation. Only confirmed abort means START NOT SENT; an unresolved abort keeps the motor state unknown. BAFANG/FAKE TAXI use the service-tool source 5, five zero bytes and ACK to 5; EVISTDRIVE retains source 3 / DLC 0.
- Battery SAVE reads P1 again immediately before merging the edited battery bytes and checksum. Other BLE/menu/ride motor writes are refused during the wizard save and calibration; pending requests are discarded with failure instead of replayed later.
- Host regression tests execute the foreground transaction service and bxCAN against a register model, including CAN loss/return, abort/TX races, STOP confirmation, concurrent writes and negative mutation controls. Physical bus/motor validation remains required.

- MOTOR CALIBRATION now opens POSITION SENSOR (existing Hall procedure) and TORQUE SENSOR. Torque zero is visible only for BAFANG / FAKE TAXI; EVISTDRIVE is blocked again at frame dispatch, including delayed transactions.
- TORQUE ZERO requires FEET OFF PEDALS / NO LOAD / BAFANG OR FT MOTOR ONLY confirmation with POWER (DOWN exits), fresh zero speed/cadence and Walk off. Sends extended ID 0x05106101, DLC 0, no payload, from tool node 5 to motor 2; reports ACCEPTED / REJECTED / NO RESPONSE from the matching ACK, without retry.

- PROFILE cycles BAFANG / FAKE TAXI / EVISTDRIVE (default BAFANG); all three values persist and existing 0/1 records retain their meaning. EVISTDRIVE uses BAFANG SPEED% and assist ordering, including phone writes.
- SETUP stays available for every profile, with MOTOR CALIBRATION, ALL SETTINGS and BACK. BIKE SETUP, BATTERY SETUP, startup 0x6017 and SETUP NEEDED are exclusive to EVISTDRIVE. Changing profile exits the wizard and cancels running calibration.
- BAFANG / FAKE TAXI calibration uses the 0x6200 acceptance response and waits for fresh zero speed/cadence for 2 s, with a 120 s timeout and button cancellation; it never requests 0x6017. EVISTDRIVE retains detailed calibration reports.
- Bike wizard stages the existing WHEEL page and battery P1, then saves both with controller readback. Failed saves retain the edits for retry. Battery presets cover 36 V/10S, 48 V/13S and 52 V/14S; CUSTOM preserves existing voltage fields.
- Calibration requires fresh stationary speed/cadence, Walk off, two warning screens, a continuous 2 s PLUS hold and a 3 s countdown. Any button cancels by sending an assist-level change; reports show stage, outcome and numeric motor reason.
- A valid startup 0x6017 report with default settings shows SETUP NEEDED once per boot. Calibration uses display-source 0x6200 and version 3, 40-byte 0x6017 reports.
- Host tests cover battery boundaries, wizard/save failures, timed warnings, interlocks, transaction freshness, menu integration and rendered setup screens. Hardware validation remains required.

## 10.31

- **New display target: DPC245 V2.** The same firmware and features as on the V3 display (screen, keys, CAN, riding, settings persistence); the two differ only in low-level hardware handling. Core functions are verified on real V2 hardware. Settings persistence is enabled (the on-device SPI memory was confirmed identical to V3) but has not yet been re-confirmed to survive a full power cycle on this build. **BLE to the phone app is not yet tested on V2** — the product runs with phone BLE inactive by design; wired CAN flashing and operation work as on V3.
- The assist ratio moved from BIKE → ACCEL to BIKE → ASSIST LEVELS: each mode now has `RATIO%` as a third value next to `POWER%` and `SPEED%`.
- One SAVE writes both controller blocks in turn; a failed write stays visible and SAVE repeats only what was not written.
- A phone change of acceleration during an unsaved ratio edit is kept by SAVE.

## 10.30

- BIKE → ACCEL now also sets the assist ratio of each level (`L1 RATIO%`…`L5 RATIO%`, 0–1000%, steps of 5) on motors with per-level settings. Other motors look the same as before.
- Saving per-level acceleration or ratio no longer overwrites the motor's flag in byte 63 of the settings block.

## 10.29

- After power-on the display checks the motor speed limit again if the motor was not ready to answer, so LEGAL or OFFROAD is applied even when the motor starts slowly.
- It tries every 3 seconds, up to 5 more times; until it succeeds the dashboard shows `RIDE APPLY FAILED`.

## 10.28

- The phone app can get motor settings when the motor answers late after power-on.
- The display retries a few times while the phone asks for settings.

## 10.27

- Temperature warnings are on by default: the motor warns at 75°C and the controller at 70°C. Choose `OFF` in DISPLAY → TEMP VIEW to disable either one.
- As with every new version, display options return to their defaults at the first start, so the new limits apply right after the update; the odometer, ride times and error history are kept.

## 10.26

- UP now stops at the highest enabled assistance mode; DOWN still reaches ASSIST OFF from the lowest mode.
- Temperature warnings now clear after the reading stays below its limit for 2 seconds.

## 10.25

- ARC dashboard: larger speed digits inside a smaller frame; the tenth digit is smaller with the unit above it.
- BIKE → ASSIST MODES allows E, T, S, S+ and B to be enabled independently. UP skips disabled modes and wraps from the highest enabled mode to the lowest. DOWN reaches ASSIST OFF from the lowest enabled mode.
- ASSIST LEVELS shows POWER% and SPEED%/ASSIST% for every enabled mode, even while riding assistance is off. Disabled modes have no rows; the controller's other 0x6011 slots are preserved and reconciled by the existing profile rules.
- Quick Walk is enabled by default with a 0.5 s hold. Updating from an earlier version resets display options to defaults as usual; ride counters and error history remain.
- The display starts faster: the startup animation appears about one second sooner and without a dark flash.

## 10.24

- PEDAL power is now averaged over about 10 seconds and shown in 5 W steps; it shows `--` when no data is available and drops to 0 when pedalling stops.
- The display also sends the averaged pedal power to connected apps (status bytes 26–27).
- DIAGNOSTICS page 2 shows `PEDAL W`, the unrounded averaged value.
- As with every new version, display options return to their defaults at the first start; the odometer, ride times and error history are kept.

## 10.23

- RIDE MODE: the default OFFROAD speed is 40.0 km/h (LEGAL stays 25.0 km/h).
- POWER GRAPH: the default scale is 600 W.
- Build tooling: `make update` builds the short installation file (header and application, 237,600 bytes); `make update-full` builds the full layout.
- As with every new version, display options return to their defaults at the first start, so the new defaults apply right after the update; the odometer, ride times and error history are kept.

## 10.22

- Build tooling: updated installation file layout; `make update` builds it and `tools/build_update_image.py --inspect` checks it (see the build and release guide).
- Display functions are the same as in 10.21.
- As with every new version, display options return to their defaults at the first start; the odometer, ride times and error history are kept.

## 10.21

- The RIDE MODE key combination (UP, DOWN, UP at level 0, then POWER) works again with the physical keys.
- After installing a new version, RIDE MODE settings (OFFROAD speed, default and start mode) also return to their defaults, like the other options; set them again after an update.

## 10.20

- A motor without a temperature sensor no longer shows 215 C or a false overheating warning.
- Unavailable controller temperatures also show `--` instead of a temperature.

## 10.19

- After installing a new version, display options return to their defaults; the odometer, ride times and error history are kept.
- DIAGNOSTICS has a new TEMP WARN page that shows what triggered the last overheating warning.
- The page also shows the highest temperatures seen since power-up and the limits in use beside the TEMP VIEW limits.
- A TEMP NOW page shows the live temperatures, limits and timing that the overheating warning uses.

## 10.18

- The menu no longer returns to the main screen by itself while you are using it.
- The RIDE MODE key combination keeps its full time window during screen updates.

## 10.17

- Menu keys remain responsive while a settings save or screen update is in progress; each key press acts on the
  row shown on the screen.
- Releasing DOWN after an active Quick Walk no longer lowers the assist level.
- Walk stops on every physical DOWN release, even a short one between two screen updates.
- A settings save that gets no answer from the memory ends after 5 s with an error instead of staying busy.
- Menu rows, values and hints use larger text with spacing adjusted for the display.
- TEMP VIEW shows temperature limits without a leading zero (40 C instead of 040 C).

## 10.16 — first public release

- Four dashboard themes, ten selectable lower information panels, temperature views and overheat warnings.
- Assist, Walk, RIDE MODE, lighting, ride statistics and configurable preferences.
- CAN and BLE application transports with update entry and controller setting read-back.
- CRC-protected settings ring in external SPI memory, host tests and a screen simulator.
- Installation images can be made with the user's own DPC245 V3 update container.

New behavior should be checked on a stand before riding. OFFROAD mode and the “Fake Taxi” assist profile are for use off public roads only where local law permits.
