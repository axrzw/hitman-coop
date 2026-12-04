"""A game of four without the game: the connection test hosts (--players 4) and three named bots
join, straight over UDP and then through a local relay. Each run must have all three bots in sync,
each seeing the other two, a fourth guest turned away, and one leaving while two play on.

    python -I tools/gametest/fourplayers.py <HitmanCoop-NetTest(.exe)> [results folder]

Output goes to files (a pipe that nobody reads fills up and stalls the programs writing to it).
"""

import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))


def read(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def wait_for(paths, pattern, count, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if sum(1 for p in paths if re.search(pattern, read(p), re.M)) >= count:
            return True
        time.sleep(0.5)
    return False


def run(nettest, out, name, relay_port, host_port):
    d = os.path.join(out, name)
    os.makedirs(d, exist_ok=True)
    procs, files = [], []

    def start(args, log):
        f = open(os.path.join(d, log), "w")
        files.append(f)
        p = subprocess.Popen(args, stdout=f, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        procs.append(p)
        return p

    checks = {}
    try:
        host_log = os.path.join(d, "host.log")
        if relay_port:
            start([sys.executable, "-I", os.path.join(ROOT, "server", "relay.py"), "--bind", "127.0.0.1", "--port", str(relay_port)], "relay.log")
            time.sleep(1.5)
            start([nettest, "host", str(host_port), "--relay", f"127.0.0.1:{relay_port}", "--players", "4", "--seconds", "120"], "host.log")
            if not wait_for([host_log], r"JOIN CODE:", 1, 30):
                return {"a join code": False}
            target = re.search(r"JOIN CODE:\s+([A-Z0-9]{6})", read(host_log)).group(1)
            relay = ["--relay", f"127.0.0.1:{relay_port}"]
        else:
            start([nettest, "host", str(host_port), "--relay", "none", "--players", "4", "--seconds", "120"], "host.log")
            time.sleep(2)
            target, relay = f"127.0.0.1:{host_port}", ["--relay", "none"]

        names = ["one", "two", "three"]
        logs = [os.path.join(d, f"bot-{n}.log") for n in names]
        cmds = [os.path.join(d, f"b{n}-cmd.txt") for n in names]
        for n, cmd in zip(names, cmds):
            start([nettest, "bot", target, cmd] + relay + ["--name", f"Bot-{n}"], f"bot-{n}.log")
            time.sleep(1.5)

        def send(cmd, text):
            # Written whole, then renamed: the bot reads the file as soon as it exists (and deletes
            # it), so a half-written one was read empty and the command lost.
            with open(cmd + ".tmp", "w") as f:
                f.write(text + "\n")
            os.replace(cmd + ".tmp", cmd)

        checks["three bots in sync"] = wait_for([host_log], r"^Players: 3 of 3: Bot-one, Bot-two, Bot-three$", 1, 60)
        time.sleep(6)
        seen = False
        for _ in range(4):
            for cmd in cmds:
                send(cmd, "others")
            if wait_for(logs, r"Others: 2 shown", 3, 6):
                seen = True
                break
        checks["each sees the other two"] = seen

        start([nettest, "bot", target, os.path.join(d, "bfour-cmd.txt")] + relay + ["--name", "Bot-four"], "bot-four.log")
        checks["a fourth is turned away"] = wait_for([os.path.join(d, "bot-four.log")], r"(?i)full", 1, 30)

        send(cmds[2], "quit")
        checks["one leaves, two play on"] = wait_for([host_log], r"^Players: 2 of 3: Bot-one, Bot-two$", 1, 30)
        time.sleep(3)
        send(cmds[0], "others")
        checks["the one who left is gone for the others"] = wait_for([logs[0]], r"Others: 1 shown, \d+ poses, names: Bot-two", 1, 10)
        text = "".join(read(p) for p in logs[:2])
        checks["every sync check agrees"] = re.search(r" [1-9]\d* over 5 m", text) is None and "sync check" in text
        rtts = [int(x) for x in re.findall(r"link rtt (\d+) ms", text)]
        checks["the link stays quick (rtt under 100 ms)"] = bool(rtts) and max(rtts) < 100
        print(f"  {name}: link rtt {min(rtts) if rtts else '-'}-{max(rtts) if rtts else '-'} ms; "
              + "; ".join(l.strip() for l in read(host_log).splitlines() if l.startswith("slow loop"))[:400])
        for cmd in cmds[:2]:
            send(cmd, "quit")
        time.sleep(2)
        return checks
    finally:
        for p in procs:
            if p.poll() is None:
                p.terminate()
                try:
                    p.wait(10)
                except subprocess.TimeoutExpired:
                    p.kill()
        for f in files:
            f.close()


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    nettest = os.path.abspath(sys.argv[1])
    out = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "results", "four"))
    failed = 0
    for name, relay_port, host_port in (("direct", None, 47262), ("relay", 47260, 47261)):
        for check, ok in run(nettest, out, name, relay_port, host_port).items():
            print(f"  [{'PASS' if ok else 'FAIL'}] four players, {name}: {check}", flush=True)
            failed += 0 if ok else 1
    print(f"{failed} failed (logs: {out})")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
