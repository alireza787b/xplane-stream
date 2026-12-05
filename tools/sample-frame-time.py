"""Sample X-Plane frame periods through the read-only local Web API."""

import argparse
import json
import math
import statistics
import time
from urllib.parse import urlencode
from urllib.request import build_opener, ProxyHandler


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seconds", type=int, default=30)
    parser.add_argument("--port", type=int, default=8086)
    parser.add_argument("--label", required=True)
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error("--seconds must be positive")

    base = f"http://127.0.0.1:{args.port}/api/v3"
    client = build_opener(ProxyHandler({}))

    def get(path):
        with client.open(base + path, timeout=2) as response:
            return json.load(response)["data"]

    query = urlencode({"filter[name]": "sim/operation/misc/frame_rate_period"})
    dataref = get(f"/datarefs?{query}")[0]["id"]
    readings = []
    end = time.monotonic() + args.seconds
    while time.monotonic() < end:
        period = get(f"/datarefs/{dataref}/value")
        if isinstance(period, (int, float)) and math.isfinite(period) and period > 0:
            readings.append(1000 * period)
        time.sleep(0.1)
    if not readings:
        raise RuntimeError("The simulator did not report a positive frame period.")
    readings.sort()
    print(json.dumps({
        "label": args.label,
        "duration_seconds": args.seconds,
        "samples": len(readings),
        "median_ms": round(statistics.median(readings), 3),
        "p95_ms": round(readings[math.ceil(0.95 * len(readings)) - 1], 3),
    }))


if __name__ == "__main__":
    main()
