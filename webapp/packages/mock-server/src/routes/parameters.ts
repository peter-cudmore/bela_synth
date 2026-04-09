import { Hono } from 'hono'
import type { Patch } from '@bela/types'
import { getLiveParams, patchLiveParams } from '../store.js'

const parameters = new Hono()

parameters.get('/', (c) => {
  return c.json(getLiveParams())
})

parameters.patch('/', async (c) => {
  const body = await c.req.json<Partial<Patch>>()
  const updated = patchLiveParams(body)
  return c.json(updated)
})

export default parameters
