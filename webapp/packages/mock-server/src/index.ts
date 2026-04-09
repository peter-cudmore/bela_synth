import { serve } from '@hono/node-server'
import { Hono } from 'hono'
import { cors } from 'hono/cors'
import { logger } from 'hono/logger'
import patches from './routes/patches.js'
import parameters from './routes/parameters.js'

const app = new Hono()

app.use('*', logger())
app.use('*', cors({ origin: '*' }))

app.route('/patches', patches)
app.route('/parameters', parameters)

app.get('/health', (c) => c.json({ ok: true, server: 'bela-mock' }))

const PORT = 3001
serve({ fetch: app.fetch, port: PORT }, () => {
  console.log(`Mock server running at http://localhost:${PORT}`)
})
