# How the uncensored audio was made

**UNCENSORED is experimental.** Voice matching, pronunciation and timing
vary between takes, especially in short multiplayer lines.

UNCENSORED (docs/enhancements.md, "Uncensored") speaks the US game's bleeped
words again. This is how the two files it ships were built, so they can be
rebuilt or improved:

| File | What it holds | Built by |
|---|---|---|
| `assets/uncensored/fills.cuf` | 43 words in 22 dialogue streams (bank 0x16, MP3) | `tools/uncensored/build_fills.py` |
| `assets/uncensored/samples.cup` | 21 short voice clips covering character reactions, combat shouts and multiplayer taunts (bank 0x17, VADPCM) | `tools/uncensored/build_samples.py` |

The `uncensored` folder contains short audio edits and the model notice.
The rest of each line comes from the player’s US ROM. Reviewers selected
takes by listening to each replacement in context.

## Reviewed audio

The current pack replaces 42 of the 43 earlier dialogue fills. Stream 047
retains its previous fill. Stream 146 has no new fill. The middle shout in
034 uses the original edit length. The extra 200 ms heard in the listening
preview stays out of the game.

The sound bank retains 11 earlier takes and includes 10 reviewed F5-TTS
replacements. The model used clean US speech from the same character.
Sample 770 uses the cog’s dialogue in stream 034 and starts its edit 33 ms
before the tone to match the vowel. The original “off” remains intact.
Sample 1303 replaces only the bleeped word. The game plays “explode”
unchanged from the player’s US ROM.

The tools below describe the original generation and packing workflow.
Reproducing the exact reviewed files requires the selected audio and
per-take timing, pitch and level adjustments.

## Tools

Every tool runs in Docker; nothing is installed on the host. The images are
CPU only (Apple silicon, arm64). The scripts and Dockerfiles are in
`tools/uncensored/voice/`:

| Image | Dockerfile | Used for |
|---|---|---|
| `conker-voicecraft` | `docker/voicecraft.Dockerfile` | VoiceCraft speech editing (830M model): original dialogue and sample takes |
| `conker-f5` | `docker/f5.Dockerfile` | F5-TTS v1 Base speech editing: dialogue and sound bank revisions |
| `conker-whisper` | `docker/whisper.Dockerfile` | whisper.cpp small.en: checks a take says its word |
| `conker-rubberband` | `docker/rubberband.Dockerfile` | Rubber Band: fits a stream take to the exact bleep length |

The model weights download while the image builds. The runs then work offline
(`HF_HUB_OFFLINE=1`).

Both models' weights are under non-commercial licences, and the generated
words are their output:

- **VoiceCraft:** the weights are under the Coqui Public Model License 1.0.0
  (the repository's `LICENSE-MODEL`; its Hugging Face card says CC BY-NC-SA 4.0).
  The CPML allows only non-commercial use of the model *and its outputs*, with
  no direct or indirect payment from them. Anyone given its output must also
  get the terms or their URL, which `assets/uncensored/NOTICE.md` provides.
  VoiceCraft's code is CC BY-NC-SA 4.0.
- **F5-TTS:** the pretrained weights are CC BY-NC 4.0, because of the Emilia
  training data. Its code is MIT.

So the words can ship only in a free, unpaid mod. VoiceCraft's README also
asks that nobody's speech be generated or edited without their consent.

Memory: one VoiceCraft or F5 container needs most of an 8 GB Docker VM. Two at
once ran out of memory, so run them one at a time. A take takes 1–2 minutes on
CPU.

## Dialogue streams (`fills.cuf`)

1. **Decode the US streams.** Each bank-0x16 stream is decoded to mono 16-bit
   22,050 Hz WAV. Decode the MP3 frames only: piping a whole raw stream to
   FFmpeg drops a frame at every lip-sync (`L:`) record, and the timing drifts.
2. **Find the words.** The bleep is a steady tone, so its span is easy to find.
   The word under it comes from an uncensored ROM's copy of the same stream,
   transcribed with Whisper. The transcript of the lines around the bleep is
   the model's text prompt.
3. **Generate.** `vc_edit.py` reads `edits.json`, one entry per bleep:

   ```json
   {"id": "0146_0", "stream": "0146", "bleep": [9.02, 9.78], "clip": [7.95, 11.258],
    "text": "Do you know what your fucking daughter did?", "word": "fucking", "margin": [0.04, 0.04]}
   ```

   - `clip` is a few seconds of the stream around the bleep (seconds), resampled
     to VoiceCraft's 16 kHz.
   - The mask is the bleep plus `margin` (default 0.08 s each side). The seeds
     come from `SEEDS`, so several takes are made per bleep.
   - Mounts: `/work` holds `edits.json` and `us_<stream>.wav`; `/out` gets
     `clips/` and `gen/`.
4. **Check.** Whisper transcribes each take, flagging takes where the word
   isn't heard or extra words crept in. Then a person listens and picks one.
5. **Fit.** `vc_fit.py` cuts the regenerated span and matches its pitch to the
   rest of the line (median F0, at most ±2.5 semitones). It writes `rb.sh`,
   which uses Rubber Band to stretch the take to exactly the bleep's length.
   That keeps the stream's length, so its lip-sync records stay right.
6. **Splice.** `vc_splice.py` lays the fitted take over exactly the replaced
   span, with 4 ms crossfades into the original at each edge.
7. **Pack.** `build_fills.py` stores just each replaced span, with its stream
   and start sample.

**Timing in the game.** The game's own decode runs one MP3 frame (576 samples)
behind FFmpeg's, at 0.871 of its level. `fills.cuf` keeps FFmpeg's timing, and
the game moves the words when it loads them (`kGameOffset`, `kGameLevel` in
`src/enhancements/uncensored/uncensored.cpp`). The words are laid over the
samples as the audio microcode loads them for the mixer
(`src/enhancements/mp3_streams`).

## Sound samples (`samples.cup`)

The short voice clips in bank 0x17 have the bleep encoded directly in
the VADPCM audio.

1. **Extract.** The decomp's `scripts/audio_assets.py extract` writes every
   sample as a WAV. The WAVs say 22,050 Hz, but these samples play at about
   16 kHz. Relabel the bleeped ones as 16 kHz before anything else, or every
   model hears chipmunk speech.
2. **Find the bleeps.** `sample_bleeps.py` finds the steady ~1,033 Hz tone
   (1,421 Hz as labelled) in each sample and gives its span.
3. **Context.** A sample is one short line, too little for a model to copy a
   voice. Each clip is 2–3 clean lines by the same speaker, chosen by ear from
   the sample's bank neighbours, then the bleeped sample:

   `line, 0.3 s silence, line, 0.3 s silence, ..., bleeped sample, 0.5 s silence`

   The trailing silence matters: VoiceCraft failed on every seed when the bleep
   ran to the end of the clip. Once some lines were accepted, their takes became
   context for the same speaker's other lines.
4. **Generate.**
   - The original VoiceCraft run (`vc_edit.py` with the clips) gave the cog's three lines and
     samples 1061, 1254, 1257, 1261 and 1264.
   - For the rest, its takes drifted into a whisper instead of the speaker's
     raspy voice. F5-TTS did better: it fills the masked span at exactly its
     length, so no stretching is needed. `f5_edit.py` reads its jobs from `JOBS`:

     ```json
     {"sample": "1245", "clip": "mp5/clips/1245.wav", "bleep": [7.413, 8.165],
      "sample_base": 94288, "text": "Right between the eyes. Sweet dreams. Night night, motherfucker!"}
     ```

   - `sample_base` is where the sample starts in the clip (16 kHz samples). The
     mask is the bleep ±0.03 s. `CFGS` (2, 3) and `SEEDS` (1–4) give 4–8 takes
     each.
   - The new span is spliced back into the 16 kHz sample with 3 ms crossfades.
   - F5 needs its custom vocabulary:
     `get_tokenizer(cached_path("hf://SWivid/F5-TTS/F5TTS_v1_Base/vocab.txt"), "custom")`.
5. **Save exactly.** Write samples as `round(x * 32768)`, clipped. Scaling by
   32767 changes every sample by one step, and then every VADPCM frame differs
   from the ROM's, so each patch grows to the whole sample.
6. **Review.** `review_page.py items.json out.html <title> <help>` writes a
   keyboard review page: ↑/↓ move, space plays, y/n marks, "Copy results" gives
   the marks as JSON. Serve it over HTTP (`python3 -m http.server`), because
   some browsers will not fetch audio from `file://`.
7. **Pack.** `build_samples.py` encodes each picked WAV with the sample's own
   codebook and keeps only the changed frames. It stops at the frame after which
   the original bytes decode to nearly the original sound again.
   Each patch stores the ROM offset, byte count and replacement VADPCM
   frames. The game applies the patches in memory during ROM reads.

The game handles Barry + Co separately. In US scene 1, sound 572 starts
the looping tone. The hook substitutes the most recent bat call (116–119)
within 90 video interrupts, falling back to call 116. Sound 4 is a separate
effect and plays unchanged.

## Things that did not work

- **kNN-VC** (voice conversion of a clean generic take into the speaker's
  voice): every result sounded wrong.
- **Resemblyzer** (picking same-speaker context lines automatically): it agreed
  with a person's picks only 36 times in 45. Choosing by ear was better.
