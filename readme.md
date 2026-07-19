![Bitdsk Miner S1](./images/s1_2.png)

# Bitdsk Miner S1

Bitdsk Miner S1 is an open-source ESP32 firmware designed for the Bitdsk S1 CYD Bitcoin miner.（[Bitdsk S1 CYD](https://www.bitdsk.org)）

## Features

- SHA-256 mining via the ESP32 hardware accelerator
- Stratum V1 protocol client with version rolling support
- LVGL-based touchscreen UI for status, price ticker, and settings
- Real-time hashrate, temperature
- Configurable pool, WiFi, and weather API via web UI

## Hardware

- ESP32-WROOM-32 (CYD dev board, 320x240 ILI9341/ST7789 LCD)
- Optional cooling fan and temperature sensor

## Build

```bash
idf.py set-target esp32
idf.py build
```

Requires ESP-IDF v5.5 or newer.

## Make NVS partition

1. Copy `config.cvs` and fill in your WiFi credentials and Bitcoin wallet
   address.
2. Generate the NVS partition binary:
   ```
   python $IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py \
       generate config.cvs my_cvs_s1.bin 0x10000 --version 2
   ```
3. Flash `my_cvs_s1.bin` to the NVS partition, or use the web UI after
   first boot to configure everything through the browser.

## Flashing
```bash
python -m esptool --chip esp32 -b 460800 --before default_reset --after hard_reset write_flash --flash_mode dio --flash_size 4MB --flash_freq 40m 0x1000 build/bootloader/bootloader.bin 0x20000 build/bitdsk-miner.bin 0x8000 build/partition_table/partition-table.bin 0x3A0000 build/ota_data_initial.bin  0x9000 my_cvs_s1.bin
```
Or Online Flashing: https://www.bitdsk.org/bitdsk-s1-for-esp32-firmware-cyd-esp32-2432s028



## License

This project is licensed under the [MIT License](LICENSE).

You are free to use, copy, modify, merge, publish, distribute, sublicense,
and sell copies of the software, including for commercial purposes, provided
that the copyright notice and license text remain intact in all copies.

Copyright (c) 2026 Bitdsk
