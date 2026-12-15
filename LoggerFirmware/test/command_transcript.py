#!/usr/bin/env python3
"""Record, and compare, transcripts of the logger's command interface.

This is a regression aid for work on the command processor (SerialCommand*.cpp).  It runs a fixed list of
commands against a logger, either over the USB serial port or over the WiFi web server (HTTP), and saves
what comes back.  Two transcripts (e.g., from the firmware before and after a refactor) can then be compared,
with differences that are known to be intentional marked as such.

    command_transcript.py record  --serial /dev/cu.usbserial-XXXX --out before.json [--mutating] [--with-log]
    command_transcript.py record  --http 192.168.4.1 --out before-http.json [--mutating]
    command_transcript.py compare before.json after.json
    command_transcript.py check   --serial /dev/cu.usbserial-XXXX      (new firmware only)

Safety: the list contains only commands that are harmless on both old and new firmware (in particular,
nothing that relied on the old prefix matching to do something destructive).  With --mutating, commands that
change the configuration are also run, and the original values are restored at the end (shipname, uniqueid,
mdns, speed, webserver, upload, and the IMU enable; everything else the tool does not change).
Passwords, tokens, and certificates are redacted from saved transcripts.
"""

import argparse
import difflib
import json
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

# (command, expected_difference_reason or None)
QUERIES = [
    ("help", "help text updated"), ("syntax", "help text updated"), ("version", None), ("heap", None), ("status", None),
    ("sizes", "command retired in favour of status"),
    ("catalog", None), ("filecount", None), ("time", None), ("scales", None), ("accept", None),
    ("algorithm", None), ("auth", None), ("configure", None), ("setup", None), ("uniqueid", None),
    ("shipname", None), ("mdns", None), ("ssid", None), ("password", None), ("metadata", None),
    ("pgn", None), ("lab defaults", None), ("webserver", None), ("upload", None),
    ("snapshot catalog", None), ("snapshot config", None), ("snapshot defaults", None),
    ("snapshot archive", None),
]

ERRORS = [
    ("bogus", None), ("heapx", None), ("statusx", None), ("lab", None), ("lab bogus", None),
    ("heap extra", "parameters given to a command that takes none"),
    ("status extra", "parameters given to a command that takes none"),
    ("version extra", "parameters given to a command that takes none"),
    ("verbose", "missing parameters reported by dispatcher"),
    ("verbose maybe imu", None), ("verbose on bogus", None), ("verbose on", "verbose parameters parsed as words"),
    ("led", "missing parameters reported by dispatcher"), ("led bogus", None),
    ("ledx normal", "whole-word command matching"),
    ("invert", "missing parameters reported by dispatcher"), ("invert maybe 1", None),
    ("speed", "missing parameters reported by dispatcher"), ("speed 3 9600", None), ("speed 1 100", None),
    ("speed 1 999999", None),
    ("ssid foo", None), ("password foo bar12345", "parameters of secret commands not echoed to console"), ("password ap short", "parameters of secret commands not echoed to console"), ("mdns x", None),
    ("wireless", "missing parameters reported by dispatcher"), ("wireless bogus", "newline added to message"),
    ("configure maybe", None), ("configure on bogus", None),
    ("webserver bogus", None), ("webserver on 0 0 0", "message text for non-integer parameters"), ("webserver on 1000 1 1", None),
    ("upload badspec", None), ("upload on x", None), ("auth bogus", "auth error no longer falls through into the report"),
    ("snapshot", "missing parameters reported by dispatcher"), ("snapshot bogus", None),
    ("echo", "missing parameters reported by dispatcher"), ("echo maybe", None),
    ("echoed", "whole-word command matching"),
    ("erase 99999", None), ("transfer 99999", None),
]

# Commands that change configuration (restored afterwards).  Serial-only ones are marked.
MUTATING = [
    ("shipname TESTSHIP", None), ("shipname", None), ("uniqueid TESTID", None), ("uniqueid", None),
    ("mdns testlogger", "serial confirmation message added"), ("mdns", None), ("speed 1 9600", None), ("speed 1 4800", None),
    ("webserver on 5 3 10", "serial confirmation message added"), ("webserver", None),
    ("upload example.org 443 10 60 30", "serial confirmation message added"), ("upload", None), ("upload off", "serial confirmation message added"), ("upload", None),
    ("configure off imu", "serial confirmation message added"), ("configure on imu", "serial confirmation message added"), ("configure", None),
    ("led normal", None), ("verbose on timestamper", None), ("verbose off timestamper", "serial confirmation message added"),
    ("steplog", None), ("filecount", None),
]

SERIAL_ONLY_MUTATING = [("echo off", None), ("heap", None), ("echo on", None)]

LOG_COMMANDS = [("log", None)]

# Checks of fixed behaviour, for the "check" mode.  These are only safe on the refactored firmware (some would have
# done something unintended on the original).  Each is (command, [regexes that must match the output],
# [regexes that must not match]).  Commands that change the configuration are undone by restore_commands().
CHECKS = [
    # Group 1: strict number and token parsing
    ("erase", [r"requires parameters|requires a log file number"], [r"Failed to erase"]),
    ("erase foo", [r"requires a log file number"], [r"Failed to erase"]),
    ("erase -1", [r"requires a log file number"], []),
    ("erase 1x", [r"requires a log file number"], []),
    ("erase 99999", [r"Failed to erase log file 99999"], []),
    ("transfer", [r"requires parameters|requires a log file number"], [r"Transferring"]),
    ("transfer abc", [r"requires a log file number"], [r"Transferring"]),
    ("transfer 99999", [r"does not exist|Transferring"], []),
    ("ssid ap", [r"must be in range \[1,32\]"], []),
    ("ssid", [], [r"AP SSID: ap\n"]),
    ("ssid apple x", [r"must specify 'ap' or 'station'"], []),
    ("ssid ap " + "x" * 33, [r"must be in range \[1,32\]"], []),
    ("ssid ap TEST AP", [r"INFO: WiFi SSID set"], [r"ERR"]),
    ("ssid", [r"AP SSID: TEST AP\n"], []),
    ("password ap", [r"must be in range \[8,64\]"], []),
    ("password apple secret123", [r"must specify 'ap' or 'station'"], []),
    ("password station short", [r"must be in range \[8,64\]"], []),
    ("webserver onx", [r"can be configured 'on' or 'off'"], []),
    ("webserver on 5 3", [r"non-zero integers"], []),
    ("webserver on 5 3 10 7", [r"non-zero integers"], []),
    ("webserver on a b c", [r"non-zero integers"], []),
    ("webserver on 0 3 10", [r"non-zero integers"], []),
    ("webserver on 601 3 10", [r"out of range"], []),
    ("webserver on 5 101 10", [r"out of range"], []),
    ("webserver on 5 3 61", [r"out of range"], []),
    ("webserver on 5 3 10", [], [r"ERR"]),
    ("webserver", [r"Webserver is on with connection delay 5, connection timeout 10, and 3 retries"], []),
    ("webserver off", [], [r"ERR"]),
    ("webserver", [r"Webserver is off with connection delay 5, connection timeout 10, and 3 retries"], []),
    ("invert on 3", [r"serial port must be 1 or 2"], []),
    ("invert on 0", [r"serial port must be 1 or 2"], []),
    ("invert on x", [r"serial port must be 1 or 2"], []),
    ("invert on", [r"serial port must be 1 or 2"], []),
    ("invert onx 1", [r"bad command"], []),
    ("speed 1x 9600", [r"serial channel must be in"], []),
    ("speed 3 9600", [r"serial channel must be in"], []),
    ("speed 1 96x00", [r"baud rate implausible"], []),
    ("speed 1 4800 extra", [r"baud rate implausible"], []),
    ("speed 1 4800", [r"speed set"], [r"ERR"]),
    ("configure on bridge 70000", [r"UDP bridge port is not valid"], []),
    ("configure on bridge 66000", [r"UDP bridge port is not valid"], []),
    ("configure on bridge x", [r"UDP bridge port is not valid"], []),
    ("configure on bridge 500", [r"UDP bridge port is not valid"], []),
    # Group 2: whole-word matching of keywords and sub-commands
    ("echo onx", [r"echo can be turned 'on' or 'off' only"], []),
    ("echo on x", [r"echo can be turned 'on' or 'off' only"], []),
    ("echo on", [], [r"ERR"]),
    ("configure onx imu", [r"'on' or 'off' only"], []),
    ("configure on imux", [r"logger name not recognised"], []),
    ("configure on imu extra", [r"unexpected parameters after logger name"], []),
    ("configure on bridgex 2000", [r"logger name not recognised"], []),
    ("configure off imu", [], [r"ERR"]),
    ("setup", [r'"imu": false'], []),
    ("configure on imu", [], [r"ERR"]),
    ("setup", [r'"imu": true'], []),
    ("auth tokenx abc", [r"must contain 'token' or 'cert'"], []),
    ("auth certificate abc", [r"must contain 'token' or 'cert'"], []),
    ("upload office.example.com 443 5 60 30", [], [r"ERR"]),
    ("upload", [r"with URL https://office\.example\.com:443/, connection timeout 5\.00s"], []),
    ("upload online.example.org 8443 5 60 30", [], [r"ERR"]),
    ("upload", [r"with URL https://online\.example\.org:8443/"], []),
    ("upload off", [], [r"ERR"]),
    ("upload", [r"Upload is off"], []),
    ("upload on", [], [r"ERR"]),
    ("upload", [r"Upload is on"], []),
    ("upload off", [], [r"ERR"]),
    ("upload on office.example.com 443 5 60 30", [], [r"ERR"]),
    ("upload", [r"Upload is on with URL https://office\.example\.com:443/"], []),
    ("upload off extra", [r"WARN: upload off should have no additional parameters"], []),
    ("upload", [r"Upload is off"], []),
    ("upload 1.2.3.4 443 5x 60 30", [r"malformed upload specification"], []),
    ("upload 1.2.3.4 0 5 60 30", [r"malformed upload specification"], []),
    ("upload 1.2.3.4 65536 5 60 30", [r"malformed upload specification"], []),
    ("upload 1.2.3.4 443 5 60", [r"malformed upload specification"], []),
    ("upload 1.2.3.4 443 5 60 30 extra", [r"malformed upload specification"], []),
    ("upload on 1.2.3.4 443 0 60 30", [r"malformed upload specification"], []),
    ("upload", [r"Upload is off"], []),
    # Group 3: upload authorisation
    ("auth bogus", [r"must contain 'token' or 'cert'"], [r"Upload token", r"Upload cert"]),
    ("auth token", [r"requires a value"], []),
    ("auth cert", [r"requires a value"], []),
    ("auth token TESTTOKEN", [r"Upload token: \|TESTTOKEN\|"], [r"ERR"]),
    ("auth", [r"Upload token: \|TESTTOKEN\|", r"Upload cert: "], []),
    # Group 5: behaviour fixes, and consistent confirmations
    ("mdns testlogger2", [r"INFO: mDNS responder name set"], [r"ERR"]),
    ("mdns", [r"testlogger2"], []),
    ("webserver on 5 3 10", [r"INFO: webserver configuration set"], [r"ERR"]),
    ("configure off imu", [r"INFO: logger configuration changed"], [r"ERR"]),
    ("configure on imu", [r"INFO: logger configuration changed"], [r"ERR"]),
    ("upload off", [r"INFO: upload configuration set"], [r"ERR"]),
    ("upload office.example.com 443 5 60 30", [r"INFO: upload configuration set"], [r"ERR"]),
    ("verbose on webserver", [r"INFO: verbose reporting for webserver set on"], [r"ERR"]),
    ("verbose off webserver", [r"INFO: verbose reporting for webserver set off"], [r"ERR"]),
    ("verbose on", [r"verbose subsystem \|\| not recognised"], []),
    ("wireless bogus", [r"wireless management command not recognised\.\n"], []),
    ("led bogus", [r"LED status command not recognised\."], []),
    # Group 6: input handling, and secrets
    ("password apple secret123", [r'Found console command: "password <parameters not shown>"'],
     [r'Found console command: "password apple']),
    ("auth bogus abc", [r'Found console command: "auth <parameters not shown>"'], [r'Found console command: "auth bogus']),
    ("setup {bad json", [r'Found console command: "setup <parameters not shown>"', r"Error accepting configuration"], []),
    ("heap", [r'Found console command: "heap"'], []),
    ("heap " + "x" * 1100, [r"command too long"], [r"Found console command"]),
    ("heap", [r"Current Heap"], []),
    # Group 4: retired commands, and help text
    ("sizes", [r"command not recognised"], []),
    ("webserver debug on", [r"can be configured 'on' or 'off'"], []),
    ("help", [r"\n  catalog +Report", r"verbose on\|off nmea0183\|nmea2000\|gnss\|imu\|webserver\|timestamper",
              r"invert on\|off 1\|2", r"auto-uploaded", r"webserver on\|off \[delay retries timeout\]",
              r"configure \[on\|off nmea2000"],
     [r"\n  sizes ", r"reties", r"auto-updated", r"passthrough"]),
]

# Checks that change the stored lists (algorithms); only run if those lists are empty to start with
STORE_CHECKS = [
    ("algorithm nonexistent x", [], [r"ERR"]),
    ("algorithm", [r'"count": 1', r"nonexistent"], []),
    ("algorithm none extra", [r"takes no parameters"], []),
    ("algorithm", [r'"count": 1'], []),
    ("algorithm none", [r'"count": 0'], []),
    ("algorithm", [r'"count": 0'], []),
]

SECRET_JSON = re.compile(r'("[^"]*(?:pass|token|cert|psk|secret)[^"]*"\s*:\s*)"(?:[^"\\]|\\.)*"', re.I)
SECRET_LINE = re.compile(r'^(WiFi (?:AP|Station) Password: ).*$', re.M)
SECRET_PIPED = re.compile(r'(Upload (?:token|cert): \|).*?(\|$)', re.S | re.M)


def redact(text):
    text = SECRET_JSON.sub(r'\1"<redacted>"', text)
    text = SECRET_LINE.sub(r'\1<redacted>', text)
    return SECRET_PIPED.sub(r'\1<redacted>\2', text)


# ---------------------------------------------------------------------------------------------
# Command channels

class SerialChannel:
    def __init__(self, port, baud, idle, longest, chunk, settle):
        import serial  # pyserial
        self.idle, self.longest, self.chunk = idle, longest, chunk
        self.ser = serial.Serial()
        self.ser.port, self.ser.baudrate, self.ser.timeout = port, baud, 0.05
        self.ser.dtr = False    # try to avoid resetting the board when the port is opened
        self.ser.rts = False
        self.ser.open()
        time.sleep(settle)
        self._drain(0.5)

    def _drain(self, quiet):
        last = time.time()
        data = b''
        while time.time() - last < quiet:
            d = self.ser.read(4096)
            if d:
                data += d
                last = time.time()
        return data

    def run(self, cmd):
        self._drain(0.1)
        payload = (cmd + "\n").encode()
        for i in range(0, len(payload), self.chunk):
            self.ser.write(payload[i:i + self.chunk])
            self.ser.flush()
            time.sleep(0.02)
        start = last = time.time()
        data = b''
        while time.time() - start < self.longest and time.time() - last < self.idle:
            d = self.ser.read(4096)
            if d:
                data += d
                last = time.time()
        text = data.decode('utf-8', errors='replace').replace('\r\n', '\n').replace('\r', '\n')
        return {"output": text}

    def close(self):
        self.ser.close()


class HTTPChannel:
    def __init__(self, host, timeout):
        self.base = host if host.startswith("http") else "http://" + host
        self.timeout = timeout

    def run(self, cmd):
        body = urllib.parse.urlencode({"command": cmd}).encode()
        try:
            with urllib.request.urlopen(urllib.request.Request(self.base + "/command", data=body),
                                        timeout=5) as r:
                cid = json.loads(r.read())["id"]
        except (urllib.error.URLError, KeyError, ValueError) as e:
            return {"status": None, "output": "TRANSPORT ERROR: %s" % e}
        deadline = time.time() + self.timeout
        delay = 0.05
        while time.time() < deadline:
            time.sleep(delay)
            delay = min(delay * 1.5, 0.5)
            try:
                with urllib.request.urlopen(self.base + "/results?id=%d" % cid, timeout=5) as r:
                    status, text = r.status, r.read().decode('utf-8', errors='replace')
            except urllib.error.HTTPError as e:
                status, text = e.code, e.read().decode('utf-8', errors='replace')
            if status != 202:
                try:
                    text = json.dumps(json.loads(text), indent=1, sort_keys=True)
                except ValueError:
                    pass
                return {"status": status, "output": text}
        return {"status": None, "output": "TIMEOUT waiting for result"}

    def close(self):
        pass


# ---------------------------------------------------------------------------------------------

def extract_json(text):
    """Pull the first complete JSON object out of (possibly noisy) serial output"""
    start = text.find('{')
    while start >= 0:
        depth = 0
        for i in range(start, len(text)):
            depth += (text[i] == '{') - (text[i] == '}')
            if depth == 0:
                try:
                    return json.loads(text[start:i + 1])
                except ValueError:
                    break
        start = text.find('{', start + 1)
    return None


def restore_commands(b):
    """Commands that return everything the mutating tier changes to the values in the backup \
(the full configuration is too long to send back with "setup" over a serial command line)."""
    en, st, up = b["enable"], b["wifi"]["station"], b["upload"]
    onoff = lambda flag: "on" if flag else "off"
    return [
        "shipname " + b["shipname"],
        "uniqueid " + b["uniqueID"],
        *(["auth token " + b["upload"]["token"]] if 0 < len(b["upload"]["token"]) <= 200 else []),
        *["ssid %s %s" % (k, v) for k, v in b["wifi"]["ssids"].items() if 1 <= len(v) <= 32],
        "mdns " + st["mdns"],
        "speed 1 %d" % b["baudrate"]["port1"],
        "webserver %s %d %d %d" % (onoff(en["webserver"]), st["delay"], st["retries"], st["timeout"]),
        "upload %s %d %g %g %g" % (up["server"], up["port"], up["timeout"], up["interval"], up["duration"]),
        "upload " + onoff(en["upload"]),
        "configure %s imu" % onoff(en["imu"]),
    ]


def config_differences(a, b, path=""):
    """List differences between two configurations, ignoring secrets"""
    if re.search(r"pass|token|cert|psk|secret", path, re.I):
        return []
    if isinstance(a, dict) and isinstance(b, dict):
        return [d for k in sorted(set(a) | set(b))
                for d in config_differences(a.get(k), b.get(k), path + "/" + k)]
    return [] if a == b else ["%s: %r -> %r" % (path, a, b)]


def run_checks(args):
    chan = SerialChannel(args.serial, args.baud, args.idle, args.max, args.chunk, args.settle)
    backup = extract_json(chan.run("setup")["output"])
    if backup is None:
        sys.exit("Could not read the current configuration to back it up; not running checks.")
    failures = 0
    checks = list(CHECKS)
    if all(re.search(r'"count": 0', chan.run(q)["output"]) for q in ("algorithm",)):
        checks += STORE_CHECKS
    else:
        print("Skipping checks that change the algorithm list: it is not empty.")
    try:
        for cmd, must, mustnot in checks:
            out = chan.run(cmd)["output"]
            problems = ["missing /%s/" % r for r in must if not re.search(r, out)]
            problems += ["unexpected /%s/" % r for r in mustnot if re.search(r, out)]
            print("%-4s %s" % ("FAIL" if problems else "ok", cmd[:60]))
            if problems:
                failures += 1
                for p in problems:
                    print("       " + p)
                print("       output: " + redact(out).strip().replace("\n", "\n               "))
    finally:
        for cmd in restore_commands(backup):
            chan.run(cmd)
        diffs = config_differences(backup, extract_json(chan.run("setup")["output"]))
        print("Restored configuration: %s" % ("verified" if not diffs else "MISMATCH, check manually!"))
        for d in diffs:
            print("   " + d)
        token = backup["upload"]["token"]
        if token != "NOTSET":
            print("Restored upload token: %s" % ("verified" if "|%s|" % token in chan.run("auth")["output"]
                                                  else "MISMATCH, check manually!"))
        chan.close()
    print("\n%d of %d checks failed" % (failures, len(checks)))
    return 1 if failures else 0


def record(args):
    if args.serial:
        chan = SerialChannel(args.serial, args.baud, args.idle, args.max, args.chunk, args.settle)
    else:
        chan = HTTPChannel(args.http, args.max)
    commands = QUERIES + ERRORS
    if args.with_log:
        commands = commands + LOG_COMMANDS
    backup = None
    if args.mutating:
        backup = extract_json(chan.run("setup")["output"])
        if backup is None:
            sys.exit("Could not read the current configuration to back it up; not running mutating commands.")
        print("Backed up configuration.")
        commands = commands + MUTATING + (SERIAL_ONLY_MUTATING if args.serial else [])
    results = []
    try:
        for cmd, expected in commands:
            r = chan.run(cmd)
            r["command"] = cmd
            r["output"] = redact(r["output"])
            results.append(r)
            print("%-40s %s" % (cmd, ("HTTP %s " % r["status"] if "status" in r else "") +
                                 "%d chars" % len(r["output"])))
    finally:
        if backup is not None:
            for cmd in restore_commands(backup):
                chan.run(cmd)
            diffs = config_differences(backup, extract_json(chan.run("setup")["output"]))
            print("Restored configuration: %s" % ("verified" if not diffs else "MISMATCH, check manually!"))
            for d in diffs:
                print("   " + d)
        chan.close()
    json.dump({"channel": "serial" if args.serial else "http", "results": results}, open(args.out, "w"), indent=1)
    print("Saved %d transcripts to %s" % (len(results), args.out))


# Values that legitimately change from run to run
VOLATILE = [
    (re.compile(r'(heap free = |delta = )-?\d+'), r'\1N'),
    (re.compile(r'(Current Heap: )\d+ B total, free: \d+ B, low-water: \d+ B, biggest chunk: \d+ B'),
     r'\1N B total, free: N B, low-water: N B, biggest chunk: N B'),
    (re.compile(r'(Elapsed time count )\d+'), r'\1N'),
    (re.compile(r'(Unix timestamp )[\d.]+( s \()[^)]*\)'), r'\1N\2D)'),
    (re.compile(r'^\d+$', re.M), 'N'),                      # e.g., file counts
    (re.compile(r'(Log Number: )\d+'), r'\1N'),
    (re.compile(r'raw\d+\.wbl'), 'rawN.wbl'),
    (re.compile(r'"(?:[^"]*(?:time|elapsed|uptime|heap|free|rate|cycle|millis|rssi|count)[^"]*)"\s*:\s*[-\d.]+',
                re.I), lambda m: re.sub(r'[-\d.]+$', 'N', m.group(0))),
    (re.compile(r'"(?:[^"]*(?:time|elapsed|uptime|date)[^"]*)"\s*:\s*"[^"]*"', re.I),
     lambda m: re.sub(r':\s*"[^"]*"$', ': "T"', m.group(0))),
    (re.compile(r'Found (?:console|WiFi) command: ".*"'), lambda m: m.group(0)),
]


# Output that depends on the live data stream: compare only the structure of the JSON, not the values
STRUCTURAL = {"status", "sizes", "catalog"}
# Output that is just a stream of diagnostics or history: not compared
VOLATILE_OUTPUT = {"log", "verbose on timestamper"}


def skeleton(x):
    if isinstance(x, dict):
        return {k: skeleton(v) for k, v in x.items()}
    if isinstance(x, list):
        return sorted({json.dumps(skeleton(e), sort_keys=True) for e in x})
    if isinstance(x, bool) or x is None:
        return x
    return "num" if isinstance(x, (int, float)) else "str"


def structure(text):
    doc = extract_json(text)
    if doc is None:
        return normalise(text)
    return normalise(text[:text.index('{')]) + json.dumps(skeleton(doc), indent=1, sort_keys=True)


def normalise(text):
    for pat, rep in VOLATILE:
        text = pat.sub(rep, text)
    return text


def compare(args):
    a = json.load(open(args.before))["results"]
    b = json.load(open(args.after))["results"]
    expected = dict(QUERIES + ERRORS + MUTATING + SERIAL_ONLY_MUTATING + LOG_COMMANDS)
    am, bm = {r["command"]: r for r in a}, {r["command"]: r for r in b}
    n_same = n_expected = n_unexpected = 0
    for cmd in [r["command"] for r in a]:
        if cmd not in bm:
            print("== %s: missing from second transcript" % cmd)
            n_unexpected += 1
            continue
        ra, rb = am[cmd], bm[cmd]
        if cmd in VOLATILE_OUTPUT:
            n_same += 1
            continue
        norm = structure if cmd in STRUCTURAL else normalise
        ta, tb = norm(ra["output"]), norm(rb["output"])
        if ta == tb and ra.get("status") == rb.get("status"):
            n_same += 1
            continue
        reason = expected.get(cmd)
        tag = "EXPECTED (%s)" % reason if reason else "UNEXPECTED"
        if reason:
            n_expected += 1
        else:
            n_unexpected += 1
        print("== %s: %s" % (cmd, tag))
        if ra.get("status") != rb.get("status"):
            print("   HTTP status %s -> %s" % (ra.get("status"), rb.get("status")))
        for line in difflib.unified_diff(ta.splitlines(), tb.splitlines(), "before", "after", lineterm="", n=1):
            print("   " + line)
    print("\n%d identical, %d expected differences, %d unexpected differences" % (n_same, n_expected, n_unexpected))
    return 1 if n_unexpected else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="mode", required=True)
    rec = sub.add_parser("record", help="run the commands and save a transcript")
    g = rec.add_mutually_exclusive_group(required=True)
    g.add_argument("--serial", metavar="PORT", help="serial port of the logger")
    g.add_argument("--http", metavar="HOST", help="address[:port] of the logger's web server")
    rec.add_argument("--out", required=True)
    rec.add_argument("--baud", type=int, default=115200)
    rec.add_argument("--idle", type=float, default=0.8, help="serial: quiet time that ends a command (s)")
    rec.add_argument("--max", type=float, default=12.0, help="longest wait for a command (s)")
    rec.add_argument("--chunk", type=int, default=16, help="serial: bytes per write, to avoid overrunning the UART buffer")
    rec.add_argument("--settle", type=float, default=2.0, help="serial: wait after opening the port (s)")
    rec.add_argument("--mutating", action="store_true", help="also run commands that change (then restore) the configuration")
    rec.add_argument("--with-log", action="store_true", help="also run 'log' (can be large)")
    rec.set_defaults(fn=record)
    chk = sub.add_parser("check", help="run checks of fixed behaviour (new firmware only) over serial")
    chk.add_argument("--serial", metavar="PORT", required=True)
    chk.add_argument("--baud", type=int, default=115200)
    chk.add_argument("--idle", type=float, default=0.8)
    chk.add_argument("--max", type=float, default=12.0)
    chk.add_argument("--chunk", type=int, default=16)
    chk.add_argument("--settle", type=float, default=2.0)
    chk.set_defaults(fn=run_checks)
    cmp_ = sub.add_parser("compare", help="compare two transcripts")
    cmp_.add_argument("before")
    cmp_.add_argument("after")
    cmp_.set_defaults(fn=compare)
    args = ap.parse_args()
    sys.exit(args.fn(args) or 0)


if __name__ == "__main__":
    main()
