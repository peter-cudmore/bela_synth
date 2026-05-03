import { MIN_ENV_TIME_S, type EnvParams } from '@bela/types'
import Knob from './Knob.tsx'

interface EnvelopeEditorProps {
  value: EnvParams
  onChange: (value: EnvParams) => void
  horizontal?: boolean
}

// SVG preview dimensions
const W = 150
const H = 45
const PAD = 4

function envelopePath(env: EnvParams): string {
  const maxT = 3  // seconds, for display scaling
  const aw = Math.min(env.attack  / maxT, 0.35) * (W - PAD * 2)
  const dw = Math.min(env.decay   / maxT, 0.25) * (W - PAD * 2)
  const sw = 0.2  * (W - PAD * 2)  // fixed sustain segment
  const rw = Math.min(env.release / maxT, 0.2)  * (W - PAD * 2)

  const bot = H - PAD
  const top = PAD
  const sustY = top + (1 - env.sustain) * (bot - top)

  const x0 = PAD
  const x1 = x0 + aw
  const x2 = x1 + dw
  const x3 = x2 + sw
  const x4 = x3 + rw

  return `M ${x0} ${bot} L ${x1.toFixed(1)} ${top} L ${x2.toFixed(1)} ${sustY.toFixed(1)} L ${x3.toFixed(1)} ${sustY.toFixed(1)} L ${x4.toFixed(1)} ${bot}`
}

export default function EnvelopeEditor({ value, onChange, horizontal = false }: EnvelopeEditorProps) {
  const graphic = (
    <svg width={W} height={H} viewBox={`0 0 ${W} ${H}`} className="self-center rounded shrink-0" style={{ background: '#0d0d0f' }}>
      <path d={envelopePath(value)} fill="none" stroke="#e94560" strokeWidth={1.5} strokeLinejoin="round" strokeLinecap="round" />
    </svg>
  )
  const knobs = (
    <div className="flex gap-3 justify-center">
      <Knob value={value.attack}  min={MIN_ENV_TIME_S} max={5}  label="A" onChange={(v) => onChange({ ...value, attack:  v })} scale="log" decimals={3} unit="s" />
      <Knob value={value.decay}   min={MIN_ENV_TIME_S} max={5}  label="D" onChange={(v) => onChange({ ...value, decay:   v })} scale="log" decimals={3} unit="s" />
      <Knob value={value.sustain} min={0}              max={1}  label="S" onChange={(v) => onChange({ ...value, sustain: v })} decimals={2} />
      <Knob value={value.release} min={MIN_ENV_TIME_S} max={10} label="R" onChange={(v) => onChange({ ...value, release: v })} scale="log" decimals={3} unit="s" />
    </div>
  )

  if (horizontal) {
    return (
      <div className="flex items-center gap-4">
        {graphic}
        {knobs}
      </div>
    )
  }

  return (
    <div className="flex flex-col gap-2">
      {graphic}
      {knobs}
    </div>
  )
}
