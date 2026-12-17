"""Native Windows loopback coverage for the original-seat reconnect patch."""
import argparse
import os
from pathlib import Path
import re
import socket
import subprocess
import tempfile
import time


def wait_log(path, regex, seconds=25):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if path.exists():
            match = re.search(regex, path.read_text(errors="replace"))
            if match:
                return match
        time.sleep(.08)
    raise RuntimeError(f"{path.name}: never saw {regex}")


def start(exe, args, folder, label, env=None):
    with (folder / f"{label}.stdout").open("w") as f:
        return subprocess.Popen([str(exe), *args], cwd=exe.parent, env=env,
                                stdout=f, stderr=subprocess.STDOUT,
                                creationflags=subprocess.CREATE_NO_WINDOW)


def frames(path):
    raw = path.read_bytes()
    assert raw[:8] == b"GDLL\x01\x00\x00\x00", "unexpected final-log header"
    at = 12
    mask = []
    while at < len(raw):
        lead = raw[at]
        at += 1
        mask.append(lead & 15)
        if lead & 16:
            at += 1 + raw[at].bit_count() * 18
        if lead & 32:
            at += 3 + int.from_bytes(raw[at + 1:at + 3], "little")
    assert at == len(raw), "truncated final-log record"
    first = int.from_bytes(raw[8:12], "little")
    assert first == 0
    return mask


def run(exe, relay, players, owner):
    with tempfile.TemporaryDirectory(prefix="gdl-native-resume-") as work:
        folder = Path(work)
        log = folder / "host.stdout"
        final = folder / "final.gdll"
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.bind(("127.0.0.1", 0))
            server = f"127.0.0.1:{sock.getsockname()[1]}"
        common = {key: value for key, value in os.environ.items()
                  if not key.startswith("GDL_")}
        common.update(GDL_HEADLESS="1", SDL_AUDIODRIVER="dummy", SDL_VIDEODRIVER="dummy",
                      GDL_NET_SERVER=server, GDL_NET_BIND="127.0.0.1", GDL_NET_TIMEOUT="6",
                      GDL_FRAMES="540")
        ps = []

        def play(label, profile, **specific):
            target = folder / profile
            target.mkdir(exist_ok=True)
            env = dict(common, GDL_USER_DIR=str(target), GDL_LOG=str(folder / f"{label}.log"),
                       **specific)
            p = start(exe, [], folder, label, env)
            ps.append(p)
            return p

        try:
            ps.append(start(relay, ["-listen", server], folder, "relay"))
            host = play("host", "host", GDL_NET="host-online", GDL_NET_PLAYERS=str(players),
                        GDL_NET_LOG_OUT=str(final))
            room = wait_log(log, r"hosting online: room code ([A-Z0-9]{6})")[1]
            first = play("p2", "p2", GDL_NET="join-online", GDL_NET_ROOM=room)
            wait_log(log, r"player 2 joined through the server")
            if players == 3:
                play("p3", "p3", GDL_NET="join-online", GDL_NET_ROOM=room)
            wait_log(log, rf"starting with {players} players")
            time.sleep(4)
            if first.poll() is not None:
                raise RuntimeError("original player exited before the forced timeout")
            first.kill()
            first.wait(5)
            wait_log(log, r"player 2 dropped: nothing heard for 6 s")
            play("return", "p2" if owner else "different-profile",
                 GDL_NET="join-online", GDL_NET_ROOM=room)
            if owner:
                joined = wait_log(log, r"player 2 joins at frame (\d+)")[1]
                wait_log(log, r"player 2 is in the game")
                wait_log(folder / "return.stdout", r"caught up at frame \d+: playing live")
            else:
                wait_log(log, r"server \(port 1\).*told the game has started")
            assert host.wait(35) == 0, "host did not finish its game"
            timeline = frames(final)
            assert len(timeline) > 30 and timeline[0] & 2
            transitions = [i for i in range(1, len(timeline))
                           if bool(timeline[i - 1] & 2) != bool(timeline[i] & 2)]
            assert len(transitions) == (2 if owner else 1), transitions
            if owner:
                assert transitions[1] == int(joined)
                assert len(timeline) >= int(joined) + 10
            if players == 3:
                assert all(mask & 4 for mask in timeline)
            print(f"PASS: native Windows, {players} players, "
                  f"{'original profile resumed its old seat' if owner else 'same-IP stranger refused'}, "
                  f"player 2 transitions at {transitions}", flush=True)
        except BaseException:
            print("Child exit codes:", [p.poll() for p in ps], flush=True)
            for path in sorted(folder.glob("*.stdout")):
                print(f"--- {path.name} ---")
                print("\n".join(path.read_text(errors="replace").splitlines()[-24:]))
            raise
        finally:
            for p in reversed(ps):
                if p.poll() is None:
                    p.kill()
                p.wait(5)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--relay", required=True, type=Path)
    options = parser.parse_args()
    for players, owner in ((2, True), (3, True), (3, False)):
        run(options.exe.resolve(strict=True), options.relay.resolve(strict=True), players, owner)
