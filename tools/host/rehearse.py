#!/usr/bin/env python3
"""rehearse.py: the whole takeover demo with both boards and QNX, before there is a car. The distances are typed on the
serial port of the car ("source sim"), so no sensor and no knob is needed; everything else is the real thing. One PASS
or FAIL per case: what QNX says, what the box shows, what the car hears on the CAN bus and what the motors do. The
warnings of ten seconds are waited for real, so it takes about eight minutes after QNX has started. The phone that drives
the car is typed too ("phone c 50 0 0 1 1 0", remote_link.h); its page has its own test, check_remote_page.py.
Differs from tools/qemu/run_takeover_test.sh, which uses no boards at all and plays them with fake_car.py.

Usage:  python tools/host/rehearse.py [--car COM6 --box COM7] [--stay] [--wheels-ok]
        python tools/host/rehearse.py --no-boards
  --car, --box    the UART ports of the two boards; without them they are looked for
  --stay          at the end QNX, the bridge and the guard keep running until Enter, to go on by hand
  --wheels-ok     does not ask whether the wheels are in the air
  --no-boards     runs the same firmware on this computer instead (firmware/host), to test the rehearsal itself
Runs in Windows with QNX in WSL2, or all in Linux. Needs pyserial for the boards. Exit code 0 only if all passed.
The car goes back to its own sensors or knobs at the end, also after a failure or Ctrl+C.
"""
import argparse
import os
import re
import subprocess
import sys
import threading
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
LINUX = ["wsl", "-d", "Ubuntu-24.04", "--cd", ROOT, "-e"] if os.name == "nt" else []
NATIVE_USB = 0x303A  # the vendor id of the other USB connector of the boards, where the log does not come out

# What the car says of its motors (firmware/lib/chaka_core/motor_rule.cpp).
RUNNING = "running"
NOT_AUTO = "stopped, QNX does not say AUTO"
WAITS = "stopped, press the driver button to hand the car over"
NO_DECISION = "stopped, no fresh decision"
SILENT = "stopped, car silent"
OBSTACLE = "stopped, obstacle ahead"
SLOWING = "slowing down"
BY_HAND = "driven by hand"
WARN_S, RAISE_S, SLOW_S = 10.0, 4.0, 1.5  # takeover_limits.h in QNX, and kSlowDownMs in the car
LOST_S = 0.5  # a phone that goes away stops the car before this

CAR_STAT = re.compile(r"stat (\w+) laser (\w+) ultra (\w+) conf (\d+) driver \d qnx (\w+) \((.+?)\)(?: (\d+) s left)? tx")
MOTORS = re.compile(r"^motors (.+), speed (\d+)/(\d+), now (-?\d+)/(-?\d+)(, hazard lights)?$")
CAR_SAID = re.compile(r"^at (\d+) (motors|qnx|gear|phone) (.+)$")  # each change, on the clock of the car
BOX_STAT = re.compile(r"stat bus \d+ .* qnx (up|down) bms \w+ car (up|down) .* word (.+) shows (.+)")


class SerialLink:
    """A real board on its UART port. RTS drives the reset pin, as when the firmware is loaded."""

    def __init__(self, port):
        import serial
        self.s = serial.Serial()
        self.s.port, self.s.baudrate, self.s.timeout = port, 115200, 0.2
        self.s.dtr = self.s.rts = False  # before open(): otherwise opening the port could reset the board
        self.s.open()
        self.one = threading.Lock()  # the cases and the typed phone write from two threads: at once, Windows says "Write timeout"

    def power(self, on):
        self.s.rts = not on
        self.s.dtr = False  # some Windows drivers pass RTS on only when DTR is written after it

    def read(self):
        return self.s.read(self.s.in_waiting or 1)

    def write(self, data):
        with self.one:
            self.s.write(data)

    def close(self):
        self.power(True)
        self.s.close()


class ProcessLink:
    """The same firmware on this computer. Closing its stdin is pulling the plug."""

    def __init__(self, command):
        self.command, self.p = command, None
        self.power(True)

    def power(self, on):
        if self.p:
            self.p.stdin.close()
            self.p.wait(10)
            self.p = None
        if on:
            self.p = subprocess.Popen(self.command, stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def read(self):
        p = self.p
        data = p.stdout.read1(4096) if p else b""
        if not data:
            time.sleep(0.05)
        return data

    def write(self, data):
        self.p.stdin.write(data)
        self.p.stdin.flush()

    def close(self):
        self.power(False)


class Board:
    """Everything a board has said, in self.lines, and a way to type to it."""

    def __init__(self, link):
        self.link, self.lines, self.open = link, [], True
        self.thread = threading.Thread(target=self._listen, daemon=True)
        self.thread.start()

    def _listen(self):
        rest = b""
        while self.open:
            try:
                *whole, rest = (rest + self.link.read()).split(b"\n")
            except Exception as e:  # unplugged
                self.lines.append(f"({e})")
                return
            self.lines += [w.decode("ascii", "replace").strip() for w in whole]

    def type(self, line):
        self.link.write(line.encode() + b"\n")

    def reset(self):
        self.link.power(False)
        time.sleep(0.3)
        mark = len(self.lines)
        self.link.power(True)
        return mark

    def last(self, pattern, since=0):
        for line in reversed(self.lines[since:]):
            m = re.search(pattern, line)
            if m:
                return m
        return None

    def close(self):
        self.open = False
        self.thread.join(2)
        try:
            self.link.close()
        except Exception as e:
            print(f"rehearse: a port closed badly, its cable may be out: {e}")


class TypedPhone:
    """What the page of a phone sends to the car, typed on its serial port 20 times per second while it is on."""

    def __init__(self, car):
        self.car, self.on, self.open = car, False, True
        self.throttle = self.steering = self.brake = self.touched = 0
        self.level, self.cut, self.read = 1, 0, 0
        self.drives = []  # from which line of the car to which one its throttle was pressed
        self.last = 0.0   # when the last message left
        threading.Thread(target=self._talk, daemon=True).start()

    def _talk(self):
        while self.open:
            if self.on:
                new, self.read = self.car.lines[self.read:], len(self.car.lines)
                for line in new:  # the obstacles it has heard of: the page reads the same number in what the car sends
                    m = re.search(r"^at \d+ cut (\d+)", line)
                    self.cut = int(m[1]) if m else 0 if '"hello"' in line else self.cut
                self.car.type(f"phone c {self.throttle} {self.steering} {self.brake} {self.touched} {self.level} {self.cut}")
                self.last = time.monotonic()
            time.sleep(0.05)

    def hand(self, throttle=0, steering=0, brake=0, touched=0, level=1):
        if throttle and not self.throttle:
            self.drives.append([len(self.car.lines), None])
        elif self.throttle and not throttle:
            self.drives[-1][1] = len(self.car.lines)
        self.throttle, self.steering, self.brake, self.touched, self.level = throttle, steering, brake, touched, level

    def say(self, text):
        self.car.type("phone " + text)

    def vanish(self):
        self.on = False
        if self.throttle:
            self.drives[-1][1] = len(self.car.lines)
        self.throttle = self.steering = self.brake = self.touched = 0
        time.sleep(0.1)  # a message that was already leaving


class Qnx:
    """QNX in QEMU: each call runs one command there. It stops when this object closes, or when the program dies."""

    def __init__(self):
        self.p = subprocess.Popen(LINUX + ["bash", "tools/qemu/qnx_shell.sh"], cwd=ROOT, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self._answer(show=True)

    def _answer(self, show=False):
        text = []
        for raw in self.p.stdout:
            line = raw.decode("utf-8", "replace").rstrip()
            if re.fullmatch(r"::\d+", line):
                return int(line[2:]), "\n".join(text)
            text.append(line)
            if show:
                print(line, flush=True)
        raise SystemExit("rehearse: QNX did not start, or it is gone")

    def __call__(self, command):
        self.p.stdin.write(command.encode() + b"\n")
        self.p.stdin.flush()
        return self._answer()

    def start(self, program):
        self(f"nohup /tmp/{program} >>/tmp/{program.split()[0]}.log 2>&1 &")

    def close(self):
        self.p.stdin.close()
        print(self.p.stdout.read().decode("utf-8", "replace").strip())
        self.p.wait(60)


class Rehearsal:
    def __init__(self, car, box):
        self.car, self.box, self.qnx, self.failed = car, box, None, 0
        self.phone = TypedPhone(car)

    def result(self, ok, name, what):
        print(f"{'PASS' if ok else 'FAIL'}  {name:<15} {what}", flush=True)
        self.failed += not ok
        return ok

    def wait(self, test, seconds=15):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if test():
                return True
            time.sleep(0.1)
        return False

    def need(self, name, what, test, hint, seconds=15):
        """A step of the setup: without it no case makes sense."""
        if not self.result(self.wait(test, seconds), name, what):
            raise SystemExit(f"rehearse: {hint}")

    def expect(self, name, who, reason, motors, box=None, word=None, ask_qnx=True):
        """Waits until the car, the box and QNX agree on the answer. Only lines newer than this call count.
        box is the state behind its screen; word, what the person reads there."""
        box = box or ("TAKE OVER" if who == "TAKEOVER" else who)
        word = word or ("UNSURE" if box == "QNX LOST" else box)
        car_mark, box_mark = len(self.car.lines), len(self.box.lines)

        def boards():
            c, m = self.car.last(CAR_STAT, car_mark), self.car.last(MOTORS, car_mark)
            b = self.box.last(BOX_STAT, box_mark)
            return (c and m and b and (c[5], c[6]) == (who, reason) and m[1] == motors and (b[3], b[4]) == (word, box))

        def in_qnx():
            lines = self.qnx("cat /dev/chaka/decision")[1].split("\n")
            why, _, still = reason.partition(", still ")
            return {f"decision: {who}", f"reason: {why}", f"still wrong: {still or 'none'}"} <= set(lines)

        ok = self.wait(boards) and (not ask_qnx or self.wait(in_qnx))
        self.result(ok, name, f"{who} ({reason}); box {word}; motors {motors}")
        if not ok:
            for line in self.car.lines[-2:] + self.box.lines[-2:] + [self.qnx("cat /dev/chaka/decision")[1]]:
                print("      " + line.replace("\n", "\n      "))

    def type(self, *lines):
        for line in lines:
            self.car.type(line)

    def clear(self, name):
        self.expect(name, "AUTO", "path clear", RUNNING)

    def waits(self, name):
        """Nothing is wrong any more, and AUTO still waits for a person."""
        self.expect(name, "DRIVER", "driver took over", NOT_AUTO)

    def stays(self, name, what):
        """Still DRIVER long after the autopilot would have come back by itself, in every line of the car. A line from before
        the answer of QNX to what was typed last does not count, for one second and not more."""
        mark = len(self.car.lines)
        self.wait(lambda: (m := self.car.last(CAR_STAT, mark)) and m[5] == "DRIVER", 1.2)
        mark = len(self.car.lines)
        time.sleep(3)
        said = [(m[5], m[6]) for m in map(CAR_STAT.search, self.car.lines[mark:]) if m]
        self.result(len(said) > 1 and set(said) == {("DRIVER", "driver took over")}, name, what)

    def changes(self, mark):
        """What the motors did and what QNX said since then: (seconds on the clock of the car, who, what)."""
        return [(int(m[1]) / 1000, m[2], m[3]) for m in map(CAR_SAID.search, self.car.lines[mark:]) if m]

    def when(self, mark, who, what, seconds=15):
        """When that happened for the first time, or None."""
        def found():
            return [t for t, w, said in self.changes(mark) if w == who and said.startswith(what)]
        self.wait(found, seconds)
        return (found() or [None])[0]

    def stop_is(self, name, gentle, mark, what):
        """How the wheels went from turning to standing still since then: in a straight line, or at once."""
        self.wait(lambda: any(w == "motors" and s.startswith("stopped") for _, w, s in self.changes(mark)), 5)
        moves = [(t, s) for t, w, s in self.changes(mark) if w == "motors"]
        stop = next((i for i, (_, s) in enumerate(moves) if s.startswith("stopped")), None)
        slow = stop is not None and stop > 0 and moves[stop - 1][1] == SLOWING
        took = moves[stop][0] - moves[stop - 1][0] if slow else 0
        ok = stop is not None and (abs(took - SLOW_S) < 0.1 if gentle else not slow)
        self.result(ok, name, f"{what}: " + (f"{took:.2f} s of slowing down" if slow else "the wheels were cut at once"
                                             if stop is not None else "the wheels did not stop"))

    def warned(self, name, fault, reason):
        """Something fails in AUTO. The car goes on driving, and the box asks the person to take over."""
        mark = len(self.car.lines)
        self.type(*fault)
        self.expect(name, "TAKEOVER", reason, RUNNING)
        return mark

    def nobody_answers(self, name, mark, reason, still):
        """The whole ten seconds, with the wheels turning until the last one, and the gentle stop after them."""
        since = self.when(mark, "qnx", f"TAKEOVER ({reason})")
        raised = self.when(mark, "qnx", f"TAKEOVER ({reason}) raised")
        over = self.when(mark, "qnx", "DRIVER (nobody took over")
        slowing = self.when(mark, "motors", SLOWING)
        ok = None not in (since, raised, over, slowing)
        self.result(ok and abs(raised - since - RAISE_S) < 0.5, "row 3",
                    f"no answer: the warning is raised after {raised - since:.1f} s" if ok else "it was never raised")
        self.result(ok and WARN_S <= over - since < WARN_S + 1 and 0 <= slowing - over < 0.1, name,
                    f"no answer for {over - since:.1f} s, and the wheels turned all of it" if ok else "it never ended")
        self.expect(name, "DRIVER", "nobody took over" + still, NOT_AUTO)
        self.stop_is(name, True, mark, "then")
        self.result(bool(self.car.last(MOTORS) and self.car.last(MOTORS)[6]), name, "the hazard lights go on")

    def answers(self, name, still):
        """The person presses the button during the warning: the car slows down and is theirs."""
        mark = len(self.car.lines)
        self.type("driver")
        self.expect(name, "DRIVER", "driver took over, still " + still, NOT_AUTO)
        self.stop_is(name, True, mark, "the button answers the warning")

    def press(self, name):
        """One press of the driver's button is enough."""
        self.type("driver")
        self.clear(name)

    def press_twice(self, name):
        """Nobody answered the warning: the first press only says that somebody is there, the second gives the car back."""
        self.type("driver")
        self.waits("first press")
        self.stays("first press", "it answers the warning, and it does not set the car off")
        self.press(name)

    def turns(self, name, what, want, seconds=5):
        """The wheels do this, in a line newer than the call. want gets the two sides."""
        mark = len(self.car.lines)
        ok = self.wait(lambda: (m := self.car.last(MOTORS, mark)) and want(int(m[4]), int(m[5])), seconds)
        m = self.car.last(MOTORS)
        return self.result(ok, name, f"{what}: {m[4]}/{m[5]}, {m[1]}" if m else what)

    def after(self, name, what, since, mark, low, high, state="stopped"):
        """The wheels stopped, between low and high seconds after since. On the clock of this computer."""
        stopped = self.wait(lambda: any(w == "motors" and s.startswith(state) for _, w, s in self.changes(mark)), 5)
        took = time.monotonic() - since
        self.result(stopped and low <= took <= high, name, f"{what}: {took:.1f} s" if stopped else f"{what}: it did not stop")

    def gear(self, name, letter):
        """With the brake held and the car standing still."""
        self.phone.hand(brake=1)
        time.sleep(0.6)
        mark = len(self.car.lines)
        self.phone.say("g " + letter)
        self.result(bool(self.wait(lambda: any(w == "gear" and s == letter for _, w, s in self.changes(mark)), 2)), name,
                    f"standing still, with the brake: gear {letter}")
        self.phone.hand()

    def gear_stays(self, name, letter, where, what):
        mark = len(self.car.lines)
        self.phone.say("g " + letter)
        self.result(self.wait(lambda: any(w == "gear" and s == f"{where} stays" for _, w, s in self.changes(mark)), 2), name, what)

    def paddles(self):
        """Row 9: in R the paddles do nothing, and each D starts at speed 1. The typed phone says 3 all the time."""
        phone = self.phone
        self.gear("row 9", "R")
        for level in (2, 3):
            phone.hand(throttle=100, level=level)
            time.sleep(0.3)
            self.turns("row 9", f"in R the phone says speed {level}, and the car goes at 1", lambda l, r: l == r == -40)
        phone.hand(brake=1, level=3)
        time.sleep(0.6)
        phone.say("g D")
        time.sleep(0.2)
        phone.hand(throttle=100, level=3)
        time.sleep(0.3)
        self.turns("row 9", "in D it starts at 1, also while the phone still says 3", lambda l, r: l == r == 40)
        phone.hand(throttle=100)
        time.sleep(0.3)
        phone.hand(throttle=100, level=3)
        self.turns("row 9", "and once it says 1, the paddles count", lambda l, r: l == r == 80)
        phone.hand()

    def hold(self):
        """HOLD, as the page makes it: the brake touched on a car that stands still, and no finger left on it."""
        time.sleep(0.4)  # HOLD_MS of the page: a brake on a car that has just stopped holds nothing
        self.phone.hand(brake=1)
        time.sleep(0.2)  # a few messages with it, before anything is pressed

    def give_back_by_phone(self, name, finger=False):
        """Row 8 as a person does it: with the brake on, by HOLD or by a finger that leaves after the press, until QNX says
        AUTO. Then the page lets HOLD go by itself."""
        phone = self.phone
        phone.hand()
        self.waits(name)
        self.hold()
        if finger:
            phone.hand(brake=1, touched=2)  # 2: the only finger is the one on the brake, and that one is waited for
            time.sleep(0.2)
        mark = len(self.car.lines)
        phone.say("b")
        if finger:
            time.sleep(0.3)
            phone.hand(brake=1)  # the finger leaves and HOLD stays: kShowDriveMs later QNX is asked
        self.when(mark, "qnx", "AUTO", 10)
        phone.hand()  # the page lets HOLD go when it hears AUTO
        self.clear(name)

    def brake_first(self):
        """T18: with a phone at the controls, either button gives the car only with the brake on, until QNX says AUTO."""
        phone = self.phone
        phone.hand()
        self.waits("T18")
        time.sleep(0.4)  # the car stands still for kStandStillMs: before that, a press takes it instead
        mark = len(self.car.lines)
        phone.say("b")
        self.result(bool(self.wait(lambda: self.car.last(r"^driver: refused, the brake first", mark), 2)), "T18",
                    "the button of the phone without the brake: refused, the brake first")
        self.stays("T18", "and the car stays with the person")
        mark = len(self.car.lines)
        self.type("driver")
        self.result(bool(self.wait(lambda: self.car.last(r"^driver: refused, the brake first", mark), 2)), "T18",
                    "the button of the car, with a phone at the controls and no brake: the same")
        self.stays("T18", "and the car stays with the person, too")
        phone.hand(brake=1)
        time.sleep(0.2)
        mark = len(self.car.lines)
        phone.say("b")
        time.sleep(0.1)
        phone.hand()  # the brake let go before QNX could say AUTO
        self.result(bool(self.wait(lambda: self.car.last(r"^driver: the brake was let go before QNX said AUTO", mark), 3)), "T18",
                    "HOLD let go before AUTO: the car is taken back")
        self.stays("T18", "and it does not set off")

    def by_hand(self):
        """The rows of the table in firmware/lib/chaka_core/manual_drive.h."""
        phone = self.phone
        print("== a person drives from the phone")
        phone.on = True
        mark = len(self.car.lines)
        time.sleep(3)
        self.result(not self.changes(mark) or all(w == "phone" for _, w, _ in self.changes(mark)), "row 5",
                    "a phone that nobody touches takes nothing from the autopilot")
        mark = len(self.car.lines)
        phone.hand(brake=1, touched=2)  # the page says so for every finger, 2 when it is alone on the brake; a brake alone is HOLD, and takes nothing
        self.expect("row 5: brake", "DRIVER", "driver took over", NOT_AUTO)
        self.stop_is("row 4", False, mark, "the brake, in AUTO")
        self.give_back_by_phone("row 8")
        phone.hand(throttle=50)
        self.expect("row 5: throttle", "DRIVER", "driver took over", BY_HAND)
        self.turns("row 5: throttle", "it goes on, with the power of the pedal", lambda l, r: l == r == 20)
        self.brake_first()
        self.give_back_by_phone("row 8")
        held = len(self.car.lines)
        phone.hand(brake=1)
        time.sleep(2)
        self.result(not self.changes(held), "row 5", "a brake that stays pressed with no finger on it takes nothing: still AUTO")
        phone.hand()
        self.turns("row 5", "and without it the autopilot goes on", lambda l, r: l > 0 and r > 0)
        mark = len(self.car.lines)
        phone.hand(touched=1)
        self.expect("row 5: wheel", "DRIVER", "driver took over", NOT_AUTO)
        self.stop_is("row 5: wheel", True, mark, "a finger on the wheel and no throttle")
        self.give_back_by_phone("row 8")
        self.warned("row 5: warning", ["laser off"], "sensor missing")
        phone.hand(touched=1)
        self.expect("row 5: warning", "DRIVER", "driver took over, still sensor missing", NOT_AUTO)
        phone.hand()
        time.sleep(SLOW_S)
        self.hold()  # so that it is the fault that says no, and not the brake
        phone.say("b")
        time.sleep(1.5)
        self.expect("row 8", "DRIVER", "driver took over, still sensor missing", NOT_AUTO)
        self.type("laser 900")
        self.waits("row 8")
        self.stays("row 8", "the button of the phone during a fault is not kept for later, even with HOLD on")
        phone.hand()

        phone.vanish()
        self.reset_car("row 1")
        self.simulate()
        phone.on = True
        phone.hand(throttle=100, level=3)
        self.waits("row 1")
        self.stays("row 1", "it starts in P: the throttle moves nothing")
        self.turns("row 1", "and the wheels stand still", lambda l, r: l == r == 0)
        phone.hand()
        self.gear_stays("lever", "D", "P", "without the brake the gear does not change")
        self.gear("lever", "D")
        phone.hand(throttle=100)
        self.expect("row 2: DRIVER", "DRIVER", "driver took over", BY_HAND)
        self.turns("row 2: DRIVER", "the throttle to the floor, in speed 1", lambda l, r: l == r == 40)
        phone.hand(throttle=100, steering=-50)
        self.turns("row 2: wheel", "to the left", lambda l, r: (l, r) == (20, 40))
        self.gear_stays("lever", "R", "D", "moving, the gear does not change")
        self.type("qnx off")
        self.expect("row 2: UNSURE", "UNSURE", "no fresh decision", BY_HAND, box="DRIVER", ask_qnx=False)
        self.type("qnx on")
        phone.hand(throttle=100, level=3)
        self.turns("row 3", "in speed 3", lambda l, r: l == r == 80)
        mark, since = len(self.car.lines), time.monotonic()
        phone.hand()
        self.after("row 3", "the throttle released: it slowed down gently", since, mark, SLOW_S - 0.2, SLOW_S + 0.5)
        phone.hand(throttle=100, level=3)
        self.turns("row 4", "in speed 3", lambda l, r: l == r == 80)
        mark, since = len(self.car.lines), time.monotonic()
        phone.hand(throttle=100, level=3, brake=1)
        self.after("row 4", "the brake, with the throttle still pressed", since, mark, 0, 0.4)
        self.paddles()
        phone.hand(throttle=100, level=3)
        self.turns("row 7", "in speed 3", lambda l, r: l == r == 80)
        mark, since = len(self.car.lines), time.monotonic()
        self.type("laser 200", "ultra 210")
        self.after("row 7", "an obstacle, with the throttle pressed", since, mark, 0, 0.4, OBSTACLE)
        # QNX says DRIVER, but the box shows STOP while an obstacle holds a car driven by hand (AlarmRule::shows).
        self.expect("row 7", "DRIVER", "driver took over", OBSTACLE, box="STOP")
        self.gear("row 7", "R")
        phone.hand(throttle=50)
        self.turns("row 7", "R gets out", lambda l, r: l == r == -20)
        phone.hand()
        self.waits("row 7")
        self.gear("row 7", "D")
        phone.hand(throttle=100)
        time.sleep(1)
        self.type("laser 900", "ultra 900")
        time.sleep(2)
        self.turns("row 7", "it left and the throttle was never released", lambda l, r: l == r == 0)
        phone.hand()
        time.sleep(0.3)
        phone.hand(throttle=100, level=3)
        self.turns("row 6", "released, and pressed again", lambda l, r: l == r == 80)
        mark = len(self.car.lines)
        phone.vanish()
        self.after("row 6", "no more messages", phone.last, mark, 0.2, LOST_S)
        self.result(self.wait(lambda: any(w == "gear" and s == "P" for _, w, s in self.changes(mark)), 2), "row 6", "and it is in P")
        phone.on = True
        phone.hand(throttle=100, level=3)
        self.stays("row 6", "it comes back with the throttle pressed")
        self.turns("row 6", "and nothing moves until somebody puts it in D", lambda l, r: l == r == 0)
        self.gear("row 6", "D")
        phone.hand(throttle=100, level=3)
        self.turns("row 6", "in speed 3", lambda l, r: l == r == 80)
        mark, since = len(self.car.lines), time.monotonic()
        phone.vanish()
        phone.say("x")
        self.after("row 6", "the page is hidden and says goodbye", since, mark, 0, 0.4)
        self.waits("row 6")
        phone.on = True
        time.sleep(0.5)
        self.gear("row 8", "R")
        self.waits("row 8")
        mark = len(self.car.lines)
        phone.say("b")
        refused = self.wait(lambda: any("refused, the brake first" in line for line in self.car.lines[mark:]), 2)
        time.sleep(0.8)
        self.result(refused and not any(w == "gear" for _, w, _ in self.changes(mark)), "row 8",
                    "without the brake the button of the phone gives nothing, and the lever stays in R")
        self.hold()
        phone.say("b")
        time.sleep(0.25)
        phone.hand(brake=1, touched=1)  # a finger on the wheel; HOLD stays
        time.sleep(0.3)
        phone.hand(brake=1)
        self.stays("row 8", "from R, a finger while the lever waits in D: the car is not given")
        phone.hand()
        self.gear("row 8", "R")
        self.waits("row 8")
        given = len(self.car.lines)
        self.give_back_by_phone("row 8", finger=True)
        in_d, runs = self.when(given, "gear", "D"), self.when(given, "motors", RUNNING)
        self.result(in_d is not None and runs is not None and runs - in_d >= 0.5, "row 8",
                    f"from R: the lever in D first, and it sets off {(runs or 0) - (in_d or 0):.1f} s later")
        self.result(any(w == "gear" and s == "D" for _, w, s in self.changes(mark)), "row 8", "with AUTO the lever goes to D")
        phone.vanish()
        self.stays_auto("row 6", "with the autopilot driving, a phone that goes away changes nothing")

    def stays_auto(self, name, what):
        mark = len(self.car.lines)
        time.sleep(3)
        said = {(m[5], m[6]) for m in map(CAR_STAT.search, self.car.lines[mark:]) if m}
        self.result(said == {("AUTO", "path clear")} and self.car.last(MOTORS)[1] == RUNNING, name, what)

    def simulate(self):
        mark = len(self.car.lines)
        self.type("source sim")
        self.need("source sim", "the car drives on typed distances: 900, 900 and 90 %",
                  lambda: (m := self.car.last(CAR_STAT, mark)) and m.groups()[:4] == ("sim", "900", "900", "90"),
                  "the car does not know \"source sim\": load the test_bench firmware of this branch")

    def reset_car(self, name):
        mark = self.car.reset()
        self.need(name, "after a reset the typed distances are gone",
                  lambda: (m := self.car.last(CAR_STAT, mark)) and m[1] != "sim",
                  "the car did not start again: press its RESET button and look at its serial port")

    def status(self, line):
        return line in self.qnx("cat /dev/chaka/status")[1].split("\n")

    def setup(self):
        print("== boards")
        box_mark = self.box.reset()
        self.reset_car("car")
        self.need("box", "it runs the firmware of this branch", lambda: self.box.last(BOX_STAT, box_mark),
                  "load the gateway firmware of this branch")
        self.simulate()
        self.need("CAN", "the box hears the car",
                  lambda: (m := self.box.last(BOX_STAT, box_mark)) and m[2] == "up",
                  "check CANH, CANL and GND between the boards, and CHAKA_CAN_MODE=0 in both")

        def address():
            self.box.type("ip")
            time.sleep(0.5)
            return self.box.last(r"^ip ([\d.]+) port \d+ wifi up", box_mark)

        self.need("Wi-Fi", "the box has an address", address, "check secrets.h and that the network is 2.4 GHz", 60)
        self.ip = address()[1]
        print("== QNX (it takes about a minute)", flush=True)
        self.qnx = Qnx()
        self.qnx.start(f"chaka_bridge {self.ip}")
        self.need("bridge", "link up between QNX and the box",
                  lambda: self.status("link: up") and (m := self.box.last(BOX_STAT, box_mark)) and m[1] == "up",
                  "the computer and the box must be on the same network, with no firewall between them", 30)

    def cases(self):
        print("== the bus is a path in QNX")
        self.expect("no guard yet", "UNSURE", "no fresh decision", NO_DECISION, word="DRIVER", ask_qnx=False)
        mark = len(self.box.lines)
        self.box.type("dump")
        self.wait(lambda: self.box.last("^dump on", mark))
        self.qnx("echo 123#DEADBEEF > /dev/chaka/can")
        self.result(self.wait(lambda: self.box.last(r"^tx 123 \[4\] DE AD BE EF", mark)), "write",
                    "echo 123#DEADBEEF > /dev/chaka/can went out on the bus")
        self.box.type("dump")
        frames = self.qnx("timeout 4 grep -m 3 '^120#' /dev/chaka/can | wc -l")[1]
        self.result(frames.strip() == "3", "read", "cat /dev/chaka/can: the frames of the car")

        print("== who drives")
        self.qnx.start("takeover_guard")
        self.waits("starts")
        self.stays("starts", "nobody handed the car over: no AUTO")
        self.press("healthy")
        self.type("driver")
        self.waits("driver")
        self.type("driver")
        time.sleep(0.6)
        self.type("driver")
        self.stays("undone", "given back, and taken again by a second press within a second")
        self.press("given back")
        mark = len(self.car.lines)
        self.type("driver")
        self.when(mark, "motors", SLOWING)
        time.sleep(0.7)
        self.type("driver")
        self.waits("it rolls")
        self.stays("it rolls", "a press while the car still rolls takes it, it never gives it back")
        self.press("given back")
        mark = len(self.car.lines)
        self.type("laser 200", "ultra 210")
        self.expect("row 1", "STOP", "obstacle ahead", NOT_AUTO)
        self.stop_is("row 1", False, mark, "an obstacle")
        self.type("laser 900", "ultra 900")
        self.clear("row 1")

        print("== something fails: the car goes on and asks the person to take over")
        for name, fault, fixed, reason in (
                ("no laser", "laser off", "laser 900", "sensor missing"),
                ("no ultrasonic", "ultra off", "ultra 900", "sensor missing"),
                ("disagree", "ultra 600", "ultra 900", "sensors disagree"),
                ("unsure pilot", "conf 40", "conf 90", "low confidence"),
                ("pilot silent", "pilot off", "pilot on", "pilot silent")):
            self.warned("row 2: " + name, [fault], reason)
            self.answers("row 4", reason)
            if name == "disagree":
                self.type("driver")
                time.sleep(1)
                self.expect("pressed early", "DRIVER", "driver took over, still " + reason, NOT_AUTO)
            self.type(fixed)
            self.waits("fixed")
            if name == "disagree":
                self.stays("fixed", "a press during the fault is not kept for later")
            self.press("and back")
        mark = self.warned("row 5", ["laser off"], "sensor missing")
        self.nobody_answers("row 5", mark, "sensor missing", ", still sensor missing")
        self.type("laser 900")
        self.expect("fixed", "DRIVER", "nobody took over", NOT_AUTO)
        self.press_twice("and back")
        mark = self.warned("row 6", ["conf 40"], "low confidence")
        self.type("conf 90")
        time.sleep(2)
        self.expect("row 6", "TAKEOVER", "low confidence", RUNNING)
        self.nobody_answers("row 6", mark, "low confidence", "")
        self.press_twice("and back")
        self.type("laser off")
        self.expect("no laser", "TAKEOVER", "sensor missing", RUNNING)
        self.answers("row 4", "sensor missing")
        self.type("driver", "laser 900")
        time.sleep(0.8)  # QNX needs half a second with all fine; a second press within one second could mean "undo"
        self.press("pressed early and again")

        print("== an obstacle is not a fault, but a fault during it is")
        self.type("laser 900", "ultra 600")
        time.sleep(0.2)
        self.type("laser 250", "ultra 250")
        self.expect("it comes", "STOP", "obstacle ahead", NOT_AUTO)
        self.type("laser 900", "ultra 400")
        time.sleep(0.2)
        self.type("ultra 900")
        self.clear("it goes")
        mark = self.warned("row 8", ["conf 40"], "low confidence")
        self.type("laser 200", "ultra 210")
        self.expect("row 8", "DRIVER", "low confidence", NOT_AUTO)
        self.stop_is("row 8", False, mark, "an obstacle during the warning")
        self.type("conf 90", "laser 900", "ultra 900")
        self.waits("gone")
        self.stays("gone", "the obstacle left and the fault is fixed, and the car still needs a person")
        self.press("and back")
        self.type("ultra 200")
        self.expect("row 8", "DRIVER", "sensors disagree", NOT_AUTO)
        self.type("ultra 900")
        self.waits("fixed")
        self.press("and back")
        for name, fault, fixed, reason in (
                ("unsure pilot", "conf 40", "conf 90", "low confidence"),
                ("pilot silent", "pilot off", "pilot on", "pilot silent")):
            self.type("laser 200", "ultra 210")
            self.expect("obstacle", "STOP", "obstacle ahead", NOT_AUTO)
            self.type(fault)
            self.expect(name, "DRIVER", reason, NOT_AUTO)
            self.type(fixed)
            self.waits("fixed")
            self.type("laser 900", "ultra 900")
            self.stays("gone", "the obstacle left, and the fault still needs a person")
            self.press("and back")

        print("== nobody is left to watch: the car stops by itself, with no warning")
        mark = len(self.car.lines)
        self.type("laser off", "ultra off")
        self.expect("row 7: blind", "DRIVER", "sensor missing", NOT_AUTO)
        self.stop_is("row 7", True, mark, "no sensor left")
        self.type("laser 900", "ultra 900")
        self.waits("fixed")
        self.press("and back")
        mark = len(self.car.lines)
        self.type("car off")
        self.expect("car silent", "DRIVER", "car silent", SILENT)
        self.stop_is("row 7", True, mark, "the car is silent")
        self.type("car on")
        self.waits("fixed")
        self.press("and back")
        mark = len(self.car.lines)
        self.type("qnx off")
        self.when(mark, "motors", SLOWING)
        self.type("laser 200", "ultra 210")
        self.when(mark, "motors", "stopped")
        moves = [(t, s) for t, w, s in self.changes(mark) if w == "motors"]
        self.result(len(moves) == 2 and moves[1][0] - moves[0][0] < SLOW_S - 0.2, "row 7",
                    "an obstacle while it slows down alone: the wheels were cut" if len(moves) == 2 else str(moves))
        self.type("laser 900", "ultra 900")
        self.expect("it stays", "UNSURE", "no fresh decision", NO_DECISION, box="DRIVER", ask_qnx=False)
        self.type("qnx on")
        self.waits("heard again")
        self.press("and back")

        print("== the car hears nothing, and QNX still hears the car")
        mark = len(self.car.lines)
        self.type("qnx off")
        self.expect("one way", "UNSURE", "no fresh decision", NO_DECISION, box="DRIVER", ask_qnx=False)
        self.stop_is("row 7", True, mark, "no decision arrives")
        text = self.qnx("cat /dev/chaka/decision")[1].split("\n")
        self.result("decision: DRIVER" in text and "car: fresh, laser 900 mm, ultrasonic 900 mm" in text, "one way",
                    "/dev/chaka/decision: DRIVER, because the car asked for it")
        self.type("qnx on")
        self.waits("heard again")
        self.press("and back")
        self.type("qnx off")
        time.sleep(1)
        self.type("qnx on")
        self.waits("one second")
        self.stays("one second", "the decisions came back by themselves, AUTO did not")
        self.press("and back")

        print("== the car restarts")
        self.reset_car("reset in AUTO")
        self.simulate()
        self.waits("it waits")
        self.press("given back")
        self.type("driver")
        self.waits("driver")
        self.reset_car("reset in DRIVER")
        self.simulate()
        self.waits("QNX remembers")
        self.press("given back")
        self.type("source sim")
        self.expect("new source", "AUTO", "path clear", WAITS)
        time.sleep(0.4)  # the wheels ran until the new source: a press before kStandStillMs takes the car instead
        self.press("given back")

        print("== one dies, the others live")
        mark = len(self.car.lines)
        self.qnx("slay -f takeover_guard")
        self.expect("guard killed", "UNSURE", "no fresh decision", NO_DECISION, ask_qnx=False)
        self.stop_is("row 7", True, mark, "no guard")
        self.result(self.status("link: up"), "bridge alive", "/dev/chaka/status: link up")
        self.qnx.start("takeover_guard")
        self.waits("guard back")
        self.press("given back")
        mark = len(self.car.lines)
        self.warned("in a warning", ["conf 40"], "low confidence")
        self.qnx("slay -f chaka_bridge")
        self.type("conf 90")
        self.expect("bridge killed", "UNSURE", "no fresh decision", NO_DECISION, box="QNX LOST", ask_qnx=False)
        self.stop_is("row 7", True, mark, "no bridge")
        text = self.qnx("cat /dev/chaka/decision")[1].split("\n")
        self.result("bridge: missing" in text and "decision: DRIVER" in text, "guard alive",
                    "/dev/chaka/decision: DRIVER, bridge missing")
        self.qnx.start(f"chaka_bridge {self.ip}")
        self.waits("bridge back")
        self.press("given back")
        mark = len(self.car.lines)
        self.box.link.power(False)
        ok = self.wait(lambda: self.status("link: down") and (m := self.car.last(MOTORS, mark)) and m[1] == NO_DECISION)
        self.result(ok and "decision: DRIVER" in self.qnx("cat /dev/chaka/decision")[1], "box off",
                    f"/dev/chaka/status: link down; QNX says DRIVER; motors {NO_DECISION}")
        self.stop_is("row 7", True, mark, "no box")
        self.box.link.power(True)
        self.wait(lambda: self.status("link: up"), 60)
        self.waits("box back")
        self.stays("box back", "the link came back by itself, AUTO did not")
        self.press("given back")

        self.by_hand()

        print("== the rule of the motors, in every second of the rehearsal")
        pairs = [(i, c, m) for i, (a, b) in enumerate(zip(self.car.lines, self.car.lines[1:]))
                 if (c := CAR_STAT.search(a)) and (m := MOTORS.search(b))]

        def pressed(i):
            """The throttle of the phone was pressed at that line, or at most two seconds before."""
            return any(a <= i and (b is None or sum(s.startswith("stat ") for s in self.car.lines[b:i]) <= 2)
                       for a, b in self.phone.drives)

        wrong, slow, ran, by_hand = None, 0, 0, 0
        for i, c, m in pairs:
            turning = m[4] != "0" or m[5] != "0"
            slow = slow + 1 if m[1] == SLOWING else 0
            ran += m[1] == RUNNING
            by_hand += m[1] == BY_HAND
            fine = (c[5] in ("AUTO", "TAKEOVER") if m[1] == RUNNING else pressed(i) if m[1] == BY_HAND
                    else slow <= 2 if slow else not turning)
            wrong = wrong or (None if fine else f"{c[0]} / {m[0]}")
        seconds = sum(line.startswith("stat ") for line in self.car.lines)  # a line nobody could read proves nothing
        wrong = wrong or (None if len(pairs) > 0.95 * seconds else f"only {len(pairs)} of {seconds} lines were readable")
        self.result(ran and by_hand and not wrong, "motors", f"{len(pairs)} seconds: {ran} driving alone, all in AUTO or "
                    f"TAKEOVER, {by_hand} by hand, all with the throttle pressed, and none turning after a gentle stop"
                    if not wrong else f"not proved that they only turn when they may: {wrong}")
        moves = [(int(m[1]), m[3]) for m in map(CAR_SAID.search, self.car.lines) if m and m[2] == "motors"]
        late = [b[0] - a[0] for a, b in zip(moves, moves[1:]) if a[1] == SLOWING and b[0] - a[0] > 1000 * SLOW_S + 100]
        self.result(not late, "motors", f"{sum(s == SLOWING for _, s in moves)} gentle stops, none longer than {SLOW_S} s")


def find_ports():
    from serial.tools import list_ports
    found, native = {}, []
    for p in list_ports.comports():
        if p.vid == NATIVE_USB:
            native.append(p.device)
            continue
        try:
            board = Board(SerialLink(p.device))
        except Exception as e:
            print(f"rehearse: {p.device} skipped: {e}")
            continue
        end = time.monotonic() + 4
        while time.monotonic() < end and not board.last("^stat "):
            time.sleep(0.1)
        if board.last("^stat bus "):
            found["box"] = p.device
        elif board.last(r"^stat (knobs|sensors|sim) "):
            found["car"] = p.device
        board.close()
    if len(found) < 2:
        raise SystemExit(f"rehearse: boards found: {found or 'none'}. Both need this firmware and a cable on their "
                         f"UART connector" + (f"; {', '.join(native)} is the other connector" if native else ""))
    print(f"rehearse: car on {found['car']}, box on {found['box']}")
    return found["car"], found["box"]


def host_board(name, can):
    return ProcessLink(LINUX + ["env", "CHAKA_NVS=firmware/host/build", f"CHAKA_CAN={can}", f"firmware/host/build/{name}"])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--car")
    ap.add_argument("--box")
    ap.add_argument("--stay", action="store_true")
    ap.add_argument("--wheels-ok", action="store_true")
    ap.add_argument("--no-boards", action="store_true")
    a = ap.parse_args()
    os.chdir(ROOT)
    if a.no_boards:
        if subprocess.run(LINUX + ["make", "-s", "-C", "firmware/host"], stdin=subprocess.DEVNULL).returncode:
            raise SystemExit("rehearse: the host build failed")
        links = host_board("test_bench", "7201:7202"), host_board("gateway", "7202:7201")
    else:
        if not a.wheels_ok:
            input("If the motors have power, they will turn. Car up on a box, wheels touching nothing? Enter to go on: ")
        links = [SerialLink(p) for p in ((a.car, a.box) if a.car and a.box else find_ports())]

    r, finished = Rehearsal(Board(links[0]), Board(links[1])), False
    try:
        r.setup()
        r.cases()
        finished = True
    except KeyboardInterrupt:
        r.failed += 1
    finally:
        try:
            r.car.reset()  # whatever happened: no typed distances, and the wheels wait for the driver
        except Exception as e:
            r.result(False, "car", f"press its RESET button, it may still drive on typed distances: {e}")
        r.phone.on = r.phone.open = False
        for board in (r.car, r.box):
            board.close()
        if r.qnx and a.stay and finished:
            input(f"QNX goes on, with the bridge to {r.ip} and the guard. The boards can be unplugged. Enter to stop it: ")
        if r.qnx:
            r.qnx.close()
    print(f"rehearse: {f'{r.failed} FAILED' if r.failed else 'ALL PASSED'}" +
          (" (no boards: the firmware ran on this computer)" if a.no_boards else ""))
    return 1 if r.failed else 0


if __name__ == "__main__":
    sys.exit(main())
