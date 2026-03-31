import { create } from 'zustand'
import type { Patch, PatchSlot } from '@bela/types'
import { api } from '../api/client.ts'

interface PatchStore {
  // Patch bank
  slots: PatchSlot[]
  activeSlotId: number | null

  // Currently loaded/editing patch
  editingPatch: Patch | null

  // Async state
  loading: boolean
  error: string | null

  // Actions
  fetchSlots: () => Promise<void>
  loadPatch: (id: number) => Promise<void>
  savePatch: (id: number, patch: Patch) => Promise<void>
  clearSlot: (id: number) => Promise<void>
  updateLiveParam: (partial: Partial<Patch>) => Promise<void>
  setEditingPatch: (patch: Patch) => void
}

export const usePatchStore = create<PatchStore>((set, get) => ({
  slots: [],
  activeSlotId: null,
  editingPatch: null,
  loading: false,
  error: null,

  fetchSlots: async () => {
    set({ loading: true, error: null })
    try {
      const slots = await api.patches.list()
      set({ slots, loading: false })
    } catch (e) {
      set({ error: String(e), loading: false })
    }
  },

  loadPatch: async (id) => {
    set({ loading: true, error: null })
    try {
      const patch = await api.patches.load(id)
      set({ editingPatch: patch, activeSlotId: id, loading: false })
    } catch (e) {
      set({ error: String(e), loading: false })
    }
  },

  savePatch: async (id, patch) => {
    set({ loading: true, error: null })
    try {
      await api.patches.save(id, patch)
      // Refresh slot list so name/occupied state updates
      const slots = await api.patches.list()
      set({ slots, loading: false })
    } catch (e) {
      set({ error: String(e), loading: false })
    }
  },

  clearSlot: async (id) => {
    set({ loading: true, error: null })
    try {
      await api.patches.clear(id)
      const slots = await api.patches.list()
      const { activeSlotId, editingPatch } = get()
      set({
        slots,
        loading: false,
        activeSlotId: activeSlotId === id ? null : activeSlotId,
        editingPatch: activeSlotId === id ? null : editingPatch,
      })
    } catch (e) {
      set({ error: String(e), loading: false })
    }
  },

  updateLiveParam: async (partial) => {
    try {
      const updated = await api.parameters.patch(partial)
      set({ editingPatch: updated })
    } catch (e) {
      set({ error: String(e) })
    }
  },

  setEditingPatch: (patch) => set({ editingPatch: patch }),
}))
