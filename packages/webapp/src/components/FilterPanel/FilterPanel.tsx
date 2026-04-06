import type { FilterMode } from '@bela/types'
import Panel from '../controls/Panel.tsx'
import Knob from '../controls/Knob.tsx'
import EnvelopeEditor from '../controls/EnvelopeEditor.tsx'
import { usePatchStore } from '../../store/patchStore.ts'

const MODES: { value: FilterMode; label: string }[] = [
  { value: 'lp', label: 'LP' },
  { value: 'hp', label: 'HP' },
]

export default function FilterPanel() {
  const { editingPatch, updateParam } = usePatchStore()
  if (!editingPatch) return null

  const { filter } = editingPatch
  const set = (partial: Partial<typeof filter>) =>
    updateParam((p) => ({ ...p, filter: { ...p.filter, ...partial } }))

  return (
    <Panel title="Filter" className="w-full h-full">
      <div className="flex items-start gap-6">
        <div className="flex items-start gap-3">
          <div className="mt-[44px]">
            <Knob value={filter.cutoff}    min={20} max={20000} label="Cutoff" scale="log" onChange={(v) => set({ cutoff: v })} decimals={0} unit="Hz" />
          </div>
          <div className="flex flex-col items-center">
            <div className="h-[44px] flex items-end pb-1">
              <div className="flex gap-0.5">
                {MODES.map((m) => (
                  <button
                    key={m.value}
                    onClick={() => set({ mode: m.value })}
                    className={`px-1.5 py-0.5 text-xs rounded transition-colors ${
                      filter.mode === m.value
                        ? 'bg-accent text-white'
                        : 'bg-gray-800 text-gray-500 hover:text-gray-300'
                    }`}
                  >
                    {m.label}
                  </button>
                ))}
              </div>
            </div>
            <Knob value={filter.resonance} min={0} max={1} label="Res" onChange={(v) => set({ resonance: v })} decimals={2} />
          </div>
          <div className="mt-[44px]">
            <Knob value={filter.envAmount} min={-1} max={1} label="Env" onChange={(v) => set({ envAmount: v })} decimals={2} />
          </div>
        </div>
        <div className="border-l border-gray-700 pl-6">
          <EnvelopeEditor value={filter.env} onChange={(env) => set({ env })} />
        </div>
      </div>
    </Panel>
  )
}
