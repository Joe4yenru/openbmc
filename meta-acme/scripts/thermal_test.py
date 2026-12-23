#!/usr/bin/env python3
"""End-to-end test of the acme-bmc thermal loop on QEMU.

Changes the Outlet temperature through QMP and checks PWM, RPM and alarms on
the guest's D-Bus through SSH. Start the image with run-qemu.sh and install
your SSH key first (ssh-copy-id -p 2222 root@localhost).

usage: thermal_test.py [--ssh "ssh -p 2222 root@localhost"] [--qmp SOCKET]
Exit code 0 if all cases pass.
"""

import argparse
import json
import shlex
import socket
import subprocess
import sys
import time

FANS = ("fan0", "fan1")
FAN_BUS = "xyz.openbmc_project.AcmeFanSim"
FAN_PATH = "/xyz/openbmc_project/sensors/fan_tach/"
TEMP_BUS = "xyz.openbmc_project.HwmonTempSensor"
TEMP_PATH = "/xyz/openbmc_project/sensors/temperature/Outlet"
VALUE = "xyz.openbmc_project.Sensor.Value"
CRITICAL = "xyz.openbmc_project.Sensor.Threshold.Critical"
PWM = "xyz.openbmc_project.Control.FanPwm"
FAULT = "com.acme.FanSim.Fault"
STATUS = "xyz.openbmc_project.State.Decorator.OperationalStatus"
TEMP_SERVICE = "xyz.openbmc_project.hwmontempsensor.service"

MAX_RPM = 12000
FAILSAFE_PWM = 255  # failsafePercent 100 in config.json


class Qmp:
    """QEMU's machine readable monitor."""

    def __init__(self, path):
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.settimeout(10)
        self.sock.connect(path)
        self.file = self.sock.makefile("rw")
        self.file.readline()  # greeting
        self.execute("qmp_capabilities")

    def execute(self, command, **arguments):
        request = {"execute": command, "arguments": arguments}
        self.file.write(json.dumps(request) + "\n")
        self.file.flush()
        while True:
            line = self.file.readline()
            if not line:
                raise RuntimeError("QEMU closed the QMP connection")
            reply = json.loads(line)
            if "error" in reply:
                raise RuntimeError(f"{command}: {reply['error']['desc']}")
            if "return" in reply:
                return reply["return"]
            # otherwise an asynchronous event: skip it

    def set_outlet(self, celsius):
        self.execute(
            "qom-set",
            path="/machine/peripheral/outlet",
            property="temperature",
            value=int(celsius * 1000),
        )


class Guest:
    """The BMC, accessed with busctl and systemctl over SSH."""

    def __init__(self, ssh):
        self.ssh = shlex.split(ssh)

    def run(self, *command):
        result = subprocess.run(
            self.ssh + [shlex.join(command)],
            capture_output=True,
            text=True,
            timeout=30,
        )
        if result.returncode != 0:
            raise RuntimeError(f"{shlex.join(command)}: {result.stderr.strip()}")
        return result.stdout

    def get(self, bus, path, interface, prop):
        out = self.run(
            "busctl", "--json=short", "get-property", bus, path, interface, prop
        )
        return json.loads(out)["data"]

    def outlet(self):
        return self.get(TEMP_BUS, TEMP_PATH, VALUE, "Value")

    def critical_alarm(self):
        return self.get(TEMP_BUS, TEMP_PATH, CRITICAL, "CriticalAlarmHigh")

    def pwm(self):
        return [self.get(FAN_BUS, FAN_PATH + f, PWM, "Target") for f in FANS]

    def rpm(self):
        return [self.get(FAN_BUS, FAN_PATH + f, VALUE, "Value") for f in FANS]

    def functional(self):
        return [
            self.get(FAN_BUS, FAN_PATH + f, STATUS, "Functional") for f in FANS
        ]

    def inject_fault(self, fan, enabled):
        self.run(
            "busctl", "set-property", FAN_BUS, FAN_PATH + fan, FAULT,
            "Enabled", "b", "true" if enabled else "false",
        )  # fmt: skip


def wait_for(what, read, accept, timeout=60, interval=1):
    """Poll read() until accept(value). The D-Bus objects come and go while
    services restart, so a failing read only counts at the deadline."""
    deadline = time.monotonic() + timeout
    while True:
        try:
            last = read()
            if accept(last):
                return last
        except RuntimeError as error:
            last = error
        if time.monotonic() > deadline:
            raise AssertionError(f"{what}: not within {timeout}s, last: {last}")
        time.sleep(interval)


def rpm_follows_pwm(state):
    pwm, rpm = state
    return all(abs(r - p / 255 * MAX_RPM) <= 100 for p, r in zip(pwm, rpm))


def settle(guest, qmp, celsius):
    """Set the temperature and return (pwm, rpm) once the loop is stable."""
    qmp.set_outlet(celsius)
    wait_for(
        f"Outlet reads {celsius}",
        guest.outlet,
        lambda value: abs(value - celsius) <= 1,
    )
    time.sleep(5)  # let swampd run a few cycles on the new value
    return wait_for(
        "RPM follows PWM", lambda: (guest.pwm(), guest.rpm()), rpm_follows_pwm
    )


def test_pwm_follows_temperature(guest, qmp):
    cold, _ = settle(guest, qmp, 30)
    hot, _ = settle(guest, qmp, 70)
    again, _ = settle(guest, qmp, 30)
    print(f"    PWM 30C={cold} 70C={hot} 30C={again}")
    assert all(h > c for h, c in zip(hot, cold)), "PWM did not rise"
    assert all(a < h for a, h in zip(again, hot)), "PWM did not fall back"
    assert all(h < FAILSAFE_PWM for h in hot), "zone is in failsafe, not in control"


def test_critical_alarm(guest, qmp):
    settle(guest, qmp, 30)
    assert guest.critical_alarm() is False, "alarm already set at 30C"
    qmp.set_outlet(85)
    wait_for("alarm set at 85C", guest.critical_alarm, lambda a: a is True)
    qmp.set_outlet(30)
    wait_for("alarm cleared at 30C", guest.critical_alarm, lambda a: a is False)


def test_failsafe_when_sensor_service_stops(guest, qmp):
    normal, _ = settle(guest, qmp, 30)
    assert max(normal) < FAILSAFE_PWM, "already at failsafe PWM"
    guest.run("systemctl", "stop", TEMP_SERVICE)
    try:
        wait_for(
            "failsafe PWM", guest.pwm, lambda p: all(v == FAILSAFE_PWM for v in p)
        )
    finally:
        guest.run("systemctl", "start", TEMP_SERVICE)
    wait_for("failsafe left", guest.pwm, lambda p: max(p) < FAILSAFE_PWM)


def test_fan_fault_is_identified(guest, qmp):
    settle(guest, qmp, 30)
    guest.inject_fault("fan1", True)
    try:
        wait_for("fan1 stopped", guest.rpm, lambda r: r[1] == 0 and r[0] > 0)
        assert guest.functional() == [True, False], "wrong fan reported"
    finally:
        guest.inject_fault("fan1", False)
    wait_for("fan1 recovered", guest.rpm, lambda r: r[1] > 0)
    assert guest.functional() == [True, True]


TESTS = (
    test_pwm_follows_temperature,
    test_critical_alarm,
    test_failsafe_when_sensor_service_stops,
    test_fan_fault_is_identified,
)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--ssh", default="ssh -p 2222 root@localhost")
    parser.add_argument("--qmp", default="/tmp/acme-bmc-qmp.sock")
    args = parser.parse_args()

    guest = Guest(args.ssh)
    qmp = Qmp(args.qmp)
    failed = 0
    for test in TESTS:
        print(f"RUN   {test.__name__}", flush=True)
        try:
            test(guest, qmp)
        except (AssertionError, RuntimeError) as error:
            failed += 1
            print(f"FAIL  {test.__name__}: {error}")
        else:
            print(f"PASS  {test.__name__}")
    print(f"{len(TESTS) - failed}/{len(TESTS)} passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
