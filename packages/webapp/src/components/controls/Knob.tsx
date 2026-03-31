import { useCallback, useRef } from 'react'

interface KnobProps {
  value: number
  min: number
  max: number
  label: string
  onChange: (value: number) => void
  scale?: 'linear' | 'log'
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

function toNorm(v: number, min: number, max: number, scale: 'linear' | 'log'): number {
  if (scale === 'log') return Math.log(v / min) / Math.log(max / min)
  return (v - min) / (max - min)
}

function fromNorm(n: number, min: number, max: number, scale: 'linear' | 'log'): number {
  if (scale === 'log') return min * Math.pow(max / min, n)
  return min + n * (max - min)
}

export default function Knob({ value, min, max, label, onChange, scale = 'linear', decimals = 2, unit = '' }: KnobProps) {
  const dragRef = useRef<{ startY: number; startNorm: number } | null>(null)

  const norm = Math.max(0, Math.min(1, toNorm(value, min, max, scale)))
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
    const newNorm = Math.max(0, Math.min(1, dragRef.current.startNorm + dy * SENSITIVITY))
    onChange(fromNorm(newNorm, min, max, scale))
  }, [min, max, scale, onChange])

  const onPointerUp = useCallback(() => { dragRef.current = null }, [])

  const display = scale === 'log' && value >= 1000
    ? `${(value / 1000).toFixed(1)}k`
    : value.toFixed(decimals)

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
        {/* Track */}
        <path d={arcPath(ANGLE_MIN, ANGLE_MAX)} fill="none" stroke="#374151" strokeWidth={3} strokeLinecap="round" />
        {/* Value arc — only render when there's a meaningful value */}
        {norm > 0.005 && (
          <path d={arcPath(ANGLE_MIN, angle)} fill="none" stroke="#e94560" strokeWidth={3} strokeLinecap="round" />
        )}
        {/* Knob body */}
        <circle cx={CX} cy={CY} r={KNOB_R} fill="#111827" />
        {/* Indicator */}
        <line x1={CX} y1={CY} x2={ix.toFixed(2)} y2={iy.toFixed(2)} stroke="#e94560" strokeWidth={2} strokeLinecap="round" />
      </svg>
      <span className="text-xs text-gray-300 tabular-nums leading-none">{display}{unit}</span>
      <span className="text-xs text-gray-600 leading-none">{label}</span>
    </div>
  )
}
