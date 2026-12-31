#!/usr/bin/env python3
"""Equipment and fault scenarios of the daemon end-to-end run (#142 Tier 1).

Characterization: each scenario pins what the daemon does today, at the JSON-RPC and event level Ara sees, as the
safety net for #115 step 3 (connect, disconnect, auto-connect, the #104 connect retry and the #105 camera reconnect
moving out of GearDialog). A check that fails is a change of behaviour, not necessarily a bug; the bugs found while
writing these are pinned as they are and reported, not fixed here.

Two lanes, run by scripts/e2e_guide_scenarios.py beside its main and physics lanes (each on its own instance and fake
port; see that script's LaneChild), or alone with --lane:

the gear lane, on a fake that answers ImageBytes (no calibration but the camera-change and binning scenarios'):

  connect side effects    set_connected per device and for all: the result, the events, get_connected and
                          get_current_equipment; the #139 latch: a profile pixel size off the camera's is acted on
                          once (one Alert, the calibration step and both MinMoves reset to the defaults for the new
                          image scale, the driver's pixel size saved), and the reconnects after it, all and per
                          device, keep what the client set since; the refusals while equipment is connected
                          (set_selected_camera / _mount, set_alpaca_server, set_profile_setup, set_profile,
                          delete_profile; set_profile to the current profile is a no-op); disconnects while looping
  camera change           #139: calibrate, change the pixel size, connect all with the mount refusing to connect:
  with the mount off      the camera connects, the mount fails with the server's reason; the mount connected later
                          by a per-device set_connected clears the calibration then (EquipmentReconnected mount),
                          and the saved calibration is not auto-loaded again in this process
  guide speed sources     #115 N4, before S4.1 moves MakeImageScaleAdjustments and DetermineGuideSpeed out of
                          AdvancedDialog: the #139 latch's image scale change on connect sets the calibration step
                          for the guide speed of each branch: the mount's rates (the lower of RA and Dec), the saved
                          calibration's when the mount's read fails or its rates are invalid, 0.5x with the mount
                          not connected or nothing saved; with no mount selected nothing is adjusted, the Alert goes
                          out
  auto-connect            the daemon restarted with --auto-connect (as debian/openastro-guider.service runs it)
                          against the running fake: connected by the time the RPC port answers, the saved
                          calibration auto-loaded, no EquipmentReconnected
  auto-connect, late      restarted with --auto-connect and no fake: not connected; the #104 retry 15 s and then
  fake (#104)             30 s after each failure, logged, with no event and no Alert; the fake started after the
                          second failure: EquipmentReconnected camera and mount at the third attempt, connected
  stale selections        the profile file edited offline, then a restart: a camera and a mount in no list
                          resolve to the first camera (the Alpaca one) and to '' (no mount); a camera and a mount
                          differing from the lists only in case resolve to the lists' items, which connect
  guide connects first    restarted with nothing connected: guide connects the camera and the mount (#104), then
                          calibrates and guides; after set_connected false it refuses, naming both devices as
                          disconnected by the user
  binning change on       #115 N4: a calibration at bin 1, software binning 2, restore_calibration, guide with no
  guide start             recalibration: AdjustCalibrationForScopePointing halves the rates, the scale Alert, the
                          step and MinMoves reset for bin 2 and the calibration cleared; the same guide then
                          calibrates at bin 2 before it guides and settles (#255). Runs after the scenarios that
                          calibrate, as it leaves that bin 2 calibration saved
  rotator sync, turn and  #346: a saved calibration with the sky angle older versions stored is calibrated again,
  old saved calibration   once, by the next guide; then a sync by 180 deg leaves the calibration alone and a turn
                          by 20 deg turns it. Needs the calibration of the scenario before
  set_alpaca_server       with nothing connected, the mount wanted by the #104 retry and the camera disconnected by
  carry                   the user: the Alpaca selections follow the new server, the mount is tried there at once
                          and the camera is not; back on the fake, the mount reconnects at once
  shutdown during a       the fake holding the mount's Connected=true PUT while the #104 probe waits on it: shutdown
  #104 probe              exits 0, within the held request, with the retry stopped and no connect after it
  server change (#236)    set_alpaca_server to a second fake, nothing connected: the imaging-gear reader reads the
                          new server at once, with no other call to wake it, and get_imaging_gear never reports the
                          server it left (unavailable until the new one is read)
  imaging gear away       a filter wheel and a focuser on a fake of their own answer 1031: one debug log line each, only
  (#341)                  `connected` asked meanwhile, the last values kept, and read again once they are back

the faults lane, on a fake that answers ImageBytes, with one calibration (a long calibration step, so it is quick):

  camera drop mid-loop    one Alpaca 1280 while looping stops the loop (one LoopingExposuresStopped, #186); a 1031
                          reconnects the camera (EquipmentDisconnected reconnecting, EquipmentReconnected) and the
                          loop goes on
  mount read errors       declination and sideofpier failing through the whole calibration: the calibration
  during calibration      completes, get_calibration_data reporting the unknown Dec and pierSide as null (#189);
                          the profile's first calibration turns auto_restore_calibration on
  mount connected before  the mount connected while its declination fails with 1280 (a mount not homed yet), which
  it was homed            then clears: the next guide reads the mount's Dec, with no reconnect
  pulseguide errors       pulseguide failing while guiding: the first failed pulse raises one Alert, and no more
                          while the pulses keep failing (#188), not one per failed pulse; guiding goes on through
                          fewer than 10 failed moves in a row, the mount stays connected; failing on, the 10th failed
                          move in a row stops guiding (#213): an Alert naming the mount, then GuidingStopped, and at
                          most one PulseGuide Alert; guide (no recalibration) settles once the pulses go through
                          again
  guide output off        set_guide_output_enabled false while guiding: the refused moves are not failed moves
                          (#213), so guiding goes on past 10 frames with no failed-moves Alert
  3rd camera drop         3 frames in a row failing with 1280 while guiding: 2 StarLost, then the #103 reconnect
                          (EquipmentDisconnected reconnecting, EquipmentReconnected) and guiding goes on
  capture timeout         an exposure that never completes (/fake/hold): the camera watchdog disconnects and
                          reconnects the camera, and guiding goes on
  fake killed between     the Alpaca server gone mid-guide between two camera calls (the fake stops listening while
  calls (#105, #190)      it holds an imageready, so no call is cut, #211): the next call is refused and reconnects
                          the camera (#190), the reconnect fails, guiding stops, the camera reads disconnected and the
                          mount connected; back on the same port, the #104 retry reconnects the camera and guide (no
                          recalibration) settles
  fake killed mid-request the fake killed while a startexposure waits on it (#211): that call gets no response, which
  (#211, #237)            is transient like a timeout (#237, #227): one StarLost with the reason, guiding goes on; the
                          next call is refused and takes the #190 reconnect, which fails, guiding stops, the camera
                          reads disconnected and the mount connected; back on the same port, the #104 retry
                          reconnects the camera and guide (no recalibration) settles
  Guiding Assistant       start while guiding: guide output, multi-star and variable delay off during the run;
                          guiding on past 10 frames with output off (#213); stopped after a few samples: restored,
                          guiding going on with the same star and lock position and the secondary stars found again
                          (#187); apply's refusals, and min-move applied with a valid JSON response (#184); a run
                          started from looping guides and ends looping
  Guiding Assistant and   a 160 s run that loses the star for 90 s (#344): the run ends by itself with its
  a lost star             recommendations and the daemon still answers
  stalled mount           #142 T2g: every telescope request 150 ms late while guiding: guiding converges, each
                          pulse costs 4 requests (the fake's per-endpoint count, so an extra poll shows up) and each
                          GuideStep's MoveTime its pulses plus 3-4 x the latency per axis; one PulseGuide held 35 s:
                          given up at the PUT's own 15 s timeout (#294), one Alert, no Dec pulse after the failed RA
                          one, guiding goes on; stop_capture during one: it returns at once, the PUT is given up
                          within about a second and guiding stops within a few, no Dec pulse, no Alert
  mutation while guiding  #142 T2b: set_algo through every RA and Dec algorithm (Predictive PEC among them),
                          set_algo_param on each one's parameters (the GP's periodLength included), set_backlash_comp,
                          and a Guiding Assistant run with the RA algorithm changing during it and then
                          guiding_assistant_apply of dec_algorithm (Lowpass2) and min_move_dec, all while guiding at
                          0.5 s exposures: consecutive GuideSteps, no StarLost, guiding on, no sanitizer report (the
                          worker's Mount::MoveOffset uses the algorithms these change or replace); set back after
  pulseguide errors       2 failed pulses in a row while calibrating are sent again and the calibration completes, with
  during calibration      at most one PulseGuide Alert (#349); pulses that keep failing end it on the 10th: CalibrationFailed
                          and an Alert with its reason
  reconnect throttle      a 4th camera reconnect within 60 s: EquipmentReconnectFailed, then the #104 retry
  (#105 -> #104)          reconnects it (EquipmentReconnected) 15 s later, capture not restarted
  GA exit restore         shutdown during a run: the multi-star and variable-delay settings the run turned off read
                          as before it after a restart

Once a faults lane step has failed, each scenario after the calibration first gets back to where it starts on a
passing lane (the fake up, the equipment connected, guiding on the kept calibration, or stopped; #233), and is
skipped with the reason if that fails, or if the calibration did, so one failure is reported once.

A lane fails on a failed check, a daemon exit before its shutdown or with a non-zero status, and any sanitizer
report. Everything it collects (each daemon's output and debug log, each fake's log, every event) is left in its
--work-dir.

    python3 scripts/e2e_equipment_scenarios.py --lane gear --phd2 build-asan/phd2.bin --instance 12 \\
        --fake-port 11152 --work-dir /tmp/e2e/gear
"""
import argparse
import glob
import json
import math
import os
import re
import shutil
import signal
import socket
import sys
import time
import traceback

import e2e_guide_scenarios as e2e
import e2e_persistence as persist

expect = e2e.expect
Failure = e2e.Failure
strip = e2e.strip

# ImageBytes frames keep the fake's CPU low while the other lanes run beside it
FAKE_ARGS = ("--imagebytes",)
FAKE_PIXEL_UM = 3.75  # the fake camera's pixelsizex
FOCAL_MM = 400
# A pixel size off the fake camera's by more than 1 % (#139's 2.4 against 3.75)
WRONG_PIXEL_UM = 2.4
# A calibration of a few steps a leg: the fake moves the star 1.94 px/s at 1x sidereal, so a 2500 ms step is 4.9 px
# and 15 px takes 4 steps
QUICK_CALIBRATION = {"calibration_duration": 2500, "calibration_distance": 15}
EXPOSURE_MS = 500
SCALE_ALERT = "Binning or camera pixel size changed unexpectedly"
PULSEGUIDE_ALERT = "PulseGuide command to mount has failed"
# the failed guide moves in a row of a mount that stop guiding (guide_move_plan::MAX_FAILED_GUIDE_MOVES, #213), and
# the Alert that says so
MAX_FAILED_GUIDE_MOVES = 10
FAILED_MOVES_ALERT = "pulses keep failing"
# a failed move in the debug log: the worker's line after each Mount::MoveOffset (MOVE_ERROR is 1)
FAILED_MOVE_LINE = r"move complete, result=1\b"
# MyFrame::OnMoveComplete's line when the failed moves stop guiding
STOP_LINE = r"(\d+) guide moves in a row failed, stopping guiding"
# what a reconnect window is: MyFrame::DoTryReconnect allows 3 camera reconnects in 60 s (wall clock)
RECONNECT_WINDOW_S = 60
RECONNECT_MAX = 3
# the #104 schedule (src/connect_retry.h)
RETRY_FIRST_S, RETRY_SECOND_S = 15, 30
# a GA run's shortest duration (guiding_assistant_start), never reached: each run here is stopped
GA_DURATION_S = 60
# A run long enough for the 2-minute windows of its min-move estimate (over 144 s), and the cloud in it: from
# GA_CLOUD_AFTER_S for GA_CLOUD_S, over the minute that the windows overlap by (#344)
GA_LONG_DURATION_S = 160
GA_CLOUD_AFTER_S = 30
GA_CLOUD_S = 90

# #142 T2g, a mount that answers late or not at all. The telescope requests of one guide pulse
# (ScopeAlpaca::Guide): the slewing check, the ispulseguiding check before the pulse and the one after it, the
# PulseGuide PUT; with the fake's ispulseguiding false at once, no poll after it
PULSE_REQUESTS = {"GET slewing": 1, "GET ispulseguiding": 2, "PUT pulseguide": 1}
# what else reads the telescope meanwhile: the imaging-gear poller (src/imaging_gear_poller.cpp), on its own thread
IMAGING_GEAR_SCOPE_READS = {"GET name", "GET focallength", "GET aperturediameter"}
TELESCOPE_LATENCY_MS = 150
LATENCY_STEPS = 8  # GuideSteps after the field's move, at the latency
CONVERGED_PX = 0.5  # the last 3 of them within this of the lock
# A PulseGuide PUT has its own timeout, the pulse plus 10 s and at least 15 s (PulseWait::RequestTimeoutMs, #294), not
# the mount AlpacaClient's 30 s: 15 s for the pulses here, under 5 s. A stall longer than the client's 30 s, so a PUT
# that still had that timeout would show it
STALL_MS = 35000
PULSE_TIMEOUT_S = 15
# a stop gives a held PulseGuide up within about a second (curl's progress callback, alpaca_request_limits.h, #294);
# Stopped follows at once, so "a few seconds" with the ASan build's margin
STOP_ABORT_S = 2.5
STOPPED_S = 5
# the debug log lines of a PulseGuide PUT (its direction: 0-3, N S E W), of one that timed out and of one a stop
# gave up: the time of day, and the thread
PUT_LINE = re.compile(r"^(\d+):(\d+):(\d+\.\d+) \S+ (\d+) AlpacaClient PutAction: \S+/telescope/0/pulseguide, "
                      r"params: Direction=(\d)")
PUT_TIMEOUT_LINE = re.compile(r"^(\d+):(\d+):(\d+\.\d+) \S+ (\d+) AlpacaClient PutAction failed: Timeout was reached$")
PUT_ABORT_LINE = re.compile(r"^(\d+):(\d+):(\d+\.\d+) \S+ (\d+) AlpacaClient PutAction aborted: \S+/telescope/0/"
                            r"pulseguide given up before its response, a stop was requested$")
# Mount::MoveOffset's line when it does not send the Dec pulse after a failed RA move (MOVE_ERROR is 1, #294)
DEC_NOT_SENT_LINE = "Dec move not sent: the RA move returned 1"
RA_DIRECTIONS = {2, 3}  # E, W
PULSEGUIDE_ALERT_MSG = "PulseGuide command to mount has failed - guiding is likely to be ineffective."
# what ends a calibration whose pulses keep failing (#349), and the debug log line of each one sent again before that
CAL_PULSES_FAILED = "Calibration failed: the mount's guide pulses keep failing"
CAL_PULSE_RESENT_LINE = r"Calibration pulse dir=\d dur=\d+ refused \((\d+) in a row\), sending it again"

GUIDE_FAILURES = e2e.GUIDE_FAILURES
# the abort list of a scenario whose camera is to be disconnected and reconnected while guiding
GUIDING_ENDED = ("CalibrationFailed", "GuidingStopped", "LoopingExposuresStopped", "EquipmentReconnectFailed")


def camera_choice(fake):
    return f"Alpaca Camera [{fake.host}:{fake.port}/0]"


def mount_choice(fake):
    return f"Alpaca Mount [{fake.host}:{fake.port}/0]"


# get_current_equipment's names once the drivers connected: the choice, then the device's Alpaca name (and the
# camera's description), which the drivers append on connect and keep after a disconnect
def camera_connected_name(fake):
    return camera_choice(fake) + " - FakeCam (Synthetic Alpaca camera for tests)"


def mount_connected_name(fake):
    return mount_choice(fake) + " - FakeScope"


def call_error(cli, method, params=None, timeout=30):
    """The error of a call that must fail: (code, message)."""
    msg = cli.request(method, params, timeout)
    err = msg.get("error")
    expect(err, f"{method} {params} succeeded ({msg.get('result')!r}), expected an error")
    return err.get("code"), err.get("message")


def expect_error(cli, method, params, code, text):
    got = call_error(cli, method, params)
    expect(got == (code, text), f"{method} {params} failed with {got}, expected ({code}, {text!r})")
    return text


def settle_events(cli, start, quiet_s=1.0, timeout=10.0):
    """The events since `start`, once none has arrived for quiet_s (deferred ones, posted with CallAfter, included)."""
    deadline = time.time() + timeout
    n, last = -1, time.time()
    while time.time() < deadline:
        evs = cli.events_since(start)
        if len(evs) != n:
            n, last = len(evs), time.time()
        elif time.time() - last >= quiet_s:
            break
        time.sleep(0.1)
    return cli.events_since(start)


def mark_after_config_events(cli):
    """cli.mark() for a step that must show its own ConfigurationChange. The guider sends none while the one of an
    earlier call is a moment old (EventServer::NotifyConfigurationChange), so without the wait the step's was
    sometimes missing."""
    settle_events(cli, cli.mark())
    return cli.mark()


def names_of(evs, skip=("LoopingExposures", "GuideStep", "Settling", "StarSelected", "GuidingAssistantProgress")):
    return [e["Event"] for e in evs if e["Event"] not in skip]


def alerts(evs, text=None):
    return [e for e in evs if e["Event"] == "Alert" and (text is None or text in str(e.get("Msg", "")))]


def equipment(cli):
    """get_current_equipment as {device: (name, connected)}."""
    return {k: (v.get("name"), v.get("connected")) for k, v in cli.call("get_current_equipment").items()}


def connected_by_device(cli):
    return {d: cli.call("get_connected", {"device": d}) for d in ("all", "camera", "mount", "rotator")}


def min_moves(cli):
    return (cli.call("get_algo_param", {"axis": "ra", "name": "minMove"}),
            cli.call("get_algo_param", {"axis": "dec", "name": "minMove"}))


def smart_default_min_move(pixel_um, focal_mm=FOCAL_MM, binning=1):
    """GuideAlgorithm::SmartDefaultMinMove (src/guide_algorithm.cpp): the MinMove an image scale change resets both
    axes to (MyFrame::MakeImageScaleAdjustments); 0.2316 px for the fake's 3.75 um at 400 mm."""
    scale = 206.265 * pixel_um * binning / focal_mm
    return max(0.1515 + 0.1548 / scale, 0.15)


def setup(cli):
    return cli.call("get_profile_setup")


def raw_call(port, method, params, timeout=30):
    """One JSON-RPC call on a connection of its own, the response line returned as the daemon wrote it: for a
    response that is not valid JSON, which e2e.Client's reader cannot take."""
    req_id = 9001
    with socket.create_connection(("127.0.0.1", port), timeout=timeout) as sock:
        sock.sendall((json.dumps({"jsonrpc": "2.0", "method": method, "params": params, "id": req_id}) + "\n").encode())
        for line in sock.makefile("rb"):
            text = line.decode("utf-8", errors="replace").strip()
            if f'"id":{req_id}' in text.replace(" ", "") and '"Event"' not in text:
                return text
    raise Failure(f"no response to {method}")


def fake_log_size(lane):
    return os.path.getsize(lane.fake.log.name)


def fake_log_since(lane, offset):
    lane.fake.log.flush()
    with open(lane.fake.log.name, "rb") as f:
        f.seek(offset)
        return f.read().decode("utf-8", errors="replace")


def wait_fake_stall(lane, at, call, ms, timeout, device="camera", poll_s=0.1):
    """Wait for a request to the stalled endpoint to reach the fake (its stall log line)."""
    deadline = time.time() + timeout
    while f"stalling {device} {ms} ms: /api/v1/{device}/0/{call}" not in fake_log_since(lane, at):
        expect(time.time() < deadline, f"no {call} reached the fake within {timeout} s")
        time.sleep(poll_s)


def kill_fake_during_startexposure(lane, timeout=30):
    """Stop the fake while the guider waits on a startexposure, the kill a loaded machine can give (#211)."""
    at = fake_log_size(lane)
    lane.fake.request("PUT", "/fake/stall", {"device": "camera", "ms": 60000, "call": "startexposure"})
    try:
        wait_fake_stall(lane, at, "startexposure", 60000, timeout)
    finally:
        lane.stop_fake()  # also on a timeout, so the stall goes with the fake and the restart after it starts clean


def refuse_fake_between_calls(lane, timeout=30):
    """Make the fake refuse every connection from the guider's next call on, with none of its calls cut (#211).

    An imageready is held on the fake while its listening socket is closed (/fake/stop_listening): that call still
    gets its answer, and the call after it is refused, as when the server goes between two calls. The process is
    left running, not listening; the caller stops it once the guider has seen the refusal."""
    at = fake_log_size(lane)
    lane.fake.request("PUT", "/fake/stall", {"device": "camera", "ms": 2000, "call": "imageready"})
    try:
        wait_fake_stall(lane, at, "imageready", 2000, timeout)
        lane.fake.request("PUT", "/fake/stop_listening")
    except BaseException:
        lane.stop_fake()  # gone, not just stalled: the lane starts it again after a failed step
        raise


class DebugLog:
    """The daemon's debug log (PHD2_DebugLog_*.txt under its HOME), read from a mark on."""

    def __init__(self, home):
        self.home = home
        self.marks = {}

    def _files(self):
        return sorted(glob.glob(os.path.join(self.home, "**", "PHD2_DebugLog_*.txt"), recursive=True))

    def mark(self):
        self.marks = {f: os.path.getsize(f) for f in self._files()}

    def text(self):
        out = []
        for f in self._files():
            with open(f, "rb") as fh:
                fh.seek(self.marks.get(f, 0))
                out.append(fh.read().decode("utf-8", errors="replace"))
        return "".join(out)

    def wait(self, pattern, timeout, daemon=None, count=1):
        """Wait for `count` lines matching `pattern` since the mark; returns the matches."""
        rx = re.compile(pattern)
        deadline = time.time() + timeout
        while True:
            found = rx.findall(self.text())
            if len(found) >= count:
                return found
            if daemon is not None:
                daemon.check_alive()
            expect(time.time() < deadline, f"{len(found)} of {count} debug log lines /{pattern}/ within {timeout:.0f} s")
            time.sleep(0.25)


class Lane:
    """One lane: a fake, a daemon (started again where a scenario needs it), a JSON-RPC client."""

    def __init__(self, name, args, work):
        self.name, self.args, self.work = name, args, work
        self.fake = self.daemon = self.cli = None
        self.fakes = 0
        self.daemons = 0
        self.profile = None  # (base profile, the lane's profile name), to restore at the end
        self.results, self.failures, self.skipped = [], [], []

    # --- processes

    def start_fake(self):
        self.fakes += 1
        log = "fake_alpaca.log" if self.fakes == 1 else f"fake_alpaca-{self.fakes}.log"
        self.fake = e2e.Fake(self.args.fake_port, self.work, FAKE_ARGS, log_name=log)
        return self.fake

    def stop_fake(self):
        if self.fake is not None:
            self.fake.stop()

    def start_daemon(self, extra_args=()):
        self.daemons += 1
        n = self.daemons
        # marked before the start: a daemon started again may append to the debug log the last one wrote
        self.debug = DebugLog(os.path.join(self.work, "home"))
        self.debug.mark()
        self.daemon = e2e.Daemon(self.args, self.work, log_name="phd2.out" if n == 1 else f"phd2-{n}.out",
                                 extra_args=extra_args)
        self.cli = e2e.Client(self.args.rpc_port, self.daemon, os.path.join(self.work, f"events-{n}.jsonl"
                                                                            if n > 1 else "events.jsonl"),
                              connect_timeout=180)
        return self.cli

    def end_daemon(self):
        """Shut the daemon down over RPC, check that it exited 0, and wait for it to be gone before the next start."""
        cli, daemon = self.cli, self.daemon
        try:
            return e2e.shutdown(cli, daemon)
        finally:
            cli.close()
            daemon.kill()
            persist.release_display(daemon)
            self.check_sanitizers(daemon)
            self.cli = None

    def check_sanitizers(self, daemon):
        reports = daemon.sanitizer_reports()
        if reports:
            self.failures.append((f"sanitizers ({os.path.basename(daemon.log_path)})", "\n".join(reports[:20])))

    # --- steps

    def step(self, name, fn):
        t = time.time()
        try:
            result = fn()
            self.results.append(name)
            print(f"PASS {name} ({time.time() - t:.0f} s): {result}", flush=True)
            return True
        except Failure as e:
            self.failures.append((name, str(e)))
            print(f"FAIL {name} ({time.time() - t:.0f} s): {e}", flush=True)
            return False
        except e2e.RunTimeout:
            raise
        except Exception as e:  # a bug in a check is a failed step; the daemon is still shut down after it
            self.failures.append((name, repr(e)))
            print(f"FAIL {name} ({time.time() - t:.0f} s): {e!r}", flush=True)
            traceback.print_exc()
            return False

    # --- shared sequences

    def make_profile(self, pixel_um, extra_setup=None):
        """A new profile on the fake camera and mount, not connected. Returns its setup."""
        cli, fake = self.cli, self.fake
        base = cli.call("get_profile")
        name = f"e2e {self.name} {int(time.time())}"
        cli.call("create_profile", {"name": name, "select": True})
        self.profile = (base, name)
        cli.call("set_alpaca_server", {"host": fake.host, "port": fake.port, "camera_device": 0,
                                       "telescope_device": 0})
        cli.call("set_selected_camera", {"camera": camera_choice(fake)})
        cli.call("set_selected_mount", {"mount": mount_choice(fake)})
        cli.call("set_exposure", {"exposure": EXPOSURE_MS})
        params = {"pixel_size": pixel_um, "focal_length": FOCAL_MM}
        params.update(extra_setup or {})
        return cli.call("set_profile_setup", params)

    def restore_profile(self):
        cli = self.cli
        cli.call("stop_capture")
        cli.wait_state("Stopped", 30)
        cli.call("set_connected", {"connected": False}, timeout=60)
        base, name = self.profile
        cli.call("set_profile", {"id": base["id"]})
        cli.call("delete_profile", {"name": name, "delete_dark_files": True})
        self.profile = None
        return f"disconnected; profile {base.get('name')} again, {name} deleted"

    def calibrate(self, timeout):
        """loop, find_star, guide with recalibrate true to a settled guider. Returns the request's events."""
        e2e.loop_and_find_star(self.cli)
        evs, done = e2e.guide_with_recalibration(self.cli, 3, timeout)
        e2e.check_guide_request_order(evs)
        return evs, done

    def known_start(self, guiding):
        """After a step that failed part-way (#233): the fake up, the camera and mount connected, no Guiding
        Assistant run, and guiding on the kept calibration (guiding true) or stopped, so the next scenario runs from
        where it would have on a passing lane. Returns what it did."""
        cli, did = self.cli, []
        if self.fake.proc.poll() is not None:
            self.start_fake()
            did.append("fake restarted")
        else:
            # a scenario that failed part-way can leave a fault injected or a setting changed
            self.fake.request("PUT", "/fake/clear_faults")
            did.append("fake faults cleared")
        cli.call("set_variable_delay_settings", {"Enabled": False, "ShortDelaySeconds": 1, "LongDelaySeconds": 2})
        for device in ("camera", "mount"):
            if cli.call("get_connected", {"device": device}) is not True:
                cli.call("set_connected", {"device": device, "connected": True}, timeout=60)
                expect(cli.call("get_connected", {"device": device}) is True, f"the {device} did not connect")
                did.append(f"{device} connected")
        if cli.call("guiding_assistant_get_status").get("state") in ("measuring", "measuring_backlash"):
            cli.call("guiding_assistant_stop")
            did.append("Guiding Assistant stopped")
        cli.call("set_guide_output_enabled", {"enabled": True})
        state = cli.call("get_app_state")
        if state == ("Guiding" if guiding else "Stopped"):
            return did
        cli.call("stop_capture")
        cli.wait_state("Stopped", 30)
        did.append(f"{state} stopped")
        if guiding:
            e2e.loop_and_find_star(cli)
            start = cli.mark()
            expect(cli.call("guide", {"settle": e2e.SETTLE, "recalibrate": False}) == 0, "guide did not return 0")
            done = cli.wait_events(start, "SettleDone", timeout=e2e.SETTLE["timeout"] + 60, abort_on=GUIDE_FAILURES)
            expect(done[0].get("Status") == 0, f"SettleDone {strip(done[0])}")
            did.append("guiding on the kept calibration")
        return did

    def step_from_known_start(self, name, fn, guiding=True):
        """step(name, fn), after known_start once a step has failed (#233). One that cannot be reached skips the
        scenario with the reason, so a failure is reported once, not again by every scenario after it."""
        if self.failures:
            try:
                did = self.known_start(guiding)
            except e2e.RunTimeout:
                raise
            except Exception as e:
                return self.skip(name, f"no known start after {self.failures[-1][0]!r} failed: {e}")
            if did:
                print(f"e2e: known start for {name}: {', '.join(did)}", flush=True)
        return self.step(name, fn)

    def skip(self, name, reason):
        self.skipped.append((name, reason))
        print(f"SKIP {name}: {reason}", flush=True)
        return False

    def wait_reconnect_window(self):
        """Wait until no camera reconnect is left in the 60 s throttle window (MyFrame::DoTryReconnect)."""
        disc = self.cli.events_since(0, ("EquipmentDisconnected",))
        if disc:
            left = disc[-1]["_t"] + RECONNECT_WINDOW_S + 2 - time.time()
            if left > 0:
                print(f"e2e: waiting {left:.0f} s for the camera reconnect window", flush=True)
                time.sleep(left)


# ---------------------------------------------------------------------------------------------------------------
# the gear lane


def scenario_connect_side_effects(lane):
    """set_connected, get_connected, get_current_equipment and the events; the #139 latch; the refusals."""
    cli, fake = lane.cli, lane.fake
    out = []
    before = lane.make_profile(WRONG_PIXEL_UM)
    expect(before["pixel_size"] == WRONG_PIXEL_UM, f"set_profile_setup pixel_size reads {before['pixel_size']}")
    cal_step0 = before["calibration_duration"]

    # not connected: what Ara reads before the first connect
    expect(connected_by_device(cli) == {"all": False, "camera": False, "mount": False, "rotator": False},
           f"get_connected before connecting: {connected_by_device(cli)}")
    eq = equipment(cli)
    expect(eq == {"camera": (camera_choice(fake), False), "mount": (mount_choice(fake), False)},
           f"get_current_equipment before connecting: {eq}")
    expect(cli.call("get_pixel_scale") is not None, "get_pixel_scale null with a focal length and pixel size set")
    scale0 = cli.call("get_pixel_scale")
    want0 = 206.265 * WRONG_PIXEL_UM / FOCAL_MM
    expect(abs(scale0 - want0) < 0.01, f"get_pixel_scale {scale0} before connecting, expected {want0:.3f} "
                                       "(the profile's pixel size)")

    # the new profile's MinMoves, read before the connect: the guide algorithms' own default, not the image scale's
    mm0 = min_moves(cli)
    want_mm1 = smart_default_min_move(FAKE_PIXEL_UM)
    expect(all(abs(m - want_mm1) > 0.01 for m in mm0),
           f"MinMoves {mm0} before connecting already the new scale's default {want_mm1:.4f}: the reset is not seen")

    # #115 S6.6 removed the camera simulator but kept the rotator simulator, which the rotator list still offers
    expect([cli.call("set_selected_rotator", {"rotator": r}) for r in ("Simulator", "None")] == [0, 0],
           "set_selected_rotator Simulator, then None, did not both return 0")

    # connect all: the camera's pixel size is not the profile's, so the #139 adjustment is made, once
    start = mark_after_config_events(cli)
    expect(cli.call("set_connected", {"connected": True}, timeout=60) == 0, "set_connected true did not return 0")
    evs = settle_events(cli, start)
    names = names_of(evs)
    scale_alerts = alerts(evs, SCALE_ALERT)
    expect(len(scale_alerts) == 1, f"{len(scale_alerts)} pixel-size Alerts for the connect, expected 1: {names}")
    expect(not [e for e in evs if e["Event"].startswith("Equipment")], f"Equipment* events on a first connect: {names}")
    expect(names == ["ConfigurationChange", "Alert"], f"events of a first connect: {names}, expected "
                                                      "['ConfigurationChange', 'Alert']")
    expect(connected_by_device(cli) == {"all": True, "camera": True, "mount": True, "rotator": False},
           f"get_connected after connecting: {connected_by_device(cli)}")
    eq = equipment(cli)
    expect(eq == {"camera": (camera_connected_name(fake), True), "mount": (mount_connected_name(fake), True)},
           f"get_current_equipment after connecting: {eq}")
    after = setup(cli)
    expect(after["pixel_size"] == FAKE_PIXEL_UM, f"profile pixel_size {after['pixel_size']} after the connect, "
                                                 f"expected the camera's {FAKE_PIXEL_UM}")
    scale1 = cli.call("get_pixel_scale")
    want1 = 206.265 * FAKE_PIXEL_UM / FOCAL_MM
    expect(abs(scale1 - want1) < 0.01, f"get_pixel_scale {scale1} after connecting, expected {want1:.3f}")
    cal_step1 = after["calibration_duration"]
    want_step1 = calibration_step_ms(sidereal_multiple(1.0))
    expect((cal_step0, cal_step1) == (750, want_step1),
           f"calibration_duration {cal_step0} -> {cal_step1}, expected 750 -> {want_step1} (a new profile's default, "
           "then the new image scale's step at the mount's 1x; #115 N4)")
    mm1 = min_moves(cli)
    expect(all(abs(m - want_mm1) < 1e-3 for m in mm1),
           f"MinMoves {mm0} -> {mm1} after the scale change, expected both reset to the new scale's default "
           f"{want_mm1:.4f} (#139)")
    expect(cli.call("get_calibrated") is False, "calibrated on a new profile")
    out.append(f"connect: events {names}, 1 scale Alert, calibration_duration {cal_step0} -> {cal_step1}, "
               f"MinMove {mm0[0]:.4f}/{mm0[1]:.4f} -> {mm1[0]:.4f}/{mm1[1]:.4f}, pixel scale {scale0:.3f} -> "
               f"{scale1:.3f}\"/px")

    # what the client sets since is kept by every later request (#139)
    cli.call("set_algo_param", {"axis": "ra", "name": "minMove", "value": 0.42})
    cli.call("set_algo_param", {"axis": "dec", "name": "minMove", "value": 0.37})
    start = cli.mark()
    expect(cli.call("set_connected", {"connected": False}, timeout=60) == 0, "set_connected false did not return 0")
    evs = settle_events(cli, start)
    expect(connected_by_device(cli) == {"all": False, "camera": False, "mount": False, "rotator": False},
           f"get_connected after disconnecting: {connected_by_device(cli)}")
    eq = equipment(cli)
    expect(eq == {"camera": (camera_connected_name(fake), False), "mount": (mount_connected_name(fake), False)},
           f"get_current_equipment after disconnecting: {eq}")
    disconnect_names = names_of(evs)
    expect(disconnect_names == [], f"events on a disconnect: {disconnect_names}, expected none")
    cli.call("set_profile_setup", {"calibration_duration": 1234})
    for label, params in (("all", {}), ("camera", {"device": "camera"}), ("mount", {"device": "mount"})):
        for connect in (True, False, True) if label == "all" else (False, True):
            start = cli.mark()
            expect(cli.call("set_connected", dict(params, connected=connect), timeout=60) == 0,
                   f"set_connected {connect} {label} did not return 0")
            evs = settle_events(cli, start, quiet_s=0.5)
            expect(not alerts(evs), f"Alert on set_connected {connect} {label}: {names_of(evs)}")
            expect(cli.call("get_connected", {"device": label}) is connect,
                   f"get_connected {label} after set_connected {connect}")
    mm2 = min_moves(cli)
    expect(mm2 == (0.42, 0.37), f"MinMoves {mm2} after the reconnects, set 0.42 / 0.37 (#139)")
    expect(setup(cli)["calibration_duration"] == 1234, f"calibration_duration {setup(cli)['calibration_duration']} "
                                                       "after the reconnects, set 1234 (#139)")
    out.append(f"disconnect: events {disconnect_names}; reconnects all and per device kept MinMove 0.42/0.37 and "
               "calibration_duration 1234, no Alert")

    # set_connected's own refusals
    out.append(expect_error(cli, "set_connected", {"connected": True, "device": "rotator"}, 1,
                            "no rotator is selected in the profile"))
    expect(cli.call("set_connected", {"connected": False, "device": "rotator"}) == 0,
           "disconnecting the rotator nobody selected is not a no-op")
    code, msg = call_error(cli, "set_connected", {"connected": True, "device": "focuser"})
    expect(code == -32602, f"set_connected device focuser: {code} {msg}")

    # create_profile and clone_profile select the new profile unless select is false: while connected they refuse
    # with set_profile's refusal before creating anything (#185), so a retry with select false creates it
    other_name = f"e2e gear other {int(time.time())}"
    current_name = cli.call("get_profile")["name"]

    def named(name):
        return [p for p in cli.call("get_profiles") if p.get("name") == name]

    expect_error(cli, "create_profile", {"name": other_name}, 1, "cannot set profile when equipment is connected")
    expect(named(other_name) == [], f"create_profile refused while connected but created {named(other_name)} (#185)")
    expect_error(cli, "clone_profile", {"source_name": current_name, "dest_name": other_name}, 1,
                 "cannot set profile when equipment is connected")
    expect(named(other_name) == [], f"clone_profile refused while connected but created {named(other_name)} (#185)")
    code, msg = call_error(cli, "create_profile", {"name": other_name, "select": "yes"})
    expect(code == -32602 and named(other_name) == [],
           f"create_profile with a bad select: {code} {msg}, created {named(other_name)} (#185)")
    made = cli.call("create_profile", {"name": other_name, "select": False})
    expect(made.get("name") == other_name and made.get("selected") is False,
           f"create_profile select false while connected: {made}")
    other_id = made["id"]
    expect([p["id"] for p in named(other_name)] == [other_id], f"the profile create_profile made: {named(other_name)}")
    expect(cli.call("get_profile")["name"] == current_name, "create_profile switched the profile while connected")
    out.append("create_profile and clone_profile while connected: refused (\"cannot set profile when equipment is "
               "connected\") with nothing created; with select false created, not selected")

    # refused while equipment is connected; a profile switch among them
    refusals = (
        ("set_selected_camera", {"camera": camera_choice(fake)}, "cannot change camera selection while equipment "
                                                                 "is connected"),
        ("set_selected_mount", {"mount": mount_choice(fake)}, "cannot change mount selection while equipment is "
                                                              "connected"),
        ("set_alpaca_server", {"port": fake.port}, "cannot change Alpaca server while equipment is connected"),
        ("set_profile_setup", {"focal_length": 500}, "cannot change setup profile settings while equipment is "
                                                     "connected"),
        ("set_profile", {"id": other_id}, "cannot set profile when equipment is connected"),
        ("delete_profile", {"id": other_id}, "cannot delete profile while equipment is connected"),
    )
    for method, params, text in refusals:
        expect_error(cli, method, params, 1, text)
    # with the camera alone connected too: any connected device refuses them
    cli.call("set_connected", {"connected": False, "device": "mount"})
    expect_error(cli, "set_selected_mount", {"mount": mount_choice(fake)}, 1,
                 "cannot change mount selection while equipment is connected")
    expect_error(cli, "set_profile", {"id": other_id}, 1, "cannot set profile when equipment is connected")
    cli.call("set_connected", {"connected": True, "device": "mount"}, timeout=60)
    current = cli.call("get_profile")
    expect(cli.call("set_profile", {"id": current["id"]}) == 0, "set_profile to the current profile while "
                                                                 "connected is not a no-op")
    expect(cli.call("get_profile") == current and cli.call("get_connected") is True,
           "set_profile to the current profile changed the profile or the connection")
    out.append(f"refused while connected: {', '.join(m for m, _, _ in refusals)}; set_profile to the current id "
               "returns 0")

    # while looping: a disconnect of all or of the camera is refused, the mount's is not
    start = cli.mark()
    expect(cli.call("loop") == 0, "loop did not return 0")
    cli.wait_events(start, "LoopingExposures", count=2, timeout=60, abort_on=("LoopingExposuresStopped",))
    expect_error(cli, "set_connected", {"connected": False}, 1, "cannot disconnect equipment while capture active")
    code, cam_refusal = call_error(cli, "set_connected", {"connected": False, "device": "camera"})
    expect(code == 1, f"camera disconnect while looping: {code} {cam_refusal}")
    expect(cli.call("set_connected", {"connected": False, "device": "mount"}) == 0,
           "the mount disconnect while looping was refused")
    expect(cli.call("get_connected", {"device": "mount"}) is False, "the mount still connected")
    expect(cli.call("set_connected", {"connected": True, "device": "mount"}, timeout=60) == 0,
           "the mount connect while looping was refused")
    mark = cli.mark()
    cli.wait_events(mark, "LoopingExposures", count=2, timeout=60, abort_on=("LoopingExposuresStopped",))
    expect(cli.call("get_app_state") == "Looping", "not looping after the mount's disconnect and connect")
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    lane.other_profile = other_id  # deleted once disconnected, by the next scenario
    out.append(f"looping: all and camera disconnects refused ({cam_refusal!r}), the mount's disconnect and "
               "connect accepted, the loop goes on")
    return "; ".join(out)


def scenario_camera_change_mount_off(lane, args):
    """#139: a camera change seen while the mount is not connected clears the calibration when it connects."""
    cli, fake = lane.cli, lane.fake
    out = []
    cli.call("set_connected", {"connected": False}, timeout=60)
    cli.call("delete_profile", {"id": lane.other_profile})
    cli.call("set_profile_setup", dict(QUICK_CALIBRATION, auto_restore_calibration=True))
    cli.call("set_connected", {"connected": True}, timeout=60)
    evs, _ = lane.calibrate(args.calibration_timeout)
    legs = e2e.calibration_summary(evs)
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    expect(cli.call("get_calibrated") is True, "not calibrated after the calibration")
    out.append(f"calibrated ({legs})")

    # a reconnect with the camera unchanged auto-loads the saved calibration
    cli.call("set_connected", {"connected": False}, timeout=60)
    cal_off = cli.call("get_calibrated")
    cli.call("set_connected", {"connected": True}, timeout=60)
    expect(cli.call("get_calibrated") is True, "the saved calibration was not auto-loaded on a reconnect")
    out.append(f"get_calibrated {cal_off} disconnected, true after a reconnect (auto-load)")

    # the image scale changes while the mount refuses to connect
    cli.call("set_connected", {"connected": False}, timeout=60)
    cli.call("set_profile_setup", {"pixel_size": WRONG_PIXEL_UM})
    fake.request("PUT", "/fake/unplug", {"device": "telescope", "unplugged": "true"})
    start = cli.mark()
    code, msg = call_error(cli, "set_connected", {"connected": True}, timeout=60)
    expect(code == 1 and msg.startswith("equipment failed to connect: mount (") and "did not reply" in msg and
           msg.endswith(" (Alpaca 1280))"), f"set_connected with the mount refusing: {code} {msg!r}")
    evs = settle_events(cli, start)
    expect(connected_by_device(cli) == {"all": False, "camera": True, "mount": False, "rotator": False},
           f"get_connected with the mount refusing: {connected_by_device(cli)}")
    expect(len(alerts(evs, SCALE_ALERT)) == 1, f"pixel-size Alerts: {names_of(evs)}")
    refused_names = names_of(evs)
    cal_mount_off = cli.call("get_calibrated")
    out.append(f"connect all with the mount refusing: {msg!r}, events {refused_names}, get_calibrated "
               f"{cal_mount_off}")

    # the mount back, connected by a per-device request: the calibration is cleared now, not auto-loaded
    fake.request("PUT", "/fake/unplug", {"device": "telescope", "unplugged": "false"})
    start = cli.mark()
    expect(cli.call("set_connected", {"connected": True, "device": "mount"}, timeout=60) == 0,
           "the mount did not connect once the fake took it again")
    evs = settle_events(cli, start)
    rec = [e for e in evs if e["Event"] == "EquipmentReconnected"]
    expect([e.get("device_type") for e in rec] == ["mount"], f"EquipmentReconnected for the mount: {names_of(evs)}")
    expect(cli.call("get_calibrated") is False, "the calibration made at the old image scale is still loaded")
    expect(not alerts(evs, SCALE_ALERT), f"a second pixel-size Alert: {names_of(evs)}")
    for _ in range(2):  # the mount again, and all: still not auto-loaded in this process
        cli.call("set_connected", {"connected": False, "device": "mount"}, timeout=60)
        cli.call("set_connected", {"connected": True, "device": "mount"}, timeout=60)
    cli.call("set_connected", {"connected": False}, timeout=60)
    cli.call("set_connected", {"connected": True}, timeout=60)
    expect(cli.call("get_calibrated") is False, "the old calibration auto-loaded on a later reconnect")
    out.append(f"mount connected alone: events {names_of(evs)}, calibration cleared (get_calibrated false), not "
               "auto-loaded on later reconnects")

    # a new calibration, made at the new scale, is kept by later reconnects (#139)
    evs, _ = lane.calibrate(args.calibration_timeout)
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    for params in ({}, {"device": "camera"}, {"device": "mount"}):
        cli.call("set_connected", dict(params, connected=False), timeout=60)
        cli.call("set_connected", dict(params, connected=True), timeout=60)
    expect(cli.call("get_calibrated") is True, "the new calibration was cleared by a reconnect")
    out.append("recalibrated; kept by reconnects all and per device")
    return "; ".join(out)


# --- #115 N4: the headless image-scale adjustments (MyFrame::HandleImageScaleChange ->
# MyFrame::MakeImageScaleAdjustments / DetermineGuideSpeed, which S4.1 moved out of AdvancedDialog)

SIDEREAL_ARCSEC_PER_SEC = 360 * 3600 / 86164.0905  # image_scale::SIDEREAL_ARCSEC_PER_SEC (src/image_scale.h)
DEFAULT_GUIDE_SPEED = 0.5  # DetermineGuideSpeed's value when it has nothing better
SCALE_STEP_LINE = r"Cal step-size changed from (\d+) ms to (\d+) ms"
# MakeImageScaleAdjustments's first line, and its line when there is no scope or camera: never written on the
# headless path, where MyFrame::HandleImageScaleChange calls it only with a scope, and a camera is connected
SCALE_ADJUST_LINE = "Image scale has changed via AD UI - step-size and algo adjustments will be made"
SCALE_SKIP_LINE = "Image scale changed but scope/camera unavailable; skipping adjustments"
GUIDE_RATES_LINE = r"ScopeAlpaca::GetGuideRates returns (\d) ([\d.]+) ([\d.]+) a-s/sec"
INVALID_RATES_ALERT = "reporting invalid guide speeds"
BINNING_LINE = r"Binning (\d+) -> (\d+), rates \(([\d.]+), ([\d.]+)\) -> \(([\d.]+), ([\d.]+)\)"


def sidereal_multiple(rate_x):
    """SiderealRateFromGuideSpeed of a guide rate of rate_x * 15"/s, as the mount reports it in deg/s."""
    return rate_x * 15.0 / SIDEREAL_ARCSEC_PER_SEC


def calibration_step_ms(guide_speed, pixel_um=FAKE_PIXEL_UM, focal_mm=FOCAL_MM, binning=1):
    """CalstepDialog::GetCalibrationStepSize (src/calstep_dialog.cpp) at Dec 0 with DEFAULT_STEPS (12) over
    GetCalibrationDistance: the calibration step an image scale change sets for a guide speed (x sidereal). 300 ms
    for the fake's 3.75 um at 400 mm and 1x, 550 ms at the 0.5x default."""
    scale = 206.265 * pixel_um * binning / focal_mm
    distance = math.ceil(max(25.0, 20.0 / scale))
    total_s = distance * scale / (15.0 * guide_speed)
    pulse_ms = min(total_s / 6.0 * 1000.0, total_s / 12 * 1000.0)
    return int(math.ceil(pulse_ms / 50.0)) * 50


def scale_change_connect(lane, before_ms):
    """Disconnect, put the #139 wrong pixel size and a known calibration step in the profile, connect all: the
    latch's HandleImageScaleChange runs in GearSession::End. Returns (the connect's response, its events, the
    debug log since the connect)."""
    cli = lane.cli
    cli.call("set_connected", {"connected": False}, timeout=60)
    cli.call("set_profile_setup", {"pixel_size": WRONG_PIXEL_UM, "calibration_duration": before_ms})
    lane.debug.mark()
    start = cli.mark()
    msg = cli.request("set_connected", {"connected": True}, 60)
    evs = settle_events(cli, start)
    return msg, evs, lane.debug.text()


def check_scale_adjustment(lane, label, before_ms, want_speed, rates_line):
    """One image scale change through the #139 latch: one scale Alert, the calibration step recomputed for
    want_speed and both MinMoves reset (MakeImageScaleAdjustments), the calibration cleared, and the guide-rate read
    the debug log shows (rates_line: GetGuideRates's '<error> <dec> <ra>' line, None for no read)."""
    cli = lane.cli
    msg, evs, dbg = scale_change_connect(lane, before_ms)
    expect(msg.get("result") == 0, f"{label}: set_connected {msg}")
    expect(len(alerts(evs, SCALE_ALERT)) == 1, f"{label}: scale Alerts {names_of(evs)}, expected 1")
    want_ms = calibration_step_ms(want_speed)
    got_ms = setup(cli)["calibration_duration"]
    expect(got_ms == want_ms, f"{label}: calibration_duration {before_ms} -> {got_ms}, expected {want_ms} (guide "
                              f"speed {want_speed:.4f}x)")
    steps = re.findall(SCALE_STEP_LINE, dbg)
    expect(steps == [(str(before_ms), str(want_ms))], f"{label}: debug log step-size lines {steps}")
    mm = min_moves(cli)
    want_mm = smart_default_min_move(FAKE_PIXEL_UM)
    expect(all(abs(m - want_mm) < 1e-3 for m in mm), f"{label}: MinMoves {mm}, expected {want_mm:.4f}")
    expect(cli.call("get_calibrated") is False, f"{label}: still calibrated after the image scale change")
    # the read DetermineGuideSpeed made: the last GetGuideRates line before the step-size line
    head = dbg[:dbg.find("Cal step-size changed")]
    reads = re.findall(GUIDE_RATES_LINE, head)
    if rates_line is not None:
        expect(reads and reads[-1] == rates_line, f"{label}: GetGuideRates lines {reads}, expected the last "
                                                  f"{rates_line}")
    return f"{label}: {before_ms} -> {got_ms} ms ({want_speed:.3f}x)", evs


def scenario_guide_speed_sources(lane):
    """#115 N4: each branch of DetermineGuideSpeed, through the #139 latch's image scale change on connect."""
    cli, fake = lane.cli, lane.fake
    out = []
    expect(cli.call("get_calibrated") is True, "no calibration to start from (camera change with the mount off)")

    # the mount's guide rates read: the lower of RA and Dec, as a multiple of sidereal
    r, _ = check_scale_adjustment(lane, "mount at 1x", 1234, sidereal_multiple(1.0), ("0", "15.000", "15.000"))
    out.append(r)
    fake.request("PUT", "/fake/guiderate", {"ra": 1.0, "dec": 0.75})
    try:
        r, _ = check_scale_adjustment(lane, "mount at RA 1x, Dec 0.75x", 1234, sidereal_multiple(0.75),
                                      ("0", "11.250", "15.000"))
        out.append(r)

        # the mount's guide-rate read failing: the saved calibration's guide rates (1x, as calibrated), not the
        # mount's 0.75x. The failure at connect (ScopeAlpaca::Connect's probe) leaves the driver unable to read
        # them, so GetGuideRates fails with no request and no 'returns' line
        fake.request("PUT", "/fake/inject", {"device": "telescope", "call": "guideraterightascension",
                                             "error": 1024, "count": 1000})
        r, _ = check_scale_adjustment(lane, "guideraterightascension failing, saved calibration at 1x", 1234,
                                      sidereal_multiple(1.0), None)
        out.append(r)
        fake.request("PUT", "/fake/inject", {"device": "telescope", "call": "guideraterightascension", "count": 0})

        # rates the mount reports but Scope::ValidGuideRates refuses (2x): ScopeAlpaca::GetGuideRates fails on
        # them, with its invalid-speeds Alert, so this too takes the saved calibration's rates; the
        # ValidGuideRates check in DetermineGuideSpeed's read branch is never false for an Alpaca mount
        fake.request("PUT", "/fake/guiderate", {"ra": 2.0, "dec": 2.0})
        r, evs = check_scale_adjustment(lane, "mount at 2x (invalid), saved calibration at 1x", 1234,
                                        sidereal_multiple(1.0), None)
        invalid = alerts(evs, INVALID_RATES_ALERT)
        expect(len(invalid) == 1, f"invalid-speeds Alerts {names_of(evs)}, expected 1")
        out.append(f"{r}, 1 invalid-speeds Alert")
    finally:
        fake.request("PUT", "/fake/clear_faults")

    # the mount not connected: the 0.5x default (the mount refusing to connect, as in the camera change above)
    fake.request("PUT", "/fake/unplug", {"device": "telescope", "unplugged": "true"})
    try:
        msg, evs, dbg = scale_change_connect(lane, 1234)
    finally:
        fake.request("PUT", "/fake/unplug", {"device": "telescope", "unplugged": "false"})
    expect(msg.get("error", {}).get("code") == 1, f"set_connected with the mount refusing: {msg}")
    expect(len(alerts(evs, SCALE_ALERT)) == 1, f"mount off: scale Alerts {names_of(evs)}")
    want_ms = calibration_step_ms(DEFAULT_GUIDE_SPEED)
    got_ms = setup(cli)["calibration_duration"]
    expect(got_ms == want_ms, f"mount off: calibration_duration 1234 -> {got_ms}, expected {want_ms} (0.5x)")
    expect(re.findall(SCALE_STEP_LINE, dbg) == [("1234", str(want_ms))], "mount off: step-size lines "
                                                                          f"{re.findall(SCALE_STEP_LINE, dbg)}")
    out.append(f"mount not connected: 1234 -> {got_ms} ms (0.5x default)")

    # the guide-rate read failing with no saved calibration: the 0.5x default. On a profile of its own, which has
    # never calibrated
    cli.call("set_connected", {"connected": False}, timeout=60)
    keep, current = lane.profile, cli.call("get_profile")
    try:
        lane.make_profile(WRONG_PIXEL_UM)
        lane.profile = keep
        fake.request("PUT", "/fake/inject", {"device": "telescope", "call": "guideraterightascension",
                                             "error": 1024, "count": 1000})
        cli.call("set_profile_setup", {"calibration_duration": 1234})
        r, _ = check_scale_adjustment(lane, "guideraterightascension failing, no saved calibration", 1234,
                                      DEFAULT_GUIDE_SPEED, None)
        out.append(r)
    finally:
        fake.request("PUT", "/fake/clear_faults")
        cli.call("set_connected", {"connected": False}, timeout=60)
        made = cli.call("get_profile")
        if made["id"] != current["id"]:
            cli.call("set_profile", {"id": current["id"]})
            cli.call("delete_profile", {"id": made["id"]})

    # no mount selected: TheScope() is null, so MyFrame::HandleImageScaleChange does not call
    # MakeImageScaleAdjustments at all (its own no-scope skip line is not reached): the calibration step is kept,
    # and the Alert goes out
    cli.call("set_selected_mount", {"mount": "None"})
    try:
        msg, evs, dbg = scale_change_connect(lane, 1234)
        expect(msg.get("result") == 0, f"no mount: set_connected {msg}")
        expect(len(alerts(evs, SCALE_ALERT)) == 1, f"no mount: scale Alerts {names_of(evs)}")
        expect("gear_dialog: EndModal: imageScaleRatio changed" in dbg, "no mount: no latch line in the debug log")
        expect(SCALE_ADJUST_LINE not in dbg and SCALE_SKIP_LINE not in dbg,
               "no mount: MakeImageScaleAdjustments ran with no scope")
        got_ms = setup(cli)["calibration_duration"]
        expect(got_ms == 1234, f"no mount: calibration_duration 1234 -> {got_ms}, expected unchanged")
        out.append("no mount selected: MakeImageScaleAdjustments not called, calibration_duration 1234 kept, "
                   "1 scale Alert")
    finally:
        cli.call("set_connected", {"connected": False}, timeout=60)
        cli.call("set_selected_mount", {"mount": mount_choice(fake)})
        cli.call("set_profile_setup", dict(QUICK_CALIBRATION, pixel_size=FAKE_PIXEL_UM))
        cli.call("set_connected", {"connected": True}, timeout=60)
    return "; ".join(out)


def scenario_binning_change(lane, args):
    """#115 N4: Mount::AdjustCalibrationForScopePointing on a binning change: a calibration made at bin 1, the
    camera at bin 2 (software binning: the fake camera has no hardware binning), the calibration restored and guide
    with no recalibration.

    The calibration is rescaled for bin 2 (and saved so), then MakeImageScaleAdjustments clears it. The adjustment
    runs as the guider enters guiding, past the calibrating states, so the guider goes back to calibrating there and
    the same guide calibrates before it guides and settles (#255). At bin 2 the fake's 1x moves the star 0.97 px/s,
    a quarter of what the guider's 1.93"/px x 2 predicts, so this calibration takes a few minutes."""
    cli = lane.cli
    out = []
    evs, _ = lane.calibrate(args.calibration_timeout)
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    cal1 = cli.call("get_calibration_data", {"which": "Mount"})
    expect(cal1.get("calibrated") is True, f"not calibrated at bin 1: {cal1}")
    out.append(f"calibrated at bin 1 ({e2e.calibration_summary(evs)}, xRate {cal1['xRate']})")

    cli.call("set_connected", {"connected": False}, timeout=60)
    cli.call("set_profile_setup", {"software_binning": 2})
    try:
        # a binning change is not a pixel size change: no #139 latch, no Alert, the calibration auto-loaded
        start = mark_after_config_events(cli)
        cli.call("set_connected", {"connected": True}, timeout=60)
        evs = settle_events(cli, start)
        expect(cli.call("get_camera_binning") == 2, f"camera binning {cli.call('get_camera_binning')}, expected 2")
        expect(names_of(evs) == ["ConfigurationChange"], f"events of the connect at bin 2: {names_of(evs)}")
        expect(cli.call("get_calibrated") is True, "the bin 1 calibration was not auto-loaded at bin 2")
        expect(cli.call("restore_calibration") is True, "restore_calibration did not return true")
        out.append("connect at bin 2: no Alert, the bin 1 calibration auto-loaded; restore_calibration true")

        e2e.loop_and_find_star(cli)
        lane.debug.mark()
        start = cli.mark()
        expect(cli.call("guide", {"settle": e2e.SETTLE, "recalibrate": False}) == 0, "guide did not return 0")
        done = cli.wait_events(start, "SettleDone", timeout=args.calibration_timeout + e2e.SETTLE["timeout"] + 60,
                               abort_on=GUIDE_FAILURES)[0]
        evs = cli.events_since(start)
        names = names_of(evs, skip=("LoopingExposures", "GuideStep", "Settling", "StarSelected", "Calibrating"))
        expect(len(alerts(evs, SCALE_ALERT)) == 1, f"scale Alerts on the guide start: {names}, expected 1")
        # #255: the calibration the adjustment cleared is made again in this guide, before it guides and settles
        # (the calibration's save writes the profile: a ConfigurationChange before its CalibrationComplete)
        legs = e2e.check_full_calibration(evs)
        expect(names[:2] == ["ConfigurationChange", "Alert"] and
               [n for n in names[2:] if n != "ConfigurationChange"] ==
               ["StartCalibration", "CalibrationComplete", "StartGuiding", "SettleBegin", "SettleDone"],
               f"events of the guide: {names}")
        expect(done.get("Status") == 0, f"SettleDone {strip(done)}")
        dbg = lane.debug.text()
        lines = re.findall(BINNING_LINE, dbg)
        expect(len(lines) == 1 and lines[0][:2] == ("1", "2"), f"binning lines {lines}")
        old, new = [float(v) for v in lines[0][2:4]], [float(v) for v in lines[0][4:6]]
        expect(all(abs(n - o / 2) < 0.002 for o, n in zip(old, new)), f"rates {old} -> {new}, expected halved")
        expect("Mount::AdjustCalibrationForScopePointing: imageScaleRatio changed" in dbg,
               "no imageScaleRatio line from AdjustCalibrationForScopePointing")
        want_ms = calibration_step_ms(sidereal_multiple(1.0), binning=2)
        steps = re.findall(SCALE_STEP_LINE, dbg)
        expect(steps == [(str(QUICK_CALIBRATION["calibration_duration"]), str(want_ms))],
               f"step-size lines {steps}, expected 2500 -> {want_ms} (1x at bin 2)")
        expect(setup(cli)["calibration_duration"] == want_ms, f"calibration_duration {setup(cli)}")
        want_mm = smart_default_min_move(FAKE_PIXEL_UM, binning=2)
        mm = min_moves(cli)
        expect(all(abs(m - want_mm) < 1e-3 for m in mm), f"MinMoves {mm}, expected {want_mm:.4f} (bin 2)")
        expect(cli.call("get_app_state") == "Guiding", f"app state {cli.call('get_app_state')}")
        cal2 = cli.call("get_calibration_data", {"which": "Mount"})
        expect(cal2.get("calibrated") is True, f"not calibrated after the guide: {cal2}")
        out.append(f"guide (no recalibration): events {names}, rates {old} -> {new}, step 2500 -> {want_ms} ms, "
                   f"MinMoves {want_mm:.4f}; calibrated again at bin 2 ({legs}, xRate {cal2['xRate']}), then guiding")
    finally:
        cli.call("stop_capture")
        cli.wait_state("Stopped", 30)
        cli.call("set_connected", {"connected": False}, timeout=60)
        cli.call("set_profile_setup", dict(QUICK_CALIBRATION, software_binning=1))
        cli.call("set_connected", {"connected": True}, timeout=60)
    return "; ".join(out)


def scenario_rotator(lane, args):
    """#346: the guider follows the rotator's mechanical angle, so a plate-solve sync is not a turn. A calibration saved
    by an older version holds the sky angle, which cannot be compared: the guide makes a new calibration first."""
    cli, fake = lane.cli, lane.fake
    pid = cli.call("get_profile")["id"]
    kind_line = r"Rotator angle \S+, the calibration's (\S+): turn unknown, clearing calibration"
    turn_line = r"New rotator position .* delta = (\S+) deg"

    def guide_kept(calibrations):
        """guide without recalibrate, to a settled guider; it must calibrate that many times. The xAngle and the
        request's debug log."""
        lane.debug.mark()
        start = cli.mark()
        e2e.loop_and_find_star(cli)
        expect(cli.call("guide", {"settle": e2e.SETTLE, "recalibrate": False}) == 0, "guide did not return 0")
        done = cli.wait_events(start, "SettleDone", timeout=args.calibration_timeout + e2e.SETTLE["timeout"] + 60,
                               abort_on=GUIDE_FAILURES)[0]
        expect(done.get("Status") == 0, f"SettleDone {strip(done)}")
        evs = cli.events_since(start)
        got = names_of(evs).count("StartCalibration")
        expect(got == calibrations, f"the guide calibrated {got} times, expected {calibrations}")
        expect(len(alerts(evs, "does not tell how the camera has turned")) == calibrations, f"Alerts: {alerts(evs)}")
        x_angle = cli.call("get_calibration_data", {"which": "Mount"})["xAngle"]
        cli.call("stop_capture")
        cli.wait_state("Stopped", 30)
        return x_angle, lane.debug.text()

    stopped_and_disconnected(cli)
    choice = f"Alpaca Rotator [{fake.host}:{fake.port}/0]"
    expect(cli.call("set_selected_rotator", {"rotator": choice}) == 0, f"set_selected_rotator {choice} did not return 0")
    try:
        # the calibration the scenario before saved, as an older version would have saved it with this rotator
        lane.end_daemon()
        set_profile_entries(lane, pid, {("scope/calibration", "rotatorAngle"): 300,
                                        ("scope/calibration", "rotatorAngleKind"): 0})
        cli = lane.start_daemon()
        cli.call("set_connected", {"connected": True}, timeout=60)
        expect(cli.call("get_connected", {"device": "rotator"}) is True, "the rotator did not connect")
        expect(cli.call("get_calibrated") is True, "the old saved calibration was not loaded")
        x0, log = guide_kept(1)
        expect(re.findall(kind_line, log) == ["300.0(sky)"], f"kind lines {re.findall(kind_line, log)}")

        fake.request("PUT", "/fake/rotator", {"position": 280})  # mechanical 100: a sync by 180 deg
        x1, log = guide_kept(0)
        expect(x1 == x0 and not re.findall(turn_line, log), f"a sync by 180 deg turned xAngle {x0} -> {x1}")

        fake.request("PUT", "/fake/rotator", {"mechanical": 120})
        x2, log = guide_kept(0)
        moved = (x2 - x0 + 180.0) % 360.0 - 180.0
        expect(re.findall(turn_line, log) == ["20.0"] and abs(abs(moved) - 20.0) < 0.2,
               f"a turn by 20 deg: {re.findall(turn_line, log)}, xAngle {x0} -> {x2}")
    finally:
        stopped_and_disconnected(cli)
        cli.call("set_selected_rotator", {"rotator": "None"})
        cli.call("set_connected", {"connected": True}, timeout=60)
    return (f"an old calibration (sky angle): one Alert, calibrated again ({x0}) in the same guide; then with no new "
            f"calibration a sync by 180 deg: xAngle stays {x1}; a turn by 20 deg: {x2}")


def scenario_auto_connect(lane):
    """--auto-connect against the running fake, as the systemd unit starts the daemon."""
    lane.end_daemon()
    t0 = time.time()
    cli = lane.start_daemon(extra_args=("--auto-connect",))
    up = time.time() - t0
    first = connected_by_device(cli)
    expect(first == {"all": True, "camera": True, "mount": True, "rotator": False},
           f"get_connected when the RPC port first answers: {first}")
    evs = settle_events(cli, 0)
    names = [e["Event"] for e in evs]
    expect(not [n for n in names if n.startswith("Equipment")], f"Equipment* events after an auto-connect: {names}")
    expect(names == ["Version", "CalibrationComplete", "AppState"],
           f"events on connecting after an auto-connect that loaded a calibration: {names}")
    expect(cli.call("get_calibrated") is True, "the saved calibration was not auto-loaded at startup")
    expect("headless: auto-connect succeeded" in lane.debug.text(), "no 'auto-connect succeeded' in the debug log")
    return (f"RPC port up after {up:.0f} s with everything connected; events on connecting {names} (the auto-loaded "
            "calibration as a CalibrationComplete); calibration auto-loaded")


def scenario_auto_connect_late_fake(lane):
    """--auto-connect with the Alpaca server not up yet: the #104 retry connects it once it is."""
    cli = lane.cli
    lane.end_daemon()
    lane.stop_fake()
    t0 = time.time()
    cli = lane.start_daemon(extra_args=("--auto-connect",))
    dbg = lane.debug
    first = connected_by_device(cli)
    expect(first == {"all": False, "camera": False, "mount": False, "rotator": False},
           f"get_connected with no Alpaca server: {first}")
    eq = equipment(cli)
    expect({k: v[1] for k, v in eq.items()} == {"camera": False, "mount": False},
           f"get_current_equipment with no Alpaca server: {eq}")
    expect(cli.call("get_app_state") == "Stopped", "not Stopped")
    failed = dbg.wait(r"headless: auto-connect failed: (.*)", 30, lane.daemon)[0]
    expect(failed.startswith("equipment failed to connect: camera") and " mount" in failed,
           f"auto-connect failure: {failed!r}")
    # the first retry 15 s after the failed connect, the second 30 s after the first
    first_fail = dbg.wait(r"connect retry: the (camera|mount) failed to connect \(.*\); next attempt in (\d+) s "
                          r"\(failure 1\)", 30, lane.daemon, count=2)
    expect(sorted(first_fail) == [("camera", str(RETRY_FIRST_S)), ("mount", str(RETRY_FIRST_S))],
           f"after the auto-connect: {first_fail}")
    t1 = time.time()
    second = dbg.wait(r"connect retry: the (camera|mount) failed to connect \(.*\); next attempt in (\d+) s "
                      r"\(failure 2\)", RETRY_FIRST_S + 30, lane.daemon, count=2)
    t2 = time.time()
    expect(sorted(second) == [("camera", str(RETRY_SECOND_S)), ("mount", str(RETRY_SECOND_S))],
           f"after the first retry: {second}")
    expect(RETRY_FIRST_S - 3 <= t2 - t1 <= RETRY_FIRST_S + 15, f"the first retry {t2 - t1:.0f} s after the failure")
    probes = dbg.wait(r"connect retry: attempt (\d) for the (camera|mount): probing the Alpaca server", 1, count=2)
    quiet = cli.events_since(0)
    expect(not alerts(quiet) and not [e for e in quiet if e["Event"].startswith("Equipment")],
           f"events during the failed retries: {names_of(quiet)}")
    # the server comes up; the third attempt connects both
    mark = cli.mark()
    lane.start_fake()
    t3 = time.time()
    rec = cli.wait_events(mark, "EquipmentReconnected", count=2, timeout=RETRY_SECOND_S + 60)
    t4 = time.time()
    devices = sorted(e.get("device_type") for e in rec)
    expect(devices == ["camera", "mount"], f"EquipmentReconnected for {devices}")
    expect(t4 - t2 >= RETRY_SECOND_S - 3, f"connected {t4 - t2:.0f} s after the second failure, before its "
                                          f"{RETRY_SECOND_S} s")
    expect(connected_by_device(cli) == {"all": True, "camera": True, "mount": True, "rotator": False},
           f"get_connected after the retry: {connected_by_device(cli)}")
    evs = settle_events(cli, mark)
    expect(not alerts(evs), f"Alerts on the retry's connect: {names_of(evs)}")
    return (f"failed: {failed!r}; retries logged 15 s then 30 s apart ({len(probes)} probes seen), no event or Alert; "
            f"fake up {t3 - t0:.0f} s after start; EquipmentReconnected {devices} {t4 - t3:.0f} s later "
            f"({t4 - t2:.0f} s after the 2nd failure); events {names_of(evs)}")


def config_path(lane):
    return os.path.join(lane.work, "home", f".OpenAstroPHD2-instance{lane.args.instance}")


def set_profile_entries(lane, profile_id, entries):
    """Edit the stopped daemon's config file (a wxFileConfig): set `key=value` in the group
    [profile/<profile_id>/<group>] for each (group, key) -> value of `entries`; each entry must already be there."""
    path = config_path(lane)
    with open(path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    group, done = None, set()
    for i, line in enumerate(lines):
        m = re.match(r"^\[(.*)\]\s*$", line)
        if m:
            group = m.group(1)
            continue
        key = line.split("=", 1)[0]
        for (g, k), value in entries.items():
            if group == f"profile/{profile_id}/{g}" and key == k:
                lines[i] = f"{k}={value}"
                done.add((g, k))
    missing = set(entries) - done
    expect(not missing, f"no {sorted(missing)} in profile {profile_id} of {path}")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))


def scenario_stale_selection(lane):
    """The profile file edited offline, as an upgrade or a hand edit leaves it, then a restart: a camera and a mount
    that are in no list, then a camera and a mount that differ from the lists only in case (#115 step 3, S2)."""
    cli, fake = lane.cli, lane.fake
    pid = cli.call("get_profile")["id"]
    out = []

    def restart_with(camera, mount):
        lane.cli.call("set_connected", {"connected": False}, timeout=60)
        lane.end_daemon()
        set_profile_entries(lane, pid, {("camera", "LastMenuChoice"): camera, ("scope", "LastMenuChoice"): mount})
        return lane.start_daemon()

    # In no list: LoadGearChoices finds no match, so the camera falls back to the first item of its (sorted) list,
    # the Alpaca camera on the profile's server, and the mount to '' (no mount device); both are written back
    cli = restart_with("Alpaca Camera [stale.invalid:1/0]", "Alpaca Mount [stale.invalid:1/0]")
    got = (cli.call("get_selected_camera"), cli.call("get_selected_mount"))
    expect(got == (camera_choice(fake), ""), f"get_selected_camera / _mount with a stale camera and mount: {got}")
    eq = equipment(cli)
    expect(eq == {"camera": (camera_choice(fake), False)}, f"get_current_equipment with a stale camera and mount: {eq}")
    created = lane.debug.wait(r"Created new scope of type (.*) = ", 10, lane.daemon)
    expect(created == [""], f"the mounts created at startup: {created}")
    expect(connected_by_device(cli) == {"all": False, "camera": False, "mount": False, "rotator": False},
           f"get_connected: {connected_by_device(cli)}")
    out.append(f"stale: camera {got[0]!r}, mount {got[1]!r}, equipment {eq}")

    # Only the case differs: wxChoice::SetStringSelection matches without case, so both resolve to the list's
    # item, and the list's casing is what is written back
    cli = restart_with(camera_choice(fake).swapcase(), mount_choice(fake).upper())
    got = (cli.call("get_selected_camera"), cli.call("get_selected_mount"))
    expect(got == (camera_choice(fake), mount_choice(fake)),
           f"get_selected_camera / _mount with the case changed: {got}")
    eq = equipment(cli)
    expect(eq == {"camera": (camera_choice(fake), False), "mount": (mount_choice(fake), False)},
           f"get_current_equipment with the case changed: {eq}")
    cli.call("set_connected", {"connected": True}, timeout=60)
    expect(connected_by_device(cli) == {"all": True, "camera": True, "mount": True, "rotator": False},
           f"get_connected after connecting: {connected_by_device(cli)}")
    out.append(f"case only: resolved to {got}, connected")
    return "; ".join(out)


def stopped_and_disconnected(cli):
    """No capture and nothing connected, whatever the scenario before left."""
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    cli.call("set_connected", {"connected": False}, timeout=60)


def free_port():
    """A local TCP port nothing listens on: a connect to it is refused at once."""
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def selections(cli):
    return cli.call("get_selected_camera"), cli.call("get_selected_mount")


def scenario_guide_connects_first(lane, args):
    """guide on a guider whose camera and mount are selected but were never connected (#104, the guide RPC's
    connect-first): both are connected first, then it calibrates and guides; after a user's disconnect guide refuses
    instead, naming the devices."""
    cli = lane.cli
    out = []
    stopped_and_disconnected(cli)
    lane.end_daemon()
    cli = lane.start_daemon()  # no --auto-connect: nothing connected and nothing asked for yet
    expect(connected_by_device(cli) == {"all": False, "camera": False, "mount": False, "rotator": False},
           f"get_connected after a start without --auto-connect: {connected_by_device(cli)}")
    start = cli.mark()
    t0 = time.time()
    expect(cli.call("guide", {"settle": e2e.SETTLE, "recalibrate": True}, timeout=60) == 0, "guide did not return 0")
    took = time.time() - t0
    # connected before guide returned: the connect-first runs inside the request
    expect(connected_by_device(cli) == {"all": True, "camera": True, "mount": True, "rotator": False},
           f"get_connected once guide returned: {connected_by_device(cli)}")
    first = lane.debug.wait(r"guide: the (camera|mount) is not connected; connecting it first", 5, lane.daemon, count=2)
    expect(first == ["camera", "mount"], f"the devices guide connected first: {first}")
    sc = cli.wait_events(start, "StartCalibration", timeout=60, abort_on=GUIDE_FAILURES)[0]
    cal_from = cli.events_since(start).index(sc) + start
    cli.wait_events(cal_from, "CalibrationComplete", timeout=args.calibration_timeout, abort_on=GUIDE_FAILURES)
    done = cli.wait_events(cal_from, "SettleDone", timeout=e2e.SETTLE["timeout"] + 30, abort_on=GUIDE_FAILURES)[0]
    expect(done.get("Status") == 0 and not done.get("Error"), f"SettleDone {strip(done)}")
    after = cli.events_since(start).index(done) + start + 1
    cli.wait_events(after, "GuideStep", count=3, timeout=60, abort_on=GUIDE_FAILURES)
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the settle")
    before_cal = names_of(cli.events_since(start)[:cal_from - start])
    # the connects' own events, then the guide request's (the calibration the connect auto-loaded is replaced)
    expect(before_cal == ["ConfigurationChange", "LockPositionSet"],
           f"events between guide and StartCalibration: {before_cal}")
    e2e.check_guide_request_order(cli.events_since(cal_from))
    out.append(f"guide returned 0 after {took:.1f} s with the camera and mount connected first; events before the "
               f"calibration {before_cal}; calibrated, settled, guiding")

    # disconnected by the user: guide does not connect them again
    stopped_and_disconnected(cli)
    text = expect_error(cli, "guide", {"settle": e2e.SETTLE, "recalibrate": True}, 1,
                        "all equipment must be connected first: the camera was disconnected by the user; the mount "
                        "was disconnected by the user")
    expect(connected_by_device(cli)["all"] is False and cli.call("get_app_state") == "Stopped",
           "guide after a user disconnect connected or started something")
    out.append(f"after set_connected false: {text!r}")
    cli.call("set_connected", {"connected": True}, timeout=60)
    return "; ".join(out)


def scenario_alpaca_server_carry(lane):
    """set_alpaca_server with nothing connected (EquipmentManager's AlpacaServerChanging/Changed): the Alpaca
    selections follow the new server, nothing connects or disconnects, and a device still to be connected (#104) is
    tried again at once on the new server; a device the user disconnected is not."""
    try:
        return alpaca_server_carry(lane)
    finally:
        # the scenarios after it run on the fake, with its mount on, whatever failed here
        lane.fake.request("PUT", "/fake/unplug", {"device": "telescope", "unplugged": "false"})
        if not any(lane.cli.call("get_connected", {"device": d}) for d in ("camera", "mount")):
            lane.cli.call("set_alpaca_server", {"port": lane.fake.port})


def alpaca_server_carry(lane):
    cli, fake = lane.cli, lane.fake
    out = []
    stopped_and_disconnected(cli)
    # the mount fails to connect, so the #104 retry wants it; the camera connects, then the user disconnects it
    fake.request("PUT", "/fake/unplug", {"device": "telescope", "unplugged": "true"})
    code, msg = call_error(cli, "set_connected", {"connected": True}, timeout=60)
    expect(code == 1 and msg.startswith("equipment failed to connect: mount ("), f"connect all: {code} {msg!r}")
    cli.call("set_connected", {"connected": False, "device": "camera"}, timeout=60)
    expect(connected_by_device(cli) == {"all": False, "camera": False, "mount": False, "rotator": False},
           f"get_connected before set_alpaca_server: {connected_by_device(cli)}")
    expect(selections(cli) == (camera_choice(fake), mount_choice(fake)), f"selections: {selections(cli)}")

    # another server, with nothing on it: both Alpaca selections move there, the mount is tried there at once
    other = free_port()
    lane.debug.mark()
    mark = cli.mark()
    expect(cli.call("set_alpaca_server", {"port": other}) == 0, "set_alpaca_server to another port did not return 0")
    want = (f"Alpaca Camera [{fake.host}:{other}/0]", f"Alpaca Mount [{fake.host}:{other}/0]")
    expect(selections(cli) == want, f"selections after set_alpaca_server port {other}: {selections(cli)}")
    expect(connected_by_device(cli)["all"] is False, "something connected on set_alpaca_server")
    tried = lane.debug.wait(r"connect retry: the Alpaca server settings changed; the (\w+) is tried again now", 5,
                            lane.daemon)
    expect(tried == ["mount"], f"the devices tried again after the server change: {tried}")
    lane.debug.wait(rf"connect probe: mount at {re.escape(fake.host)}:{other} device 0", 15, lane.daemon)
    failed = lane.debug.wait(r"connect retry: the mount failed to connect \(.*\); next attempt in (\d+) s "
                             r"\(failure (\d+)\)", 30, lane.daemon)
    expect(failed == [(str(RETRY_FIRST_S), "1")], f"the mount's attempt on the new server: {failed}")
    evs = settle_events(cli, mark)
    names = names_of(evs)
    # the new mount choice builds a new mount, which sends its guide parameters
    expect(names == ["ConfigurationChange"] + ["GuideParamChange"] * 3,
           f"events on set_alpaca_server and the failed attempt: {names}")
    out.append(f"port {other}: selections {want}, the mount tried there at once and failed (next in "
               f"{RETRY_FIRST_S} s, failure 1), events {names}")

    # back to the fake, the mount powered on: the mount connects at once, the camera stays disconnected
    fake.request("PUT", "/fake/unplug", {"device": "telescope", "unplugged": "false"})
    lane.debug.mark()
    mark = cli.mark()
    expect(cli.call("set_alpaca_server", {"port": fake.port}) == 0, "set_alpaca_server back did not return 0")
    expect(selections(cli) == (camera_choice(fake), mount_choice(fake)), f"selections back: {selections(cli)}")
    rec = cli.wait_events(mark, "EquipmentReconnected", timeout=30)
    expect([e.get("device_type") for e in rec] == ["mount"], f"EquipmentReconnected {[strip(e) for e in rec]}")
    evs = settle_events(cli, mark)
    expect(connected_by_device(cli) == {"all": False, "camera": False, "mount": True, "rotator": False},
           f"get_connected after the mount's retry: {connected_by_device(cli)}")
    expect(not re.search(r"connect retry: attempt \d+ for the camera", lane.debug.text()),
           "the camera the user disconnected was tried")
    names = names_of(evs)
    expect(names == (["ConfigurationChange"] + ["GuideParamChange"] * 3 +
                     ["ConfigurationChange", "EquipmentReconnected"]),
           f"events of the change back and the mount's retry: {names}")
    out.append(f"port {fake.port} again: selections back, the mount reconnected at once (events {names}), the camera "
               "left disconnected")
    cli.call("set_connected", {"connected": True}, timeout=60)
    expect(cli.call("get_connected") is True, "not connected after connect all")
    return "; ".join(out)


# the fake holds the mount's refused Connected=true PUT this long, so the #104 probe is in flight at the shutdown
PROBE_HELD_MS = 6000


def scenario_shutdown_during_probe(lane):
    """shutdown while the #104 background probe for the mount waits on the server: a clean exit (status 0, no
    sanitizer report), as prompt as the probe's request allows, with no connect started after it."""
    cli, fake = lane.cli, lane.fake
    stopped_and_disconnected(cli)
    fake.request("PUT", "/fake/unplug", {"device": "telescope", "unplugged": "true", "delay_ms": str(PROBE_HELD_MS)})
    lane.debug.mark()
    code, msg = call_error(cli, "set_connected", {"connected": True, "device": "mount"}, timeout=60)
    expect(code == 1, f"the mount's connect: {code} {msg!r}")
    lane.debug.wait(r"connect retry: the mount failed to connect \(.*\); next attempt in \d+ s \(failure 1\)", 10,
                    lane.daemon)
    lane.debug.wait(r"connect retry: attempt \d+ for the mount: probing the Alpaca server", RETRY_FIRST_S + 30,
                    lane.daemon)
    lane.debug.wait(r"connect probe: mount at ", 5, lane.daemon)
    time.sleep(1.0)  # its Connected read has answered; the fake holds its Connected=true PUT
    text = lane.debug.text()
    expect(not re.search(r"connect probe: mount not connected", text), "the probe ended before the shutdown")
    t0 = time.time()
    status = lane.end_daemon()
    took = time.time() - t0
    limit = PROBE_HELD_MS / 1000.0 + 15
    expect(took < limit, f"the daemon took {took:.0f} s to exit, expected under {limit:.0f} s")
    text = lane.debug.text()
    stopped = text.find("connect retry: stopped (shutting down)")
    expect(stopped >= 0, "no 'connect retry: stopped (shutting down)' in the debug log")
    expect("connect retry: connecting the mount" not in text, "a background connect of the mount started")
    fake.request("PUT", "/fake/unplug", {"device": "telescope", "unplugged": "false", "delay_ms": "0"})
    lane.start_daemon()
    return f"shutdown with the probe in flight: {status} after {took:.1f} s; the retry stopped, no connect after it"


# ---------------------------------------------------------------------------------------------------------------
# the faults lane


def scenario_camera_drop_loop(lane):
    """While looping: a 1280 stops the loop; a 1031 reconnects the camera and the loop goes on."""
    cli, fake = lane.cli, lane.fake
    out = []
    start = cli.mark()
    expect(cli.call("loop") == 0, "loop did not return 0")
    cli.wait_events(start, "LoopingExposures", count=2, timeout=60, abort_on=("LoopingExposuresStopped",))
    mark = cli.mark()
    fake.inject("imagearray", 1280, 1, "e2e loop drop")
    cli.wait_events(mark, "LoopingExposuresStopped", timeout=60)
    evs = settle_events(cli, mark)
    drop_names = names_of(evs)
    # #186: a failed frame stops the loop with one LoopingExposuresStopped
    expect(drop_names == ["Alert", "LoopingExposuresStopped"],
           f"events of a 1280 while looping: {drop_names}, expected ['Alert', 'LoopingExposuresStopped']")
    expect(cli.call("get_app_state") == "Stopped", f"app state {cli.call('get_app_state')} after a 1280 while looping")
    expect(cli.call("get_connected") is True, "the camera disconnected after a 1280 while looping")
    out.append(f"1280 while looping: {drop_names}, Stopped")

    start = cli.mark()
    cli.call("loop")
    cli.wait_events(start, "LoopingExposures", count=2, timeout=60, abort_on=("LoopingExposuresStopped",))
    mark = cli.mark()
    fake.inject("imagearray", 1031, 1, "e2e camera not connected")
    rec = cli.wait_events(mark, "EquipmentReconnected", timeout=60, abort_on=("EquipmentReconnectFailed",))
    after = cli.events_since(mark).index(rec[0]) + mark + 1
    cli.wait_events(after, "LoopingExposures", count=2, timeout=60, abort_on=("LoopingExposuresStopped",))
    evs = cli.events_since(mark)
    disc = [e for e in evs if e["Event"] == "EquipmentDisconnected"]
    expect(len(disc) == 1 and disc[0].get("device_type") == "camera" and disc[0].get("reconnecting") is True,
           f"EquipmentDisconnected for a 1031: {[strip(e) for e in disc]}")
    expect(disc[0].get("reason") == "The Alpaca server reports the camera as not connected: e2e camera not connected",
           f"reason {disc[0].get('reason')!r}")
    expect(rec[0].get("device_type") == "camera", f"EquipmentReconnected {strip(rec[0])}")
    order = [n for n in names_of(evs) if n in ("EquipmentDisconnected", "EquipmentReconnected", "Alert")]
    expect(order == ["EquipmentDisconnected", "Alert", "EquipmentReconnected"],
           f"order {order}, expected ['EquipmentDisconnected', 'Alert', 'EquipmentReconnected']")
    expect(cli.call("get_app_state") == "Looping", "not looping after the camera reconnected")
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    out.append(f"1031 while looping: {order}, looping again")
    return "; ".join(out)


def scenario_mount_read_errors_calibration(lane, args):
    """declination and sideofpier failing for the whole calibration: it completes, Dec and pier side unknown."""
    cli, fake = lane.cli, lane.fake
    lane.debug.mark()
    for call in ("declination", "sideofpier"):
        fake.request("PUT", "/fake/inject", {"device": "telescope", "call": call, "error": 1024, "count": 100000,
                                             "message": f"e2e {call} read failed"})
    try:
        evs, done = lane.calibrate(args.calibration_timeout)
    finally:
        for call in ("declination", "sideofpier"):
            fake.request("PUT", "/fake/inject", {"device": "telescope", "call": call, "count": 0})
    legs = e2e.check_full_calibration(evs)
    cal = cli.call("get_calibration_data", {"which": "Mount"})
    expect(cal.get("calibrated") is True, f"not calibrated: {cal}")
    # the first calibration of a new profile turns auto-restore on (CheckCalibrationAutoLoad: the mount reports
    # its position), with no Alert
    expect(setup(cli)["auto_restore_calibration"] is True, "auto_restore_calibration still off after the new "
                                                           "profile's first calibration")
    # an unknown Dec and side of pier are null in get_calibration_data (#189), not UNKNOWN_DECLINATION (997 rad,
    # src/mount.h) through degrees(), 57123.9, and the field there, so Ara can tell the calibration lacks them
    expect("declination" in cal and cal["declination"] is None,
           f"calibration declination {cal.get('declination', '(missing)')!r}, expected null (unknown)")
    expect("pierSide" in cal and cal["pierSide"] is None,
           f"calibration pierSide {cal.get('pierSide', '(missing)')!r}, expected null (unknown)")
    # the driver's reads are in the debug log
    pier = set(lane.debug.wait(r"ScopeAlpaca::SideOfPier\(\) returns (-?\d+)", 1, count=1))
    expect(pier == {"-1"}, f"SideOfPier() returned {sorted(pier)} during the calibration, expected only -1 "
                           "(PIER_SIDE_UNKNOWN)")
    names = names_of(evs)
    expect(not alerts(evs), f"Alerts during the calibration: {names}")
    return (f"calibration completed ({legs}), get_calibration_data declination {cal['declination']!r} "
            f"pierSide {cal['pierSide']!r}, SideOfPier() {sorted(pier)}, no Alert; guiding")


def scenario_pulseguide_errors_calibration(lane, args):
    """#349: a pulse the mount refuses while calibrating is sent again; refusals that go on end the calibration. A mount
    that made its pulses but reports each one done too late calibrates with none sent again."""
    cli, fake = lane.cli, lane.fake

    def fail_pulses(count):
        fake.request("PUT", "/fake/inject", {"device": "telescope", "call": "pulseguide", "error": 1280, "count": count,
                                             "message": "e2e pulseguide failed"})

    def stop():
        cli.call("stop_capture")
        cli.wait_state("Stopped", 30)

    stop()
    lane.debug.mark()
    fail_pulses(2)
    try:
        evs, _ = lane.calibrate(args.calibration_timeout)
    finally:
        fail_pulses(0)
    legs = e2e.check_full_calibration(evs)
    resent = re.findall(CAL_PULSE_RESENT_LINE, lane.debug.text())
    expect(resent == ["1", "2"], f"refused calibration pulses sent again: {resent}, expected the 1st and 2nd in a row")
    # at most one PulseGuide Alert: none when the scenario before raised one within the minute (#188). The lane's long
    # step also gets the calibration the too-few-steps advisory
    expect(len(alerts(evs, PULSEGUIDE_ALERT)) <= 1, f"Alerts {[e.get('Msg') for e in alerts(evs)]}, expected at most "
                                                    f"one {PULSEGUIDE_ALERT_MSG!r}")

    stop()
    e2e.loop_and_find_star(cli)
    mark = cli.mark()
    lane.debug.mark()
    fail_pulses(100000)
    try:
        expect(cli.call("guide", {"settle": e2e.SETTLE, "recalibrate": True}) == 0, "guide did not return 0")
        failed = cli.wait_events(mark, "CalibrationFailed", timeout=120, abort_on=("CalibrationComplete",))
        evs = settle_events(cli, mark, quiet_s=2.0)
    finally:
        fail_pulses(0)
    expect(failed[0].get("Reason") == CAL_PULSES_FAILED, f"CalibrationFailed {strip(failed[0])}")
    expect(len(alerts(evs, CAL_PULSES_FAILED)) == 1, f"Alerts {[e.get('Msg') for e in alerts(evs)]}")
    failed_moves = len(re.findall(FAILED_MOVE_LINE, lane.debug.text()))
    expect(failed_moves == MAX_FAILED_GUIDE_MOVES,
           f"the calibration ended after {failed_moves} failed pulses, expected {MAX_FAILED_GUIDE_MOVES}")

    # every calibration pulse a failed move, over 2 s late (pulse_wait.h); guiding starts with the mount in time again
    stop()
    e2e.loop_and_find_star(cli)
    mark = cli.mark()
    lane.debug.mark()
    fake.request("PUT", "/fake/pulse_tail", {"ms": 2500})
    try:
        expect(cli.call("guide", {"settle": e2e.SETTLE, "recalibrate": True}) == 0, "guide did not return 0")
        cli.wait_events(mark, "CalibrationComplete", timeout=args.calibration_timeout, abort_on=("CalibrationFailed",))
    finally:
        fake.request("PUT", "/fake/pulse_tail", {"ms": 0})
    late = len(re.findall(FAILED_MOVE_LINE, lane.debug.text()))
    expect(late > MAX_FAILED_GUIDE_MOVES, f"{late} late pulses, expected more than {MAX_FAILED_GUIDE_MOVES}")
    resent = re.findall(CAL_PULSE_RESENT_LINE, lane.debug.text())
    expect(not resent, f"late calibration pulses sent again: {resent}")
    done = cli.wait_events(mark, "SettleDone", timeout=e2e.SETTLE["timeout"] + 30, abort_on=e2e.GUIDE_FAILURES)[0]
    expect(done.get("Status") == 0, f"SettleDone {strip(done)}, expected Status 0")
    return (f"2 refused pulses sent again, calibration completed ({legs}); refusing on, CalibrationFailed after "
            f"{failed_moves}; calibrated with all {late} pulses late, none sent again, guiding")


def scenario_mount_connected_before_home(lane):
    """The mount connected before it was homed: AlpacaBridge answers a Celestron CGX's declination with 1280 until
    FindHome. Once it answers, the guider must read the Dec on the same connection, not report it Unknown until the
    mount is connected again."""
    cli, fake = lane.cli, lane.fake
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    cli.call("set_connected", {"device": "mount", "connected": False}, timeout=60)
    lane.debug.mark()
    fake.request("PUT", "/fake/inject", {"device": "telescope", "call": "declination", "error": 1280, "count": 100000,
                                         "message": "e2e encoder reference is unknown; run FindHome"})
    try:
        cli.call("set_connected", {"device": "mount", "connected": True}, timeout=60)
        expect(cli.call("get_connected", {"device": "mount"}) is True, "the mount did not connect before its home")
        lane.debug.wait(r"Alpaca Mount: cannot get declination", 5)
    finally:
        fake.request("PUT", "/fake/inject", {"device": "telescope", "call": "declination", "count": 0})
    # homed: guide on the kept calibration, which reads the mount's Dec as it starts
    want = fake.request("GET", "/api/v1/telescope/0/declination")["Value"]
    lane.debug.mark()
    e2e.loop_and_find_star(cli)
    start = cli.mark()
    expect(cli.call("guide", {"settle": e2e.SETTLE, "recalibrate": False}) == 0, "guide did not return 0")
    done = cli.wait_events(start, "SettleDone", timeout=e2e.SETTLE["timeout"] + 60, abort_on=GUIDE_FAILURES)
    expect(done[0].get("Status") == 0, f"SettleDone {strip(done[0])}")
    got = lane.debug.wait(r"AdjustCalibrationForScopePointing \([^)]*\): current dec=(\S+)", 5)[-1]
    expect(got != "Unknown", "the Dec is still Unknown after the mount was homed")
    expect(abs(float(got) - want) < 0.1, f"current dec={got}, the mount is at {want}")
    return f"declination 1280 at connect, then current dec={got} on the same connection; guiding"


def scenario_pulseguide_errors(lane):
    """pulseguide failing while guiding: one Alert, none more while the pulses keep failing (#188), guiding goes on
    through fewer than 10 failed moves in a row, the mount stays connected; the 10th failed move in a row stops
    guiding (#213)."""
    cli, fake = lane.cli, lane.fake
    expect(cli.call("get_app_state") == "Guiding", "not guiding")
    # bigger corrections, so every frame sends a pulse
    fake.request("PUT", "/fake/shift", {"dx": 4, "dy": 4})
    mark = cli.mark()
    log0 = fake_log_size(lane)
    lane.debug.mark()
    fake.request("PUT", "/fake/inject", {"device": "telescope", "call": "pulseguide", "error": 1280, "count": 100000,
                                         "message": "e2e pulseguide failed"})
    try:
        steps = cli.wait_events(mark, "GuideStep", count=6, timeout=90, abort_on=GUIDE_FAILURES)
    finally:
        fake.request("PUT", "/fake/inject", {"device": "telescope", "call": "pulseguide", "count": 0})
    evs = settle_events(cli, mark)
    failed = fake_log_since(lane, log0).count("injected error 1280 on /api/v1/telescope/0/pulseguide")
    failed_moves = len(re.findall(FAILED_MOVE_LINE, lane.debug.text()))
    # a shorter run of failed moves than the stop's keeps guiding (#213)
    expect(0 < failed_moves < MAX_FAILED_GUIDE_MOVES,
           f"{failed_moves} failed moves in the short run, expected 1 to {MAX_FAILED_GUIDE_MOVES - 1}")
    expect(not alerts(evs, FAILED_MOVES_ALERT), f"the failed-moves Alert after {failed_moves} failed moves")
    pulse_alerts = alerts(evs, PULSEGUIDE_ALERT)
    # throttled (#188): the first failed pulse raises the Alert, and no more while the pulses keep failing (Ara
    # pauses on every Alert), not one per failed pulse (two a frame when both axes correct)
    expect(failed > 1 and len(pulse_alerts) == 1, f"{len(pulse_alerts)} PulseGuide Alerts for {failed} failed "
                                                   "pulses, expected 1")
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the pulseguide errors")
    expect(cli.call("get_connected", {"device": "mount"}) is True, "the mount disconnected")
    expect(not [e for e in evs if e["Event"].startswith("Equipment")], f"Equipment* events: {names_of(evs)}")
    # back to normal: corrections reach the mount again
    pulses0 = len(fake.request("GET", "/fake/pulses?clear=1")["pulses"])
    mark = cli.mark()
    fake.request("PUT", "/fake/shift", {"dx": 3, "dy": 3})
    cli.wait_events(mark, "GuideStep", count=4, timeout=60, abort_on=GUIDE_FAILURES)
    pulses = fake.request("GET", "/fake/pulses")["pulses"]
    expect(pulses, "no pulse reached the mount after the errors cleared")
    out = [f"{len(steps)} GuideSteps with pulseguide failing, {failed} failed pulses in {failed_moves} failed moves, "
           f"{len(pulse_alerts)} Alerts {pulse_alerts[0].get('Msg')!r}, guiding, the mount connected; {len(pulses)} "
           f"pulses after (before the clear {pulses0})"]

    # failing on: the 10th failed move in a row stops guiding, with an Alert naming the mount (#213)
    mark = cli.mark()
    lane.debug.mark()
    fake.request("PUT", "/fake/shift", {"dx": 4, "dy": 4})
    fake.request("PUT", "/fake/inject", {"device": "telescope", "call": "pulseguide", "error": 1280, "count": 100000,
                                         "message": "e2e pulseguide failed"})
    try:
        cli.wait_events(mark, "GuidingStopped", timeout=120, abort_on=("CalibrationFailed", "LoopingExposuresStopped"))
        evs = settle_events(cli, mark, quiet_s=2.0)
    finally:
        fake.request("PUT", "/fake/inject", {"device": "telescope", "call": "pulseguide", "count": 0})
    # the stop comes on the 10th failed move in a row, not later: the failed moves logged before the stop's own
    # Debug line (a move still in flight may finish after it)
    log = lane.debug.text()
    stop_line = re.search(STOP_LINE, log)
    expect(stop_line is not None, "no failed-moves stop in the debug log")
    failed_moves = len(re.findall(FAILED_MOVE_LINE, log[:stop_line.start()]))
    expect(failed_moves == MAX_FAILED_GUIDE_MOVES and int(stop_line.group(1)) == MAX_FAILED_GUIDE_MOVES,
           f"guiding stopped after {failed_moves} failed moves (the stop's line: {stop_line.group(0)!r}), expected "
           f"{MAX_FAILED_GUIDE_MOVES}")
    stop_alerts = alerts(evs, FAILED_MOVES_ALERT)
    expect(len(stop_alerts) == 1, f"{len(stop_alerts)} failed-moves Alerts: {names_of(evs)}")
    # pulses went through since the first run's Alert, so this run may raise one more, but no more than one (#188)
    expect(len(alerts(evs, PULSEGUIDE_ALERT)) <= 1, f"{len(alerts(evs, PULSEGUIDE_ALERT))} PulseGuide Alerts for "
                                                    f"{failed_moves} failed moves in a row, expected at most 1")
    msg = stop_alerts[0].get("Msg", "")
    expect(mount_connected_name(fake) in msg, f"the failed-moves Alert {msg!r} does not name the mount "
                                              f"{mount_connected_name(fake)!r}")
    order = [("stop" if e is stop_alerts[0] else e["Event"]) for e in evs
             if e is stop_alerts[0] or e["Event"] == "GuidingStopped"]
    expect(order == ["stop", "GuidingStopped"], f"the failed-moves Alert and GuidingStopped: {order}")
    after = evs[evs.index(stop_alerts[0]) + 1:]
    expect(not [e for e in after if e["Event"] == "GuideStep"], "GuideSteps after guiding stopped")
    expect(not [e for e in evs if e["Event"].startswith("Equipment")], f"Equipment* events: {names_of(evs)}")
    state = cli.call("get_app_state")
    expect(state in ("Looping", "Selected", "Stopped"), f"app state {state} after the stop")
    expect(cli.call("get_connected", {"device": "mount"}) is True, "the mount disconnected")
    out.append(f"failing on: stopped after {failed_moves} failed moves, Alert {msg!r}, then GuidingStopped, {state}")

    # the pulses go through again: guide on the same calibration for the scenarios that follow
    start = cli.mark()
    expect(cli.call("guide", {"settle": e2e.SETTLE, "recalibrate": False}) == 0, "guide did not return 0")
    done = cli.wait_events(start, "SettleDone", timeout=e2e.SETTLE["timeout"] + 60, abort_on=GUIDE_FAILURES)[0]
    expect(done.get("Status") == 0, f"SettleDone {strip(done)}")
    cli.wait_events(start, "GuideStep", count=3, timeout=60, abort_on=GUIDE_FAILURES)
    out.append("guide settled again")
    return "; ".join(out)


def scenario_guide_output_off(lane):
    """Guide output turned off while guiding (set_guide_output_enabled false, as the Guiding Assistant does): each
    frame's guide move is refused, never sent to the mount, and is not a failed move (#213). Guiding goes on past
    MAX_FAILED_GUIDE_MOVES frames with no failed-moves Alert, and guides again once output is back on."""
    cli = lane.cli
    expect(cli.call("get_app_state") == "Guiding", "not guiding")
    frames = MAX_FAILED_GUIDE_MOVES + 5
    mark = cli.mark()
    expect(cli.call("set_guide_output_enabled", {"enabled": False}) == 0, "set_guide_output_enabled false failed")
    try:
        steps = cli.wait_events(mark, "GuideStep", count=frames, timeout=90, abort_on=GUIDE_FAILURES)
        evs = settle_events(cli, mark)
        stop_alerts = alerts(evs, FAILED_MOVES_ALERT)
        expect(not stop_alerts, f"failed-moves Alerts with guide output off: {[e.get('Msg') for e in stop_alerts]}")
        expect(cli.call("get_app_state") == "Guiding", "not guiding with guide output off")
    finally:
        cli.call("set_guide_output_enabled", {"enabled": True})
    mark = cli.mark()
    cli.wait_events(mark, "GuideStep", count=3, timeout=60, abort_on=GUIDE_FAILURES)
    return f"{len(steps)} GuideSteps with guide output off, no failed-moves Alert, guiding; output on again, guiding"


def scenario_third_drop(lane):
    """3 frames in a row failing with 1280 while guiding: 2 StarLost, then the #103 reconnect, guiding goes on."""
    cli, fake = lane.cli, lane.fake
    expect(cli.call("get_app_state") == "Guiding", "not guiding")
    mark = cli.mark()
    fake.inject("imagearray", 1280, 3, "e2e third drop")
    rec = cli.wait_events(mark, "EquipmentReconnected", timeout=90, abort_on=GUIDING_ENDED)
    after = cli.events_since(mark).index(rec[0]) + mark + 1
    cli.wait_events(after, "GuideStep", count=3, timeout=60, abort_on=GUIDING_ENDED)
    evs = cli.events_since(mark)
    names = names_of(evs)
    lost = [e for e in evs if e["Event"] == "StarLost"]
    disc = [e for e in evs if e["Event"] == "EquipmentDisconnected"]
    expect(len(lost) == 2, f"{len(lost)} StarLost for 3 dropped frames, expected 2 (the 3rd reconnects): {names}")
    expect(len(disc) == 1 and disc[0].get("reconnecting") is True, f"EquipmentDisconnected: {names}")
    want = "The camera failed 3 image acquisitions in a row (Alpaca error 1280: e2e third drop)"
    expect(disc[0].get("reason") == want, f"reason {disc[0].get('reason')!r}")
    seq = [n for n in names if n in ("StarLost", "EquipmentDisconnected", "EquipmentReconnected")]
    expect(seq == ["StarLost", "StarLost", "EquipmentDisconnected", "EquipmentReconnected"], f"order {seq}")
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the reconnect")
    return f"{seq}, guiding (events {names})"


def scenario_capture_timeout(lane):
    """An exposure that never completes: the watchdog disconnects and reconnects the camera, guiding goes on."""
    cli, fake = lane.cli, lane.fake
    expect(cli.call("get_app_state") == "Guiding", "not guiding")
    cli.call("set_camera_timeout", {"timeout_ms": 5000})
    mark = cli.mark()
    fake.request("PUT", "/fake/hold", {"frames": 1})
    rec = cli.wait_events(mark, "EquipmentReconnected", timeout=90, abort_on=GUIDING_ENDED)
    after = cli.events_since(mark).index(rec[0]) + mark + 1
    cli.wait_events(after, "GuideStep", count=3, timeout=60, abort_on=GUIDING_ENDED)
    evs = cli.events_since(mark)
    names = names_of(evs)
    disc = [e for e in evs if e["Event"] == "EquipmentDisconnected"]
    expect(len(disc) == 1 and disc[0].get("reconnecting") is True, f"EquipmentDisconnected: {names}")
    want = "After 5.5 sec the camera has not completed a 0.5 sec exposure"
    expect(str(disc[0].get("reason")).startswith(want), f"reason {disc[0].get('reason')!r}")
    lost = [e for e in evs if e["Event"] == "StarLost"]
    expect(not lost, f"{len(lost)} StarLost for a capture timeout, expected none: {names}")
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the reconnect")
    seq = [n for n in names if n in ("StarLost", "EquipmentDisconnected", "EquipmentReconnected")]
    expect(seq == ["EquipmentDisconnected", "EquipmentReconnected"], f"order {seq}")
    return f"{seq}, {len(lost)} StarLost, guiding (events {names})"


def guide_after_fake_back(lane):
    """Guide (no recalibration) on the fake back on the same port: it settles, with the side-of-pier Alert."""
    cli = lane.cli
    start = cli.mark()
    expect(cli.call("guide", {"settle": e2e.SETTLE, "recalibrate": False}) == 0, "guide did not return 0")
    done = cli.wait_events(start, "SettleDone", timeout=e2e.SETTLE["timeout"] + 60, abort_on=GUIDE_FAILURES)[0]
    expect(done.get("Status") == 0, f"SettleDone {strip(done)}")
    resumed = cli.events_since(start)
    expect(not [e for e in resumed if e["Event"] == "StartCalibration"], "guide recalibrated after the server came "
                                                                         "back")
    # the calibration was made with sideofpier failing: guiding on it warns
    expect(alerts(resumed, "Current calibration did not have side-of-pier information"),
           f"no side-of-pier Alert guiding on a calibration without it: {names_of(resumed)}")
    cli.wait_events(start, "GuideStep", count=3, timeout=60, abort_on=GUIDE_FAILURES)


def scenario_fake_killed(lane):
    """The Alpaca server gone between two camera calls while guiding, then back on the same port (#105, #190)."""
    cli = lane.cli
    expect(cli.call("get_app_state") == "Guiding", "not guiding")
    truth = lane.fake.truth()["field_offset_px"]
    server = f"{lane.fake.host}:{lane.fake.port}"
    mark = cli.mark()
    # no call cut: the one the fake holds is answered and the next one is refused (#211; a kill that lands during
    # a call is scenario_fake_killed_mid_request)
    refuse_fake_between_calls(lane)
    try:
        cli.wait_events(mark, "GuidingStopped", timeout=90)
    finally:
        lane.stop_fake()  # the held call was answered before the refused one, so this cuts nothing
    evs = settle_events(cli, mark, quiet_s=2.0)
    names = names_of(evs)
    state = cli.call("get_app_state")
    conn = connected_by_device(cli)
    stopped = [e for e in evs if e["Event"] in ("GuidingStopped", "LoopingExposuresStopped")]
    expect(state == "Stopped", f"app state {state} with the server gone")
    # the mount is not changed by #190: it still reads connected
    expect(conn == {"all": False, "camera": False, "mount": True, "rotator": False},
           f"get_connected with the server gone: {conn}")
    # #190: the refused connection goes through the camera reconnect path, which fails with the server gone
    equip = [e for e in evs if e["Event"].startswith("Equipment")]
    expect([e["Event"] for e in equip] == ["EquipmentDisconnected", "EquipmentReconnectFailed"],
           f"Equipment* events with the server gone: {names}")
    disc, failed = equip
    t_failed = failed["_t"]
    want = f"Cannot connect to the Alpaca server at {server} (refused or unreachable)"
    expect(disc.get("device_type") == "camera" and disc.get("reconnecting") is True and disc.get("reason") == want,
           f"EquipmentDisconnected {strip(disc)}")
    expect(failed.get("device_type") == "camera" and failed.get("reason") == "the camera did not reconnect",
           f"EquipmentReconnectFailed {strip(failed)}")
    lost = [e for e in evs if e["Event"] == "StarLost"]
    seq = [n for n in names if n != "ConfigurationChange"]
    # the camera's Alert, then the reconnect's own connect failure Alert ("Cannot reach server")
    want_seq = ["EquipmentDisconnected", "Alert", "Alert", "EquipmentReconnectFailed", "GuidingStopped",
                "LoopingExposuresStopped", "LockPositionLost"]  # one LoopingExposuresStopped (#186)
    expect(seq == want_seq, f"events with the server gone: {seq}, expected {want_seq}")
    camera_alerts = [a.get("Msg", "") for a in alerts(evs) if a.get("Msg", "").startswith(want)]
    expect(camera_alerts, f"no camera Alert {want!r}: {[a.get('Msg') for a in alerts(evs)]}")
    alert = camera_alerts[0]

    # back: the same field, so the star is where the lock is; the #104 retry reconnects the camera
    lane.start_fake()
    lane.fake.request("PUT", "/fake/shift", {"dx": truth["x"], "dy": truth["y"], "absolute": "true"})
    rec = cli.wait_events(mark, "EquipmentReconnected", timeout=RETRY_FIRST_S + RETRY_SECOND_S + 45)[0]
    t_rec = time.time()
    expect(rec.get("device_type") == "camera", f"EquipmentReconnected {strip(rec)}")
    conn_back = connected_by_device(cli)
    expect(conn_back == {"all": True, "camera": True, "mount": True, "rotator": False},
           f"get_connected after the retry: {conn_back}")
    expect(cli.call("get_app_state") == "Stopped", "the retry restarted capture")
    guide_after_fake_back(lane)
    return (f"server gone: {seq} ({len(lost)} StarLost; Alert {alert[:60]!r}), state {state}, get_connected "
            f"{conn}; back: the #104 retry reconnected the camera {t_rec - t_failed:.0f} s after "
            f"EquipmentReconnectFailed, guide settled without recalibrating, with the side-of-pier Alert "
            f"({len(stopped)} stop events)")


def scenario_fake_killed_mid_request(lane):
    """The Alpaca server killed while the guider waits on a startexposure, then back on the same port (#211, #237)."""
    cli = lane.cli
    expect(cli.call("get_app_state") == "Guiding", "not guiding")
    # the reconnect is the 4th within 60 s after the scenarios before it, which the throttle would refuse instead
    lane.wait_reconnect_window()
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the wait")
    truth = lane.fake.truth()["field_offset_px"]
    server = f"{lane.fake.host}:{lane.fake.port}"
    mark = cli.mark()
    kill_fake_during_startexposure(lane)
    cli.wait_events(mark, "GuidingStopped", timeout=90)
    evs = settle_events(cli, mark, quiet_s=2.0)
    names = names_of(evs)
    state = cli.call("get_app_state")
    conn = connected_by_device(cli)
    expect(state == "Stopped", f"app state {state} with the server gone")
    # #237: the call the server died during fails with "no response from the Alpaca server" (curl's
    # CURLE_GOT_NOTHING, not a refused connection), which is transient like a timeout (#227): its frame is dropped
    # (StarLost with the reason) and guiding goes on. The next frame's call is refused, so it goes through the #190
    # camera reconnect path, which fails with the server gone, and guiding stops
    lost = [e for e in evs if e["Event"] == "StarLost"]
    expect(len(lost) == 1, f"{len(lost)} StarLost for the frame the kill cut, expected 1: {names}")
    status = str(lost[0].get("Status", ""))
    expect(status.startswith("camera error: no response from the Alpaca server"), f"StarLost Status {status!r}")
    equip = [e for e in evs if e["Event"].startswith("Equipment")]
    expect([e["Event"] for e in equip] == ["EquipmentDisconnected", "EquipmentReconnectFailed"],
           f"Equipment* events with the server gone: {names}")
    disc, failed = equip
    t_failed = failed["_t"]
    want = f"Cannot connect to the Alpaca server at {server} (refused or unreachable)"
    expect(disc.get("device_type") == "camera" and disc.get("reconnecting") is True and disc.get("reason") == want,
           f"EquipmentDisconnected {strip(disc)}")
    expect(failed.get("device_type") == "camera" and failed.get("reason") == "the camera did not reconnect",
           f"EquipmentReconnectFailed {strip(failed)}")
    # the Alerts go out from the camera's thread, so only their texts are checked, not where they fall
    seq = [n for n in names if n not in ("ConfigurationChange", "Alert")]
    want_seq = ["StarLost", "EquipmentDisconnected", "EquipmentReconnectFailed", "GuidingStopped",
                "LoopingExposuresStopped", "LockPositionLost"]  # one LoopingExposuresStopped (#186)
    expect(seq == want_seq, f"events with the server gone: {seq}, expected {want_seq} (all: {names})")
    msgs = [a.get("Msg", "") for a in alerts(evs)]
    # the kill lands in the stalled startexposure, so that is the call that fails (#211)
    cut = [m for m in msgs if m.startswith("Alpaca error -- Cannot start exposure: no response from the Alpaca server")]
    expect(len(cut) == 1, f"no single Cannot start exposure: no response Alert: {msgs}")
    expect([m for m in msgs if m.startswith(want)], f"no camera Alert {want!r}: {msgs}")
    # the mount is not changed by #190: it still reads connected
    expect(conn == {"all": False, "camera": False, "mount": True, "rotator": False},
           f"get_connected with the server gone: {conn}")

    # back: the same field, so the star is where the lock is; the #104 retry reconnects the camera
    lane.start_fake()
    lane.fake.request("PUT", "/fake/shift", {"dx": truth["x"], "dy": truth["y"], "absolute": "true"})
    rec = cli.wait_events(mark, "EquipmentReconnected", timeout=RETRY_FIRST_S + RETRY_SECOND_S + 45)[0]
    t_rec = time.time()
    expect(rec.get("device_type") == "camera", f"EquipmentReconnected {strip(rec)}")
    conn_back = connected_by_device(cli)
    expect(conn_back == {"all": True, "camera": True, "mount": True, "rotator": False},
           f"get_connected after the retry: {conn_back}")
    expect(cli.call("get_app_state") == "Stopped", "the retry restarted capture")
    guide_after_fake_back(lane)
    return (f"server gone: {seq} (Alert {cut[0][:60]!r}, StarLost {status[:50]!r}), state {state}, get_connected "
            f"{conn}; back: the #104 retry reconnected the camera {t_rec - t_failed:.0f} s after "
            f"EquipmentReconnectFailed, guide settled without recalibrating")


def scenario_guiding_assistant(lane):
    """GA start/stop while guiding, what it turns off and puts back, apply; and a run started from looping."""
    cli = lane.cli
    out = []
    expect(cli.call("get_app_state") == "Guiding", "not guiding")
    cli.call("set_variable_delay_settings", {"Enabled": True, "ShortDelaySeconds": 1, "LongDelaySeconds": 2})
    before = {"output": cli.call("get_guide_output_enabled"), "vardelay": cli.call("get_variable_delay_settings"),
              "multistar": setup(cli)["multistar_enabled"], "subframes": cli.call("get_use_subframes")}
    expect(before["output"] is True and before["vardelay"]["Enabled"] is True and before["multistar"] is True,
           f"before the run: {before}")
    lock_before = cli.call("get_lock_position")
    expect(call_error(cli, "guiding_assistant_apply", {"which": ["min_move_ra"]})[0] == 1,
           "guiding_assistant_apply before any run did not fail")
    mark = cli.mark()
    st = cli.call("guiding_assistant_start", {"duration_s": GA_DURATION_S, "measure_backlash": False})
    expect(st.get("state") == "measuring", f"guiding_assistant_start returned {st}")
    during = {"output": cli.call("get_guide_output_enabled"), "vardelay": cli.call("get_variable_delay_settings"),
              "multistar": setup(cli)["multistar_enabled"]}
    expect(during["output"] is False and during["vardelay"]["Enabled"] is False and during["multistar"] is False,
           f"during the run: {during}")
    expect_error(cli, "guide", {"settle": e2e.SETTLE}, 1,
                 "Guiding Assistant is running - call guiding_assistant_stop first")
    expect_error(cli, "guiding_assistant_start", {"duration_s": GA_DURATION_S, "measure_backlash": False}, 1,
                 "the Guiding Assistant is already running - call guiding_assistant_stop first")
    expect_error(cli, "guiding_assistant_apply", {"which": ["min_move_ra"]}, 1, "the Guiding Assistant is still "
                                                                                 "running")
    # past MAX_FAILED_GUIDE_MOVES frames: the run's guide output is off, and its refused moves are not failed moves
    # that stop guiding (#213)
    cli.wait_events(mark, "GuidingAssistantProgress", count=MAX_FAILED_GUIDE_MOVES + 3, timeout=90,
                    abort_on=("GuidingAssistantDone", "GuidingStopped"))
    expect(not alerts(cli.events_since(mark), FAILED_MOVES_ALERT), "the failed-moves Alert during the run")
    st = cli.call("guiding_assistant_stop")
    expect(st.get("state") == "done", f"guiding_assistant_stop returned {st}")
    done = cli.wait_events(mark, "GuidingAssistantDone", timeout=30)[0]
    expect(done.get("state") == "done" and "recommendations" in done, f"GuidingAssistantDone {strip(done)}")
    recs = st["recommendations"]
    # Restoring multi-star keeps guiding on the star and lock position of the run (#187): until then
    # GuiderMultiStar::SetMultiStarMode stopped guiding, auto-selected a star (moving the lock to wherever the star
    # had drifted with guide output off) and started guiding again, with no StarSelected, LockPositionSet or settle.
    # The secondary stars are found again where they are once the primary star is back on the lock
    lane.debug.mark()
    after_done = cli.events_since(mark).index(done) + mark + 1
    cli.wait_events(after_done, "GuideStep", count=3, timeout=60, abort_on=GUIDE_FAILURES)
    seq = [n for n in names_of(cli.events_since(mark), skip=("LoopingExposures", "GuideStep", "Settling",
                                                               "GuidingAssistantProgress", "ConfigurationChange"))]
    want = ["GuideParamChange", "GuideParamChange", "GuideParamChange", "GuideParamChange", "GuidingAssistantDone"]
    expect(seq == want, f"events of the run and its stop: {seq}, expected {want} (#187)")
    params = [(e.get("Name"), e.get("Value")) for e in cli.events_since(mark) if e["Event"] == "GuideParamChange"]
    expect(params == [("MultiStar", "false"), ("MountGuidingEnabled", False), ("MountGuidingEnabled", True),
                      ("MultiStar", "true")], f"GuideParamChange events {params}")
    lock_after = cli.call("get_lock_position")
    expect(lock_after == lock_before, f"lock position {lock_before} before the run, {lock_after} after it (#187)")
    lane.debug.wait(r"MultiStar: updating star positions after lock position change", 90, daemon=lane.daemon)
    after = {"output": cli.call("get_guide_output_enabled"), "vardelay": cli.call("get_variable_delay_settings"),
             "multistar": setup(cli)["multistar_enabled"], "subframes": cli.call("get_use_subframes")}
    expect(after == before, f"after the run {after}, before {before}")
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the run")
    out.append(f"while guiding: {st['samples']} samples, off during the run {during}, restored {after}; the stop: "
               f"{seq} (guiding went on, lock {lock_after} kept, secondary stars found again)")

    # apply: all or nothing, then min-move
    code, msg = call_error(cli, "guiding_assistant_apply", {"which": ["min_move_ra", "bogus"]})
    expect(code == 1 and msg.startswith("unknown recommendation 'bogus'"), f"apply bogus: {code} {msg!r}")
    code, msg = call_error(cli, "guiding_assistant_apply", {"which": ["dec_backlash"]})
    expect(code == 1, f"apply dec_backlash with no backlash measured: {code} {msg!r}")
    mm_before = min_moves(cli)
    # The response must be valid JSON, read on a connection of its own so a bad line cannot stop e2e.Client's
    # reader: until #184 the applied names came back unquoted ([min_move_ra,min_move_dec]) and no JSON client could
    # read the answer
    raw = raw_call(lane.args.rpc_port, "guiding_assistant_apply", {"which": ["min_move_dec", "min_move_ra"]})
    try:
        parsed = json.loads(raw)
    except ValueError:
        raise Failure(f"guiding_assistant_apply responded with invalid JSON: {raw!r} (#184)")
    expect(parsed.get("result") == {"applied": ["min_move_ra", "min_move_dec"]},
           f"guiding_assistant_apply responded {raw!r}, expected applied [min_move_ra, min_move_dec]")
    mm_after = min_moves(cli)
    expect(abs(mm_after[0] - recs["min_move_ra_px"]) < 0.006 and abs(mm_after[1] - recs["min_move_dec_px"]) < 0.006,
           f"MinMoves {mm_after} after apply, recommended {recs['min_move_ra_px']} / {recs['min_move_dec_px']}")
    out.append(f"apply: unknown name and dec_backlash refused ({msg!r}); min_move applied (response {raw!r}): "
               f"{mm_before} -> {mm_after}")

    # from looping on the calibration: the run starts guiding, and goes back to looping at the end
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    e2e.loop_and_find_star(cli)
    mark = cli.mark()
    st = cli.call("guiding_assistant_start", {"duration_s": GA_DURATION_S, "measure_backlash": False})
    cli.wait_events(mark, "GuidingAssistantProgress", count=4, timeout=90, abort_on=("GuidingAssistantDone",))
    evs = cli.events_since(mark)
    expect(not [e for e in evs if e["Event"] == "StartCalibration"], "a GA run from looping calibrated")
    state_during = cli.call("get_app_state")
    cli.call("guiding_assistant_stop")
    ga_done = cli.wait_events(mark, "GuidingAssistantDone", timeout=30)[0]
    after_done = cli.events_since(mark).index(ga_done) + mark + 1
    # back to looping, on a star selected again (multi-star restored): app state Selected, frames still coming
    cli.wait_events(after_done, "LoopingExposures", count=2, timeout=60, abort_on=("LoopingExposuresStopped",))
    state_after = cli.call("get_app_state")
    expect(state_during == "Guiding" and state_after == "Selected",
           f"app state {state_during} during a run from looping, {state_after} after it")
    expect(cli.call("get_guide_output_enabled") is True, "guide output still off after a run from looping")
    seq = [n for n in names_of(cli.events_since(mark)) if n in ("StartGuiding", "GuidingStopped", "SettleBegin",
                                                                  "GuidingAssistantDone", "LoopingExposuresStopped")]
    expect(seq == ["StartGuiding", "GuidingStopped", "GuidingAssistantDone"], f"events of a run from looping: {seq}")
    out.append(f"from looping: {state_during} during the run (no calibration, no settle), {state_after} and "
               f"looping after it ({seq})")
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    cli.call("set_variable_delay_settings", {"Enabled": False, "ShortDelaySeconds": 1, "LongDelaySeconds": 2})
    return "; ".join(out)


# the guide algorithms Ara can pick per axis on a mount (Mount::AvailableAlgorithms), cycled by the mutation scenario
RA_ALGOS = ("Hysteresis", "Lowpass2", "Predictive PEC", "ZFilter", "Resist Switch", "Lowpass")
DEC_ALGOS = ("Resist Switch", "Lowpass2", "Hysteresis", "ZFilter", "Lowpass")
# the mutation scenario's first phase: rounds back to back for this long, so that many guide steps run during them
MUTATION_S = 20
# the longest gap between two GuideSteps while the mutations run: 0.5 s exposures, under ASan beside three daemons
MAX_GUIDESTEP_GAP_S = 15
MUTATION_ENDED = GUIDE_FAILURES + ("StarLost",)


def scenario_ga_lost_star(lane):
    """#344: a long GA run that loses the star for over a minute ends, and the daemon answers. The min-move search ran
    for ever in the main event loop, so no RPC was answered again until the daemon was killed. #354: what the star
    does during the run, here a move of the field and back, is not in get_guide_history's peaks after it."""
    def peak():
        stats = cli.call("get_guide_history", {"max_points": 1})["stats"]
        return max(stats["ra_peak"], stats["dec_peak"])

    cli = lane.cli
    guide_if_stopped(cli)
    mark = cli.mark()
    cli.call("guiding_assistant_start", {"duration_s": GA_LONG_DURATION_S, "measure_backlash": False})
    cli.wait_events(mark, "GuidingAssistantProgress", timeout=60, abort_on=("GuidingAssistantDone",))
    lane.fake.request("PUT", "/fake/shift", {"dx": 4, "dy": 4})
    time.sleep(GA_CLOUD_AFTER_S)
    lane.fake.request("PUT", "/fake/shift", {"dx": -4, "dy": -4})
    try:
        lane.fake.clouds(100000, e2e.CLOUD_DIM)
        time.sleep(GA_CLOUD_S)
    finally:
        lane.fake.clouds(0, e2e.CLOUD_DIM)
    lost = len(cli.events_since(mark, ("StarLost",)))
    expect(lost > 0, "no StarLost while clouded")
    st = cli.call("guiding_assistant_get_status")
    expect(st.get("state") == "measuring", f"the run did not outlast the cloud: {st}")
    peak_in_run = peak()
    expect(peak_in_run > 3, f"the 4 px move is not in the history's peaks during the run: {peak_in_run}")
    done = cli.wait_events(mark, "GuidingAssistantDone", timeout=GA_LONG_DURATION_S, abort_on=("GuidingStopped",))[0]
    st = cli.call("guiding_assistant_get_status", timeout=10)
    expect(done.get("state") == "done" and st.get("state") == "done", f"GuidingAssistantDone {strip(done)}, status {st}")
    peak_after = peak()
    expect(peak_after < 1.5, f"the history's peak is still {peak_after} px after the run")
    recs = st["recommendations"]
    expect(recs["min_move_dec_px"] > 0 and recs["min_move_ra_px"] > 0, f"recommendations {recs}")
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the run")
    return (f"{lost} StarLost in {GA_CLOUD_S} s, then {st['state']} with {st['samples']} samples over "
            f"{st['elapsed_s']:.0f} s, min-move {recs['min_move_ra_px']} / {recs['min_move_dec_px']} px, "
            f"history peak {peak_in_run} px in the run, {peak_after} after")


def telescope_requests(fake, clear=False):
    return fake.request("GET", "/fake/requests" + ("?clear=1" if clear else ""))["telescope"]


def guide_on_kept_calibration(cli):
    """From Stopped: loop, find_star, guide with no recalibration, to a settled guider."""
    e2e.loop_and_find_star(cli)
    start = cli.mark()
    expect(cli.call("guide", {"settle": e2e.SETTLE, "recalibrate": False}) == 0, "guide did not return 0")
    done = cli.wait_events(start, "SettleDone", timeout=e2e.SETTLE["timeout"] + 60, abort_on=GUIDE_FAILURES)[0]
    expect(done.get("Status") == 0, f"SettleDone {strip(done)}")


def guide_if_stopped(cli):
    """The Guiding Assistant start/stop scenario ends stopped: guide again, on its calibration."""
    if cli.call("get_app_state") != "Guiding":
        cli.call("stop_capture")
        cli.wait_state("Stopped", 30)
        guide_on_kept_calibration(cli)


def scenario_telescope_latency(lane):
    """#142 T2g: every telescope request answered 150 ms late while guiding (started on the kept calibration if the
    scenario before it left capture stopped). Guiding converges after a 3 px move of the
    field as it does with none, each pulse costs PULSE_REQUESTS (4 requests, counted by the fake per endpoint, so an
    extra poll shows up), the steps without a pulse none, and each GuideStep's MoveTime is its pulses (at least the
    latency each, the PUT's) plus 3 x the latency per pulsed axis (the slewing and the two ispulseguiding checks),
    at most 4 x plus a margin."""
    cli, fake = lane.cli, lane.fake
    guide_if_stopped(cli)
    lat = TELESCOPE_LATENCY_MS
    fake.request("PUT", "/fake/stall", {"device": "telescope", "ms": lat})
    try:
        # paused, with the move in flight done, the counts start with no pulse half-sent
        cli.call("set_paused", {"paused": True})
        time.sleep(3)
        telescope_requests(fake, clear=True)
        fake.request("GET", "/fake/pulses?clear=1")
        mark = cli.mark()
        cli.call("set_paused", {"paused": False})
        fake.request("PUT", "/fake/shift", {"dx": 3, "dy": 3})
        steps = cli.wait_events(mark, "GuideStep", count=LATENCY_STEPS, timeout=120, abort_on=GUIDE_FAILURES)
        steps = steps[:LATENCY_STEPS]
        cli.call("set_paused", {"paused": True})
        time.sleep(3)
        req = telescope_requests(fake, clear=True)
        pulses = fake.request("GET", "/fake/pulses?clear=1")["pulses"]
    finally:
        fake.request("PUT", "/fake/stall", {"device": "telescope", "ms": 0})
        cli.call("set_paused", {"paused": False})
    n = len(pulses)
    expect(n >= 2, f"{n} pulses for a 3 px move of the field")
    want = {k: v * n for k, v in PULSE_REQUESTS.items()}
    got = {k: req.get(k, 0) for k in PULSE_REQUESTS}
    expect(got == want, f"telescope requests for {n} pulses: {req}, expected {want} (per pulse {PULSE_REQUESTS})")
    other = set(req) - set(PULSE_REQUESTS)
    expect(other <= IMAGING_GEAR_SCOPE_READS, f"telescope requests besides the pulses': {other} (all: {req})")
    dist = [math.hypot(e.get("dx", 0), e.get("dy", 0)) for e in steps]
    expect(dist[0] > 2 and max(dist[-3:]) < CONVERGED_PX,
           f"the distances of the {LATENCY_STEPS} GuideSteps after the 3 px move: {[round(d, 2) for d in dist]}")
    moves = []
    for e in steps:
        durs = [d for d in (e.get("RADuration"), e.get("DECDuration")) if d]
        mt = e.get("MoveTime")
        if not durs:
            # no request went out: one would take the latency. Not exactly 0, a busy runner reads 1 ms
            expect((mt or 0) < lat, f"MoveTime {mt} for a GuideStep with no pulse: {strip(e)}")
            continue
        base = sum(max(d, lat) for d in durs)
        lo, hi = base + 3 * lat * len(durs) - 60, base + 4 * lat * len(durs) + 400
        expect(mt is not None and lo <= mt <= hi,
               f"MoveTime {mt} ms for pulses {durs} at {lat} ms latency, expected {lo}..{hi}: {strip(e)}")
        moves.append(f"{'+'.join(map(str, durs))} -> {mt}")
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the latency")
    return (f"{n} pulses, {sum(want.values())} pulse requests ({PULSE_REQUESTS} each), others {sorted(other)}; "
            f"distances {[round(d, 2) for d in dist]}; MoveTime (pulses -> ms) {moves}")


def failed_puts(lane):
    """The PulseGuide PUTs that failed since the debug log's mark, as dicts: how ("timeout" or "aborted"), the PUT's
    direction (0-3), the time from the PUT's line to its failure's line on the same thread (s), and that thread's
    lines after the failure up to the end of the move ("move complete")."""
    def secs(m):
        return int(m.group(1)) * 3600 + int(m.group(2)) * 60 + float(m.group(3))

    lines = lane.debug.text().splitlines()
    sent, out = {}, []
    for i, line in enumerate(lines):
        m = PUT_LINE.match(line)
        if m:
            sent[m.group(4)] = (secs(m), int(m.group(5)))
            continue
        for how, pattern in (("timeout", PUT_TIMEOUT_LINE), ("aborted", PUT_ABORT_LINE)):
            m = pattern.match(line)
            if m and m.group(4) in sent:
                t, direction = sent.pop(m.group(4))
                after = []
                for later in lines[i + 1:]:
                    if f" {m.group(4)} " not in later:
                        continue
                    after.append(later)
                    if "move complete, result=" in later:
                        break
                out.append({"how": how, "direction": direction, "s": round((secs(m) - t) % 86400, 3),
                            "after": after})
    return out


def expect_no_dec_after(put):
    """#294: a failed RA PulseGuide ends its move: no other PulseGuide on the worker before the move completes, and
    MoveOffset's line that says the Dec pulse was not sent."""
    expect(put["direction"] in RA_DIRECTIONS, f"the held PulseGuide was direction {put['direction']}, expected RA "
                                               f"(E or W) so that the frame had a Dec pulse after it")
    more = [line for line in put["after"] if PUT_LINE.match(line)]
    expect(not more, f"PulseGuide sent after the RA PUT failed, in the same move: {more}")
    expect(any(DEC_NOT_SENT_LINE in line for line in put["after"]),
           f"no {DEC_NOT_SENT_LINE!r} after the failed RA PUT: {put['after'][-5:]}")
    expect(put["after"] and "move complete, result=1" in put["after"][-1],
           f"the move of the failed RA PUT did not end failed: {put['after'][-3:]}")


def scenario_stalled_pulse(lane):
    """#142 T2g, #294: one PulseGuide PUT the mount holds for 35 s while guiding. The guider gives it up at the PUT's
    own 15 s timeout, not the client's 30 s nor the 35 s: one failed move (MOVE_ERROR), one Alert, and no Dec pulse
    after the failed RA one in that frame (the frame is 15 s old); guiding goes on, no StarLost, the mount connected.
    The worker waits the 15 s out, so no GuideStep comes meanwhile."""
    cli, fake = lane.cli, lane.fake
    expect(cli.call("get_app_state") == "Guiding", "not guiding")
    lane.debug.mark()
    mark, at = cli.mark(), fake_log_size(lane)
    fake.request("PUT", "/fake/shift", {"dx": 3, "dy": 3})
    fake.request("PUT", "/fake/stall", {"device": "telescope", "ms": STALL_MS, "call": "pulseguide", "count": 1})
    try:
        wait_fake_stall(lane, at, "pulseguide", STALL_MS, 60, device="telescope")
        t_stall = time.time()
        cli.wait_events(mark, "Alert", timeout=PULSE_TIMEOUT_S + 30, abort_on=GUIDE_FAILURES)
        after = cli.mark()
        cli.wait_events(after, "GuideStep", count=3, timeout=60, abort_on=GUIDE_FAILURES)
        evs = settle_events(cli, mark)
    finally:
        fake.request("PUT", "/fake/stall", {"device": "telescope", "ms": 0})
    al = alerts(evs)
    expect([e.get("Msg") for e in al] == [PULSEGUIDE_ALERT_MSG], f"Alerts {[e.get('Msg') for e in al]}, expected one "
                                                                  f"{PULSEGUIDE_ALERT_MSG!r}")
    alert_s = al[0]["_t"] - t_stall
    expect(PULSE_TIMEOUT_S - 1.5 <= alert_s <= PULSE_TIMEOUT_S + 5,
           f"the Alert {alert_s:.1f} s after the stalled PUT reached the fake, expected about {PULSE_TIMEOUT_S} s")
    puts = failed_puts(lane)
    expect(len(puts) == 1 and puts[0]["how"] == "timeout" and PULSE_TIMEOUT_S - 0.5 <= puts[0]["s"] <= PULSE_TIMEOUT_S + 1,
           f"failed PulseGuide PUTs in the debug log: {[(p['how'], p['s']) for p in puts]}, expected one timeout of "
           f"{PULSE_TIMEOUT_S} s")
    expect_no_dec_after(puts[0])
    failed_moves = len(re.findall(FAILED_MOVE_LINE, lane.debug.text()))
    expect(failed_moves == 1, f"{failed_moves} failed moves, expected the stalled one")
    during = [e for e in evs if t_stall < e["_t"] < al[0]["_t"]]
    expect(not [e for e in during if e["Event"] == "GuideStep"], f"GuideSteps during the stall: {names_of(during)}")
    expect(not [e for e in evs if e["Event"] in ("StarLost", "GuidingStopped") or e["Event"].startswith("Equipment")],
           f"events: {names_of(evs)}")
    expect(cli.call("get_app_state") == "Guiding", "not guiding after the stall")
    expect(cli.call("get_connected", {"device": "mount"}) is True, "the mount disconnected")
    state = fake.request("GET", "/fake/state")
    expect(state["stall"]["telescope"] == 0 and state["stall_count"]["telescope"] == 0, f"the fake's stall {state}")
    return (f"the RA PUT timed out after {puts[0]['s']:.3f} s, no Dec pulse after it, one Alert {alert_s:.1f} s after "
            f"the stall began, {failed_moves} failed move, guiding (events {names_of(evs)})")


def scenario_stop_during_stalled_pulse(lane):
    """#142 T2g, #294: stop_capture while a PulseGuide PUT is held for 35 s. stop_capture returns at once, the stop
    gives the PUT up within about a second (its abort check, alpaca_request_limits.h) and guiding stops
    (GuidingStopped, Stopped) within a few seconds, not at the PUT's timeout; no Dec pulse after the given-up RA one,
    no Alert. Then guide (no recalibration) settles again."""
    cli, fake = lane.cli, lane.fake
    expect(cli.call("get_app_state") == "Guiding", "not guiding")
    lane.debug.mark()
    at = fake_log_size(lane)
    fake.request("PUT", "/fake/shift", {"dx": 3, "dy": 3})
    fake.request("PUT", "/fake/stall", {"device": "telescope", "ms": STALL_MS, "call": "pulseguide", "count": 1})
    try:
        wait_fake_stall(lane, at, "pulseguide", STALL_MS, 60, device="telescope", poll_s=0.02)
        t_stall = time.time()
        mark = cli.mark()
        msg = cli.request("stop_capture", timeout=60)
        returned_s = time.time() - t_stall
        cli.wait_state("Stopped", PULSE_TIMEOUT_S + 30)
        stopped_s = time.time() - t_stall
        evs = settle_events(cli, mark, quiet_s=2.0)
    finally:
        fake.request("PUT", "/fake/stall", {"device": "telescope", "ms": 0})
    expect(msg.get("result") == 0 and not msg.get("error"), f"stop_capture {msg}")
    expect(returned_s < 2, f"stop_capture returned {returned_s:.1f} s after the stall began, expected at once")
    expect(stopped_s <= STOPPED_S,
           f"Stopped {stopped_s:.1f} s after the stall began, expected within {STOPPED_S} s (the PUT given up)")
    puts = failed_puts(lane)
    expect(len(puts) == 1 and puts[0]["how"] == "aborted" and puts[0]["s"] <= STOP_ABORT_S,
           f"failed PulseGuide PUTs in the debug log: {[(p['how'], p['s']) for p in puts]}, expected one given up "
           f"within {STOP_ABORT_S} s")
    expect_no_dec_after(puts[0])
    stops = [e for e in evs if e["Event"] == "GuidingStopped"]
    expect(len(stops) == 1 and stops[0]["_t"] - t_stall <= STOPPED_S,
           f"GuidingStopped {[round(e['_t'] - t_stall, 1) for e in stops]} s after the stall began: {names_of(evs)}")
    expect(not alerts(evs), f"Alerts after stop_capture: {[e.get('Msg') for e in alerts(evs)]}")
    expect(cli.call("get_connected", {"device": "mount"}) is True, "the mount disconnected")
    guide_on_kept_calibration(cli)  # guiding again for the scenarios after it
    return (f"stop_capture returned after {returned_s:.2f} s, the RA PUT given up after {puts[0]['s']:.3f} s with no "
            f"Dec pulse after it, Stopped after {stopped_s:.1f} s, no Alert; guide settled again")


def algo_params(cli, axis):
    """{name: value} of the axis's current algorithm, from get_algo_param_names and get_algo_param."""
    names = [n for n in cli.call("get_algo_param_names", {"axis": axis}) if n != "algorithmName"]
    return {n: cli.call("get_algo_param", {"axis": axis, "name": n}) for n in names}


def mutate_axis(cli, axis, algo, i, done):
    """set_algo, then set_algo_param on each of the new algorithm's parameters (minMove and the GP's periodLength to
    new values, the others to the value they read back, which still runs the setter)."""
    expect(cli.call("set_algo", {"axis": axis, "name": algo}) == 0, f"set_algo {axis} {algo} failed")
    for name, value in algo_params(cli, axis).items():
        if name == "minMove":
            value = 0.15 + 0.05 * (i % 2)
        elif name == "periodLength":
            value = 400.0 + 80.0 * (i % 2)
        expect(cli.call("set_algo_param", {"axis": axis, "name": name, "value": value}) == 0,
               f"set_algo_param {axis} {algo} {name} {value} failed")
        done.add(f"{algo}.{name}")


ALGO_CHANGE_NAMES = {"ra": "X guide algorithm", "dec": "Y guide algorithm"}


def check_algo_change_logged(lane, mark, axis, label):
    """#323: after set_algo, set_algo_param or a GA apply while guiding, the axis's algorithm as the guiding header
    prints it, in a GuideParamChange event and in the guide log, so a log replay can follow the change. The last one
    since mark names the algorithm get_algo reads and the minMove get_algo_param reads."""
    cli, name = lane.cli, ALGO_CHANGE_NAMES[axis]
    vals = [e.get("Value") for e in cli.events_since(mark, ("GuideParamChange",)) if e.get("Name") == name]
    expect(vals, f"{label}: no GuideParamChange {name!r}")
    algo = cli.call("get_algo", {"axis": axis})
    min_move = cli.call("get_algo_param", {"axis": axis, "name": "minMove"})
    last = vals[-1]
    expect(isinstance(last, str) and last.startswith(algo + ", ") and f"Minimum move = {min_move:.3f}" in last,
           f"{label}: the last {name!r} is {last!r}, get_algo {algo!r}, minMove {min_move}")
    logs = sorted(glob.glob(os.path.join(lane.daemon.home, "PHD2", "PHD2_GuideLog_*.txt")), key=os.path.getmtime)
    expect(logs, f"{label}: no guide log in {os.path.join(lane.daemon.home, 'PHD2')}")
    with open(logs[-1], encoding="utf-8", errors="replace") as f:
        lines = [ln.rstrip("\r\n") for ln in f]
    want = f"INFO: Guiding parameter change, {name} = {last}"
    expect(want in lines, f"{label}: {want!r} not in the guide log {os.path.basename(logs[-1])}")
    return len(vals)


def mutate_blc(cli, i):
    pulse = 200 + 20 * (i % 3)
    expect(cli.call("set_backlash_comp", {"Enabled": i % 2 == 0, "PulseWidth": pulse, "Floor": pulse // 2,
                                          "Ceiling": pulse * 2}) == 0, "set_backlash_comp failed")


def check_continuous(cli, mark, label):
    """The GuideSteps since mark: consecutive frames, no gap over MAX_GUIDESTEP_GAP_S, nothing that ends guiding."""
    evs = cli.events_since(mark)
    bad = [e for e in evs if e["Event"] in MUTATION_ENDED]
    expect(not bad, f"{label}: {[strip(e) for e in bad[:3]]}")
    steps = [e for e in evs if e["Event"] == "GuideStep"]
    expect(len(steps) >= 2, f"{label}: {len(steps)} GuideSteps")
    frames = [e.get("Frame") for e in steps]
    skips = [(a, b) for a, b in zip(frames, frames[1:]) if b != a + 1]
    expect(not skips, f"{label}: GuideStep frames not consecutive at {skips[:5]}")
    gap = max(b["_t"] - a["_t"] for a, b in zip(steps, steps[1:]))
    expect(gap <= MAX_GUIDESTEP_GAP_S, f"{label}: a {gap:.1f} s gap between two GuideSteps")
    return len(steps), gap


def scenario_mutation_while_guiding(lane):
    """#142 T2b: what Ara changes while guiding, as fast as it can be sent, against the worker thread's guide
    computation (Mount::MoveOffset): set_algo (each RA and Dec algorithm in turn, Predictive PEC among them),
    set_algo_param on every parameter of each (the GP's periodLength included), set_backlash_comp, and a Guiding
    Assistant run with guiding_assistant_apply of the Dec algorithm (Lowpass2) and its min-move. Guiding goes on
    with consecutive GuideSteps, no StarLost and no sanitizer report (the lane's ASan/UBSan build: a swap freeing
    the algorithm a move is using is a heap-use-after-free). Everything is set back after."""
    cli = lane.cli
    if cli.call("get_app_state") != "Guiding":
        lane.known_start(True)  # the Guiding Assistant scenario before it ends stopped
    expect(cli.call("get_app_state") == "Guiding", "not guiding")
    before = {axis: (cli.call("get_algo", {"axis": axis}), algo_params(cli, axis)) for axis in ("ra", "dec")}
    blc_before = cli.call("get_backlash_comp")
    out, done = [], set()
    mark = cli.mark()
    try:
        # set_algo, set_algo_param and set_backlash_comp while guiding
        t0, i = time.time(), 0
        while time.time() - t0 < MUTATION_S or i < len(RA_ALGOS):
            mutate_axis(cli, "ra", RA_ALGOS[i % len(RA_ALGOS)], i, done)
            mutate_axis(cli, "dec", DEC_ALGOS[i % len(DEC_ALGOS)], i, done)
            mutate_blc(cli, i)
            expect(cli.call("get_app_state") == "Guiding", f"not guiding after mutation round {i + 1}")
            lane.daemon.check_alive()
            i += 1
        rounds = i
        expect("Predictive PEC.periodLength" in done, f"the GP's periodLength was not set: {sorted(done)}")
        cli.wait_events(cli.mark(), "GuideStep", count=3, timeout=60, abort_on=MUTATION_ENDED)
        n, gap = check_continuous(cli, mark, "set_algo/set_algo_param/set_backlash_comp while guiding")
        logged = {axis: check_algo_change_logged(lane, mark, axis, "set_algo/set_algo_param while guiding")
                  for axis in ("ra", "dec")}
        out.append(f"{rounds} rounds of set_algo, set_algo_param ({len(done)} algorithm parameters) and "
                   f"set_backlash_comp in {time.time() - t0:.0f} s: {n} consecutive GuideSteps, longest gap "
                   f"{gap:.1f} s; {logged['ra']} RA and {logged['dec']} Dec algorithm changes logged")

        # a Guiding Assistant run, the RA algorithm and the BLC changing during it; then apply the Dec algorithm.
        # The Dec algorithm stays Resist Switch for the run: the Lowpass2 recommendation is for a Resist Switch
        # Dec on a mount with high-res encoders (the lane's profile)
        expect(cli.call("set_algo", {"axis": "dec", "name": "Resist Switch"}) == 0, "set_algo dec failed")
        ga_mark = cli.mark()
        st = cli.call("guiding_assistant_start", {"duration_s": GA_DURATION_S, "measure_backlash": False})
        expect(st.get("state") == "measuring", f"guiding_assistant_start returned {st}")
        i, t1 = 0, time.time()
        while len(cli.events_since(ga_mark, ("GuidingAssistantProgress",))) < 8:
            mutate_axis(cli, "ra", RA_ALGOS[i % len(RA_ALGOS)], i, done)
            mutate_blc(cli, i)
            expect(not cli.events_since(ga_mark, ("GuidingAssistantDone",) + MUTATION_ENDED),
                   f"the run ended: {names_of(cli.events_since(ga_mark))}")
            expect(time.time() - t1 < 300, "8 GuidingAssistantProgress events took over 300 s")
            lane.daemon.check_alive()
            i += 1
        st = cli.call("guiding_assistant_stop")
        expect(st.get("state") == "done", f"guiding_assistant_stop returned {st}")
        cli.wait_events(ga_mark, "GuidingAssistantDone", timeout=30)
        apply_mark = cli.mark()
        got = cli.call("guiding_assistant_apply", {"which": ["dec_algorithm", "min_move_dec"]})
        expect(got == {"applied": ["dec_algorithm", "min_move_dec"]}, f"guiding_assistant_apply returned {got}")
        dec = cli.call("get_algo", {"axis": "dec"})
        expect(dec == "Lowpass2", f"Dec algorithm {dec!r} after applying dec_algorithm")
        check_algo_change_logged(lane, apply_mark, "dec", "guiding_assistant_apply dec_algorithm, min_move_dec")
        # and set_algo_param on the algorithm the apply created, then RA swaps, guiding on
        for j in range(4):
            mutate_axis(cli, "ra", RA_ALGOS[(i + j) % len(RA_ALGOS)], j, done)
            for name, value in (("aggressiveness", 70.0 + 10 * (j % 2)), ("minMove", 0.15 + 0.05 * (j % 2))):
                expect(cli.call("set_algo_param", {"axis": "dec", "name": name, "value": value}) == 0,
                       f"set_algo_param dec Lowpass2 {name} failed")
        cli.wait_events(cli.mark(), "GuideStep", count=3, timeout=60, abort_on=MUTATION_ENDED)
        n, gap = check_continuous(cli, mark, "the whole scenario")
        expect(cli.call("get_app_state") == "Guiding", "not guiding at the end")
        reports = lane.daemon.sanitizer_reports()
        expect(not reports, f"sanitizer reports: {reports[:5]}")
        out.append(f"a GA run with {i} RA set_algo rounds during it, then dec_algorithm and min_move_dec applied "
                   f"(Dec {dec}); {n} consecutive GuideSteps over the scenario, longest gap {gap:.1f} s, guiding, "
                   f"no sanitizer report")
    finally:
        if cli.call("guiding_assistant_get_status").get("state") in ("measuring", "measuring_backlash"):
            cli.call("guiding_assistant_stop")
        for axis, (algo, params) in before.items():
            cli.call("set_algo", {"axis": axis, "name": algo})
            for name, value in params.items():
                cli.call("set_algo_param", {"axis": axis, "name": name, "value": value})
        # what get_backlash_comp read goes back whole, on the lane's new profile too (#280)
        cli.call("set_backlash_comp", blc_before)
    expect(cli.call("get_backlash_comp") == blc_before, f"backlash comp not set back: was {blc_before}")
    for axis, (algo, params) in before.items():
        now = (cli.call("get_algo", {"axis": axis}), algo_params(cli, axis))
        expect(now[0] == algo and now[1].keys() == params.keys() and
               all(abs(now[1][k] - v) <= 1e-6 * max(1.0, abs(v)) for k, v in params.items()),
               f"{axis} not set back: {now}, was {(algo, params)}")
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    return "; ".join(out) + "; set back, stopped"


def scenario_reconnect_throttle(lane):
    """A 4th camera reconnect within 60 s: EquipmentReconnectFailed, then the #104 retry reconnects the camera."""
    cli, fake = lane.cli, lane.fake
    lane.wait_reconnect_window()
    start = cli.mark()
    cli.call("loop")
    cli.wait_events(start, "LoopingExposures", count=2, timeout=60, abort_on=("LoopingExposuresStopped",))
    t0 = time.time()
    for i in range(RECONNECT_MAX):
        mark = cli.mark()
        fake.inject("imagearray", 1031, 1, f"e2e throttle {i + 1}")
        rec = cli.wait_events(mark, "EquipmentReconnected", timeout=60, abort_on=("EquipmentReconnectFailed",))
        after = cli.events_since(mark).index(rec[0]) + mark + 1
        cli.wait_events(after, "LoopingExposures", count=1, timeout=60, abort_on=("LoopingExposuresStopped",))
    burst = time.time() - t0
    expect(burst < RECONNECT_WINDOW_S - 10, f"the {RECONNECT_MAX} reconnects took {burst:.0f} s")
    mark = cli.mark()
    fake.inject("imagearray", 1031, 1, "e2e throttle 4")
    failed = cli.wait_events(mark, "EquipmentReconnectFailed", timeout=60)[0]
    t_failed = time.time()
    want = f"auto-reconnect throttle exhausted ({RECONNECT_MAX} attempts in {RECONNECT_WINDOW_S} s)"
    expect(failed.get("device_type") == "camera" and failed.get("attempts") == RECONNECT_MAX and
           failed.get("reason") == want, f"EquipmentReconnectFailed {strip(failed)}")
    cli.wait_events(mark, "LoopingExposuresStopped", timeout=30)
    evs = settle_events(cli, mark)
    names = names_of(evs)
    expect(cli.call("get_app_state") == "Stopped", f"app state {cli.call('get_app_state')} after the throttle")
    expect(cli.call("get_connected", {"device": "camera"}) is False, "the camera reads connected after the throttle")
    seq = [n for n in names if n.startswith("Equipment") or n == "LoopingExposuresStopped"]
    want_seq = ["EquipmentDisconnected", "EquipmentReconnectFailed", "LoopingExposuresStopped"]  # one (#186)
    expect(seq == want_seq, f"events of the 4th reconnect: {seq}, expected {want_seq}")
    # the #104 retry takes over
    rec = cli.wait_events(mark, "EquipmentReconnected", timeout=RETRY_FIRST_S + 45)[0]
    t_rec = time.time()
    expect(rec.get("device_type") == "camera", f"EquipmentReconnected {strip(rec)}")
    expect(cli.call("get_connected") is True, "not connected after the retry")
    expect(cli.call("get_app_state") == "Stopped", "the retry restarted capture")
    expect(RETRY_FIRST_S - 3 <= t_rec - t_failed <= RETRY_FIRST_S + 30,
           f"the retry reconnected {t_rec - t_failed:.0f} s after EquipmentReconnectFailed")
    return (f"{RECONNECT_MAX} reconnects in {burst:.0f} s, the 4th: {seq}, {strip(failed)}; Stopped, camera "
            f"disconnected; the #104 retry reconnected it {t_rec - t_failed:.0f} s later, capture not restarted")


def scenario_camera_stale_connected(lane):
    """A camera the server reads as connected while every capture fails 1031 is not reported back: the reconnect
    waits for a frame, the failed one sends EquipmentReconnectFailed, and the #104 retry reconnects it once it is
    back (RC51 2026-11-22: AlpacaBridge read an ASI120 unbound from USB as connected)."""
    cli, fake = lane.cli, lane.fake
    lane.wait_reconnect_window()
    start = cli.mark()
    cli.call("loop")
    cli.wait_events(start, "LoopingExposures", count=2, timeout=60, abort_on=("LoopingExposuresStopped",))
    mark = cli.mark()
    fake.request("PUT", "/fake/unplug", {"unplugged": "true", "stale_connected": "true"})
    try:
        failed = cli.wait_events(mark, "EquipmentReconnectFailed", timeout=60, abort_on=("EquipmentReconnected",))[0]
        t_failed = time.time()
        cli.wait_events(mark, "LoopingExposuresStopped", timeout=30)
        evs = settle_events(cli, mark)
        seq = [n for n in names_of(evs) if n.startswith("Equipment") or n == "LoopingExposuresStopped"]
        want_seq = ["EquipmentDisconnected", "EquipmentDisconnected", "EquipmentReconnectFailed",
                    "LoopingExposuresStopped"]
        expect(seq == want_seq, f"events of a camera read as connected while removed: {seq}, expected {want_seq}")
        disc = [e for e in evs if e["Event"] == "EquipmentDisconnected"]
        expect(all(e.get("device_type") == "camera" and e.get("reconnecting") is True for e in disc),
               f"EquipmentDisconnected {[strip(e) for e in disc]}")
        want = "the camera failed its first frame after reconnecting"
        expect(failed.get("device_type") == "camera" and failed.get("reason") == want,
               f"EquipmentReconnectFailed {strip(failed)}")
        expect(cli.call("get_app_state") == "Stopped", f"app state {cli.call('get_app_state')}")
        expect(cli.call("get_connected", {"device": "camera"}) is False, "the camera reads connected while removed")
        time.sleep(3)
        late = [n for n in names_of(cli.events_since(mark)) if n == "EquipmentReconnected"]
        expect(not late, "EquipmentReconnected while the camera was still removed")
    finally:
        fake.request("PUT", "/fake/unplug", {"unplugged": "false"})
    # the #104 retry takes over
    rec = cli.wait_events(mark, "EquipmentReconnected", timeout=RETRY_FIRST_S + 45)[0]
    t_rec = time.time()
    expect(rec.get("device_type") == "camera", f"EquipmentReconnected {strip(rec)}")
    expect(cli.call("get_connected") is True, "not connected after the retry")
    expect(cli.call("get_app_state") == "Stopped", "the retry restarted capture")
    return (f"{seq}, {strip(failed)}; Stopped, camera disconnected; the #104 retry reconnected it "
            f"{t_rec - t_failed:.0f} s later")


def single_frame(cli, exposure=300):
    """One capture_single_frame to its SingleFrameComplete; the Equipment and end-of-capture events it gave."""
    mark = cli.mark()
    expect(cli.call("capture_single_frame", {"exposure": exposure}) == 0, "capture_single_frame did not return 0")
    cli.wait_events(mark, "SingleFrameComplete", timeout=60)
    return capture_events(settle_events(cli, mark))


def capture_events(evs):
    return [e["Event"] + (f"({e.get('Success')})" if e["Event"] == "SingleFrameComplete" else "") for e in evs
            if e["Event"].startswith("Equipment") or
            e["Event"] in ("SingleFrameComplete", "LoopingExposuresStopped", "GuidingStopped")]


def reconnect_failures(cli, mark):
    """The EquipmentReconnectFailed events since mark, each checked for its reason: the frame's own failure."""
    failed = cli.events_since(mark, ("EquipmentReconnectFailed",))
    want = "the camera failed its first frame after reconnecting: camera error: "
    expect(all(e.get("device_type") == "camera" and e.get("reason", "").startswith(want) and
               "see debug log" not in e["reason"] for e in failed), f"{[strip(e) for e in failed]}")
    return failed


def camera_connected(cli):
    return cli.call("get_connected", {"device": "camera"})


STOPPED = "LoopingExposuresStopped"
GOOD_FRAME = ["SingleFrameComplete(True)", STOPPED]


def scenario_reconnect_ends_with_capture(lane):
    """#340: a camera reconnect whose first frame fails and ends the capture (a single exposure, or a loop with a stop
    pending) is EquipmentReconnectFailed, not EquipmentReconnected; the camera stays connected, so the next frame is
    taken at once, also in a PA session, and that good frame sends the EquipmentReconnected.
    A stop that only cuts the frame short still confirms the reconnect (#243). One camera reconnect in each part, the
    most the 60 s throttle allows."""
    cli, fake = lane.cli, lane.fake
    lane.wait_reconnect_window()

    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)

    # 1. single exposures in a PA session, as Ara takes them: the 3rd 1280 in a row reconnects, the 4th is the frame
    # after it
    expect(isinstance(cli.call("set_pa_session", {"active": True, "timeout_s": 600}), (dict, int)), "set_pa_session")
    try:
        mark = cli.mark()
        fake.inject("imageready", 1280, 4, "e2e acquisition failed")
        for i in range(2):
            got = single_frame(cli)
            expect(got == ["SingleFrameComplete(False)", STOPPED], f"failed frame {i + 1}: {got}")
        got = single_frame(cli)
        want = ["EquipmentDisconnected", "EquipmentReconnectFailed", "SingleFrameComplete(False)", STOPPED]
        expect(got == want, f"a single exposure whose frame after the reconnect failed: {got}, expected {want}")
        expect(len(reconnect_failures(cli, mark)) == 1, "not one EquipmentReconnectFailed")
        expect(camera_connected(cli) is True, "the camera was disconnected")
        got = single_frame(cli)
        expect(got == ["EquipmentReconnected"] + GOOD_FRAME, f"the next good frame: {got}")
        got = single_frame(cli)
        expect(got == GOOD_FRAME, f"the frame after it: {got}")
    finally:
        cli.call("set_pa_session", {"active": False})

    fake.request("PUT", "/fake/exposures", {"timed": "true"})
    exposure = cli.call("get_exposure")
    try:
        # 2. a loop: the frame after the reconnect fails while stop_capture is pending
        cli.call("set_exposure", {"exposure": 4000})
        fake.inject("imageready", 1280, 3, "e2e acquisition failed")
        for i in range(2):
            mark = cli.mark()
            cli.call("loop")
            cli.wait_events(mark, STOPPED, timeout=30)
        mark = cli.mark()
        cli.call("loop")
        cli.wait_events(mark, "EquipmentDisconnected", timeout=30)
        at = fake_log_size(lane)
        fake.request("PUT", "/fake/stall", {"device": "camera", "ms": 2000, "call": "imageready", "count": 1})
        fake.inject("imageready", 1280, 1, "e2e acquisition failed")
        wait_fake_stall(lane, at, "imageready", 2000, 30)
        cli.call("stop_capture")
        cli.wait_events(mark, STOPPED, timeout=30)
        got = capture_events(settle_events(cli, mark))
        want = ["EquipmentDisconnected", "EquipmentReconnectFailed", STOPPED]
        expect(got == want, f"a loop stopped while its frame after the reconnect failed: {got}, expected {want}")
        expect(len(reconnect_failures(cli, mark)) == 1, "not one EquipmentReconnectFailed")
        expect(camera_connected(cli) is True, "the camera was disconnected")
        got = single_frame(cli)
        expect(got == ["EquipmentReconnected"] + GOOD_FRAME, f"the next good frame: {got}")

        # 3. the frame after the reconnect is cut short by stop_capture: that confirms the reconnect
        fake.inject("imageready", 1280, 3, "e2e acquisition failed")
        for i in range(2):
            single_frame(cli)
        mark = cli.mark()
        cli.call("capture_single_frame", {"exposure": 4000})
        cli.wait_events(mark, "EquipmentDisconnected", timeout=30)
        time.sleep(1.5)
        cli.call("stop_capture")
        cli.wait_events(mark, STOPPED, timeout=30)
        got = capture_events(settle_events(cli, mark))
        want = ["EquipmentDisconnected", "EquipmentReconnected", "SingleFrameComplete(False)", STOPPED]
        expect(got == want, f"a frame cut short by stop_capture: {got}, expected {want}")
        expect(camera_connected(cli) is True, "the camera was disconnected")
    finally:
        fake.request("PUT", "/fake/exposures", {"timed": "false"})
        cli.call("set_exposure", {"exposure": exposure})
    return ("a single exposure in a PA session and a stopped loop: EquipmentReconnectFailed, the camera connected, "
            "EquipmentReconnected with the next good frame; a frame cut short by a stop: EquipmentReconnected")


def scenario_reconnect_owed_once(lane):
    """#340: guiding drops the failed frame after a camera reconnect (#136) and is then stopped during the next one:
    EquipmentReconnectFailed, as no frame came. The EquipmentReconnected that is owed then comes once, from the #104
    retry when the camera was disconnected and did not connect again at once, and not a second time with a frame."""
    cli, fake = lane.cli, lane.fake
    lane.wait_reconnect_window()
    guide_if_stopped(cli)  # the scenario before it ends stopped
    exposure = cli.call("get_exposure")
    fake.request("PUT", "/fake/exposures", {"timed": "true"})
    try:
        cli.call("set_exposure", {"exposure": 2500})
        cli.wait_events(cli.mark(), "GuideStep", count=2, timeout=60)
        mark = cli.mark()
        fake.inject("imageready", 1280, 4, "e2e acquisition failed")
        cli.wait_events(mark, "EquipmentDisconnected", timeout=60)
        cli.wait_events(mark, "StarLost", count=3, timeout=60)  # the third is the frame after the reconnect
        time.sleep(1)
        cli.call("stop_capture")
        cli.wait_events(mark, STOPPED, timeout=30)
        got = capture_events(settle_events(cli, mark))
        want = ["EquipmentDisconnected", "EquipmentReconnectFailed", "GuidingStopped", STOPPED]
        expect(got == want, f"guiding stopped after its frame after the reconnect failed: {got}, expected {want}")
        expect(len(reconnect_failures(cli, mark)) == 1, "not one EquipmentReconnectFailed")
        expect(camera_connected(cli) is True, "the camera was disconnected")
    finally:
        fake.request("PUT", "/fake/exposures", {"timed": "false"})
        cli.call("set_exposure", {"exposure": exposure})

    mark = cli.mark()
    cli.call("set_connected", {"connected": False, "device": "camera"}, timeout=60)
    fake.request("PUT", "/fake/unplug", {"unplugged": "true"})
    try:
        got = cli.request("set_connected", {"connected": True, "device": "camera"}, timeout=60)
        expect(got.get("error"), f"set_connected with the camera unplugged: {got}")
    finally:
        fake.request("PUT", "/fake/unplug", {"unplugged": "false"})
    cli.wait_events(mark, "EquipmentReconnected", timeout=RETRY_FIRST_S + 45)
    for i in range(2):
        got = single_frame(cli)
        expect(got == GOOD_FRAME, f"frame {i + 1} after the retry's EquipmentReconnected: {got}")
    n = len(cli.events_since(mark, ("EquipmentReconnected",)))
    expect(n == 1, f"{n} EquipmentReconnected for one recovery")
    return ("guiding stopped after the frame after the reconnect was dropped: EquipmentReconnectFailed, the camera "
            "connected; then one EquipmentReconnected, from the #104 retry")


def scenario_reconnect_while_paused(lane):
    """#340: the frame after a camera reconnect comes while the loop is paused with "full", which ignores frames. A good
    one sends EquipmentReconnected at once. A failed one counts as failed: a stop during the next frame is
    EquipmentReconnectFailed, not EquipmentReconnected."""
    cli, fake = lane.cli, lane.fake
    lane.wait_reconnect_window()
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    exposure = cli.call("get_exposure")
    fake.request("PUT", "/fake/exposures", {"timed": "true"})
    got = {}
    try:
        cli.call("set_exposure", {"exposure": 2500})
        for frame in ("good", "failed"):
            mark = cli.mark()
            cli.call("loop")
            cli.wait_events(mark, "LoopingExposures", timeout=30)
            fake.inject("imageready", 1031, 1, "e2e camera gone")
            cli.wait_events(mark, "EquipmentDisconnected", timeout=30)
            time.sleep(0.7)  # connected again, the next exposure runs
            if frame == "failed":
                fake.inject("imageready", 1280, 1, "e2e acquisition failed")
            cli.call("set_paused", {"paused": True, "type": "full"})
            time.sleep(4)
            paused = capture_events(cli.events_since(mark))
            cli.call("set_paused", {"paused": False})
            time.sleep(1)
            cli.call("stop_capture")
            cli.wait_events(mark, STOPPED, timeout=30)
            got[frame] = (paused, capture_events(settle_events(cli, mark)))
    finally:
        cli.call("set_paused", {"paused": False})
        fake.request("PUT", "/fake/exposures", {"timed": "false"})
        cli.call("set_exposure", {"exposure": exposure})
    want = {"good": (["EquipmentDisconnected", "EquipmentReconnected"],
                     ["EquipmentDisconnected", "EquipmentReconnected", STOPPED]),
            "failed": (["EquipmentDisconnected"], ["EquipmentDisconnected", "EquipmentReconnectFailed", STOPPED])}
    expect(got == want, f"(events in the pause, all events) by the frame after the reconnect: {got}, expected {want}")
    frame = single_frame(cli)
    expect(frame == ["EquipmentReconnected"] + GOOD_FRAME, f"the next good frame: {frame}")
    return "a good frame in a full pause: EquipmentReconnected; a failed one, then a stop: EquipmentReconnectFailed"


def scenario_single_frame_in_full_pause(lane):
    """#370: a full pause drops the frames of a loop, but the last frame of a capture ends it: a single exposure, whether
    the pause comes during it or before it, and the frame that was exposing at stop_capture. A failed single exposure
    does not end the pause. The next capture is accepted."""
    cli, fake = lane.cli, lane.fake
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    fake.request("PUT", "/fake/exposures", {"timed": "true"})
    try:
        mark = cli.mark()
        expect(cli.call("capture_single_frame", {"exposure": 1500}) == 0, "capture_single_frame did not return 0")
        time.sleep(0.4)
        cli.call("set_paused", {"paused": True, "type": "full"})
        time.sleep(3)
        got = capture_events(settle_events(cli, mark))
        expect(got == GOOD_FRAME, f"a full pause during a single exposure: {got}, expected {GOOD_FRAME}")
        got = single_frame(cli)
        expect(got == GOOD_FRAME, f"a single exposure during a full pause: {got}, expected {GOOD_FRAME}")
        fake.inject("imageready", 1280, 1, "e2e failed in a full pause")
        mark = cli.mark()
        got = single_frame(cli)
        expect("SingleFrameComplete(False)" in got and not cli.events_since(mark, ("Resumed",)) and cli.call("get_paused"),
               f"a failed single exposure during a full pause: {got}, paused {cli.call('get_paused')}")
        cli.call("set_paused", {"paused": False})
        # the pause comes while the frame that was exposing at stop_capture is not back yet
        cli.call("set_exposure", {"exposure": 1500})
        mark = cli.mark()
        cli.call("loop")
        cli.wait_events(mark, "LoopingExposures", timeout=20)
        time.sleep(0.3)
        mark = cli.mark()
        cli.call("stop_capture")
        cli.call("set_paused", {"paused": True, "type": "full"})
        cli.wait_events(mark, "LoopingExposuresStopped", timeout=15)
    finally:
        cli.call("set_paused", {"paused": False})
        cli.call("set_exposure", {"exposure": EXPOSURE_MS})
        fake.request("PUT", "/fake/exposures", {"timed": "false"})
    expect(cli.call("get_app_state") == "Stopped", f"{cli.call('get_app_state')} after the pause")
    got = single_frame(cli)
    expect(got == GOOD_FRAME, f"a single exposure after the pause: {got}, expected {GOOD_FRAME}")
    return ("in a full pause a single exposure and a stopped loop end, a failed exposure keeps the pause, and the next "
            "capture is accepted")


def scenario_camera_back_in_pa_session(lane):
    """#371: the camera drops out for real during a PA session. The background retry connects it during the session, and
    the next capture_single_frame is good."""
    cli, fake = lane.cli, lane.fake
    cli.call("stop_capture")
    cli.wait_state("Stopped", 30)
    lane.wait_reconnect_window()
    cli.call("set_pa_session", {"active": True, "timeout_s": 600})
    mark = cli.mark()
    try:
        fake.request("PUT", "/fake/unplug", {"unplugged": "true"})
        try:
            got = single_frame(cli)
            expect("SingleFrameComplete(False)" in got and camera_connected(cli) is False,
                   f"a frame with the camera unplugged: {got}, connected {camera_connected(cli)}")
        finally:
            fake.request("PUT", "/fake/unplug", {"unplugged": "false"})
        cli.wait_events(mark, "EquipmentReconnected", timeout=RETRY_FIRST_S + 45)
        expect(cli.call("get_pa_session")["active"] is True, "the PA session ended")
        got = single_frame(cli)
        expect(got == GOOD_FRAME, f"the next frame in the session: {got}")
    finally:
        cli.call("set_pa_session", {"active": False})
    return "unplugged and back during a PA session: EquipmentReconnected and a good frame before its end"


def scenario_ga_exit_restore(lane):
    """shutdown while a GA run is measuring: the settings it turned off are on again after a restart."""
    cli = lane.cli
    cli.call("set_variable_delay_settings", {"Enabled": True, "ShortDelaySeconds": 1, "LongDelaySeconds": 2})
    before = {"vardelay": cli.call("get_variable_delay_settings"), "multistar": setup(cli)["multistar_enabled"]}
    e2e.loop_and_find_star(cli)
    mark = cli.mark()
    cli.call("guiding_assistant_start", {"duration_s": GA_DURATION_S, "measure_backlash": False})
    cli.wait_events(mark, "GuidingAssistantProgress", count=2, timeout=90, abort_on=("GuidingAssistantDone",))
    expect(setup(cli)["multistar_enabled"] is False, "multi-star still on during the run")
    lane.end_daemon()  # the shutdown RPC, mid-run
    # the lane's profile is still current in the config; no equipment, nothing connects
    cli = lane.start_daemon()
    after = {"vardelay": cli.call("get_variable_delay_settings"), "multistar": setup(cli)["multistar_enabled"]}
    expect(after == before, f"after the restart {after}, before the run {before}")
    cli.call("set_variable_delay_settings", {"Enabled": False, "ShortDelaySeconds": 1, "LongDelaySeconds": 2})
    return f"shutdown mid-run exits 0; after the restart {after} (as before the run)"


# ---------------------------------------------------------------------------------------------------------------


CONFIGURED_DEVICES_GET = "GET /management/v1/configureddevices"


def free_port():
    """A TCP port nothing listens on, from the kernel: the second fake of a scenario, off the lanes' own ports."""
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def fake_log_from(fake, offset):
    with open(fake.log.name, "rb") as f:
        f.seek(offset)
        return f.read().decode("utf-8", errors="replace")


def scenario_imaging_gear_server_change(lane):
    """#236: set_alpaca_server moves the imaging-gear reader to the new server at once, and get_imaging_gear never
    reports the server it left."""
    cli, a = lane.cli, lane.fake
    b = e2e.Fake(free_port(), lane.work, FAKE_ARGS, log_name="fake_alpaca-236.log")
    base = cli.call("get_profile")
    name = f"e2e {lane.name} 236 {int(time.time())}"
    cli.call("create_profile", {"name": name, "select": True})
    out = []

    def server_of(fake):
        return f"{fake.host}:{fake.port}"

    def gear_server():
        gear = cli.call("get_imaging_gear")
        return gear["source"], gear["server"]

    def wait_gear(fake, timeout=15):
        deadline = time.time() + timeout
        while True:
            source, server = gear_server()
            if source == "alpaca" and server.endswith(" " + server_of(fake)):
                return server
            expect(time.time() < deadline, f"get_imaging_gear {source} {server!r} within {timeout} s, expected the "
                                           f"server {server_of(fake)}")
            time.sleep(0.25)

    try:
        cli.call("set_alpaca_server", {"host": a.host, "port": a.port, "camera_device": 0, "telescope_device": 0})
        out.append(f"on {wait_gear(a)!r}")

        # nothing but the server change wakes the reader: no get_imaging_gear until the new server has been read
        at = os.path.getsize(b.log.name)
        cli.call("set_alpaca_server", {"port": b.port})
        t = time.time()
        while CONFIGURED_DEVICES_GET not in fake_log_from(b, at):
            expect(time.time() - t < 5, f"the imaging-gear reader did not read the new server {server_of(b)} within "
                                        "5 s of set_alpaca_server")
            time.sleep(0.1)
        out.append(f"set_alpaca_server {server_of(b)}: its configureddevices read after {time.time() - t:.1f} s")
        out.append(f"then {wait_gear(b)!r}")

        # straight after a change, the server left is never reported
        for fake, left in ((a, b), (b, a)):
            cli.call("set_alpaca_server", {"port": fake.port})
            source, server = gear_server()
            expect(source == "unavailable" or (source == "alpaca" and server.endswith(" " + server_of(fake))),
                   f"get_imaging_gear straight after set_alpaca_server {server_of(fake)}: {source} {server!r} "
                   f"(left {server_of(left)})")
            out.append(f"straight after the change to {server_of(fake)}: {source}")
            wait_gear(fake)
    finally:
        cli.call("set_profile", {"id": base["id"]})
        cli.call("delete_profile", {"name": name})
        b.stop()
    return "; ".join(out)


def scenario_imaging_gear_disconnected(lane):
    """#341: a filter wheel and a focuser the server says are not connected are not read every 2 s (each read was an
    error in the debug log, about 5000 an hour): one line each when they go and when they come back, only their
    `connected` is asked meanwhile, and nothing is ever written to them."""
    cli = lane.cli
    fake = e2e.Fake(free_port(), lane.work, FAKE_ARGS + ("--imaging-gear",), log_name="fake_alpaca-341.log")
    base = cli.call("get_profile")
    name = f"e2e {lane.name} 341 {int(time.time())}"
    cli.call("create_profile", {"name": name, "select": True})
    devices = ("filterwheel", "focuser")

    def wait_gear(what, want, timeout):
        deadline = time.time() + timeout
        while True:
            g = cli.call("get_imaging_gear")
            got = ((g.get("filter_wheel") or {}).get("filter"), (g.get("focuser") or {}).get("position"))
            if got == want:
                return
            expect(time.time() < deadline, f"{what}: get_imaging_gear reads {got} after {timeout} s, expected {want}")
            time.sleep(0.25)

    def requests():
        r = fake.request("GET", "/fake/requests?clear=1")
        return {d: r.get("requests", r).get(d, {}) for d in devices}

    try:
        cli.call("set_alpaca_server", {"host": fake.host, "port": fake.port, "camera_device": 0, "telescope_device": 0})
        wait_gear("connected", ("L", 12000), 15)

        # gone: noticed by the next read, 2 s at most
        lane.debug.mark()
        fake.request("PUT", "/fake/gear", {"connected": "false"})
        lane.debug.wait(r"Imaging gear: \w+/0 \(Fake [\w ]+\) is not connected", 10, lane.daemon, count=2)
        requests()
        time.sleep(7)
        asked = requests()
        text = lane.debug.text()
        errors = [x for x in text.splitlines() if "ErrorNumber=1031" in x]
        expect(not errors, f"{len(errors)} debug log lines for reads of a device that is not connected: {errors[:2]}")
        gone = re.findall(r"Imaging gear: (\w+)/0 .* is not connected", text)
        expect(sorted(gone) == sorted(devices), f"'is not connected' lines for {gone}")
        for d in devices:
            expect(set(asked[d]) == {"GET connected"} and asked[d]["GET connected"] <= 3,
                   f"requests to the disconnected {d} in 7 s: {asked[d]}, expected GET connected, at most 3")
        wait_gear("not connected, the last values", ("L", 12000), 1)

        # back, at another filter and position: read again at the next question or full read, 30 s at most
        lane.debug.mark()
        fake.request("PUT", "/fake/gear", {"connected": "true", "position": 4, "focus": 12500})
        t = time.time()
        wait_gear("connected again", ("Ha", 12500), 40)
        back = time.time() - t
        lines = re.findall(r"Imaging gear: (\w+)/0 .* is connected again", lane.debug.text())
        expect(sorted(lines) == sorted(devices), f"'is connected again' lines for {lines}")
        puts = [k for d in devices for k in requests()[d] if k.startswith("PUT")]
        expect(not puts, f"the guider wrote to the imaging gear: {puts}")
    finally:
        cli.call("set_profile", {"id": base["id"]})
        cli.call("delete_profile", {"name": name})
        fake.stop()
    return (f"not connected for 7 s: {asked}, one debug log line each and no 1031 line; back at another filter and "
            f"position, read again after {back:.0f} s")


def run_gear(lane, args):
    lane.start_fake()
    lane.start_daemon()
    lane.step("set_alpaca_server moves the imaging-gear reader (#236)",
              lambda: scenario_imaging_gear_server_change(lane))
    lane.step("imaging gear that is not connected is left alone (#341)",
              lambda: scenario_imaging_gear_disconnected(lane))
    scale_ok = False
    if lane.step("connect side effects (set_connected, get_connected, #139 latch, refusals)",
                 lambda: scenario_connect_side_effects(lane)):
        if lane.step("camera change with the mount off (#139)", lambda: scenario_camera_change_mount_off(lane, args)):
            lane.step("image scale change: the guide speed sources (#115 N4)",
                      lambda: scenario_guide_speed_sources(lane))
            scale_ok = True
    lane.step("startup --auto-connect against the running fake", lambda: scenario_auto_connect(lane))
    lane.step("startup --auto-connect, the fake starting late (#104 retry)",
              lambda: scenario_auto_connect_late_fake(lane))
    lane.step("stale and case-changed selections in the profile file, restarted",
              lambda: scenario_stale_selection(lane))
    lane.step("guide connects the camera and mount first (#104)", lambda: scenario_guide_connects_first(lane, args))
    lane.step("rotator sync, turn and an old saved calibration (#346)", lambda: scenario_rotator(lane, args))
    if scale_ok:
        # after every scenario that calibrates: it leaves the bin 2 calibration it makes (#255) saved, and a
        # calibration at bin 1 after it adjusts its step and distance for the binning change
        # (Scope::CheckCalibrationDuration)
        lane.step("binning change on guide start (#115 N4)", lambda: scenario_binning_change(lane, args))
    lane.step("set_alpaca_server keeps the selections and the #104 retry", lambda: scenario_alpaca_server_carry(lane))
    lane.step("shutdown during a #104 probe", lambda: scenario_shutdown_during_probe(lane))


def run_faults(lane, args):
    lane.start_fake()
    cli = lane.start_daemon()

    def connect():
        # multi-star on, so the Guiding Assistant has it to turn off (a new profile has it off: the guider loads it
        # with default false, while get_profile_setup's default is true, and writes it back)
        # high-res encoders, so a Guiding Assistant run recommends Lowpass2 for a Resist Switch Dec, for the mutation
        # scenario's apply (#142 T2b); only the Guiding Assistant reads it
        got = lane.make_profile(FAKE_PIXEL_UM, dict(QUICK_CALIBRATION, multistar_enabled=True,
                                                    high_res_encoders=True))
        expect(got["multistar_enabled"] is True and got["auto_restore_calibration"] is False,
               f"the new profile's setup: {got}")
        cli.call("set_connected", {"connected": True}, timeout=60)
        expect(cli.call("get_connected") is True, "the equipment did not connect")
        return f"profile {lane.profile[1]}"

    def fake_killed(scenario):
        def run():
            try:
                return scenario(lane)
            finally:
                if lane.fake.proc.poll() is not None:  # failed with the server gone: the steps after it need one (#211)
                    lane.start_fake()
        return run

    if not lane.step("connect the fake camera and mount", connect):
        return
    lane.step("camera drop while looping (1280, 1031)", lambda: scenario_camera_drop_loop(lane))
    calibrated = lane.step("mount declination/sideofpier errors during calibration",
                           lambda: scenario_mount_read_errors_calibration(lane, args))
    # each from a known start once a step has failed (#233): guiding on the kept calibration, or stopped
    for name, fn, guiding in (
            ("mount connected before it was homed", lambda: scenario_mount_connected_before_home(lane), True),
            ("pulseguide errors while guiding", lambda: scenario_pulseguide_errors(lane), True),
            ("guide output off while guiding (#213)", lambda: scenario_guide_output_off(lane), True),
            ("3rd camera drop in a row while guiding (#103 reconnect)", lambda: scenario_third_drop(lane), True),
            ("capture timeout while guiding", lambda: scenario_capture_timeout(lane), True),
            ("Alpaca server gone between calls and back while guiding (#105, #190)",
             fake_killed(scenario_fake_killed), True),
            ("Alpaca server killed during a startexposure and back while guiding (#211, #237)",
             fake_killed(scenario_fake_killed_mid_request), True),
            ("Guiding Assistant start/stop/apply and restore", lambda: scenario_guiding_assistant(lane), True),
            ("Guiding Assistant run that loses the star for 90 s (#344)", lambda: scenario_ga_lost_star(lane), True),
            ("telescope answering 150 ms late while guiding (#142 T2g)", lambda: scenario_telescope_latency(lane),
             True),
            ("one PulseGuide held 35 s while guiding (#142 T2g)", lambda: scenario_stalled_pulse(lane), True),
            ("stop_capture during a held PulseGuide (#142 T2g)", lambda: scenario_stop_during_stalled_pulse(lane),
             True),
            ("algorithm, parameter and BLC changes while guiding (#142 T2b)",
             lambda: scenario_mutation_while_guiding(lane), True),
            # makes a new calibration, one with a side of pier: after the scenarios that guide on the one without
            ("pulseguide errors during calibration (#349)",
             lambda: scenario_pulseguide_errors_calibration(lane, args), True),
            ("camera reconnect throttle, then the #104 retry", lambda: scenario_reconnect_throttle(lane), False),
            ("camera read as connected while removed: no EquipmentReconnected without a frame",
             lambda: scenario_camera_stale_connected(lane), False),
            ("a camera reconnect whose first frame fails as the capture ends (#340)",
             lambda: scenario_reconnect_ends_with_capture(lane), False),
            ("EquipmentReconnected is sent once for a camera reconnect (#340)",
             lambda: scenario_reconnect_owed_once(lane), True),
            ("a camera reconnect whose first frame comes in a full pause (#340)",
             lambda: scenario_reconnect_while_paused(lane), False),
            ("the last frame of a capture in a full pause (#370)", lambda: scenario_single_frame_in_full_pause(lane), False),
            ("a camera that drops out in a PA session is reconnected during it (#371)",
             lambda: scenario_camera_back_in_pa_session(lane), False),
            ("Guiding Assistant settings restored on exit", lambda: scenario_ga_exit_restore(lane), False)):
        if calibrated:
            lane.step_from_known_start(name, fn, guiding)
        else:
            lane.skip(name, "no calibration: the calibration step failed")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--lane", choices=("gear", "faults"), required=True)
    ap.add_argument("--phd2", required=True, help="the phd2.bin to run (an ASan/UBSan build in CI)")
    ap.add_argument("--instance", type=int, required=True, help="daemon instance (-i); JSON-RPC on 4400 + N - 1")
    ap.add_argument("--fake-port", type=int, required=True, help="the fake Alpaca server's port")
    ap.add_argument("--display", default=e2e.DISPLAY_IGNORED,
                    help="ignored, accepted for older command lines: the daemon needs no X display (#115)")
    ap.add_argument("--auto-display-from", type=int, default=99, help="ignored, accepted for older command lines")
    ap.add_argument("--work-dir", required=True, help="the scratch HOME and every log go here (emptied first)")
    ap.add_argument("--timeout", type=float, default=2000, help="the whole lane, seconds")
    ap.add_argument("--calibration-timeout", type=float, default=600, help="seconds to CalibrationComplete")
    args = ap.parse_args()
    args.rpc_port = 4400 + args.instance - 1

    work = os.path.abspath(args.work_dir)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    t0 = time.time()

    def on_alarm(signum, frame):
        raise e2e.RunTimeout(f"the lane took longer than {args.timeout:.0f} s")

    def on_term(signum, frame):
        e2e.TERMINATED.append(signum)
        raise e2e.RunTimeout("terminated")

    signal.signal(signal.SIGALRM, on_alarm)
    signal.signal(signal.SIGTERM, on_term)
    signal.alarm(int(args.timeout))

    lane = Lane(args.lane, args, work)
    try:
        (run_gear if args.lane == "gear" else run_faults)(lane, args)
    except (Failure, e2e.RunTimeout) as e:
        lane.failures.append(("run", str(e)))
        print(f"FAIL run: {e}", flush=True)
    finally:
        signal.alarm(0)
        signal.signal(signal.SIGTERM, lambda signum, frame: e2e.TERMINATED.append(signum))
        try:
            if lane.cli is not None and lane.daemon is not None and not lane.daemon.exited():
                if lane.profile is not None:
                    lane.step("disconnect and restore the profile", lane.restore_profile)
                lane.step("shutdown", lane.end_daemon)
        finally:
            if lane.cli is not None:
                lane.cli.close()
            if lane.daemon is not None:
                lane.daemon.kill()
                status = lane.daemon.proc.returncode
                if status not in (0, None) and not any(n == "shutdown" for n, _ in lane.failures):
                    lane.failures.append(("daemon exit", f"the daemon exited with status {status}"))
                lane.check_sanitizers(lane.daemon)
                e2e.collect_logs(lane.daemon, work)
            lane.stop_fake()
        if e2e.TERMINATED and not any(n == "run" for n, _ in lane.failures):
            lane.failures.append(("run", "terminated"))

    print("")
    print(f"e2e {args.lane}: {len(lane.results)} passed, {len(lane.failures)} failed, {len(lane.skipped)} skipped, "
          f"{time.time() - t0:.0f} s; logs in {work}")
    for name, err in lane.failures:
        print(f"- {name}: {err}")
    for name, why in lane.skipped:
        print(f"- skipped {name}: {why}")
    return 1 if lane.failures else 0


if __name__ == "__main__":
    sys.exit(main())
