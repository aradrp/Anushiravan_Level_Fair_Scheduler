#!/usr/bin/env python3
import json
import socket
import sys
import time


def main() -> int:
    if len(sys.argv) < 3:
        print("Usage: send_frames.py <socketPath> <jsonFile> [delayMs]", file=sys.stderr)
        return 2

    sock_path = sys.argv[1]
    json_file = sys.argv[2]
    delay_ms = int(sys.argv[3]) if len(sys.argv) >= 4 else 0

    with open(json_file, "r", encoding="utf-8") as f:
        data = json.load(f)

    frames = data if isinstance(data, list) else [data]

    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(sock_path)

    for frame in frames:
        payload = json.dumps(frame, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
        s.sendall(payload + b"\n")
        if delay_ms > 0:
            time.sleep(delay_ms / 1000.0)

    s.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
