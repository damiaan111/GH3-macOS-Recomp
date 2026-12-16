# Inputplan: gitaren zonder Xbox 360-receiver

Status: plan, niets hiervan is ingebouwd. Doelgitaar: RedOctane Games Stage Tour (PS5-versie met dongle). Alle paden zonder prefix staan in `third_party/SwARc/platforms/win32/src/win32/` (SwARc `4a7ec39`).

## Conclusie
1. **GH3 ziet een controller alleen als gitaar bij XInput-subtype 7** (Guitar Alternate). Elk ander subtype behandelt het als gamepad, ook subtype 6 (Guitar).
2. **PS5-modus is de beste kandidaat.** SDL 3.4.22 heeft al een PS5-gitaardriver en kent vendor `3958` (RedOctane Games). De gitaar verschijnt dan waarschijnlijk vanzelf in een XInput-slot, maar nu met subtype 1. Dat is een kleine aanpassing in `xinput.cpp`, geen nieuwe backend. Zie `damiaan-sdl-guitar.patch`.
3. Een hidapi-backend is alleen nodig voor PS3-gitaren (Legacy-modus) die SDL niet oppakt. Een libusb-backend alleen als een PC-modus wired XInput blijkt (FF/5D/01).
4. Toetsenbordmodus heeft geen code nodig, maar whammy is dan hooguit aan of uit.

## Hoe GH3 de gitaar herkent
Uit `GH3.exe` (de build met SHA-256 `4322a71d...`):

- `0x522440` roept op `0x522a64` `XInputGetCapabilities` aan (ordinal 4) en zet het subtype via de jump table op `0x522ae8` om in een intern type (`[device+8]`):

| XInput-subtype | Intern type |
|---|---|
| 2 (stuur) | 0x300 |
| 3, 4 | 5 |
| **7 (Guitar Alternate)** | **8** |
| al het andere, ook 1 en 6 | 7 (gamepad) |

- Op type 8 wordt op zeven plekken getest, onder andere `0x42e0ef` (vlak voor de tilt-check van Star Power, `0x42e194`), `0x419fd0` en `0x431360`.
- `0x522cd0` leest op `0x52451c` de staat (ordinal 2). De knoppen komen uit `wButtons`, whammy uit `sThumbRX`, tilt uit `sThumbRY`.

Dit verklaart ook waarom de Windows-installatie `force_gh_guitar=1` in `input_config.ini` heeft: de meegeleverde `xinput1_3.dll` zet RB-gitaren (6) om naar GH-gitaar (7).

Wat een gitaar dus moet aanleveren als `XINPUT_GAMEPAD` (12 bytes):

| Functie | Veld |
|---|---|
| groen, rood, blauw, geel | A `0x1000`, B `0x2000`, X `0x4000`, Y `0x8000` |
| oranje | LB `0x0100` |
| strum omhoog, omlaag | d-pad `0x0001`, `0x0002` |
| Start, Select (Star Power) | `0x0010`, `0x0020` |
| whammy | `sThumbRX`, van -32768 (los) tot 32767 |
| tilt | `sThumbRY`, positief = hals omhoog |

## Hoe de slots nu werken
`recomp_xinput` (`platforms/win32/CMakeLists.txt`) bestaat uit `xinput.cpp`, `xbox360_receiver.cpp` en `wbem.cpp`.

- `xinput.cpp`: `struct Pad` heeft een SDL-gamepad (`gp`) of een receiverslot (`rx`). Vier stuks in `g_pads[4]`, index = XInput user index, beschermd door `g_mu`.
- `Refresh()` roept eerst `RefreshReceiver()` aan en vult daarna vrije slots met `SDL_GetGamepads()`. `PadAt(index)` doet dat bij elke aanroep.
- `XInputGetState`, `XInputSetState`, `XInputGetCapabilities` en `XInputPads()` kiezen per slot tussen `gp` en `rx`.
- `XInputPads()` (`xinput.h`) voedt `dinput8.cpp` (`EnumDevices`) en `wbem.cpp` (het `IG_`-kenmerk waaraan GH3 ziet dat een DirectInput-apparaat XInput is). Een nieuwe backend die daar ontbreekt, kan dus gemist worden.
- `xbox360_receiver.cpp` is het model voor een eigen backend: `Start()`, `Read(slot, SlotState*)`, `SetRumble`, `SetLed`, een supervisor-thread die elke 2 s zoekt en een leesthread per slot. `FindSlots()` accepteert alleen protocol `0x81`, dus wired (`0x01`) valt erbuiten.
- `src/plugins.cpp` doet niets met input. Het vervangt alleen de GH3+-loader op `0x897d40`. De Windows-DLL's (`dinput8.dll`, `xinput1_*.dll`) worden in deze port niet gebruikt.

## Per modus van de gitaar
De vendor `3958` en de PS5-driver staan in de SDL-bron. Welke modus wat is op USB, moet de probe uitwijzen. Er zijn mogelijk vier modi: PC, "PC2" (genoemd in een hotfixbericht van Stage Tour, via een fansite), PS5 en Legacy.

| Modus | Verwachting | Nu in de port | Wat er nodig is |
|---|---|---|---|
| **PS5** | HID, vendor `3958`, rapport `01` van 64 bytes | SDL maakt er een gamepad van, GH3 ziet subtype 1 | stap A |
| **PC / PC2: toetsenbord** | HID usage 01/06 | werkt via key-binding | niets |
| **PC / PC2: XInput** | vendor-class FF/5D/01 | niemand leest het (de SDL van Homebrew heeft geen libusb) | stap C |
| **PC / PC2: Xbox One (GIP)** | vendor-class FF/47/D0 | niemand leest het | SDL met libusb bouwen, of stap C met een GIP-parser |
| **Legacy (PS3)** | HID, waarschijnlijk `12ba:0100` | SDL's PS3-driver verwacht een capability-antwoord dat een GH-gitaar mogelijk niet geeft | stap B |

## Stap A: SDL-gitaar als GH-gitaar melden (PS5-modus)
De patch `damiaan-sdl-guitar.patch` doet drie dingen in `xinput.cpp`:
1. `IsGuitar(gp)`: `SDL_GetJoystickType(SDL_GetGamepadJoystick(gp)) == SDL_JOYSTICK_TYPE_GUITAR`.
2. `ReadGamepad()`: SDL meldt tilt als rechterschouderknop en de pickup-schakelaar als rechterstick Y. GH3 leest tilt juist uit rechterstick Y. Zonder correctie kan de stand van de pickup-schakelaar als tilt tellen.
3. `XInputGetCapabilities()`: subtype 7 voor een gitaar.

Frets, strum en whammy kloppen al: SDL zet x, o, vierkant, driehoek en L1 op A, B, X, Y en LB, en whammy op rechterstick X met -32768 in rust.

Toepassen kan pas zinvol als de probe bevestigt dat de PS5-modus zo werkt:
```sh
git -C third_party/SwARc apply "$PWD/docs/notes/damiaan-sdl-guitar.patch"
packaging/macos/make_app.sh
```
Tilt is zo aan of uit (SDL's drempel ligt op 0xF0 van 0xFF). Voelt dat te stug, lees dan de analoge waarde via `SDL_SetGamepadSensorEnabled(gp, SDL_SENSOR_ACCEL, true)` en `SDL_GetGamepadSensorData`.

## Stap B: hidapi-backend (Legacy/PS3)
Nieuw: `hid_guitar.h` en `hid_guitar.cpp`, namespace `recomp::hle::hidgtr`, dezelfde vijf functies als `x360rx` (`Start`, `Read`, `SetRumble`, `SetLed`, `kSlots`), met `SlotState.subtype = 7`.

1. Supervisor-thread: `hid_enumerate(0, 0)` elke 2 s, match op een tabel `{vid, pid, usage, parser}`. Openen met `hid_open_path` na `hid_darwin_set_open_exclusive(0)`.
2. Leesthread: `hid_read_timeout`, parser vult `SlotState.gamepad`.
3. PS3 GH-parser (indeling volgens PlasticBand, met de probe te bevestigen):
   - byte 0: bit 0 geel, bit 1 groen, bit 2 rood, bit 3 blauw, bit 4 oranje. **Geel en blauw zitten andersom dan bij PS5**, dus niet de knopnamen overnemen.
   - byte 1: bit 0 Select, bit 1 Start. Byte 2: hat, 0 = omhoog, 4 = omlaag, `0x1F` = los.
   - byte 5: whammy, `0x80` los tot `0xFF` vol. Schalen: `(max(v, 0x80) - 0x80) * 65535 / 127 - 32768`.
   - bytes 19-20: tilt, 10 bits rond `0x200`, lager = hals omhoog. Schalen: `clamp((0x200 - v) * 256, -32768, 32767)`.
4. CMake: `pkg_check_modules(HIDAPI IMPORTED_TARGET hidapi)` naast `LIBUSB`, define `RECOMP_HID_GUITAR`, stubs als het ontbreekt. `setup.sh` krijgt `hidapi` in de pakketlijst. `bundle_dylibs.py` neemt de dylib vanzelf mee.

**Dubbele aanmelding voorkomen:** SDL kan hetzelfde apparaat ook openen. Sla in `Refresh()` een SDL-id over als `SDL_GetGamepadVendorForID`/`ProductForID` in de tabel van de backend staat.

## Stap C: libusb-backend voor wired XInput (FF/5D/01)
Het goedkoopst is `xbox360_receiver.cpp` uitbreiden, omdat openen, claimen, herkennen van loskoppelen en threads gelijk zijn:
1. `Slot` krijgt `bool wired`. `FindSlots()` accepteert ook protocol `0x01`.
2. `Open()` stopt nu na het eerste apparaat. Voor receiver en wired tegelijk moet `Receiver` een lijst worden.
3. `Handle()` voor wired: geen 4-byte kop en geen presence-pakket. Rapport = `00 14` en dan `XINPUT_GAMEPAD` vanaf byte 2. `connected` wordt waar bij het openen.
4. Subtype: via de vendor control request voor capabilities, of vast 7 voor bekende gitaren. De Xplorer (`1430:4748`) meldt zich volgens PlasticBand als 7. RB-gitaren melden 6 en moeten voor GH3 naar 7.
5. LED is `01 03 xx`, rumble is `00 08 00 LL SS 00 00 00`.

## Inpassen in `xinput.cpp` (stap B en C)
1. `struct Pad`: vervang `int rx` door `int src` (bron) en `int slot`, met een kleine tabel van bronnen `{Start, Read, SetRumble, SetLed, vid, pid, naam}`.
2. `RefreshReceiver()` wordt een lus over die bronnen.
3. `XInputGetState`, `XInputSetState`, `XInputGetCapabilities` en `XInputPads()` roepen de bron van het slot aan. Laat `XInputPads()` een naam en VID/PID geven, zodat `dinput8.cpp` en `wbem.cpp` blijven kloppen.
4. Niets hiervan is GH3-specifiek, behalve "altijd subtype 7". Dat hoort in `GameConfig` (`src/main.cpp`), want SwARc staat geen gamespecifieke code toe.

SwARc staat in `third_party/` (gitignored). Wijzigingen horen dus in een eigen SwARc-fork, met `SWARC_URL` en `SWARC_COMMIT` in `scripts/setup/common.sh` aangepast.

## Bronnen
- SDL `release-3.4.22`: `src/joystick/hidapi/SDL_hidapi_ps5.c`, `SDL_hidapi_ps3.c`, `SDL_hidapijoystick.c`
- PlasticBand: `Docs/Instruments/5-Fret Guitar/` (GH PS3, RB PS5, GH Xbox 360)
- De disassembly van `GH3.exe` op de genoemde adressen
