# Third-Party Notices

This repository contains project code under the MIT License, plus third-party
code and dependencies that keep their own licenses.

## esp-opus / Opus

The firmware vendors a minimal ESP-IDF component derived from `esp-opus`, which
packages the Opus codec for ESP32 targets. The local component manifest uses
`BSD-3-Clause` to reflect the Opus codec license in `COPYING`; this repository's
root MIT license applies only to original StickS3 VoiceStick code.

Important files:

- `firmware/components/esp-opus/COPYING`
- `firmware/components/esp-opus/LICENSE_PLEASE_READ.txt`
- `firmware/components/esp-opus/AUTHORS`
- `firmware/components/esp-opus/idf_component.yml`

The Opus codec code is under a BSD-style license and is subject to the
royalty-free patent licensing statements listed in its license files.

## Python Dependencies

The Windows receiver depends on packages listed in `receiver/requirements.txt`.
Those packages are installed by the user into a local virtual environment and
are not vendored into this repository.
