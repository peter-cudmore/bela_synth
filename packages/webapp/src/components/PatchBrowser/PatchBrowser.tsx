import { useEffect } from 'react'
import { usePatchStore } from '../../store/patchStore.ts'
import type { PatchSlot } from '@bela/types'

export default function PatchBrowser() {
  const { slots, activeSlotId, loading, fetchSlots, loadPatch, clearSlot } = usePatchStore()

  useEffect(() => { fetchSlots() }, [fetchSlots])

  return (
    <div className="flex flex-col h-full bg-surface-raised border border-gray-700 rounded-lg overflow-hidden">
      <div className="px-4 py-2 border-b border-gray-700 text-xs font-semibold text-gray-400 uppercase tracking-widest">
        Patch Bank
      </div>
      <div className="overflow-y-auto flex-1">
        {loading && slots.length === 0 && (
          <div className="p-4 text-gray-500 text-sm">Loading…</div>
        )}
        {slots.map((slot) => (
          <SlotRow
            key={slot.id}
            slot={slot}
            active={slot.id === activeSlotId}
            onLoad={() => loadPatch(slot.id)}
            onClear={() => clearSlot(slot.id)}
          />
        ))}
      </div>
    </div>
  )
}

interface SlotRowProps {
  slot: PatchSlot
  active: boolean
  onLoad: () => void
  onClear: () => void
}

function SlotRow({ slot, active, onLoad, onClear }: SlotRowProps) {
  return (
    <div
      className={`flex items-center px-3 py-1.5 text-sm border-b border-gray-800 cursor-pointer hover:bg-surface-panel transition-colors ${
        active ? 'bg-surface-panel border-l-2 border-l-accent' : ''
      }`}
      onClick={onLoad}
    >
      <span className="w-8 text-gray-500 tabular-nums shrink-0">{String(slot.id).padStart(3, '0')}</span>
      <span className={`flex-1 truncate ${slot.occupied ? 'text-gray-100' : 'text-gray-600 italic'}`}>
        {slot.occupied ? slot.name : 'empty'}
      </span>
      {slot.occupied && (
        <button
          className="ml-2 text-gray-600 hover:text-accent transition-colors text-xs"
          onClick={(e) => { e.stopPropagation(); onClear() }}
          title="Clear slot"
        >
          ✕
        </button>
      )}
    </div>
  )
}
