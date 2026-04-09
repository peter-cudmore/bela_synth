import type { Patch, PatchSlot } from '@bela/types'
import { DEFAULT_PATCH } from '@bela/types'

const BANK_SIZE = 128

// In-memory patch bank: 128 slots, starts with one init patch in slot 0
const bank: (Patch | null)[] = Array.from({ length: BANK_SIZE }, (_, i) =>
  i === 0 ? { ...DEFAULT_PATCH } : null
)

// Currently active patch slot index
let activeSlot = 0

// Live parameter state — mirrors the active patch, may diverge if tweaked live
let liveParams: Patch = { ...DEFAULT_PATCH }

export function listSlots(): PatchSlot[] {
  return bank.map((patch, id) => ({
    id,
    name: patch?.name ?? null,
    occupied: patch !== null,
  }))
}

export function getSlot(id: number): Patch | null {
  return bank[id] ?? null
}

export function saveSlot(id: number, patch: Patch): void {
  bank[id] = patch
}

export function clearSlot(id: number): void {
  bank[id] = null
}

export function loadSlot(id: number): Patch | null {
  const patch = bank[id]
  if (!patch) return null
  activeSlot = id
  liveParams = { ...patch }
  return patch
}

export function getActiveSlot(): number {
  return activeSlot
}

export function getLiveParams(): Patch {
  return liveParams
}

export function patchLiveParams(partial: Partial<Patch>): Patch {
  liveParams = { ...liveParams, ...partial }
  return liveParams
}
