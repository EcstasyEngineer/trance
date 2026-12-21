"""Live regression for scheduled theme rotation and --mcp startup.

Usage: python tests/qa_theme_rotation.py path/to/trance.exe

Requires a desktop and GPU. Starts trance with --mcp and no --hidden, against a
temporary session of two distinguishable themes and a long forced visual. Not a
CTest test. Does not touch a session outside the temp directory.
"""

import argparse
import json
import pathlib
import re
import struct
import subprocess
import tempfile
import time


def bitmap(red, green, blue):
    # Two-by-two 24-bit BMP, rows padded to four bytes.
    pixel = bytes((blue, green, red))
    row = pixel * 2 + b"\x00\x00"
    return (b"BM" + struct.pack("<IHHI", 70, 0, 0, 54)
            + struct.pack("<IIIHHIIIIII", 40, 2, 2, 1, 24, 0, 16, 2835, 2835, 0, 0)
            + row * 2)


def session_text():
    session = {
        "format": "trance-session",
        "format_version": 1,
        "theme_scan_root": {"dir": ".", "auto_rescan": False},
        "first_playlist_item": "test",
        "playlist": {"test": {"standard": {"program": "test"}}},
        "program_map": {"test": {
            "enabled_theme": [
                {"theme_name": "red", "random_weight": 1},
                {"theme_name": "blue", "random_weight": 1},
            ],
            "visual_type": [{"type": "parallel", "random_weight": 1}],
            "global_fps": 60,
            "theme_rotation_seconds": 1,
        }},
        "theme_map": {
            "red": {"image_path": ["red.bmp"]},
            "blue": {"image_path": ["blue.bmp"]},
        },
    }
    return json.dumps(session)


def start(exe, root, extra):
    stdout_path, stderr_path = root / "stdout.log", root / "stderr.log"
    stdout = stdout_path.open("w", encoding="utf-8")
    stderr = stderr_path.open("w", encoding="utf-8")
    proc = subprocess.Popen(
        [str(exe), "--mcp", *extra, str(root / "session.json"), str(root / "system.json")],
        cwd=root, stdin=subprocess.PIPE, stdout=stdout, stderr=stderr, text=True,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    return proc, stdout, stderr, stdout_path, stderr_path


def send(proc, request):
    proc.stdin.write(json.dumps(request) + "\n")
    proc.stdin.flush()


def call(proc, identifier, name, arguments=None):
    send(proc, {"jsonrpc": "2.0", "id": identifier, "method": "tools/call",
                "params": {"name": name, "arguments": arguments or {}}})


def stop(proc):
    proc.stdin.close()
    try:
        proc.wait(timeout=15)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait(timeout=5)
        raise AssertionError("player did not exit after MCP EOF")
    if proc.returncode != 0:
        raise AssertionError(f"player exit code {proc.returncode}")


def read_replies(stdout_path):
    replies = []
    for line in stdout_path.read_text(encoding="utf-8").splitlines():
        replies.append(json.loads(line))
    return replies


def tool_text(replies, identifier):
    for reply in replies:
        if reply.get("id") == identifier:
            if reply.get("result", {}).get("isError"):
                raise AssertionError(reply)
            content = reply["result"]["content"]
            return content[0]["text"] if content else ""
    raise AssertionError(f"no reply {identifier}: {replies}")


def status_field(text, key):
    token = key + "="
    start = text.find(token)
    if start < 0:
        raise AssertionError(f"{key} missing from {text}")
    start += len(token)
    end = text.find(" ", start)
    return text[start:] if end < 0 else text[start:end]


def wait_reply(stdout_path, proc, identifier, seconds):
    """Block until this tool call has been answered.

    The show seam runs after the drain that writes the reply, so the next
    command is a later iteration and sees the applied window state.
    """
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        text = stdout_path.read_text(encoding="utf-8", errors="replace")
        for line in text.splitlines():
            if not line.strip():
                continue
            reply = json.loads(line)
            if reply.get("id") != identifier:
                continue
            if reply.get("result", {}).get("isError"):
                raise AssertionError(reply)
            return reply
        if proc.poll() is not None:
            raise AssertionError(f"player exited before reply {identifier}:\n{text}")
        time.sleep(0.05)
    raise AssertionError(f"no reply {identifier}")


def rotation_in_first_hold(log):
    """The advance has to fall inside traversal 1 of the forced 1800-frame hold.

    Traversal numbers are whole tokens: #10 is not #1, and 11800f is not 1800f.
    A later traversal before that advance fails, including one that appears
    before the first #1 line.
    """
    # The director may insert "(+N traversals)" between the number and the colon.
    first = re.compile(r"pattern hold #1(?!\d)\b.*(?<!\d)1800f")
    later = re.compile(r"pattern hold #(?:[2-9]|\d{2,})(?!\d)\b")
    armed = False
    for line in log.splitlines():
        if later.search(line):
            raise AssertionError("a later traversal began before the rotation:\n" + log)
        if not armed and first.search(line):
            armed = True
            continue
        if armed and "rotation: interval=1s result=advanced" in line:
            return
    raise AssertionError("rotation was not inside the first 1800-frame hold:\n" + log)


def wait_log(stderr_path, proc, needle, seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        log = stderr_path.read_text(encoding="utf-8", errors="replace")
        if needle in log:
            return log
        if proc.poll() is not None:
            raise AssertionError(f"player exited before {needle}:\n{log}")
        time.sleep(0.05)
    log = stderr_path.read_text(encoding="utf-8", errors="replace")
    raise AssertionError(f"missing {needle}:\n{log}")


def prepare(root):
    (root / "red.bmp").write_bytes(bitmap(220, 20, 20))
    (root / "blue.bmp").write_bytes(bitmap(20, 40, 220))
    (root / "session.json").write_text(session_text(), encoding="utf-8")
    (root / "system.json").write_text(json.dumps({
        "format": "trance-system", "format_version": 1, "windowed": True,
    }), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=pathlib.Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)

    with tempfile.TemporaryDirectory(prefix="trance-rotation-qa-") as directory:
        root = pathlib.Path(directory)
        prepare(root)
        proc, stdout, stderr, stdout_path, stderr_path = start(exe, root, [])
        try:
            send(proc, {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {
                "protocolVersion": "2024-11-05", "capabilities": {},
                "clientInfo": {"name": "theme-rotation-qa", "version": "1"}}})
            # Status while still hidden: --mcp alone must be hidden and muted,
            # and the clock must not have been asked to rotate yet.
            call(proc, 2, "status")
            # 1800 frames at 60fps is 30s. A 1s rotation has to land before that
            # traversal ends. Hidden time does not count, so show first.
            call(proc, 3, "load_pattern_source", {"source":
                 "v4; parallel id hold for 1800 { image primary; }"})
            call(proc, 4, "show")
            # The reply is written before the seam. Waiting for it, then sending
            # status, puts status on a later drain.
            wait_reply(stdout_path, proc, 4, 15)
            wait_log(stderr_path, proc, "rotation: interval=1s result=advanced", 15)
            call(proc, 5, "status")
            call(proc, 6, "screenshot", {"file": str(root / "shown.png")})
            wait_reply(stdout_path, proc, 6, 15)
            deadline = time.monotonic() + 5
            while not (root / "shown.png").is_file() and time.monotonic() < deadline:
                time.sleep(0.05)
        finally:
            stdout.close()
            stderr.close()
            stop(proc)
        replies = read_replies(stdout_path)
        assert {reply["id"] for reply in replies} == {1, 2, 3, 4, 5, 6}, replies
        tool_text(replies, 3)
        hidden = tool_text(replies, 2)
        assert "hidden=on" in hidden and "muted=on" in hidden, hidden
        assert "rotation=1s" in hidden, hidden
        log = stderr_path.read_text(encoding="utf-8", errors="replace")
        rotation_in_first_hold(log)
        before = status_field(hidden, "themes")
        after = status_field(tool_text(replies, 5), "themes")
        assert before != after, f"queue did not advance\n{before}\n{after}"
        shown = tool_text(replies, 5)
        assert "hidden=off" in shown, shown
        assert "muted=off" in shown, shown
        assert (root / "shown.png").is_file(), "show did not produce a composited frame"

    with tempfile.TemporaryDirectory(prefix="trance-rotation-mute-") as directory:
        root = pathlib.Path(directory)
        prepare(root)
        proc, stdout, stderr, stdout_path, stderr_path = start(exe, root, ["--muted"])
        try:
            send(proc, {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {
                "protocolVersion": "2024-11-05", "capabilities": {},
                "clientInfo": {"name": "theme-rotation-qa", "version": "1"}}})
            call(proc, 2, "show")
            wait_reply(stdout_path, proc, 2, 15)
            call(proc, 3, "status")
            wait_reply(stdout_path, proc, 3, 15)
        finally:
            stdout.close()
            stderr.close()
            stop(proc)
        replies = read_replies(stdout_path)
        text = tool_text(replies, 3)
        assert "hidden=off" in text and "muted=on" in text, text

    print("QA OK: --mcp starts hidden and muted, rotation advances inside a long visual, "
          "show maps a frame, and --muted survives show")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
