from __future__ import annotations

import struct


class OggOpusMuxer:
    def __init__(self, sample_rate_hz: int = 16000, channels: int = 1) -> None:
        if sample_rate_hz <= 0:
            raise ValueError("sample_rate_hz must be greater than 0.")
        if channels <= 0 or channels > 255:
            raise ValueError("channels must be in the range 1..255.")

        self.sample_rate_hz = sample_rate_hz
        self.channels = channels
        self._serial = 0x5653544B
        self._sequence = 0
        self._granule_position = 0
        self._wrote_headers = False

    def append(self, opus_packet: bytes, frame_samples: int, *, is_last: bool = False) -> bytes:
        if not opus_packet:
            raise ValueError("Opus packet must not be empty.")
        if frame_samples <= 0:
            raise ValueError("frame_samples must be greater than 0.")

        output = bytearray()
        if not self._wrote_headers:
            output.extend(self._make_page(self._opus_head(), granule=0, header_type=0x02))
            output.extend(self._make_page(self._opus_tags(), granule=0, header_type=0x00))
            self._wrote_headers = True

        self._granule_position += frame_samples * 48000 // self.sample_rate_hz
        output.extend(
            self._make_page(
                opus_packet,
                granule=self._granule_position,
                header_type=0x04 if is_last else 0x00,
            )
        )
        return bytes(output)

    def finish(self) -> bytes:
        output = bytearray()
        if not self._wrote_headers:
            output.extend(self._make_page(self._opus_head(), granule=0, header_type=0x02))
            output.extend(self._make_page(self._opus_tags(), granule=0, header_type=0x00))
            self._wrote_headers = True
        output.extend(self._make_empty_page(self._granule_position, header_type=0x04))
        return bytes(output)

    def _opus_head(self) -> bytes:
        data = bytearray(b"OpusHead")
        data.append(1)
        data.append(self.channels)
        data.extend(struct.pack("<H", 312))
        data.extend(struct.pack("<I", self.sample_rate_hz))
        data.extend(struct.pack("<H", 0))
        data.append(0)
        return bytes(data)

    @staticmethod
    def _opus_tags() -> bytes:
        data = bytearray(b"OpusTags")
        vendor = b"VoiceStick"
        data.extend(struct.pack("<I", len(vendor)))
        data.extend(vendor)
        data.extend(struct.pack("<I", 0))
        return bytes(data)

    def _make_page(self, packet: bytes, *, granule: int, header_type: int) -> bytes:
        if len(packet) > 255:
            raise ValueError("This muxer expects one lacing segment per Opus packet.")
        page = bytearray()
        page.extend(b"OggS")
        page.append(0)
        page.append(header_type)
        page.extend(struct.pack("<Q", granule))
        page.extend(struct.pack("<I", self._serial))
        page.extend(struct.pack("<I", self._sequence))
        page.extend(struct.pack("<I", 0))
        page.append(1)
        page.append(len(packet))
        page.extend(packet)
        self._write_crc(page)
        self._sequence += 1
        return bytes(page)

    def _make_empty_page(self, granule: int, *, header_type: int) -> bytes:
        page = bytearray()
        page.extend(b"OggS")
        page.append(0)
        page.append(header_type)
        page.extend(struct.pack("<Q", granule))
        page.extend(struct.pack("<I", self._serial))
        page.extend(struct.pack("<I", self._sequence))
        page.extend(struct.pack("<I", 0))
        page.append(0)
        self._write_crc(page)
        self._sequence += 1
        return bytes(page)

    @staticmethod
    def _write_crc(page: bytearray) -> None:
        crc = ogg_crc(bytes(page))
        page[22:26] = struct.pack("<I", crc)


def ogg_crc(data: bytes) -> int:
    crc = 0
    for value in data:
        crc = ((crc << 8) ^ _CRC_TABLE[((crc >> 24) & 0xFF) ^ value]) & 0xFFFFFFFF
    return crc


def _make_crc_table() -> tuple[int, ...]:
    table = []
    for index in range(256):
        value = index << 24
        for _ in range(8):
            if value & 0x80000000:
                value = ((value << 1) ^ 0x04C11DB7) & 0xFFFFFFFF
            else:
                value = (value << 1) & 0xFFFFFFFF
        table.append(value)
    return tuple(table)


_CRC_TABLE = _make_crc_table()
