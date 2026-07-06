from __future__ import annotations

import asyncio
from dataclasses import dataclass
import json
from pathlib import Path
import struct
from threading import Event
from typing import Callable

from .ogg_opus import OggOpusMuxer


AUDIO_SERVICE_UUID = "8f2f0b84-4b9f-8a6c-9c3d-5e4a1f2d7b9c"
AUDIO_DATA_UUID = "8f2f0b84-4b9f-8a6d-9c3d-5e4a1f2d7b9d"
AUDIO_STATE_UUID = "8f2f0b84-4b9f-8a6e-9c3d-5e4a1f2d7b9e"
AUDIO_CTRL_UUID = "8f2f0b84-4b9f-8a6f-9c3d-5e4a1f2d7b9f"
DEVICE_CACHE_PATH = Path(".cache") / "ble_audio_device.json"


@dataclass(frozen=True)
class BleAudioProbeResult:
    name: str
    address: str
    service_found: bool
    services: list[str]
    characteristics: list[str]
    state_value: bytes | None


@dataclass(frozen=True)
class BleAdvertisement:
    name: str
    address: str
    rssi: int | None
    service_uuids: list[str]


@dataclass(frozen=True)
class BleAudioListenResult:
    name: str
    address: str
    packets: int
    frames: int
    complete_frames: int
    incomplete_frames: int
    opus_packets: int
    opus_frames: int
    opus_complete_frames: int
    opus_incomplete_frames: int
    opus_bytes: int
    opus_min_bytes: int
    opus_max_bytes: int
    samples: int
    minimum: int | None
    maximum: int | None
    mean_abs: int
    dc: int
    zero_crossings: int
    clipped: int
    state_values: list[int]


@dataclass(frozen=True)
class BleOpusRecordResult:
    name: str
    address: str
    path: Path
    opus_frames: int
    opus_packets: int
    opus_bytes: int
    opus_min_bytes: int
    opus_max_bytes: int
    total_samples: int
    duration_seconds: float
    incomplete_frames: int
    state_values: list[int]


def _format_advertisements(devices: list[BleAdvertisement]) -> str:
    if not devices:
        return "No BLE advertisements were seen."

    lines = ["Nearby BLE advertisements:"]
    for device in devices:
        name = device.name or "(no name)"
        rssi = "unknown" if device.rssi is None else str(device.rssi)
        services = ", ".join(device.service_uuids) or "-"
        lines.append(f"  {name} [{device.address}] RSSI={rssi} services={services}")
    return "\n".join(lines)


def _load_cached_address(device_name: str) -> str:
    try:
        data = json.loads(DEVICE_CACHE_PATH.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return ""
    if data.get("name") != device_name:
        return ""
    address = data.get("address")
    return address if isinstance(address, str) else ""


def _save_cached_address(device_name: str, address: str) -> None:
    try:
        DEVICE_CACHE_PATH.parent.mkdir(parents=True, exist_ok=True)
        DEVICE_CACHE_PATH.write_text(
            json.dumps({"name": device_name, "address": address}, indent=2),
            encoding="utf-8",
        )
    except OSError:
        pass


async def _resolve_device_or_address(
    device_name: str,
    timeout_seconds: float,
    address: str,
) -> object:
    from bleak import BleakScanner
    from bleak.backends.device import BLEDevice

    cached_address = address or _load_cached_address(device_name)

    if not cached_address:
        device = await BleakScanner.find_device_by_filter(
            lambda found, adv: found.name == device_name
            or adv.local_name == device_name,
            timeout=timeout_seconds,
        )
        if device is not None:
            _save_cached_address(device_name, device.address)
            return device
    else:
        device = await BleakScanner.find_device_by_filter(
            lambda found, adv: found.address.lower() == cached_address.lower()
            or found.name == device_name
            or adv.local_name == device_name,
            timeout=min(timeout_seconds, 2.0),
        )
        if device is not None:
            _save_cached_address(device_name, device.address)
            return device
        return BLEDevice(cached_address, device_name, None)

    devices = await list_ble_advertisements(timeout_seconds=3.0)
    raise RuntimeError(
        f'BLE device "{device_name}" was not found within '
        f"{timeout_seconds:.1f}s\n{_format_advertisements(devices)}"
    )


async def list_ble_advertisements(
    timeout_seconds: float = 8.0,
) -> list[BleAdvertisement]:
    try:
        from bleak import BleakScanner
    except ImportError as exc:
        raise RuntimeError(
            "bleak is required for BLE probing. Run "
            "`receiver\\venv\\Scripts\\python.exe -m pip install -r receiver\\requirements.txt`."
        ) from exc

    discovered = await BleakScanner.discover(
        timeout=timeout_seconds,
        return_adv=True,
    )
    devices: list[BleAdvertisement] = []
    for device, adv in discovered.values():
        devices.append(
            BleAdvertisement(
                name=device.name or adv.local_name or "",
                address=device.address,
                rssi=adv.rssi,
                service_uuids=sorted(str(uuid) for uuid in adv.service_uuids),
            )
        )
    return sorted(devices, key=lambda item: (item.name.lower(), item.address))


async def probe_audio_service(
    device_name: str,
    timeout_seconds: float = 8.0,
    address: str = "",
) -> BleAudioProbeResult:
    try:
        from bleak import BleakClient
        from bleak.exc import BleakError
    except ImportError as exc:
        raise RuntimeError(
            "bleak is required for BLE probing. Run "
            "`receiver\\venv\\Scripts\\python.exe -m pip install -r receiver\\requirements.txt`."
        ) from exc

    device_or_address = await _resolve_device_or_address(
        device_name,
        timeout_seconds,
        address,
    )

    client = BleakClient(device_or_address, winrt={"use_cached_services": False})
    try:
        await client.connect()
    except BleakError as exc:
        raise ConnectionError(
            f"Could not connect to {device_name}"
            f"{f' [{address}]' if address else ''}: {exc}. "
            "If the StickS3 is already connected as a HID keyboard, "
            "double-click the front button to re-advertise, then retry."
        ) from exc

    try:
        services = client.services
        service_uuids = [service.uuid for service in services]
        characteristics: list[str] = []
        state_value: bytes | None = None

        for service in services:
            for char in service.characteristics:
                characteristics.append(char.uuid)

        if AUDIO_STATE_UUID in characteristics:
            state_value = bytes(await client.read_gatt_char(AUDIO_STATE_UUID))

        result = BleAudioProbeResult(
            name=getattr(device_or_address, "name", None) or device_name,
            address=getattr(device_or_address, "address", None) or address,
            service_found=AUDIO_SERVICE_UUID in service_uuids,
            services=service_uuids,
            characteristics=characteristics,
            state_value=state_value,
        )
        if result.address:
            _save_cached_address(device_name, result.address)
        return result
    finally:
        await client.disconnect()


async def listen_audio_probe(
    device_name: str,
    timeout_seconds: float = 8.0,
    address: str = "",
    duration_seconds: float = 8.0,
    stop_on_release: bool = True,
) -> BleAudioListenResult:
    last_error: Exception | None = None
    for attempt in range(2):
        try:
            return await _listen_audio_probe_once(
                device_name=device_name,
                timeout_seconds=timeout_seconds,
                address=address,
                duration_seconds=duration_seconds,
                stop_on_release=stop_on_release,
            )
        except OSError as exc:
            last_error = exc
            if attempt == 0:
                await asyncio.sleep(0.6)
                continue
            raise ConnectionError(
                f"BLE notify setup failed after retry: {exc}. "
                "If this persists, toggle the StickS3 BLE connection once "
                "with front-button double-click and retry."
            ) from exc

    assert last_error is not None
    raise last_error


async def _listen_audio_probe_once(
    device_name: str,
    timeout_seconds: float,
    address: str,
    duration_seconds: float,
    stop_on_release: bool,
) -> BleAudioListenResult:
    try:
        from bleak import BleakClient
        from bleak.exc import BleakError
    except ImportError as exc:
        raise RuntimeError(
            "bleak is required for BLE audio listening. Run "
            "`receiver\\venv\\Scripts\\python.exe -m pip install -r receiver\\requirements.txt`."
        ) from exc

    device_or_address = await _resolve_device_or_address(
        device_name,
        timeout_seconds,
        address,
    )

    packets = 0
    samples = 0
    clipped = 0
    zero_crossings = 0
    minimum: int | None = None
    maximum: int | None = None
    abs_sum = 0
    sample_sum = 0
    previous: int | None = None
    state_values: list[int] = []
    frames_seen: set[int] = set()
    pending_frames: dict[int, set[int]] = {}
    expected_fragments: dict[int, int] = {}
    complete_frames = 0
    opus_packets = 0
    opus_frames_seen: set[int] = set()
    opus_pending_frames: dict[int, set[int]] = {}
    opus_expected_fragments: dict[int, int] = {}
    opus_frame_lengths: dict[int, int] = {}
    opus_complete_frames = 0
    opus_bytes = 0
    opus_min_bytes: int | None = None
    opus_max_bytes = 0
    recording_finished = asyncio.Event()

    def add_sample(sample: int) -> None:
        nonlocal samples, clipped, zero_crossings
        nonlocal minimum, maximum, abs_sum, sample_sum, previous

        if minimum is None or sample < minimum:
            minimum = sample
        if maximum is None or sample > maximum:
            maximum = sample
        if sample >= 32760 or sample <= -32760:
            clipped += 1
        if previous is not None and (
            (previous < 0 and sample >= 0) or (previous >= 0 and sample < 0)
        ):
            zero_crossings += 1
        previous = sample
        samples += 1
        abs_sum += abs(sample)
        sample_sum += sample

    def on_audio_data(_sender: object, data: bytearray) -> None:
        nonlocal packets, complete_frames, opus_packets, opus_complete_frames
        nonlocal opus_bytes, opus_min_bytes, opus_max_bytes

        packet = bytes(data)
        if len(packet) < 4:
            return

        if packet[0] == ord("P"):
            declared = packet[2]
            available = max(0, (len(packet) - 4) // 2)
            count = min(declared, available)
            packets += 1

            for index in range(count):
                add_sample(struct.unpack_from("<h", packet, 4 + index * 2)[0])
            return

        if packet[0] == ord("M") and len(packet) >= 8:
            frame_seq = packet[1]
            frag_index = packet[2]
            frag_count = packet[3]
            declared = packet[4]
            available = max(0, (len(packet) - 8) // 2)
            count = min(declared, available)
            packets += 1
            frames_seen.add(frame_seq)

            if frag_count > 0:
                seen = pending_frames.setdefault(frame_seq, set())
                expected_fragments[frame_seq] = frag_count
                seen.add(frag_index)
                if len(seen) >= frag_count:
                    complete_frames += 1
                    pending_frames.pop(frame_seq, None)
                    expected_fragments.pop(frame_seq, None)

            for index in range(count):
                add_sample(struct.unpack_from("<h", packet, 8 + index * 2)[0])
            return

        if packet[0] != ord("O") or len(packet) < 10:
            return

        frame_seq = packet[1]
        frag_index = packet[2]
        frag_count = packet[3]
        frag_len = packet[4] | (packet[5] << 8)
        frame_len = packet[6] | (packet[7] << 8)
        available = max(0, len(packet) - 10)
        count = min(frag_len, available)
        opus_packets += 1
        opus_frames_seen.add(frame_seq)
        opus_frame_lengths[frame_seq] = frame_len

        if frag_count > 0:
            seen = opus_pending_frames.setdefault(frame_seq, set())
            opus_expected_fragments[frame_seq] = frag_count
            seen.add(frag_index)
            if len(seen) >= frag_count:
                opus_complete_frames += 1
                opus_pending_frames.pop(frame_seq, None)
                opus_expected_fragments.pop(frame_seq, None)
                opus_bytes += frame_len
                if opus_min_bytes is None or frame_len < opus_min_bytes:
                    opus_min_bytes = frame_len
                if frame_len > opus_max_bytes:
                    opus_max_bytes = frame_len

    def on_audio_state(_sender: object, data: bytearray) -> None:
        if data:
            state = int(data[0])
            state_values.append(state)
            if stop_on_release and state == 0 and (packets > 0 or opus_packets > 0):
                recording_finished.set()

    client = BleakClient(device_or_address, winrt={"use_cached_services": False})
    try:
        await client.connect()
    except BleakError as exc:
        raise ConnectionError(
            f"Could not connect to {device_name}"
            f"{f' [{address}]' if address else ''}: {exc}. "
            "If the StickS3 is already connected as a HID keyboard, "
            "double-click the front button to re-advertise, then retry."
        ) from exc

    try:
        characteristics = {
            char.uuid
            for service in client.services
            for char in service.characteristics
        }
        if AUDIO_DATA_UUID not in characteristics:
            raise RuntimeError(f"Audio data characteristic not found: {AUDIO_DATA_UUID}")

        await client.start_notify(AUDIO_DATA_UUID, on_audio_data)
        if AUDIO_STATE_UUID in characteristics:
            await client.start_notify(AUDIO_STATE_UUID, on_audio_state)
        try:
            if stop_on_release:
                try:
                    await asyncio.wait_for(recording_finished.wait(), duration_seconds)
                except TimeoutError:
                    pass
            else:
                await asyncio.sleep(duration_seconds)
        finally:
            for characteristic_uuid in (AUDIO_DATA_UUID, AUDIO_STATE_UUID):
                if (
                    characteristic_uuid == AUDIO_STATE_UUID
                    and characteristic_uuid not in characteristics
                ):
                    continue
                try:
                    await client.stop_notify(characteristic_uuid)
                except (BleakError, OSError):
                    pass
    finally:
        await client.disconnect()

    mean_abs = int(abs_sum / samples) if samples else 0
    dc = int(sample_sum / samples) if samples else 0
    result = BleAudioListenResult(
        name=getattr(device_or_address, "name", None) or device_name,
        address=getattr(device_or_address, "address", None) or address,
        packets=packets,
        frames=len(frames_seen),
        complete_frames=complete_frames,
        incomplete_frames=len(pending_frames),
        opus_packets=opus_packets,
        opus_frames=len(opus_frames_seen),
        opus_complete_frames=opus_complete_frames,
        opus_incomplete_frames=len(opus_pending_frames),
        opus_bytes=opus_bytes,
        opus_min_bytes=opus_min_bytes or 0,
        opus_max_bytes=opus_max_bytes,
        samples=samples,
        minimum=minimum,
        maximum=maximum,
        mean_abs=mean_abs,
        dc=dc,
        zero_crossings=zero_crossings,
        clipped=clipped,
        state_values=state_values,
    )
    if result.address:
        _save_cached_address(device_name, result.address)
    return result


def probe_audio_service_sync(
    device_name: str,
    timeout_seconds: float = 8.0,
    address: str = "",
) -> BleAudioProbeResult:
    return asyncio.run(probe_audio_service(device_name, timeout_seconds, address))


def listen_audio_probe_sync(
    device_name: str,
    timeout_seconds: float = 8.0,
    address: str = "",
    duration_seconds: float = 8.0,
    stop_on_release: bool = True,
) -> BleAudioListenResult:
    return asyncio.run(
        listen_audio_probe(
            device_name=device_name,
            timeout_seconds=timeout_seconds,
            address=address,
            duration_seconds=duration_seconds,
            stop_on_release=stop_on_release,
        )
    )


async def record_opus_ogg(
    output_path: Path,
    *,
    device_name: str,
    timeout_seconds: float = 8.0,
    address: str = "",
    duration_seconds: float = 8.0,
    stop_on_release: bool = True,
    sample_rate_hz: int = 16000,
    on_ready: Callable[[], None] | None = None,
    cancel_event: Event | None = None,
) -> BleOpusRecordResult:
    try:
        from bleak import BleakClient
        from bleak.exc import BleakError
    except ImportError as exc:
        raise RuntimeError(
            "bleak is required for BLE audio recording. Run "
            "`receiver\\venv\\Scripts\\python.exe -m pip install -r receiver\\requirements.txt`."
        ) from exc

    device_or_address = await _resolve_device_or_address(
        device_name,
        timeout_seconds,
        address,
    )

    output_path = output_path.resolve()
    output_path.parent.mkdir(parents=True, exist_ok=True)

    state_values: list[int] = []
    pending_frames: dict[int, dict[int, bytes]] = {}
    expected_fragments: dict[int, int] = {}
    frame_lengths: dict[int, int] = {}
    frame_samples_by_seq: dict[int, int] = {}
    complete_frames: list[tuple[bytes, int]] = []
    opus_packets = 0
    opus_bytes = 0
    opus_min_bytes: int | None = None
    opus_max_bytes = 0
    recording_finished = asyncio.Event()

    def on_audio_data(_sender: object, data: bytearray) -> None:
        nonlocal opus_packets, opus_bytes, opus_min_bytes, opus_max_bytes

        packet = bytes(data)
        if len(packet) < 10 or packet[0] != ord("O"):
            return

        frame_seq = packet[1]
        frag_index = packet[2]
        frag_count = packet[3]
        frag_len = packet[4] | (packet[5] << 8)
        frame_len = packet[6] | (packet[7] << 8)
        frame_samples = packet[8] | (packet[9] << 8)
        payload = packet[10 : 10 + min(frag_len, max(0, len(packet) - 10))]
        if frag_count == 0 or frame_len == 0 or frame_samples == 0:
            return

        opus_packets += 1
        expected_fragments[frame_seq] = frag_count
        frame_lengths[frame_seq] = frame_len
        frame_samples_by_seq[frame_seq] = frame_samples
        pending_frames.setdefault(frame_seq, {})[frag_index] = payload

        fragments = pending_frames[frame_seq]
        if len(fragments) < frag_count:
            return

        opus_payload = b"".join(fragments[index] for index in range(frag_count))
        if len(opus_payload) != frame_len:
            return

        complete_frames.append((opus_payload, frame_samples))
        opus_bytes += frame_len
        if opus_min_bytes is None or frame_len < opus_min_bytes:
            opus_min_bytes = frame_len
        if frame_len > opus_max_bytes:
            opus_max_bytes = frame_len
        pending_frames.pop(frame_seq, None)
        expected_fragments.pop(frame_seq, None)
        frame_lengths.pop(frame_seq, None)
        frame_samples_by_seq.pop(frame_seq, None)

    def on_audio_state(_sender: object, data: bytearray) -> None:
        if data:
            state = int(data[0])
            state_values.append(state)
            if stop_on_release and state == 0 and complete_frames:
                recording_finished.set()

    client = BleakClient(device_or_address, winrt={"use_cached_services": False})
    try:
        await client.connect()
    except BleakError as exc:
        raise ConnectionError(
            f"Could not connect to {device_name}"
            f"{f' [{address}]' if address else ''}: {exc}."
        ) from exc

    try:
        characteristics = {
            char.uuid
            for service in client.services
            for char in service.characteristics
        }
        if AUDIO_DATA_UUID not in characteristics:
            raise RuntimeError(f"Audio data characteristic not found: {AUDIO_DATA_UUID}")

        await client.start_notify(AUDIO_DATA_UUID, on_audio_data)
        if AUDIO_STATE_UUID in characteristics:
            await client.start_notify(AUDIO_STATE_UUID, on_audio_state)
        if on_ready is not None:
            on_ready()
        try:
            deadline = asyncio.get_running_loop().time() + duration_seconds
            while True:
                if cancel_event is not None and cancel_event.is_set():
                    break
                if stop_on_release and recording_finished.is_set():
                    break
                if asyncio.get_running_loop().time() >= deadline:
                    break
                await asyncio.sleep(0.05)
        finally:
            for characteristic_uuid in (AUDIO_DATA_UUID, AUDIO_STATE_UUID):
                if (
                    characteristic_uuid == AUDIO_STATE_UUID
                    and characteristic_uuid not in characteristics
                ):
                    continue
                try:
                    await client.stop_notify(characteristic_uuid)
                except (BleakError, OSError):
                    pass
    finally:
        await client.disconnect()

    if cancel_event is not None and cancel_event.is_set() and not complete_frames:
        raise RuntimeError("Recording cancelled.")

    if not complete_frames:
        raise RuntimeError("No complete Opus frames were received from the device.")

    muxer = OggOpusMuxer(sample_rate_hz=sample_rate_hz, channels=1)
    total_samples = 0
    with output_path.open("wb") as handle:
        for index, (opus_payload, frame_samples) in enumerate(complete_frames):
            total_samples += frame_samples
            handle.write(
                muxer.append(
                    opus_payload,
                    frame_samples,
                    is_last=index == len(complete_frames) - 1,
                )
            )

    result = BleOpusRecordResult(
        name=getattr(device_or_address, "name", None) or device_name,
        address=getattr(device_or_address, "address", None) or address,
        path=output_path,
        opus_frames=len(complete_frames),
        opus_packets=opus_packets,
        opus_bytes=opus_bytes,
        opus_min_bytes=opus_min_bytes or 0,
        opus_max_bytes=opus_max_bytes,
        total_samples=total_samples,
        duration_seconds=total_samples / sample_rate_hz,
        incomplete_frames=len(pending_frames),
        state_values=state_values,
    )
    if result.address:
        _save_cached_address(device_name, result.address)
    return result


def record_opus_ogg_sync(
    output_path: Path,
    *,
    device_name: str,
    timeout_seconds: float = 8.0,
    address: str = "",
    duration_seconds: float = 8.0,
    stop_on_release: bool = True,
    sample_rate_hz: int = 16000,
    on_ready: Callable[[], None] | None = None,
    cancel_event: Event | None = None,
) -> BleOpusRecordResult:
    return asyncio.run(
        record_opus_ogg(
            output_path,
            device_name=device_name,
            timeout_seconds=timeout_seconds,
            address=address,
            duration_seconds=duration_seconds,
            stop_on_release=stop_on_release,
            sample_rate_hz=sample_rate_hz,
            on_ready=on_ready,
            cancel_event=cancel_event,
        )
    )


def list_ble_advertisements_sync(
    timeout_seconds: float = 8.0,
) -> list[BleAdvertisement]:
    return asyncio.run(list_ble_advertisements(timeout_seconds))
