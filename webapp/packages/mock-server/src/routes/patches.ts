import { Hono } from 'hono'
import type { Patch } from '@bela/types'
import { clearSlot, getSlot, listSlots, loadSlot, saveSlot } from '../store.js'

const patches = new Hono()

patches.get('/', (c) => {
  return c.json(listSlots())
})

patches.get('/:id', (c) => {
  const id = Number(c.req.param('id'))
  if (isNaN(id) || id < 0 || id > 127) return c.json({ error: 'Invalid slot id' }, 400)

  const patch = getSlot(id)
  if (!patch) return c.json({ error: 'Slot empty' }, 404)
  return c.json(patch)
})

patches.put('/:id', async (c) => {
  const id = Number(c.req.param('id'))
  if (isNaN(id) || id < 0 || id > 127) return c.json({ error: 'Invalid slot id' }, 400)

  const body = await c.req.json<Patch>()
  saveSlot(id, body)
  return c.json({ ok: true })
})

patches.delete('/:id', (c) => {
  const id = Number(c.req.param('id'))
  if (isNaN(id) || id < 0 || id > 127) return c.json({ error: 'Invalid slot id' }, 400)

  clearSlot(id)
  return c.json({ ok: true })
})

patches.post('/:id/load', (c) => {
  const id = Number(c.req.param('id'))
  if (isNaN(id) || id < 0 || id > 127) return c.json({ error: 'Invalid slot id' }, 400)

  const patch = loadSlot(id)
  if (!patch) return c.json({ error: 'Slot empty' }, 404)
  return c.json(patch)
})

export default patches
