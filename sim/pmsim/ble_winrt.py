"""Bluetooth LE peripheral on Windows, using the WinRT GATT server API directly.

It publishes the service from docs/ble-protocol.md so Chrome on an Android
phone (or a PC) can connect with Web Bluetooth, exactly as it will to the
real ESP32-S3.

We talk to WinRT directly rather than through the `bless` library, because
bless did not install cleanly on Python 3.12 (see sim/README.md).
"""

import asyncio
import logging
import uuid

from . import protocol

log = logging.getLogger("pmsim")


class BleUnavailable(RuntimeError):
    pass


def _imports():
    try:
        from winrt.windows.devices.bluetooth import BluetoothAdapter
        from winrt.windows.devices.bluetooth.genericattributeprofile import (
            GattCharacteristicProperties, GattLocalCharacteristicParameters, GattProtectionLevel,
            GattServiceProvider, GattServiceProviderAdvertisementStatus,
            GattServiceProviderAdvertisingParameters, GattWriteOption)
        from winrt.windows.storage.streams import DataWriter
    except ImportError as e:  # not Windows, or winrt packages missing
        raise BleUnavailable(f"WinRT Bluetooth packages not available ({e}). "
                             "Use --transport ws instead.") from e
    return locals()


def _buffer(data, DataWriter):
    w = DataWriter()
    w.write_bytes(bytes(data))
    return w.detach_buffer()


class BleSink:
    """A Hub sink that sends NMEA and Status as notifications."""

    def __init__(self, hub):
        self.hub = hub
        self.w = None
        self.provider = None
        self.nmea_char = None
        self.status_char = None
        self.last_status = protocol.Status().pack()
        self.loop = None

    async def start(self, timeout=10.0):
        w = self.w = _imports()
        self.loop = asyncio.get_running_loop()

        adapter = await w["BluetoothAdapter"].get_default_async()
        if adapter is None:
            raise BleUnavailable("no Bluetooth adapter found")
        if not adapter.is_peripheral_role_supported:
            raise BleUnavailable("this Bluetooth adapter cannot act as a peripheral")

        res = await w["GattServiceProvider"].create_async(uuid.UUID(protocol.SERVICE_UUID))
        if res.error != 0:
            raise BleUnavailable(f"could not create the GATT service (error {res.error})")
        self.provider = res.service_provider
        svc = self.provider.service
        P = w["GattCharacteristicProperties"]

        async def make(uid, props, desc):
            p = w["GattLocalCharacteristicParameters"]()
            p.characteristic_properties = props
            p.read_protection_level = w["GattProtectionLevel"].PLAIN
            p.write_protection_level = w["GattProtectionLevel"].PLAIN
            p.user_description = desc
            r = await svc.create_characteristic_async(uuid.UUID(uid), p)
            if r.error != 0:
                raise BleUnavailable(f"could not create characteristic {desc} (error {r.error})")
            return r.characteristic

        self.nmea_char = await make(protocol.NMEA_UUID, P.NOTIFY, "Position (NMEA)")
        rtcm_char = await make(protocol.RTCM_UUID, P.WRITE | P.WRITE_WITHOUT_RESPONSE, "Corrections (RTCM3)")
        self.status_char = await make(protocol.STATUS_UUID, P.READ | P.NOTIFY, "Status")

        rtcm_char.add_write_requested(self._on_write)
        self.status_char.add_read_requested(self._on_read)
        self.nmea_char.add_subscribed_clients_changed(self._on_subscribers)

        started = asyncio.Event()
        outcome = {}

        def on_status(sender, args):
            outcome["status"] = args.status
            outcome["error"] = args.error
            self.loop.call_soon_threadsafe(started.set)

        self.provider.add_advertisement_status_changed(on_status)
        adv = w["GattServiceProviderAdvertisingParameters"]()
        adv.is_connectable = True
        adv.is_discoverable = True
        self.provider.start_advertising(adv)
        try:
            await asyncio.wait_for(started.wait(), timeout)
        except asyncio.TimeoutError:
            pass
        S = w["GattServiceProviderAdvertisementStatus"]
        status = self.provider.advertisement_status
        if status not in (S.STARTED, S.STARTED_WITHOUT_ALL_ADVERTISEMENT_DATA):
            self.provider.stop_advertising()
            raise BleUnavailable(
                f"Windows would not advertise the GATT service (status {status!r}, error"
                f" {outcome.get('error')!r}). Plain BLE adverts may still work: see sim/README.md.")
        log.info("Bluetooth: advertising service %s. Windows uses the PC's own name in the advert,"
                 " so pick the PC in Chrome's device list.", protocol.SERVICE_UUID)
        self.hub.add(self)

    def _on_subscribers(self, char, _args):
        clients = list(char.subscribed_clients)
        sizes = [c.session.max_pdu_size for c in clients]
        if sizes:
            self.hub.rover.mtu = min(sizes)
        log.info("Bluetooth: %d phone(s) subscribed, MTU %s", len(clients), sizes or "-")

    def _on_write(self, _char, args):
        deferral = args.get_deferral()

        async def handle():
            try:
                req = await args.get_request_async()
                data = bytes(req.value)
                self.hub.rtcm_in(data, source="ble")
                if req.option == self.w["GattWriteOption"].WRITE_WITH_RESPONSE:
                    req.respond()
            finally:
                deferral.complete()

        asyncio.run_coroutine_threadsafe(handle(), self.loop)

    def _on_read(self, _char, args):
        deferral = args.get_deferral()

        async def handle():
            try:
                req = await args.get_request_async()
                req.respond_with_value(_buffer(self.last_status, self.w["DataWriter"]))
            finally:
                deferral.complete()

        asyncio.run_coroutine_threadsafe(handle(), self.loop)

    async def _notify(self, char, data):
        clients = list(char.subscribed_clients)
        if not clients:
            return
        size = min(c.max_notification_size for c in clients) or 20
        for i in range(0, len(data), size):
            await char.notify_value_async(_buffer(data[i:i + size], self.w["DataWriter"]))

    async def send_nmea(self, data):
        await self._notify(self.nmea_char, data)

    async def send_status(self, data):
        self.last_status = data
        await self._notify(self.status_char, data)

    async def stop(self):
        if self.provider:
            self.provider.stop_advertising()
        self.hub.remove(self)
