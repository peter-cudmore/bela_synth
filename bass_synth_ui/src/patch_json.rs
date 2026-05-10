use std::os::raw::c_char;

use serde_json::{json, Map, Value};

use crate::abi::*;

const MAX_GAIN_FACTOR: f64 = 1.9952623149688795;
const ENVELOPE_MIN_MS: f64 = 50.0;
const ENVELOPE_MAX_MS: f64 = 2000.0;
pub(crate) const COMPRESSOR_MIN_TIME_SECONDS: f64 = 0.05;
const COMPRESSOR_MAX_TIME_SECONDS: f64 = 2.0;
const COMPRESSOR_PRE_GAIN_MIN_DB: f64 = 0.0;
const COMPRESSOR_PRE_GAIN_MAX_DB: f64 = 24.0;

pub(crate) fn config_to_value(config: &BassSynthConfig) -> Value {
    json!({
        "midi_port": read_c_string(&config.midi_port),
        "patches_dir": read_c_string(&config.patches_dir),
    })
}

pub(crate) fn patch_name(patch: &BassSynthPatch) -> Option<String> {
    let name = read_c_string(&patch.name);
    if name.is_empty() {
        None
    } else {
        Some(name)
    }
}

pub(crate) fn patch_to_value(patch: &BassSynthPatch) -> Value {
    let mut mod_slots = Vec::new();
    for slot in &patch.mod_slots {
        if slot.amount == 0.0 {
            continue;
        }
        mod_slots.push(json!({
            "source": mod_source_name(slot.source),
            "target": mod_target_name(slot.target),
            "amount": slot.amount,
        }));
    }

    json!({
        "name": read_c_string(&patch.name),
        "oscillators": [
            osc_to_value(patch.osc1_waveform, patch.osc1_gain, patch.osc1_coarse, patch.osc1_fine),
            osc_to_value(patch.osc2_waveform, patch.osc2_gain, patch.osc2_coarse, patch.osc2_fine),
            osc_to_value(patch.osc3_waveform, patch.osc3_gain, patch.osc3_coarse, patch.osc3_fine),
        ],
        "unison": {
            "detune": patch.unison_detune,
            "spread": patch.unison_spread,
        },
        "filter": {
            "mode": if patch.filter_mode == HP { "hp" } else { "lp" },
            "cutoff": patch.filter_cutoff,
            "resonance": patch.filter_resonance,
            "env": env_to_value(patch.filter_attack, patch.filter_decay, patch.filter_sustain, patch.filter_release),
            "envAmount": patch.filter_emphasis,
        },
        "amp": {
            "level": patch.amp_gain,
            "env": env_to_value(patch.amp_attack, patch.amp_decay, patch.amp_sustain, patch.amp_release),
        },
        "glide": {
            "time": patch.glide_time / 1000.0,
            "mode": glide_mode_name(patch.glide_mode),
        },
        "mono": {
            "envelope_legato": patch.mono_envelope_legato != 0,
        },
        "effects": {
            "distortion": {
                "enabled": patch.effects.distortion.enabled != 0,
                "drive": patch.effects.distortion.drive,
                "level": patch.effects.distortion.level,
            },
            "chorus": {
                "enabled": patch.effects.chorus.enabled != 0,
                "rate": patch.effects.chorus.rate,
                "depth": patch.effects.chorus.depth,
                "mix": patch.effects.chorus.mix,
            },
            "phaser": {
                "enabled": patch.effects.phaser.enabled != 0,
                "rate": patch.effects.phaser.rate,
                "depth": patch.effects.phaser.depth,
                "feedback": patch.effects.phaser.feedback,
                "mix": patch.effects.phaser.mix,
            },
            "compressor": {
                "enabled": patch.effects.compressor.enabled != 0,
                "threshold": patch.effects.compressor.threshold,
                "ratio": patch.effects.compressor.ratio,
                "attack": patch.effects.compressor.attack,
                "release": patch.effects.compressor.release,
                "preGainDb": patch.effects.compressor.pre_gain_db,
            },
            "delay": {
                "enabled": patch.effects.delay.enabled != 0,
                "time": patch.effects.delay.time,
                "feedback": patch.effects.delay.feedback,
                "mix": patch.effects.delay.mix,
            },
        },
        "lfo": {
            "waveform": lfo_waveform_name(patch.lfo.waveform),
            "rate_hz": patch.lfo.rate_hz,
            "sync": patch.lfo.sync != 0,
            "retrigger": patch.lfo.retrigger != 0,
        },
        "mod_matrix": mod_slots,
    })
}

fn osc_to_value(waveform: u8, level: f32, coarse: i8, fine: i8) -> Value {
    let octave = coarse / 12;
    let semi = coarse - octave * 12;
    json!({
        "waveform": waveform_name(waveform),
        "level": level,
        "octave": octave,
        "semi": semi,
        "fine": fine,
    })
}

fn env_to_value(attack_ms: f32, decay_ms: f32, sustain: f32, release_ms: f32) -> Value {
    json!({
        "attack": attack_ms as f64 / 1000.0,
        "decay": decay_ms as f64 / 1000.0,
        "sustain": sustain,
        "release": release_ms as f64 / 1000.0,
    })
}

pub(crate) fn apply_config_value(config: &mut BassSynthConfig, value: &Value) {
    let Some(root) = value.as_object() else {
        return;
    };
    if let Some(midi_port) = root.get("midi_port").and_then(Value::as_str) {
        write_c_string(&mut config.midi_port, midi_port);
    }
    if let Some(patches_dir) = root.get("patches_dir").and_then(Value::as_str) {
        write_c_string(&mut config.patches_dir, patches_dir);
    }
}

pub(crate) fn apply_patch_value(patch: &mut BassSynthPatch, value: &Value) {
    let Some(root) = value.as_object() else {
        return;
    };

    if let Some(name) = root.get("name").and_then(Value::as_str) {
        write_c_string(&mut patch.name, name);
    }

    if let Some(oscillators) = root.get("oscillators").and_then(Value::as_array) {
        apply_oscillator_value(
            oscillators.first(),
            &mut patch.osc1_waveform,
            &mut patch.osc1_gain,
            &mut patch.osc1_coarse,
            &mut patch.osc1_fine,
        );
        apply_oscillator_value(
            oscillators.get(1),
            &mut patch.osc2_waveform,
            &mut patch.osc2_gain,
            &mut patch.osc2_coarse,
            &mut patch.osc2_fine,
        );
        apply_oscillator_value(
            oscillators.get(2),
            &mut patch.osc3_waveform,
            &mut patch.osc3_gain,
            &mut patch.osc3_coarse,
            &mut patch.osc3_fine,
        );
    }

    if let Some(unison) = root.get("unison").and_then(Value::as_object) {
        if let Some(detune) = unison.get("detune").and_then(Value::as_f64) {
            patch.unison_detune = clamp(detune, 0.0, 100.0) as f32;
        }
        if let Some(spread) = unison.get("spread").and_then(Value::as_f64) {
            patch.unison_spread = clamp(spread, 0.0, 1.0) as f32;
        }
    }

    if let Some(filter) = root.get("filter").and_then(Value::as_object) {
        if let Some(mode) = filter.get("mode").and_then(Value::as_str) {
            patch.filter_mode = if mode == "hp" { HP } else { LP };
        }
        if let Some(cutoff) = filter.get("cutoff").and_then(Value::as_f64) {
            patch.filter_cutoff = clamp(cutoff, 20.0, 20000.0) as f32;
        }
        if let Some(resonance) = filter.get("resonance").and_then(Value::as_f64) {
            patch.filter_resonance = clamp(resonance, 0.0, 1.0) as f32;
        }
        if let Some(env_amount) = filter.get("envAmount").and_then(Value::as_f64) {
            patch.filter_emphasis = clamp(env_amount, -1.0, 1.0) as f32;
        }
        apply_env_value(
            filter.get("env"),
            &mut patch.filter_attack,
            &mut patch.filter_decay,
            &mut patch.filter_sustain,
            &mut patch.filter_release,
        );
    }

    if let Some(amp) = root.get("amp").and_then(Value::as_object) {
        if let Some(level) = amp.get("level").and_then(Value::as_f64) {
            patch.amp_gain = clamp(level, 0.0, MAX_GAIN_FACTOR) as f32;
        }
        apply_env_value(
            amp.get("env"),
            &mut patch.amp_attack,
            &mut patch.amp_decay,
            &mut patch.amp_sustain,
            &mut patch.amp_release,
        );
    }

    let mut legacy_glide_legato: Option<bool> = None;
    if let Some(glide) = root.get("glide").and_then(Value::as_object) {
        if let Some(time_seconds) = glide.get("time").and_then(Value::as_f64) {
            patch.glide_time = clamp(time_seconds * 1000.0, 0.0, 2000.0) as f32;
        }
        if let Some(mode) = glide.get("mode").and_then(Value::as_str) {
            patch.glide_mode = glide_mode_from_str(mode);
        } else if let Some(legato) = glide.get("legato").and_then(Value::as_bool) {
            legacy_glide_legato = Some(legato);
            patch.glide_mode = if legato { GLIDE_LEGATO } else { GLIDE_OFF };
        }
    }

    let mut mono_overrode_legacy = false;
    if let Some(mono) = root.get("mono").and_then(Value::as_object) {
        if let Some(envelope_legato) = mono.get("envelope_legato").and_then(Value::as_bool) {
            patch.mono_envelope_legato = if envelope_legato { 1 } else { 0 };
            mono_overrode_legacy = true;
        }
    }
    if !mono_overrode_legacy {
        if let Some(legacy) = legacy_glide_legato {
            patch.mono_envelope_legato = if legacy { 1 } else { 0 };
        }
    }

    if let Some(effects) = root.get("effects").and_then(Value::as_object) {
        if let Some(dist) = effects.get("distortion").and_then(Value::as_object) {
            apply_bool_number_effect(dist, &mut patch.effects.distortion.enabled, "enabled");
            apply_number(dist, &mut patch.effects.distortion.drive, "drive", 0.0, 1.0);
            apply_number(
                dist,
                &mut patch.effects.distortion.level,
                "level",
                0.0,
                MAX_GAIN_FACTOR,
            );
        }
        if let Some(chorus) = effects.get("chorus").and_then(Value::as_object) {
            apply_bool_number_effect(chorus, &mut patch.effects.chorus.enabled, "enabled");
            apply_number(chorus, &mut patch.effects.chorus.rate, "rate", 0.01, 20.0);
            apply_number(chorus, &mut patch.effects.chorus.depth, "depth", 0.0, 1.0);
            apply_number(chorus, &mut patch.effects.chorus.mix, "mix", 0.0, 1.0);
        }
        if let Some(phaser) = effects.get("phaser").and_then(Value::as_object) {
            apply_bool_number_effect(phaser, &mut patch.effects.phaser.enabled, "enabled");
            apply_number(phaser, &mut patch.effects.phaser.rate, "rate", 0.01, 20.0);
            apply_number(phaser, &mut patch.effects.phaser.depth, "depth", 0.0, 1.0);
            apply_number(
                phaser,
                &mut patch.effects.phaser.feedback,
                "feedback",
                0.0,
                1.0,
            );
            apply_number(phaser, &mut patch.effects.phaser.mix, "mix", 0.0, 1.0);
        }
        if let Some(compressor) = effects.get("compressor").and_then(Value::as_object) {
            apply_bool_number_effect(compressor, &mut patch.effects.compressor.enabled, "enabled");
            apply_number(
                compressor,
                &mut patch.effects.compressor.threshold,
                "threshold",
                -60.0,
                0.0,
            );
            apply_number(
                compressor,
                &mut patch.effects.compressor.ratio,
                "ratio",
                1.0,
                20.0,
            );
            apply_number(
                compressor,
                &mut patch.effects.compressor.attack,
                "attack",
                COMPRESSOR_MIN_TIME_SECONDS,
                COMPRESSOR_MAX_TIME_SECONDS,
            );
            apply_number(
                compressor,
                &mut patch.effects.compressor.release,
                "release",
                COMPRESSOR_MIN_TIME_SECONDS,
                COMPRESSOR_MAX_TIME_SECONDS,
            );
            apply_number(
                compressor,
                &mut patch.effects.compressor.pre_gain_db,
                "preGainDb",
                COMPRESSOR_PRE_GAIN_MIN_DB,
                COMPRESSOR_PRE_GAIN_MAX_DB,
            );
        }
        if let Some(delay) = effects.get("delay").and_then(Value::as_object) {
            apply_bool_number_effect(delay, &mut patch.effects.delay.enabled, "enabled");
            apply_number(delay, &mut patch.effects.delay.time, "time", 0.001, 2.0);
            apply_number(
                delay,
                &mut patch.effects.delay.feedback,
                "feedback",
                0.0,
                1.0,
            );
            apply_number(delay, &mut patch.effects.delay.mix, "mix", 0.0, 1.0);
        }
    }

    if let Some(lfo) = root.get("lfo").and_then(Value::as_object) {
        if let Some(waveform) = lfo.get("waveform").and_then(Value::as_str) {
            patch.lfo.waveform = lfo_waveform_from_str(waveform);
        }
        apply_number(lfo, &mut patch.lfo.rate_hz, "rate_hz", 0.01, 20.0);
        if let Some(sync) = lfo.get("sync").and_then(Value::as_bool) {
            patch.lfo.sync = if sync { 1 } else { 0 };
        }
        if let Some(retrigger) = lfo.get("retrigger").and_then(Value::as_bool) {
            patch.lfo.retrigger = if retrigger { 1 } else { 0 };
        }
    }

    if let Some(slots) = root.get("mod_matrix").and_then(Value::as_array) {
        let mut written = 0usize;
        for slot_value in slots {
            let Some(slot) = slot_value.as_object() else {
                continue;
            };
            if written >= patch.mod_slots.len() {
                break;
            }
            patch.mod_slots[written].source =
                mod_source_from_str(slot.get("source").and_then(Value::as_str));
            patch.mod_slots[written].target =
                mod_target_from_str(slot.get("target").and_then(Value::as_str));
            patch.mod_slots[written].amount = clamp(
                slot.get("amount").and_then(Value::as_f64).unwrap_or(0.0),
                -1.0,
                1.0,
            ) as f32;
            written += 1;
        }
        while written < patch.mod_slots.len() {
            patch.mod_slots[written] = BassSynthModSlot {
                source: MOD_LFO,
                target: MOD_FILTER_CUTOFF,
                reserved0: [0; 2],
                amount: 0.0,
            };
            written += 1;
        }
    }
}

fn apply_oscillator_value(
    value: Option<&Value>,
    waveform: &mut u8,
    level: &mut f32,
    coarse: &mut i8,
    fine: &mut i8,
) {
    let Some(obj) = value.and_then(Value::as_object) else {
        return;
    };
    if let Some(wf) = obj.get("waveform").and_then(Value::as_str) {
        *waveform = waveform_from_str(wf);
    }
    if let Some(raw_level) = obj.get("level").and_then(Value::as_f64) {
        *level = clamp(raw_level, 0.0, MAX_GAIN_FACTOR) as f32;
    }
    let octave = obj
        .get("octave")
        .and_then(Value::as_i64)
        .unwrap_or((*coarse as i64) / 12);
    let semi = obj
        .get("semi")
        .and_then(Value::as_i64)
        .unwrap_or((*coarse as i64) - ((*coarse as i64) / 12) * 12);
    *coarse = clamp_i8(octave * 12 + semi, -24, 24);
    if let Some(raw_fine) = obj.get("fine").and_then(Value::as_i64) {
        *fine = clamp_i8(raw_fine, -100, 100);
    }
}

fn apply_env_value(
    value: Option<&Value>,
    attack_ms: &mut f32,
    decay_ms: &mut f32,
    sustain: &mut f32,
    release_ms: &mut f32,
) {
    let Some(obj) = value.and_then(Value::as_object) else {
        return;
    };
    if let Some(attack) = obj.get("attack").and_then(Value::as_f64) {
        *attack_ms = clamp(attack * 1000.0, ENVELOPE_MIN_MS, ENVELOPE_MAX_MS) as f32;
    }
    if let Some(decay) = obj.get("decay").and_then(Value::as_f64) {
        *decay_ms = clamp(decay * 1000.0, ENVELOPE_MIN_MS, ENVELOPE_MAX_MS) as f32;
    }
    if let Some(sustain_value) = obj.get("sustain").and_then(Value::as_f64) {
        *sustain = clamp(sustain_value, 0.0, 1.0) as f32;
    }
    if let Some(release) = obj.get("release").and_then(Value::as_f64) {
        *release_ms = clamp(release * 1000.0, ENVELOPE_MIN_MS, ENVELOPE_MAX_MS) as f32;
    }
}

fn apply_bool_number_effect(obj: &Map<String, Value>, enabled: &mut u8, key: &str) {
    if let Some(value) = obj.get(key).and_then(Value::as_bool) {
        *enabled = if value { 1 } else { 0 };
    }
}

fn apply_number(obj: &Map<String, Value>, target: &mut f32, key: &str, min: f64, max: f64) {
    if let Some(value) = obj.get(key).and_then(Value::as_f64) {
        *target = clamp(value, min, max) as f32;
    }
}

fn clamp(value: f64, min: f64, max: f64) -> f64 {
    value.max(min).min(max)
}

fn clamp_i8(value: i64, min: i64, max: i64) -> i8 {
    clamp(value as f64, min as f64, max as f64) as i8
}

pub(crate) fn read_c_string<const N: usize>(bytes: &[c_char; N]) -> String {
    let len = bytes.iter().position(|&b| b == 0).unwrap_or(N);
    let raw = bytes[..len].iter().map(|&b| b as u8).collect::<Vec<u8>>();
    String::from_utf8_lossy(&raw).to_string()
}

pub(crate) fn write_c_string<const N: usize>(bytes: &mut [c_char; N], value: &str) {
    for byte in bytes.iter_mut() {
        *byte = 0;
    }
    let raw = value.as_bytes();
    let max_len = N.saturating_sub(1).min(raw.len());
    for (index, byte) in raw.iter().take(max_len).enumerate() {
        bytes[index] = *byte as c_char;
    }
}

fn waveform_name(value: u8) -> &'static str {
    match value {
        SQR => "square",
        SIN => "sine",
        _ => "saw",
    }
}

fn waveform_from_str(value: &str) -> u8 {
    match value {
        "square" => SQR,
        "sine" => SIN,
        _ => SAW,
    }
}

fn lfo_waveform_name(value: u8) -> &'static str {
    match value {
        LFO_TRI => "tri",
        LFO_SAW => "saw",
        LFO_SQR => "square",
        _ => "sine",
    }
}

fn lfo_waveform_from_str(value: &str) -> u8 {
    match value {
        "tri" => LFO_TRI,
        "saw" => LFO_SAW,
        "square" => LFO_SQR,
        _ => LFO_SIN,
    }
}

fn glide_mode_name(value: u8) -> &'static str {
    match value {
        GLIDE_LEGATO => "legato",
        GLIDE_ALWAYS => "always",
        _ => "off",
    }
}

fn glide_mode_from_str(value: &str) -> u8 {
    match value {
        "legato" => GLIDE_LEGATO,
        "always" => GLIDE_ALWAYS,
        _ => GLIDE_OFF,
    }
}

fn mod_source_name(value: u8) -> &'static str {
    match value {
        MOD_PITCH => "pitch",
        MOD_VELOCITY => "velocity",
        MOD_AFTERTOUCH => "aftertouch",
        _ => "lfo",
    }
}

fn mod_source_from_str(value: Option<&str>) -> u8 {
    match value.unwrap_or("lfo") {
        "pitch" => MOD_PITCH,
        "velocity" => MOD_VELOCITY,
        "aftertouch" => MOD_AFTERTOUCH,
        _ => MOD_LFO,
    }
}

fn mod_target_name(value: u8) -> &'static str {
    match value {
        MOD_FILTER_RESONANCE => "filter_resonance",
        MOD_OSC_PITCH => "osc_pitch",
        MOD_OSC_GAIN => "osc_gain",
        MOD_AMP_LEVEL => "amp_level",
        MOD_UNISON_DETUNE => "unison_detune",
        MOD_ENV_ATTACK => "env_attack",
        MOD_ENV_DECAY => "env_decay",
        MOD_ENV_SUSTAIN => "env_sustain",
        MOD_ENV_RELEASE => "env_release",
        MOD_OSC1_PITCH => "osc1_pitch",
        MOD_OSC2_PITCH => "osc2_pitch",
        MOD_OSC3_PITCH => "osc3_pitch",
        MOD_OSC1_GAIN => "osc1_gain",
        MOD_OSC2_GAIN => "osc2_gain",
        MOD_OSC3_GAIN => "osc3_gain",
        MOD_FILTER_ENV_ATTACK => "filter_env_attack",
        MOD_FILTER_ENV_DECAY => "filter_env_decay",
        MOD_FILTER_ENV_SUSTAIN => "filter_env_sustain",
        MOD_FILTER_ENV_RELEASE => "filter_env_release",
        MOD_AMP_ENV_ATTACK => "amp_env_attack",
        MOD_AMP_ENV_DECAY => "amp_env_decay",
        MOD_AMP_ENV_SUSTAIN => "amp_env_sustain",
        MOD_AMP_ENV_RELEASE => "amp_env_release",
        _ => "filter_cutoff",
    }
}

fn mod_target_from_str(value: Option<&str>) -> u8 {
    match value.unwrap_or("filter_cutoff") {
        "filter_resonance" => MOD_FILTER_RESONANCE,
        "osc_pitch" => MOD_OSC_PITCH,
        "osc_gain" => MOD_OSC_GAIN,
        "amp_level" => MOD_AMP_LEVEL,
        "unison_detune" => MOD_UNISON_DETUNE,
        "env_attack" => MOD_ENV_ATTACK,
        "env_decay" => MOD_ENV_DECAY,
        "env_sustain" => MOD_ENV_SUSTAIN,
        "env_release" => MOD_ENV_RELEASE,
        "osc1_pitch" => MOD_OSC1_PITCH,
        "osc2_pitch" => MOD_OSC2_PITCH,
        "osc3_pitch" => MOD_OSC3_PITCH,
        "osc1_gain" => MOD_OSC1_GAIN,
        "osc2_gain" => MOD_OSC2_GAIN,
        "osc3_gain" => MOD_OSC3_GAIN,
        "filter_env_attack" => MOD_FILTER_ENV_ATTACK,
        "filter_env_decay" => MOD_FILTER_ENV_DECAY,
        "filter_env_sustain" => MOD_FILTER_ENV_SUSTAIN,
        "filter_env_release" => MOD_FILTER_ENV_RELEASE,
        "amp_env_attack" => MOD_AMP_ENV_ATTACK,
        "amp_env_decay" => MOD_AMP_ENV_DECAY,
        "amp_env_sustain" => MOD_AMP_ENV_SUSTAIN,
        "amp_env_release" => MOD_AMP_ENV_RELEASE,
        _ => MOD_FILTER_CUTOFF,
    }
}
