#include "shm_abi.h"

#include "../src/config.h"
#include "../src/patch_bank.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#define ASSERT_SAME_OFFSET(abi_type, abi_field, cpp_type, cpp_field) \
    static_assert(offsetof(abi_type, abi_field) == offsetof(cpp_type, cpp_field), #abi_type "::" #abi_field " offset")

int main() {
    static_assert(sizeof(BassSynthShmHeader) == 16, "header size");
    static_assert(alignof(BassSynthShmHeader) == 8, "header alignment");
    static_assert(offsetof(BassSynthShmHeader, magic) == 0, "header magic offset");
    static_assert(offsetof(BassSynthShmHeader, abi_version) == 4, "header abi_version offset");
    static_assert(offsetof(BassSynthShmHeader, message_length) == 6, "header message_length offset");
    static_assert(offsetof(BassSynthShmHeader, sequence) == 8, "header sequence offset");

    static_assert(sizeof(BassSynthShmTimestamps) == 16, "timestamps size");
    static_assert(offsetof(BassSynthShmTimestamps, wall_clock_unix_ns) == 0, "timestamps wall offset");
    static_assert(offsetof(BassSynthShmTimestamps, monotonic_ns) == 8, "timestamps monotonic offset");

    static_assert(sizeof(BassSynthBootstrapTextPayload) == BASS_SYNTH_BOOTSTRAP_TEXT_PAYLOAD_SIZE, "bootstrap payload size");
    static_assert(offsetof(BassSynthBootstrapTextPayload, header) == 0, "bootstrap header offset");
    static_assert(offsetof(BassSynthBootstrapTextPayload, timestamps) == 16, "bootstrap timestamps offset");
    static_assert(offsetof(BassSynthBootstrapTextPayload, message) == 32, "bootstrap message offset");

    static_assert(sizeof(BassSynthModSlot) == sizeof(ModSlot), "mod slot size");
    static_assert(alignof(BassSynthModSlot) == alignof(ModSlot), "mod slot alignment");
    ASSERT_SAME_OFFSET(BassSynthModSlot, source, ModSlot, source);
    ASSERT_SAME_OFFSET(BassSynthModSlot, target, ModSlot, target);
    ASSERT_SAME_OFFSET(BassSynthModSlot, amount, ModSlot, amount);

    static_assert(sizeof(BassSynthLfoConfig) == sizeof(LfoConfig), "lfo size");
    ASSERT_SAME_OFFSET(BassSynthLfoConfig, waveform, LfoConfig, waveform);
    ASSERT_SAME_OFFSET(BassSynthLfoConfig, rate_hz, LfoConfig, rate_hz);
    ASSERT_SAME_OFFSET(BassSynthLfoConfig, sync, LfoConfig, sync);
    ASSERT_SAME_OFFSET(BassSynthLfoConfig, retrigger, LfoConfig, retrigger);

    static_assert(sizeof(BassSynthDistortionConfig) == sizeof(DistortionConfig), "distortion size");
    ASSERT_SAME_OFFSET(BassSynthDistortionConfig, enabled, DistortionConfig, enabled);
    ASSERT_SAME_OFFSET(BassSynthDistortionConfig, drive, DistortionConfig, drive);
    ASSERT_SAME_OFFSET(BassSynthDistortionConfig, level, DistortionConfig, level);

    static_assert(sizeof(BassSynthChorusConfig) == sizeof(ChorusConfig), "chorus size");
    ASSERT_SAME_OFFSET(BassSynthChorusConfig, enabled, ChorusConfig, enabled);
    ASSERT_SAME_OFFSET(BassSynthChorusConfig, rate, ChorusConfig, rate);
    ASSERT_SAME_OFFSET(BassSynthChorusConfig, depth, ChorusConfig, depth);
    ASSERT_SAME_OFFSET(BassSynthChorusConfig, mix, ChorusConfig, mix);

    static_assert(sizeof(BassSynthPhaserConfig) == sizeof(PhaserConfig), "phaser size");
    ASSERT_SAME_OFFSET(BassSynthPhaserConfig, enabled, PhaserConfig, enabled);
    ASSERT_SAME_OFFSET(BassSynthPhaserConfig, rate, PhaserConfig, rate);
    ASSERT_SAME_OFFSET(BassSynthPhaserConfig, depth, PhaserConfig, depth);
    ASSERT_SAME_OFFSET(BassSynthPhaserConfig, feedback, PhaserConfig, feedback);
    ASSERT_SAME_OFFSET(BassSynthPhaserConfig, mix, PhaserConfig, mix);

    static_assert(sizeof(BassSynthCompressorConfig) == sizeof(CompressorConfig), "compressor size");
    ASSERT_SAME_OFFSET(BassSynthCompressorConfig, enabled, CompressorConfig, enabled);
    ASSERT_SAME_OFFSET(BassSynthCompressorConfig, threshold, CompressorConfig, threshold);
    ASSERT_SAME_OFFSET(BassSynthCompressorConfig, ratio, CompressorConfig, ratio);
    ASSERT_SAME_OFFSET(BassSynthCompressorConfig, attack, CompressorConfig, attack);
    ASSERT_SAME_OFFSET(BassSynthCompressorConfig, release, CompressorConfig, release);
    ASSERT_SAME_OFFSET(BassSynthCompressorConfig, pre_gain_db, CompressorConfig, pre_gain_db);

    static_assert(sizeof(BassSynthDelayConfig) == sizeof(FxDelayConfig), "delay size");
    ASSERT_SAME_OFFSET(BassSynthDelayConfig, enabled, FxDelayConfig, enabled);
    ASSERT_SAME_OFFSET(BassSynthDelayConfig, time, FxDelayConfig, time);
    ASSERT_SAME_OFFSET(BassSynthDelayConfig, feedback, FxDelayConfig, feedback);
    ASSERT_SAME_OFFSET(BassSynthDelayConfig, mix, FxDelayConfig, mix);

    static_assert(sizeof(BassSynthEffectsConfig) == sizeof(EffectsConfig), "effects size");
    ASSERT_SAME_OFFSET(BassSynthEffectsConfig, distortion, EffectsConfig, distortion);
    ASSERT_SAME_OFFSET(BassSynthEffectsConfig, chorus, EffectsConfig, chorus);
    ASSERT_SAME_OFFSET(BassSynthEffectsConfig, phaser, EffectsConfig, phaser);
    ASSERT_SAME_OFFSET(BassSynthEffectsConfig, compressor, EffectsConfig, compressor);
    ASSERT_SAME_OFFSET(BassSynthEffectsConfig, delay, EffectsConfig, delay);

    static_assert(sizeof(BassSynthPatch) == sizeof(Patch), "patch size");
    static_assert(alignof(BassSynthPatch) == alignof(Patch), "patch alignment");
    ASSERT_SAME_OFFSET(BassSynthPatch, osc1_waveform, Patch, Osc1_Waveform);
    ASSERT_SAME_OFFSET(BassSynthPatch, osc2_waveform, Patch, Osc2_Waveform);
    ASSERT_SAME_OFFSET(BassSynthPatch, osc3_waveform, Patch, Osc3_Waveform);
    ASSERT_SAME_OFFSET(BassSynthPatch, filter_mode, Patch, Filter_Mode);
    ASSERT_SAME_OFFSET(BassSynthPatch, osc1_coarse, Patch, Osc1_Coarse);
    ASSERT_SAME_OFFSET(BassSynthPatch, osc1_fine, Patch, Osc1_Fine);
    ASSERT_SAME_OFFSET(BassSynthPatch, osc1_gain, Patch, Osc1_Gain);
    ASSERT_SAME_OFFSET(BassSynthPatch, osc2_coarse, Patch, Osc2_Coarse);
    ASSERT_SAME_OFFSET(BassSynthPatch, osc2_fine, Patch, Osc2_Fine);
    ASSERT_SAME_OFFSET(BassSynthPatch, osc2_gain, Patch, Osc2_Gain);
    ASSERT_SAME_OFFSET(BassSynthPatch, osc3_coarse, Patch, Osc3_Coarse);
    ASSERT_SAME_OFFSET(BassSynthPatch, osc3_fine, Patch, Osc3_Fine);
    ASSERT_SAME_OFFSET(BassSynthPatch, osc3_gain, Patch, Osc3_Gain);
    ASSERT_SAME_OFFSET(BassSynthPatch, filter_resonance, Patch, Filter_Resonance);
    ASSERT_SAME_OFFSET(BassSynthPatch, amp_gain, Patch, Amp_Gain);
    ASSERT_SAME_OFFSET(BassSynthPatch, filter_cutoff, Patch, Filter_Cutoff);
    ASSERT_SAME_OFFSET(BassSynthPatch, filter_attack, Patch, Filter_Attack);
    ASSERT_SAME_OFFSET(BassSynthPatch, filter_decay, Patch, Filter_Decay);
    ASSERT_SAME_OFFSET(BassSynthPatch, filter_sustain, Patch, Filter_Sustain);
    ASSERT_SAME_OFFSET(BassSynthPatch, filter_release, Patch, Filter_Release);
    ASSERT_SAME_OFFSET(BassSynthPatch, filter_emphasis, Patch, Filter_Emphasis);
    ASSERT_SAME_OFFSET(BassSynthPatch, amp_attack, Patch, Amp_Attack);
    ASSERT_SAME_OFFSET(BassSynthPatch, amp_decay, Patch, Amp_Decay);
    ASSERT_SAME_OFFSET(BassSynthPatch, amp_sustain, Patch, Amp_Sustain);
    ASSERT_SAME_OFFSET(BassSynthPatch, amp_release, Patch, Amp_Release);
    ASSERT_SAME_OFFSET(BassSynthPatch, glide_time, Patch, Glide_GlideTime);
    ASSERT_SAME_OFFSET(BassSynthPatch, glide_mode, Patch, Glide_Mode);
    ASSERT_SAME_OFFSET(BassSynthPatch, mono_envelope_legato, Patch, Mono_EnvelopeLegato);
    ASSERT_SAME_OFFSET(BassSynthPatch, unison_detune, Patch, Unison_UnisonDetune);
    ASSERT_SAME_OFFSET(BassSynthPatch, unison_spread, Patch, Unison_UnisonSpread);
    ASSERT_SAME_OFFSET(BassSynthPatch, name, Patch, name);
    ASSERT_SAME_OFFSET(BassSynthPatch, mod_slots, Patch, mod_slots);
    ASSERT_SAME_OFFSET(BassSynthPatch, lfo, Patch, lfo_config);
    ASSERT_SAME_OFFSET(BassSynthPatch, effects, Patch, effects_config);

    static_assert(sizeof(BassSynthPatchBank) == sizeof(PatchBank), "patch bank size");
    ASSERT_SAME_OFFSET(BassSynthPatchBank, patches, PatchBank, patches);
    ASSERT_SAME_OFFSET(BassSynthPatchBank, count, PatchBank, count);
    ASSERT_SAME_OFFSET(BassSynthPatchBank, current_slot, PatchBank, current);

    static_assert(sizeof(BassSynthConfig) == sizeof(Config), "config size");
    ASSERT_SAME_OFFSET(BassSynthConfig, midi_port, Config, midi_port);
    ASSERT_SAME_OFFSET(BassSynthConfig, patches_dir, Config, patches_dir);

    static_assert(sizeof(BassSynthSharedRegionHeader) == 24, "region header size");
    static_assert(offsetof(BassSynthSharedRegionHeader, region_size) == 8, "region_size offset");
    static_assert(offsetof(BassSynthSharedRegionHeader, owner_epoch) == 16, "owner_epoch offset");

    static_assert(sizeof(BassSynthSharedState) == 48, "shared state size");
    static_assert(offsetof(BassSynthSharedState, current_slot) == 8, "shared state current slot offset");
    static_assert(offsetof(BassSynthSharedState, patch_bank_sequence) == 16, "shared state patch sequence offset");
    static_assert(offsetof(BassSynthSharedState, current_patch_sequence) == 24, "shared state current patch sequence offset");
    static_assert(offsetof(BassSynthSharedState, config_sequence) == 32, "shared state config sequence offset");
    static_assert(offsetof(BassSynthSharedState, applied_patch_sequence) == 40, "shared state applied patch sequence offset");

    static_assert(sizeof(BassSynthSharedRegion) == 37264, "shared region size");
    static_assert(offsetof(BassSynthSharedRegion, header) == 0, "shared region header offset");
    static_assert(offsetof(BassSynthSharedRegion, state) == 24, "shared region state offset");
    static_assert(offsetof(BassSynthSharedRegion, config) == 72, "shared region config offset");
    static_assert(offsetof(BassSynthSharedRegion, patch_bank) == 392, "shared region patch bank offset");

    static_assert(sizeof(BassSynthCommandMessage) == 32, "command message size");
    static_assert(offsetof(BassSynthCommandMessage, slot) == 12, "command slot offset");
    static_assert(offsetof(BassSynthCommandMessage, patch_bank_sequence) == 16, "command patch sequence offset");
    static_assert(offsetof(BassSynthCommandMessage, config_sequence) == 24, "command config sequence offset");

    static_assert(sizeof(BassSynthEventMessage) == 32, "event message size");
    static_assert(offsetof(BassSynthEventMessage, slot) == 12, "event slot offset");
    static_assert(offsetof(BassSynthEventMessage, patch_bank_sequence) == 16, "event patch sequence offset");
    static_assert(offsetof(BassSynthEventMessage, current_patch_sequence) == 24, "event current patch sequence offset");

    assert(BASS_SYNTH_SHM_ABI_VERSION == 2u);
    assert(BASS_SYNTH_MAX_PATCHES == MAX_PATCHES);
    assert(BASS_SYNTH_BOOTSTRAP_TEXT_PAYLOAD_SIZE == sizeof(BassSynthBootstrapTextPayload));
    assert(BASS_SYNTH_EVENT_PRIORITY_CRITICAL > BASS_SYNTH_EVENT_PRIORITY_NORMAL);
    return 0;
}
