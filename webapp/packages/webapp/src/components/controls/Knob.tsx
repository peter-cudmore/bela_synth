import { MAX_LEVEL_DB, MIN_LEVEL_DB } from '@bela/types'
import { useCallback, useRef } from 'react'

type KnobScale = 'linear' | 'log' | 'zero-log' | 'gain'

interface KnobProps {
  value: number
  min: number
  max: number
  label: string
  onChange: (value: number) => void
  scale?: KnobScale
  curveMin?: number
  decimals?: number
  unit?: string
}

const SIZE = 48
const CX = SIZE / 2
const CY = SIZE / 2
const TRACK_R = 18
const KNOB_R = 13
const ANGLE_MIN = -135
const ANGLE_MAX = 135
const SENSITIVITY = 0.004

function arcPath(startDeg: number, endDeg: number): string {
  const toRad = (deg: number) => (deg - 90) * Math.PI / 180
  const x1 = CX + TRACK_R * Math.cos(toRad(startDeg))
  const y1 = CY + TRACK_R * Math.sin(toRad(startDeg))
  const x2 = CX + TRACK_R * Math.cos(toRad(endDeg))
  const y2 = CY + TRACK_R * Math.sin(toRad(endDeg))
  const sweep = ((endDeg - startDeg) + 360) % 360
  const large = sweep > 180 ? 1 : 0
  return `M ${x1.toFixed(2)} ${y1.toFixed(2)} A ${TRACK_R} ${TRACK_R} 0 ${large} 1 ${x2.toFixed(2)} ${y2.toFixed(2)}`
}

function clamp01(n: number): number {
  return Math.max(0, Math.min(1, n))
}

function dbToFactor(db: number): number {
  return Math.pow(10, db / 20)
}

function factorToDb(factor: number): number {
  return 20 * Math.log10(factor)
}

function logFloor(min: number, curveMin?: number): number {
  return curveMin ?? Math.max(min, Number.MIN_VALUE)
}

function toNorm(v: number, min: number, max: number, scale: KnobScale, curveMin?: number): number {
  switch (scale) {
    case 'log':
      return Math.log(v / min) / Math.log(max / min)
    case 'zero-log': {
      if (v <= min) return 0
      const floor = logFloor(min, curveMin)
      return Math.log(v / floor) / Math.log(max / floor)
    }
    case 'gain':
      if (v <= 0) return 0
      return (factorToDb(v) - MIN_LEVEL_DB) / (MAX_LEVEL_DB - MIN_LEVEL_DB)
    case 'linear':
    default:
      return (v - min) / (max - min)
  }
}

function fromNorm(n: number, min: number, max: number, scale: KnobScale, curveMin?: number): number {
  switch (scale) {
    case 'log':
      return min * Math.pow(max / min, n)
    case 'zero-log': {
      if (n <= 0) return min
      const floor = logFloor(min, curveMin)
      return floor * Math.pow(max / floor, n)
    }
    case 'gain':
      if (n <= 0) return 0
      return dbToFactor(MIN_LEVEL_DB + n * (MAX_LEVEL_DB - MIN_LEVEL_DB))
    case 'linear':
    default:
      return min + n * (max - min)
  }
}

function formatDisplay(value: number, scale: KnobScale, decimals: number, unit: string): string {
  if (scale === 'gain') {
    if (value <= 0) return 'Mute'
    const db = factorToDb(value)
    return `${db >= 0 ? '+' : ''}${db.toFixed(1)}dB`
  }

  const trimmedUnit = unit.trim()
  if (trimmedUnit === 'Hz' && value >= 1000) {
    return `${(value / 1000).toFixed(1)}k`
  }

  return value.toFixed(decimals)
}

export default function Knob({
  value,
  min,
  max,
  label,
  onChange,
  scale = 'linear',
  curveMin,
  decimals = 2,
  unit = '',
}: KnobProps) {
  const dragRef = useRef<{ startY: number; startNorm: number } | null>(null)

  const norm = clamp01(toNorm(value, min, max, scale, curveMin))
  const angle = ANGLE_MIN + norm * (ANGLE_MAX - ANGLE_MIN)

  const indicatorRad = (angle - 90) * Math.PI / 180
  const ix = CX + KNOB_R * Math.cos(indicatorRad)
  const iy = CY + KNOB_R * Math.sin(indicatorRad)

  const onPointerDown = useCallback((e: React.PointerEvent<SVGSVGElement>) => {
    e.currentTarget.setPointerCapture(e.pointerId)
    dragRef.current = { startY: e.clientY, startNorm: norm }
  }, [norm])

  const onPointerMove = useCallback((e: React.PointerEvent<SVGSVGElement>) => {
    if (!dragRef.current) return
    const dy = dragRef.current.startY - e.clientY
    const newNorm = clamp01(dragRef.current.startNorm + dy * SENSITIVITY)
    onChange(fromNorm(newNorm, min, max, scale, curveMin))
  }, [curveMin, max, min, onChange, scale])

  const onPointerUp = useCallback(() => { dragRef.current = null }, [])

  const display = formatDisplay(value, scale, decimals, unit)

  return (
    <div className="flex flex-col items-center gap-0.5 select-none">
      <svg
        width={SIZE} height={SIZE}
        viewBox={`0 0 ${SIZE} ${SIZE}`}
        className="cursor-ns-resize"
        onPointerDown={onPointerDown}
        onPointerMove={onPointerMove}
        onPointerUp={onPointerUp}
      >
        <path d={arcPath(ANGLE_MIN, ANGLE_MAX)} fill="none" stroke="#374151" strokeWidth={3} strokeLinecap="round" />
        {norm > 0.005 && (
          <path d={arcPath(ANGLE_MIN, angle)} fill="none" stroke="#e94560" strokeWidth={3} strokeLinecap="round" />
        )}
        <circle cx={CX} cy={CY} r={KNOB_R} fill="#111827" />
        <line x1={CX} y1={CY} x2={ix.toFixed(2)} y2={iy.toFixed(2)} stroke="#e94560" strokeWidth={2} strokeLinecap="round" />
      </svg>
      <span className="text-xs text-gray-300 tabular-nums leading-none">{display}{scale === 'gain' ? '' : unit}</span>
      <span className="text-xs text-gray-600 leading-none">{label}</span>
    </div>
  )
}
