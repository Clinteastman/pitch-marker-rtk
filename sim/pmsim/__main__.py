"""Command line: python -m pmsim rover | mark | ntrip | sourcetable | receiver | caster | rehearse

Run from the sim/ folder. See sim/README.md.
"""

import argparse
import asyncio
import logging
import sys
import time
from datetime import datetime
from pathlib import Path

from . import caster, ntrip, paths, receiver, rehearsal, rtcm
from .engine import MODES, Rover
from .geo import Origin
from .hub import Hub

log = logging.getLogger("pmsim")
SIM_DIR = Path(__file__).resolve().parents[1]


def latlon(text):
    try:
        lat, lon = (float(v) for v in text.split(","))
    except ValueError:
        raise argparse.ArgumentTypeError("use LAT,LON in decimal degrees, e.g. 52.0,-2.0")
    return lat, lon


async def run_rover(args):
    lat, lon = args.origin
    log_file = None
    if not args.no_log:
        log_file = SIM_DIR / "logs" / f"rtcm-{datetime.now():%Y%m%d-%H%M%S}.rtcm3"
    if args.path == "walk":   # a simulated person steered by the pitch page (web/pitch.html)
        from .walker import Walker
        path = Walker(seed=args.seed)
    else:
        path = paths.by_name(args.path)
    rover = Rover(path, origin=Origin(lat, lon, args.alt), heading=args.heading,
                  speed=args.speed, mode=args.mode, noise_scale=args.noise, mtu=args.mtu,
                  seed=args.seed, rtcm_log=log_file)
    hub = Hub(rover, rate_hz=args.rate)
    log.info("rover: path=%s (%.0f m) mode=%s speed=%.1f m/s rate=%g Hz origin=%.6f,%.6f heading=%g",
             args.path, rover.path.length, args.mode, args.speed, args.rate, lat, lon, args.heading)
    if log_file:
        log.info("RTCM received will be saved to %s", log_file)

    ntrip_cfg = None
    if args.corrections == "rtk2go":
        user, password = ntrip.load_credentials()
        ntrip_cfg = {"host": args.caster, "port": args.port, "mount": args.mount,
                     "user": user, "password": password}

    runner = ble = None
    if args.transport in ("ws", "both"):
        from .ws_server import serve
        runner = await serve(hub, host=args.host, port=args.ws_port, ntrip=ntrip_cfg)
    if args.transport in ("ble", "both"):
        from .ble_winrt import BleSink, BleUnavailable
        ble = BleSink(hub)
        try:
            await ble.start()
        except BleUnavailable as e:
            if args.transport == "ble":
                raise SystemExit(f"Bluetooth failed: {e}")
            log.warning("Bluetooth failed, carrying on with WebSocket only: %s", e)
            ble = None
    try:
        await hub.run()
    finally:
        if ble:
            await ble.stop()
        if runner:
            await runner.cleanup()
        rover.close()


async def run_ntrip(args):
    user, password = ntrip.load_credentials()
    meter = rtcm.RateMeter()
    parser = rtcm.Parser()
    save = open(args.save, "wb") if args.save else None
    print(f"Connecting to {args.caster}:{args.port}/{args.mount} for {args.seconds} s ...")
    start = time.monotonic()
    try:
        async for chunk in ntrip.stream(args.caster, args.port, args.mount, user, password):
            now = time.monotonic()
            if save:
                save.write(chunk)
            for mt, _ in parser.feed(chunk):
                meter.add(mt, now)
            if now - start >= args.seconds:
                break
    finally:
        if save:
            save.close()
    elapsed = time.monotonic() - start
    print(f"\n{parser.bytes} bytes in {elapsed:.0f} s = {parser.bytes / elapsed:.0f} bytes/s"
          f" ({parser.bytes * 8 / elapsed:.0f} bit/s). {parser.frames} frames, bad CRC {parser.bad_crc},"
          f" stray bytes {parser.skipped}.")
    print(f"{'type':>6} {'count':>6} {'every':>8}  meaning")
    for mt in sorted(meter.count):
        iv = meter.interval(mt)
        print(f"{mt:>6} {meter.count[mt]:>6} {('%.1f s' % iv) if iv else '-':>8}  {MEANING.get(mt, '')}")
    ok = parser.frames > 0 and parser.bad_crc == 0
    print("\nRESULT:", "corrections look usable" if ok else "problem: no clean RTCM frames")
    return 0 if ok else 1


MEANING = {
    1004: "GPS L1/L2 observations (legacy)", 1005: "base position", 1006: "base position + height",
    1008: "antenna description", 1012: "GLONASS observations (legacy)", 1019: "GPS ephemeris",
    1020: "GLONASS ephemeris", 1033: "receiver and antenna names", 1042: "BeiDou ephemeris",
    1046: "Galileo ephemeris", 1074: "GPS MSM4", 1077: "GPS MSM7", 1084: "GLONASS MSM4",
    1087: "GLONASS MSM7", 1094: "Galileo MSM4", 1097: "Galileo MSM7", 1124: "BeiDou MSM4",
    1127: "BeiDou MSM7", 1230: "GLONASS code-phase biases",
}


async def run_sourcetable(args):
    table = await ntrip.sourcetable(args.caster, args.port)
    streams = ntrip.parse_streams(table)
    lat, lon = args.near
    for s in streams:
        s["km"] = ntrip.distance_km(lat, lon, s["lat"], s["lon"])
    streams.sort(key=lambda s: s["km"])
    print(f"{len(streams)} mountpoints. Nearest {args.count} to {lat},{lon}:")
    for s in streams[:args.count]:
        print(f"{s['km']:6.1f} km  {s['mount']:<16} {s['place']:<18} {s['systems']:<22} {s['bitrate']:>6} bit/s")
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(prog="python -m pmsim", description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-v", "--verbose", action="store_true")
    sub = ap.add_subparsers(dest="cmd", required=True)

    r = sub.add_parser("rover", help="run the fake rover")
    r.add_argument("--transport", choices=("ws", "ble", "both"), default="ws")
    r.add_argument("--path", choices=("line", "rect", "pitch", "walk"), default="rect",
                   help="walk = a simulated person who follows web/pitch.html")
    r.add_argument("--mode", choices=MODES, default="fixed")
    r.add_argument("--origin", type=latlon, default=(52.0, -2.0), help="LAT,LON of the path start")
    r.add_argument("--alt", type=float, default=50.0, help="height above sea level, metres")
    r.add_argument("--heading", type=float, default=0.0, help="compass direction of the path's y axis")
    r.add_argument("--speed", type=float, default=1.3, help="walking speed, m/s")
    r.add_argument("--rate", type=float, default=10.0, help="updates per second")
    r.add_argument("--noise", type=float, default=1.0, help="noise multiplier (0 = perfect)")
    r.add_argument("--mtu", type=int, default=247, help="fake BLE MTU for WebSocket writes (0 = no limit)")
    r.add_argument("--seed", type=int, help="random seed, for repeatable runs")
    r.add_argument("--host", default="0.0.0.0", help="WebSocket listen address")
    r.add_argument("--ws-port", type=int, default=8765)
    r.add_argument("--corrections", choices=("fake", "rtk2go"), default="fake",
                   help="what the test page's corrections feed sends")
    r.add_argument("--caster", default="rtk2go.com")
    r.add_argument("--port", type=int, default=2101)
    r.add_argument("--mount", default="Dclt")
    r.add_argument("--no-log", action="store_true", help="do not save received RTCM to sim/logs/")

    n = sub.add_parser("ntrip", help="check a real caster: RTCM message types and rates")
    n.add_argument("--caster", default="rtk2go.com")
    n.add_argument("--port", type=int, default=2101)
    n.add_argument("--mount", default="Dclt", help="mountpoint (Dclt = Kidderminster)")
    n.add_argument("--seconds", type=float, default=60)
    n.add_argument("--save", help="also save the raw RTCM to this file")

    k = sub.add_parser("mark", help="mark a whole rugby pitch with no browser and score the paint")
    k.add_argument("--modes", default="fixed,realistic,lose-fix", help="fix modes to run, comma separated")
    k.add_argument("--seed", type=int, default=1)
    k.add_argument("--heading", type=float, default=37.0, help="compass direction the pitch faces")
    k.add_argument("--length", type=float, default=100.0, help="try line to try line, metres")
    k.add_argument("--width", type=float, default=70.0)
    k.add_argument("--in-goal", type=float, default=10.0)
    k.add_argument("--wheel-offset", type=float, default=0.0, help="paint wheel this far ahead of the antenna, metres")
    k.add_argument("--wheel-side", type=float, default=0.0, help="paint wheel this far right of the antenna, metres")
    k.add_argument("--no-tip", action="store_true", help="the machine does not tip back when the front is lifted")
    k.add_argument("--json", help="also save the full results here")

    s = sub.add_parser("sourcetable", help="list a caster's mountpoints nearest a place (no login)")
    s.add_argument("--caster", default="rtk2go.com")
    s.add_argument("--port", type=int, default=2101)
    s.add_argument("--near", type=latlon, default=(52.38, -2.21))
    s.add_argument("--count", type=int, default=10)

    receiver.add_cli(sub)
    caster.add_cli(sub)
    rehearsal.add_cli(sub)

    args = ap.parse_args(argv)
    logging.basicConfig(level=logging.DEBUG if args.verbose else logging.INFO,
                        format="%(asctime)s %(message)s", datefmt="%H:%M:%S")
    if args.cmd == "mark":
        from . import markrun
        return markrun.main(args)
    fn = getattr(args, "func", None) or {"rover": run_rover, "ntrip": run_ntrip, "sourcetable": run_sourcetable}[args.cmd]
    try:
        return asyncio.run(fn(args)) or 0
    except KeyboardInterrupt:
        return 0
    except ntrip.NtripError as e:
        print(f"NTRIP: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
