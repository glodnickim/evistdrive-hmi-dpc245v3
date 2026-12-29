# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile real bxCAN + foreground transaction service against a register model.
No hardware timing claims: ABRQ/RQCP/TXOK/TME and CAN loss/return are modeled.
"""
from pathlib import Path
import os
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
os.chdir(ROOT)
make = Path("Makefile").read_text()
modules = re.search(r"HOST_MODULES := (.*?)\nHOST_SOURCES", make, re.S)[1].replace("\\\n", " ").split()
service = Path("src/main.c").read_text().split("static void controller_config_service(", 1)[1].split("/* Bring the core", 1)[0]
service = "static void controller_config_service(" + service
assert ("dpc245_keys_set_up_split(&key_sampler.keys,app.preferences.firmware_profile==EVIST_PROFILE_EVISTDRIVE);"
        in Path("src/main.c").read_text()), "the Boost gesture must follow the EVISTDRIVE profile only"
raw = Path("platform/dpc245/bxcan_raw.c").read_text().replace(
    "#define CAN1_BASE 0x40006400u", "#define CAN1_BASE ((uintptr_t)model_regs)")
prefix = r'''#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "dpc245_app.h"
#include "boost.h"
#include "dpc245_ble_app.h"
#include "dpc245_tx.h"
#include "assist_profile.h"
static uint32_t model_regs[512];
static bool model_abort_completes = true;
static unsigned model_aborts;
static void model_write_tsr(uint32_t value) {
    uint32_t *tsr = &model_regs[2];
    for (unsigned mb=0;mb<3;mb++) {
        unsigned shift=mb*8;
        if(value & (1u<<shift)) *tsr &= ~(15u<<shift);
        if(value & (1u<<(shift+7))) {
            model_aborts++;
            if(model_abort_completes) {
                *tsr |= (1u<<shift) | (1u<<(26+mb));
                *tsr &= ~(2u<<shift);
                model_regs[(0x180+16*mb)/4] &= ~1u;
            }
        }
    }
}
#define CAN_WRITE_TSR(v) model_write_tsr(v)
'''

def run(mutation=None):
    with tempfile.TemporaryDirectory(prefix="r5-", dir="build") as tmp:
        tmp = Path(tmp)
        changed_raw = raw
        changed_service = service
        sources = list(modules)
        if mutation == "ABRQ":
            changed_raw = changed_raw.replace("if (aborts) CAN_WRITE_TSR(aborts);", "(void)aborts;")
        if mutation == "STOP confirmation":
            bike = Path("src/bike_setup.c").read_text().replace(
                "if (ok && d && d[39] == 0u && s->stop_report && !s->start_pending)",
                "if (s->stop_sent)")
            mutated = tmp / "bike_setup.c"
            mutated.write_text(bike)
            sources[sources.index("src/bike_setup.c")] = str(mutated)
        if mutation == "foreground abort polling":
            changed_service = changed_service.replace(
                "dpc245_can_start_service(now,withdraw)", "((void)withdraw,DPC245_START_SENT)")
        if mutation == "write withdrawal":
            changed_service = changed_service.replace("if(write_frame) {", "if(write_frame && txn->kind==EVIST_TXN_CAL_START) {")
        if mutation == "START condition":
            changed_service = changed_service.replace("(tracked_kind==EVIST_TXN_CAL_START && !app->setup.safe)", "false")
        if mutation == "torque condition":
            changed_service = changed_service.replace("!dpc245_app_torque_safe(app,now)", "false")
        model = tmp / "model.c"
        model.write_text(prefix + changed_raw + changed_service + Path("tests/test_bike_setup_safety.c").read_text())
        exe = tmp / "safety.exe"
        command = [os.environ.get("HOST_CC", "gcc"), "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                   "-Wno-error=sign-compare", "-Wno-error=misleading-indentation", "-Iinclude", "-Iplatform/dpc245",
                   "-Iboards/dpc245_v3", str(model), *sources, "-o", str(exe)]
        compiled = subprocess.run(command, capture_output=True, text=True)
        assert compiled.returncode == 0, compiled.stderr
        result = subprocess.run([str(exe.resolve())], capture_output=True, text=True)
        if mutation:
            assert result.returncode != 0, f"SURVIVED: {mutation}"
            print(f"mutation DETECTED: {mutation}", flush=True)
        else:
            print(result.stdout, end="", flush=True)
            assert result.returncode == 0, result.stderr

if __name__ == "__main__":
    run()
    if "--mutations" in __import__("sys").argv:
        for mutation in ("STOP confirmation", "ABRQ", "foreground abort polling", "write withdrawal", "torque condition", "START condition"):
            run(mutation)
