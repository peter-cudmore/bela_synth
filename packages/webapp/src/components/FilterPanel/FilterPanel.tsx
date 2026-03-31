import Panel from '../controls/Panel.tsx'
import Knob from '../controls/Knob.tsx'
import EnvelopeEditor from '../controls/EnvelopeEditor.tsx'
import { usePatchStore } from '../../store/patchStore.ts'

export default function FilterPanel() {
  const { editingPatch, updateParam } = usePatchStore()
  if (!editingPatch) return null

  const { filter } = editingPatch

  return (
    <Panel title="Filter — SVF Low Pass">
      <div className="flex gap-6 items-start">
        <div className="flex flex-col gap-3 items-center">
          <div className="flex gap-3">
            <Knob
              value={filter.cutoff}
              min={20} max={20000}
              label="Cutoff"
              scale="log"
              onChange={(v) => updateParam((p) => ({ ...p, filter: { ...p.filter, cutoff: v } }))}
              decimals={0} unit="Hz"
            />
            <Knob
              value={filter.resonance}
              min={0} max={1}
              label="Res"
              onChange={(v) => updateParam((p) => ({ ...p, filter: { ...p.filter, resonance: v } }))}
              decimals={2}
            />
            <Knob
              value={filter.envAmount}
              min={-1} max={1}
              label="Env"
              onChange={(v) => updateParam((p) => ({ ...p, filter: { ...p.filter, envAmount: v } }))}
              decimals={2}
            />
          </div>
        </div>

        <div className="border-l border-gray-700 pl-4">
          <EnvelopeEditor
            value={filter.env}
            onChange={(env) => updateParam((p) => ({ ...p, filter: { ...p.filter, env } }))}
          />
        </div>
      </div>
    </Panel>
  )
}
