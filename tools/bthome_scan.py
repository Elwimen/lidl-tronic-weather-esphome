#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = ["bleak>=1.0", "bthome-ble>=3.0"]
# ///
"""Listen for BTHome BLE sensors and print their readings.

Uses the PC's Bluetooth adapter (BlueZ on Linux, also macOS/Windows via bleak)
and bthome-ble, the parser Home Assistant's BTHome integration uses, so values
decode as Home Assistant would show them.

    uv run tools/bthome_scan.py                    # every BTHome device, one line per new reading
    uv run tools/bthome_scan.py --name Emax        # only devices whose name contains "Emax"
    uv run tools/bthome_scan.py --table            # live table, one row per device
    uv run tools/bthome_scan.py --raw              # also print the service data bytes
    uv run tools/bthome_scan.py --bindkey AA:BB:..=0123..  # encrypted device (32 hex chars)
    uv run tools/bthome_scan.py --json             # one JSON object per reading (for logging)
"""

from __future__ import annotations

import argparse
import asyncio
import json
import sys
import time
from dataclasses import dataclass, field

from bleak import BleakScanner
from bleak.backends.device import BLEDevice
from bleak.backends.scanner import AdvertisementData
from bluetooth_sensor_state_data import BluetoothServiceInfoBleak
from bthome_ble import BTHomeBluetoothDeviceData

BTHOME_UUID = "0000fcd2-0000-1000-8000-00805f9b34fb"


@dataclass
class Device:
    address: str
    name: str = ""
    rssi: int = 0
    last_seen: float = 0.0
    last_data: bytes = b""
    values: dict[str, tuple] = field(default_factory=dict)
    parser: BTHomeBluetoothDeviceData | None = None
    readings: int = 0


def fmt_value(value, unit) -> str:
    if isinstance(value, bool):
        return "on" if value else "off"
    if isinstance(value, float):
        value = f"{value:g}"
    return f"{value} {unit}" if unit else f"{value}"


def decode(dev: Device, adv: AdvertisementData, raw_device: BLEDevice) -> dict[str, tuple]:
    """Returns {entity key: (value, unit or None)}."""
    info = BluetoothServiceInfoBleak(
        name=adv.local_name or dev.name or dev.address,
        address=dev.address,
        rssi=adv.rssi,
        manufacturer_data=adv.manufacturer_data,
        service_data=adv.service_data,
        service_uuids=adv.service_uuids,
        source="local",
        device=raw_device,
        advertisement=adv,
        connectable=False,
        time=time.monotonic(),
        tx_power=adv.tx_power,
    )
    update = dev.parser.update(info)
    out: dict[str, tuple] = {}
    for key, val in update.entity_values.items():
        if key.key in ("signal_strength", "packet_id"):
            continue
        desc = update.entity_descriptions.get(key)
        unit = getattr(desc, "native_unit_of_measurement", None)
        out[key.key] = (val.native_value, getattr(unit, "value", unit))
    for key, val in update.binary_entity_values.items():
        out[key.key] = (bool(val.native_value), None)
    for key, val in update.events.items():
        out[f"event:{key.key}"] = (str(val.event_type), None)
    return out


def json_key(key: str, unit) -> str:
    """temperature + °C -> temperature_c, speed_1 + m/s -> speed_1_m_s."""
    if not unit:
        return key
    u = unit.replace("°", "").replace("/", "_").replace("%", "pct").replace(" ", "").lower()
    return f"{key}_{u}" if u else key


def render_table(devices: dict[str, Device]) -> None:
    now = time.monotonic()
    lines = ["\x1b[H\x1b[2J" + f"BTHome devices ({len(devices)})   Ctrl-C to stop", ""]
    for dev in sorted(devices.values(), key=lambda d: d.address):
        age = now - dev.last_seen
        lines.append(f"{dev.name or '?':20} {dev.address}  {dev.rssi:4d} dBm  seen {age:4.0f} s ago"
                     f"  readings {dev.readings}")
        for k, v in sorted(dev.values.items()):
            lines.append(f"    {k:22} {fmt_value(*v)}")
        lines.append("")
    sys.stdout.write("\n".join(lines) + "\n")
    sys.stdout.flush()


async def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--name", help="only devices whose name contains this (case-insensitive)")
    ap.add_argument("--address", help="only this device address")
    ap.add_argument("--bindkey", action="append", default=[],
                    help="ADDRESS=KEY for an encrypted device (32 hex chars); repeatable")
    ap.add_argument("--table", action="store_true", help="live table instead of a log")
    ap.add_argument("--raw", action="store_true", help="print the BTHome service data bytes")
    ap.add_argument("--json", action="store_true", help="one JSON object per reading")
    ap.add_argument("--every", action="store_true",
                    help="print every advertisement, not only changed data")
    ap.add_argument("--active", action="store_true",
                    help="active scanning (asks for scan responses, which carry some devices' names)")
    args = ap.parse_args()

    bindkeys: dict[str, bytes] = {}
    for item in args.bindkey:
        addr, _, key = item.partition("=")
        bindkeys[addr.upper()] = bytes.fromhex(key)

    devices: dict[str, Device] = {}

    def on_adv(raw_device: BLEDevice, adv: AdvertisementData) -> None:
        data = adv.service_data.get(BTHOME_UUID)
        if data is None:
            return
        address = raw_device.address.upper()
        if args.address and address != args.address.upper():
            return
        dev = devices.get(address)
        if dev is None:
            dev = devices[address] = Device(address, parser=BTHomeBluetoothDeviceData(bindkeys.get(address)))
        if adv.local_name:
            dev.name = adv.local_name
        if args.name and args.name.lower() not in dev.name.lower():
            return
        dev.rssi = adv.rssi
        dev.last_seen = time.monotonic()
        changed = data != dev.last_data
        dev.last_data = data
        if not changed and not args.every:
            if args.table:
                render_table(devices)
            return
        try:
            values = decode(dev, adv, raw_device)
        except Exception as exc:  # malformed packet, wrong bindkey, ...
            values = {"error": (str(exc), None)}
        if not values:
            return
        dev.values = values
        dev.readings += 1

        if args.table:
            render_table(devices)
        elif args.json:
            print(json.dumps({"time": time.strftime("%Y-%m-%dT%H:%M:%S"), "address": address,
                              "name": dev.name, "rssi": adv.rssi, "data": data.hex(),
                              **{json_key(k, u): v for k, (v, u) in values.items()}}), flush=True)
        else:
            stamp = time.strftime("%H:%M:%S")
            body = "  ".join(f"{k}={fmt_value(*v)}" for k, v in sorted(values.items()))
            print(f"{stamp} {dev.name or '?':16} {address} {adv.rssi:4d} dBm  {body}", flush=True)
            if args.raw:
                print(f"         data {data.hex(' ')}", flush=True)

    scanner = BleakScanner(on_adv, scanning_mode="active" if args.active else "passive",
                           **({} if args.active else _passive_args()))
    try:
        await scanner.start()
    except Exception:
        if args.active:
            raise
        # Passive scanning needs BlueZ's experimental features; fall back to active.
        scanner = BleakScanner(on_adv, scanning_mode="active")
        await scanner.start()
    if not args.table and not args.json:
        print("Listening for BTHome devices... Ctrl-C to stop", file=sys.stderr)
    try:
        while True:
            await asyncio.sleep(1)
    finally:
        await scanner.stop()


def _passive_args() -> dict:
    """BlueZ passive scanning needs an or_patterns filter; other backends ignore this."""
    if sys.platform != "linux":
        return {}
    from bleak.args.bluez import BlueZScannerArgs, OrPattern
    from bleak.assigned_numbers import AdvertisementDataType

    # Match the BTHome UUID (D2 FC little-endian) at the start of the service data.
    return {"bluez": BlueZScannerArgs(or_patterns=[
        OrPattern(0, AdvertisementDataType.SERVICE_DATA_UUID16, b"\xd2\xfc")])}


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
