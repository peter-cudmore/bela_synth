import { create } from 'zustand'
import type { Config, MidiPort, Patch, PatchSlot } from '@bela/types'
import { api } from '../api/client.ts'

const ENABLE_SERVER_EVENTS = false

interface PatchStore {
  slots: PatchSlot[]
  activeSlotId: number | null
  editingPatch: Patch | null
  loading: boolean
  error: string | null

  config: Config | null
  midiPorts: MidiPort[]

  fetchSlots: () => Promise<void>
  loadPatch: (id: number) => Promise<void>
  savePatch: (id: number, patch: Patch) => Promise<void>
  clearSlot: (id: number) => Promise<void>
  // Optimistic update: applies immediately to UI, fires API in background
  updateParam: (updater: (p: Patch) => Patch) => void
  setEditingPatch: (patch: Patch) => void
  fetchCurrentParams: () => Promise<void>
  // Returns a cleanup function
  subscribeToEvents: () => () => void

  fetchConfig: () => Promise<void>
  updateConfig: (c: Partial<Config>) => Promise<void>
  fetchMidiPorts: () => Promise<void>
}

export const usePatchStore = create<PatchStore>((set, get) => ({
  slots: [],
  activeSlotId: null,
  editingPatch: null,
  loading: false,
  error: null,
  config: null,
  midiPorts: [],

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

  updateParam: (updater) => {
    const { editingPatch } = get()
    if (!editingPatch) return
    const next = updater(editingPatch)
    set({ editingPatch: next })
    api.parameters.patch(next).catch((e) => set({ error: String(e) }))
  },

  setEditingPatch: (patch) => set({ editingPatch: patch }),

  fetchCurrentParams: async () => {
    try {
      const [patch, { slot }] = await Promise.all([
        api.parameters.get(),
        api.currentSlot.get(),
      ])
      set({ editingPatch: patch, activeSlotId: slot })
    } catch (e) {
      set({ error: String(e) })
    }
  },

  subscribeToEvents: () => {
    if (!ENABLE_SERVER_EVENTS) {
      // TODO: re-enable once the server-side event stream is restored.
      return () => {}
    }

    const es = new EventSource('/api/events')
    es.addEventListener('patch_change', (e: MessageEvent) => {
      const { slot, patch } = JSON.parse(e.data)
      set({ editingPatch: patch, activeSlotId: slot })
    })
    es.addEventListener('params_change', (e: MessageEvent) => {
      const patch = JSON.parse(e.data)
      set({ editingPatch: patch })
    })
    es.onerror = () => es.close()
    return () => es.close()
  },

  fetchConfig: async () => {
    try {
      const config = await api.config.get()
      set({ config })
    } catch (e) {
      set({ error: String(e) })
    }
  },

  updateConfig: async (partial) => {
    try {
      await api.config.update(partial)
      const { config } = get()
      set({ config: config ? { ...config, ...partial } : null })
    } catch (e) {
      set({ error: String(e) })
    }
  },

  fetchMidiPorts: async () => {
    try {
      const midiPorts = await api.midiPorts.list()
      set({ midiPorts })
    } catch (e) {
      set({ error: String(e) })
    }
  },
}))
