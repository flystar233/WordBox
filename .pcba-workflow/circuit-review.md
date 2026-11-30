# Circuit review — word-card (单词机) v0.4

- Project: Chinese word-card study device, ESP32-C3, 2.13" reflective ST7305 TFT, Li-ion + USB-C
- Revision: README v0.4 / PCB2 (3-key) 11-26 freeze; schematic generator `tools/schematic.js`
- **Status: `USER_REVIEW`**
- Electrical source of truth: `tools/schematic.js` (generator; rendered to `site/index.html` by `tools/build.js`). README §2/§3/§5/§8 and `docs/pcb-description.html` are the design description; `data/eda/placement.json` is the frozen placement (used only for layout-facing cross-checks).
- Reviewed evidence: full `tools/schematic.js`; generated netlist by running `require('tools/schematic.js').check()` (78 parts, 55 nets, 0 single-ended nets, 0 wire/net mismatches; jog variant also clean); all 8 sheets rendered to PNG and inspected; README.md; docs/pcb-description.html; placement.json (box positions, MPNs).
- Mode: review only. No design file was edited.

---

## Verdict

**USER_REVIEW.** No BLOCKER (no electrical defect that guarantees failure or damage), but **9 MAJOR / MAJOR(datasheet)** issues and several datasheet-dependent open items must be closed or explicitly accepted before fabrication:

1. **Two ESD-protection parts are missing (MAJOR, proven by netlist):** the USB-C VBUS has a SMF5.0A TVS but **no ESD diode on VBUS** (USBLC6 has none by design), and the user-facing **side keys (SW1/SW3/SW6) have only GPIO2 pulled to 3V3 by R14** — GPIO0/1 rely on weak internal pull-ups, so all three key lines go into the ESD-sensitive ESP32-C3 with no series padding or clamp.
2. **Strapping-conflict at power-on is analysed wrongly in the README (MAJOR):** "hold BOOT then plug USB" relies on GPIO8 being high quickly; the Q2 soft-start (C16 10 nF) can hold it low for most of a second. It still works, but for the wrong reason (R11 is 1 MΩ and the boot-strap threshold is 0.75 V), and the margin is narrow once GPIO8 gets an internal pull-**up**.
3. **Deep-sleep wake pins carry no external pull-up; SDM output on GPIO21 is unloaded in sleep (MAJOR, datasheet-dependent):** active-low keys with only internal pull-ups, and the audio path's only DC reference is through R16 100 k to an amplifier input held at VCC/2 — both need datasheet confirmation.
4. **The input path (USB → SGM4056 → Q1) has no verified maximum VBUS support (MAJOR, datasheet-dependent):** Q1 gate is referenced to +5V, so VBUS > ~9 V puts depleted-mode operation outside the AO3401A Vgs rating; SGM4056 absolute max is unknown to the reviewer.
5. **README open item "XTAL_P series inductor" must be decided, not shipped as ★** (M4): the BOM currently carries 24 nH; if Espressif's checklist does not require it, 0 Ω is correct.

Six further MINOR/QUESTION items (USB 5 V–3.3 V ESD backfeeding, crystal load-cap Z-axis, 3V3 rail capacitance vs LDO stability, LED current at high VBUS, missing downloading-pull-down documentation, physical button order vs. labels) are listed below.

The remaining ★ items are all datasheet-input questions, not defects found in the schematic:
- XTAL load caps — standard value, needs frequency-deviation measurement; L1 → see M4.
- π-match — plausible starting values, must be tuned.
- screen charge-pump caps — only a datasheet figure is needed.
- C3 decoupling — already matches Espressif's reference shape (C/F).

---

## Operating principle

1. **USB-C (J = USB0).** R1/R2 5.1 k on CC1/CC2 tell a UFP host/source to supply 5 V. D+/D− pass through USBLC6-2SC6 (no series resistors) to GPIO19/GPIO18 for the C3's built-in USB-Serial-JTAG (flashing, logs). VBUS = +5V has C34 (1 µF), C35 (10 µF), and a SMF5.0A TVS.
2. **Charger (U1 SGM4056-6.8).** Linear CC/CV charger. IREF resistor network R4+R5 = 84 k sets the charge current to ≈ 138 mA; IMIN R6 = 1 M sets the termination current to ≈ 9.4 mA. CHG# drives LED1 (with R7 2 k from +5V) through the end-face light pipe. PPR# and EN# are NC (internal default: charging enabled).
3. **Power path.** With USB present, the +5V rail feeds VSYS through D2 (RB168MM-40); Q1's gate is at +5V, so it is off and the battery is disconnected from VSYS (charges only). With USB absent, R3 pulls the gate down, Q1 conducts (Vgs ≈ −Vbat), and the battery feeds VSYS. VSYS → U2 HE9073A33 (3.3 V, 300 mA-class LDO) → 3V3. Battery voltage is divided by R8/R9 (1 M/1 M) and sampled on GPIO3, with C5 100 nF at the pin.
4. **MCU (U3 ESP32-C3, QFN-32, no DC-DC, no internal flash).** 40 MHz crystal X1 on XTAL_P/N (L1 24 nH in series on XTAL_P; C15/C17 18 pF). EN = R12 10 k + C23 1 µF + RESET switch. BOOT = R13 pull-up + switch. GPIO2 = KEY1 with R14 pull-up. GPIO8 = SCR_PWR (Q2 gate). GPIO9 = BOOT. GPIO0/1 = KEY3/KEY2.
5. **External flash (U4 W25Q128JVSIQ).** Four-wire SPI on GPIO12–17, powered by **VDD_SPI** (3.3 V when the core is on; **hardware-removed in deep sleep**), C14 100 nF.
6. **RF.** LNA_IN → π-match (C25 1.2 pF shunt, L2 2.7 nH series, C24 1.2 pF shunt) → 50 Ω CPW → U5 chip antenna RFANT5220110A0T.
7. **Display.** Q2 (AO3401A, P-MOS) high-side switches 3V3 → SCR_3V3 (screen supplies on FPC2 pins 5/15/16). R11 1 M keeps the gate at 3V3 (off, GPIO8 high strap). GPIO8 low → gate falls through R10 10 k; C16 10 nF soft-starts. The rest of the FPC carries SPI (GPIO4/5/6), DC (7), RST (10) and the charge-pump reservoir caps C6–C10 on VGH/V1V/AVDD/VNV/VGL.
8. **Keys.** SW1/SW6/SW3 pull KEY3/KEY2/KEY1 to GND — deep-sleep wake sources.
9. **Audio.** GPIO21 SDM → R17 1 k/C27 10 nF (one-pole ~16 kHz) → C28 10 nF → R16 100 k → INP; INN through R18/C29 to GND. NS4150B class-D on VSYS, BTL to 8 Ω speaker, CTRL (GPIO20) held low by R15 10 k.

## Functional blocks and component roles

| Block | Parts | Role | Assessment |
|---|---|---|---|
| USB input | USB0, R1/R2, D1, D3, C34/C35 | Power + data, CC UFP, D-line ESD, VBUS clamp | OK; **VBUS lacks ESD diode** (M1) |
| Charging | U1, R4/R5/R6, C3/C4, R7/LED1 | 138 mA CC / 4.2 V CV, 9.4 mA termination, charge LED | OK; equations documented in-sheet |
| Power path | D2, Q1, R3 | OR USB / battery into VSYS | OK; **max VBUS unverified** (E3); Q1 orientation correct (source→VSYS, drain→BAT, body diode reverse-blocking) |
| LDO | U2, C1/C2 | VSYS → 3V3 | Pin map says "common SOT-23-5, ★ verify" — README claims verified 11-26; **reconcile** (E1) |
| MCU support | R12/C23, RESET, R13, BOOT, R14 | Reset, download, GPIO2 strap | OK; no series resistors on keys (M1b) |
| Clock | X1, L1, C15/C17 | 40 MHz crystal | L1 = **user decision** (M4); load-cap value fine, placement weak (m2) |
| Flash | U4, C14 | 16 MB on VDD_SPI | Correct topology; C14 far from U4 (m8) |
| RF | C25, L2, C24, U5 | π-match + chip antenna | Plausible start; must be tuned (E2) |
| Display gate | Q2, R11, R10, C16 | GPIO8-controlled screen power | Topology good; **strap timing analysis wrong** (M2); no strict interlock with SPI idle (E6) |
| Display load | FPC2, C6–C10, C11/C12/C26 | FPC + charge-pump caps + decoupling | Values TBD vs. datasheet (E4); C11 vs C12 assignment crossed (m9) |
| Keys | SW1/SW6/SW3 | IO0/1/2 wake keys | No external pull-up (M3); **no ESD** (M1b) |
| Audio | R17/C27/C28/R16, U6, C32, R15, C30/C31 | SDM audio → amp → speaker | Functionally OK; sleep leakage path (M3b); Bypass cap value TBD (E5) |
| Battery sense | R8/R9/C5 | ≈6 µA divider, half-scale ADC | OK; decoupling for source impedance is correct |

## Power tree and budget

```
USB VBUS(+5V) ─┬─ SMF5.0A ─ GND             U1 SGM4056 (138 mA) ─ BAT ─ 402530 300 mAh
               ├─ D2 RB168MM ────────── VSYS ─┬─ HE9073A33 ─ 3V3 ─┬─ ESP32-C3, flash (via VDD_SPI)
               ├─ Q1 gate (off when USB)      │                   ├─ Q2 ─ SCR_3V3 ─ screen
               └─ U1 VIN                      └─ NS4150B (BTL, ~150 mA pk)        └─ R12/R13/R14/R11, EN
BAT ─ Q1 ─ VSYS (USB absent);  BAT ─ R8/R9 ─ GPIO3 (6 µA)
VDD_SPI = 3.3 V when on, 0 V in deep sleep (hardware-controlled)
```

| State | Rail status | Notes |
|---|---|---|
| USB plugged | VSYS ≈ 4.5–4.8 V (D2 drop) | Q1 off; charge 138 mA; LED1 ≈ (VBUS−2−0.2)/2 k |
| On battery, running | VSYS = Vbat (3.0–4.2) | LDO headroom 3.0−3.3 = **−0.3 V at end of battery** (see E7) |
| Deep sleep | 3V3 on; VDD_SPI off; SCR_3V3 off unless GPIO8 held | budget ≈ 22–40 µA (README) |
| Sole USB power, no battery | VSYS 4.5–4.8 V | OK |

Power-drop concern (E7): with a Li-ion at 3.3–3.4 V during a speaker burst (up to ~0.25 A), VSYS falls through the LDO's ~0.3 V drop and 3V3 droops into the brownout range. Firmware mitigation (the "no Wi-Fi below 3.6 V" rule) only covers Wi-Fi, not audio; README only says "audio peak exceeds the BTL supply ceiling", which is a different issue. Confirm HE9073 dropout and plan a low-battery audio limit or a lower dropout regulator.

Capacitance per rail:
- **3V3:** C2 10 µF + C18 10 µF + C19–C22 + C13 = **≈ 21 µF** on a 300 mA LDO whose datasheet stability value is unknown (m4).
- **VSYS:** C1 10 µF + C30 10 µF + C31 1 µF.
- **+5V:** C34 1 µF + C35 10 µF + C3 1 µF.
- **SCR_3V3:** 3 µF + charge-pump caps.
- **VDD_SPI:** C13 1 µF + C14 100 nF.

All look adequate in the absence of ESR data.

## Voltage domains and interfaces

| Interface | Driver | Receiver | Levels / requirement | Status |
|---|---|---|---|---|
| USB D+/D− | USB0 / host | C3 USB-Serial-JTAG | 3.3 V FS | OK (ESD backfeed m1) |
| Key lines | switch | GPIO0/1/2 | active-low; IO0/1 internal weak PU only | M3 |
| SPI flash | C3 | U4 | 3.3 V both sides; flash unpowered in sleep with lines driven | Assumption E6: VDD_SPI low disables flash outputs |
| Display SPI | C3 | screen | 3.3 V; screen unpowered → lines must idle low/input | E6 |
| Screen power | GPIO8 | Q2 gate | active-low enable | M2 |
| SDM audio | GPIO21 | U6 INP via RC | source impedance to VCC/2 in sleep | M3b |
| Amp CTRL | GPIO20 | U6 CTRL | R15 10 k PD, OK | OK |
| VBAT sense | BAT | GPIO3 | 2.1 V max at 4.2 V | OK |

## Operating states, reset, and ownership

**Boot straps (ESP32-C3):**
- GPIO2 (must be high): R14 10 k to 3V3. Holding the "down" key (SW3) during power-on sinks 330 µA → still high. OK.
- GPIO8 (must be high): R11 1 M, no internal pull during reset. With C16 10 nF, τ = R(10 k + 1 M) × 10 nF ≈ 10 ms. If the GPIO8 pad is discharged (e.g. by the ADC / previous state), the pin rises as 3V3·(1 − e^(−t/10 ms)), crosses the 0.75 V strap threshold at ≈ 2.9 ms, and reaches 0.8 × 3.3 V at ≈ 16 ms. The README/SCH6 note says "GPIO8 may arrive late, only affects hold-BOOT plus plug-in" — the actual window is small (~3 ms) and also depends on when 3V3 rises. The risk is GPIO8's external 1 M against any internal pull-down, or a corner where the pad starts at 0 V and the strap is sampled very early. **Strap is correct in topology; the explanation is wrong (M2).** The first power-on after a long storage is the worst case because C16 starts at 0 V.
- GPIO9 (must be high): R13 10 k + BOOT switch. OK. The ESP32-C3's internal weak pull-up on GPIO9 and the boot-preparation delay of GPIO9 hold time (read at the end of reset, per Espressif) make it robust.
- **GPIO20 (UART0 RX) has an internal pull-up during reset** (README ★). R15 10 k gives a 1:4 divider against a typical 45 k PU → ≈ 0.6–0.66 V on CTRL. This is within the NS4150B logic-low band if VIL ≤ 0.25·VCC ≈ 0.9 V (typical). Confirm VIL in the NS4150B datasheet (E8). If the amp wakes for ~ms during every reset, that is only a click.

**Reset:** EN = 10 k PU + 1 µF → τ 10 ms; EN crosses the C3 reset threshold (≈ 0.5–0.55 V) in ≈ 1.7 ms. Espressif's reference is 10 k + 1 µF, so this matches. RST is not exposed.

**Deep sleep:**
- Wake sources: GPIO0/1/2 (all key lines).
- VDD_SPI is off in sleep, which removes W25Q128 standby/leakage; this is a good design choice.
- GPIO8 hold via GPIO hold: correct pattern; Q2 stays on with ≈ 3.3 µA in R11.
- **GPIO21 SDM in sleep:** once the harness resets the GPIO matrix/IO MUX to default, the pad reverts to input (UART0 TX default with PU). The SDM signal then floats to the amplifier's INP bias (through R16 100 k); C28/C29 and R16/R18 add no DC load (C28/C29 block), so the only DC path is the amp's internal bias. No battery drain beyond amp shutdown (0.1–10 µA) — **confirm GPIO21 has no I/O-hold/drive-back path and that U6 shutdown leakage with R17/C27/SDM float stays ≤ budget (E9)**.
- **Amp shutdown:** R15 10 k guarantees CTRL low. OK.
- **ADC GPIO3:** divider draws 2.1 µA + LDO plus ADC leakage. OK.
- **Q1/D2/D3 reverse leakage:** README accounts for D2 ≤ 0.55 µA. Q1 body diode is reverse-biased; AO3401 drain leakage ≤ 1 µA at 25 °C, typical 0.1 µA. Battery path only exists when USB is absent (Q1 on), so this is not a standby contributor. SMF5.0A reverse leakage (≈ 1 µA-class) contributes to +5V only when USB present. OK.

**Bus ownership:**
- VDD_SPI on/off controls flash power; SPI bus is owned solely by the C3 (no second master).
- The screen is the only other SPI client and has its own CS. During screen power transitions, CS is held high in firmware; **recommend pulling LCD_CS to SCR_3V3 or 3V3 through nothing (keep as is) and enforcing firmware ordering** (E6).
- USB-JTAG and flash do not overlap.

## Timing and signal integrity

- **USB:** 90 Ω differential is declared (layout). D1 sits between connector and MCU with no series Rs, matching Espressif's reference (Espressif uses USBLC6-2SC6 or no TVS). No stub issue from schematic.
- **Flash SPI:** ≤ 80 MHz; README states 6 nets within 3 mm of the C3; no series termination needed at this length.
- **Screen SPI:** ≤ 50 MHz; the Q2 gate/R11 are far from the C3; no timing concern.
- **Crystal:** 40 MHz, CL 12 pF, C15/C17 18 pF; placement 6–8 mm from the C3 with the 24 nH in series (m2). If the PCB stray is ~3–4 pF, effective CL ≈ 12–13 pF → roughly −15 to −30 ppm; ±10 ppm part → up to ~40 ppm. Wi-Fi needs ≤ ±10–20 ppm on the 40 MHz crystal, so **verify with a frequency-error measurement** (Espressif provides an IDF example), and the 24 nH is not helping unless the C3 checklist demands it.
- **Audio:** 16 kHz PCM → SDM carrier 1 MHz (README is already aware). The RC (1 k/10 nF, 15.9 kHz) plus the amp input RC (100 k/10 nF, 159 Hz HPF) are correct as a 1st-order anti-alias/DC block. 48 kHz interpolation is a firmware requirement (already noted).
- **VBAT ADC:** 1 M/1 M against a 100 nF cap → 50 ms settling per channel selection; fine for a slow battery reading if only one channel is used.

## Protection, thermal, and mechanics

| Threat | Present | Gap |
|---|---|---|
| USB 5 V ESD on VBUS | SMF5.0A TVS | No USBLC6-class clamp on VBUS; SMF5.0A clamp voltage up to ~9 V, and at 2 A surge it will conduct current back into the 3.3 V domain through D1. **m1** |
| USB data ESD | USBLC6 | OK; VBUS pin of USBLC6 present |
| Key ESD | none | **M1b** — exposed side keys on GPIO0/1/2 |
| Surge | none | Optional; not required for USB-C |
| Reverse battery | Q1 body diode + charger | **No reverse-BAT protection on BT+.** A hand-soldered 402530 Li-ion can be reversed once during assembly. SGM4056 BAT behaviours are unspecified in the reviewer's notes (E3). Adding a 1–2 A PPTC or a series Schottky at the battery would be cheap insurance; or rely on battery-authorized-connector discipline. |
| VBUS inrush | C35 10 µF + C34 1 µF (11 µF) | At 10 µF, an inrush-limited 5 V C-to-C charger will current-limit briefly; a Type-A 5 V source will inrush ~12–15 µs. Acceptable. **No DP/DM ESD on CC pins** — fine, CC is not mains-exposed. |
| Charge LED overcurrent | R7 2 k from VBUS | At 9 V VBUS: (9 − 2 − 0.2)/2 k = 3.4 mA; LED max I typically 5–10 mA for 0603 side-emit — OK but at the edge check the GL0602UR01 rating. |
| Thermal | SGM4056 8-pin DFN, LDO | Charge: (5 − 3.9) × 0.138 = 0.15 W OK. LDO worst at battery 4.2 V, Wi-Fi 100 mA: 0.09 W + audio. OK. |
| Arduino/Eclipse (LCD) interface | ST7305 needs charge pump | values TBD (E4) |
| Firmware-only reset | long-press soft-off, watchdog | README covers; no hardware brown-out latch (acceptable) |

## Layout handoff constraints

- `[SPEC]` Flash six nets ≤ 3 mm (README), no vias; ground return under the flash.
- `[SPEC]` Crystal: no traces under, ground stitching — currently X1 C15/C17/L1 are 6–8 mm from the C3.
- `[TARGET]` RF CPW 50 Ω, ground vias ≤ λ/20, keepout under U5 (9.5 × 5 mm).
- `[TARGET]` Q2/SCR_3V3 bulk near FPC2; C6–C10 near their FPC pins (currently all in one column, 42 mm from FPC2 center).
- `[TBD-MEASURE]` C19, C20, C5, C18 are 6–9 mm from their supply/ADC pins — confirm the stated 7–8 mm in the real layout.
- `[SPEC]` Audio output pair routed together, short, away from the antenna; SDM/analog away from the crystal.

---

## Findings

| ID | Severity | Refdes | Issue | Evidence | Required action | Owner |
|---|---|---|---|---|---|---|
| M1 | MAJOR | D3, D1 | VBUS ESD path goes through the TVS into the clamp and back through D1's +5V rail clamp during a system-level ESD event | Netlist `+5V` = USB0 VBUS, C34, C35, D3, D1.5, Q1.1, D2.A, R3, R7, U1.1. USBLC6 has I/O clamps but no VBUS specific ESD on its +5V pin by design (it uses VCC as the clamp rail) | Add a dedicated VBUS ESD diode (e.g. ESD5V0-class) next to USB0, or accept with a system ESD/EFT test plan | HW |
| M1b | MAJOR | SW1, SW3, SW6, R14, U3 | Side keys are exposed metal (housing button head touches them), driving GPIO0/1/2 into the C3 with no series resistor and no ESD clamp; only GPIO2 is externally pulled up; GPIO0/1 exist only as internal weak PUs | Sheet 7: SW1/SW6/SW3 → net KEY3/KEY2/KEY1 with no other components; sheet 3: R14 only on KEY1; desc "KEY2、KEY3 用芯片内部上拉" | Add per-key series R (100–330 Ω 0402) and/or clip (CM1213A-style 2-ch ESD) plus 100 nF at the pad; or per-key 1 M PU if ESD part is skipped. At least document ESD test acceptance | HW |
| M2 | MAJOR (documentation + risk) | C16, R11, R10, Q2 | Strap analysis in SCH6 is misleading: GPIO8 ramp ≈ 3 ms with C16 (τ ≈ 10 ms), which *prevents* the "hold BOOT then plug-in" path in principle; real reason it works is R11 1 M + low threshold. Any future internal PU on GPIO8 or a smaller R11 breaks silently | τ = (10 k + 1 M) × 10 nF = 10 ms; 0.75 V / 3.3 V crossing at 2.9 ms; SCH6 desc says "只影响按住 BOOT 再插电" | Rewrite note using the numbers; consider C16 ≤ 2.2 nF or adding a strap-only PU (≥ 100 k) vs. R11 design choice; verify deep-sleep stub RTC also uses C16 | HW / FW |
| M3 | MAJOR (datasheet) | R14, U3 GPIO0/1 | Deep-sleep wake depends on internal PUs for GPIO0/1 (typ 45 k, WiN ≈ 10–60 k). Low PU reports are common on ESP pads; a weak PU makes wake keys sluggish and more noise-sensitive | C3 datasheet "R_PU 45 kΩ"; note that all deep-sleep wake pins on C3 datasheet require the pin to be driven/held | If any sourcing or ESP32 severity (known erratum) result confirms low PU, add 1 M external PUs per key — but current layout has no room; decide before the freeze; otherwise record as accepted with measurement | HW |
| M3b | MAJOR (datasheet) | U6 INP via R16, C28, SDM GPIO21 | SDM pin becomes input in deep sleep; the audio amp input sees its own VCC/2 bias through R16 100 k. No DC current if the amp is shut down, but depends on U6 shutdown-input leakage | Sheet 8; NS4150B SDK unknown | Datasheet: input bias current in shutdown, CTRL low; measure standby current with an SDM-idle state | HW / test |
| E3 | MAJOR (datasheet) | U1, D2, Q1, D3, R7 | Maximum VBUS handling unproven: Q1 Vgs = VBUS when USB present; VBUS > ~9 V violates AO3401A ±12 VGS(±10V rated); SGM4056 VIN max unknown; SMF5.0A standoff 5 V → clamps at 9.2 V max, near SGM4056 limit | AO3401A abs max VGS ±12 V; SMF5.0A VCL max 9.2 V @ 9.9 A (general datasheet knowledge) | Confirm SGM4056 VIN max; add a VBUS OVP (e.g. ~5.6 V zener on Q1 gate or a VBUS clampable PMOS) if SGM4056 max < 9 V. USB-PD sources only go above 5 V if requested, so risk is limited to faulty chargers — document acceptance | HW |
| M4 | MAJOR (user decision) | L1 | XTAL_P series 24 nH labelled "★ C3 是否需要按乐鑫清单核对，不要就贴 0Ω" and still open in README §10. It adds ≈ +0.06 ppm electrical shift and costs a 0402 part, but if the C3 hardware-design checklist does not require it, **the wrong value stays on the board/BOM silently** because it is a ★ item that ships as 24 nH | README §3/§10; SCH3 desc; BOM L1 "24nH ★"; placement L1 = MLG1005S24NHTD25 | USER: open the ESP32-C3 hardware-design checklist page, decide L1 = 0 Ω vs 24 nH, change `tools/schematic.js` + BOM + README ✔, quote source | USER |
| m1 | MINOR | D1, D3 | VBUS clamp points to the same node that feeds the 3.3 V data-line TVS I/O via D1; during ESD, current can be injected back into the 3.3 V D lines | Sheet 1 group "+5V 滤波 + TVS" and D1.5 on +5V | Optional: add 47–100 Ω/ferrite between +5V and D1's VBUS pin, or rely on clamp ordering (SMF5.0A is at connector vs USBLC6 near D1) | HW |
| m2 | MINOR | X1, C15, C17, L1 | Crystal and load caps are 6–8 mm from the C3; parasitic capacitance and noise pickup cause ppm error and jitter | placement.json distances | If the layout can still change: move the crystal and its caps within 3 mm and keep a solid ground under; otherwise measure frequency error | Layout |
| m3 | MINOR | C15/C17 | 18 pF load caps with CL 12 pF crystal give fsΔ if PCB stray >≈3 pF; the required Ccap depends on actual stray | Formula Ccap ≈ 2(CL − Cstray); README ★ | Keep 18 pF as a starting point; measure and adjust (14–18 pF range); C0G already specified | HW / test |
| m4 | MINOR (datasheet) | U2, C2, C18, C19–C22 | LDO stability with ≈21 µF ceramic on the output is unknown; some LDOs need an output-cap ESR range | Placement lists 3× 10 µF class ceramics | HE9073 stability note: verify, or add a small series R (0.1–0.5 Ω) if ESR-dependent | HW |
| m5 | MINOR | R7, LED1 | LED current at high VBUS (>5.25 V, e.g. faulty supply) rises; check GL0602UR01 forward max current | (VIN−VF)/2 k ≈ 1.4 mA at 5 V | Confirm LED If max; R7 2 k is fine at 5 V nominal | HW |
| m6 | MINOR (evidence) | U2 (report) | SCH2 sheet note still says U2 pinout "★ 按 HE9073 规格书核对" while README §10 marks it verified 11-26 — contradictory open items | SCH2 desc; README §10 ✔ | Update sheet note and README; cite revision of datasheet used | Doc |
| m7 | MINOR (doc) | BT+, BT−, SPK+, SPK− | Mechanically polarised wire pads (README: BT−=GND, BT+=BAT) but the schematic shows plain circular test points; orientation is not stated in SCH2 | tp symbols only | Add silkscreen/assembly drawing polarity note to schematic descriptions | Doc |
| m8 | MINOR (layout) | C14, U4 | C14 is ~4.4 mm from U4 with L3 routing; fine for 80 MHz but sub-optimal | placement | TARGET: ≤ 2 mm | Layout |
| m9 | MINOR (layout) | C11, C12, C26 | Schematic note says C12 → pin 15 (IOVCC), C11 → pin 16 (VCI), C26 → pin 5. Placed in one column pre-assigned to FPC pins; verify net-to-pad mapping | Sheet 6 | Check in EDA | Layout |
| m10 | MINOR | GPIO20/UART0 | GPIO20 still labeled U0RXD while used as the amp CTRL; accidental UART0 TX while the amp is enabled would toggle CTRL and click | Sheet 3 label | Note in firmware design: don't attach UART0 driver to GPIO20 | FW |
| m11 | MINOR | Buttons | README says holding the device with the key edge up, screen toward the user, the order is SW1/SW6/SW3; enclosure physical mapping of "up key" = SW1 must be confirmed so that "up" in the UI is the left button | README §3/§7 | Verify with an assembly draw | Mech / test |
| m12 | MINOR | R14 | GPIO2 external PU is 10 k; C3 boot strap with SW3 held is fine, but there is no series so a stuck key keeps GPIO2 low at the boot time. Already documented. No action | Sheet 3 | Accept | – |
| E1 | QUESTION | All | Datasheets referenced in README (YDP213H001-V3, SGM4056, HE9073, NS4150B, W25Q128, C3, AO3401A, RB168MM) are not in the repo, and the reviewer had no web access confirmation | README links | Provide datasheet revision hashes for the ★ claims | USER |
| E4 | QUESTION (datasheet) | C6–C10, C11, C12, C26 | Charge-pump cap values 1 µF/50 V are preliminary; some ST7305 reference circuits demand specific µF and voltage | Sheet 6 ★ | Datasheet Figure (application circuit) | HW |
| E5 | QUESTION (datasheet) | C32, R16/R18 | Bypass cap 1 µF and gain 300 k/Rin are assumed; typical BYPASS value in NS4150 datasheets is often 1 µF (confirm), gain table (300k / 150k / 75k) | Sheet 8 ★ | Check NS4150B user's manual | HW |
| E6 | QUESTION (datasheet) | Q2, LCD bus | Screen unpowered with 3.3 V SPI still driven → current through the display's internal ESD diodes. README mandates lines low/input; confirm ST7305 I/O pins are high-Z when VCI = 0 and that GPIO10/7/6/5/4 are placed in input/no-pull state before SCR_3V3 falls | Sheet 6 desc; README §4 | Datasheet I/O absolute maximums (VIN vs VCI = 0 V) | HW / FW |
| E7 | QUESTION | U2, VSYS | LDO headroom at Vbat 3.0–3.4 V during a 150–250 mA speaker burst; brownout risk and firmware policy | Load table | Measure; define low-battery audio limit | HW / FW |
| E8 | QUESTION (datasheet) | R15, U6 | CTRL VIL / VIH when GPIO20's reset-time internal PU fights R15 | R15 10 k | NS4150B logic input thresholds | HW |
| E9 | QUESTION | SDM/GPIO21 | Any persistent drive/GPIO hold on GPIO21 during deep sleep would inject audio into the amp (which is off) — harmless; but a driven SDM with amp on has DC offset through R16? (C28 blocks) — no DC. No action, listed for completeness | – | Accept | – |
| C2 | QUESTION → USER | C19/C20, C5 | README claims C19/C20 and C5 sit 7–8 mm from their pins; placement.json shows 6.2–6.9 mm from the C3 center, which is consistent after accounting for the pin edge. No issue, but many decoupling caps for one LDO form a loop if placed in a row. Confirm the C19, C20, C18, C2 order on the board so each cap is in the current path from LDO to the C3 | placement | Layout check | Layout |
| C3 | QUESTION (datasheet) | C18–C22 | Espressif reference C3 (no built-in flash) decoupling is usually 3 × 0.1 µF + 1 × 1 µF on VDD3P3 and one 1 µF on each VDDA / VDD3P3_RTC pin, with one bulk. Current set is 10 µF + 4 × 0.1 µF + 1.µF on VDDA — matches spirit. C21 on VDD3P3_RTC and C22 on VDDA — OK | sheet 3 | Cross-check with the reference drawing; the current set is acceptable | HW |
| C4 | QUESTION → USER | L2/C24/C25 | π-match values from another design, must be tuned on the antenna | sheet 5 | Keep ★; add a matching-pad/vias for L-slot tuning | RF test |
| C5 | QUESTION → USER | R16/R18, R17/C27 | Audio RC values are tuning items (README already lists them) | Sheet 8 | Accept ★, tune on sample | FW / test |

Severity scale: BLOCKER = will not work / damage; MAJOR = likely malfunction, reliability, or evidence gap on a safety-relevant item; MINOR = improvement; QUESTION = needs datasheet/firmware confirmation.

## Approved design decisions and waivers (to be recorded by user)

- No reverse-battery protection beyond Q1's body diode: to be explicitly accepted (or add protection).
- No battery voltage monitoring via ADC while in sleep: acceptable; period is controlled by the 1 M divider.
- USB data without series resistors: matches Espressif reference.
- Flash unpowered in deep sleep with the C3's VDD_SPI: per C3 datasheet.
- The "smoke-only" screen power sequencing: firmware-enforced; test on the first article.
- Soft power off (long press): acceptable.

## Verification and unresolved evidence

- **Connectivity:** generated from the source of truth; 78 parts, 55 nets, no orphan nets, no wire/net mismatches, main and jog variants clean. BOM ↔ schematic rels match via `build.js` (78/78).
- **Visual:** renders inspected for all 8 sheets; see `schematic-visual.md`.
- **Assumptions not verified here:**
  1. QFN-32 ESP32-C3 pin functions (LNA_IN 1, VDD3P3 2/3, XTAL_32K_P/N 4/5 = GPIO0/1, GPIO2 6, CHIP_EN 7, GPIO3 8, MTMS 9 … GPIO9 15, GPIO10 16, VDD3P3_CPU 17, VDD_SPI 18, SPIHD 19, SPIWP 20, SPICS0 21, SPICLK 22, SPID 23, SPIQ 24, GPIO18 25, GPIO19 26, U0RXD 27, U0TXD 28, XTAL_N 29, XTAL_P 30, VDDA 31/32, EP 33). This is the Espressif datasheet pinout as the reviewer remembers it; cross-check with the official datasheet drawing.
  2. **W25Q128JV pinout** as drawn (1 /CS, 2 DO/IO1, 3 /WP/IO2, 4 GND, 5 DI/IO0, 6 CLK, 7 /HOLD/IO3, 8 VCC). This is **not** standard JEDEC flash (standard is 5 DI, 6 CLK; Winbond has 3 /WP and 7 /HOLD, but 2/5 assignment must be verified against the W25Q128JV datasheet). If 2/5 is swapped, MISO and MOSI are exchanged and the board will not boot.
  3. SGM4056 IREF/IMIN formulas and EN#/PPR# internal pulls; VIN absolute maximum.
  4. HE9073A33 pin map, dropout voltage, minimum output capacitance.
  5. NS4150B pin map (1 CTRL, 2 Bypass, 3 INP, 4 INN, 5 VoN, 6 VCC, 7 GND, 8 VoP), logic thresholds, bypass value, gain network.
  6. ST7305 FPC pin assignment and charge-pump cap values; I/O behaviour when VCI = 0.
  7. RFANT5220110A0T matching/layout requirements.
  8. Espressif C3 hardware-design checklist: XTAL_P series inductor requirement and crystal load-cap values; deep-sleep wake pin recommendations; VDD_SPI behaviour in deep sleep; GPIO9 boot-hold timing.
  9. USBLC6-2SC6 line-to-VCC diode behaviour (backfeeding when VCC unpowered).
  10. User's SGM4056 and AO3401A ratings.
  11. PSRAM not used; no conflict.
  12. The QFN32 EP (33) must be grounded (schematic ties it to GND).

## Summary of ratings by block

| Block | Verdict |
|---|---|
| USB / charger / power path | OK with E3/m1/m5/m6 |
| LDO / rails | OK with m4/E7 |
| MCU / reset / boot | OK with M2/M3 |
| Flash | OK (E1 pinout check) |
| Crystal | OK with C1/m2/m3 |
| RF | OK, tuning (C4) |
| Display power | OK with M2/E4/E6/m9 |
| Keys | M1b / M3 |
| Audio | OK with M3b/E5/C5 |
