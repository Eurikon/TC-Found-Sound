# FOUND SOUND

Stereo sample playback with single-cycle polyphony, Freesound.org integration, slicing and granular playback.

15 HP panel; listed as **TC Found Sound** in Rack's module browser.

<img src="img/tc-found-sound.png" alt="Found Sound module with one assigned sample, slicing controls and the grain CV sidebar" width="235">

---

## In this manual

1. [Getting started](#getting-started)
2. [Connecting Freesound.org](#connecting-freesoundorg)
3. [Finding and loading sounds](#finding-and-loading-sounds)
4. [Waveform and credits](#waveform-and-credits)
5. [Assignment and auditioning](#assignment-and-auditioning)
6. [Trim, pitch and gain](#trim-pitch-and-gain)
7. [Single-cycle synthesis](#single-cycle-synthesis)
8. [Slicing and tempo](#slicing-and-tempo)
9. [Granular playback](#granular-playback)
10. [Inputs and outputs](#inputs-and-outputs)
11. [Saving your patch](#saving-your-patch)
12. [Themes](#themes)
13. [Troubleshooting and limits](#troubleshooting-and-limits)
14. [Licensing and credits](#licensing-and-credits)

---

## Getting started

1. Add **TC Found Sound** and connect **LEFT** and **RIGHT** to a stereo mixer.
2. Click **LOCAL** to choose an audio file, or connect Freesound.org through **API**.
3. Choose a sound, then hold **AUDITION** to listen.
4. Click **ASSIGN** to load the sound into the single sample player.
5. Adjust its trim and playback settings.
6. Connect a sequencer to **TRIG**. Add **V/OCT** for pitch and **CLOCK** for
   clock-led slicing or grains.

Browsing previews does not replace the assigned sample.

The knobs edit the assigned sample; they are unavailable while an unassigned preview
is displayed.

[↑ Menu](#in-this-manual)

## Connecting Freesound.org

<img src="img/found-api.png" alt="Complete Freesound.org API setup panel with all fields and buttons" width="310">

1. Open **API**, then **GET API** to visit Freesound.org's API registration page.
2. Create your personal API credential on that page:

   | Freesound.org field | What to enter |
   | --- | --- |
   | Name (required) | `Found Sound` |
   | Description (required) | `Sample browsing and playback in VCV Rack using Found Sound.` |
   | URL | Leave empty. |
   | Callback URL | Leave empty. |

   Read the API terms and accept them if you agree, then submit the form.
   Freesound.org automatically fills in its default callback when it saves the credential:
   `https://freesound.org/home/app_permissions/permission_granted/`.
   You do not need to enter that address manually.
3. Copy the **Client ID** and **Client secret/API key** from Freesound.org's
   credentials table. In the module, enter **CLIENT ID** first and your
   **API KEY / CLIENT SECRET** in the second field.
4. Click **SET KEY**. The next step, **AUTHORISE ORIGINAL DOWNLOADS**, pulses.
5. Click that button and authorize access in your Freesound.org account.
6. When Freesound.org shows that permission was granted, copy the
   **authorisation code displayed in the page** with **Cmd+C** on macOS or
   **Ctrl+C** on Windows/Linux.
7. Return to the same module, paste the code into **PASTE AUTHORISATION CODE**
   with **Cmd+V** or **Ctrl+V**, then click
   **FINISH AUTHORISATION**.

Finish within ten minutes, using the same module instance that opened the login.
The module handles the security verification automatically. If the attempt
expires or Freesound rejects the code, click
**AUTHORISE ORIGINAL DOWNLOADS** again to start a fresh attempt.

The API button lights when setup is complete. The completed setup buttons become
unavailable, leaving **REMOVE KEY** available if you want to disconnect the account.

The Client ID is retained; secret fields are masked or cleared from view.

To replace the credentials saved in the module, click **REMOVE KEY** and repeat
setup. This removes the module's saved credentials; it does not revoke the API
credential on Freesound.org.

Credentials are retained in local plugin settings, separately from your patch
and sample audio. Protect those settings and do not share them.

Freesound.org browsing and downloads require internet access. Local samples do
not require an API key.

[↑ Menu](#in-this-manual)

## Finding and loading sounds

<img src="img/found-browser.png" alt="Search field, SEARCH and API buttons, licence filters and LOCAL button" width="360">

| Control | What it does |
| --- | --- |
| Search field / SEARCH | Search Freesound.org for the entered words. Enter also submits the search. |
| ALL | Show results without the CC0-only or CC BY-only filter. |
| CC0 | Search within the CC0 filter. |
| CC BY | Search within the CC BY filter. |
| LOCAL | Open the file browser to choose a local sample. |
| API | Open or close the account setup panel. |

### Previewing and assigning

1. Select a search result to load its audition preview. **Downloading preview...**
   changes to **PREVIEW** when it is ready.
2. Click **ASSIGN** to download the original sound. **Downloading original...**
   changes to **ASSIGNED SOUND** when it is ready.

Use **CLOSE** to dismiss a search or account overlay. Search buttons also handle
closing or switching their search overlays.

### Search results and navigation

Search results show the total number of matches and **Page X / Y**.

- **PREV** is dimmed on the first page; **NEXT** is dimmed on the last.
- Reopening the same search retains its current page during the session.
- Changing the search text or licence starts at page 1. Enter refreshes from page 1.
- Search results are not saved across Rack restarts.

While previewing, the two arrows at the right of the filename step through the
last search, continuing across pages and skipping duration-disabled sounds.
Unavailable directions are greyed out.

Long filenames scroll within their row without covering the arrows.

### Local files

Supported local file choices include WAV, W64, AIFF, FLAC, Ogg Vorbis and MP3; the file
must contain audio the decoder can read. Local sounds use the same playback controls.

Right-click **LOCAL** for its saving option:

<div class="menu-example">

<img src="img/found-menu-local.png" alt="Native LOCAL menu with Save with patch unchecked" width="136">

<div class="menu-explanation">

- **Save with patch:** include the assigned local audio in the patch. Leave it
  off to reference the original file.

</div>

</div>

### Freesound.org duration limit

The module's **Max file duration** menu offers **1 minute**, **5 minutes** and
**10 minutes**, with 1 minute selected initially.

Below the menu divider, choose how longer sounds appear:

<div class="menu-example">

<img src="img/found-menu-duration.png" alt="Native Max file duration submenu, with 1 minute and Disable selected" width="107">

<div class="menu-explanation">

- **Disable:** keep them greyed out. Changing the limit updates availability on
  the current page.
- **Exclude:** filter them out before Freesound.org fills the pages. Totals and
  page counts include only matching sounds. Changing the limit restarts at page 1.

</div>

</div>

Neither mode allows an over-limit preview or original download. Lowering the
limit also stops an over-limit download. Local files are unaffected.

[↑ Menu](#in-this-manual)

## Waveform and credits

<img src="img/found-waveform.png" alt="Assigned waveform with licence, creator link, time labels, slice boundaries and playback buttons" width="360">

The display identifies the preview or assigned sample, sound name, creator and
licence. The creator badge opens the sound's source page for a Freesound.org sound.

Check the licence before using a sound in your music; the plugin does not change
the sound's licensing or attribution requirements.

- **Above the waveform:** beginning and ending times, sample rate, channel
  format and file type.
- **Playhead:** current playback position.
- **START and END flags:** the playable region. Excluded waveform areas are dimmed.
- **Zoom:** trimming enlarges the selected region, retaining a little context
  outside the markers.
- **Download progress:** a thin bar appears during downloads and fades away
  when complete.

[↑ Menu](#in-this-manual)

## Assignment and auditioning

### Assigning and clearing

- **ASSIGN:** assign the displayed preview.
- **REPLACE:** appears while previewing when another sample is already assigned.
  Clicking it starts replacement immediately, without a confirmation step.
- **CANCEL:** appears during assignment and interrupts the load or download.

Cancelling or a failed replacement keeps the previous sample intact.
Successful replacement resets all sample-specific controls.

The square back-arrow beside **PREVIEW** returns to the assigned waveform and
controls without starting playback. It appears when an assigned sample exists
behind the preview.

Right-click **ASSIGN** to clear the assignment:

<div class="menu-example">

<img src="img/found-menu-clear.png" alt="Native ASSIGN menu with Clear sample" width="117">

<div class="menu-explanation">

- **Clear sample:** remove the assigned audio and reset its settings.
  Credentials, theme and global settings are retained.

</div>

</div>

This menu remains available when ASSIGN's left-click is unavailable.

LOOP, GRAIN and the playhead-mode button require an assigned sample.

### AUDITION

AUDITION plays the displayed preview or assigned sound. Right-click it to choose:

<div class="menu-example">

<img src="img/found-menu-audition.png" alt="Native AUDITION menu with Gate selected" width="82">

<div class="menu-explanation">

- **Gate:** playback lasts while the mouse button is held.
- **Trigger:** playback continues after release; LOOP remains effective.

</div>

</div>

Gate is the default. Auditioning the assigned sound cuts its triggered
playback. Incoming triggers for that sound are blocked while AUDITION is
physically held. After release, incoming triggers are allowed again.

- **Mono TRIG:** each hit retriggers the sample.
- **Cycle polyphony:** each matching TRIG/V/OCT channel controls its own voice.
  Another hit on that channel retriggers that voice.

Polyphony is enabled automatically under the conditions in
[Inputs and outputs](#inputs-and-outputs). There are no Poly, Mono or Exclusive
Group menu choices.

[↑ Menu](#in-this-manual)

## Trim, pitch and gain

<img src="img/found-trim.png" alt="START, END, link button, PITCH and GAIN controls with their readouts" width="360">

| Control | Use |
| --- | --- |
| START | Beginning of the playable region, shown as a percentage. |
| END | Endpoint of the playable region; 100.00% reaches the sample's end. |
| Link button | Move START and END together while retaining the region length. LOOP is controlled separately. |
| PITCH / STRETCH | Pitch or duration adjustment, according to the selected mode. |
| GAIN | Sample level from −12 dB to +12 dB. |

### Marker precision and snapping

Knob movement becomes finer as the displayed region becomes shorter.

Right-click START or END for snapping options:

<div class="menu-example">

<img src="img/found-menu-snapping.png" alt="Snapping section of the native marker menu, with Zero crossing selected" width="172">

<div class="menu-explanation">

- **Zero crossing:** place the boundary at a nearby zero crossing.
- **Snap Attack:** use an analyzed attack, then a nearby zero crossing.
- **Snap Transient:** use an analyzed transient, then a nearby zero crossing.

</div>

</div>

Detection depends on the material. Not every perceived instrument hit produces
a distinct detected event.

### Pitch and stretch

Choose Pitch or Stretch from the pitch knob's right-click menu.

<div class="menu-example">

<img src="img/found-menu-pitch.png" alt="Playback mode section of the native pitch menu, with PITCH selected" width="187">

<div class="menu-explanation">

- **Pitch:** shown in semitones. Raising pitch also increases ordinary playback speed.
- **Stretch:** shown as a duration percentage. 100% leaves the duration unchanged;
  changing it adjusts duration without the equivalent ordinary pitch shift.

</div>

</div>

Granular playback uses its own pitch behavior and shows PITCH.

### Gain

GAIN also changes the waveform's displayed level. Output protection limits
excessive summed levels; adjust gain before your mixer if a loud combination
sounds compressed or distorted.

### Loop fading

**LOOP** repeats playback. Right-click it to choose:

<div class="menu-example">

<img src="img/found-menu-loop-fade.png" alt="Fade options and Crossfade time slider in the native LOOP menu" width="220">

<div class="menu-explanation">

- **Edge fade:** soften the ends.
- **Crossfade:** blend the end into the beginning.
- **Crossfade time:** 1–250 ms, default 2 ms.

</div>

</div>

Short loops cap the overlap at one-quarter of their length. Edge fade is unaffected.

### Playhead modes

The playhead-mode button shows the current mode. Click to cycle through the
available modes, or right-click to select directly. It stays lit in Forward too.

Without slicing, choose Forward, Reverse 1 or Pendulum; Pendulum plays the
selected region forward and back. With slicing enabled, the modes are:

<div class="menu-example">

<img src="img/found-menu-playhead.png" alt="Native playhead-mode menu with Forward selected and Brownian and Random submenus" width="107">

<div class="menu-explanation">

| Mode | Playback |
| --- | --- |
| Forward | Slices in order, each playing forward. |
| Reverse 1 | Slices in reverse order, each playing forward. |
| Reverse 2 | Slices in reverse order, each playing backward. |
| Pendulum | Slice order goes forward and back; each slice plays forward. |
| Brownian | A weighted wandering slice order, with repeats, nearby steps and occasional larger jumps. |
| Random submenu | Choose Random, RND-REV or REV-RND below. |

</div>

</div>

In the **Brownian** submenu:

<div class="menu-example">

<img src="img/found-menu-brownian.png" alt="Native Brownian submenu with Reset at first selected" width="137">

<div class="menu-explanation">

- **Reset at first:** start the traversal at the first slice.
- **Reset at random:** start the traversal at a randomly chosen slice.

</div>

</div>

In the **Random** submenu:

<div class="menu-example">

<img src="img/found-menu-random.png" alt="Native Random submenu with Random, RND-REV and REV-RND" width="93">

<div class="menu-explanation">

- **Random:** random slices, playing forward.
- **RND-REV:** random slices, playing backward.
- **REV-RND:** random slices, with each slice's direction chosen randomly.

</div>

</div>

Random choices advance between triggers. RESET restarts those three modes' sequence.

Slice-only modes are unavailable while slicing is off. Their saved choice
returns when slicing is enabled again.

With slicing enabled:

- **LOOP off:** Pendulum makes one forward-and-back pass. The other modes play
  as many steps as there are slices.
- **LOOP on:** the sequence continues.

Slice steps follow GRID and the incoming clock, or playback BPM when no clock
is connected.

### Pitch lock

**Pitch lock**, in **LOOP's right-click menu**, treats the selected region as one cycle with
a C4 root (261.63 Hz at PITCH 0 and V/OCT 0 V).

<div class="menu-example">

<img src="img/found-menu-pitch-lock.png" alt="Pitch lock entry checked in the native LOOP menu" width="220">

<div class="menu-explanation">

- Moving START/END changes the waveform's shape while its root stays fixed.
- PITCH and V/OCT transpose each voice from that reference.
- Filtered versions of the cycle keep high notes clean.
- Changing regions blends the waveforms smoothly.

</div>

</div>

Pitch lock defaults off. It operates with LOOP enabled and slicing off, and
can also be used with GRAIN.

While active, the knob controls PITCH and the Stretch choice is greyed out.
With slicing enabled, the Pitch lock menu entry is greyed out; the saved choice
resumes when slicing is turned off.

[↑ Menu](#in-this-manual)

## Single-cycle synthesis

Loop one complete wave cycle to turn a sample into a pitched sound source.
A cycle is one full repetition of the wave shape. Repeating it rapidly produces
a continuous tone that you can play from a keyboard or sequencer.

### Select a cycle

<img src="img/found-cycle-region.png" alt="A single mono wave cycle between the START and END flags, with LOOP enabled and slicing off" width="280">

1. Load and assign a single-cycle waveform, or a recording containing a steady tone.
2. Set **SLICE to OFF**, turn **GRAIN off** initially, and choose **Forward**.
3. Enable **LOOP**. LINK does not enable it automatically.
4. If the file contains several cycles, adjust **START** and **END** to isolate one.
   The display zooms in as you shorten the region, and knob movement becomes finer.

Look for one complete repetition: for example, from a rising zero crossing to
the next rising zero crossing. Right-click START or END for **Zero crossing**
snapping, then check that both ends meet the same part of the wave shape.

Choose **Edge fade** or **Crossfade** in LOOP's menu to soften the boundary.
Very short loops automatically limit the crossfade overlap.

### Give the cycle a musical root

<div class="menu-example">

<img src="img/found-cycle-pitch-lock.png" alt="LOOP's right-click menu with Pitch lock enabled" width="220">

<div class="menu-explanation">

1. Set **PITCH to 0**.
2. Right-click **LOOP** and enable **Pitch lock**.
3. Connect your keyboard or sequencer's trigger output to **TRIG** and its pitch
   output to **V/OCT**.

</div>

</div>

With Pitch lock enabled, **PITCH 0 and V/OCT 0 V produce C4**. PITCH transposes
in semitones; V/OCT follows 1 volt per octave.

Without Pitch lock, changing the loop's length changes its natural pitch.
With Pitch lock, START and END can reshape the cycle while its root stays fixed.
Stretch is unavailable while Pitch lock is active.

### Play chords

<img src="img/found-cycle-poly.png" alt="The POLY ON badge beside the sample information" width="280">

Single-cycle polyphony becomes active when:

- **LOOP is on** and the selected region is **50 ms or less**.
- **TRIG and V/OCT both carry polyphonic signals**.

Use a polyphonic keyboard or sequencer that supplies both signals. With a mono
signal at either input, Found Sound plays one voice.

Matching trigger and pitch channels play up to **eight voices**. The smaller
input channel count sets the number available. The **POLY ON** badge confirms
that polyphony is active; all voices share the same waveform and sound settings.

The 50 ms limit applies to the selected region at the file's original sample
rate. It is an eligibility limit, not automatic detection of a complete cycle.

While polyphony is active, START and END cannot lengthen the region beyond
50 ms. LINK can move that short window through the file. Turn LOOP off to
return to unrestricted trimming.

### Shape the tone

- Move the linked START/END window through a recording to explore different
  cycle shapes. Pitch lock keeps the musical root fixed.
- Adjust **GAIN** to set the level.
- Enable **GRAIN** for granular variations; Pitch lock also works with grains.
- Enabling slicing makes Pitch lock inactive. Its saved choice returns when
  you turn slicing off again.

[↑ Menu](#in-this-manual)

## Slicing and tempo

<img src="img/found-slice-grains.png" alt="Complete SLICE, GRID and four granular controls with readouts" width="360">

**SLICE** at zero is off. Turn it up for 2, 4, 8, 16, 32, 64, 128 or 256 slices
within the trimmed region.

**GRID** chooses the musical interval used for slice sequencing:

- Straight, dotted (**D**) and triplet (**T**) divisions.
- Slice grid: 1/4 D through 1/64 T.
- Grain grid: extends through 1/128 T independently.

### Slice boundaries

Right-click SLICE and choose **Slice boundaries**:

<div class="menu-example">

<img src="img/found-menu-boundaries.png" alt="Native Slice boundaries submenu with Auto: beats and attacks selected" width="198">

<div class="menu-explanation">

| Method | Suitable material |
| --- | --- |
| Equal divisions | Even sections of any sound. |
| Attacks | Distinct sound starts, such as drum hits. |
| Sound changes | Changes within textures, drones or mixed material. |
| Beat grid | Boundaries related to the analyzed source beat grid. |
| Auto: beats and attacks | Beat positions refined with detected attacks. |

</div>

</div>

Source analysis happens when a sample is prepared. Changing START/END changes
which part of the sample is sliced, using the existing analysis within that
region. It does not rerun full sample analysis on every knob movement.

### Tempo and clock

An incoming **CLOCK** always takes tempo priority. Without a clock, playback uses
the sample's playback BPM; a reliable detected tempo supplies its initial value.

- **Source BPM:** tempo of the recording.
- **Playback BPM:** the tempo you want to play at.

For example, a 94 BPM loop can be sequenced against a 125 BPM clock.

Open the module's **Tempo and beat grid** menu:

<div class="menu-example">

<img src="img/found-menu-tempo.png" alt="Native Tempo and beat grid submenu showing source detection and tempo controls" width="228">

<div class="menu-explanation">

- **Detected source:** the analyzed sample tempo, when available.
- **Restore detected source tempo:** restore that analyzed value.
- **Playback BPM / Source BPM:** edit the playing tempo or the recording's tempo.
- **Half source BPM / Double source BPM:** correct a half/double interpretation.
- **Use source BPM for playback:** set playback BPM from the source BPM.
- **First beat (%):** adjust the first-beat position.

</div>

</div>

Use these when a detector interprets a loop at half/double tempo or when the first
beat is offset. Non-rhythmic sounds may have no reliable detected BPM.

In **Tempo and beat grid**, set **Clock pulses per quarter** to match your clock
source: **1, 2, 4 or 24**.

<div class="menu-example">

<img src="img/found-menu-ppqn.png" alt="Native Clock pulses per quarter submenu with 1 selected" width="60">

<div class="menu-explanation">

- **1:** one pulse per quarter note.
- **2:** two pulses per quarter note.
- **4:** four pulses per quarter note.
- **24:** twenty-four pulses per quarter note.

</div>

</div>

A 1/16 grid is a musical division, not a declaration that every incoming pulse
represents a sixteenth note.

[↑ Menu](#in-this-manual)

## Granular playback

Enable **GRAIN** to play overlapping small fragments of the assigned sample.

- **SLICE off:** grains use the playable region.
- **SLICE on:** grains relate to slices and remain inside their chosen slice.
  Grains already sounding can finish naturally inside their original slice.

At very high density, older grains fade out to make room for new ones.

| Knob | What you hear |
| --- | --- |
| POSITION | Choose the part of the sound around which grains are made. |
| SIZE | Grain size, from 1 ms to 4 seconds in 1 ms steps. Short grains feel finer and more percussive. |
| DENSITY | Grain birth rate up to about 131 grains per second, or a rhythmic division when grain clock sync is enabled. |
| SCATTER | Spread grain locations away from the current position or slice. |

A minimum 5 ms release can extend the audible grain beyond SIZE.

### Scatter

With slices and SCATTER at zero, grains follow the slices being triggered.
Raising SCATTER allows choices across slices, with POSITION and direction
shaping the area and movement. This does not let a grain spill beyond the
boundaries of its chosen slice.

Right-click SCATTER to choose its movement rate:

<div class="menu-example">

<img src="img/found-menu-scatter.png" alt="Speed section of the native SCATTER menu with Normal speed selected" width="172">

<div class="menu-explanation">

- **Normal speed**
- **Half speed**
- **Quarter speed**

</div>

</div>

These change how frequently a new scatter choice is made; they do not reduce
the number of grains being created.

### Grain menu

Right-click **GRAIN** for its additional settings:

<div class="menu-example">

<img src="img/found-menu-grain.png" alt="Native GRAIN menu with playback, timing, direction and three direct sliders" width="245">

<div class="menu-explanation">

- **Granular playback:** enable or disable GRAIN, as with the panel button.
- **Random grain timing:** varies grain birth timing when grains are not locked
  to an external clock. It does not change clock-locked grain timing, even if
  the setting remains enabled.
- **Grain clock sync:** on by default. DENSITY selects rhythmic divisions,
  extending through 1/128 and triplet values. With it off, DENSITY is grains per
  second and does not lock grain births to the clock grid.
- **Grain direction:** choose from its submenu below.
- **Grain envelope:** moves from rectangular through snappy decay and rounded
  bell shapes to a slow reverse-style attack. SIZE controls the grain duration;
  this is not a separate overall sample attack-time control.
- **Grain stereo spread:** spreads grain placement in the stereo image.
- **Grain scan speed:** moves through the source; negative values travel in the
  other direction and zero holds the scan position.

</div>

</div>

In the **Grain direction** submenu:

<div class="menu-example">

<img src="img/found-menu-grain-direction.png" alt="Native Grain direction submenu with Follow playhead selected" width="150">

<div class="menu-explanation">

- **Follow playhead:** use the playhead's direction.
- **Opposite playhead:** use the opposite direction.
- **Random:** choose grain directions randomly.

</div>

</div>

The envelope, spread and scan sliders sit directly in the GRAIN menu.

When a CV input is connected, its slider becomes a signed attenuverter from
**−100% to +100%**, replacing the manual parameter value. Negative values invert
the CV; 0% ignores that input.

[↑ Menu](#in-this-manual)

## Inputs and outputs

<img src="img/found-audio.png" alt="Complete TRIG, V/OCT, LEFT and RIGHT connection row" width="360">

| Jack | Function |
| --- | --- |
| TRIG | Trigger the assigned sample. Supports up to eight matching voices for loop regions of 50 ms or less. |
| V/OCT | Add pitch using 1 V/oct on the corresponding TRIG channel. Both inputs must be polyphonic to enable multiple voices. |
| LEFT / RIGHT | Stereo output. LEFT provides the mono output when RIGHT is unconnected. |

<table class="sidebar-controls">
<thead><tr><th>Sidebar</th><th>Function</th></tr></thead>
<tbody>
<tr>
<td><img src="img/found-cv-envelope.png" alt="G.ENV input and envelope readout" width="90"></td>
<td><strong>G.ENV</strong><p>Control the grain envelope with 0–10 V.</p></td>
</tr>
<tr>
<td><img src="img/found-cv-stereo.png" alt="G.ST input and stereo spread readout" width="90"></td>
<td><strong>G.ST</strong><p>Control grain stereo spread with 0–10 V.</p></td>
</tr>
<tr>
<td><img src="img/found-cv-scan.png" alt="G.SS input and scan speed readout" width="90"></td>
<td><strong>G.SS</strong><p>Control grain scan speed. Before attenuation, ±10 V corresponds to ±4×.</p></td>
</tr>
<tr>
<td><img src="img/found-cv-direction.png" alt="G.DIR input and grain direction readout" width="90"></td>
<td><strong>G.DIR</strong><p>Choose grain direction: the lower voltage range follows the playhead, the middle opposes it, and the upper range chooses Random.</p></td>
</tr>
<tr>
<td><img src="img/found-clock.png" alt="CLOCK input and tempo readout" width="90"></td>
<td><strong>CLOCK</strong><p>Set the shared tempo. Match the clock's pulse resolution in the tempo menu.</p></td>
</tr>
<tr>
<td><img src="img/found-reset.png" alt="RESET input" width="90"></td>
<td><strong>RESET</strong><p>Return playback and grain scanning to their starting position.</p></td>
</tr>
</tbody>
</table>

The four grain inputs use channel 1. Their readouts show the effective settings.

CLOCK controls the shared tempo. RESET restarts all voices and grain scanning.

### Cycle polyphony

Polyphony becomes available when all three conditions are met:

1. **LOOP** is enabled.
2. The **START–END region is 50 ms or less**.
3. **TRIG and V/OCT both carry more than one channel**.

Region duration is measured at the file's original sample rate. Pitch changes
do not change eligibility.

Matching channels play independent voices, up to eight. The smaller input
channel count sets the number of voices. A mono or disconnected input selects
one voice.

The POLY ON badge appears at the far right of the author row only while
polyphony is active. Hover it for the eligibility rule.

- While active, START and END stop at the 50 ms limit.
- Linked markers can move that window through the file.
- Turn LOOP off to restore mono playback and unrestricted trimming.

All voices share the sample, settings and analysis. Their audio is combined
at LEFT and RIGHT.

[↑ Menu](#in-this-manual)

## Saving your patch

### Freesound.org audio

Save and open your Rack patch normally. Freesound audio travels inside the saved
**.vcv** file, with playback settings, markers and source/licence information.
Reopening works offline without another download.

### Local audio

<div class="menu-example">

<img src="img/found-menu-local.png" alt="Native LOCAL menu with Save with patch unchecked" width="136">

<div class="menu-explanation">

- **Default:** reference the original file. Keep that file in place; moving or
  deleting it causes a load error when reopening.
- **Save with patch:** enable this in LOCAL's right-click menu to include the
  audio inside the patch instead.

</div>

</div>

Both this preference and the maximum Freesound duration are saved with the patch.

### Other saved state

API credentials and unassigned preview audio remain outside the patch.

Found Sound has no sample-bank system or bank import/export menus. Save a separate
Rack patch if you want to keep another version of your sample and settings.

Replacing or clearing the sample supports Rack's undo/redo.

Larger embedded samples make the patch larger and increase save/load time.

[↑ Menu](#in-this-manual)

## Themes

Choose **Theme** from the module menu:

<div class="menu-example">

<img src="img/found-menu-theme.png" alt="Native Theme submenu with Default selected" width="98">

<div class="menu-explanation">

- **Default**
- **Copper**
- **Glacier**
- **Moss**
- **Amethyst**
- **Ember**

</div>

</div>

TC branding keeps its original colours.

Found Sound is a standalone module and does not support expanders.

[↑ Menu](#in-this-manual)

## Troubleshooting and limits

| Symptom | Check |
| --- | --- |
| Search is unavailable | Complete API setup and check your internet connection. |
| Authorisation fails | Start again with AUTHORISE ORIGINAL DOWNLOADS and paste the new code displayed by Freesound.org into the same module within ten minutes. |
| Original assignment fails | Complete original-download authorization and check the displayed error. |
| Knobs are dimmed | Return to the assigned sound with the back-arrow beside PREVIEW. |
| Clock playback is too fast or slow | Match pulses per quarter; check source BPM for half/double interpretation. |
| Noisy loop boundary | Try the other loop fade mode and adjust the trim or snapping choice. |
| Missing sounds after moving a patch | Save the assigned audio in the Rack patch; check the displayed load error. |
| High CPU usage | Reduce grain density or try pitch playback instead of stretch. |

### Analysis and playback

Automatic beat, attack and transient detection depends on the recording; use
manual source tempo, first-beat correction or equal divisions when needed.

Found Sound holds one assigned sample. Playback uses one voice normally, or up
to eight with cycle polyphony.

### Audio file limits

Local decoding depends on the file's actual encoding, not its extension.

Audio loading also has these limits, in addition to the selected Freesound.org
duration limit:

- Mono or stereo files, with sample rates up to 384 kHz.
- File size up to 128 MiB (approximately 134 MB).
- Up to 24 million samples per channel: 8 minutes 20 seconds at 48 kHz, or
  4 minutes 10 seconds at 96 kHz. Choosing a 10-minute Freesound.org limit does
  not override this decoding limit.
- A 768 MiB audio-loading budget, shared with the module's preview, assigned
  sample and audio still awaiting release. Loading reports an error if there
  is not enough room.

Freesound.org access also depends on that service and your account's API permissions.

[↑ Menu](#in-this-manual)

## Licensing and credits

Found Sound is free and open source under **GPL-3.0-or-later**.

Copyright © 2026 Latif Karoumi / Twisted Cable.

See [LICENSE](../LICENSE) for the full licence.

Third-party copyright and licence notices are included with the plugin.

Downloaded and local samples retain their own licences.

For the development history, see the [Changelog](../CHANGELOG.md).

[↑ Menu](#in-this-manual)
