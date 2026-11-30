# Schematic visual audit — 单词机 word-card v0.4

- **Verdict: PASS WITH MINOR ISSUES (readability)** — no electrical approval implied.
- Adapter / source of truth: `tools/schematic.js` (generator → SVG → `site/index.html`).
- Connectivity exporter: `require('tools/schematic.js').check()` — 78 parts, 55 nets, 0 single-ended nets, 0 wire/net mismatches (main + jog variants). ERC equivalent is limited to orphan-net and wire-net-mismatch checks.
- Render method: each generated SVG exported at 2× with explicit CSS (the standalone SVG relies on page CSS, so the in-page render was reproduced), inspected full-page at 1100 px width.
- Protected artifacts: `data/eda/placement.json`, `tools/layout.js`, `docs/layout.svg` — **not changed**. No design file changed by this review.
- Visual-only fixes were not attempted (review-only mandate).

## Page-by-page

| # | Sheet | Result |
|---|---|---|
| 1 | USB-C 输入与保护 | Local wiring on USB-C, CC pulldowns and ESD chip; clear flow. The +5V rail runs *through* the USB-C symbol body (wire from B4A9 to the TVS group crosses the MCU-connector body where no pin exists), which is acceptable for a connector symbol but visually could be read as a connection. The ESD block has I/O labels on both sides of D1 (USB_DN in, USB_DN out) — label-only wiring, contradicts the humanizer "show local wiring" preference where a short wire would be clearer. |
| 2 | 充电、电源路径、LDO、电池采样 | Q1 is drawn with D left and S right, but body shows "G" rotated near the top; gate wire goes from below. The gate pin "1" is drawn *through* the S pad stub — **pin-to-pin visual ambiguity** (gate stub to +5V crosses the S-side stub visually). Worst sheet visually. The SGM4056 EP pin (9) hangs from the bottom edge without a wire or net label — it is GND by `ic` B-pin logic, so connected, but the stub shows no ground symbol. BT+/BT− floating at the bottom of the charger box without polarity context. |
| 3 | ESP32-C3 | Best sheet: all pins broken out with net labels, supporting blocks wired locally (decoûplage rail, reset/boot, crystal). The title block number ("SCH 3 / 共 8 张") and project text on a dark fill (CSS in site) — text is visible in the page. Notes numbering of decoupling caps is clear. Two cosmetic issues: the crystal block is well below the C3 (flow bottom-left), no local wire from the C3 XTAL pins to X1 (label-only), which for a clock is the classic "humanizer" complaint — a native wire would be clearer on sheet 3. |
| 4 | 外挂 Flash | Clean; all six SPI nets via labels, although desired per "memory controls native wires". Labels OK given cross-sheet. |
| 5 | RF | Clean, left-to-right flow with real wires through the π network; the "50Ω CPW" is a floating dash + text line, good. U5 pin 2 marked NC. |
| 6 | Screen FPC + power | FPC2 drawn with all 24 pins plus MP. Q2 gate wiring has a long wire crossing under C16 notches; gate-to-C16 junction drawn with an explicit dot. Notebook-style annotations under each description good. **FPC2 is a very tall box** taking ~87 % of vertical; fine. |
| 7 | Keys | Three switches with labels only. Visually thin but structured (humanizer: local wiring is impossible here — keys are physically distributed; labels OK). Jog variant exists. |
| 8 | Audio | Good flow left→right; the INN branch goes **upwards** (C29/R18 above the amp) while the rest flows left→right. Not incorrect but breaks expected flow slightly. C27 hangs below the AUD_LP junction. |

## Issues (readability only; routed to `schematic-humanizer`)

| id | Sheet | Severity | Issue | Action |
|---|---|---|---|---|
| V1 | 2 | minor | Q1 gate stub crosses under the S-side stub; pin numbers 1/2/3 placement ambiguous. | Redraw Q1 with gate on the left, S top/right; avoid crossing the gate wire under the source stub. |
| V2 | 3, 4 | minor | Crystal and flash are wired purely with net labels, though they sit next to the MCU. Clock particularly benefits from local wiring. | Draw X1/C15/C17/L1 with wires to C3 XTAL_P/N pins (humanizer step 3). Flash can stay labelled. |
| V3 | 2 | minor | U1 exposed pad (9) drawn as a floating stub, no GND symbol. | Add ground symbol. |
| V4 | 1 | minor | VBUS wire runs under/through the USB-C body; D1 I/O1 and I/O2 each have two same-named labels on opposite sides (left and right) — a reader can think they are two different nets. | Move the +5V port outside the connector box; draw D1 pass-through with a short wire from pin 6 to pin 1 (and 4→3) or a single pass-through symbol. |
| V5 | 2 | minor | BT+/BT− test-pad circles float inside the charger box; meaning (battery leads) unclear. | Move outside, add "接电池" and polarity. |
| V6 | 8 | minor | INN branch flows upward against the sheet flow; C29 above R18. | Mirror so INN enters from the left/lower side. |
| V7 | all | info | Title-block project/title text uses site CSS fill that is near-invisible in the admin's dark theme CSS? In the in-page render it was visible with default CSS; in standalone SVG export the fill defaults to red for power and black for text. Confirm in `site/index.html` dark and light themes, and in the image export used by the web page. | Check contrast on the page dark theme. |
| V8 | 2, 6 | info | The "★" items in notes are useful but several ★ decisions (U2 pinout verified) contradict README §10 — update after user closes them. | Doc sync after decision. |

## Density / edge checks
- No clipped text at page edges; descriptions wrap correctly (checked longest lines on sheets 2, 3, 6).
- No overlapping labels or junctions on any render.
- Jog variant (sheet 7 alternate) was generated and connectivity-checked in code (SW3/SW6 removed, SW1 changed); not separately rendered in this audit.
- No annotation hides a wire.

## Completion
- Adapter: generator-owned SVG; connectivity exported by the generator's own checker; no independent netlist tool available in the repo, so comparison basis is generator-internal plus a full `node tools/build.js` pass (BOM ↔ schematic 78/78).
- ERC/lint: generator checker (no other ERC tool).
- Remaining limitation: visual judgement only; electrical findings are in `circuit-review.md` and must not be read as approved by this PASS.
