import Panel from '../controls/Panel.tsx'
import Knob from '../controls/Knob.tsx'
import EnvelopeEditor from '../controls/EnvelopeEditor.tsx'
import { usePatchStore } from '../../store/patchStore.ts'

export default function AmpPanel() {
  const { editingPatch, updateParam } = usePatchStore()
  if (!editingPatch) return null

  const { amp } = editingPatch

  return (
    <Panel title="Amp" className="w-full h-full">
      <div className="flex items-start gap-6">
        <div className="mt-[44px]">
          <Knob
            value={amp.level}
            min={0} max={1}
            label="Level"
            onChange={(v) => updateParam((p) => ({ ...p, amp: { ...p.amp, level: v } }))}
            decimals={2}
          />
        </div>
        <div className="border-l border-gray-700 pl-6">
          <EnvelopeEditor
            value={amp.env}
            onChange={(env) => updateParam((p) => ({ ...p, amp: { ...p.amp, env } }))}
          />
        </div>
      </div>
    </Panel>
  )
}
