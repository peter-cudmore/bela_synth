#include "../src/kernel/synth.h"
#include "../src/kernel/glide.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

float sample_time = 1.0f / 48000.0f;
float sample_rate = 48000.0f;

struct SimState {
    MonophonicNoteState held{};
    MonoVoicePhase phase = MonoVoicePhase::Silent;
    NoteData current{0, 0};
};

struct SimResult {
    MonoTransitionPlan plan{};
    bool has_target = false;
    NoteData target{0, 0};
};

static void fail(const char* message) {
    std::cerr << "FAIL: " << message << std::endl;
    std::exit(1);
}

static void expect(bool condition, const char* message) {
    if (!condition) fail(message);
}

static void expect_near(float actual, float expected, float tolerance, const char* message) {
    if (std::fabs(actual - expected) > tolerance) fail(message);
}

static SimResult simulate_event(SimState& state, GlideModeEnum glide_mode, bool envelope_legato, NoteOnOffEvent event) {
    SimResult result{};

    if (event.vel == 0) {
        if (!release_held_note(state.held, event.note)) return result;
        if (state.held.held_total == 0) {
            if (state.phase == MonoVoicePhase::Silent) return result;
            result.plan = plan_mono_transition(glide_mode, envelope_legato, MonoTransitionKind::FinalRelease);
            return result;
        }

        NoteData next = current_held_note(state.held);
        if (next.midi_note == state.current.midi_note) return result;

        result.has_target = true;
        result.target = next;
        result.plan = plan_mono_transition(glide_mode, envelope_legato, MonoTransitionKind::FallbackTransition);
        return result;
    }

    const bool had_held_notes = state.held.held_total != 0;
    hold_note(state.held, event);

    result.has_target = true;
    result.target = {event.note, event.vel};
    result.plan = plan_mono_transition(
        glide_mode,
        envelope_legato,
        had_held_notes
            ? MonoTransitionKind::HeldNoteTransition
            : (state.phase == MonoVoicePhase::Silent
                ? MonoTransitionKind::SilentStart
                : MonoTransitionKind::PhraseRestart));
    return result;
}

static void apply_result(SimState& state, const SimResult& result) {
    if (result.has_target) {
        state.current = result.target;
    }

    switch (result.plan.envelope_action) {
        case MonoEnvelopeAction::Start:
        case MonoEnvelopeAction::Retrigger:
        case MonoEnvelopeAction::Hold:
            state.phase = MonoVoicePhase::Active;
            return;
        case MonoEnvelopeAction::Release:
            state.phase = MonoVoicePhase::Release;
            return;
        case MonoEnvelopeAction::None:
        default:
            return;
    }
}

static SimResult step(SimState& state, GlideModeEnum glide_mode, bool envelope_legato, uint8_t note, uint8_t vel) {
    SimResult result = simulate_event(state, glide_mode, envelope_legato, {note, vel});
    apply_result(state, result);
    return result;
}

static void test_stale_note_off_does_not_release_current_note() {
    SimState state{};

    step(state, GLIDE_OFF, false, 60, 100);
    SimResult overlap = step(state, GLIDE_OFF, false, 64, 110);
    SimResult stale_off = step(state, GLIDE_OFF, false, 60, 0);

    expect(overlap.plan.kind == MonoTransitionKind::HeldNoteTransition, "overlap should be a held-note transition");
    expect(stale_off.plan.kind == MonoTransitionKind::None, "stale note-off should not trigger a transition");
    expect(state.held.held_total == 1, "stale note-off should leave one held note");
    expect(state.current.midi_note == 64, "stale note-off should keep the current note");
}

static void test_fallback_transition_returns_without_release() {
    SimState state{};

    step(state, GLIDE_LEGATO, true, 60, 100);
    step(state, GLIDE_LEGATO, true, 64, 110);
    SimResult fallback = step(state, GLIDE_LEGATO, true, 64, 0);

    expect(fallback.plan.kind == MonoTransitionKind::FallbackTransition, "note-off with a held fallback should plan a fallback transition");
    expect(fallback.plan.pitch_action == MonoPitchAction::Glide, "legato fallback should glide");
    expect(fallback.plan.envelope_action == MonoEnvelopeAction::Hold, "envelope legato should hold envelopes on fallback");
    expect(state.current.midi_note == 60, "fallback should return to the prior held note");
}

static void test_new_phrase_after_silence_is_not_stale_legato() {
    SimState state{};

    step(state, GLIDE_LEGATO, true, 60, 100);
    SimResult release = step(state, GLIDE_LEGATO, true, 60, 0);
    expect(release.plan.kind == MonoTransitionKind::FinalRelease, "final note-off should enter release");

    state.phase = MonoVoicePhase::Silent;  // emulate the release envelope reaching silence
    SimResult restart = step(state, GLIDE_LEGATO, true, 64, 120);

    expect(restart.plan.kind == MonoTransitionKind::SilentStart, "new note after silence should start a new phrase");
    expect(restart.plan.pitch_action == MonoPitchAction::Snap, "new phrase after silence should snap");
    expect(restart.plan.envelope_action == MonoEnvelopeAction::Start, "new phrase after silence should start envelopes");
}

static void test_duplicate_same_note_presses_decrement_cleanly() {
    SimState state{};

    step(state, GLIDE_OFF, false, 60, 100);
    step(state, GLIDE_OFF, false, 60, 120);
    SimResult first_release = step(state, GLIDE_OFF, false, 60, 0);
    SimResult second_release = step(state, GLIDE_OFF, false, 60, 0);

    expect(first_release.plan.kind == MonoTransitionKind::None, "releasing one duplicate note should not release the phrase");
    expect(state.held.held_total == 0, "both duplicate note-offs should clear the held-note count");
    expect(second_release.plan.kind == MonoTransitionKind::FinalRelease, "final duplicate note-off should release the phrase");
}

static void test_glide_mode_off_snaps_on_transitions() {
    MonoTransitionPlan held = plan_mono_transition(GLIDE_OFF, false, MonoTransitionKind::HeldNoteTransition);
    MonoTransitionPlan fallback = plan_mono_transition(GLIDE_OFF, false, MonoTransitionKind::FallbackTransition);

    expect(held.pitch_action == MonoPitchAction::Snap, "glide mode off should snap on held-note transitions");
    expect(fallback.pitch_action == MonoPitchAction::Snap, "glide mode off should snap on fallback transitions");
}

static void test_glide_mode_legato_only_glides_while_held() {
    MonoTransitionPlan held = plan_mono_transition(GLIDE_LEGATO, true, MonoTransitionKind::HeldNoteTransition);
    MonoTransitionPlan restart = plan_mono_transition(GLIDE_LEGATO, true, MonoTransitionKind::PhraseRestart);

    expect(held.pitch_action == MonoPitchAction::Glide, "legato mode should glide on held-note transitions");
    expect(restart.pitch_action == MonoPitchAction::Snap, "legato mode should snap on phrase restarts");
}

static void test_glide_mode_always_glides_from_release() {
    SimState state{};

    step(state, GLIDE_ALWAYS, false, 60, 100);
    SimResult release = step(state, GLIDE_ALWAYS, false, 60, 0);
    expect(release.plan.kind == MonoTransitionKind::FinalRelease, "final release should enter release phase");
    expect(state.phase == MonoVoicePhase::Release, "final release should keep explicit release state until silence");

    SimResult restart = step(state, GLIDE_ALWAYS, false, 64, 120);
    expect(restart.plan.kind == MonoTransitionKind::PhraseRestart, "new note during release should be a phrase restart");
    expect(restart.plan.pitch_action == MonoPitchAction::Glide, "always mode should glide from the releasing pitch");
    expect(restart.plan.envelope_action == MonoEnvelopeAction::Retrigger, "new phrase during release should retrigger envelopes");
}

static void test_midi_note_zero_can_glide() {
    GlideConfig config{};
    config.time_ms = 100.0f;
    config.mode = GLIDE_ALWAYS;

    GlideState state{};
    glide_snap(&state, 0.0f);
    begin_glide(&config, &state, 12.0f);

    expect(state.initialized, "glide state should stay initialized after snapping to MIDI note 0");
    expect(glide_active(&state), "glide should remain active when gliding away from MIDI note 0");
    expect(state.current_note == 0.0f, "glide should start from MIDI note 0 instead of snapping immediately");
    expect(state.target_note == 12.0f, "glide target should be the requested note");
}

static void test_glide_time_respects_render_frame_count() {
    GlideConfig config{};
    config.time_ms = 2000.0f;
    config.mode = GLIDE_ALWAYS;

    GlideState state{};
    glide_snap(&state, 60.0f);
    begin_glide(&config, &state, 72.0f);

    const float after_one_8_frame_tick = tick_glide(&state, 8);
    expect_near(after_one_8_frame_tick, 60.001f, 0.0002f, "2 second glide should advance by 8 samples, not a whole render block constant");

    const float after_one_24_frame_tick = tick_glide(&state, 24);
    expect_near(after_one_24_frame_tick, 60.004f, 0.0002f, "glide progress should scale with the actual frame count per tick");
}

int main() {
    test_stale_note_off_does_not_release_current_note();
    test_fallback_transition_returns_without_release();
    test_new_phrase_after_silence_is_not_stale_legato();
    test_duplicate_same_note_presses_decrement_cleanly();
    test_glide_mode_off_snaps_on_transitions();
    test_glide_mode_legato_only_glides_while_held();
    test_glide_mode_always_glides_from_release();
    test_midi_note_zero_can_glide();
    test_glide_time_respects_render_frame_count();
    std::cout << "mono_glide_test passed" << std::endl;
    return 0;
}
