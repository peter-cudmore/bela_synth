import type { Config, MidiPort, Patch, PatchSlot } from '@bela/types'

const BASE = '/api'

async function request<T>(path: string, init?: RequestInit): Promise<T> {
  const res = await fetch(`${BASE}${path}`, {
    headers: { 'Content-Type': 'application/json' },
    ...init,
  })
  if (!res.ok) {
    const err = await res.json().catch(() => ({ error: res.statusText }))
    throw new Error(err.error ?? res.statusText)
  }
  return res.json() as Promise<T>
}

export const api = {
  patches: {
    list: () => request<PatchSlot[]>('/patches'),
    get: (id: number) => request<Patch>(`/patches/${id}`),
    save: (id: number, patch: Patch) =>
      request<{ ok: boolean }>(`/patches/${id}`, { method: 'PUT', body: JSON.stringify(patch) }),
    clear: (id: number) =>
      request<{ ok: boolean }>(`/patches/${id}`, { method: 'DELETE' }),
    load: (id: number) =>
      request<Patch>(`/patches/${id}/load`, { method: 'POST' }),
  },
  currentSlot: {
    get: () => request<{ slot: number }>('/current-slot'),
  },
  parameters: {
    get: () => request<Patch>('/parameters'),
    patch: (params: Partial<Patch>) =>
      request<Patch>('/parameters', { method: 'PATCH', body: JSON.stringify(params) }),
  },
  config: {
    get: () => request<Config>('/config'),
    update: (c: Partial<Config>) =>
      request<{ ok: boolean }>('/config', { method: 'PUT', body: JSON.stringify(c) }),
  },
  midiPorts: {
    list: () => request<MidiPort[]>('/midi-ports'),
  },
}
