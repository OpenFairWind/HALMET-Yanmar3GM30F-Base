## Install

- **Web flasher** (Chrome or Edge on a desktop, USB cable): https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/
  It installs the latest release. Choose *not* to erase to keep the WiFi, Signal K and calibration settings.
- **esptool:** `esptool.py --chip esp32 write_flash 0x0 firmware-merged.bin`
- **OTA update:** `firmware.bin`

Check downloads against `SHA256SUMS`. The original engine panel stays the primary alarm indicator; run the checks in [testing and validation](https://github.com/OpenFairWind/HALMET-Yanmar3GM30F-Base/blob/main/docs/testing-and-validation.md) before relying on HALMET's alarms.

