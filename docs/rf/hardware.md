# Hardware identification and safe bring-up

The target profile is the original ESP32-2432S028R. Different boards share the CYD nickname. A USB bridge name cannot establish the screen controller.

## Identify before flashing

1. Unplug external power. Read the PCB model, revision code, module marking, controller markings if visible, and the number and type of USB connectors. Check for the R resistive-touch variant and the XPT2046 or compatible controller. Do not lift the bonded screen to look for a chip.
2. Connect one data-capable USB cable directly to the host. Compare `lsusb` and `ls -l /dev/serial/by-id/` before and after connection. Use a single power source. If several bridges have the same generic name, use the physical USB path and unplug the others before selecting the target.
3. Follow [build and backup](build.md). The identify command resets the device into the bootloader, reports the chip and checks flash size. On the tested board this yielded a CH340, a dual-core ESP32-D0WD-V3 v3.1, a 40 MHz crystal and 4 MiB flash. The factory software named ILI9341 and XPT2046. The PCB revision and LCD controller are still uncertain.
4. The firmware uses the shared ILI9341/ST7789 command subset. It does not read controller IDs from the LCD. Validate the observable behaviour with **Menu → Settings → Device → Panel → Test pattern**. In the indicated viewing position the letters must be upright, TL at the top left, TR at the top right and BL at the lower left. Check the printed colour labels against the panel. Touch anywhere to return.
5. In **Panel**, cycle **Rotation** to the correct orientation. **Mirror** toggles the controller's MX bit. Its physical effect depends on rotation. **BGR/RGB** exchanges red and blue. **Inversion** changes colour inversion. Adjust one thing at a time. Repeat the test after each change. These controls cannot compensate for a different controller command set, screen size or wiring.
6. Confirm all four corners using visible buttons. If sensitivity or position is wrong, press BOOT for five seconds *after boot* and release. Tap the four crosses in the order shown, lifting between them. BOOT cancels. A poor fit is rejected and the old mapping kept. Leave the unit powered for at least five seconds after changes. Verify after power cycling.

The default touch mapping was fitted to corner samples taken on a test board with the landscape test pattern. The default mapping uses the second raw coordinate horizontally and the first vertically. The four targets are 24 pixels in from the screen edges. The fit allows exchange and reversal of axes. It corrects scale and offset, not severe shear or panel damage. The four rotation values before the BGR bit are 0x20, 0x40, 0xe0 and 0x80. The default landscape value is 0x28 with inversion off. Portrait with USB down uses 0x48. BGR is the default because the tested panel showed swapped red and blue without it.

## Original ESP32 profile

The [CYD pin reference](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display/blob/main/PINS.md) is a starting point for continuity checks. The [actual board header](../../main/targets/esp32/rf_board.h) is authoritative for this build. Verify the PCB before attaching external components. See [Espressif's GPIO notes](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/gpio.html) for strapping pins, input-only pins and internal memory connections.

| Function | GPIO on this profile | Behaviour |
| --- | --- | --- |
| SPI2 LCD | MOSI 13, CLK 14, CS 15, DC 2 | 40 MHz, 16-bit RGB565, no MISO required |
| Backlight | 21 | LEDC channel 0, 12 kHz, five non-zero levels |
| Resistive touch | CLK 25, MOSI 32, MISO 39, CS 33, IRQ 36 | Separate GPIO transactions, 12-bit reads, controller powers down after each conversion |
| SPI3 MicroSD | CLK 18, MOSI 23, MISO 19, CS 5 | On demand, maximum 10 MHz, no auto-format |
| RGB indicator | R 4, G 16, B 17 | Active low. Green briefly acknowledges a press. Verify that a different module does not reserve these for memory. |
| BOOT | 0 | Active low after boot. Holding it during reset can enter the ROM loader. |
| UART0 | TX 1, RX 3 | CH340 on the observed unit. Product diagnostics at 1,000,000 baud, 8N1 |
| Speaker circuitry | 26 on common variants | Left unused. An amplified speaker socket is unsuitable as a GPIO header. |

The display profile assumes no PSRAM. A later ESP32-S3 port needs its own pin map, touch and panel qualification, DMA limits and the correct receiver backend. The common UI has no ESP32 pin numbers. Do not flash this ESP32 binary to an S3.
