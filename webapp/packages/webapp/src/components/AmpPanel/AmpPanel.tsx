import { MAX_LEVEL_GAIN } from '@bela/types'
import Panel from '../controls/Panel.tsx'
import Knob from '../controls/Knob.tsx'
import EnvelopeEditor from '../controls/EnvelopeEditor.tsx'
import { usePatchStore } from '../../store/patchStore.ts'

export default function AmpPanel() {
  const { editingPatch, updateParam } = usePatchStore()
  if (!editingPatch) return null

  const { amp, unison } = editingPatch

  return (
    <Panel title="Amp" className="w-fit">
      <div className="flex flex-col gap-3">
        <EnvelopeEditor value={amp.env} onChange={(env) => updateParam((p) => ({ ...p, amp: { ...p.amp, env } }))} />
        <div className="flex items-center gap-4 border-t border-gray-700 pt-3">
          <Knob
            value={amp.level} min={0} max={MAX_LEVEL_GAIN} label="Level"
            onChange={(v) => updateParam((p) => ({ ...p, amp: { ...p.amp, level: v } }))}
            scale="gain"
          />
          <div className="border-l border-gray-700 pl-4 flex items-center gap-4">
            <Knob
              value={unison.detune} min={0} max={100} label="Detune"
              onChange={(v) => updateParam((p) => ({ ...p, unison: { ...p.unison, detune: v } }))}
              decimals={1} unit="¢"
            />
            <Knob
              value={unison.spread} min={0} max={1} label="Spread"
              onChange={(v) => updateParam((p) => ({ ...p, unison: { ...p.unison, spread: v } }))}
              decimals={2}
            />
          </div>
        </div>
      </div>
    </Panel>
  )
}
