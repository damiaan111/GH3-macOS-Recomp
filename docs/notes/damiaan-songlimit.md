# SongLimitFix in deze port

Status: plan, niet toegepast.

## Conclusie
SongLimitFix verandert vier 32-bits constanten: de maximale songlengte gaat van 7.200.000 ms (**2 uur**) naar 2.140.283.648 ms (ruim 24 dagen). Het is dus alleen nodig voor songs langer dan 2 uur. De beste plek is een bytepatch in `prepare_inputs.sh`, na de hashcheck en voor het liften. `replace <va>` is hier te zwaar.

## Wat de plugin doet
Bron: `ExileLord/GH3-Plus`, `src/plugins/songLimit/songLimitFix.cpp` (commit `309aebb`). De `SongLimitFix.dll` uit de BetterGH3-installatie, uitgepakt met UPX, schrijft dezelfde waarde naar dezelfde vier adressen. In de FastGH3-repo van donnaken15 heb ik geen eigen bron van deze fix gevonden.

Elk adres is de immediate van een instructie. Oud `00 DD 6D 00` (7200000), nieuw `00 23 92 7F` (2140283648).

| Adres | Offset in `GH3.exe` | Instructie | Functie |
|---|---|---|---|
| `0x0041AAE8` | `0x19EE8` | `0x41AAE7  push 6DDD00h` | `0x41AA20` |
| `0x0041D417` | `0x1C817` | `0x41D416  mov eax, 6DDD00h` | `0x41CF70` |
| `0x0043043E` | `0x2F83E` | `0x43043D  cmp eax, 6DDD00h` | `0x430380` |
| `0x00431463` | `0x30863` | `0x431461  cmp ebp, 6DDD00h` | `0x431360` |

Gecontroleerd in de `GH3.exe` met SHA-256 `4322a71d...`: op alle vier staat de oude waarde, en die komt verder nergens in het bestand voor.

## Waarom patchen in het geheugen hier niet werkt
Op Windows schrijft de plugin in `.text` van het draaiende proces. In deze port draait die code niet: de lifter heeft de constanten al als C++ in `build/generated` gezet (bijvoorbeeld `gen_002.cpp`, `const uint32_t v = 0x6DDD00u`). De patch moet dus voor het liften gebeuren.

## Optie 1 (advies): bytepatch voor het liften
In `scripts/setup/prepare_inputs.sh`, direct na:
```sh
check_sha "$GAME/GH3.exe" "$GH3_EXE_SHA256" "GH3.exe (...)"
cp "$GAME/GH3.exe" "$INPUT/GH3.exe"
```
komt een aanroep van een nieuw script, achter een schakelaar:
```sh
if [ "${GH3_SONG_LIMIT_FIX:-0}" = 1 ]; then
  python3 -I "$ROOT/scripts/setup/patch_exe.py" "$INPUT/GH3.exe" "$ROOT/manifests/patches/songlimit.tsv"
fi
```
`songlimit.tsv` heeft per regel `va, oud, nieuw`:
```
0041AAE8	00DD6D00	0023927F
0041D417	00DD6D00	0023927F
0043043E	00DD6D00	0023927F
00431463	00DD6D00	0023927F
```
`patch_exe.py` rekent elk adres via de sectietabel om naar een offset, controleert dat de oude bytes er staan, en schrijft pas als alle regels kloppen.

Waarom dit goed past:
- De originele gamebestanden blijven onaangeroerd: alleen de kopie in `build/input` verandert.
- `build/gamedir/GH3.exe` wordt uit `build/input` gekopieerd, dus het geladen image en de gelifte code blijven gelijk.
- De functiegrenzen en jump tables in `manifests/ghidra` veranderen niet, want er verandert alleen data binnen instructies.
- `lift.sh` vervangt alleen gewijzigde bestanden. Naar verwachting zijn dat `gen_002.cpp` en `gen_004.cpp`, dus de herbouw is kort.

## Optie 2: `replace <va>`
`replace 0041aa20` (en de andere drie functies) in `manifests/overrides.manifest`, met een eigen C++-versie in `src/`. Dat betekent vier functies natrekken en onderhouden om per functie een getal te wijzigen. Alleen zinvol als de limiet tijdens het draaien instelbaar moet zijn.

## Testen
1. Na het liften: `grep -c 0x6DDD00 build/generated/*.cpp` geeft overal 0, en `0x7F922300` staat op dezelfde plekken.
2. Een gewone song speelt nog normaal tot en met het eindscherm.
3. Een chart langer dan 2 uur loopt door na 2:00:00.

Let op: NoteLimitFix is een andere plugin. Voor songs met heel veel noten is die waarschijnlijk belangrijker, en ook die is in deze port nog niet actief (`src/plugins.cpp` laadt geen enkele GH3+-plugin).
