"""Constants and the Status record from docs/ble-protocol.md (version 1)."""

import struct
from dataclasses import dataclass

VERSION = 1

SERVICE_UUID = "7aa4c24e-0000-468a-ae24-e8dd6aa3ac72"
NMEA_UUID = "7aa4c24e-0001-468a-ae24-e8dd6aa3ac72"
RTCM_UUID = "7aa4c24e-0002-468a-ae24-e8dd6aa3ac72"
STATUS_UUID = "7aa4c24e-0003-468a-ae24-e8dd6aa3ac72"

DEVICE_NAME = "PitchRTK-SIM"

FLAG_RTCM_RECENT = 0x01
FLAG_UART_ALIVE = 0x02
AGE_NONE = 0xFFFF

_STATUS = struct.Struct("<BBBBHIHH")
STATUS_SIZE = _STATUS.size  # 14


@dataclass
class Status:
    fix: int = 0
    sats: int = 0
    flags: int = 0
    corr_age: float = None   # seconds, or None
    rtcm_bytes: int = 0
    mtu: int = 0
    battery_mv: int = 0
    version: int = VERSION

    def pack(self):
        age = AGE_NONE if self.corr_age is None else min(int(round(self.corr_age * 10)), AGE_NONE - 1)
        return _STATUS.pack(self.version, self.fix, self.sats, self.flags, age,
                            self.rtcm_bytes & 0xFFFFFFFF, self.mtu, self.battery_mv)

    @classmethod
    def unpack(cls, data):
        if len(data) < STATUS_SIZE:
            raise ValueError(f"status record is {len(data)} bytes, need {STATUS_SIZE}")
        v, fix, sats, flags, age, nbytes, mtu, batt = _STATUS.unpack_from(data)
        return cls(fix=fix, sats=sats, flags=flags,
                   corr_age=None if age == AGE_NONE else age / 10,
                   rtcm_bytes=nbytes, mtu=mtu, battery_mv=batt, version=v)


def chunks(data, mtu):
    """Split bytes into pieces that fit one BLE packet (MTU - 3). mtu 0 = no limit."""
    if not data:
        return []
    size = len(data) if mtu == 0 else mtu - 3
    if size <= 0:
        raise ValueError("MTU too small")
    return [data[i:i + size] for i in range(0, len(data), size)]
