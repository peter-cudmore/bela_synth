export type WaveForm = 'saw' | 'square' | 'sine'

export const MIN_LEVEL_DB = -60
export const MAX_LEVEL_DB = 6
export const MAX_LEVEL_GAIN = Math.pow(10, MAX_LEVEL_DB / 20)
export const MIN_ENV_TIME_S = 0.05
export const MIN_COMPRESSOR_TIME_S = 0.05
export const MAX_COMPRESSOR_TIME_S = 2.0
export const MAX_COMPRESSOR_PRE_GAIN_DB = 24

export interface OscParams {
  waveform: WaveForm
  level: number    // gain factor, 0 = mute, 1.0 = unity, ~1.995 = +6 dB
  octave: number   // -2–+2
  semi: number     // -12–+12
  fine: number     // -100–+100 cents
}

export interface EnvParams {
  attack: number   // seconds
  decay: number    // seconds
  sustain: number  // 0.0–1.0
  release: number  // seconds
}

export type FilterMode = 'lp' | 'hp'

export interface FilterParams {
  mode: FilterMode
  cutoff: number      // Hz
  resonance: number   // 0.0–1.0
  env: EnvParams
  envAmount: number   // -1.0–1.0
}

export interface AmpParams {
  env: EnvParams
  level: number  // gain factor, 0 = mute, 1.0 = unity, ~1.995 = +6 dB
}

export interface UnisonParams {
  detune: number  // cents, 0.0–100.0
  spread: number  // 0.0–1.0
}

export type GlideMode = 'off' | 'legato' | 'always'
export interface GlideParams {
  time: number     // seconds, 0.0 = glide off, 2.0 = max glide
  mode: GlideMode
}

export interface MonoParams {
  envelope_legato: boolean
}

export interface DistortionParams {
  enabled: boolean
  drive: number  // 0.0–1.0
  level: number  // gain factor, 0 = mute, 1.0 = unity, ~1.995 = +6 dB
}

export interface ChorusParams {
  enabled: boolean
  rate: number   // Hz, 0.1–5.0
  depth: number  // 0.0–1.0
  mix: number    // 0.0–1.0
}

export interface PhaserParams {
  enabled: boolean
  rate: number      // Hz, 0.1–5.0
  depth: number     // 0.0–1.0
  feedback: number  // 0.0–1.0
  mix: number       // 0.0–1.0
}

export interface CompressorParams {
  enabled: boolean
  threshold: number  // dB, -60–0
  ratio: number      // 1–20
  attack: number     // seconds
  release: number    // seconds
  preGainDb: number  // dB, 0–24
}

export interface DelayParams {
  enabled: boolean
  time: number      // seconds, 0.0–2.0
  feedback: number  // 0.0–1.0
  mix: number       // 0.0–1.0
}

export interface EffectsParams {
  distortion: DistortionParams
  chorus: ChorusParams
  phaser: PhaserParams
  compressor: CompressorParams
  delay: DelayParams
}

// ---- LFO ------------------------------------------------------------------

export type LfoWaveform = 'sin' | 'tri' | 'saw' | 'sqr'

export interface LfoConfig {
  waveform: LfoWaveform
  rate_hz: number   // 0.01–20 Hz
  sync: boolean
  retrigger: boolean
}

// ---- Mod matrix -----------------------------------------------------------

export type ModSource = 'pitch' | 'velocity' | 'aftertouch' | 'lfo'

export type ModTarget =
  | 'filter_cutoff' | 'filter_resonance'
  | 'osc_pitch' | 'osc_gain' | 'amp_level' | 'unison_detune'
  | 'env_attack' | 'env_decay' | 'env_sustain' | 'env_release'
  | 'osc1_pitch' | 'osc2_pitch' | 'osc3_pitch'
  | 'osc1_gain' | 'osc2_gain' | 'osc3_gain'
  | 'filter_env_attack' | 'filter_env_decay' | 'filter_env_sustain' | 'filter_env_release'
  | 'amp_env_attack' | 'amp_env_decay' | 'amp_env_sustain' | 'amp_env_release'

export interface ModSlot {
  source: ModSource
  target: ModTarget
  amount: number  // bipolar -1.0..+1.0
}

// ---- Patch ----------------------------------------------------------------

export interface Patch {
  name: string
  oscillators: [OscParams, OscParams, OscParams]
  unison: UnisonParams
  filter: FilterParams
  amp: AmpParams
  glide: GlideParams
  mono: MonoParams
  effects: EffectsParams
  lfo: LfoConfig
  mod_matrix: ModSlot[]
}

// Patch slot in the browser — may be empty
export interface PatchSlot {
  id: number        // 0–127
  name: string | null
  occupied: boolean
}

export interface Config {
  midi_port: string
  patches_dir: string
}

export interface MidiPort {
  id: string    // hw:card,device,0
  name: string  // human-readable label
}

export const DEFAULT_ENV: EnvParams = {
  attack: MIN_ENV_TIME_S,
  decay: 0.2,
  sustain: 0.7,
  release: 0.3,
}

export const DEFAULT_OSC: OscParams = {
  waveform: 'saw',
  level: 1.0,
  octave: 0,
  semi: 0,
  fine: 0,
}

export const DEFAULT_LFO: LfoConfig = {
  waveform: 'sin',
  rate_hz: 1.0,
  sync: false,
  retrigger: false,
}

export const DEFAULT_PATCH: Patch = {
  name: 'Init',
  oscillators: [
    { ...DEFAULT_OSC },
    { ...DEFAULT_OSC, level: 0.0 },
    { ...DEFAULT_OSC, level: 0.0 },
  ],
  unison: { detune: 10, spread: 1.0 },
  filter: {
    mode: 'lp',
    cutoff: 2000,
    resonance: 0.3,
    env: { ...DEFAULT_ENV },
    envAmount: 0.5,
  },
  amp: {
    env: { ...DEFAULT_ENV },
    level: 0.8,
  },
  glide: { time: 0.0, mode: 'off' },
  mono: { envelope_legato: false },
  lfo: { ...DEFAULT_LFO },
  mod_matrix: [],
  effects: {
    distortion: { enabled: false, drive: 0.5, level: 0.8 },
    chorus:     { enabled: false, rate: 1.0, depth: 0.5, mix: 0.3 },
    phaser:     { enabled: false, rate: 0.5, depth: 0.5, feedback: 0.5, mix: 0.3 },
    compressor: { enabled: false, threshold: -12, ratio: 4, attack: MIN_COMPRESSOR_TIME_S, release: 0.1, preGainDb: 0 },
    delay:      { enabled: false, time: 0.375, feedback: 0.4, mix: 0.3 },
  },
}
