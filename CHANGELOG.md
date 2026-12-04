# Changelog

<!-- repository-only:start -->
Changes are described for musicians. All work below belongs to the ongoing
2.0.0 development cycle, not separate published releases. The first Git baseline
includes earlier R&D; that earlier work is grouped rather than assigned invented
release dates.

<!-- repository-only:end -->

## 2.0.0

### 04-12-2026 — Freesound.org authorisation

- Fixed completing authorisation with newly registered Freesound.org API
  credentials. Copy the code displayed by Freesound.org into the module and
  click FINISH AUTHORISATION; security verification runs automatically.
- Updated the connection guide with the tested registration steps: Name and
  Description are required; URL and Callback URL can remain empty.
- Updated the API setup illustration to match the module.

### 02-12-2026 — Playhead modes

- The former REVERSE button now shows and cycles through the playhead modes,
  with direct selection from its right-click menu and illumination in Forward.
- Added Reverse 1, Reverse 2, Pendulum, Brownian and three random slice modes.
  Brownian can reset at the first slice or a random slice.
- Pendulum supports Pitch, Stretch and Pitch lock. Slice traversal follows
  the grid and clock, with a complete pass when LOOP is off.
- Fixed silent upcoming slices in Stretch by preparing their playback processors.
- Random, RND-REV and REV-RND now keep choosing anew between triggers;
  Brownian's following steps also retain their random stream.
- Fixed Pendulum one-shot completion for extremely short selections.
- Corrected mockup random restarts and slice playhead timing.

### 02-12-2026 — Pitch lock

- Added Pitch lock to LOOP's menu. A selected cycle has a C root that stays
  fixed while moving the markers. PITCH and V/OCT transpose from that root.
- Pitch lock works with cycle polyphony and grains, with filtered waveforms
  for cleaner high notes and smooth transitions when changing regions.
- Stretch is unavailable while Pitch lock is active. Slicing temporarily
  suspends Pitch lock while retaining its saved choice.

### 01-12-2026 — Cycle polyphony

- Loop regions of 50 ms or less support up to eight voices from matching
  polyphonic TRIG and V/OCT channels. Both inputs must be polyphonic.
- START and END enforce the 50 ms limit while polyphony is active. Linked
  markers can move that region through the sample. Turning LOOP off restores
  mono playback and unrestricted trimming.
- A POLY ON badge appears at the far right of the author row only
  while polyphony is active.
- LINK moves the markers independently of LOOP.
- Stopped voices skip audio rendering; all voices share sample data and analysis.

### 11-11-2026 — Open-source Compact edition

- Compact is now free and open source. The sampler builds independently.

### 20-10-2026 — Playback transitions

- Looped notes retain their fade shape when pitch changes.

### 18-10-2026 — Trigger starts

- Smoothed trigger starts, loop retriggers and very short sliced-loop edits.
- Added a brief fade to GATE stops while keeping the playhead stop immediate.

### 17-10-2026 — Shorter grains

- Extended SIZE down to 1 ms, retaining a minimum 5 ms release to soften grain
  endings. The release tail can extend beyond the displayed SIZE.
- SIZE moves in whole 1 ms steps, with integer readouts.

### 16-10-2026 — Sliced playback transitions

- Improved crossfades between slices and kept STRETCH audible through dense
  slice grids.

### 16-10-2026 — Download limits and local sample storage

- Stopped unnecessary idle background cleanup and reduced duplicate analysis
  memory when assigning and restoring samples, preserving playback and analysis.
- Removed repeated analysis calculations while preserving tempo estimates,
  detected hits and slice placement exactly.
- Reduced repeated waveform drawing and slicing work without changing slice
  placement, playback or live display motion.
- Reduced repeated playback calculations while preserving the audio and
  sample-accurate CV response.
- Reduced interface overhead while browsing and loading sounds, with playback
  processing unchanged.
- Sample loading now uses less temporary memory while preserving the decoded
  audio and waveform exactly.
- Added a LOOP-menu Crossfade time slider: 1–250 ms, default 2 ms, with a
  safety cap for short loops. Edge fade keeps its existing behavior.
- Preview arrows step through the last search without reopening results,
  including across pages. Long filenames scroll clear of the buttons.
- Reopening an unchanged search retains its page during the session; Enter
  refreshes from page 1. AUDITION now defaults to Gate.
- Added a maximum Freesound duration of 1, 5 or 10 minutes, defaulting to 1.
  Disable greys out over-limit sounds; Exclude filters them before pagination,
  keeping pages populated and totals accurate. Neither permits
  over-limit previews or downloads.
- Local samples reference their original file by default. LOCAL's **Save with
  patch** option embeds them instead; Freesound samples remain embedded.

### 15-10-2026 — Drum-loop analysis

- Improved tempo estimation across alternating drum sounds and small timing
  variations, using the full beat sequence rather than adjacent intervals.
- Detect attacks in both stereo channels and refine boundaries toward the
  beginning of each hit, preserving the leading transient.
- Refresh previously saved analysis when loading a sample with this engine.

### 15-10-2026 — Single-sample Compact edition

- Compact becomes proprietary freeware with one assigned sample and one
  triggered sample voice; extra CV channels are ignored.
- Removed pad selection, exclusive groups, expanders and bank menus.
- ASSIGN loads directly; REPLACE starts immediately while previewing another
  sound. CANCEL preserves the previous assignment.
- Added a small back-arrow beside PREVIEW to return to the assigned waveform.
- Moved loop fading to LOOP, grain settings to GRAIN and Clear sample to ASSIGN.
- Assigned audio now travels inside the saved Rack patch. Errors appear in the
  display; sample replacement, clearing and settings remain undoable.
- Preserved the full grain, slicing, pitch/stretch and audition features.

### 15-10-2026 — Granular engine upgrade

- Added more expressive grain envelopes, from snappy decay to rounded and
  reverse-style shapes.
- Dense textures use fading grain retirement and per-grain level compensation.
- Extended grain size to four seconds and free-running density to about
  131 grains per second; retained clock divisions and slice-aware scattering.

### 02-10-2026 — Rhythm companion layout

- Aligned FS·R8's eight PAD inputs with TC Rhythm's track outputs for clearer
  cable routing between the modules.
- Split FS·R8 into an empty upper section and a lower section containing all
  eight inputs, with consistent spacing around both sections.

### 01-10-2026 — Expanders and smoother control

- Added FS·CV: a right-hand expander for per-pad control of trimming, pitch,
  playback switches, slicing and grains through mono or polyphonic CV.
- Added FS·R8: a left-hand companion receiving eight TC Rhythm tracks, including
  gate, velocity, accent and pitch, with per-pad velocity and accent shaping.
- Added per-pad gain adjustment from −12 dB to +12 dB with output protection.
- Added a global RESET input and grain shaping inputs for envelope, stereo
  spread, scan speed and direction.
- Made START and END movements finer as the waveform zooms into shorter regions.
- Added Normal, Half and Quarter scatter speeds without changing grain density.
- Extended clock-synchronized grain timing through 1/128 divisions and triplets.
- Improved local sample loading and pad selection. Selecting a CV-driven pad
  no longer adds an unintended mouse-triggered hit.
- Made occupied-pad replacement confirmation pulse like the assignment pads.
- Refined title lettering, labels, rubberized buttons and companion branding.
- Reduced idle CPU use while preserving audio and CV timing, with less frequent
  display updates and unnecessary stopped-voice processing removed.

### 30-09-2026 — Playback groups and browsing refinements

- Added Poly, Mono and four exclusive groups. Use groups to let related sounds
  cut one another off while other pads continue playing.
- Saved playback group choices with the sample bank.
- Disabled sample-editing knobs while auditioning an unassigned preview.
- Made download labels distinguish preview loading from original downloading.
- Set AUDITION to Trigger by default and refined search overlay controls.

### 26–30-09-2026 — Genesis and first playable baseline

- Developed the compact TC panel design, waveform display and eight sample pads.
- Added Freesound.org search, licence filters, auditioning, creator/source links and
  assignment of original downloads using each musician's own API credentials.
- Added local sample loading and external sample banks so audio is kept outside
  the Rack patch.
- Added eight-pad stereo playback, polyphonic TRIG and V/OCT control, looping,
  reverse playback and per-pad settings.
- Added START/END markers, linked region scanning, waveform zoom, zero-crossing
  snapping and attack/transient snapping choices.
- Added short loop fades and selectable edge fading or end/start crossfading.
- Added pitch and duration-stretch modes and improved transitions while scanning
  a playing region.
- Added live slicing, musical grid choices, automatic source beat analysis and
  clock-led playback.
- Added independent granular playback with position, size, density, scatter,
  envelope, stereo spread, scan speed and direction controls.
- Connected granular playback to slice boundaries when both features are used,
  while preserving full-region grains when slicing is off.
- Added six dark themes, assignment prompts and per-pad context menus.
- Replaced the large external beat-detection package with compact built-in
  analysis to keep the downloadable plugin small.

The first development baseline was recorded in Git on 30-09-2026.
