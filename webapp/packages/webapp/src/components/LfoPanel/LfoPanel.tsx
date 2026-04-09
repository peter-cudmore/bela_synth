import Panel from '../controls/Panel.tsx'
import Knob from '../controls/Knob.tsx'
import Toggle from '../controls/Toggle.tsx'
import { usePatchStore } from '../../store/patchStore.ts'
import type { LfoConfig, LfoWaveform } from '@bela/types'

const WAVEFORMS: { value: LfoWaveform; label: string }[] = [
  { value: 'sin', label: 'SIN' },
  { value: 'tri', label: 'TRI' },
  { value: 'saw', label: 'SAW' },
  { value: 'sqr', label: 'SQR' },
]

export default function LfoPanel() {
  const updateParam = usePatchStore((s) => s.updateParam)
  const lfo = usePatchStore((s) => s.editingPatch?.lfo)

  if (!lfo) return null

  const update = (partial: Partial<LfoConfig>) =>
    updateParam((p) => ({ ...p, lfo: { ...p.lfo, ...partial } }))

  return (
    <Panel title="LFO">
      <div className="flex flex-col gap-3">
        {/* Waveform selector */}
        <div className="flex gap-1">
          {WAVEFORMS.map((w) => (
            <button
              key={w.value}
              onClick={() => update({ waveform: w.value })}
              className={`flex-1 py-0.5 text-xs rounded transition-colors ${
                lfo.waveform === w.value
                  ? 'bg-accent text-white'
                  : 'bg-gray-800 text-gray-500 hover:text-gray-300'
              }`}
            >
              {w.label}
            </button>
          ))}
        </div>

        {/* Rate knob + toggles */}
        {/* When sync=true, rate_hz is reinterpreted as cycles-per-beat:
            0.0625 = 1 cycle per 16 beats, 1.0 = 1/beat, 4.0 = 4/beat (16th note) */}
        <div className="flex items-end gap-4">
          <Knob
            label="Rate"
            value={lfo.rate_hz}
            min={lfo.sync ? 0.0625 : 0.01}
            max={lfo.sync ? 4 : 20}
            onChange={(v) => update({ rate_hz: v })}
            scale="log"
            decimals={lfo.sync ? 3 : 2}
            unit={lfo.sync ? '×♩' : ' Hz'}
          />
          <div className="flex flex-col gap-2">
            <Toggle
              label="Sync"
              value={lfo.sync}
              onChange={(v) => update({ sync: v })}
            />
            <Toggle
              label="Retrig"
              value={lfo.retrigger}
              onChange={(v) => update({ retrigger: v })}
            />
          </div>
        </div>
      </div>
    </Panel>
  )
}
