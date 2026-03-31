import Panel from '../controls/Panel.tsx'
import Knob from '../controls/Knob.tsx'
import Toggle from '../controls/Toggle.tsx'
import EnvelopeEditor from '../controls/EnvelopeEditor.tsx'
import { usePatchStore } from '../../store/patchStore.ts'

export default function AmpPanel() {
  const { editingPatch, updateParam } = usePatchStore()
  if (!editingPatch) return null

  const { amp, glide } = editingPatch

  return (
    <Panel title="Amp / Glide">
      <div className="flex gap-6 items-start">
        <div className="flex flex-col gap-3 items-center">
          <Knob
            value={amp.level}
            min={0} max={1}
            label="Level"
            onChange={(v) => updateParam((p) => ({ ...p, amp: { ...p.amp, level: v } }))}
            decimals={2}
          />
          <div className="flex flex-col gap-2 items-center border-t border-gray-700 pt-2 w-full">
            <Toggle
              value={glide.enabled}
              label="Glide"
              onChange={(v) => updateParam((p) => ({ ...p, glide: { ...p.glide, enabled: v } }))}
            />
            {glide.enabled && (
              <Knob
                value={glide.time}
                min={0.001} max={2}
                label="Time"
                onChange={(v) => updateParam((p) => ({ ...p, glide: { ...p.glide, time: v } }))}
                decimals={2} unit="s"
              />
            )}
          </div>
        </div>

        <div className="border-l border-gray-700 pl-4">
          <EnvelopeEditor
            value={amp.env}
            onChange={(env) => updateParam((p) => ({ ...p, amp: { ...p.amp, env } }))}
          />
        </div>
      </div>
    </Panel>
  )
}
