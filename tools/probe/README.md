# Probes: wat stuurt deze gitaar?

Twee kleine CLI's om een dongle of gitaar te bekijken voordat er een backend voor komt. Ze lezen alleen: er gaat niets naar het apparaat en er wordt geen driver losgekoppeld.

## Bouwen
```sh
make -C tools/probe
```
Nodig: `libusb`, `hidapi` en `pkgconf` uit Homebrew (`brew install libusb hidapi pkgconf`). De programma's komen in `build/probe/`.

## Welke van de twee?
| Programma | Voor | Voorbeelden |
|---|---|---|
| `usbprobe` | alle USB-apparaten, en de rapporten van vendor-class interfaces (FF) | Xbox 360 wired (FF/5D/01), Xbox 360 receiver (FF/5D/81), Xbox One (FF/47/D0) |
| `hidprobe` | HID-apparaten | PS3-, PS4- en PS5-gitaren, generieke gamepads |

## Gebruik
```sh
build/probe/usbprobe                      # lijst met VID:PID, namen, interfaces en endpoints
build/probe/hidprobe                      # lijst met usage page/usage
build/probe/hidprobe --dump 3958:1234     # rapporten als hex, Ctrl-C stopt
build/probe/usbprobe --dump 045e:028e
```

| Optie | Betekenis |
|---|---|
| `--iface N` | alleen interface N |
| `--ignore 12-15,42` | deze bytes tellen niet als verandering (tellers, tilt-sensor) |
| `--all` | ook herhaalde rapporten tonen |
| `--seconds N` | stop na N seconden |

Standaard verschijnt een rapport alleen als het anders is dan het vorige. Veranderde bytes staan tussen haken, met daaronder per byte de oude en nieuwe waarde en de bits:
```
12.345 id 01 len 64: 01 80 80 [2f] ...
       byte 3: 0f -> 2f  bit5 on
```
Bytes tellen vanaf 0. Bij HID met report-id's is byte 0 het id.

## Goed om te weten
- `hidprobe` slaat de toets- en muisinterface van een apparaat over. Een gitaar in toetsenbordmodus test je dus in een teksteditor of in de game zelf.
- "in use": sluit Steam, de game en andere programma's die de controller lezen.
- Blijft een PS5-gitaar continu regels tonen, dan is dat de teller in bytes 12-15: gebruik `--ignore 12-15`.
