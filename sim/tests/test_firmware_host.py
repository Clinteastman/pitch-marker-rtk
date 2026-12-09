"""End to end: the firmware core built for the PC (firmware/host) against the fake
receiver and fake caster. Skipped if that build is not there; see firmware/README.md.

The caster cuts the stream after 4 s, so this also checks the client reconnects
after a dropped connection, 5 s later and not sooner.
"""

import asyncio
import json
import sys
from pathlib import Path

import pytest

from pmsim import paths
from pmsim.caster import FakeCaster, serve as serve_caster
from pmsim.engine import Rover
from pmsim.receiver import FakeReceiver, serve as serve_receiver

BUILD = Path(__file__).resolve().parents[2] / "firmware" / "host" / "build"
EXE = BUILD / ("pmrover_host.exe" if sys.platform == "win32" else "pmrover_host")

pytestmark = pytest.mark.skipif(not EXE.exists(), reason="firmware host build not found (see firmware/README.md)")


def test_firmware_core_end_to_end():
    async def go():
        receiver = FakeReceiver(Rover(paths.rectangle(), mode="realistic", seed=2, mtu=0), summary_every=0)
        caster = FakeCaster(mounts=["TEST"], drop_after=4, icy_blank_line=True)
        rserver = await serve_receiver(receiver, "127.0.0.1", 0)
        cserver = await serve_caster(caster, "127.0.0.1", 0)
        rport = rserver.sockets[0].getsockname()[1]
        cport = cserver.sockets[0].getsockname()[1]
        try:
            proc = await asyncio.create_subprocess_exec(
                str(EXE), "--receiver", f"127.0.0.1:{rport}", "--set", "ssid=PhoneHotspot",
                "--set", "host=127.0.0.1", "--set", f"port={cport}", "--set", "mount=TEST",
                "--set", "user=someone@example.com", "--seconds", "13", "--mtu", "185",
                stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.STDOUT)
            out, _ = await asyncio.wait_for(proc.communicate(), 30)
            await asyncio.sleep(0.3)  # let the receiver read the last bytes
        finally:
            rserver.close()
            cserver.close()
        text = out.decode()
        assert proc.returncode == 0, text
        assert "someone@example.com" not in text  # the user is never printed
        result = json.loads(text.split("RESULT ", 1)[1].splitlines()[0])
        got = receiver.result()
        # every corrections byte reached the receiver intact
        assert result["ntrip_bytes"] > 5000
        assert got["rtcm_bytes"] == result["ntrip_bytes"] and got["bad_crc"] == 0 and got["frames"] == result["frames"]
        # dropped after 4 s, back 5 s later, never anything the caster calls nonsense
        tries = [c for c in caster.connections if c["result"] == "streaming"]
        assert len(tries) == 2 and caster.bad_requests == 0
        assert 4.5 <= tries[1]["at"] - tries[0]["at"] <= 10.5
        # the phone got every sentence, in notifications no bigger than MTU - 3
        assert result["phone_bad_lines"] == 0 and result["dropped_sentences"] == 0
        assert result["phone_ggas"] >= 100 and result["biggest_note"] <= 182
    asyncio.run(go())
