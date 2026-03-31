import { usePatchStore } from '../../store/patchStore.ts'

// Panels — to be implemented in Stage 2
// import OscillatorPanel from '../OscillatorPanel/OscillatorPanel.tsx'
// import FilterPanel from '../FilterPanel/FilterPanel.tsx'
// import EnvelopePanel from '../EnvelopePanel/EnvelopePanel.tsx'
// import EffectsChain from '../EffectsChain/EffectsChain.tsx'

export default function PatchEditor() {
  const { editingPatch, activeSlotId } = usePatchStore()

  if (!editingPatch) {
    return (
      <div className="flex items-center justify-center h-full text-gray-600 text-sm">
        Select a patch to edit
      </div>
    )
  }

  return (
    <div className="flex flex-col gap-4 p-4">
      <div className="flex items-center gap-3">
        <span className="text-xs text-gray-500 tabular-nums">
          {activeSlotId !== null ? String(activeSlotId).padStart(3, '0') : '---'}
        </span>
        <h2 className="text-lg font-semibold">{editingPatch.name}</h2>
      </div>

      {/* Panels will be slotted in here during Stage 2 */}
      <div className="grid grid-cols-3 gap-4">
        <Placeholder label="Oscillators" />
        <Placeholder label="Filter" />
        <Placeholder label="Amp / Glide" />
      </div>
      <Placeholder label="Effects Chain" />
    </div>
  )
}

function Placeholder({ label }: { label: string }) {
  return (
    <div className="border border-dashed border-gray-700 rounded-lg p-4 text-gray-600 text-sm text-center">
      {label}
    </div>
  )
}
