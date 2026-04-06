import { useState } from 'react'
import { usePatchStore } from '../../store/patchStore.ts'
import OscillatorPanel from '../OscillatorPanel/OscillatorPanel.tsx'
import FilterPanel from '../FilterPanel/FilterPanel.tsx'
import AmpPanel from '../AmpPanel/AmpPanel.tsx'
import EffectsChain from '../EffectsChain/EffectsChain.tsx'

export default function PatchEditor() {
  const { editingPatch, activeSlotId, savePatch, setEditingPatch, loading } = usePatchStore()
  const [saving, setSaving] = useState(false)

  if (!editingPatch) {
    return (
      <div className="flex items-center justify-center h-full text-gray-600 text-sm">
        Select a patch to edit
      </div>
    )
  }

  const handleSave = async () => {
    if (activeSlotId === null) return
    setSaving(true)
    await savePatch(activeSlotId, editingPatch)
    setSaving(false)
  }

  return (
    <div className="flex flex-col gap-4 p-4 w-[960px]">
      {/* Header */}
      <div className="flex items-center gap-3">
        <span className="text-xs text-gray-500 tabular-nums w-8">
          {activeSlotId !== null ? String(activeSlotId).padStart(3, '0') : '---'}
        </span>
        <input
          type="text"
          value={editingPatch.name}
          onChange={(e) => setEditingPatch({ ...editingPatch, name: e.target.value })}
          className="bg-transparent text-lg font-semibold focus:outline-none border-b border-transparent focus:border-gray-500 transition-colors"
        />
        <button
          onClick={handleSave}
          disabled={saving || loading || activeSlotId === null}
          className="ml-auto px-3 py-1 text-xs bg-accent hover:bg-accent-muted disabled:opacity-40 disabled:cursor-not-allowed rounded transition-colors"
        >
          {saving ? 'Saving…' : 'Save'}
        </button>
      </div>

      <OscillatorPanel />
      <div className="flex gap-4 w-full">
        <div className="flex-1"><FilterPanel /></div>
        <div className="flex-1"><AmpPanel /></div>
      </div>
      <EffectsChain />
    </div>
  )
}
