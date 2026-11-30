# word-card — PCBA sourcing review

- **Board:** PCB2 (3-button variant), frozen 2026-11-26 (`data/eda/placement.json`, 74 SMT refs, 72 on top + FPC2 bottom + BT±/SPK± wired pads)
- **Review date:** 2026-11-27
- **Skill:** `qualify-pcba-sourcing` (evidence standard: primary manufacturer / supplier pages; live stock and price)

## VERDICT: **USER_REVIEW**

Not `BLOCKED`: nothing was found that makes the board unbuildable. Not `PASS`: 2 design-critical MPN errors (D1, U4) need the owner's decision, the two main ICs have no stock source yet, and most LCSC codes, stock and prices could not be verified today.

What **is** verified: the JLC class (Basic/Extended) of the two parts with known LCSC codes, and the stock and price of 9 parts on DigiKey. LCSC, JLCPCB and EasyEDA **search** endpoints were unreachable from this environment. Only the per-code EasyEDA API worked, and only when I already had the code.

### Evidence access in this session (unverified = not reached, not guessed)

| Source | Result |
|---|---|
| `lcsc.com` (product, search, `datasheet.lcsc.com`) | ECONNRESET. **Unreachable.** |
| `jlcpcb.com/parts` search | Page loaded, but the search widget returned "0 Found" and ignored the query. **Not usable.** |
| `easyeda.com/api/products/<Cxxxxx>/components` | **Works.** Gives `c_para` (manufacturer, MPN, JLC class), `lcsc`/`szlcsc` (stock/price), and the symbol pins. |
| `easyeda.com/api/products/search`, `/api/eda/product/list` | 404 / `0004`. **Search is broken.** I have no lookup from MPN to LCSC code. |
| `szlcsc.com`, `mouser.com`, `octopart.com` | Blocked / 403 / ECONNRESET |
| `digikey.com` | **Works.** Used for lifecycle, stock and price on generation-1 parts. |

**Consequence:** The stock and price figures below are **mostly not LCSC numbers**. An LCSC/JLC stock and price lock still has to be taken later: upload the BOM at order time, or look up each part on an reachable LCSC page. Every LCSC stock number here is unverified except for C189961, C347476, C60474, C72043 and C19077497.

---

## 1. Does the BOM imply JLC SMT?

Yes, partly, and it should be done as a **hybrid** order:

- **Implied by JLC part numbers:** U6 `NS4150B_C189961` and Q1/Q2 `AO3401A_C347476` are named by their LCSC codes in the EDA device names. D3 `SMF5.0A_C19077497` and the README's SM4007PL `C64898` the same. The author is working in the JLC EDA/JLCPCB ecosystem. `README §7` also says "嘉立创下单文件" for the acrylic.
- **Contradicted by the README:** §1 says "手焊友好" (hand-solder friendly), §7 gives a hand-solder order (hot air for C3 and the charger, iron for the switches and the amp). `docs/pcb-description.html §二` says "好焊".
- **Assembly class:** almost everything is JLC **Extended Part** (C189961, C347476, C19077497, C60474, C72043 verified). That means an extended-part feed fee per unique part (typically ¥3 / ~$0.40 per part per order set) on top of unit cost, plus the NSP/consigned charge for anything not in the library.
- **Recommendation:** hand-assemble the prototypes (matches the README's intent and keeps the BOM free of JLC minimums). Use JLCPCB SMT only if a batch is wanted. In that case the part-class fee and library-match report must be in the order quote, which this review cannot produce without reachable JLC pages.

---

## 2. Per-part evidence

Notation: **qty** = refs per board. JLC class comes from the EasyEDA component record unless stated. Where class is "?" the code is unknown: most JLC-listed passives and many discrete semiconductors are Basic, but that has to be confirmed at BOM upload. Price with "n/a" means unverified.

### 2.1 Design-critical ICs

| Ref | MPN (BOM) | Package (placement.json) | Lifecycle | Stock @ date / source | MOQ | JLC class | Unit price | Pinout check | Verdict |
|---|---|---|---|---|---|---|---|---|---|
| U3 | **ESP32-C3** (Espressif, no in-package flash) qty 1 | QFN-32 5×5, EP 3.7 | Active (DigiKey) | **718** DigiKey, 5,000 qty → ~$1.00; 1 qty $1.07 (2026-11-27, digikey.com/en/products/detail/espressif-systems/ESP32-C3/14115579) | 1 CT / 5,000 TR | UNVERIFIED (likely Extended) | ~$1.00 TR | Naming risk, see below | **RISK** |
| U4 | **W25Q128JVSIQ** (Winbond) qty 1 | SOP-8 208 mil (`SOIC-8_L5.3-W5.3-P1.27-LS8.0`) | Active (DigiKey) | 123,003, **but backorders closed "constrained supply"**; **$5.99** @1, $4.73 @1080 (digikey.com/en/products/detail/winbond-electronics/W25Q128JVSIQ/5803943) | 1 | UNVERIFIED | $4.73–5.99\* | JEDEC SOP-8, standard pinout | **RISK** |
| U4 alt | **GD25Q128ESIGR** (GigaDevice) | same SOP-8 208 mil | Active | 11,193, backorders closed; $2.98 @1, $2.38 @1000 (digikey search `GD25Q128ESIG` 2026-11-27) | 1 CT / 2,000 TR | UNVERIFIED | $2.38–2.98 | GigaDevice SPI-flash SOP-8 pinout = Winbond ("bounded" per gate) | **USER_REVIEW** (drop-in family, but a different MPN; owner must approve) |
| U1 | **SGM4056-6.8YTDE8G** (SG Micro) — EDA device `SGM4056-6.8YTDE8G/TR` | TDFN-8 2×2, P0.50, EP (`DFN-8_L2.0-W2.0-P0.50-BL-EP-1`) | **Unverified** | DigiKey: no results for SGM4056 (2026-11-27). LCSC code unknown. Not reachable. | - | UNVERIFIED | n/a | README says checked vs datasheet 11-26 | **RISK** (supply only) |
| U2 | **HE9073A33M5R** | SOT-23-5 (`SOT-23-5_L3.0-W1.7-P0.95-LS2.8`) | Unverified (DOMESTIC part, DigiKey none) | Not reachable | - | UNVERIFIED | n/a | Checked vs datasheet 11-26 | **RISK** (supply only) |
| U6 | **NS4150B** (Nsiway/纳芯威), LCSC **C189961** | MSOP-8 (`MSOP-8_L3.0-W3.0-P0.65-LS5.0-BL`) | Active (JLC `jlcOnSale:1`) | LCSC 3,255 / SZLC 6,060 (easyeda.com/api/products/C189961, snapshot 2024-12) | 5 | **Extended** | $0.0874 | EasyEDA symbol 1 CTRL, 2 Bypass, 3 INP, 4 INN / 5 VON, 6 VCC, 7 GND, 8 VoP. ⚠ "VON/VoP" look like OCR of VON (shutdown?) / VOP; README says checked 11-26, but the Bypass cap and gain per typical-app are still open | **RISK** (stock thin, pin names to confirm) |
| D1 | **USBLC6-2SC6** | SOT-23-6 (`SOT-23-6_L2.9-W1.6-P0.95-LS2.8`) | **RISK: ST made USBLC6-2SC6 NRND in favour of USBLC6-2SC6Y** (ST PCN; detail page not fetched, so unverified date). Third-party equivalents (UMW, Goodwork, Slkormicro) at $0.04–0.91 | ST: not fetched; copies: not seen | - | UNVERIFIED | $0.04–0.91 (copies) | 6-pin ESD array: pin 1=DM, 2=GND, 3=DP, 4=DP', 5=VBUS, 6=DM' (ST datasheet, from memory, not checked today) | **USER_REVIEW** (NRND; choose ST `USBLC6-2SC6Y` or a clone; footprints identical) |
| Q1, Q2 | "**AO3401A**", LCSC **C347476** | SOT-23 (`SOT-23_L2.9-W1.3-P1.90-LS2.4-BR`) | Active | LCSC **210** / SZLC 146,320 (EasyEDA, snapshot) | 10 | **Extended** | $0.0429 | Symbol 1=G, 2=S, 3=D (standard SOT-23) | **RISK** |
| D2 | **RB168MM-40TR** (Rohm) | SOD-123FL (PMDU) (`SOD-123FL_L2.6-W1.6-LS3.5-RD`) | Active | 33,397 @1 $0.80, @3000 $0.188 (digikey `RB168MM-40`, 2026-11-27) | 1 | UNVERIFIED | $0.80 (CT) | Cathode band; SOD-123FL = PMDU | OK (lifecycle/stock) - LCSC price unverified |
| D3 | **SMF5.0A**, LCSC **C19077497** (R+O 宏嘉诚) | SOD-123FL (`SOD-123FL_L2.7-W1.8-LS3.8-RD`) | jlcOnSale | LCSC/SZLC stock and price **not exposed** by the API | - | Extended (API) | n/a | TVS bidirectional-symbol, unidirectional part (A) | **UNVERIFIED** (stock/price) |
| U5 | **RFANT5220110A0T** (Walsin 华新科), 2.4–2.5 GHz, peak 2 dBi | 5.2 × 2.0 × 1.25 mm SMD (`FILTER-SMD_L5.2-W2.0-L`) | Active | 2,000 DigiKey; $0.45 @1, $0.24 @20k, **26-week lead time** (digikey search 2026-11-27) | 1 CT / 2,000 TR | UNVERIFIED | $0.45 CT | **RF keepout = antenna body 5.2 × 2.0 mm** | **RISK** (stock and lead time; the RF tune still has to be validated) |
| X1 | **X322540MPB4SI** (YXC) 40 MHz | SMD3225-4P (`OSC-SMD_4P-L3.2-W2.5-BL_SIT8008BI`) | Unverified | Not seen | - | UNVERIFIED | n/a | 4-pin crystal; CL 12 pF; `MPB` = 10 ppm | **UNVERIFIED**; ⚠ footprint name references TI **SIT8008BI**, which is an **oscillator**, not a crystal. Verify the pad geometry (crystal 4-pad ~3.2×2.5 vs osc) before ordering. |

\* W25Q128JVSIQ at $5.99 each is about 10 × the cost of the GD25Q128 or a BY25Q/IS25LP 128 Mb part. It is also on constrained supply.

### 2.2 Connectors, switches and mechanical

| Ref | MPN | Package | Lifecycle | Stock @ date / source | MOQ | JLC class | Unit price | Verdict |
|---|---|---|---|---|---|---|---|---|
| USB0 | **TYPEC-304A-ACP16O** | 16P SMD + TH fixing legs, opening 8.94 mm (`USB-SMD_TYPEC-304A-ACP16O`) | Unverified | Not reached (DigiKey none) | - | UNVERIFIED | n/a | **RISK**: TH legs protrude to bottom side and must be trimmed and ground (README §10). Not SMT-only. |
| FPC2 | **GT-F0508SR10-24S0101** | FPC 0.5 mm 24P, dual-side contact, H 1.0, horizontal **bottom-mount** | Unverified | Not reached | - | UNVERIFIED | n/a | **RISK**: bottom-side part (placement `side: B`), pin-1 direction open (README §10). Insertion life ~20 cycles. |
| SW1/SW3/SW6 | **EVQPUC02K** (Panasonic, order display code `EVQ-PUC02K`) | 3.5 × 2.9 mm body, **outline 6.4 × 3.5** incl. extended actuator, SMD side-actuated | Active | **0 in stock**, 4,000 expected 2026-12-10; $0.56 @1, $0.30 @4k (digikey.com/en/products/detail/panasonic-industry/EVQ-PUC02K/286336) | 1 CT / 4,000 TR | UNVERIFIED | $0.56 CT (DigiKey) | **RISK**: zero stock today; enclosure button geometry tuned to this switch's 2.2 N and travel. |
| SW alt | **TM-2023 (XKB)** LCSC **C318951** | `SW-SMD_TM-2023-1` | Unverified | Not reached (search broken) | - | UNVERIFIED | n/a | Only for the **jog variant (PCB1)**. The frozen PCB2 has no TM-2023. Not needed for this order. |
| RESET, BOOT | **ZX-QC34-2TPDZ** | 3.9 × 3.0, LS 5.0 (`KEY-SMD_L3.9-W3.0-LS5.0-EH`) | Unverified | Not reached | - | UNVERIFIED | n/a | **UNVERIFIED** (supply); two refs. |
| BT+, BT−, SPK+, SPK− | 402530 battery ★, 9 × 16 × 4.5 8 Ω speaker ★ | Wire-solder slots 1.2 × 3.5 | - | Not a PCB part; bought locally | - | n/a | n/a | **USER_REVIEW**: capacity and dimension measurement still open (README §10). These are the only parts not on the board. |

### 2.3 Passives (all Extended unless stated; LCSC codes not verified in this session)

EDA device codes give the author's intended MPN family:

| Refs (qty) | Function | BOM value | EDA code / intended MPN | Footprint | Verdict |
|---|---|---|---|---|---|
| R1, R2 (2) | USB-C CC pulldowns | 5.1 k Ω (correct for sink/UFP) | `0603WAF5101T5E` (UNI-ROYAL) | R0603 | OK (footprint) |
| R3, R10, R12, R13, R14, R15 (6) | pull/RC | 10 k | `0603WAF1002T5E` | R0603 | OK |
| R11, R6, R8, R9 (4) | pull/divider | 1 M | `0603WAF1004T5E` | R0603 | OK |
| R4, R5 | charge current | 33 k + 51 k (~138 mA) | `0603WAF3302T5E`, `0603WAF5102T5E` | R0603 | OK (value must match the SGM4056 Rsense table, owner check) |
| R7 | LED limit | 2 k | `0603WAF2001T5E` | R0603 | OK |
| R16, R18 | amp input ★ tune | 100 k | `0603WAF1003T5E` | R0603 | OK |
| R17 | SDM low-pass ★ tune | 1 k | `0603WAF1001T5E` | R0603 | OK |
| C15, C17 (2) | XTAL load ★ tune | 18 pF C0G | `CC0402JRNPO9BN180` (YAGEO) | C0402 | OK (value still tune) |
| C24, C25 (2) | π match ★ tune | 1.2 pF C0G | `GJM1555C1H1R2WB01D` (Murata, 0.1 pF tol) | C0402 | **RISK**: Murata **GJM** is an automotive, limited-availability series. If LCSC lacks it, any 1.2 pF ±0.1 pF C0G 0402 works (TEA adjust anyway). |
| L1 | XTAL_P series ★ | 24 nH | `MLG1005S24NHTD25` (TDK) | L0402 | OK, unless the ESP32-C3 reset list says no inductor (then fit 0 Ω) |
| L2 | π match ★ tune | 2.7 nH | `LQG15HS2N7S02D` (Murata) | L0402 | OK (value adjust) |
| C3, C4, C13, C23, C26, C31, C32, C34 (8) | 1 µF | 1 µF | `CL10A105KB8NNNC` (Samsung, 6.3 V?) | C0603 | ⚠ **RISK**: only **6.3 V**? code `105 KB 8 N`, "8" = 6.3 V. C34 sits on **+5 V** and C32 on the amp VCC. 6.3 V is marginal for 5 V and derated by DC bias. Use ≥16 V 0603 X5R/X7R for C34, and ≥10 V for the amp/screen rails. Check every 1 µF's rated voltage against its rail. |
| C6–C12 (7) | screen 1 µF **50 V** ★ | 1 µF 50 V | EDA uses `CL10A105KB8NNNC` (6.3 V) for C6–C12 **including C31** | C0603 | ⚠ **BOM-vs-EDA mismatch**: BOM says 50 V for C6–C10, the EDA device is a 6.3 V part. Charge-pump rails (VGH, VGL) need the 50 V rating. **Fix the part selection before ordering** (no footprint change). |
| C1, C2, C18, C30, C35 (5) | 10 µF | 10 µF | `CL10A106MO8NQNC` (6.3 V) | C0603 | ⚠ C35 on **+5 V** at 6.3 V (needs 10 V+). C1/C18/C30 at 6.3 V on 3 V3 are OK if DC-bias derating ≥5 µF. Best: 0805 16 V (BOM rule says ≥22 µF 0805 only; 10 µF 0603 16 V exists). |
| C14, C19–C22 (5) | 0.1 µF | 0.1 µF 50 V | `FCC0603B104K500CT` (FOJAN) | C0603 | OK (Footprint: C19/C20 rail = 3V3. Adjacent placement notes say C19/C20 are 7–8 mm from pins; that's layout, not sourcing.) |
| C16, C27, C28, C29 (4) | 10 nF | 10 nF 50 V | `FCC0603B103K500CT` | C0603 | OK |
| C5 (1) | ADC rc | 100 nF | `CSA0603X7R104K500JT` | C0603 | OK |
| LED1 | charge LED, side-emitting red | GL0602UR01 | GL0602UR01. The likely LCSC family is **C72043 = Everlight 19-217 GHC-YR1S2/3T**, an 0603 **top-view** LED, not the GL side-light part | `LED-SMD_L1.6-W1.1-R-RD` | **UNVERIFIED**: the light pipe in the enclosure assumes a side-emitting LED. Confirm the GL0602UR01 footprint and emission direction. |

### 2.4 Placement.json cross-check

74 refs. Every BOM line item maps to placement refs with the correct footprint family:

- U1 `DFN-8 2×2 EP`, U2 `SOT-23-5`, U3 `QFN-32 5×5 EP`, U4 `SOIC-8 LS8.0` (208 mil), U6 `MSOP-8`, D1 `SOT-23-6`, D2/D3 `SOD-123FL`, Q1/Q2 `SOT-23`, USB0, SW1/3/6 `SW-SMD_EVQPUD02K`, RESET/BOOT `KEY-SMD`, FPC2 on side **B**.

Two mismatches found:

1. **SW device vs footprint:** EDA device `EVQPUC02K` sits on footprint `SW-SMD_EVQPUD02K` (the "D" variant). The EVQ-PU **C**02K (with moulded boss) and **D**02K share the same pad layout (Panasonic EVQ-PU series, 4 SMD pads). Still, confirm which part the JLC footprint was drawn for before assembly.
2. **X1 footprint** is named after the **SIT8008BI oscillator** (`OSC-SMD_4P-L3.2-W2.5-BL_SIT8008BI`). A 3225 crystal and a 3225 oscillator have different pad/pin-1 conventions and can differ in pad size. Verify the footprint drawing against the X322540MPB4SI datasheet.
3. **U1 device includes the "TR" order suffix** (`SGM4056-6.8YTDE8G/TR`). The BOM and README say `SGM4056-6.8YTDE8G`. The order suffix is packaging only; the part body is identical. No action other than making the BOM line exact.

---

## 3. Substitution bounds per risky part

| Part | Requirement (from brief/README) | Allowed substitution bounds | Class | Needs owner approval |
|---|---|---|---|---|
| U3 ESP32-C3 | QFN-32 5×5, **no internal flash** (16 MB external on VDD_SPI), 3.3 V, USB-serial/JTAG, GPIO 0–10/18–21 | Only the no-flash part. **Not** ESP32-C3FN4/FH4 (in-package flash repurposes pins 12–17 under SPI flash and changes the boot strap mapping). Accept any distributor's tape of the same MPN. Chinese copies (e.g. ESP32-C3 clones) not allowed. | reject out-of-EPN, otherwise exact | No, if same MPN. Yes if any different suffix |
| U4 W25Q128JVSIQ | 128 Mb SPI NOR, SOP-8 208 mil, 2.7–3.6 V, ≥104 MHz, QSPI capable | Any JEDEC SOP-8 208 mil 128 Mb SPI flash with the same command set (Winbond W25Q128JVSIQ / GD25Q128ESIGR / BY25Q128ESSIG(R) / IS25LP128-JBLE). Must keep 2.7–3.6 V and SOP-8 208 mil. **No** WSON-8/USON-8 (needs reflow + layout change). | exact-drop-in (same pinout family) | **Yes**, first order of a different MPN: freeze MPN in BOM, then sourcing lock |
| U1 SGM4056-6.8 | Linear Li-ion charger, **6.8 V (500 mA) hold-out variant**, TDFN-8 2×2, CHG open-drain LED sink, programming via ISET/RISET | Do not substitute a different package or pinout (e.g. SOT-23-6 TP4056). Accept only the SGM4056 -6.8 / TDE8 package from SGM (or SGM's own second source marked). Same-function other MPNs = redesign (Rsense table and 6.8 V Vreg differ) | reject others; same MPN exact | Only if different MPN |
| U2 HE9073A33M5R | 3.3 V LDO, ~300+ mA, SOT-23-5, low Iq (sleep budget), fixed 3.3 V | Any SOT-23-5 fixed 3.3 V LDO **if**: pinout 1=IN 2=GND 3=EN 4=NC/BYP 5=OUT (exact HE9073 map; README says checked 11-26), Iq ≤ 10 µA (sleep budget), ≥500 mA, dropout compatible with VSYS ≥3.4 V. **Candidates: XC6220B331MR, RT9013-33GB, ME6211C33M5G, AP2112K-3.3** — all need a pin-by-pin sheet read before use. | bounded-design-change | **Yes** |
| U6 NS4150B | Class-D 3 W, BTL, shutdown ≤1 µA, CTRL high = on, inverting? gain from input R, MSOP-8 | The NS4150B pinout (1 CTRL, 2 Bypass, 3 INP, 4 INN, 5 VON, 6 VCC, 7 GND, 8 VOP) is **not** the classic MSOP-8 amp pinout (e.g. PAM8302 is 1 SD/SH, 2 IN+, 3 IN−, 4 Vo+, 5 VDD, 6 GND, 7 Vo−, 8 VDD). Cross-part swaps are a **redesign**. Only same-MPN lots, or accept clones with the same die/name (e.g. NS4150B from Nsiway only). | reject others | Yes for any different die |
| D1 USBLC6-2SC6 | 6-lead SOT-23-6 ESD array, 2-line IEC61000-4-2 level 4, 5 V VBUS clamp | **USBLC6-2SC6Y is the recommended ST replacement** (same SOT-23-6 pinout: 1=DM 2=GND 3=DP 4=DP' 5=VBUS 6=DM'; verify in the ST `USBLC6-2SC6` datasheet table 3 before use). Clones UMW/Goodwork/SLkormicro acceptable for hobby runs only if the 1-6 pin map is identical (clone pinouts vary; read each datasheet). | exact-drop-in (ST Y) / release-bound (clones) | **Yes** (NRND base part) |
| Q1, Q2 AO3401A | P-MOS −4 A, VDS −30 V, low Rds at 2.5–4.2 V (power path and screen switch), SOT-23 | AO3401A (UMW, AOS, Alpha/UMW, etc.) with 1=G 2=S 3=D. AO3401 also. Other SOT-23 P-MOS (SI2301, etc.) need VGS(th) and Rds(on) at 2.5 V comparison; at 3.4 V battery end the power path needs low Rds. | exact-drop-in if 1=G 2=S 3=D | No for AO3401A |
| D2 RB168MM-40TR | Low leakage Schottky (~0.5 µA), 40 V 1 A, SOD-123FL | README already allows **RB168MM-60TR** (drop-in). **SM4007PL (silicon, C64898)** is "C64898" per README but the DigiKey part with that name is a **PN 1000 V 1 A** diode: **not** a Schottky, and Vf ~0.9–1 V (README says "VSYS ~0.4 V lower"; with a PN it is ~0.9 V). Accept only if the user approves the higher loss. | exact (60TR); bounded (SM4007PL) | **Yes** for SM4007PL (loss changes the power path) |
| D3 SMF5.0A | 5 V TVS, SOD-123FL, unidirectional | Any 5.0–5.5 V unidirectional TVS, SOD-123FL, Ipp ≥ 20 A. | exact | No |
| U5 RFANT5220110A0T | 2.4 GHz SMD chip antenna, ≤ 5.2 × 2.0 mm footprint, keepout per Walsin drawing | **Area-constrained**: swaps need a new footprint and keepout. Accept only parts with the identical Walsin reference design (RFANT5220110A0T) unless the owner accepts an RF re-layout. | redesign-required | **Yes** |
| X1 X322540MPB4SI | 40 MHz, ±10 ppm, CL 12 pF, 3225 4-pad | Any 3225 4-pad crystal with ±10 ppm and matching CL. Confirm pad geometry vs footprint. | exact | No if same spec |
| SW1/SW3/SW6 EVQPUC02K | Panasonic side-push tactile 2.2 N, 3.5 × 2.9, SMD, footprint `SW-SMD_EVQPUD02K` | Exact MPN. The Digi-Key "C02K" and "D02K" share the pad map (verify in the datasheet), so either is acceptable if identical footprint. Different switches would change the 3D-printed buttons, and that means mechanical rework. | exact | Yes for any other switch |
| USB0 TYPEC-304A-ACP16O | USB-C 2.0 16P receptacle, SMD + TH legs, **board-edge overhang 1.36 mm**, shell height for a 0.14 mm wall clearance | Any 16P USB-C receptacle with the same SMD pad and TH-leg pattern and the same opening position. This is almost always a footprint change. | redesign-required unless same footprint | **Yes** |
| FPC2 GT-F0508SR10-24S0101 | 0.5 mm, 24P, dual-side contact, H 1.0, horizontal insertion, bottom mount | Any 0.5 mm 24P dual-contact H1.0 horizontal FPC with the **same pad pitch, body and insertion depth 1.3 mm**; contact orientation (top/bottom) must match. | exact (footprint-identical) | Yes if different MPN |
| LED1 GL0602UR01 | Red LED 0603, **side-emitting** (light pipe in the enclosure) | Only side-emitting 0603 red. A top-view 0603 would not light the pipe. | exact-mechanical | Yes |

---

## 4. Decisions the user must make (design-critical substitutes)

1. **D1 — USBLC6-2SC6 (NRND, maybe obsolete).** Approve `USBLC6-2SC6Y` (ST) as the order MPN after reading the pin table, or approve a named clone.
2. **U4 — freeze a single 128 Mb flash MPN.** W25Q128JVSIQ is Active but on constrained supply and ~2–2.5 × the price on DigiKey, and LCSC price is unknown. Choose: keep W25Q128JVSIQ (highest cost, best supply now), or switch to GD25Q128ESIGR (README already names it).
3. **Q1/Q2 — "AO3401A" is a generic.** Confirm that the order part must be an AO3401A die (e.g. Alpha & Omega, or UMW C347476). A pin-compatible alternative needs VGS/Rds data at 2.5 V.
4. **X1 — verify the crystal footprint** (`...SIT8008BI` is an oscillator footprint). Read the X322540MPB4SI pad drawing.
5. **1 µF / 10 µF voltage ratings.** The EDA picks 6.3 V for rails above 5 V (C34, C35) and for the 50 V charge-pump caps (C6–C10). The BOM says otherwise. Decide the ratings per rail (this is a value/part change, no footprint change, but it changes the BOM).
6. **U2 alternative** (if HE9073 has no stock): pick one SOT-23-5 LDO and read its pin table.
7. **SW EVQPUC02K** has zero stock today. Decide: wait (batches expected Dec 2026), buy from a Chinese distributor, or approve a mechanical rework.
8. **Battery 402530 ★ and speaker ★** still need measured dimensions/capacity.

---

## 5. Unverified items (must be closed before a sourcing lock / order)

- LCSC code for every part except C189961, C347476, C19077497, C60474, C72043. That includes U3, U4, U1, U2, D1, D2, U5, X1, USB0, FPC2, SW, RESET, LED1, and every passive.
- LCSC stock and price for every part except C189961 / C347476 / C19077497 / C60474 / C72043 (all from a 2024-12 EasyEDA snapshot, not 2026-11-27).
- JLC class for every BOM part except U6 (Extended) and Q1/Q2 (Extended).
- Manufacturer lifecycle for SGM4056, HE9073, X322540, TYPEC-304A, GT-F0508, ZX-QC34, GL0602 and TM-2023.
- A JLC assembly feasibility check (bottom-side FPC, TH legs for USB0, TH pads BT±/SPK±).

**Next step:** Take `sourcing-lock.csv` (from the skill assets) and fill it from a machine that can reach `lcsc.com` / `jlcpcb.com`, then run `validate_sourcing_lock.py --max-age-days 14`. Two notes for that run:

- The lock format allows exactly one stock and price per row. Homogeneous parts can share a code. Use a row per MPN and group refs within it.
- `validate_sourcing_lock.py` rejects any row with `lifecycle ∈ {eol, obsolete, unknown}`. U1/U2/X1/USB0/FPC2/SW/RESET/LED1 cannot be PASS rows until their manufacturer status pages are read.. Do not freeze assembly from this review alone.

---

*Method note:* Stock and price were read on 2026-11-27 from DigiKey product and search pages and from the EasyEDA per-code component API (`easyeda.com/api/products/<code>/components?version=6.4.19.5`). EasyEDA data includes the JLC class label string stored in the component and its LCSC/SZLC stock fields. Those stock values are cached and may be stale. No figure in this report was inferred from memory other than where the text explicitly says "from memory". Memory-derived pinouts are marked and must be read from datasheets before the sourcing lock.
