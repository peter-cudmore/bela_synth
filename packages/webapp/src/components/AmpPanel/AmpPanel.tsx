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
    <Panel title="Amp / Glide" className="w-[280px] shrink-0">
      <div className="flex flex-col gap-3">
        <div className="flex items-center gap-4">
          <Knob
            value={amp.level}
            min={0} max={1}
            label="Level"
            onChange={(v) => updateParam((p) => ({ ...p, amp: { ...p.amp, level: v } }))}
            decimals={2}
          />
          <div className="flex flex-col items-center gap-1 border-l border-gray-700 pl-4">
            <Toggle
              value={glide.enabled}
              label="Glide"
              onChange={(v) => updateParam((p) => ({ ...p, glide: { ...p.glide, enabled: v } }))}
            />
            {glide.enabled && (
              <Knob
                value={glide.time}
                min={0} max={2}
                label="Time"
                onChange={(v) => updateParam((p) => ({ ...p, glide: { ...p.glide, time: v } }))}
                decimals={2} unit="s"
              />
            )}
          </div>
        </div>
        <EnvelopeEditor
          value={amp.env}
          onChange={(env) => updateParam((p) => ({ ...p, amp: { ...p.amp, env } }))}
        />
      </div>
    </Panel>
  )
}
