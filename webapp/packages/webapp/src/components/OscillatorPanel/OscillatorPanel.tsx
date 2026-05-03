import { MAX_LEVEL_GAIN, type GlideMode, type OscParams, type Patch } from '@bela/types'
import Toggle from '../controls/Toggle.tsx'
import Panel from '../controls/Panel.tsx'
import Knob from '../controls/Knob.tsx'
import WaveformSelect from '../controls/WaveformSelect.tsx'
import { usePatchStore } from '../../store/patchStore.ts'

const GLIDE_MODES: { value: GlideMode; label: string }[] = [
  { value: 'off', label: 'Off' },
  { value: 'legato', label: 'Legato' },
  { value: 'always', label: 'Always' },
]

const SELECT_CLASS =
  'bg-gray-800 border border-gray-700 rounded text-xs text-gray-300 px-2 py-1 focus:outline-none focus:border-accent'

export default function OscillatorPanel() {
  const { editingPatch, updateParam } = usePatchStore()
  if (!editingPatch) return null

  const updateOsc = (index: 0 | 1 | 2, partial: Partial<OscParams>) => {
    updateParam((p: Patch) => {
      const oscs = p.oscillators.map((o, i) =>
        i === index ? { ...o, ...partial } : o
      ) as Patch['oscillators']
      return { ...p, oscillators: oscs }
    })
  }

  return (
    <Panel title="Oscillators" className="w-fit h-full">
      <div className="flex flex-col gap-3">
        <div className="flex gap-3">
          {([0, 1, 2] as const).map((i) => {
            const osc = editingPatch.oscillators[i]
            return (
              <div key={i} className="flex flex-col gap-2 items-center bg-gray-900/50 border border-gray-700 rounded p-2">
                <span className="text-xs text-gray-500 self-start">OSC {i + 1}</span>
                <WaveformSelect value={osc.waveform} onChange={(v) => updateOsc(i, { waveform: v })} />
                <div className="flex flex-col gap-2 items-center">
                  <Knob value={osc.octave} min={-2}   max={2}   label="Oct"   onChange={(v) => updateOsc(i, { octave: Math.round(v) })}   decimals={0} />
                  <Knob value={osc.semi}   min={-12}  max={12}  label="Semi"  onChange={(v) => updateOsc(i, { semi: Math.round(v) })}     decimals={0} />
                  <Knob value={osc.fine}   min={-100} max={100} label="Fine"  onChange={(v) => updateOsc(i, { fine: Math.round(v) })}     decimals={0} unit="¢" />
                  <Knob value={osc.level}  min={0}    max={MAX_LEVEL_GAIN} label="Level" onChange={(v) => updateOsc(i, { level: v })} scale="gain" />
                </div>
              </div>
            )
          })}
        </div>

        <div className="flex items-end gap-4 border-t border-gray-700 pt-2">
          <label className="flex flex-col gap-1 text-xs text-gray-500">
            <span>Glide Mode</span>
            <select
              value={editingPatch.glide.mode}
              onChange={(e) => updateParam((p) => ({ ...p, glide: { ...p.glide, mode: e.target.value as GlideMode } }))}
              className={SELECT_CLASS}
            >
              {GLIDE_MODES.map((mode) => (
                <option key={mode.value} value={mode.value}>{mode.label}</option>
              ))}
            </select>
          </label>
          <Toggle
            value={editingPatch.mono.envelope_legato} label="Envelope Legato"
            onChange={(v) => updateParam((p) => ({ ...p, mono: { ...p.mono, envelope_legato: v } }))}
          />
          <Knob
            value={editingPatch.glide.time} min={0} max={2} label="Time"
            onChange={(v) => updateParam((p) => ({ ...p, glide: { ...p.glide, time: v } }))}
            scale="zero-log" curveMin={0.001} decimals={3} unit="s"
          />
        </div>
      </div>
    </Panel>
  )
}
