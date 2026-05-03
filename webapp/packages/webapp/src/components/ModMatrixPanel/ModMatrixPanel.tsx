import Panel from '../controls/Panel.tsx'
import Knob from '../controls/Knob.tsx'
import { usePatchStore } from '../../store/patchStore.ts'
import type { ModSlot, ModSource, ModTarget } from '@bela/types'

const N_MOD_SLOTS = 8

const SOURCES: { value: ModSource; label: string }[] = [
  { value: 'lfo',        label: 'LFO' },
  { value: 'velocity',   label: 'Velocity' },
  { value: 'pitch',      label: 'Pitch' },
  { value: 'aftertouch', label: 'Aftertouch' },
]

const TARGETS: { value: ModTarget; label: string }[] = [
  { value: 'filter_cutoff',      label: 'Filter Cutoff' },
  { value: 'filter_resonance',   label: 'Filter Res' },
  { value: 'filter_env_attack',  label: 'Filter Env A' },
  { value: 'filter_env_decay',   label: 'Filter Env D' },
  { value: 'filter_env_sustain', label: 'Filter Env S' },
  { value: 'filter_env_release', label: 'Filter Env R' },
  { value: 'amp_env_attack',     label: 'Amp Env A' },
  { value: 'amp_env_decay',      label: 'Amp Env D' },
  { value: 'amp_env_sustain',    label: 'Amp Env S' },
  { value: 'amp_env_release',    label: 'Amp Env R' },
  { value: 'osc1_pitch',         label: 'Osc 1 Pitch' },
  { value: 'osc2_pitch',         label: 'Osc 2 Pitch' },
  { value: 'osc3_pitch',         label: 'Osc 3 Pitch' },
  { value: 'osc1_gain',          label: 'Osc 1 Gain' },
  { value: 'osc2_gain',          label: 'Osc 2 Gain' },
  { value: 'osc3_gain',          label: 'Osc 3 Gain' },
  { value: 'amp_level',          label: 'Amp Level' },
  { value: 'unison_detune',      label: 'Unison Detune' },
]

const SELECT_CLASS =
  'bg-gray-800 border border-gray-700 rounded text-xs text-gray-300 px-1 py-0.5 focus:outline-none focus:border-accent'

export default function ModMatrixPanel() {
  const updateParam = usePatchStore((s) => s.updateParam)
  const modMatrix = usePatchStore((s) => s.editingPatch?.mod_matrix ?? [])

  const setSlots = (slots: ModSlot[]) =>
    updateParam((p) => ({ ...p, mod_matrix: slots }))

  const updateSlot = (i: number, partial: Partial<ModSlot>) =>
    setSlots(modMatrix.map((s, j) => (j === i ? { ...s, ...partial } : s)))

  const removeSlot = (i: number) =>
    setSlots(modMatrix.filter((_, j) => j !== i))

  const addSlot = () => {
    if (modMatrix.length >= N_MOD_SLOTS) return
    setSlots([...modMatrix, { source: 'lfo', target: 'filter_cutoff', amount: 0 }])
  }

  return (
    <Panel title="Mod Matrix">
      <div className="flex flex-col gap-2 min-w-[280px]">
        {modMatrix.length === 0 && (
          <p className="text-xs text-gray-600 py-1">No modulation slots.</p>
        )}

        {modMatrix.map((slot, i) => (
          <div key={i} className="flex items-center gap-2">
            <select
              value={slot.source}
              onChange={(e) => updateSlot(i, { source: e.target.value as ModSource })}
              className={SELECT_CLASS}
            >
              {SOURCES.map((s) => (
                <option key={s.value} value={s.value}>{s.label}</option>
              ))}
            </select>

            <span className="text-gray-600 text-xs shrink-0">→</span>

            <select
              value={slot.target}
              onChange={(e) => updateSlot(i, { target: e.target.value as ModTarget })}
              className={SELECT_CLASS}
            >
              {TARGETS.map((t) => (
                <option key={t.value} value={t.value}>{t.label}</option>
              ))}
            </select>

            <Knob
              label="Amt"
              value={slot.amount}
              min={-1}
              max={1}
              onChange={(v) => updateSlot(i, { amount: v })}
              decimals={2}
            />

            <button
              onClick={() => removeSlot(i)}
              className="text-gray-600 hover:text-red-400 transition-colors text-sm leading-none shrink-0"
              title="Remove slot"
            >
              ×
            </button>
          </div>
        ))}

        <button
          onClick={addSlot}
          disabled={modMatrix.length >= N_MOD_SLOTS}
          className="mt-1 text-xs text-gray-500 hover:text-gray-300 disabled:opacity-30 disabled:cursor-not-allowed transition-colors text-left"
        >
          + Add slot
        </button>
      </div>
    </Panel>
  )
}
