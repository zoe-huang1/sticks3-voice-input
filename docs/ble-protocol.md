# BLE Protocol

The StickS3 exposes two GATT services on a single BLE connection.

## HID Keyboard

The HID keyboard service is implemented with ESP-IDF's NimBLE HID device stack
behind the local `ble_hid_*` wrapper API.

Mapped buttons:

- Front short press: Enter.
- Front double click: disconnect current host and re-advertise while preserving
  stored bonds.
- Side single click: Down Arrow.
- Side double click: Esc.
- Side long press: hold Down Arrow until release.

## Custom Audio Service

Service UUID:

```text
8f2f0b84-4b9f-8a6c-9c3d-5e4a1f2d7b9c
```

Characteristics:

- Audio data notify: `8f2f0b84-4b9f-8a6d-9c3d-5e4a1f2d7b9d`
- Audio state read/notify: `8f2f0b84-4b9f-8a6e-9c3d-5e4a1f2d7b9e`
- Audio control read/write: `8f2f0b84-4b9f-8a6f-9c3d-5e4a1f2d7b9f`

The current Windows receiver relies on button-driven recording state from the
device. The control characteristic is reserved for host-to-device control and
should be treated as an internal extension point until stable command values
are documented.

## Opus Packet

Audio data notifications carry fragmented Opus frames:

```text
byte 0      packet_type = 'O'
byte 1      frame sequence
byte 2      fragment index
byte 3      fragment count
byte 4..5   fragment payload byte length, little-endian
byte 6..7   full Opus frame byte length, little-endian
byte 8..9   PCM frame sample count, little-endian
byte 10..N  Opus frame fragment payload
```

The receiver reassembles complete Opus frames, wraps them as Ogg Opus, and sends
the resulting file to the configured ASR provider.

## State Characteristic

Current states:

- `0`: idle
- `1`: recording
