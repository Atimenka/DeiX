# Boot, input and hardware test matrix

This is an evidence and test plan, not a hardware compatibility certification.
A passing test applies to the referenced image/commit and configuration only.
QEMU is not a physical ASUS, NVIDIA or Ventoy test. No physical results are
claimed here. Record the exact commit, image hash, model, firmware/boot mode,
input devices, observed behaviour, date and log location for every real run.

| Environment / configuration | Boot / storage | Input / graphics | Evidence and status |
| --- | --- | --- | --- |
| QEMU BIOS, emulated disk | First boot, account and two reboots; install to a second emulated disk | See rows below | [CI 52462428028](https://github.com/Atimenka/DeiX/actions/runs/52462428028), commit `8caf1c6`: passed. Not evidence for newer images. |
| QEMU BIOS, emulated USB storage, no ATA disk | RAM-disk boot, setup and reboot | Not a physical USB stick or Ventoy | Same CI passed. On commit `9750f11`, [push CI 52465737947](https://github.com/Atimenka/DeiX/actions/runs/52465737947) failed on the second USB boot (exit 8); [PR CI 52465743143](https://github.com/Atimenka/DeiX/actions/runs/52465743143) passed. Root cause is not established. |
| QEMU Q35 / Sandy Bridge, emulated USB and AHCI, HDA | RAM-disk boot; unrelated emulated disk checked for writes | Emulated HDA probe, not laptop hardware | CI `52462428028` passed. |
| QEMU BIOS text / VBE | BIOS boot | PS/2 keyboard/mouse, EHCI keyboard/mouse; VBE and HD tests | CI `52462428028` passed for the scripted scenarios. Not all modes or hardware are covered. |
| ASUS laptop, exact model and firmware TBD | BIOS/UEFI, internal storage and USB: **not tested here** | Built-in keyboard, touchpad and display: **not tested here** | Record physical evidence before claiming support. |
| NVIDIA / Optimus laptop, exact GPU and routing TBD | Same physical machine and boot modes: **not tested here** | Detection, display routing and acceleration: **not tested here** | PCI identification is not driver initialization or acceleration; see `DINIT_NVIDIA_STATUS.md`. |
| Other physical desktop/laptop, model TBD | BIOS/UEFI; internal and USB paths: **not tested here** | Physical PS/2 and USB HID, resolution modes: **not tested here** | Record exact adapters, firmware, logs and observed output. |
| Physical Ventoy / UEFI Secure Boot | **Not tested here** | **Not tested here** | An emulated BIOS USB drive does not validate Ventoy, UEFI or Secure Boot. |

## Physical test record and safety

1. Use a spare test machine and backup any important data. Identify target
   devices independently; do not install, format, update firmware or write to
   an internal disk without explicit consent. A live USB can still encounter
   real internal storage; a disconnected spare disk is safer.
2. Record commit and image SHA-256, exact device identifiers and firmware
   settings, boot medium and mode. Distinguish an actual USB stick from Ventoy.
3. Record power-on, boot messages, login, storage mode, keyboard, pointer,
   resolution and stability; record each failure and each untested row. Only
   test installation/recovery on disposable, backed-up targets with consent.
4. Attach logs/screenshots with secrets, user names and serial numbers redacted;
   repeat failures and compare with a known-good image. Do not equate an absent
   diagnostic line with a passed test.

Release readiness still requires the real-device tests, failure investigation,
compatibility and regression criteria in `roadmap.json`; this matrix only makes
the current evidence and missing coverage explicit.
