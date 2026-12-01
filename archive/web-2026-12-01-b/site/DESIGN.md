# Moonbow Website — Design & Positioning System ("The Signal Timeline")

## Phase 0: Brief

- **Subject:** **Moonbow** — native Windows 10/11 (x64) video, music, and torrent media player written in C++20, Win32, Direct2D/DirectComposition, and libmpv (GNU GPL-3.0). Domain: `https://moonbow.angleford.co`, repo: `https://github.com/Piwqust/moonbow`.
- **Audience:** Windows film/series/anime viewers, audiophiles, and colorists/editors who want a fast, calm player that never hits a ceiling when they need studio scopes, calibrated VU/EBU R128 meters, RAM-only torrent streaming, or multi-monitor workspaces.
- **Job of the site:** Present Moonbow cleanly in a **centered single-column layout (`max-width: 1080px`)** where every chapter feels unmistakably like Moonbow's own screening room and playback deck — zero borrowed SaaS templates, zero dot-matrix or dual-card clichés.
- **Stack:** **Astro 6** (static HTML, `ClientRouter` page transitions) + **GSAP** (`ScrollTrigger`, `SplitText`) + **Lenis** + Canvas 2D / WebGL2 real-math Colorist & EBU R128 benches.

---

## Phase 1: Concept Card ("The Signal Timeline")

- **Idea:** The entire centered website behaves like Moonbow's own screening room and signal timeline: calm cinema obsidian and warm projection silver at rest, opening into real calibrated studio instruments chapter by chapter as you scrub down the page.
- **Metaphor:** Reference cinema monitor and broadcast playback deck — SMPTE timecode `00:00:00:00`, chapter ticks, analog VU tungsten warmth, and calibrated Rec.709 phosphor.
- **Signature:** The precision **top Cinema Timeline Rail** synchronized 1:1 to scroll via GSAP's ticker (`[data-timeline-bar]` + live SMPTE timecode `00:00:00:00` → `00:04:40:00` with idle sub-frame pulse), paired with the **Playable Screening Frame** seekbar chapter switcher in the hero and live browser-computed Colorist & VU/R128 benches.
- **Emotion:** Quiet screening-room authority in the first 3 seconds, then progressive revelation of studio depth without clutter.
- **Motion verb:** **Scrub & aperture** — calibrated detents (`expo.out` / `power3.out`), shutter-like `clip-path` reveals, pointer-side flood fills on primary buttons.
- **Screenshot:** Hero centered headline *"Сначала просто плеер. / Потом целая студия."*, clean pills, and the real Moonbow screen beneath with its 5-chapter bottom seekbar scrubber.

---

## Phase 2: Art Direction System

### Palette (Cinema Obsidian + Warm Silver + Analog Tungsten)
- `--c-bg`: `#07080A` (screening-room obsidian)
- `--c-surface`: `#0E1014` (deck surface)
- `--c-surface-2`: `#15181F` (recessed instrument bay)
- `--c-fg`: `#F2F0EB` (warm projection-screen silver-white)
- `--c-muted`: `#A3A6B0` (AA contrast > 7.2:1 on `#07080A`)
- `--c-dim`: `#858994` (AA contrast > 5.0:1 on `#07080A`)
- `--c-line`: `rgba(242, 240, 235, 0.11)` (precision hairlines)
- `--c-line-strong`: `rgba(242, 240, 235, 0.24)`
- `--c-accent`: `#E6B86A` (warm analog VU tungsten amber — focus rings, active playhead, active chapter markers)
- `--c-peak`: `#E05252` (+3 VU redline / clipping indicator only)
- `--c-curtain`: `#0A0B0E`

### Typography
- **Display & UI:** `Onest` (self-hosted Cyrillic + Latin variable `.woff2`). Upright, tight-tracked (`-0.04em`), warm silver `#F2F0EB` with muted silver `#A3A6B0` secondary line (no italic-word cliché).
- **Telemetry & Mono:** `Geist Mono` (`tabular-nums`, self-hosted Cyrillic + Latin `.woff2`) for SMPTE timecodes, LUFS, frame timings, and shortcuts.

### 7-Chapter Centered Composition Plan (Every Chapter Uses a Distinct Format)
1. **Header + Timeline Rail:** Wordmark | live SMPTE timecode `00:00:00:00 · REC.709` | Nav + Lang + Download | 2px live `#E6B86A` scrubber rail.
2. **Ch. 01 (`00:00`) Hero Screening Deck:** Centered H1 + CTAs + real Moonbow frame with interactive 5-chapter bottom seekbar control bar (`Кино`, `Колорист`, `Звук и VU`, `Музыка`, `Торренты`).
3. **Ch. 02 (`00:45`) Editorial Statement + 3-Col Hairline Anchors:** Zero cards; pure typographic thesis + `0,42 с` / `0 байт` / `317 настроек`.
4. **Ch. 03 (`01:30`) Full-Width 1080px Colorist Console:** Top chapter header + full-width WebGL Before/After + Waveform + Vectorscope + 2-strip controls + wheels.
5. **Ch. 04 (`02:15`) Asymmetric 7fr/5fr Audio Rack + Music Column:** Live playable VU (`VU_REF = -6`) / EBU R128 / Goniometer / Spectrum on left, real Music & Lyrics + audiophile spec list on right.
6. **Ch. 05 (`03:00`) Interactive Workspace Index (4.5fr / 7.5fr):** Clickable hairline capability index on left (`Торренты в RAM`, `Умная медиатека`, `Ctrl+K, окна и LAN-пульт`, `Спокойный режим`) driving real app frame stage on right.
7. **Ch. 06 (`03:45`) Timecode Finish Tape + Comparison Ledger:** 0.00s→2.50s horizontal timecode ruler plotting Moonbow vs VLC vs MPC-HC + full-width hairline comparison ledger (stacks cleanly on 390px mobile!).
8. **Ch. 07 (`04:15`) Single Release Band + 2-Col FAQ + End-Credits Footer (`04:40`).**
