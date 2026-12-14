#!/usr/bin/env python3
"""How an oracle is spelled, so that no tool here spells one itself.

The pattern is the suite-wide one. Every reference this library compares
against - libxml2 and expat, html5lib and parse5, Node's and CPython's codecs,
tinycss2, cssparser and csstree, Chromium and Firefox - is pinned by digest in
`containers/IMAGES`, and `command(name)` returns the argv prefix that runs one:
a `docker run` into its image, or, where a reference has a host mode, this
machine's own tool.

Three properties, in the order they matter:

  1. **It does not fail open.** A missing image, a missing engine, or a version
     that does not match its pin each raises. There is deliberately no "try the
     container, fall back to the host": a gate whose reference is not the one it
     names is worse than one that did not run, because it prints the same green
     line. Host tools have to be asked for by name.

  2. **It says which instrument answered.** `provenance()` returns the line
     every gate prints above its numbers: the versions that decide the answers
     and the SHA-256 of the driver, checked against the pin rather than trusted.

  3. **Paths mean the same thing on both sides.** The repository is mounted at
     its own host path, so a path a caller already built resolves unchanged -
     including the pinned data under `third_party/`.

Host mode reports rather than asserts, and names the pin it is not. The escape
hatch is for a machine with no container engine; the references that exist only
in their pinned images refuse it.

Modes, from GHOTI_ORACLE_MODE:

  container  (default) run the reference in its pinned image
  host                 run this machine's own tool, and print what it is
  inside               this process is itself running in the pinned html image (on a machine whose container
                       engine cannot be reached from a job run in that image): the reference is run
                       directly, the pin is asserted exactly as in container mode (the version line names the
                       driver's SHA-256 and the packages), and only the `html` and `encoding` references exist
                       in such an image

Copyright 2026 by Corey Pennycuff
"""

import atexit
import hashlib
import itertools
import json
import os
import re
import shutil
import signal
import threading
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# Two directories up, so this file has to live at <repo>/tools/oracle/.
ROOT = os.path.dirname(os.path.dirname(HERE))
IMAGES = os.path.join(HERE, "containers", "IMAGES")

MODE = os.environ.get("GHOTI_ORACLE_MODE", "container")
ENGINE = os.environ.get("GHOTI_CONTAINER_ENGINE", "docker")


class OracleUnavailable(Exception):
    """The reference cannot be reached. Never caught into a skip."""


# How to ask each reference for its version, what the answer must contain, and
# which of its lines to read. Host mode has no digest to trust, so it is asked
# here; container mode is asked too, because IMAGES is maintained by hand and a
# version field that has drifted from the image it names is a lie nothing else
# would catch. Each probe reports the versions that decide the reference's
# answers and the SHA-256 of the driver it runs.
PROBE = {
    # XML has **two** references in one image, libxml2 and expat, which share no
    # code. One digest pins both, so there is one probe; the line it prints names
    # both library versions (the ones the libraries report about themselves, which
    # decide their answers), the Debian package versions, and the driver's own
    # SHA-256.
    "xml": (["xml-driver", "--version"], "libxml2 ", None),
    # HTML has **two** references in one image, html5lib and parse5. One digest pins
    # both, so there is one probe; the line names both package versions, the Debian
    # interpreter packages and the SHA-256 of the two driver files.
    "html": (["html-driver", "--version"], "html5lib ", None),
    # CSS has **three** references in one image, tinycss2, cssparser and csstree. One digest pins all
    # three, so there is one probe; the line names the three versions, the Debian interpreter packages and
    # the SHA-256 of the driver sources.
    "css": (["css-driver", "--version"], "tinycss2 ", None),
    # The Servo `selectors` crate and its driver: the line names the two crate versions and the SHA-256 of the driver sources.
    "selectors": (["selectors-driver", "--version"], "selectors ", None),
    # The CSS property oracle: Chrome for Testing, Firefox and the two vendor drivers in one image, with one driver of ours. The line names the
    # five versions (the pin) and the SHA-256 of the driver's files, which the gate compares with the repository's.
    "cssprop": (["cssprop-driver", "--version"], "chrome ", None),
    # The current stable Chrome for Testing, pinned by browser version and
    # container digest in IMAGES.
    "chromium": (["/opt/chrome/chrome", "--version"], "Google Chrome", None),
    # The Encoding references are the **same image** as html's, asked a different question: Node (whose `TextDecoder` and
    # `TextEncoder` are the Encoding Standard's API over ICU) and CPython's codecs. What decides these answers is Node's and ICU's
    # versions, so the line names them and Python's, and the pin is that line.
    "encoding": (["sh", "-c",
                  "printf 'node %s, icu %s, python %s\\n' \"$(node -p process.version | sed 's/^v//')\""
                  " \"$(node -p process.versions.icu)\" \"$(python3 -c 'import sys; print(sys.version.split()[0])')\""],
                 "node ", None),
}


def _probe(name, default=None):
    """The PROBE entry for a pin, falling back to the base of a `-` name.

    A second pin on the same reference is spelled `<base>-<qualifier>` and asks
    the same questions of a different version, so it wants the same probe. It is
    a rule rather than one entry per pin so that a pin added to IMAGES needs
    nothing added here: a forgotten entry is a `version()` that runs a tool that
    is not in the image, gets nothing, and reports the empty string as the
    version.
    """
    if name in PROBE:
        return PROBE[name]
    if "-" in name and name.split("-", 1)[0] in PROBE:
        return PROBE[name.split("-", 1)[0]]
    return default


_pins = None
_ids = {}
_cache = {}
_pins_lock = threading.Lock()


def pins():
    """The IMAGES table: name -> (image, version, description).

    Read once, under a lock, and published only when complete: the page record asks both engines at the same time from two threads, and a table published
    while it was still being filled answered "no pin" to the thread that came second."""
    global _pins
    if _pins is not None:
        return _pins
    with _pins_lock:
        if _pins is not None:
            return _pins
        table = {}
        ids = {}
        if os.path.exists(IMAGES):
            with open(IMAGES, "r", encoding="utf-8") as handle:
                for line in handle:
                    line = line.rstrip("\n")
                    if not line.strip() or line.lstrip().startswith("#"):
                        continue
                    parts = line.split("\t")
                    if len(parts) < 3:
                        raise OracleUnavailable(
                            "containers/IMAGES: not three tab-separated fields: %r"
                            % line)
                    table[parts[0]] = (parts[1], parts[2],
                                       parts[3] if len(parts) > 3 else "")
                    # An optional fifth field, `id=sha256:<hex>`: the image ID (the digest of its config), which an image keeps when it is copied from one
                    # engine to another with save and load, where the digest of its manifest (the one in the reference) does not survive. Anything else there
                    # is refused rather than read as no ID: a misspelt ID would turn the comparison off without a word.
                    if len(parts) > 4:
                        if len(parts) > 5 or not re.fullmatch(r"id=sha256:[0-9a-f]{64}", parts[4]):
                            raise OracleUnavailable(
                                "containers/IMAGES: the fifth field is not id=sha256:<64 hex digits>: %r"
                                % line)
                        ids[parts[0]] = parts[4][len("id="):]
        _ids.clear()
        _ids.update(ids)
        _pins = table
    return _pins


def _image_id(ref):
    """The image ID of an image the engine holds, as `sha256:<hex>`, or None."""
    finished = subprocess.run([ENGINE, "image", "inspect", "--format", "{{.Id}}", ref],
                              capture_output=True, text=True)
    if finished.returncode != 0:
        return None
    got = finished.stdout.strip().splitlines()
    if not got:
        return None
    return got[0] if got[0].startswith("sha256:") else "sha256:" + got[0]


def runnable(name):
    """The reference to run for a pin: its own, or its tag when the engine holds the pinned image under another manifest.

    The reference names the manifest digest. `save` and `load` between engines (podman to docker, which is how an image gets to a build host) keep the bytes
    and the image ID and make another manifest, so the reference then names nothing there. An image that carries the pinned ID under the tag of the reference is
    the pinned image. A tag alone is never enough: the ID has to be the one the table pins."""
    table = pins()
    ref = table[name][0]
    want = _ids.get(name)
    if not want or "@" not in ref or _have_image(ref):
        return ref
    tag = ref.split("@", 1)[0]
    if _have_image(tag) and _image_id(tag) == want:
        return tag
    return ref


def _engine_ok():
    if shutil.which(ENGINE) is None:
        raise OracleUnavailable(
            "%s is not on PATH, and GHOTI_ORACLE_MODE is 'container'.\n"
            "Install it, or run with GHOTI_ORACLE_MODE=host to use this "
            "machine's own tools - which answers a different question, and "
            "says so in the line it prints." % ENGINE)


def _have_image(image):
    finished = subprocess.run([ENGINE, "image", "exists", image],
                              capture_output=True)
    if finished.returncode == 0:
        return True
    # `image exists` is podman's. Fall back to a docker-portable spelling.
    finished = subprocess.run([ENGINE, "image", "inspect", image],
                              capture_output=True)
    return finished.returncode == 0


def ensure(name):
    """Make the reference runnable, or raise saying what is missing."""
    if MODE == "host" and name.split("-", 1)[0] in ("html", "encoding", "css", "selectors"):
        # The HTML references are two packages at pinned versions that no host has installed together, and
        # a differential against whatever a host has would score a different question under the same name. The Encoding
        # references are a Node with a particular ICU and a Python, in that same image. The CSS references are three
        # parsers at pinned versions, one of them compiled.
        raise OracleUnavailable(
            "the html, encoding, css and selectors references have no host mode: they exist only in the pinned images "
            "(make oracle-images builds it)")
    if MODE == "host" and name.split("-", 1)[0] in ("chromium", "cssprop"):
        raise OracleUnavailable(
            "the Chromium sanitizer and CSS property references have no host mode: they exist only in their pinned images "
            "(make oracle-images builds it)")
    if MODE == "inside":
        if name.split("-", 1)[0] == "chromium" and os.path.exists("/opt/chrome/chrome"):
            return
        if name.split("-", 1)[0] not in ("html", "encoding") or not os.path.exists("/opt/html-oracle/DRIVER_SHA"):
            raise OracleUnavailable(
                "GHOTI_ORACLE_MODE=inside is for a process running in the pinned html image (/opt/html-oracle/DRIVER_SHA is not here, "
                "or %r is not a reference of that image)" % name)
        return
    if MODE == "host":
        binary = _probe(name, ([name], "", None))[0][0]
        if shutil.which(binary) is None:
            raise OracleUnavailable(
                "GHOTI_ORACLE_MODE=host and %s is not on PATH" % binary)
        return
    if MODE != "container":
        raise OracleUnavailable("GHOTI_ORACLE_MODE=%r is not a mode" % MODE)
    _engine_ok()
    table = pins()
    if name not in table:
        raise OracleUnavailable(
            "no pin for %r in tools/oracle/containers/IMAGES" % name)
    image = runnable(name)
    if _have_image(image):
        return
    # A built-here image cannot be pulled, and saying "pull failed" for one
    # would send the reader to the registry instead of to the Dockerfile.
    if image.startswith("localhost/"):
        raise OracleUnavailable(
            "the %s image is built here and is not present: %s\n"
            "Build it with: make oracle-images" % (name, image))
    if os.environ.get("GHOTI_ORACLE_PULL", "1") != "1":
        raise OracleUnavailable(
            "image for %s is not present and GHOTI_ORACLE_PULL is off: %s"
            % (name, image))
    sys.stderr.write("oracle: pulling %s\n" % image)
    finished = subprocess.run([ENGINE, "pull", image], capture_output=True,
                              text=True)
    if finished.returncode != 0:
        raise OracleUnavailable(
            "could not pull the pinned image for %s.\n  %s\n%s"
            % (name, image, finished.stderr.strip()))


# Ask one oracle's questions of a different pin, e.g.
#   GHOTI_ORACLE_ALIAS=<name>=<name>-<qualifier> make <gate>
# for a reference IMAGES pins at two versions: the difference between the two
# runs is a reading of what the reference's age costs.
ALIAS = dict(
    pair.split("=", 1)
    for pair in os.environ.get("GHOTI_ORACLE_ALIAS", "").split(",")
    if "=" in pair)


# A container is named, and removed when the process that started it is stopped.
#
# `docker run` is a client: when it is killed the container it started goes on running (a node
# or a browser as the container's first process does not take the signal the client forwards),
# and the `--rm` that would have removed it waits for the container to exit. A gate killed
# part-way left its containers `Up` for hours. So every container a process starts carries a
# name that begins with this process's own prefix; `run()` removes the one it started in a
# `finally`, and the process removes every container of its prefix at exit and when it is sent
# SIGTERM, SIGHUP or SIGINT (the caller that starts one with Popen, or runs one from a thread,
# is covered by that). SIGKILL cannot be caught, by anyone: a process killed that way leaves its
# containers. Every container carries labels naming its creator (pid, start time, host, tool); `python3 oracle_env.py orphans` lists those whose creator is gone and `--remove` removes them. Nothing removes
# them by itself: a container that is not provably this tool's own, from a process that is gone, is somebody's work.
_COUNTER = itertools.count(1)
_GUARDED = False
_GUARD_LOCK = threading.Lock()


def _prefix(pid=None):
    return "ghoti-oracle-%d-" % (os.getpid() if pid is None else pid)


def _container_name(name):
    return "%s%s-%d" % (_prefix(), name, next(_COUNTER))


def _engine_quietly(args):
    try:
        done = subprocess.run([ENGINE] + args, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=False)
        return done.stdout.decode("utf-8", "replace")
    except OSError:
        return ""


def remove(names):
    """Kill and remove the named containers (those that are already gone are not an error)."""
    names = [n for n in names if n]
    if names:
        _engine_quietly(["kill"] + names)
        _engine_quietly(["rm", "-f"] + names)


def reap(prefix=None):
    """Remove every container whose name begins with `prefix` (default: this process's own); returns how many were found."""
    prefix = _prefix() if prefix is None else prefix
    listed = _engine_quietly(["ps", "-a", "--filter", "name=^" + prefix, "--format", "{{.Names}}"])
    found = [l.strip() for l in listed.splitlines() if l.strip().startswith(prefix)]
    remove(found)
    return len(found)


LABEL_TOOL = "ghoti.oracle.tool"
LABEL_PID = "ghoti.oracle.pid"
LABEL_START = "ghoti.oracle.start"
LABEL_HOST = "ghoti.oracle.host"


def _start_time(pid):
    """The start time of a process in clock ticks since boot (field 22 of /proc/<pid>/stat), or None when there is no such process. With the pid it names one process: a pid is reused, the pair is not."""
    try:
        with open("/proc/%d/stat" % pid, "rb") as f:
            data = f.read().decode("utf-8", "replace")
        return int(data[data.rindex(")") + 2:].split()[19])
    except (OSError, ValueError, IndexError):
        return None


def labels():
    """The labels every container this module starts carries: the tool, the creating process (pid and start time) and the host, so that whose a container is can be read from it."""
    import socket
    return {LABEL_TOOL: "oracle_env", LABEL_PID: str(os.getpid()), LABEL_START: str(_start_time(os.getpid())), LABEL_HOST: socket.gethostname()}


def orphans(found, start_of, host):
    """The containers among `found` (name, labels) that carry this tool's labels, were made on `host`, and whose creating process, pid and start time both, is gone (`start_of(pid)` is that
    process's start time, or None). A container without the labels, one of another host or tool, one whose creator runs (or whose pid another process now holds: the start time differs
    then, and the creator is gone) is judged by the pair and by nothing else. Pure: it removes nothing."""
    out = []
    for name, lab in found:
        try:
            if lab.get(LABEL_TOOL) != "oracle_env" or lab.get(LABEL_HOST) != host:
                continue
            pid, start = int(lab[LABEL_PID]), lab[LABEL_START]
        except (KeyError, ValueError, AttributeError):
            continue
        if pid == os.getpid():
            continue
        if str(start_of(pid)) == start:
            continue   # the creator is running
        out.append(name)
    return out


def list_orphans():
    """The labelled containers of this host whose creator is gone, as (name, labels); nothing is changed."""
    import socket
    text = _engine_quietly(["ps", "-a", "--filter", "label=%s=oracle_env" % LABEL_TOOL, "--format", "json"])
    items = []
    try:
        data = json.loads(text) if text.strip().startswith("[") else [json.loads(l) for l in text.splitlines() if l.strip()]
    except ValueError:
        data = []
    for c in data:
        names = c.get("Names") or c.get("Name") or ""
        name = names[0] if isinstance(names, list) else str(names).split(",")[0]
        lab = c.get("Labels") or {}
        if isinstance(lab, str):
            lab = dict(kv.split("=", 1) for kv in lab.split(",") if "=" in kv)
        items.append((name, lab))
    return [(n, l) for n, l in items if n in set(orphans(items, _start_time, socket.gethostname()))]


def main(argv):
    """`python3 oracle_env.py orphans [--remove]`: list the containers a run killed without cleanup left (labelled by this tool, made on this host, creator pid and start time dead). They are only
    listed unless --remove is given; nothing else is ever removed by this module except the containers of its own process (reap)."""
    if len(argv) < 2 or argv[1] != "orphans" or any(a not in ("--remove",) for a in argv[2:]):
        sys.stderr.write(main.__doc__ + "\n")
        return 2
    found = list_orphans()
    for name, lab in found:
        print("%s  creator pid %s started %s on %s" % (name, lab.get(LABEL_PID), lab.get(LABEL_START), lab.get(LABEL_HOST)))
    print("%d orphaned container(s)" % len(found))
    if "--remove" in argv and found:
        remove([n for n, _ in found])
        print("removed")
    elif found:
        print("not removed: pass --remove to remove them")
    return 0


def _on_signal(number, frame):
    # At once, not only at exit: the interpreter joins a driver's other threads before it runs its exit handlers, and those threads are waiting for containers.
    reap()
    raise SystemExit(128 + number)


def guard():
    """Once per process (command() calls it; a driver that asks from threads calls it first, from its main thread, because a signal handler can only be installed there): remove this process's containers at exit, and on a termination signal remove them at once and exit (so that the `finally` blocks and the exit handler run)."""
    global _GUARDED
    if MODE != "container":
        return
    with _GUARD_LOCK:
        if _GUARDED:
            return
        _GUARDED = True
    atexit.register(reap)
    if threading.current_thread() is threading.main_thread():
        for number in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT):
            if signal.getsignal(number) in (signal.SIG_DFL, signal.default_int_handler):
                signal.signal(number, _on_signal)


def run(argv, **kwargs):
    """`subprocess.run(argv, **kwargs)` for a command() argv: when the call ends in an exception (a signal turned into an exit, a timeout, an interrupt) the container it named
    is killed and removed before the exception goes on. A call that returns has run its container to the end, and `--rm` removed it."""
    name = argv[argv.index("--name") + 1] if "--name" in argv else None
    try:
        return subprocess.run(argv, **kwargs)
    except BaseException:
        if name is not None and argv and argv[0] == ENGINE:
            remove([name])
        raise


def command(name, argv=None, scratch=None, readonly=None, env=None):
    """The argv prefix that runs `name`'s reference.

    `argv` is what to run inside, defaulting to the reference's own tool. The
    repository is bind-mounted at its own path, so any path a caller has
    already built resolves without translation - which is what lets
    a driver under `tools/oracle/` and the pinned data under `third_party/` be
    named the same way on both sides.

    `scratch` names directories the reference must be able to *write*, mounted
    at the same path. Nothing here needs one: both references answer on stdout
    and read on stdin. The parameter is kept rather than dropped so that a tool
    which later needs one fails on a path that does not exist instead of
    writing somewhere nobody reads.

    `readonly` names further paths to mount read-only at the same path.

    Everything else is closed: `--network none`, because neither reference has
    business reaching the network - the one fetch this library's oracles make is
    the UTS #46 mapping table, and it happens on the host, before the reference
    runs, precisely so that this can stay off. The tree is read-only, because a
    corpus quietly edited by the thing being compared against it is not a
    comparison.
    """
    name = ALIAS.get(name, name)
    ensure(name)
    inner = argv if argv is not None else [_probe(name, ([name],))[0][0]]
    if MODE in ("host", "inside"):
        return list(inner)
    image = runnable(name)
    guard()
    out = [ENGINE, "run", "--rm", "-i", "--name", _container_name(name)]
    for key, value in labels().items():
        out += ["--label", "%s=%s" % (key, value)]
    out += [
           "--network", "none",
           "--volume", "%s:%s:ro" % (ROOT, ROOT)]
    for path in ([readonly] if isinstance(readonly, str) else (readonly or [])):
        out += ["--volume", "%s:%s:ro" % (path, path)]
    for path in ([scratch] if isinstance(scratch, str) else (scratch or [])):
        out += ["--volume", "%s:%s:rw" % (path, path)]
    for key, value in (env or {}).items():
        out += ["--env", "%s=%s" % (key, value)]
    return out + ["--workdir", ROOT, image] + list(inner)


def version(name):
    """What the reference says it is. Runs it; the answer is cached."""
    name = ALIAS.get(name, name)
    key = ("version", name)
    if key in _cache:
        return _cache[key]
    probe, expect, select = _probe(name, ([name, "--version"], "", None))
    finished = run(command(name, probe), capture_output=True,
                              text=True)
    #
    # stdout only. `docker` on this machine is a podman shim that prints a
    # banner to stderr on every invocation, and a probe reading both streams
    # reads the banner. The same trap waits for any driver that merges them:
    # the reference's answers and the engine's chatter would interleave on one
    # stream and the extra line would be scored as a disagreement.
    #
    lines = finished.stdout.strip().splitlines()
    if select is not None:
        lines = [line for line in lines if select in line]
    text = lines[0].strip() if lines else ""
    if expect and expect not in text:
        raise OracleUnavailable(
            "%s answered %r, which does not look like a version.\n%s"
            % (name, text, reference_stderr(finished.stderr.strip())))
    _cache[key] = text
    return text


def check_pin(name):
    """Raise unless the reference's version matches containers/IMAGES.

    Container mode asserts. Host mode reports, because the escape hatch exists
    for a machine with no container engine, and that machine is exactly the one
    whose references are not the pinned ones - an assertion there
    would close the hatch for everybody it is for. What host mode does instead
    is name the pin it is not; see `provenance()`.
    """
    name = ALIAS.get(name, name)
    table = pins()
    if name not in table:
        return version(name)
    said = table[name][1]
    got = version(name)
    if MODE != "host" and said not in got:
        raise OracleUnavailable(
            "%s: IMAGES says %s and it answers %r" % (name, said, got))
    return got


# A reference's stderr, made fit to print or to record.
#
# Taken from `regex`, where it was found by the control that conversion needed
# anyway: this machine's `docker` is a shell script that prints a banner and
# execs podman, so the banner arrives on the same stream as the reference's own
# diagnostics. It reached a *committed* corpus header there. Nothing here keeps
# a reference's stderr in a committed file, so the stake is lower - but a gate
# that prints the banner in its failure message teaches a reader to ignore the
# line the real error is on.
ENGINE_NOISE = (
    "Emulate Docker CLI using podman.",
)


def mounted_driver(path):
    """A driver that is mounted from the repository and not baked into the pinned image (the image digest would move with every edit of it) is named by the SHA-256 of its file in
    the header of the answers it made: {file name: hash}."""
    with open(path, "rb") as f:
        return {os.path.basename(path): hashlib.sha256(f.read()).hexdigest()}


def driver_problems(headers, path):
    """The refusals for answers whose header does not name the driver now in the repository: `headers` is {engine: header dict} (a header with no `mounted_driver` is one an older
    run wrote, and is refused as well: its driver is not known)."""
    want = mounted_driver(path)
    problems = []
    for engine in sorted(headers):
        got = (headers[engine] or {}).get("mounted_driver")
        if got != want:
            problems.append("HEADER: the %s answers were made by %s, and the driver in the repository is %s; ask the browsers again" % (engine, json.dumps(got), json.dumps(want)))
    return problems


def reference_stderr(text):
    """A reference's stderr with the engine's lines out and paths relative.

    Both halves are no-ops in host mode on a tree that is where it was, so a
    call site does not have to know which it is talking to.
    """
    lines = [line for line in text.splitlines()
             if not any(noise in line for noise in ENGINE_NOISE)]
    return "\n".join(line.replace(ROOT + os.sep, "") for line in lines)


def decline(where, why):
    """Report a reference this gate cannot reach, and say what that means.

    Returns the exit status the gate should use: 1 under
    GHOTI_ORACLE_REQUIRED=1, otherwise 0 with the word SKIPPED and a reason.

    `oracle_run.py` calls this for a reference it could not resolve *before* the
    gate ran. A gate calls it directly for the other case: the reference
    resolved, answered its version, and only then turned out not to hold what
    this particular comparison needs. One spelling of the protocol rather than
    two, because a second one would drift - and the shape of the line is what a
    reader greps for.
    """
    gate = os.environ.get("GHOTI_ORACLE_GATE", "")
    # The per-gate opt-out, in the shape this library's other unreachable-input
    # messages use: a gate that cannot be run is dropped by name, in the
    # command, so the choice is visible rather than silent. There is
    # deliberately no global switch.
    escape = ""
    if gate:
        escape = ("\nOr drop the gate for the run, so the choice is in the "
                  "command:\n\n"
                  "  make test TEST_GATES='$(filter-out %s,$(ALL_TEST_GATES))'"
                  "\n" % gate)
    if os.environ.get("GHOTI_ORACLE_REQUIRED", "0") == "1":
        sys.stderr.write(
            "\033[0;31m### %s: the reference this gate needs is not "
            "available ###\033[0m\n%s\n%s" % (where, why, escape))
        return 1
    sys.stderr.write("SKIPPED %s\n  %s\n" % (where, why))
    return 0


def provenance(names):
    """One line naming every reference that answered, and how.

    The name printed is the one that *answered*, not the one the gate asked
    for. Under an alias those differ, and printing the requested name makes the
    line name the wrong pin. The alias is shown too, because "which gate was
    this" is the other question the line has to answer.

    In host mode the pin is printed beside the answer wherever the two differ.
    A line that says only `host, unpinned` tells a reader that no pin was
    enforced; it does not tell them that the reference which just answered is
    not the version the gate was written against.
    """
    where = "container" if MODE == "container" else "inside the pinned image" if MODE == "inside" else "host, unpinned"
    table = pins()
    parts = []
    for name in names:
        resolved = ALIAS.get(name, name)
        label = resolved if resolved == name else "%s as %s" % (resolved, name)
        got = check_pin(name)
        said = table.get(resolved, (None, None))[1]
        if MODE == "host" and said and said not in got:
            parts.append("%s %s [pin: %s]" % (label, got, said))
        else:
            parts.append("%s %s" % (label, got))
    return "oracle(%s): %s" % (where, ", ".join(parts))


if __name__ == "__main__":
    if len(sys.argv) > 1:
        sys.exit(main(sys.argv))
    # `make oracle-version`: resolve every pin and say what answered, so that
    # "are the images here and do they match" is one command rather than a gate
    # run.
    status = 0
    for pinned in sorted(pins()):
        try:
            print("%-12s %s" % (pinned, check_pin(pinned)))
        except OracleUnavailable as why:
            sys.stderr.write("%-12s UNAVAILABLE: %s\n" % (pinned, why))
            status = 1
    sys.exit(status)
