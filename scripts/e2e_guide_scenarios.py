#!/usr/bin/env python3
"""Daemon end-to-end run against the fake Alpaca server (#142 Tier 1).

Starts scripts/fake_alpaca_camera.py and the guider daemon (phd2.bin, a console program run directly with a scratch
HOME and no X display, #115 S8.4), then drives the daemon over JSON-RPC the way Ara does. Four lanes run at once,
each with its own fake, daemon, instance and port, so the others should cost little wall time beside the main lane:

the main lane, on the plain fake (--instance, --fake-port, --work-dir):

  http-before    before the first frame, the HTTP data port (8080 + instance - 1): /api/frame.jpg 404 "no image
                 available", other paths, a POST and ../-style /api/capture names 404 "Not found" (N2)
  smoke          scripts/phd2_rpc_smoke.py with --fake-alpaca-url
  rpc-churn      once connected and looping, 200 JSON-RPC clients that send one request or 20 and close at once,
                 half with a reset: the daemon stays up and answers (#270)
  nr-at-schedule once connected, capture_single_frame with no noise reduction and set_noise_reduction
                 "3x3 Median" during the exposure: the saved frame is unfiltered, and the next one filtered (#210)
  http-frame     after a single frame, /api/frame.jpg: 200 image/jpeg with Content-Length and an ETag "f<N>", 304 on
                 a matching If-None-Match, a baseline JPEG of the frame's size with 3 components whose grey level
                 matches the frame's FITS through the display stretch, the fake's stars where it put them; a new ETag
                 on the next single frame (#259), rising while looping; /api/capture serving the file
                 save_image wrote, and 404 for ../-style names, a POST and a symlink out of the capture dir (N2)
  darks          build_dark_library (2 exposures x 2 frames) polled by get_dark_build_progress, build_defect_map_darks,
                 rebuild_defect_map, set_dark_library_enabled / set_defect_map_enabled on and off, each unloading the
                 other, and get_calibration_files_status through it all; a frame of another size (/fake/size) unloads
                 both with MyFrame::CheckDarkFrameGeometry's Alerts, and full size makes them compatible again (N3)
  cancel-darks   cancel_dark_build in an exposure (twice), in the second exposure group, before the first exposure,
                 between two, in the last frame, while the camera drops, with the clients that built and cancelled
                 gone, and on a camera that cannot abort: "dark build cancelled" each time, the calibration files and
                 the loaded library untouched, the camera idle, and frames, a loop and a new build after it
                 (openastro-ara#2321)
  exposure       set_exposure through each value of get_exposure_durations (the custom duration last), Auto (-1 and
                 any negative value) and refused values: the result, the GuideParamChange "Exposure" event of each
                 change and get_exposure after it (N5)
  calibrate      connect the Alpaca camera and mount, loop, find_star, guide with recalibrate true: a full
                 calibration, StartGuiding, a settle that ends in exactly one SettleDone with Status 0, then
                 guiding; the event order Ara consumes is checked on the way (design/API_CONTRACT.md)
  new-target     stop, slew the fake mount to another target, guide with recalibrate true: a second full
                 calibration, made at the new Dec
  history        while guiding, get_guide_history's points match the GuideStep events: each "t" an integer
                 millisecond UTC time within 0.2 s of its GuideStep's Timestamp, and "ra_dir" / "dec_dir" the
                 first letter of RADirection / DECDirection ("E", "W", "N", "S"), or "" with no pulse (#133)
  frame-drop     while guiding, the camera fails 1 frame, then 2 in a row, with Alpaca 1280: each one is a
                 StarLost and guiding goes on (#136)
  subframes      while guiding with set_use_subframes true, the camera reads out only the star's region; clouds lose
                 the star, the camera goes back to the full frame and guiding goes on, also when the camera fails a
                 region setting on the way; then, looping, the star is deselected and find_star finds it (#347)

the physics lane, on a fake with a 37 deg camera, RA moving cos(Dec) as far, 800 ms of Dec backlash, a drift and
RA periodic error in simulated time, seeing and per-frame noise (PHYSICS_FAKE_ARGS; instance and fake port + 1,
<work-dir>/physics), one calibration for all of them:

  truth          slew to Dec 60, guide with recalibrate true: get_calibration_data's xAngle/yAngle within 2 deg of
                 the fake's /fake/truth and xRate/yRate within 5 %
  dither         dither 3 px with a settle: the event order, exactly one SettleDone with Status 0, the lock moving
                 by the dither mapped through the true camera angles (as a vector), the GuideSteps starting the
                 lock's move away from the new lock and corrected to within the settle pixels, and the true star
                 following the lock
  edge dithers   six 5 px dithers with the lock in the frame's corner (#358): GuidingDithered and the guide log give the
                 dither as made, mirrored or not
  many dithers   60 random 3 px dithers in a row (#358): their sum, and with it the lock, stays within 9 px of the start
                 on both axes
  clouds         /fake/clouds hides the stars for 5 frames: 5 StarLost, each "Star lost - low SNR" or "Star lost -
                 low mass" (no star found), LostLock or Guiding meanwhile, guiding not stopped, and GuideSteps
                 again from the first clear frame
  thin-cloud     /fake/clouds dims the star to a sixth for 70 frames, hides it for 5, then clears (#342): no StarLost
                 "mass changed" after it; a brighter star that appears 10 px away is rejected with that
  one-way-dec    Dec guide mode South (the one correcting the fake's drift), the star moved 3 px the way only North
                 pulses correct, guide without recalibration: Status 0 with North pulses against the mode, and no
                 North pulse after a South one
  backlash       guiding_assistant_start with measure_backlash: the fake's 800 ms within three of the reported
                 sigmas, "valid", and recommended. Again with the Dec axis sticking late in the South moves, after the
                 steps the backlash is read from: the trial pulse misses, and the result is "aborted" with no value
                 and nothing to apply (#350)

and the gear and faults lanes of scripts/e2e_equipment_scenarios.py (instance and fake port + 2 and + 3,
<work-dir>/gear and <work-dir>/faults; see its docstring): connect side effects, the #139 latch, auto-connect and the
#104 retry; camera and mount faults, the #105 reconnect, the Guiding Assistant and its restore.

Then each lane shuts its daemon down over RPC. A lane fails on a failed check, on the daemon exiting before the
shutdown or with a non-zero status, and on any AddressSanitizer / UndefinedBehaviorSanitizer report in the daemon's
output; the run fails when any lane does. Everything it collects (the daemon's stdout/stderr and debug log, the
fake's log, the smoke output, every event received) is left in --work-dir (each child lane's in its own subdir).

    python3 scripts/e2e_guide_scenarios.py --phd2 build-asan/phd2.bin --work-dir /tmp/e2e
    python3 scripts/e2e_guide_scenarios.py --lane physics ...   # one lane only
    python3 scripts/e2e_guide_scenarios.py --child-lanes gear ...   # the main lane and the gear lane
"""
import argparse
import glob
import hashlib
import json
import math
import os
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
import traceback
import urllib.parse
import urllib.request

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# The sanitizer settings the run uses unless the caller's environment already sets them. halt_on_error makes the
# first report fatal, so it cannot scroll past unnoticed; print_stacktrace gives UBSan reports a stack.
# detect_leaks=0: LeakSanitizer runs at exit and reports the allocations wxWidgets/GTK and the inherited PHD2
# singletons never free (they live until the process ends, by design), so a leak check would fail every run on
# memory that is not a bug; the use-after-free, overflow and UB checks stay on.
SANITIZER_ENV = {
    "ASAN_OPTIONS": "halt_on_error=1:abort_on_error=1:detect_leaks=0:print_stacktrace=1",
    "UBSAN_OPTIONS": "halt_on_error=1:abort_on_error=1:print_stacktrace=1",
}
# Known findings in code this run does not change, each reported; always added to UBSAN_OPTIONS.
UBSAN_SUPPRESSIONS = os.path.join(REPO, "scripts", "e2e_ubsan.supp")
# What a sanitizer report starts with, in the daemon's output.
SANITIZER_REPORT = re.compile(r"ERROR: AddressSanitizer|runtime error:|SUMMARY: (Address|UndefinedBehavior)Sanitizer")

# The events of a guide request that design/API_CONTRACT.md documents the order of.
CONTRACT_EVENTS = (
    "StartCalibration", "Calibrating", "CalibrationComplete", "CalibrationFailed", "StartGuiding", "SettleBegin",
    "Settling", "SettleDone", "GuideStep", "GuidingStopped", "StarLost",
)


class Failure(Exception):
    pass


class RunTimeout(Exception):
    """The whole-run timeout. step() re-raises it, so the run ends and goes to teardown."""


def expect(cond, msg):
    if not cond:
        raise Failure(msg)


# --display and --auto-display-from are still accepted, so older command lines work, and ignored: the daemon is a
# console program that needs no X display since #115 S8.2, and these scripts no longer start xvfb-run (S8.4)
DISPLAY_IGNORED = "none"


class Daemon:
    """The daemon, run directly in its own process group, with its output in a file."""

    def __init__(self, args, work, log_name="phd2.out", wrap=(), extra_args=()):
        """`log_name` is the output file in `work`; `wrap` goes in front of the daemon's command line (strace), and
        `extra_args` after it (`-l <file>`, `-R`)."""
        self.home = os.path.join(work, "home")
        os.makedirs(self.home, exist_ok=True)
        self.log_path = os.path.join(work, log_name)
        env = dict(os.environ, HOME=self.home)
        for k, v in SANITIZER_ENV.items():
            env.setdefault(k, v)
        env["UBSAN_OPTIONS"] += f":suppressions={UBSAN_SUPPRESSIONS}"
        # no X display: a GUI dependency coming back fails here instead of hiding behind an Xvfb
        env.pop("DISPLAY", None)
        env.pop("WAYLAND_DISPLAY", None)
        cmd = [*wrap, os.path.abspath(args.phd2), "-i", str(args.instance), *extra_args]
        self.log = open(self.log_path, "wb")
        print(f"e2e: starting {' '.join(cmd)} (HOME={self.home})", flush=True)
        self.proc = subprocess.Popen(cmd, env=env, stdout=self.log, stderr=subprocess.STDOUT, start_new_session=True)

    def exited(self):
        return self.proc.poll() is not None

    def check_alive(self):
        if self.exited():
            raise Failure(f"the daemon exited (status {self.proc.returncode}) while the run was going on")

    def wait(self, timeout):
        try:
            return self.proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            return None

    def kill(self):
        """Stop the daemon (and a wrapper such as strace: one process group)."""
        if self.exited():
            return
        for sig, wait_s in ((signal.SIGTERM, 15), (signal.SIGKILL, 5)):
            try:
                os.killpg(self.proc.pid, sig)
            except ProcessLookupError:
                return
            if self.wait(wait_s) is not None:
                return

    def sanitizer_reports(self):
        self.log.flush()
        with open(self.log_path, "rb") as f:
            text = f.read().decode("utf-8", errors="replace")
        return [line for line in text.splitlines() if SANITIZER_REPORT.search(line)]


class Fake:
    """scripts/fake_alpaca_camera.py and its control endpoints."""

    def __init__(self, port, work, extra_args=(), log_name="fake_alpaca.log"):
        """`log_name` is the output file in `work`: a fake started again on the same port takes another one."""
        self.host, self.port = "127.0.0.1", port
        self.url = f"http://{self.host}:{port}"
        self.log = open(os.path.join(work, log_name), "wb")
        cmd = [sys.executable, os.path.join(REPO, "scripts", "fake_alpaca_camera.py"), "--host", self.host,
               "--port", str(port), *extra_args]
        print(f"e2e: starting {' '.join(cmd)}", flush=True)
        self.proc = subprocess.Popen(cmd, stdout=self.log, stderr=subprocess.STDOUT)
        deadline = time.time() + 30
        while True:
            try:
                self.request("GET", "/fake/state")
                return
            except OSError:
                if self.proc.poll() is not None or time.time() > deadline:
                    raise Failure(f"the fake Alpaca server did not start on port {port}")
                time.sleep(0.2)

    def request(self, method, path, data=None):
        body = urllib.parse.urlencode(data).encode() if data is not None else None
        req = urllib.request.Request(self.url + path, data=body, method=method)
        with urllib.request.urlopen(req, timeout=10) as r:
            return json.loads(r.read().decode())

    def inject(self, call, error, count, message):
        return self.request("PUT", "/fake/inject", {"call": call, "error": error, "count": count, "message": message})

    def truth(self):
        """GET /fake/truth: the camera angle, rates, backlash, drift and PE the guider should measure."""
        return self.request("GET", "/fake/truth")

    def clouds(self, frames, dim):
        return self.request("PUT", "/fake/clouds", {"frames": frames, "dim": dim})

    def dec_stick(self, ms):
        return self.request("PUT", "/fake/dec_stick", {"ms": ms})

    def telescope(self, prop):
        return self.request("GET", f"/api/v1/telescope/0/{prop}")["Value"]

    def camera(self, prop):
        return self.request("GET", f"/api/v1/camera/0/{prop}")["Value"]

    def slew(self, ra_hours, dec_deg):
        """Move the mount the way Ara does for a new target: straight to the Alpaca telescope, not via the guider."""
        self.request("PUT", "/api/v1/telescope/0/slewtocoordinatesasync",
                     {"RightAscension": ra_hours, "Declination": dec_deg, "ClientID": 1, "ClientTransactionID": 1})
        return self.request("GET", "/api/v1/telescope/0/declination")["Value"]

    def stop(self):
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()


class Client:
    """A JSON-RPC connection on the daemon's :4400 port. A reader thread files the responses by id and records
    every event, in order, with its arrival time (and appends it to events.jsonl)."""

    def __init__(self, port, daemon, events_path, connect_timeout):
        self.daemon = daemon
        deadline = time.time() + connect_timeout
        while True:
            daemon.check_alive()
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError:
                if time.time() > deadline:
                    raise Failure(f"the daemon's JSON-RPC port {port} did not open within {connect_timeout} s")
                time.sleep(0.5)
        self.sock.settimeout(None)
        self.events = []
        self.responses = {}
        self.cv = threading.Condition()
        self.closed = False
        self.next_id = 1
        self.events_file = open(events_path, "a")
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        try:
            for line in self.sock.makefile("rb"):
                msg = json.loads(line.decode("utf-8", errors="replace"))
                with self.cv:
                    if isinstance(msg, dict) and "Event" in msg:
                        msg["_t"] = time.time()
                        self.events.append(msg)
                        self.events_file.write(json.dumps(msg) + "\n")
                        self.events_file.flush()
                    elif isinstance(msg, dict):
                        self.responses[msg.get("id")] = msg
                    self.cv.notify_all()
        except (OSError, ValueError):
            pass
        with self.cv:
            self.closed = True
            self.cv.notify_all()

    def request(self, method, params=None, timeout=30):
        with self.cv:
            req_id = self.next_id
            self.next_id += 1
        req = {"jsonrpc": "2.0", "method": method, "id": req_id}
        if params is not None:
            req["params"] = params
        self.sock.sendall((json.dumps(req) + "\n").encode())
        deadline = time.time() + timeout
        with self.cv:
            while req_id not in self.responses:
                if self.closed:
                    self.daemon.check_alive()
                    raise Failure(f"the connection closed while waiting for {method}")
                left = deadline - time.time()
                if left <= 0:
                    raise Failure(f"no response to {method} within {timeout} s")
                self.cv.wait(min(left, 1.0))
            return self.responses.pop(req_id)

    def call(self, method, params=None, timeout=30):
        msg = self.request(method, params, timeout)
        if msg.get("error"):
            raise Failure(f"{method} failed: {msg['error']}")
        return msg.get("result")

    def mark(self):
        """The index of the next event; pass it to wait_events/events_since."""
        with self.cv:
            return len(self.events)

    def events_since(self, start, names=None):
        with self.cv:
            evs = self.events[start:]
        return [e for e in evs if names is None or e["Event"] in names]

    def wait_events(self, start, name, count=1, timeout=60, abort_on=()):
        """Wait until `count` events called `name` arrived since `start`; fail at once on an event in abort_on."""
        deadline = time.time() + timeout
        while True:
            evs = self.events_since(start)
            bad = [e for e in evs if e["Event"] in abort_on]
            if bad:
                raise Failure(f"{bad[0]['Event']} while waiting for {name}: {strip(bad[0])}")
            got = [e for e in evs if e["Event"] == name]
            if len(got) >= count:
                return got
            self.daemon.check_alive()
            expect(not self.closed, f"the connection closed while waiting for {name}")
            expect(time.time() < deadline, f"{len(got)} of {count} {name} events within {timeout} s")
            with self.cv:
                self.cv.wait(0.5)

    def wait_state(self, want, timeout=60):
        deadline = time.time() + timeout
        while True:
            state = self.call("get_app_state")
            if state == want:
                return
            expect(time.time() < deadline, f"app state {state}, expected {want} within {timeout} s")
            time.sleep(0.25)

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass
        self.events_file.close()


def strip(ev):
    return {k: v for k, v in ev.items() if k not in ("Timestamp", "Host", "Inst", "_t")}


SETTLE = {"pixels": 1.5, "time": 2, "timeout": 90}

# The physics lane's fake (#142): a camera at 37 deg, RA moving cos(Dec) as far, Dec backlash, a drift and RA
# periodic error in simulated time, seeing and a new noise background each frame; ImageBytes frames keep the
# fake's CPU low while the main lane runs beside it.
PHYSICS_CAMERA_ANGLE_DEG = 37.0
PHYSICS_DEC = 60.0
PHYSICS_SEEING_PX = 0.15
PHYSICS_FAKE_ARGS = (
    "--imagebytes", "--camera-angle", str(PHYSICS_CAMERA_ANGLE_DEG), "--cos-dec", "--dec-backlash-ms", "800",
    "--sim-drift", "0.2,0.3", "--pe-px", "0.3", "--pe-period-s", "300", "--seeing-px", str(PHYSICS_SEEING_PX),
    "--frame-noise", "--pier-flip", "--seed", "142",
)
# The physics calibration takes more steps than the plain fake's (cos(Dec) slows the RA legs, the backlash adds
# Dec steps): about 1.4 times as long, so its lane waits that much longer for CalibrationComplete.
PHYSICS_CALIBRATION_TIMEOUT_FACTOR = 1.5
TRUTH_ANGLE_DEG = 2.0  # calibration angles within this of the truth
TRUTH_RATE_FRACTION = 0.05  # calibration rates within this fraction of the truth
DITHER_AMOUNT = 3
TRUE_STAR_PX = 0.75  # the true star's move within this of the lock's, after a dither settled
BACKLASH_SAMPLING_S = 60  # the Guiding Assistant's drift, which the backlash measurement takes off, from this long
BACKLASH_STICK_MS = 2000  # the Dec axis sticks for this much pulse time during the South moves
CLOUD_FRAMES = 5
ONE_WAY_START_PX = 3.0  # the star's offset on the side a one-direction Dec mode does not correct
ONE_WAY_STEPS_AFTER = 8  # GuideSteps after the settle in which the mode's own direction must not reverse
# a thick cloud: the guide star (40000 ADU) peaks at 0.04 ADU against the fake's 15 ADU noise, so the frame is
# noise only. (At 1000 the star peaks at 40 ADU and is still found at SNR 9-12 on about a third of the frames,
# which only the guider's mass-change check turns into a StarLost.)
CLOUD_DIM = 1e6
# What a frame with no star reads as (src/star.h FindResult, src/guider_multistar.cpp StarStatusStr): the
# smoothed peak of pure noise stays under the 3-sigma threshold, so the SNR is capped under 3 (low SNR), or no
# pixel at all is over the threshold (low mass). Not "mass changed" (7), which needs a star found, and not a
# camera error, which has no ErrorCode.
NO_STAR_ERRORS = {2: "Star lost - low SNR", 3: "Star lost - low mass"}
MASS_CHANGED = 7
# dithers with the lock in the frame's corner (#358): a random one leaves the frame there three times in four
MANY_DITHERS = 60  # without the limit their sum passes it in about 98 of 100 runs
DITHER_LIMIT = 3  # times the amount, DitherOffset::MAX_AMOUNTS
EDGE_DITHERS = 6
# thin cloud (#342): the star stays visible, for over half of the mass check's 45 s window
THIN_CLOUD_FRAMES = 70
THIN_CLOUD_DIM = 6
NEIGHBOUR_FLUX = 120000
# the abort list of a guide request that must succeed
GUIDE_FAILURES = ("CalibrationFailed", "GuidingStopped", "LoopingExposuresStopped", "EquipmentDisconnected")


def check_guide_request_order(evs):
    """The event order of one `guide` request with recalibrate true, as design/API_CONTRACT.md documents it:
    StartCalibration, Calibrating..., CalibrationComplete, StartGuiding, SettleBegin, then Settling and GuideStep
    events until exactly one SettleDone, then GuideStep events."""
    names = [e["Event"] for e in evs if e["Event"] in CONTRACT_EVENTS]
    seq = " ".join(names) + " "
    pattern = (r"StartCalibration (Calibrating )+CalibrationComplete StartGuiding SettleBegin "
               r"((Settling|GuideStep) )*SettleDone (GuideStep )*")
    expect(re.fullmatch(pattern, seq), f"event order does not match the contract: {seq.strip()}")
    expect(names.count("SettleDone") == 1, f"{names.count('SettleDone')} SettleDone events for one guide request")
    return names


def guide_with_recalibration(cli, guide_steps_after, timeout):
    """Run one `guide` with recalibrate true to a settled guider and `guide_steps_after` GuideSteps past the
    SettleDone. Returns (the request's events, the SettleDone)."""
    start = cli.mark()
    expect(cli.call("guide", {"settle": SETTLE, "recalibrate": True}) == 0, "guide did not return 0")
    cli.wait_events(start, "StartCalibration", timeout=60, abort_on=GUIDE_FAILURES)
    cli.wait_events(start, "CalibrationComplete", timeout=timeout, abort_on=GUIDE_FAILURES)
    done = cli.wait_events(start, "SettleDone", timeout=SETTLE["timeout"] + 30, abort_on=GUIDE_FAILURES)[0]
    expect(done.get("Status") == 0, f"SettleDone {strip(done)}, expected Status 0")
    expect(not done.get("Error"), f"SettleDone has an error: {strip(done)}")
    expect(done.get("DroppedFrames") == 0, f"SettleDone dropped frames: {strip(done)}")
    after = cli.events_since(start).index(done) + start + 1
    cli.wait_events(after, "GuideStep", count=guide_steps_after, timeout=60, abort_on=GUIDE_FAILURES)
    evs = cli.events_since(start)
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the settle")
    return evs, done


def calibration_summary(evs):
    """Calibrating steps per leg, by the event's "dir": West, East, Backlash, North, South or NudgeSouth.

    Not by "State", which is the translatable status message ("Clearing backlash step 1")."""
    legs = {}
    for e in evs:
        if e["Event"] == "Calibrating":
            leg = str(e.get("dir"))
            legs[leg] = legs.get(leg, 0) + 1
    return legs


def check_full_calibration(evs):
    """One full calibration: StartCalibration, the West, East, North and South legs, CalibrationComplete."""
    names = [e["Event"] for e in evs]
    expect(names.count("StartCalibration") == 1, f"{names.count('StartCalibration')} StartCalibration events")
    expect(names.count("CalibrationComplete") == 1, f"{names.count('CalibrationComplete')} CalibrationComplete")
    legs = calibration_summary(evs)
    for leg in ("West", "East", "North", "South"):
        expect(legs.get(leg, 0) > 0, f"no {leg} calibration steps: {legs}")
    return legs


def loop_and_find_star(cli):
    """loop, then find_star: the star the guide request calibrates on. Returns its position."""
    start = cli.mark()
    expect(cli.call("loop") == 0, "loop did not return 0")
    cli.wait_events(start, "LoopingExposures", count=3, timeout=60, abort_on=("LoopingExposuresStopped",))
    pos = cli.call("find_star")
    expect(isinstance(pos, list) and len(pos) == 2, f"find_star returned {pos}")
    cli.wait_events(start, "StarSelected", timeout=30)
    return pos


def scenario_calibrate_and_guide(cli, args):
    pos = loop_and_find_star(cli)

    evs, done = guide_with_recalibration(cli, args.guide_steps, args.calibration_timeout)
    legs = check_full_calibration(evs)
    names = check_guide_request_order(evs)
    cal = cli.call("get_calibration_data", {"which": "Mount"})
    expect(cal.get("calibrated") is True, f"not calibrated: {cal}")
    return (f"star at {pos}, calibration steps {legs}, settled in {done.get('TotalFrames')} frames, "
            f"{names.count('GuideStep')} GuideSteps; event order ok")


def scenario_new_target(cli, fake, args):
    """Ara's new-target sequence: stop guiding, slew, guide with recalibrate true. The guider calibrates again."""
    before = cli.call("get_calibration_data", {"which": "Mount"})
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    dec = fake.slew(15.5, 50.0)
    expect(abs(dec - 50.0) < 1e-6, f"the fake mount reads Dec {dec} after the slew")

    evs, done = guide_with_recalibration(cli, args.guide_steps, args.calibration_timeout)
    legs = check_full_calibration(evs)
    check_guide_request_order(evs)
    after = cli.call("get_calibration_data", {"which": "Mount"})
    expect(after.get("calibrated") is True, f"not calibrated: {after}")
    expect(abs(after.get("declination", 0) - 50.0) < 0.5,
           f"calibration declination {after.get('declination')}, expected 50 "
           f"(before the slew {before.get('declination')})")
    # the plain fake's sideofpier reads 0, pierEast; the calibration records it (#189)
    expect(after.get("pierSide") == "East", f"calibration pierSide {after.get('pierSide', '(missing)')!r}, "
                                            "expected 'East'")
    total = sum(1 for e in cli.events_since(0) if e["Event"] == "StartCalibration")
    expect(total >= 2, f"{total} StartCalibration events since connect, expected a second calibration")
    return (f"second calibration at Dec {after.get('declination')} (was {before.get('declination')}), "
            f"steps {legs}, settled in {done.get('TotalFrames')} frames")


def scenario_guide_history(cli):
    """#133: while guiding, each get_guide_history point is the GuideStep event taken at the same moment: "t" an
    integer millisecond UTC time within 0.2 s of the event's Timestamp (the guide exposure is 500 ms), "ra_dur" /
    "dec_dur" the event's RADuration / DECDuration (0 when absent), and "ra_dir" / "dec_dir" the first letter of
    its RADirection / DECDirection, or "" when the axis had no pulse."""
    expect(cli.call("get_app_state") == "Guiding", "not guiding before get_guide_history")
    hist = cli.call("get_guide_history", {"max_points": 400})
    points = hist.get("points") or []
    expect(len(points) >= 5, f"{len(points)} guide history points while guiding")
    steps = cli.events_since(0, ("GuideStep",))
    pulses = 0
    last_t = None
    for i, p in enumerate(points):
        t = p.get("t")
        expect(isinstance(t, int) and not isinstance(t, bool), f"point {i}: t {t!r} is not an integer: {p}")
        expect(last_t is None or t > last_t, f"point {i}: t {t} is not after the point before ({last_t})")
        last_t = t
        near = [e for e in steps if abs(e["Timestamp"] * 1000 - t) <= 200]
        expect(len(near) == 1, f"point {i} (t {t}): {len(near)} GuideStep events within 0.2 s, expected 1")
        ev = near[0]
        for axis, dur_key, dir_key in (("ra", "RADuration", "RADirection"), ("dec", "DECDuration", "DECDirection")):
            dur = ev.get(dur_key, 0)
            want = ev[dir_key][0] if dur > 0 else ""
            expect(p.get(f"{axis}_dur") == dur, f"point {i}: {axis}_dur {p.get(f'{axis}_dur')}, its GuideStep "
                   f"{dur_key} {dur}: {p} vs {strip(ev)}")
            expect(p.get(f"{axis}_dir") == want, f"point {i}: {axis}_dir {p.get(f'{axis}_dir')!r}, expected "
                   f"{want!r} from its GuideStep: {p} vs {strip(ev)}")
            pulses += 1 if want else 0
    expect(pulses > 0, f"no point in {len(points)} has a pulse direction")
    return f"{len(points)} points match their GuideStep events, {pulses} pulse directions"


def scenario_frame_drops(cli, fake, args):
    """#136: while guiding, 1 and then 2 frames in a row that fail with Alpaca 1280 are each a StarLost, and
    guiding goes on. A good frame between them starts a new count."""
    expect(cli.call("get_app_state") == "Guiding", "not guiding before the frame drops")
    results = []
    for drops in (1, 2):
        start = cli.mark()
        fake.inject("imagearray", 1280, drops, f"e2e injected acquisition failure x{drops}")
        lost = cli.wait_events(start, "StarLost", count=drops, timeout=60, abort_on=GUIDE_FAILURES)
        for e in lost:
            expect("1280" in str(e.get("Status", "")), f"StarLost without the Alpaca 1280 reason: {strip(e)}")
        last_lost = cli.events_since(start).index(lost[-1]) + start + 1
        cli.wait_events(last_lost, "GuideStep", count=3, timeout=60, abort_on=GUIDE_FAILURES)
        lost_now = cli.events_since(start, ("StarLost",))
        expect(len(lost_now) == drops, f"{len(lost_now)} StarLost events for {drops} dropped frames")
        expect(cli.call("get_app_state") == "Guiding", f"not guiding after {drops} dropped frames")
        results.append(f"{drops} drop(s): {len(lost_now)} StarLost, guiding")
    return "; ".join(results)


SUBFRAME_CLOUD_FRAMES = 3


def scenario_subframe_star_lost(cli, fake):
    """#347: with subframes on, a lost star sends the camera back to the full frame, and the star is found again.
    First while guiding, once with every region setting working and once with NumX failing on the way back, which
    fails that one frame; then looping, with the star deselected and find_star (the case of the report)."""
    full = [0, 0, *FAKE_SIZE]

    def region():
        return [fake.camera(prop) for prop in ("startx", "starty", "numx", "numy")]

    def wait_region(small, what):
        deadline = time.time() + 30
        while (region()[2] < FAKE_SIZE[0] / 2) != small:
            expect(time.time() < deadline, f"{what}: the camera's region is still {region()} after 30 s")
            time.sleep(0.1)
        return region()

    def lose_and_recover(what, before=lambda: None):
        """Clouds while guiding on a subframe: a StarLost each frame, then GuideSteps on a subframe again."""
        wait_region(True, what)
        start = cli.mark()
        before()
        fake.clouds(SUBFRAME_CLOUD_FRAMES, CLOUD_DIM)
        lost = cli.wait_events(start, "StarLost", count=SUBFRAME_CLOUD_FRAMES, timeout=60,
                               abort_on=GUIDE_FAILURES)
        expect(region() == full, f"{what}: the camera's region with the star lost is {region()}, not {full}")
        last_lost = cli.events_since(start).index(lost[-1]) + start + 1
        cli.wait_events(last_lost, "GuideStep", count=3, timeout=30, abort_on=GUIDE_FAILURES)
        lost_now = cli.events_since(start, ("StarLost",))
        expect(len(lost_now) == SUBFRAME_CLOUD_FRAMES,
               f"{what}: {len(lost_now)} StarLost for {SUBFRAME_CLOUD_FRAMES} clouded frames")
        expect(cli.call("get_camera_frame_size") == list(FAKE_SIZE),
               f"{what}: frame size {cli.call('get_camera_frame_size')}")
        return lost_now, wait_region(True, what)

    expect(cli.call("get_app_state") == "Guiding", "not guiding before the subframes")
    cli.call("set_use_subframes", {"enabled": True})
    try:
        _, box = lose_and_recover("clouds")

        # The next NumX is the one of the first full frame, on the second clouded frame: it fails, so the camera
        # still has the small width. That frame is dropped, not taken as the full size, and the next one is full.
        # (The subframe stays at the lock position while guiding, so no NumX is sent before the star is lost.)
        lost, _ = lose_and_recover("clouds with NumX failing",
                                   before=lambda: fake.inject("numx", 1280, 1, "e2e region failure"))
        failed = ["e2e region failure" in e.get("Status", "") for e in lost]
        expect(failed == [False, True, False], f"the StarLost with NumX failing once: {[strip(e) for e in lost]}")

        cli.call("stop_capture")
        cli.wait_state("Stopped", 30)
        expect(cli.call("loop") == 0, "loop did not return 0")  # the star is still selected
        wait_region(True, "looping")
        cli.call("deselect_star")
        wait_region(False, "star deselected")
        pos = loop_and_find_star(cli)
        expect(cli.call("get_camera_frame_size") == list(FAKE_SIZE), "the frame size changed")
    finally:
        cli.call("set_use_subframes", {"enabled": False})
    return f"region {box} while guiding, {full} with the star lost; found again at {pos}"


# #210: a single frame long enough to change the noise reduction while it is exposed (the camera sleeps all but the
# last 100 ms of it before polling imageready), and when to change it
NR_EXPOSURE_MS = 4000
NR_CHANGE_AFTER_S = 1.5
# the fake's background is Gaussian, sigma 15 ADU; a 3x3 median leaves about 6 of it. A frame is filtered when its
# robust background sigma is under this
NR_FILTERED_SIGMA = 11.0


def read_fits_u16(path):
    """The pixels of a 2-D 16-bit FITS file as written by usImage::Save (BITPIX 16, BZERO 32768), as a numpy
    array [y][x]."""
    with open(path, "rb") as f:
        return fits_u16_from_bytes(f.read(), path)


def background_sigma(pixels):
    """A robust sigma of the frame: 1.4826 x the median absolute deviation, which the few star pixels don't move."""
    import numpy as np

    med = np.median(pixels)
    return 1.4826 * float(np.median(np.abs(pixels - med)))


def single_frame_sigma(cli, during=None):
    """capture_single_frame {save: true}, `during` (if given) called NR_CHANGE_AFTER_S into the exposure; returns
    the saved frame's background sigma."""
    expect(cli.call("get_app_state") == "Stopped", "capture is not stopped before the single frame")
    start = cli.mark()
    cli.call("capture_single_frame", {"exposure": NR_EXPOSURE_MS, "save": True})
    if during is not None:
        time.sleep(NR_CHANGE_AFTER_S)
        during()
    done = cli.wait_events(start, "SingleFrameComplete", timeout=60)[0]
    expect(done.get("Success") is True and done.get("Path"), f"the single frame failed: {strip(done)}")
    return background_sigma(read_fits_u16(done["Path"]))


def scenario_noise_reduction_at_schedule(cli):
    """#210: the worker thread applies the noise reduction that was in effect when the frame was scheduled, carried
    with the exposure request. set_noise_reduction during the exposure takes effect from the next frame; the
    worker used to read the method from MyFrame after the capture, unsynchronized, and filter the frame in flight
    with the new one."""
    cli.call("set_noise_reduction", {"method": "None"})
    try:
        sigma_changed = single_frame_sigma(
            cli, lambda: cli.call("set_noise_reduction", {"method": "3x3 Median"}))
        expect(cli.call("get_noise_reduction") == "3x3 Median", "set_noise_reduction did not take")
        # the next frame is scheduled with the median, and comes back filtered: the measure tells them apart
        sigma_median = single_frame_sigma(cli)
    finally:
        cli.call("set_noise_reduction", {"method": "None"})
    expect(sigma_median < NR_FILTERED_SIGMA,
           f"a frame scheduled with the 3x3 median came back unfiltered: background sigma {sigma_median:.1f} ADU")
    expect(sigma_changed >= NR_FILTERED_SIGMA,
           f"a frame scheduled with no noise reduction came back filtered by the 3x3 median set "
           f"{NR_CHANGE_AFTER_S:g} s into its {NR_EXPOSURE_MS} ms exposure: background sigma {sigma_changed:.1f} ADU "
           f"(the next frame, scheduled with the median: {sigma_median:.1f})")
    return (f"none at schedule, median set during the exposure: sigma {sigma_changed:.1f} ADU (unfiltered); "
            f"next frame with the median: {sigma_median:.1f}")


def http_request(port, path, headers=None, method="GET", timeout=30):
    """One raw HTTP/1.1 request on the daemon's data port (8080 + instance - 1), the path sent byte for byte (no
    client-side ../ or %-escape normalising, so the traversal guard sees what a hostile client sends), sent at
    once after the connect, as every HTTP client does (#258). Returns (status, {lower-case header name: value},
    body)."""
    lines = [f"{method} {path} HTTP/1.1", "Host: 127.0.0.1", "Connection: close"]
    lines += [f"{k}: {v}" for k, v in (headers or {}).items()]
    raw = b""
    with socket.create_connection(("127.0.0.1", port), timeout=timeout) as s:
        s.sendall(("\r\n".join(lines) + "\r\n\r\n").encode("latin-1"))
        status, hdrs, body_at = None, {}, None
        while True:
            chunk = s.recv(65536)
            if chunk:
                raw += chunk
            if body_at is None and b"\r\n\r\n" in raw:
                head, _, _ = raw.partition(b"\r\n\r\n")
                body_at = len(head) + 4
                status_line, *header_lines = head.decode("latin-1").split("\r\n")
                status = int(status_line.split()[1])
                for line in header_lines:
                    k, _, v = line.partition(":")
                    hdrs[k.strip().lower()] = v.strip()
            if body_at is not None:
                # a 304 has no body; otherwise stop at Content-Length rather than wait for the close
                if status == 304 or ("content-length" in hdrs and len(raw) - body_at >= int(hdrs["content-length"])):
                    break
            if not chunk:
                break
    expect(body_at is not None, f"GET {path}: no complete HTTP response header in {raw[:200]!r}")
    return status, hdrs, raw[body_at:]


def jpeg_segments(data):
    """The JPEG's header segments up to its first SOS: [(marker, payload)], and the offset of the scan data."""
    expect(data[:2] == b"\xff\xd8", f"not a JPEG: starts {data[:4]!r}")
    segs, i = [], 2
    while True:
        expect(i + 4 <= len(data) and data[i] == 0xFF, f"JPEG: no marker at byte {i}")
        while data[i] == 0xFF:
            i += 1
        marker = data[i]
        i += 1
        if marker == 0xD8 or 0xD0 <= marker <= 0xD7:
            continue
        length = int.from_bytes(data[i:i + 2], "big")
        segs.append((marker, data[i + 2:i + length]))
        i += length
        if marker == 0xDA:
            return segs, i


def jpeg_sof(data):
    """The JPEG's frame header, stdlib only: {"marker", "precision", "height", "width", "components": [(id, h, v,
    table)]}. Fails unless it is a single SOF."""
    segs, _ = jpeg_segments(data)
    sofs = [(m, p) for m, p in segs if 0xC0 <= m <= 0xCF and m not in (0xC4, 0xC8, 0xCC)]
    expect(len(sofs) == 1, f"JPEG: {len(sofs)} SOF segments")
    marker, p = sofs[0]
    n = p[5]
    comps = [(p[6 + 3 * k], p[7 + 3 * k] >> 4, p[7 + 3 * k] & 15, p[8 + 3 * k]) for k in range(n)]
    return {"marker": marker, "precision": p[0], "height": int.from_bytes(p[1:3], "big"),
            "width": int.from_bytes(p[3:5], "big"), "components": comps}


JPEG_ZIGZAG = (
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21,
    28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61,
    54, 47, 55, 62, 63,
)


def jpeg_decode_luma(data):
    """The first component (Y) of a baseline (SOF0) Huffman JPEG as a numpy uint8 array [y][x]: a small decoder
    so the check needs no PIL. For the guide frame, which is grey (R = G = B), Y is the grey level."""
    import numpy as np

    segs, pos = jpeg_segments(data)
    sof = jpeg_sof(data)
    expect(sof["marker"] == 0xC0 and sof["precision"] == 8, f"not a baseline 8-bit JPEG: {sof}")
    qt, ht, restart = {}, {}, 0
    for marker, p in segs:
        if marker == 0xDB:
            j = 0
            while j < len(p):
                prec, tid = p[j] >> 4, p[j] & 15
                size = 2 if prec else 1
                vals = [int.from_bytes(p[j + 1 + size * k:j + 1 + size * (k + 1)], "big") for k in range(64)]
                q = np.zeros(64)
                q[list(JPEG_ZIGZAG)] = vals
                qt[tid] = q.reshape(8, 8)
                j += 1 + 64 * size
        elif marker == 0xC4:
            j = 0
            while j < len(p):
                cls, tid = p[j] >> 4, p[j] & 15
                counts = p[j + 1:j + 17]
                syms = p[j + 17:j + 17 + sum(counts)]
                table, code, k = {}, 0, 0
                for length in range(1, 17):
                    for _ in range(counts[length - 1]):
                        table[format(code, f"0{length}b")] = syms[k]
                        code += 1
                        k += 1
                    code <<= 1
                ht[(cls, tid)] = table
                j += 17 + sum(counts)
        elif marker == 0xDD:
            restart = int.from_bytes(p[:2], "big")
    sos = segs[-1][1]
    scan = [(sos[1 + 2 * k], sos[2 + 2 * k] >> 4, sos[2 + 2 * k] & 15) for k in range(sos[0])]
    comps = {cid: (h, v, tq) for cid, h, v, tq in sof["components"]}
    expect(len(scan) == len(comps), "JPEG: the scan is not interleaved over every component")
    hmax = max(h for h, _, _ in comps.values())
    vmax = max(v for _, v, _ in comps.values())
    mcus_x = -(-sof["width"] // (8 * hmax))
    mcus_y = -(-sof["height"] // (8 * vmax))

    # the entropy-coded data, split at the restart markers, with the 0xFF00 stuffing taken out
    parts, cur, i = [], bytearray(), pos
    while i < len(data):
        b = data[i]
        if b == 0xFF and i + 1 < len(data):
            nxt = data[i + 1]
            if nxt == 0x00:
                cur.append(0xFF)
                i += 2
                continue
            if 0xD0 <= nxt <= 0xD7:
                parts.append(bytes(cur))
                cur = bytearray()
                i += 2
                continue
            break  # EOI or another marker: the scan ends
        cur.append(b)
        i += 1
    parts.append(bytes(cur))

    y_id = sof["components"][0][0]
    yh, yv, ytq = comps[y_id]
    coefs = np.zeros((mcus_y * yv, mcus_x * yh, 64))
    mcus_per_part = restart or mcus_x * mcus_y
    for part_no, part in enumerate(parts):
        bits = "".join(format(b, "08b") for b in part)
        bp = 0
        pred = {cid: 0 for cid, _, _ in scan}

        def huff(table):
            nonlocal bp
            for length in range(1, 17):
                sym = table.get(bits[bp:bp + length])
                if sym is not None:
                    bp += length
                    return sym
            raise Failure(f"JPEG: bad Huffman code at bit {bp}")

        def receive(n):
            nonlocal bp
            if n == 0:
                return 0
            v = int(bits[bp:bp + n], 2)
            bp += n
            return v - (1 << n) + 1 if v < (1 << (n - 1)) else v

        first = part_no * mcus_per_part
        for m in range(first, min(first + mcus_per_part, mcus_x * mcus_y)):
            my, mx = divmod(m, mcus_x)
            for cid, td, ta in scan:
                h, v, _ = comps[cid]
                for by in range(v):
                    for bx in range(h):
                        block = np.zeros(64) if cid == y_id else None
                        pred[cid] += receive(huff(ht[(0, td)]))
                        if block is not None:
                            block[0] = pred[cid]
                        k = 1
                        while k < 64:
                            rs = huff(ht[(1, ta)])
                            r, s = rs >> 4, rs & 15
                            if s == 0:
                                if r != 15:
                                    break
                                k += 16
                                continue
                            k += r
                            val = receive(s)
                            if block is not None:
                                block[JPEG_ZIGZAG[k]] = val
                            k += 1
                        if block is not None:
                            coefs[my * v + by, mx * h + bx] = block
    # dequantize, then the 8x8 inverse DCT of every block at once: f = C^T F C
    n = np.arange(8)
    c = np.cos((2 * n[None, :] + 1) * n[:, None] * np.pi / 16) / 2
    c[0] /= math.sqrt(2)
    blocks = coefs.reshape(*coefs.shape[:2], 8, 8) * qt[ytq]
    pix = np.einsum("ux,abuv,vy->abxy", c, blocks, c) + 128.0
    img = pix.transpose(0, 2, 1, 3).reshape(coefs.shape[0] * 8, coefs.shape[1] * 8)
    img = img[:sof["height"] * yv // vmax, :sof["width"] * yh // hmax]
    return np.clip(np.round(img), 0, 255).astype(np.uint8)


def fits_u16_from_bytes(data, what):
    """read_fits_u16 on bytes already read (`what` names them in a failure)."""
    import numpy as np

    cards, off = {}, 0
    while True:
        block = data[off:off + 2880]
        expect(len(block) == 2880, f"{what}: the FITS header has no END card")
        off += 2880
        done = False
        for i in range(0, 2880, 80):
            card = block[i:i + 80].decode("ascii", errors="replace")
            if card[:8].strip() == "END":
                done = True
                break
            if card[8:10] == "= ":
                cards[card[:8].strip()] = card[10:].split("/")[0].strip()
        if done:
            break
    expect(cards.get("BITPIX") == "16" and cards.get("NAXIS") == "2", f"{what}: not a 2-D 16-bit FITS ({cards})")
    w, h = int(cards["NAXIS1"]), int(cards["NAXIS2"])
    raw = np.frombuffer(data, dtype=">i2", count=w * h, offset=off).astype(np.float64)
    return (raw * float(cards.get("BSCALE", "1")) + float(cards.get("BZERO", "0"))).reshape(h, w)


def display_stretch(pixels, gamma=1.0):
    """What /api/frame.jpg paints, from the frame's pixels: usImage::CalcStats' FiltMin / FiltMax (the min and max
    after a 3x3 median; the edge pixels, which Median3 takes over 4 or 6 neighbours, are left out here) through
    image_stretch::BuildGammaLut, once CopyToImage's gamma table (0 at or under FiltMin, 255 at or over FiltMax, truncated).
    The profile's default gamma is 1.0 (GAMMA_DEFAULT; the Gamma line of UpdateImageDisplay in the debug log)."""
    import numpy as np

    h, w = pixels.shape
    shifted = [pixels[1 + dy:h - 1 + dy, 1 + dx:w - 1 + dx] for dy in (-1, 0, 1) for dx in (-1, 0, 1)]
    med = np.median(np.stack(shifted), axis=0)
    lo, hi = float(med.min()), float(med.max())
    d = np.clip((pixels - lo) / (hi - lo), 0.0, 1.0)
    return np.floor((d ** gamma) * 255.0).astype(np.uint8), lo, hi


# the fake's default star field (scripts/fake_alpaca_camera.py STARS), its brightest star at (320, 240): the
# guide frame must show each one where the fake put it, after the field's move (pulses, from the smoke run)
FAKE_STARS = ((80, 60, 30000), (200, 120, 25000), (320, 240, 40000), (500, 100, 20000), (120, 350, 35000),
              (420, 380, 28000), (560, 300, 22000), (250, 420, 18000), (380, 60, 26000), (60, 250, 32000),
              (520, 430, 24000), (300, 160, 15000))
FAKE_SIZE = (640, 480)
FAKE_BACKGROUND_ADU = 800.0  # the fake's background, Gaussian, sigma 15 ADU
# The JPEG (quality 85) against the stretch of the same frame's FITS: its mean, and the 50th, 99th and 99.9th
# percentiles, in 8-bit levels. The plain fake's frame is near black under the default stretch (the background at
# 800 ADU is 0 over a FiltMin of about 771, FiltMax 34000-36000), so the mean is the stars': measured locally, 0.19
# to 0.20 against 0.18 to 0.19, the percentiles 0, 0 and 65-69 against 0, 0 and 66-69; the FiltMin/FiltMax computed
# here match the debug log's.
JPEG_MEAN_TOL = 0.1
JPEG_PERCENTILE_TOL = 3
JPEG_PERCENTILES = (50, 99, 99.9)
# a star of the field is painted at least this bright (8-bit) in the 3x3 px around where the fake put it; the
# faintest (15000 ADU) peaks at about 108 under the default stretch
JPEG_STAR_LEVEL = 40

CAPTURE_TRAVERSAL = (
    "../{name}", "..%2f{name}", "%2e%2e/{name}", "%2e%2e%2f{name}", "x/../{name}", "x%2f..%2f{name}",
    "..\\{name}", "/{name}", "%2f{name}", "\\{name}", "../../../../etc/passwd", "%2e%2e%2f%2e%2e%2fetc%2fpasswd",
    "", "no_such_file.fits",
)


def check_not_found(port, path, method="GET"):
    status, hdrs, body = http_request(port, path, method=method)
    expect((status, body) == (404, b"Not found"),
           f"{method} {path}: {status} {body[:80]!r}, expected 404 'Not found'")
    expect(hdrs.get("content-type") == "text/plain; charset=utf-8", f"{method} {path}: Content-Type {hdrs}")


def scenario_http_before_first_frame(args):
    """N2: the HTTP data port before the daemon has taken a frame. /api/frame.jpg is 404 'no image available'
    (text/plain), with or without an If-None-Match; any other path, a non-GET and a capture name the traversal
    guard rejects are 404 'Not found'."""
    port = args.http_port
    for hdrs in (None, {"If-None-Match": '"f0"'}):
        status, h, body = http_request(port, "/api/frame.jpg", headers=hdrs)
        expect((status, body) == (404, b"no image available"),
               f"/api/frame.jpg before the first frame ({hdrs}): {status} {body[:80]!r}, expected 404 "
               "'no image available'")
        expect(h.get("content-type") == "text/plain" and h.get("content-length") == str(len(body)),
               f"/api/frame.jpg before the first frame: headers {h}")
        expect("etag" not in h, f"/api/frame.jpg before the first frame has an ETag: {h}")
    for path in ("/", "/index.html", "/api/frame.jpeg", "/api/frame.jpg/", "/api/capture"):
        check_not_found(port, path)
    check_not_found(port, "/api/frame.jpg", method="POST")
    for name in CAPTURE_TRAVERSAL:
        check_not_found(port, "/api/capture/" + name.format(name="x.fits"))
    return (f"frame.jpg 404 'no image available' on :{port}; 6 other routes and {len(CAPTURE_TRAVERSAL)} "
            "capture names 404 'Not found'")


RPC_CHURN_CYCLES = 200


def scenario_rpc_client_churn(cli, args):
    """#270: JSON-RPC clients that send requests and close at once, while looping, so events go out to sockets
    that are going away. Half close with a FIN and half with a reset (SO_LINGER 0, as a dropped network does to
    Ara's long-lived socket), some after one request and some after a burst of them. The daemon stays up and
    answers, with no sanitizer report: a LOST event destroys the client while more events for it can be queued."""
    start = cli.mark()
    cli.call("loop")
    cli.wait_events(start, "LoopingExposures", count=2, timeout=60)
    req = b'{"method":"get_app_state","id":1}\r\n'
    t0 = time.time()
    try:
        for i in range(RPC_CHURN_CYCLES):
            s = socket.create_connection(("127.0.0.1", args.rpc_port), timeout=30)
            s.sendall(req * (20 if i % 4 >= 2 else 1))
            if i % 2:
                s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            s.close()
        cli.daemon.check_alive()
        state = cli.call("get_app_state")  # Selected once a star is picked while looping
        expect(state in ("Looping", "Selected"), f"{state} after the client churn, not looping")
        cli.wait_events(cli.mark(), "LoopingExposures", count=2, timeout=60)
    finally:
        cli.call("stop_capture")
        cli.wait_state("Stopped", 30)
    return (f"{RPC_CHURN_CYCLES} connect/request/close cycles in {time.time() - t0:.0f} s while looping; the "
            "daemon up and answering")


def single_frame(cli, exposure=500):
    start = cli.mark()
    cli.call("capture_single_frame", {"exposure": exposure})
    done = cli.wait_events(start, "SingleFrameComplete", timeout=60)[0]
    expect(done.get("Success") is True, f"the single frame failed: {strip(done)}")


def scenario_http_frame_and_capture(cli, args, work):
    """N2: /api/frame.jpg and /api/capture as Ara's live view and polar alignment use them, pinned before S5.3 and
    S7.1-S7.3 replace the painting code and the wxImage JPEG path behind them. On a stopped capture, after one
    single frame: frame.jpg is 200 image/jpeg with Content-Length, Cache-Control no-store and an ETag "f<N>"
    (a per-process image id that never restarts, #259), 304 with the ETag and no body on a matching
    If-None-Match, 200 on another one, and a new, higher ETag after the next single frame and each looping frame.
    The JPEG is a baseline SOF0 of the frame's size with 3 components; decoded, its grey level matches the FITS
    of the same frame through the display stretch (mean and percentiles), and each of the fake's stars is where
    the fake put it. /api/capture/<name> serves the file save_image wrote, byte for byte, as application/fits;
    the traversal guard answers 404 for ../-style names of that file, a POST, and a symlink in the capture dir to
    a file outside it."""
    import numpy as np

    port = args.http_port
    expect(cli.call("get_app_state") == "Stopped", "capture is not stopped before the frame.jpg check")
    cli.call("set_noise_reduction", {"method": "None"})
    single_frame(cli)

    status, h, jpeg = http_request(port, "/api/frame.jpg")
    expect(status == 200, f"/api/frame.jpg after a frame: {status} {jpeg[:80]!r}")
    expect(h.get("content-type") == "image/jpeg", f"/api/frame.jpg Content-Type {h.get('content-type')!r}")
    expect(h.get("content-length") == str(len(jpeg)) and jpeg,
           f"/api/frame.jpg Content-Length {h.get('content-length')!r} for {len(jpeg)} bytes")
    expect(h.get("cache-control") == "no-store", f"/api/frame.jpg Cache-Control {h.get('cache-control')!r}")
    etag = h.get("etag", "")
    m = re.fullmatch(r'"f(\d+)"', etag)
    expect(m, f"/api/frame.jpg ETag {etag!r}, expected \"f<N>\"")
    frame_no = int(m.group(1))
    expect(jpeg[-2:] == b"\xff\xd9", f"the JPEG does not end with EOI: {jpeg[-4:]!r}")

    status, h304, body = http_request(port, "/api/frame.jpg", headers={"If-None-Match": etag})
    expect(status == 304 and body == b"" and h304.get("etag") == etag,
           f"If-None-Match {etag}: {status}, ETag {h304.get('etag')!r}, {len(body)} body bytes; expected 304, the "
           "same ETag, no body")
    other = f'"f{frame_no + 1000}"'
    status, h2, jpeg2 = http_request(port, "/api/frame.jpg", headers={"If-None-Match": other})
    expect(status == 200 and h2.get("etag") == etag, f"If-None-Match {other}: {status}, ETag {h2.get('etag')!r}")

    sof = jpeg_sof(jpeg)
    expect(sof["marker"] == 0xC0 and sof["precision"] == 8, f"the JPEG is not baseline 8-bit (SOF0): {sof}")
    expect((sof["width"], sof["height"]) == FAKE_SIZE, f"JPEG {sof['width']}x{sof['height']}, the fake's frame is "
                                                       f"{FAKE_SIZE[0]}x{FAKE_SIZE[1]}")
    expect(len(sof["components"]) == 3, f"JPEG with {len(sof['components'])} components, expected 3")

    # save_image writes the same frame (the ETag still answers 304 after it), and /api/capture serves the file
    fname = cli.call("save_image")["filename"]
    status, _, _ = http_request(port, "/api/frame.jpg", headers={"If-None-Match": etag})
    expect(status == 304, f"the frame changed under save_image: If-None-Match {etag} is {status}")
    name = os.path.basename(fname)
    with open(fname, "rb") as f:
        on_disk = f.read()
    status, hc, fits = http_request(port, "/api/capture/" + urllib.parse.quote(name))
    expect(status == 200, f"/api/capture/{name}: {status} {fits[:80]!r}")
    expect(hc.get("content-type") == "application/fits" and hc.get("content-length") == str(len(fits)),
           f"/api/capture/{name}: headers {hc}")
    expect(hc.get("cache-control") == "no-store" and "etag" not in hc, f"/api/capture/{name}: headers {hc}")
    expect(fits == on_disk, f"/api/capture/{name}: {len(fits)} bytes, not the {len(on_disk)} bytes save_image wrote")
    pixels = fits_u16_from_bytes(fits, name)
    expect(pixels.shape == (sof["height"], sof["width"]), f"FITS {pixels.shape}, JPEG {sof['width']}x{sof['height']}")
    bg = float(np.median(pixels))
    expect(abs(bg - FAKE_BACKGROUND_ADU) < 3, f"the frame's median {bg:.1f} ADU, the fake's background is 800")

    gray = jpeg_decode_luma(jpeg)
    expect(gray.shape == pixels.shape, f"decoded JPEG {gray.shape}, FITS {pixels.shape}")
    want, lo, hi = display_stretch(pixels)
    got_p = [float(np.percentile(gray, q)) for q in JPEG_PERCENTILES]
    want_p = [float(np.percentile(want, q)) for q in JPEG_PERCENTILES]
    stats = (f"mean {gray.mean():.2f} (stretch of the FITS {want.mean():.2f}), percentiles {JPEG_PERCENTILES} "
             f"{got_p} ({want_p}), FiltMin/Max ~{lo:.0f}/{hi:.0f}")
    expect(abs(float(gray.mean()) - float(want.mean())) <= JPEG_MEAN_TOL, f"the JPEG's mean is off: {stats}")
    for q, g, w in zip(JPEG_PERCENTILES, got_p, want_p):
        expect(abs(g - w) <= JPEG_PERCENTILE_TOL, f"the JPEG's {q}th percentile is off: {stats}")
    # the stars, where the fake put them: the field moved as a whole, by where the brightest star now is
    by, bx = np.unravel_index(np.argmax(pixels), pixels.shape)
    ox, oy = int(bx) - 320, int(by) - 240
    expect(abs(ox) < 40 and abs(oy) < 40, f"the brightest pixel at ({bx}, {by}), not near the fake's (320, 240)")
    gy, gx = np.unravel_index(np.argmax(gray), gray.shape)
    expect(abs(int(gx) - int(bx)) <= 2 and abs(int(gy) - int(by)) <= 2,
           f"the JPEG's brightest pixel at ({gx}, {gy}), the FITS's at ({bx}, {by})")
    seen = 0
    for sx, sy, _ in FAKE_STARS:
        x, y = sx + ox, sy + oy
        if 2 <= x < FAKE_SIZE[0] - 2 and 2 <= y < FAKE_SIZE[1] - 2:
            peak = int(gray[y - 1:y + 2, x - 1:x + 2].max())
            expect(peak >= JPEG_STAR_LEVEL, f"no star in the JPEG at ({x}, {y}) (the fake's ({sx}, {sy}) moved by "
                                            f"({ox}, {oy})): peak {peak}")
            seen += 1
    expect(seen >= 10, f"only {seen} of the fake's stars inside the frame")

    # the traversal guard, on names that would reach the real file
    captured = os.path.dirname(fname)
    up = os.path.basename(captured)
    for pat in CAPTURE_TRAVERSAL[:6] + (f"../{up}/{{name}}", f"%2e%2e%2f{up}%2f{{name}}", "./../" + up + "/{name}"):
        check_not_found(port, "/api/capture/" + pat.format(name=name))
    check_not_found(port, "/api/capture/" + name, method="POST")
    outside = os.path.join(work, "n2_outside.fits")
    shutil.copy(fname, outside)
    link = os.path.join(captured, "n2_link.fits")
    os.symlink(outside, link)
    try:
        check_not_found(port, "/api/capture/n2_link.fits")
    finally:
        os.unlink(link)

    # #259: the ETag was the frame counter, which StartCapturing sets back to 0 for every capture (and
    # NotifyGuidingStarted when guiding starts), so each single frame was "f1" and the next one, a new exposure
    # (save_image's DATE-OBS moves on), answered 304 to If-None-Match "f1". It is now an image id that never
    # restarts: the next single frame answers 200 with a new, higher ETag, and 304 to its own; it rises while
    # looping, and the loop's first frames are newer than the single frames before it.
    obs1 = fits_card(on_disk, "DATE-OBS")
    single_frame(cli)
    with open(cli.call("save_image")["filename"], "rb") as f:
        obs2 = fits_card(f.read(), "DATE-OBS")
    expect(obs1 and obs2 and obs1 != obs2, f"the next single frame's DATE-OBS {obs2!r}, the first's {obs1!r}")
    status, h3, body3 = http_request(port, "/api/frame.jpg", headers={"If-None-Match": etag})
    etag2 = h3.get("etag", "")
    m2 = re.fullmatch(r'"f(\d+)"', etag2)
    expect(status == 200 and body3 and m2 and int(m2.group(1)) > frame_no,
           f"the next single frame (DATE-OBS {obs2} after {obs1}) with If-None-Match {etag}: {status}, ETag "
           f"{etag2!r}, {len(body3)} body bytes; expected 200 and a new, higher ETag (#259)")
    status, _, _ = http_request(port, "/api/frame.jpg", headers={"If-None-Match": etag2})
    expect(status == 304, f"the next single frame with its own ETag {etag2} as If-None-Match: {status}, expected 304")
    start = cli.mark()
    expect(cli.call("loop") == 0, "loop did not return 0")
    try:
        cli.wait_events(start, "LoopingExposures", count=2, timeout=60, abort_on=("LoopingExposuresStopped",))
        _, h4, _ = http_request(port, "/api/frame.jpg")
        mark = cli.mark()
        cli.wait_events(mark, "LoopingExposures", count=2, timeout=60, abort_on=("LoopingExposuresStopped",))
        _, h5, _ = http_request(port, "/api/frame.jpg")
    finally:
        cli.call("stop_capture")
        cli.wait_state("Stopped", 30)
        # the loop re-acquires the star still locked from earlier steps; leave none selected, or the next
        # scenario's find_star picks the same position (the fake's frames repeat exactly) and sends no StarSelected
        cli.call("deselect_star")
    n4, n5 = (int(re.fullmatch(r'"f(\d+)"', h.get("etag", '"f-1"')).group(1)) for h in (h4, h5))
    expect(n5 > n4 > int(m2.group(1)), f"after the single frames' {etag} and {etag2}, while looping the ETag went "
           f"from {h4.get('etag')!r} to {h5.get('etag')!r}")
    return (f"ETag {etag}, 304 on a match; SOF0 {sof['width']}x{sof['height']}x3, {len(jpeg)} bytes; {stats}; "
            f"{seen} stars at the fake's places (moved {ox}, {oy}); /api/capture served {name} ({len(fits)} bytes), "
            f"traversal 404; the next single frame is {etag2} (200 to {etag}), looping {h4.get('etag')} -> "
            f"{h5.get('etag')}")


# N3: the dark library and the defect map (#115 step 6 moves their state out of MyFrame's menu items)
DARK_FRAMES = 2  # frames per exposure of each build
DARK_EXPOSURES_MS = (100, 200)  # the two durations of get_exposure_durations the dark library build takes
DEFECT_DARK_MS = 100
DARK_SMALL_SIZE = (320, 240)  # the fake's sensor size for the geometry check
# MyFrame::CheckDarkFrameGeometry's Alerts, in the order a frame of another size raises them with both files loaded
# or enabled: DefectMap::DefectMapExists's, MyFrame::DarkLibExists's, then its own
GEOMETRY_ALERTS = (
    "Bad-pixel map does not match the camera in this profile - it needs to be replaced.",
    "Dark library does not match the camera in this profile. Check that you are connected to the camera you want to "
    "use for guiding.",
    "Dark library and bad-pixel maps don't match the current camera. Check that you are connected to the camera you "
    "want to use for guiding.",
)
# a field get_calibration_files_status leaves out
ABSENT = "<absent>"
# get_calibration_files_status with no dark loaded: a count of 0 and no exposure range (#295; it was 9999 / -9999)
NO_DARKS = {"dark_count_loaded": 0, "dark_min_exposure_seconds_loaded": ABSENT,
            "dark_max_exposure_seconds_loaded": ABSENT}
# the loaded darks' exposure range, in seconds (#295; it was the ms)
DARKS_LOADED = {"dark_count_loaded": 2, "dark_min_exposure_seconds_loaded": DARK_EXPOSURES_MS[0] / 1000,
                "dark_max_exposure_seconds_loaded": DARK_EXPOSURES_MS[-1] / 1000}


def call_error(cli, method, params=None, timeout=30):
    """The (code, message) of a call that must fail."""
    msg = cli.request(method, params, timeout)
    expect(msg.get("error"), f"{method} {params} succeeded ({msg.get('result')!r}), expected an error")
    return msg["error"].get("code"), msg["error"].get("message")


def calibration_files(cli, **want):
    """get_calibration_files_status, checked against `want`."""
    st = cli.call("get_calibration_files_status")
    got = {k: st.get(k, ABSENT) for k in want}
    expect(got == want, f"get_calibration_files_status {got}, expected {want} (all: {st})")
    return st


def loaded_state(dark, defect, auto_darks, auto_defect, compatible=True):
    """What get_calibration_files_status reports with both files built: what is loaded, and the auto-load flags."""
    want = {"dark_library_exists": True, "defect_map_exists": True, "dark_library_compatible": compatible,
            "defect_map_compatible": compatible, "dark_library_loaded": dark, "defect_map_loaded": defect,
            "auto_load_darks": auto_darks, "auto_load_defect_map": auto_defect}
    want.update(DARKS_LOADED if dark else NO_DARKS)
    return want


def enable(cli, method, enabled, **want):
    """set_dark_library_enabled / set_defect_map_enabled: its result is get_calibration_files_status, checked."""
    got = cli.call(method, {"enabled": enabled})
    sub = {k: got.get(k, ABSENT) for k in want}
    expect(sub == want, f"{method} {enabled}: {sub}, expected {want}")


def build_events(evs, artifact):
    return [strip(e) for e in evs if e["Event"].startswith(artifact)]


def scenario_dark_library(cli, fake, args, work):
    """N3: the dark-library and defect-map RPCs, pinned before #115 step 6 (S6.1) moves their state from MyFrame's
    menu items into plain bools. With no files: get_calibration_files_status reports none, enabling either fails and
    leaves its auto-load flag as it was, and turning either off succeeds and turns its flag off (#295).
    build_dark_library of 2 exposures x 2 frames, polled with get_dark_build_progress from a second
    connection: the result, the DarkLibrary* events, the progress through each frame and idle after, the library
    loaded. build_defect_map_darks: the DefectMap* events, the map loaded and the dark library unloaded; each enable
    unloads the other (and turns its auto-load flag off); rebuild_defect_map saved and not. Then the fake's frames
    shrink: the first smaller frame unloads both, with MyFrame::CheckDarkFrameGeometry's three Alerts, and the status
    reads incompatible; back at full size both read compatible again and neither is loaded again. With the
    defect map loaded and the dark library file deleted, a dark library enable fails and changes nothing. Both
    unloaded at the end, with auto-load off, so the frames of the scenarios after it are the fake's own."""
    import threading

    expect(cli.call("get_app_state") == "Stopped", "capture is not stopped before the dark library scenario")
    none = {"dark_library_exists": False, "defect_map_exists": False, "dark_library_compatible": False,
            "defect_map_compatible": False, "dark_library_loaded": False, "defect_map_loaded": False}
    st = calibration_files(cli, auto_load_darks=True, auto_load_defect_map=True, **none, **NO_DARKS)
    expect(st["dark_library_path"].endswith(f"PHD2_dark_lib_{args.instance}_{st['profile_id']}.fit") and
           st["defect_map_path"].endswith(f"PHD2_defect_map_{args.instance}_{st['profile_id']}.txt"),
           f"the calibration file paths {st['dark_library_path']}, {st['defect_map_path']}")
    expect(cli.call("get_dark_build_progress") == {"active": False, "exposure_index": 0, "exposure_count": 0,
                                                   "exposure_ms": 0, "frame": 0, "frame_count": 0},
           "get_dark_build_progress before a build")
    # nothing built: a refused enable leaves its auto-load flag alone (#295)
    for method, params, err in (
            ("set_dark_library_enabled", {"enabled": True}, (1, "failed to load dark library")),
            ("set_defect_map_enabled", {"enabled": True}, (1, "failed to load defect map")),
            ("rebuild_defect_map", {}, (1, "no master dark files for this profile; run build_defect_map_darks "
                                           "first"))):
        got = call_error(cli, method, params)
        expect(got == err, f"{method} {params} with no files: {got}, expected {err}")
        calibration_files(cli, auto_load_darks=True, auto_load_defect_map=True, **none)
    # turning either off with nothing loaded succeeds and turns its flag off (#295: the dark library's failed)
    enable(cli, "set_dark_library_enabled", False, auto_load_darks=False, auto_load_defect_map=True, **none,
           **NO_DARKS)
    enable(cli, "set_defect_map_enabled", False, auto_load_darks=False, auto_load_defect_map=False, **none)

    # the dark library, 2 exposures x 2 frames, polled from a second connection while the build holds this one
    poller = Client(args.rpc_port, cli.daemon, os.path.join(work, "events-darks.jsonl"), connect_timeout=10)
    polls, stop = [], threading.Event()

    def poll():
        while not stop.is_set():
            p = poller.call("get_dark_build_progress")
            if not polls or polls[-1] != p:
                polls.append(p)
            time.sleep(0.02)

    th = threading.Thread(target=poll, daemon=True)
    th.start()
    mark, t = cli.mark(), time.time()
    try:
        built = cli.call("build_dark_library", {"frame_count": DARK_FRAMES, "min_exposure_ms": DARK_EXPOSURES_MS[0],
                                                "max_exposure_ms": DARK_EXPOSURES_MS[-1], "notes": "e2e N3"},
                         timeout=120)
        build_s = time.time() - t
        time.sleep(0.2)  # a poll after the end
    finally:
        stop.set()
        th.join(10)
        poller.close()
    want = {"profile_id": st["profile_id"], "dark_library_path": st["dark_library_path"], "frame_count": DARK_FRAMES,
            "exposure_count": len(DARK_EXPOSURES_MS), "exposures_ms": list(DARK_EXPOSURES_MS)}
    expect(built == want, f"build_dark_library {built}, expected {want}")
    frames = [{"exposure_index": i + 1, "exposure_count": len(DARK_EXPOSURES_MS), "frame": f + 1,
               "frame_count": DARK_FRAMES, "exposure_ms": ms}
              for i, ms in enumerate(DARK_EXPOSURES_MS) for f in range(DARK_FRAMES)]
    evs = build_events(cli.events_since(mark), "DarkLibrary")
    want_evs = ([{"Event": "DarkLibraryBuildStarted", "profile_id": st["profile_id"],
                  "exposure_count": len(DARK_EXPOSURES_MS), "frames_per_exposure": DARK_FRAMES,
                  "planned_exposures_ms": list(DARK_EXPOSURES_MS)}]
                + [dict(f, Event="DarkLibraryFrameComplete") for f in frames]
                + [{"Event": "DarkLibraryBuildComplete", "profile_id": st["profile_id"],
                    "built_count": len(DARK_EXPOSURES_MS)}])
    expect(evs == want_evs, f"the dark library build's events {evs}, expected {want_evs}")
    # each poll during the build is the frame being captured, in order; idle before and after it
    idle = {"active": False, "exposure_index": 0, "exposure_count": 0, "exposure_ms": 0, "frame": 0, "frame_count": 0}
    active = [p for p in polls if p != idle]
    expect(active and polls[-1] == idle, f"get_dark_build_progress during the build: {polls}")
    want_active = [dict(f, active=True) for f in frames]
    pos = [want_active.index(p) if p in want_active else -1 for p in active]
    expect(-1 not in pos and pos == sorted(pos), f"get_dark_build_progress {active}, expected steps of {want_active}")
    calibration_files(cli, dark_library_exists=True, dark_library_compatible=True, dark_library_loaded=True,
                      defect_map_exists=False, auto_load_darks=True, auto_load_defect_map=False, **DARKS_LOADED)
    out = [f"dark library {built['exposures_ms']} x {DARK_FRAMES} in {build_s:.1f} s, {len(active)} of "
           f"{len(want_active)} build steps polled, loaded (its exposures reported in seconds)"]
    enable(cli, "set_dark_library_enabled", False, dark_library_loaded=False, auto_load_darks=False, **NO_DARKS)
    enable(cli, "set_dark_library_enabled", False, dark_library_loaded=False, auto_load_darks=False, **NO_DARKS)
    enable(cli, "set_dark_library_enabled", True, dark_library_loaded=True, auto_load_darks=True)

    # the defect map's darks: the map loaded, which unloads the dark library
    mark = cli.mark()
    built = cli.call("build_defect_map_darks", {"exposure_ms": DEFECT_DARK_MS, "frame_count": DARK_FRAMES,
                                                "notes": "e2e N3"}, timeout=120)
    defects = built.get("defect_count")
    want = {"profile_id": st["profile_id"], "defect_map_path": st["defect_map_path"], "defect_count": defects,
            "exposure_ms": DEFECT_DARK_MS, "frame_count": DARK_FRAMES}
    # the fake's "darks" are its frames (it has no shutter): its stars are the hot pixels
    expect(built == want and isinstance(defects, int) and defects > 0, f"build_defect_map_darks {built}")
    evs = build_events(cli.events_since(mark), "DefectMap")
    want_evs = ([{"Event": "DefectMapBuildStarted", "profile_id": st["profile_id"], "exposure_count": 1,
                  "frames_per_exposure": DARK_FRAMES, "planned_exposures_ms": [DEFECT_DARK_MS]}]
                + [{"Event": "DefectMapFrameComplete", "exposure_index": 1, "exposure_count": 1, "frame": f + 1,
                    "frame_count": DARK_FRAMES, "exposure_ms": DEFECT_DARK_MS} for f in range(DARK_FRAMES)]
                + [{"Event": "DefectMapBuildComplete", "profile_id": st["profile_id"], "built_count": DARK_FRAMES}])
    expect(evs == want_evs, f"the defect map build's events {evs}, expected {want_evs}")
    calibration_files(cli, **loaded_state(False, True, False, True))
    # each enable unloads the other and turns its auto-load flag off
    enable(cli, "set_dark_library_enabled", True, **loaded_state(True, False, True, False))
    enable(cli, "set_defect_map_enabled", True, **loaded_state(False, True, False, True))
    enable(cli, "set_defect_map_enabled", False, **loaded_state(False, False, False, False))
    enable(cli, "set_defect_map_enabled", False, **loaded_state(False, False, False, False))  # off twice succeeds
    enable(cli, "set_dark_library_enabled", False, **loaded_state(False, False, False, False))  # so does this
    out.append(f"defect map {defects} defects from {DARK_FRAMES} x {DEFECT_DARK_MS} ms darks; each enable unloads "
               "the other; each off with nothing loaded succeeds")

    rebuilt = cli.call("rebuild_defect_map", {"aggressiveness_hot": 100, "aggressiveness_cold": 100})
    want = {"aggressiveness_hot": 100, "aggressiveness_cold": 100, "defect_count": defects,
            "master_dark_exposure_ms": DEFECT_DARK_MS, "master_dark_frame_count": DARK_FRAMES, "saved": True,
            "loaded": True, "defect_map_path": st["defect_map_path"]}
    got = {k: rebuilt.get(k) for k in want}
    expect(got == want, f"rebuild_defect_map 100/100 {got}, expected {want}")
    expect(rebuilt["hot_pixel_count"] + rebuilt["cold_pixel_count"] == defects,
           f"rebuild_defect_map: {rebuilt['hot_pixel_count']} hot + {rebuilt['cold_pixel_count']} cold, {defects} "
           "defects")
    expect(abs(rebuilt["image_median"] - FAKE_BACKGROUND_ADU) <= 3, f"the master dark's median {rebuilt}")
    calibration_files(cli, **loaded_state(False, True, False, True))
    gentle = cli.call("rebuild_defect_map", {"aggressiveness_hot": 0, "aggressiveness_cold": 0, "save": False})
    expect(gentle["saved"] is False and gentle["loaded"] is False and 0 < gentle["defect_count"] < defects,
           f"rebuild_defect_map 0/0 unsaved: {gentle} (100/100: {defects})")
    calibration_files(cli, **loaded_state(False, True, False, True))  # the saved map still loaded
    out.append(f"rebuild 100/100 saved {defects} ({rebuilt['hot_pixel_count']} hot), 0/0 unsaved "
               f"{gentle['defect_count']}")

    # a frame of another size: MyFrame::CheckDarkFrameGeometry after the frame unloads both, with three Alerts
    enable(cli, "set_dark_library_enabled", True, **loaded_state(True, False, True, False))
    try:
        fake.request("PUT", "/fake/size", {"w": DARK_SMALL_SIZE[0], "h": DARK_SMALL_SIZE[1]})
        mark = cli.mark()
        single_frame(cli)
        time.sleep(1.0)
        evs = cli.events_since(mark)
        got = [e.get("Msg") for e in evs if e["Event"] == "Alert"]
        expect(got == list(GEOMETRY_ALERTS), f"the Alerts of a {DARK_SMALL_SIZE} frame: {got}")
        calibration_files(cli, **loaded_state(False, False, False, False, compatible=False))
    finally:
        fake.request("PUT", "/fake/size", {"w": FAKE_SIZE[0], "h": FAKE_SIZE[1]})
    mark = cli.mark()
    single_frame(cli)
    time.sleep(1.0)
    got = [e.get("Msg") for e in cli.events_since(mark) if e["Event"] == "Alert"]
    expect(not got, f"Alerts of the frame back at full size: {got}")
    calibration_files(cli, **loaded_state(False, False, False, False))
    enable(cli, "set_dark_library_enabled", True, **loaded_state(True, False, True, False))
    enable(cli, "set_dark_library_enabled", False, **loaded_state(False, False, False, False))
    out.append(f"a {DARK_SMALL_SIZE[0]}x{DARK_SMALL_SIZE[1]} frame: both unloaded, {len(GEOMETRY_ALERTS)} Alerts, "
               "incompatible; full size again: compatible, not reloaded")

    # with the defect map loaded and no dark library file, a dark library enable fails and leaves the map loaded and
    # both auto-load flags as they were (#295: it unloaded the map and wrote both flags first)
    enable(cli, "set_defect_map_enabled", True, **loaded_state(False, True, False, True))
    st = cli.call("delete_calibration_files", {"delete_dark_library": True, "delete_defect_map": False})
    expect(st["dark_library_exists"] is False and st["defect_map_loaded"] is True,
           f"delete_calibration_files of the dark library alone: {st}")
    got = call_error(cli, "set_dark_library_enabled", {"enabled": True})
    expect(got == (1, "failed to load dark library"), f"set_dark_library_enabled true with no file: {got}")
    calibration_files(cli, dark_library_exists=False, dark_library_loaded=False, defect_map_loaded=True,
                      auto_load_darks=False, auto_load_defect_map=True, **NO_DARKS)
    enable(cli, "set_defect_map_enabled", False, defect_map_loaded=False, auto_load_darks=False,
           auto_load_defect_map=False)
    out.append("a failed dark library enable leaves the defect map loaded and the flags alone")
    return "; ".join(out)


# cancel_dark_build (openastro-ara#2321)
CANCELLED = "dark build cancelled"  # the text Ara compares
CANCEL_LONG_MS = 5000  # an exposure longer than the 3 s an acknowledged abort is waited for
CANCEL_ANSWER_S = 2.0  # "at once", with ASan on a loaded runner


def dark_dir_hashes(status):
    """{file name: sha256} of the calibration files on disk."""
    folder = os.path.dirname(status["dark_library_path"])
    out = {}
    for name in sorted(os.listdir(folder)):
        with open(os.path.join(folder, name), "rb") as f:
            out[name] = hashlib.sha256(f.read()).hexdigest()
    return out


def scenario_cancel_dark_build(cli, fake, args, work):
    """openastro-ara#2321: cancel_dark_build. The camera has a shutter here and reports a frame only when its exposure
    is over. Each cancel answers at once and ends the build with "dark build cancelled"; after each, the calibration
    files on disk are byte for byte the ones from before, the loaded library is still loaded, the camera is not
    exposing and the capture settings are unchanged, also with clear_existing."""
    status0 = cli.call("get_calibration_files_status")
    other = Client(args.rpc_port, cli.daemon, os.path.join(work, "events-cancel.jsonl"), connect_timeout=10)
    extra = []
    out = []

    def exposures():
        return fake.request("GET", "/fake/exposures")

    def camera_can(**caps):
        """Change what the fake camera can do, and reconnect: the guider reads it at connect."""
        cli.call("set_connected", {"connected": False}, timeout=60)
        fake.request("PUT", "/fake/exposures", {k: str(v).lower() for k, v in caps.items()})
        cli.call("set_connected", {"connected": True}, timeout=60)

    def wait_until(what, cond, timeout=30):
        deadline = time.time() + timeout
        while not cond():
            cli.daemon.check_alive()
            expect(time.time() < deadline, f"{what}: not within {timeout} s")
            time.sleep(0.02)

    def progress():
        return other.call("get_dark_build_progress")

    def cancel(client=None, want=True):
        t = time.time()
        got = (client or other).call("cancel_dark_build")
        took = time.time() - t
        expect(got == {"cancelling": want}, f"cancel_dark_build {got}, expected cancelling {want}")
        expect(took < CANCEL_ANSWER_S, f"cancel_dark_build answered after {took:.1f} s")

    def build(params, method="build_dark_library"):
        """Start an async build; returns the event mark."""
        mark = cli.mark()
        expect(cli.call(method, dict(params, **{"async": True})) == 0, f"{method} async did not return 0")
        return mark

    def library(ms, frames=DARK_FRAMES, last_ms=None):
        return {"frame_count": frames, "min_exposure_ms": ms, "max_exposure_ms": last_ms or ms, "clear_existing": True}

    def settings():
        return {m: cli.call(m) for m in ("get_exposure", "get_camera_gain", "get_camera_binning", "get_use_subframes",
                                         "get_limit_frame")}

    def check_untouched(label):
        """What must hold as soon as a cancelled build has ended."""
        now = exposures()
        expect(now["exposing"] is False, f"{label}: the camera is still exposing: {now}")
        idle = progress()
        expect(idle["active"] is False and idle["frame"] == 0, f"{label}: get_dark_build_progress {idle}")
        st = cli.call("get_calibration_files_status")
        expect(st == status, f"{label}: get_calibration_files_status {st}, before the build {status}")
        got = dark_dir_hashes(status)
        expect(got == files, f"{label}: the calibration files changed: {got}, before the build {files}")
        got = settings()
        expect(got == wanted_settings, f"{label}: the settings {got}, before the build {wanted_settings}")
        expect(cli.call("get_app_state") == "Stopped", f"{label}: {cli.call('get_app_state')}, expected Stopped")

    def ended(mark, label, artifact="DarkLibrary", partial=0, error=CANCELLED):
        """The async build ended with the failure event; returns its events."""
        cli.wait_events(mark, artifact + "BuildFailed", timeout=30, abort_on=(artifact + "BuildComplete",))
        evs = build_events(cli.events_since(mark), artifact)
        field = "partial_groups_completed" if artifact == "DarkLibrary" else "partial_frames_completed"
        want = {"Event": artifact + "BuildFailed", "error": error, field: partial}
        expect(evs[0]["Event"] == artifact + "BuildStarted" and evs[-1] == want and
               not [e for e in evs[1:-1] if e["Event"] != artifact + "FrameComplete"],
               f"{label}: the build's events {evs}, expected the last to be {want}")
        check_untouched(label)
        return evs

    try:
        camera_can(shutter=True, timed=True)
        cancel(want=False)  # no build is running
        built = cli.call("build_dark_library", dict(library(DARK_EXPOSURES_MS[0], last_ms=DARK_EXPOSURES_MS[-1])),
                         timeout=120)
        expect(built["exposure_count"] == len(DARK_EXPOSURES_MS), f"build_dark_library {built}")
        cancel(want=False)  # nor any more
        status = calibration_files(cli, dark_library_exists=True, dark_library_loaded=True, defect_map_exists=True,
                                   **DARKS_LOADED)
        files = dark_dir_hashes(status)
        expect(len(files) >= 4, f"the dark library and the defect map's three files: {sorted(files)}")
        wanted_settings = settings()

        # mid exposure, twice: the exposure is aborted, the second cancel finds the same build ending
        e0 = exposures()
        mark, t = build(library(CANCEL_LONG_MS)), time.time()
        wait_until("the first dark exposure", lambda: exposures()["started"] > e0["started"])
        expect(exposures()["light"] is False, f"the dark was taken with the shutter open: {exposures()}")
        time.sleep(0.3)
        cancel()
        cancel()
        ended(mark, "a cancel in an exposure")
        took, e1 = time.time() - t, exposures()
        expect((e1["started"] - e0["started"], e1["aborted"] - e0["aborted"]) == (1, 1),
               f"the camera's exposures {e0} -> {e1}, expected one, aborted")
        cancel(want=False)
        # the camera works on, with its shutter open again
        single_frame(cli)
        expect(exposures()["light"] is True, "the frame after a cancelled build was taken with the shutter closed")
        mark = cli.mark()
        cli.call("loop")
        cli.wait_events(mark, "LoopingExposures", count=2, timeout=60, abort_on=("LoopingExposuresStopped",))
        cli.call("stop_capture")
        cli.wait_state("Stopped", 30)
        check_untouched("looping after a cancel")
        out.append(f"in a {CANCEL_LONG_MS} ms exposure: aborted, over after {took:.1f} s; a frame and a loop after it")

        # in the second exposure group, with one finished: its dark is thrown away too
        e0 = exposures()
        mark = build(library(500, last_ms=1000))
        wait_until("the second group", lambda: exposures()["started"] >= e0["started"] + DARK_FRAMES + 1)
        cancel()
        evs = ended(mark, "a cancel in the second group", partial=1)
        expect(len(evs) == DARK_FRAMES + 2, f"the events of a build cancelled in its second group: {evs}")

        # before the first exposure: the cancel is on the wire with the request that starts the build
        e0 = exposures()
        both = Client(args.rpc_port, cli.daemon, os.path.join(work, "events-cancel.jsonl"), connect_timeout=10)
        extra.append(both)
        mark = cli.mark()
        reqs = [{"jsonrpc": "2.0", "id": "b", "method": "build_dark_library",
                 "params": dict(library(CANCEL_LONG_MS), **{"async": True})},
                {"jsonrpc": "2.0", "id": "c", "method": "cancel_dark_build"}]
        both.sock.sendall("".join(json.dumps(r) + "\n" for r in reqs).encode())
        ended(mark, "a cancel before the first exposure")
        expect((both.responses["b"]["result"], both.responses["c"]["result"]) == (0, {"cancelling": True}),
               f"the build and its cancel sent together: {both.responses}")
        expect(exposures()["started"] == e0["started"], "a build cancelled before it started took an exposure")

        # as each of the first frames completes, so between two exposures or just into the next one
        between = 0
        for i in range(1, 5):
            e0 = exposures()
            mark = build(library(200, frames=6))
            cli.wait_events(mark, "DarkLibraryFrameComplete", count=i, abort_on=("DarkLibraryBuildFailed",))
            cancel()
            evs = ended(mark, f"a cancel after frame {i}")
            taken, whole = exposures()["started"] - e0["started"], len(evs) - 2
            expect(taken in (whole, whole + 1), f"a cancel after frame {i}: {taken} exposures, {whole} frames complete")
            between += taken == whole
        out.append(f"in the second group; before the first exposure; after 4 single frames ({between} between two "
                   "exposures)")

        # the last frame's download is under way: the frame arrives, and the build is cancelled all the same
        for method, params, artifact in (("build_dark_library", library(100, frames=1), "DarkLibrary"),
                                         ("build_defect_map_darks", {"exposure_ms": 100, "frame_count": 1}, "DefectMap")):
            fake.request("GET", "/fake/requests?clear=1")
            fake.request("PUT", "/fake/stall", {"device": "camera", "call": "imagearray", "ms": 1500, "count": 1})
            mark = build(params, method)
            wait_until("the last frame's download",
                       lambda: "GET imagearray" in fake.request("GET", "/fake/requests")["camera"])
            cancel()
            evs = ended(mark, f"a cancel in the last frame of {method}", artifact)
            expect(len(evs) == 2, f"{method} cancelled in its only frame: {evs}")
        # as the only frame completes: too late for that frame, but a cancel that says "cancelling" ends the build all
        # the same; one that says it is not, came after the end
        in_time = 0
        for _ in range(4):
            mark = build({"exposure_ms": 100, "frame_count": 1}, "build_defect_map_darks")
            cli.wait_events(mark, "DefectMapFrameComplete")
            if other.call("cancel_dark_build")["cancelling"]:
                in_time += 1
                ended(mark, "a cancel after the last frame", "DefectMap", partial=1)
            else:
                cli.wait_events(mark, "DefectMapBuildComplete", abort_on=("DefectMapBuildFailed",))
                cli.call("set_dark_library_enabled", {"enabled": True})  # the new map was loaded in its place
                status, files = cli.call("get_calibration_files_status"), dark_dir_hashes(status)
        out.append(f"in the last frame of a library and of a defect map, and after it ({in_time} of 4 in time)")

        # async false: the call returns the error; cancelled from another client, then from its own connection
        for label, client in (("another client", other), ("its own connection", cli)):
            result = []
            e0 = exposures()
            th = threading.Thread(target=lambda: result.append(
                cli.request("build_dark_library", library(CANCEL_LONG_MS), timeout=60)), daemon=True)
            th.start()
            wait_until("the first dark exposure", lambda: exposures()["started"] > e0["started"])
            cancel(client)
            th.join(30)
            expect(result and result[0].get("error") == {"code": 1, "message": CANCELLED},
                   f"build_dark_library cancelled by {label}: {result}")
            check_untouched(f"a sync build cancelled by {label}")
        out.append("a sync build returns the error")

        # the client that asked for the build is gone: the build goes on, and another client can cancel it; the client
        # that cancelled is gone too: the build still ends
        gone, brief = (Client(args.rpc_port, cli.daemon, os.path.join(work, "events-cancel.jsonl"), connect_timeout=10)
                       for _ in range(2))
        extra.extend((gone, brief))
        e0, mark = exposures(), cli.mark()
        gone.sock.sendall((json.dumps({"jsonrpc": "2.0", "id": 1, "method": "build_dark_library",
                                       "params": library(CANCEL_LONG_MS)}) + "\n").encode())
        wait_until("the first dark exposure", lambda: exposures()["started"] > e0["started"])
        gone.sock.shutdown(socket.SHUT_RDWR)
        time.sleep(0.5)
        expect(progress()["active"] is True, "the build ended with the client that asked for it")
        cancel(brief)
        brief.sock.shutdown(socket.SHUT_RDWR)
        ended(mark, "a cancel with both clients gone")
        out.append("with the clients that built and cancelled gone")

        # the camera reports not connected while the cancel arrives: the build is cancelled, and the camera reconnects
        fake.request("GET", "/fake/requests?clear=1")
        fake.inject("imageready", 1031, 1, "camera removed from USB")
        fake.request("PUT", "/fake/stall", {"device": "camera", "call": "imageready", "ms": 1500, "count": 1})
        mark = build(library(500))
        wait_until("the poll of the camera that drops",
                   lambda: "GET imageready" in fake.request("GET", "/fake/requests")["camera"])
        cancel()
        cli.wait_events(mark, "EquipmentReconnected", timeout=60)
        ended(mark, "a cancel while the camera drops")
        seq = [e["Event"] for e in cli.events_since(mark) if e["Event"].startswith(("Equipment", "DarkLibraryBuild"))]
        expect(seq == ["DarkLibraryBuildStarted", "EquipmentDisconnected", "DarkLibraryBuildFailed",
                       "EquipmentReconnected"], f"the events of a cancel while the camera drops: {seq}")
        expect(cli.call("get_connected") is True, "the camera did not come back after a cancel")
        single_frame(cli)
        out.append("while the camera drops")

        # a build that fails keeps the loaded library too, with clear_existing
        fake.inject("startexposure", 1280, 1, "no frame")
        mark = build(library(100))
        ended(mark, "a build that failed", error="failed to capture dark frame 1/2: no frame (Alpaca 1280)")

        # an exposure the camera cannot abort runs to its end, and only then is the build over
        fake.inject("abortexposure", 1280, 1, "abort failed")
        for label, ms in (("fails to abort", 2000), ("cannot abort", CANCEL_LONG_MS)):
            if label == "cannot abort":
                camera_can(abort=False, stop=False)
            fake.request("GET", "/fake/requests?clear=1")
            e0 = exposures()
            mark = build(library(ms))
            wait_until("the first dark exposure", lambda: exposures()["started"] > e0["started"])
            t = time.time()
            cancel()
            ended(mark, f"a cancel on a camera that {label}")
            took, e1 = time.time() - t, exposures()
            expect((e1["started"] - e0["started"], e1["aborted"] - e0["aborted"]) == (1, 0),
                   f"the exposures of a camera that {label}: {e0} -> {e1}")
            # not polled through the whole exposure
            polls = fake.request("GET", "/fake/requests")["camera"].get("GET imageready", 0)
            expect(polls < 20, f"{polls} imageready polls of a camera that {label}")
            out.append(f"on a camera that {label}: its {ms} ms exposure over after {took:.1f} s")

        # a build after all that completes, and replaces the library (clear_existing)
        camera_can(abort=True, stop=True, shutter=False, timed=False)
        mark = build(library(DARK_EXPOSURES_MS[0]))
        cli.wait_events(mark, "DarkLibraryBuildComplete", timeout=60, abort_on=("DarkLibraryBuildFailed",))
        calibration_files(cli, dark_library_loaded=True, dark_count_loaded=1)
        expect(dark_dir_hashes(status) != files, "the build after the cancelled ones did not save its library")
        out.append("a new build completes")
    finally:
        fake.request("PUT", "/fake/exposures", {"abort": "true", "stop": "true", "shutter": "false", "timed": "false"})
        for client in (other, *extra):
            client.close()
    # the frames of the scenarios after this one are the fake's own, as the scenario before left it
    cli.call("set_dark_library_enabled", {"enabled": False})
    cli.call("delete_calibration_files", {"delete_dark_library": True, "delete_defect_map": False})
    calibration_files(cli, dark_library_loaded=False, defect_map_loaded=False, auto_load_darks=False,
                      auto_load_defect_map=False, dark_library_exists=status0["dark_library_exists"])
    return "cancelled " + "; ".join(out)


# N5: the exposure choice (#115 step 6, S6.2, drops the hidden Exposure combo box set_exposure goes through)
# get_exposure_durations: the Exposure choice's durations, the custom duration (/CustomExposureDuration, 30 s in a new
# profile) last (src/exposure_choice.cpp)
EXPOSURE_DURATIONS = [10, 20, 50, 100, 200, 500, 1000, 1500, 2000, 2500, 3000, 3500, 4000, 4500, 5000, 6000, 7000,
                      8000, 9000, 10000, 15000, 30000]
# MyFrame::ExposureDurationSummary with Auto selected, at a new profile's auto-exposure settings
AUTO_SUMMARY = "Auto (min = 1000 ms, max = 5000 ms, SNR = 6.00)"
SET_EXPOSURE_REFUSED = (1, "could not set exposure duration")
JSONRPC_INVALID_PARAMS = -32602


def set_exposure(cli, value):
    """set_exposure: (the response's result or error, the GuideParamChange "Exposure" values it sent). The event is
    written before the response on the same connection, so it is in by the time the response is."""
    mark = cli.mark()
    msg = cli.request("set_exposure", {"exposure": value})
    evs = [e.get("Value") for e in cli.events_since(mark, ("GuideParamChange",)) if e.get("Name") == "Exposure"]
    if msg.get("error"):
        return (msg["error"].get("code"), msg["error"].get("message")), evs
    return msg.get("result"), evs


def scenario_exposure_choice(cli):
    """N5: set_exposure through each duration of get_exposure_durations, Auto (-1, and any negative value), the
    custom duration (the list's last) and refused values, pinned before S6.2 drops the combo box it selects in. Each
    change sends one GuideParamChange "Exposure" with MyFrame::ExposureDurationSummary ("<ms> ms", or the Auto
    summary) and none when nothing changes; get_exposure reads the duration, and with Auto still the last one, until
    a capture starts (PhdController's start resets it to the auto maximum). A value that is none of the durations
    (0 included) fails with error 1 and changes nothing; a value that is not an integer is refused as invalid params.
    Back at 500 ms after it."""
    expect(cli.call("get_exposure_durations") == EXPOSURE_DURATIONS,
           f"get_exposure_durations {cli.call('get_exposure_durations')}, expected {EXPOSURE_DURATIONS}")
    current = cli.call("get_exposure")
    expect(current == 500, f"get_exposure {current} before the table, expected the lane's 500")
    # (value, the result, the events, get_exposure after it)
    table = [(500, 0, [], 500)]  # the exposure it already has: no event
    table += [(ms, 0, [f"{ms} ms"], ms) for ms in EXPOSURE_DURATIONS if ms != 500]  # each a change from the one before
    last = EXPOSURE_DURATIONS[-1]
    table += [
        (-1, 0, [AUTO_SUMMARY], last),  # Auto: get_exposure still the last duration until a capture starts
        (-1, 0, [], last),
        (-2, 0, [], last),  # any negative value is Auto
        (last, 0, [f"{last} ms"], last),  # the custom duration, from Auto: a change even at the same value
        (1234, SET_EXPOSURE_REFUSED, [], last),
        (0, SET_EXPOSURE_REFUSED, [], last),
        (29999, SET_EXPOSURE_REFUSED, [], last),
        (1.5, (JSONRPC_INVALID_PARAMS, "expected exposure param"), [], last),
        ("500", (JSONRPC_INVALID_PARAMS, "expected exposure param"), [], last),
        (500, 0, ["500 ms"], 500),
    ]
    for value, want, want_evs, want_exp in table:
        got, evs = set_exposure(cli, value)
        exp = cli.call("get_exposure")
        expect((got, evs, exp) == (want, want_evs, want_exp),
               f"set_exposure {value!r}: {got!r}, Exposure events {evs}, get_exposure {exp}; expected {want!r}, "
               f"{want_evs}, {want_exp}")
    refused = sum(1 for _, want, _, _ in table if want != 0)
    return (f"{len(table)} set_exposure calls: the {len(EXPOSURE_DURATIONS)} durations (the custom {last} ms last, "
            "500 ms first, unchanged), "
            f"Auto (-1, -2), the custom duration from Auto and {refused} refused values, then 500 ms")


def fits_card(data, key):
    """The value of a FITS header card (quotes and comment taken off), or None."""
    for off in range(0, len(data), 80):
        card = data[off:off + 80].decode("ascii", errors="replace")
        if card[:8].strip() == "END":
            return None
        if card[:8].strip() == key and card[8:10] == "= ":
            return card[10:].split("/")[0].strip().strip("'").strip()
    return None


def angle_diff(a, b):
    """a - b in degrees, in (-180, 180]."""
    d = (a - b) % 360.0
    return d - 360.0 if d > 180.0 else d


def scenario_calibration_truth(cli, fake, args):
    """The calibration measures the fake's true camera angle and rates: a camera at PHYSICS_CAMERA_ANGLE_DEG, the
    mount at Dec PHYSICS_DEC (RA moving cos(Dec) as far) with Dec backlash, seeing, drift and periodic error. The
    guider's xAngle/yAngle must be within TRUTH_ANGLE_DEG of the truth and xRate/yRate within TRUTH_RATE_FRACTION."""
    # a target an hour west of the meridian, so the slew keeps the mount on its side of the pier
    lst = fake.telescope("siderealtime")
    dec = fake.slew((lst - 1.0) % 24.0, PHYSICS_DEC)
    expect(abs(dec - PHYSICS_DEC) < 1e-6, f"the fake mount reads Dec {dec} after the slew")
    pos = loop_and_find_star(cli)

    evs, done = guide_with_recalibration(cli, args.guide_steps, args.calibration_timeout)
    legs = check_full_calibration(evs)
    check_guide_request_order(evs)
    cal = cli.call("get_calibration_data", {"which": "Mount"})
    truth = fake.truth()
    expect(cal.get("calibrated") is True, f"not calibrated: {cal}")
    expect(abs(cal.get("declination", 0) - PHYSICS_DEC) < 0.5, f"calibration declination {cal.get('declination')}")
    # get_calibration_data reports the rates in px/s, /fake/truth in px/ms
    want = {"xAngle": truth["x_angle_deg"], "yAngle": truth["y_angle_deg"],
            "xRate": truth["ra_rate_px_per_ms"] * 1000.0, "yRate": truth["dec_rate_px_per_ms"] * 1000.0}
    errs = {"xAngle": angle_diff(cal["xAngle"], want["xAngle"]), "yAngle": angle_diff(cal["yAngle"], want["yAngle"]),
            "xRate": cal["xRate"] / want["xRate"] - 1.0, "yRate": cal["yRate"] / want["yRate"] - 1.0}
    got = ", ".join(f"{k} {cal[k]} (truth {want[k]:.4g}, {'off' if k.endswith('Angle') else 'error'} "
                    f"{errs[k]:+.2f}{' deg' if k.endswith('Angle') else ''})" for k in want)
    for k in ("xAngle", "yAngle"):
        expect(abs(errs[k]) <= TRUTH_ANGLE_DEG, f"{k} off the truth by more than {TRUTH_ANGLE_DEG} deg: {got}")
    for k in ("xRate", "yRate"):
        expect(abs(errs[k]) <= TRUTH_RATE_FRACTION, f"{k} off the truth by more than "
                                                   f"{TRUTH_RATE_FRACTION:.0%}: {got}")
    return (f"star at {pos}, calibration steps {legs}, {got}; settled in {done.get('TotalFrames')} frames")


def steps_between(evs, first, last):
    """The GuideStep events after evs[first] and before evs[last]."""
    return [e for e in evs[first + 1:last] if e["Event"] == "GuideStep"]


def scenario_dither_and_settle(cli, fake, args):
    """A `dither` of DITHER_AMOUNT px with a settle while guiding: GuidingDithered moves the lock by the dither
    mapped through the fake's true camera angles, exactly one SettleDone with Status 0, the GuideSteps start
    the lock's move away from the new lock and are corrected to within the settle pixels, and the true star
    (the fake's field offset) followed the lock."""
    expect(cli.call("get_app_state") == "Guiding", "not guiding before the dither")
    lock0 = cli.call("get_lock_position")
    truth0 = fake.truth()
    field0 = truth0["field_offset_px"]
    start = cli.mark()
    expect(cli.call("dither", {"amount": DITHER_AMOUNT, "raOnly": False, "settle": SETTLE}) == 0,
           "dither did not return 0")
    dithered = cli.wait_events(start, "GuidingDithered", timeout=30, abort_on=GUIDE_FAILURES)[0]
    done = cli.wait_events(start, "SettleDone", timeout=SETTLE["timeout"] + 30, abort_on=GUIDE_FAILURES)[0]
    expect(done.get("Status") == 0, f"SettleDone {strip(done)}, expected Status 0")
    expect(not done.get("Error"), f"SettleDone has an error: {strip(done)}")
    evs = cli.events_since(start)
    after = evs.index(done) + start + 1
    cli.wait_events(after, "GuideStep", count=3, timeout=60, abort_on=GUIDE_FAILURES)
    lock1 = cli.call("get_lock_position")
    field1 = fake.truth()["field_offset_px"]
    evs = cli.events_since(start)
    names = [e["Event"] for e in evs]
    expect(names.count("SettleDone") == 1, f"{names.count('SettleDone')} SettleDone events for one dither")
    expect(names.count("GuidingDithered") == 1, f"{names.count('GuidingDithered')} GuidingDithered events")
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the dither settled")
    # the order Ara consumes: the lock moves, then the settle as for a guide request
    seq = " ".join(n for n in names if n in CONTRACT_EVENTS + ("LockPositionSet", "GuidingDithered")) + " "
    expect(re.fullmatch(r"(GuideStep )*LockPositionSet GuidingDithered SettleBegin ((Settling|GuideStep) )*"
                        r"SettleDone (GuideStep )*", seq), f"dither event order: {seq.strip()}")

    d_ra, d_dec = dithered["dx"], dithered["dy"]
    expect(max(abs(d_ra), abs(d_dec)) <= DITHER_AMOUNT + 1e-6, f"dither {d_ra}, {d_dec} over {DITHER_AMOUNT} px")
    lock_dx, lock_dy = lock1[0] - lock0[0], lock1[1] - lock0[1]
    lock_move = math.hypot(lock_dx, lock_dy)
    # The dither is in mount axes (RA, Dec px), the lock in camera px. The guider maps one onto the other with
    # its calibration (MountToCamera in src/calibration_transform.cpp): dRa along xAngle and dDec along yAngle,
    # as a rotation by xAngle that keeps the length, mirrored when yAngle is on the other side. So with the
    # fake's true angles the lock must move by that vector, to within the rotation the calibration's xAngle may
    # be off by (TRUTH_ANGLE_DEG). An RA dither landing on the Dec axis, or a mirror the wrong way, misses it by
    # about the dither's length. (MoveLockPosition reflects the dither near the frame's edge; the star is not.)
    # The dither is random and differs from run to run (#173), so it can be well under a pixel, where the rotation
    # allows next to nothing: the tolerance also allows the rounding, get_lock_position's 0.01 px on each
    # coordinate (so up to 0.01 px per axis on the move, 0.0142 px together) and GuidingDithered's 0.001 px.
    xa, ya = math.radians(truth0["x_angle_deg"]), math.radians(truth0["y_angle_deg"])
    want_dx = d_ra * math.cos(xa) + d_dec * math.cos(ya)
    want_dy = d_ra * math.sin(xa) + d_dec * math.sin(ya)
    lock_miss = math.hypot(lock_dx - want_dx, lock_dy - want_dy)
    lock_tol = 2.0 * math.sin(math.radians(TRUTH_ANGLE_DEG) / 2.0) * math.hypot(d_ra, d_dec) + 0.015
    expect(lock_miss <= lock_tol,
           f"the lock moved ({lock_dx:+.2f}, {lock_dy:+.2f}) px for a dither of RA {d_ra:+.2f} Dec {d_dec:+.2f} px, "
           f"expected ({want_dx:+.2f}, {want_dy:+.2f}) from the true angles: {lock_miss:.3f} px off (at most "
           f"{lock_tol:.3f})")
    steps = steps_between(evs, names.index("GuidingDithered"), names.index("SettleDone"))
    expect(len(steps) >= 2, f"{len(steps)} GuideSteps between the dither and SettleDone")
    first, last = steps[0], steps[-1]
    first_dist, last_dist = math.hypot(first["dx"], first["dy"]), math.hypot(last["dx"], last["dy"])
    # the first step sees the star where it was, so (dx, dy) = star - lock is about minus the lock's move (plus
    # the guiding error before it)
    first_miss = math.hypot(first["dx"] + lock_dx, first["dy"] + lock_dy)
    expect(first_miss < 1.0,
           f"first GuideStep after the dither at ({first['dx']:+.2f}, {first['dy']:+.2f}) px from the lock, the lock "
           f"moved ({lock_dx:+.2f}, {lock_dy:+.2f}): {first_miss:.2f} px off")
    # (a dither under a pixel may sit inside the algorithms' minimum move)
    expect(lock_move < 1.0 or first.get("RADuration", 0) > 0 or first.get("DECDuration", 0) > 0,
           f"no correction on the first GuideStep after a {lock_move:.2f} px dither: {strip(first)}")
    expect(last_dist <= SETTLE["pixels"], f"last GuideStep before SettleDone {last_dist:.2f} px from the lock")
    # the true star went where the lock went: the fake's field moved by the lock's move, as a vector, to within
    # the guiding error before the dither and after the settle (a few tenths of a px with this seeing, drift and
    # PE), well under the lock's move, so a star that stayed put or moved elsewhere fails
    star_dx, star_dy = field1["x"] - field0["x"], field1["y"] - field0["y"]
    off = math.hypot(star_dx - lock_dx, star_dy - lock_dy)
    expect(off <= TRUE_STAR_PX,
           f"the true star moved ({star_dx:+.2f}, {star_dy:+.2f}) px, the lock ({lock_dx:+.2f}, {lock_dy:+.2f}): "
           f"{off:.2f} px apart (at most {TRUE_STAR_PX})")
    dists = " ".join(f"{math.hypot(e['dx'], e['dy']):.2f}" for e in steps)
    return (f"dither RA {d_ra:+.2f} Dec {d_dec:+.2f} px, lock moved ({lock_dx:+.2f}, {lock_dy:+.2f}) px, "
            f"{lock_miss:.3f} px from the true angles' ({want_dx:+.2f}, {want_dy:+.2f}); GuideSteps {dists} px to "
            f"SettleDone in {done.get('TotalFrames')} frames; true star {off:.2f} px from the lock's move")


def scenario_dither_at_the_edge(cli, work):
    """#358: near the frame's edge a dither that would leave the frame is made mirrored. GuidingDithered and the guide
    log must give the dither that was made, not the one that was asked for: the lock moves by it, mapped through the
    calibration's angles. The guide output is off, so the star stays while the lock is put in the corner; fast recenter
    is off, or the last dither's recenter would move the mount after the lock is back."""
    expect(cli.call("get_app_state") == "Guiding", "not guiding before the dithers")
    cal = cli.call("get_calibration_data", {"which": "Mount"})
    xa, ya = math.radians(cal["xAngle"]), math.radians(cal["yAngle"])
    side = 1 if math.sin(ya - xa) > 0 else -1  # as MountToCamera: Dec square to RA, on yAngle's side
    lock = cli.call("get_lock_position")
    w, h = cli.call("get_camera_frame_size")
    corner = [w - cli.call("get_search_region") - 3, h - cli.call("get_search_region") - 3]  # 1 px inside both limits
    logs = glob.glob(os.path.join(work, "**", "PHD2_GuideLog_*.txt"), recursive=True)
    expect(logs, "no guide log")
    at = {f: os.path.getsize(f) for f in logs}
    off = []
    recenter = cli.call("get_guider_options")["FastRecenter"]
    cli.call("set_guider_options", {"FastRecenter": False})
    cli.call("set_guide_output_enabled", {"enabled": False})
    try:
        for i in range(EDGE_DITHERS):
            cli.call("set_lock_position", {"x": corner[0], "y": corner[1], "exact": True})
            start = cli.mark()
            expect(cli.call("dither", {"amount": 5, "raOnly": False,
                                       "settle": {"pixels": 2000, "time": 0, "timeout": 20}}) == 0, "dither failed")
            d = cli.wait_events(start, "GuidingDithered", timeout=10, abort_on=GUIDE_FAILURES)[0]
            cli.wait_events(start, "SettleDone", timeout=30, abort_on=GUIDE_FAILURES)
            now = cli.call("get_lock_position")
            want = (d["dx"] * math.cos(xa) - side * d["dy"] * math.sin(xa),
                    d["dx"] * math.sin(xa) + side * d["dy"] * math.cos(xa))
            miss = math.hypot(now[0] - corner[0] - want[0], now[1] - corner[1] - want[1])
            if miss > 0.1:
                off.append(f"reported RA {d['dx']:+.2f} Dec {d['dy']:+.2f}, {miss:.2f} px from the lock's move")
    finally:
        cli.call("set_lock_position", {"x": lock[0], "y": lock[1], "exact": True})
        cli.call("set_guide_output_enabled", {"enabled": True})
        cli.call("set_guider_options", {"FastRecenter": recenter})
    expect(not off, f"{len(off)} of {EDGE_DITHERS} dithers in the frame's corner are not reported as made: {off[0] if off else ''}")

    # in the guide log a dither's SET LOCK POSITION line has the position of its DITHER line
    text = ""
    for f, size in at.items():
        with open(f, encoding="utf-8", errors="replace") as fh:
            fh.seek(size)
            text += fh.read()
    pairs = re.findall(r"SET LOCK POSITION, new lock pos = ([\d., ]+)\nINFO: DITHER by .*, new lock pos = ([\d., ]+)\n", text)
    expect(len(pairs) == EDGE_DITHERS, f"{len(pairs)} SET LOCK POSITION / DITHER line pairs for {EDGE_DITHERS} dithers")
    wrong = [p for p in pairs if p[0] != p[1]]
    expect(not wrong, f"{len(wrong)} SET LOCK POSITION lines without the new position, the first {wrong[0] if wrong else ''}")
    after = cli.mark()
    cli.wait_events(after, "GuideStep", count=5, timeout=60, abort_on=GUIDE_FAILURES)
    return f"{EDGE_DITHERS} dithers of 5 px in the frame's corner reported as made, and so in the guide log"


def scenario_many_dithers(cli):
    """#358: random dithers start from the last one, but each that would end over DITHER_LIMIT times its amount from the
    start on an axis is turned around, so they do not wander off. set_lock_position makes a new start. The guide output
    and fast recenter are off, as in scenario_dither_at_the_edge."""
    expect(cli.call("get_app_state") == "Guiding", "not guiding before the dithers")
    amount = 3
    limit = DITHER_LIMIT * amount * cli.call("get_dither_settings")["ScaleFactor"]
    cal = cli.call("get_calibration_data", {"which": "Mount"})
    xa, ya = math.radians(cal["xAngle"]), math.radians(cal["yAngle"])
    side = 1 if math.sin(ya - xa) > 0 else -1
    lock = cli.call("get_lock_position")
    recenter = cli.call("get_guider_options")["FastRecenter"]
    cli.call("set_guider_options", {"FastRecenter": False})
    cli.call("set_guide_output_enabled", {"enabled": False})
    ra = dec = far = 0.0
    try:
        cli.call("set_lock_position", {"x": lock[0], "y": lock[1], "exact": True})
        for i in range(MANY_DITHERS):
            start = cli.mark()
            expect(cli.call("dither", {"amount": amount, "raOnly": False,
                                       "settle": {"pixels": 2000, "time": 0, "timeout": 20}}) == 0, "dither failed")
            d = cli.wait_events(start, "GuidingDithered", timeout=10, abort_on=GUIDE_FAILURES)[0]
            cli.wait_events(start, "SettleDone", timeout=30, abort_on=GUIDE_FAILURES)
            ra, dec = ra + d["dx"], dec + d["dy"]
            far = max(far, abs(ra), abs(dec))
        now = cli.call("get_lock_position")
    finally:
        cli.call("set_lock_position", {"x": lock[0], "y": lock[1], "exact": True})
        cli.call("set_guide_output_enabled", {"enabled": True})
        cli.call("set_guider_options", {"FastRecenter": recenter})
    expect(far <= limit + 0.1, f"{MANY_DITHERS} dithers of {amount} px went {far:.2f} px from the start on an axis, "
                               f"limit {limit:.0f}")
    want = (ra * math.cos(xa) - side * dec * math.sin(xa), ra * math.sin(xa) + side * dec * math.cos(xa))
    miss = math.hypot(now[0] - lock[0] - want[0], now[1] - lock[1] - want[1])
    expect(miss < 0.5, f"the lock is {miss:.2f} px from the sum of the dithers")
    after = cli.mark()
    cli.wait_events(after, "GuideStep", count=5, timeout=60, abort_on=GUIDE_FAILURES)
    return f"{MANY_DITHERS} dithers of {amount} px, at most {far:.1f} px from the start on an axis (limit {limit:.0f})"


def scenario_clouds(cli, fake, args):
    """Clouds while guiding: CLOUD_FRAMES frames with no star (CLOUD_DIM) are one StarLost each, each one the
    guider finding no star (NO_STAR_ERRORS), guiding is not stopped (get_app_state reads LostLock or Guiding
    meanwhile, doc/jsonrpc_api.md), and the star is found again on the first clear frame, with the GuideSteps
    going on after it."""
    expect(cli.call("get_app_state") == "Guiding", "not guiding before the clouds")
    start = cli.mark()
    fake.clouds(CLOUD_FRAMES, CLOUD_DIM)
    states = set()
    deadline = time.time() + 60
    while len(cli.events_since(start, ("StarLost",))) < CLOUD_FRAMES:
        states.add(cli.call("get_app_state"))
        bad = cli.events_since(start, GUIDE_FAILURES)
        expect(not bad, f"{bad[0]['Event'] if bad else ''} while clouded: {strip(bad[0]) if bad else ''}")
        expect(time.time() < deadline, f"{len(cli.events_since(start, ('StarLost',)))} of {CLOUD_FRAMES} StarLost "
                                       f"events within 60 s of the clouds")
        time.sleep(0.2)
    lost = cli.events_since(start, ("StarLost",))
    last_lost = cli.events_since(start).index(lost[-1]) + start + 1
    resumed = cli.wait_events(last_lost, "GuideStep", count=5, timeout=60, abort_on=GUIDE_FAILURES)
    lost_now = cli.events_since(start, ("StarLost",))
    expect(len(lost_now) == CLOUD_FRAMES, f"{len(lost_now)} StarLost events for {CLOUD_FRAMES} clouded frames")
    for e in lost_now:
        code = e.get("ErrorCode")
        expect(code in NO_STAR_ERRORS and e.get("Status") == NO_STAR_ERRORS[code],
               f"a clouded frame is not a frame with no star found ({NO_STAR_ERRORS}): {strip(e)}")
    expect(states <= {"Guiding", "LostLock"}, f"app states while clouded: {sorted(states)}")
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the clouds")
    # the first frame after the clouds is a GuideStep: the star was reacquired at once
    frames = [e.get("Frame") for e in lost_now]
    expect(resumed[0].get("Frame") == frames[-1] + 1,
           f"first GuideStep after the clouds is frame {resumed[0].get('Frame')}, the last StarLost {frames[-1]}")
    statuses = ", ".join(f"{e.get('Frame')} {e.get('Status')!r}" for e in lost_now)
    return (f"{len(lost_now)} StarLost ({statuses}), states seen {sorted(states)}; GuideSteps again from frame "
            f"{resumed[0].get('Frame')}")


def scenario_cloud_clears(cli, fake, args):
    """#342: thin cloud for long enough that the mass check's median is the dimmed star's, a few frames with no star,
    then a clear sky: the star is back at six times the brightness, and is guided on at once. It was reported lost
    ("mass changed", ErrorCode 7) for about 20 s. A brighter star that comes into the search region is still not taken
    for the guide star."""
    expect(cli.call("get_app_state") == "Guiding", "not guiding before the thin cloud")

    def clouds_left():
        return fake.request("GET", "/fake/state")["clouds"]["frames"]

    def wait_clouds():
        deadline = time.time() + 120
        while clouds_left() > 0:
            expect(time.time() < deadline, "the clouds are not over after 120 s")
            time.sleep(0.05)

    fake.clouds(THIN_CLOUD_FRAMES, THIN_CLOUD_DIM)
    wait_clouds()
    fake.clouds(CLOUD_FRAMES, CLOUD_DIM)
    wait_clouds()
    clear = cli.mark()
    steps = cli.wait_events(clear, "GuideStep", count=20, timeout=60, abort_on=GUIDE_FAILURES)
    lost = cli.events_since(clear, ("StarLost",))
    changed = [e for e in lost if e.get("ErrorCode") == MASS_CHANGED]
    expect(not changed, f"{len(changed)} 'mass changed' StarLost after the cloud cleared, the first "
                        f"{strip(changed[0]) if changed else ''}")
    gone = [e for e in lost if e.get("ErrorCode") in NO_STAR_ERRORS]
    expect(len(gone) <= 1, f"{len(gone)} frames without a star after the cloud cleared, expected at most the last clouded one")

    # a brighter star, not moving with the field, inside the search region
    lock = cli.call("get_lock_position")
    start = cli.mark()
    fake.request("PUT", "/fake/decoy", {"x": lock[0] + 10, "y": lock[1] + 1, "flux": NEIGHBOUR_FLUX})
    try:
        rejected = cli.wait_events(start, "StarLost", count=3, timeout=30, abort_on=GUIDE_FAILURES)
    finally:
        fake.request("PUT", "/fake/decoy", {"clear": "true"})
    expect(all(e.get("ErrorCode") == MASS_CHANGED for e in rejected), f"a brighter neighbour: {[strip(e) for e in rejected]}")
    far = [e for e in cli.events_since(start, ("GuideStep",)) if math.hypot(e["dx"], e["dy"]) > 3]
    expect(not far, f"guided on the neighbour: {strip(far[0]) if far else ''}")
    after = cli.mark()
    cli.wait_events(after, "GuideStep", count=5, timeout=60, abort_on=GUIDE_FAILURES)
    return (f"{len(steps)} GuideSteps after the cloud, {len(lost)} StarLost, none 'mass changed'; a brighter neighbour "
            f"at 10 px rejected in {len(rejected)} frames, then guiding again")


def scenario_one_way_dec_start(cli, fake, args):
    """A guide start with a one-direction Dec guide mode and the star on the side that mode never corrects (RC51
    2026-12-17: North only, the calibration ended 2.8 px on the South side, and the star sat there until the drift
    brought it back 190 s later, past the settle's timeout). The mode is the one that corrects the fake's Dec drift,
    as the Guiding Assistant picks it (the drift moves the star North on the sensor: South only), and the star is
    moved ONE_WAY_START_PX the other way, where only North pulses bring it back. The guide request (no
    recalibration) must settle with Status 0, sending North pulses against the mode, and once a South pulse has
    gone no North pulse may follow (one correction, no ping-pong through the backlash). The mode is back to Auto
    after."""
    expect(cli.call("get_app_state") == "Guiding", "not guiding before the one-direction start")
    truth = fake.truth()
    expect(truth["drift_px_per_min"]["dec"] > 0, f"the physics fake's Dec drift is not North: {truth}")
    cli.call("set_dec_guide_mode", {"mode": "South"})
    expect(cli.call("get_dec_guide_mode") == "South", "Dec guide mode is not South")
    try:
        yc, ys = math.cos(math.radians(truth["y_angle_deg"])), math.sin(math.radians(truth["y_angle_deg"]))
        # a North pulse moves the star towards yAngle, so the star moved away from it needs North pulses
        fake.request("PUT", "/fake/shift", {"dx": -ONE_WAY_START_PX * yc, "dy": -ONE_WAY_START_PX * ys})
        start = cli.mark()
        expect(cli.call("guide", {"settle": SETTLE, "recalibrate": False}) == 0, "guide did not return 0")
        done = cli.wait_events(start, "SettleDone", timeout=SETTLE["timeout"] + 30, abort_on=GUIDE_FAILURES)[0]
        expect(done.get("Status") == 0, f"SettleDone {strip(done)}, expected Status 0: the star on the side a South-only "
                                         f"mode does not correct was not brought back")
        after = cli.events_since(start).index(done) + start + 1
        cli.wait_events(after, "GuideStep", count=ONE_WAY_STEPS_AFTER, timeout=60, abort_on=GUIDE_FAILURES)
        steps = [e for e in cli.events_since(start) if e["Event"] == "GuideStep"]
        dirs = [e.get("DECDirection") for e in steps if e.get("DECDuration", 0) > 0]
        expect("North" in dirs, f"no North pulse against the South-only mode: Dec pulses {dirs}")
        if "South" in dirs:
            later = dirs[dirs.index("South"):]
            expect("North" not in later, f"a North pulse after a South one (ping-pong): Dec pulses {dirs}")
        north = dirs.count("North")
        return (f"star {ONE_WAY_START_PX} px on the North-pulse side, settled in {done.get('TotalFrames')} frames; "
                f"Dec pulses {' '.join(d[0] for d in dirs)} ({north} against the mode)")
    finally:
        cli.call("set_dec_guide_mode", {"mode": "Auto"})


def measure_backlash(cli, fake, stick):
    """A Guiding Assistant run with the backlash test, from guiding. With stick, the Dec axis sticks at the last but
    one South move. Returns the GuidingAssistantDone event."""
    expect(cli.call("get_app_state") == "Guiding", "not guiding before the backlash measurement")
    start = cli.mark()
    cli.call("guiding_assistant_start", {"duration_s": BACKLASH_SAMPLING_S, "measure_backlash": True})
    deadline = time.time() + BACKLASH_SAMPLING_S + 300
    while stick:
        expect(time.time() < deadline, "the backlash test never got to its last but one South move")
        progress = cli.events_since(start, ("GuidingAssistantProgress", "GuidingAssistantDone"))
        last = progress[-1] if progress else {}
        expect(last.get("Event") != "GuidingAssistantDone", f"the run ended before the Dec axis stuck: {strip(last)}")
        south = re.fullmatch(r"Moving South for \d+ ms, step (\d+) / (\d+)", last.get("backlash_status", ""))
        if south and int(south[1]) >= int(south[2]) - 1:
            fake.dec_stick(BACKLASH_STICK_MS)
            break
        time.sleep(0.05)
    return cli.wait_events(start, "GuidingAssistantDone", timeout=max(1.0, deadline - time.time()),
                           abort_on=("StarLost", "GuidingStopped"))[0]


def scenario_backlash_measurement(cli, fake, args):
    """The Guiding Assistant's backlash test reads the fake's true Dec backlash, and does not report a value its own
    trial pulse contradicts (#350)."""
    true_ms = fake.truth()["dec_backlash_ms"]
    good = measure_backlash(cli, fake, stick=False)
    expect(good.get("state") == "done" and good.get("backlash_result") == "valid", f"backlash test: {strip(good)}")
    ms, sigma = good["backlash_ms"], good["backlash_sigma_ms"]
    expect(0 < sigma and abs(ms - true_ms) <= 3 * sigma, f"measured {ms} +/- {sigma} ms, the fake has {true_ms:g}")
    expect(good["recommendations"].get("dec_backlash_ms") == ms // 10 * 10, f"recommended: {good['recommendations']}")

    cli.wait_events(cli.mark(), "GuideStep", count=5, timeout=60, abort_on=GUIDE_FAILURES)
    bad = measure_backlash(cli, fake, stick=True)
    expect(bad.get("state") == "done" and bad.get("backlash_result") == "aborted",
           f"backlash test with a sticking Dec axis: {strip(bad)}")
    expect("not reliable" in bad.get("backlash_status", ""), f"no reason in backlash_status: {strip(bad)}")
    left = [k for k in ("backlash_ms", "backlash_sigma_ms", "backlash_px") if k in bad]
    expect(not left, f"{left} in a result that is not reliable: {strip(bad)}")
    expect("dec_backlash_ms" not in bad["recommendations"], f"recommended: {bad['recommendations']}")
    code, msg = call_error(cli, "guiding_assistant_apply", {"which": ["dec_backlash"]})
    expect(code == 1, f"apply dec_backlash with no reliable result: {code} {msg!r}")
    return (f"{ms} +/- {sigma} ms measured of {true_ms:g}; with the axis sticking for {BACKLASH_STICK_MS} ms: "
            f"{bad['backlash_result']!r}, no value, apply refused ({msg!r})")


def run_smoke(args, fake, work):
    cmd = [sys.executable, os.path.join(REPO, "scripts", "phd2_rpc_smoke.py"), "--port", str(args.rpc_port),
           "--timeout", "30", "--calibration-timeout", str(args.calibration_timeout),
           "--fake-alpaca-url", fake.url]
    print(f"e2e: running {' '.join(cmd)}", flush=True)
    with open(os.path.join(work, "smoke.out"), "wb") as out:
        proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=args.smoke_timeout,
                              check=False)
        out.write(proc.stdout)
    text = proc.stdout.decode("utf-8", errors="replace")
    summary = [line for line in text.splitlines() if line.startswith("SMOKE RESULT") or line.startswith("FAIL")]
    expect(proc.returncode == 0, "smoke failed:\n" + "\n".join(summary))
    return summary[-1] if summary else "ok"


def setup_profile(cli, fake):
    """A new profile on the fake camera and mount, connected. Returns the profile to go back to."""
    base = cli.call("get_profile")
    name = f"e2e_{int(time.time())}"
    cli.call("create_profile", {"name": name, "select": True})
    cli.call("set_alpaca_server", {"host": fake.host, "port": fake.port, "camera_device": 0, "telescope_device": 0})
    cli.call("set_selected_camera", {"camera": f"Alpaca Camera [{fake.host}:{fake.port}/0]"})
    cli.call("set_selected_mount", {"mount": f"Alpaca Mount [{fake.host}:{fake.port}/0]"})
    cli.call("set_exposure", {"exposure": 500})
    cli.call("set_connected", {"connected": True}, timeout=60)
    expect(cli.call("get_connected") is True, "the equipment did not connect")
    return base, name


def teardown_profile(cli, base, name):
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    cli.call("set_connected", {"connected": False}, timeout=60)
    cli.call("set_profile", {"id": base["id"]})
    cli.call("delete_profile", {"name": name, "delete_dark_files": True})
    return f"disconnected; profile {base.get('name')} again, {name} deleted"


def collect_logs(daemon, work):
    """Copy the daemon's debug and guide logs into the work dir root, where CI uploads them from."""
    src = os.path.join(daemon.home, "PHD2")
    if os.path.isdir(src):
        for f in os.listdir(src):
            shutil.copy(os.path.join(src, f), os.path.join(work, f))


def lane_steps(lane, step, cli, fake, args, ctx):
    """The scenarios of a lane, in order; a scenario that needs the one before it runs only after it passed."""

    def connect():
        ctx["base"], ctx["name"] = setup_profile(cli, fake)
        return f"profile {ctx['name']}"

    if lane == "main":
        step("HTTP data port before the first frame (N2)", lambda: scenario_http_before_first_frame(args))
        if not args.skip_smoke:
            step("smoke (phd2_rpc_smoke.py)", lambda: run_smoke(args, fake, ctx["work"]))
        if step("connect the fake camera and mount", connect):
            step("JSON-RPC clients that close at once (#270)", lambda: scenario_rpc_client_churn(cli, args))
            step("noise reduction is the one in effect when the frame was scheduled (#210)",
                 lambda: scenario_noise_reduction_at_schedule(cli))
            step("HTTP data port: /api/frame.jpg and /api/capture (N2)",
                 lambda: scenario_http_frame_and_capture(cli, args, ctx["work"]))
            step("dark library and defect map (N3)", lambda: scenario_dark_library(cli, fake, args, ctx["work"]))
            step("cancel a dark build (openastro-ara#2321)",
                 lambda: scenario_cancel_dark_build(cli, fake, args, ctx["work"]))
            step("exposure choice: set_exposure, GuideParamChange and get_exposure (N5)",
                 lambda: scenario_exposure_choice(cli))
            if step("calibrate and guide (event order)", lambda: scenario_calibrate_and_guide(cli, args)):
                step("guide history matches the GuideSteps (#133)", lambda: scenario_guide_history(cli))
                if step("recalibrate on a new target", lambda: scenario_new_target(cli, fake, args)):
                    if step("frame drops while guiding (#136)", lambda: scenario_frame_drops(cli, fake, args)):
                        step("a star lost with subframes on is found again (#347)",
                             lambda: scenario_subframe_star_lost(cli, fake))
        return
    # physics: one calibration, then the guiding scenarios on it
    if step("connect the fake camera and mount", connect) and step(
            f"calibration truth (camera {PHYSICS_CAMERA_ANGLE_DEG:g} deg, Dec {PHYSICS_DEC:g}, backlash)",
            lambda: scenario_calibration_truth(cli, fake, args)):
        step(f"dither {DITHER_AMOUNT} px and settle", lambda: scenario_dither_and_settle(cli, fake, args))
        step("dithers in the corner of the frame are reported as made (#358)",
             lambda: scenario_dither_at_the_edge(cli, ctx["work"]))
        step("many random dithers stay near the start (#358)", lambda: scenario_many_dithers(cli))
        step(f"clouds for {CLOUD_FRAMES} frames while guiding", lambda: scenario_clouds(cli, fake, args))
        step("thin cloud clears while guiding (#342)", lambda: scenario_cloud_clears(cli, fake, args))
        step("a one-direction Dec start on the wrong side settles",
             lambda: scenario_one_way_dec_start(cli, fake, args))
        step("the Guiding Assistant measures the Dec backlash (#350)",
             lambda: scenario_backlash_measurement(cli, fake, args))


def run_lane(lane, args, work, t0):
    """One daemon and one fake, the lane's scenarios, then the shutdown. Returns (passed, failures)."""
    failures, results = [], []
    fake = daemon = cli = None
    ctx = {"work": work}

    def step(name, fn):
        t = time.time()
        try:
            result = fn()
            results.append(name)
            print(f"PASS {name} ({time.time() - t:.0f} s): {result}", flush=True)
            return True
        except Failure as e:
            failures.append((name, str(e)))
            print(f"FAIL {name} ({time.time() - t:.0f} s): {e}", flush=True)
            return False
        except RunTimeout:  # ends the run, not just this step: the alarm only fires once
            raise
        except Exception as e:  # a bug in a check is a failed step, and the daemon is still shut down after it
            failures.append((name, repr(e)))
            print(f"FAIL {name} ({time.time() - t:.0f} s): {e!r}", flush=True)
            traceback.print_exc()
            return False

    try:
        fake = Fake(args.fake_port, work, PHYSICS_FAKE_ARGS if lane == "physics" else ())
        daemon = Daemon(args, work)
        cli = Client(args.rpc_port, daemon, os.path.join(work, "events.jsonl"), connect_timeout=120)
        print(f"e2e: daemon up on :{args.rpc_port} after {time.time() - t0:.0f} s", flush=True)
        lane_steps(lane, step, cli, fake, args, ctx)
    except (Failure, RunTimeout) as e:
        failures.append(("run", str(e)))
        print(f"FAIL run: {e}", flush=True)
    finally:
        signal.alarm(0)
        # a SIGTERM from here on must not cut the teardown short: it would leave the daemon running. It is recorded
        # instead, and the handler it replaced is put back once the teardown is done
        prev_term = signal.signal(signal.SIGTERM, lambda signum, frame: TERMINATED.append(signum))
        try:
            if cli is not None and daemon is not None and not daemon.exited():
                # leave the profile as it was, then shut down over the API
                if "name" in ctx:
                    step("disconnect and restore the profile", lambda: teardown_profile(cli, ctx["base"], ctx["name"]))
                step("shutdown", lambda: shutdown(cli, daemon))
        finally:
            if cli is not None:
                cli.close()
            if daemon is not None:
                daemon.kill()
                status = daemon.proc.returncode
                if status not in (0, None) and not any(n == "shutdown" for n, _ in failures):
                    failures.append(("daemon exit", f"the daemon exited with status {status}"))
                reports = daemon.sanitizer_reports()
                if reports:
                    failures.append(("sanitizers", "\n".join(reports[:20])))
                collect_logs(daemon, work)
            if fake is not None:
                fake.stop()
            signal.signal(signal.SIGTERM, prev_term)
    return results, failures


# Each SIGTERM this run received: on_term records it and ends the run; during a lane's teardown it is only recorded,
# so the teardown finishes, and the physics lane is then stopped at once instead of waited for
TERMINATED = []


# The lanes run beside the main lane by --lane all, each a child process on the main lane's instance and fake port +
# its offset: the physics lane (a second copy of this script) and the gear and faults lanes of
# scripts/e2e_equipment_scenarios.py
CHILD_LANES = (("physics", 1), ("gear", 2), ("faults", 3))


class LaneChild:
    """A lane run beside the main lane as a child process: its own daemon instance (--instance + offset), fake port
    (+ offset) and work dir (<work-dir>/<lane>). Its output is printed with a [<lane>]
    prefix as it comes."""

    def __init__(self, args, work, lane, offset):
        self.lane = lane
        self.work = os.path.join(work, lane)
        # its own whole-run timeout ends it before this one's, so it shuts its daemon down itself
        common = ["--phd2", args.phd2, "--instance", str(args.instance + offset), "--fake-port",
                  str(args.fake_port + offset), "--work-dir", self.work, "--timeout", str(max(60.0, args.timeout - 120.0))]
        if lane == "physics":
            cmd = [sys.executable, os.path.abspath(__file__), "--lane", "physics", *common,
                   "--calibration-timeout", str(args.calibration_timeout * PHYSICS_CALIBRATION_TIMEOUT_FACTOR),
                   "--guide-steps", str(args.guide_steps)]
        else:
            cmd = [sys.executable, os.path.join(REPO, "scripts", "e2e_equipment_scenarios.py"), "--lane", lane,
                   *common, "--calibration-timeout", str(args.calibration_timeout)]
        print(f"e2e: starting the {lane} lane: {' '.join(cmd)}", flush=True)
        self.proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.reader = threading.Thread(target=self._relay, daemon=True)
        self.reader.start()

    def _relay(self):
        for line in self.proc.stdout:
            print(f"[{self.lane}] " + line.decode("utf-8", errors="replace").rstrip("\n"), flush=True)

    def finish(self, timeout):
        """Wait for the lane, then SIGTERM it (and SIGKILL it if that does not end it) when the timeout passes or
        this run is terminated while it waits. Returns its failures."""
        # A SIGTERM here is only recorded: raised out of a wait it would leave the lane running
        prev_term = signal.signal(signal.SIGTERM, lambda signum, frame: TERMINATED.append(signum))
        try:
            deadline = time.time() + max(1.0, timeout)
            while self.proc.poll() is None and not TERMINATED and time.time() < deadline:
                try:
                    self.proc.wait(timeout=1)
                except subprocess.TimeoutExpired:
                    pass
            if self.proc.poll() is None:
                self.proc.terminate()  # its SIGTERM handler shuts its daemon and fake down
                try:
                    self.proc.wait(timeout=240)
                except subprocess.TimeoutExpired:
                    self.proc.kill()
                    self.proc.wait()
        finally:
            signal.signal(signal.SIGTERM, prev_term)
        self.reader.join(timeout=10)
        if self.proc.returncode != 0:
            return [(f"{self.lane} lane", f"exited with status {self.proc.returncode}; logs in {self.work}")]
        return []

    def ok(self):
        return self.proc.returncode == 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--phd2", required=True, help="the phd2.bin to run (an ASan/UBSan build in CI)")
    ap.add_argument("--instance", type=int, default=10, help="daemon instance (-i); JSON-RPC on 4400 + N - 1")
    ap.add_argument("--fake-port", type=int, default=11150, help="the fake Alpaca server's port")
    ap.add_argument("--display", default=DISPLAY_IGNORED,
                    help="ignored, accepted for older command lines: the daemon needs no X display (#115)")
    ap.add_argument("--auto-display-from", type=int, default=99, help="ignored, accepted for older command lines")
    ap.add_argument("--work-dir", required=True, help="the scratch HOME and every log go here (emptied first)")
    ap.add_argument("--timeout", type=float, default=2400, help="the whole run, seconds")
    ap.add_argument("--smoke-timeout", type=float, default=1200)
    ap.add_argument("--calibration-timeout", type=float, default=600,
                    help="seconds to CalibrationComplete, here and in the smoke script's #137 check (the physics "
                         f"lane gets {PHYSICS_CALIBRATION_TIMEOUT_FACTOR:g}x); expect a calibration to take about "
                         "270 s under ASan on the ubuntu-24.04-arm runner, the physics lane's about 1.4x that")
    ap.add_argument("--guide-steps", type=int, default=10, help="GuideSteps to see after each SettleDone")
    ap.add_argument("--skip-smoke", action="store_true")
    ap.add_argument("--lane", choices=("all", "main", "physics"), default="all",
                    help="main: the smoke script and the scenarios on the plain fake; physics: the calibration "
                         "truth, dither and clouds scenarios on a fake with camera angle, cos(Dec), backlash, "
                         "drift, PE and seeing; all (the default): the main lane and, at the same time, the "
                         "--child-lanes on instance and fake port + 1 (physics), + 2 (gear) and + 3 "
                         "(faults); gear and faults are scripts/e2e_equipment_scenarios.py's")
    ap.add_argument("--child-lanes", default=",".join(name for name, _ in CHILD_LANES),
                    help="with --lane all, the lanes run beside the main lane (comma-separated; empty for none)")
    args = ap.parse_args()
    args.rpc_port = 4400 + args.instance - 1
    args.http_port = 8080 + args.instance - 1

    work = os.path.abspath(args.work_dir)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    t0 = time.time()

    # the whole-run timeout: a hung daemon or check must end the run, not the CI job's own timeout. SIGTERM (the
    # main lane stopping a physics lane that overran) ends the run the same way, so the daemon is still shut down.
    def on_alarm(signum, frame):
        raise RunTimeout(f"the run took longer than {args.timeout:.0f} s")

    def on_term(signum, frame):
        TERMINATED.append(signum)
        raise RunTimeout("terminated")

    signal.signal(signal.SIGALRM, on_alarm)
    signal.signal(signal.SIGTERM, on_term)
    signal.alarm(int(args.timeout))

    wanted = [name for name in args.child_lanes.split(",") if name]
    unknown = sorted(set(wanted) - {name for name, _ in CHILD_LANES})
    if unknown:
        ap.error(f"unknown --child-lanes {unknown}")
    children = [LaneChild(args, work, name, offset) for name, offset in CHILD_LANES
                if args.lane == "all" and name in wanted]
    results, failures = [], []
    try:
        results, failures = run_lane("physics" if args.lane == "physics" else "main", args, work, t0)
    finally:
        for child in children:
            failures += child.finish(args.timeout - (time.time() - t0))
            if child.ok():
                results.append(f"{child.lane} lane")
        if TERMINATED and not any(name == "run" for name, _ in failures):
            failures.append(("run", "terminated"))  # during a teardown or a child lane's wait

    print("")
    print(f"e2e: {len(results)} passed, {len(failures)} failed, {time.time() - t0:.0f} s; logs in {work}")
    for name, err in failures:
        print(f"- {name}: {err}")
    return 1 if failures else 0


def shutdown(cli, daemon):
    cli.call("shutdown")
    status = daemon.wait(60)
    expect(status is not None, "the daemon did not exit within 60 s of shutdown")
    expect(status == 0, f"the daemon exited with status {status} after shutdown")
    return "exit status 0"


if __name__ == "__main__":
    sys.exit(main())
