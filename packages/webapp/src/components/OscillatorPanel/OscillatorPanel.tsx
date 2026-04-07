import type { OscParams, Patch } from '@bela/types'
import Panel from '../controls/Panel.tsx'
import Knob from '../controls/Knob.tsx'
import Toggle from '../controls/Toggle.tsx'
import WaveformSelect from '../controls/WaveformSelect.tsx'
import { usePatchStore } from '../../store/patchStore.ts'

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
    <Panel title="Oscillators" className="w-full">
      <div className="flex gap-3">
        {([0, 1, 2] as const).map((i) => {
          const osc = editingPatch.oscillators[i]
          return (
            <div key={i} className="flex-1 flex flex-col gap-2 items-center bg-gray-900/50 border border-gray-700 rounded p-2">
              <span className="text-xs text-gray-500 self-start">OSC {i + 1}</span>
              <WaveformSelect value={osc.waveform} onChange={(v) => updateOsc(i, { waveform: v })} />
              <div className="grid grid-cols-2 gap-2 justify-items-center">
                <Knob value={osc.level}  min={0}    max={1}   label="Level" onChange={(v) => updateOsc(i, { level: v })}                decimals={2} />
                <Knob value={osc.octave} min={-2}   max={2}   label="Oct"   onChange={(v) => updateOsc(i, { octave: Math.round(v) })}   decimals={0} />
                <Knob value={osc.semi}   min={-12}  max={12}  label="Semi"  onChange={(v) => updateOsc(i, { semi: Math.round(v) })}     decimals={0} />
                <Knob value={osc.fine}   min={-100} max={100} label="Fine"  onChange={(v) => updateOsc(i, { fine: Math.round(v) })}    decimals={0} unit="¢" />
              </div>
            </div>
          )
        })}

        {/* Unison / Glide */}
        <div className="w-32 shrink-0 flex flex-col gap-3 bg-gray-900/50 border border-gray-700 rounded p-2">
          <div className="flex flex-col gap-2 items-center">
            <span className="text-xs text-gray-500 self-start">UNISON</span>
            <Knob
              value={editingPatch.unison.detune}
              min={0} max={100}
              label="Detune"
              onChange={(v) => updateParam((p) => ({ ...p, unison: { detune: v } }))}
              decimals={1} unit="¢"
            />
          </div>
          <div className="flex flex-col gap-2 items-center border-t border-gray-700 pt-2">
            <span className="text-xs text-gray-500 self-start">GLIDE</span>
            <div className="flex gap-3">
              <Toggle
                value={editingPatch.glide.enabled}
                label="On"
                onChange={(v) => updateParam((p) => ({ ...p, glide: { ...p.glide, enabled: v } }))}
              />
              <Toggle
                value={editingPatch.glide.legato}
                label="Legato"
                onChange={(v) => updateParam((p) => ({ ...p, glide: { ...p.glide, legato: v } }))}
              />
            </div>
            {editingPatch.glide.enabled && (
              <Knob
                value={editingPatch.glide.time}
                min={0} max={2}
                label="Time"
                onChange={(v) => updateParam((p) => ({ ...p, glide: { ...p.glide, time: v } }))}
                decimals={2} unit="s"
              />
            )}
          </div>
        </div>
      </div>
    </Panel>
  )
}
