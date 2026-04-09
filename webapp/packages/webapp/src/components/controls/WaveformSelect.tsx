import type { WaveForm } from '@bela/types'

interface WaveformSelectProps {
  value: WaveForm
  onChange: (value: WaveForm) => void
}

const WAVEFORMS: { value: WaveForm; label: string }[] = [
  { value: 'saw',    label: 'SAW' },
  { value: 'square', label: 'SQR' },
  { value: 'sine',   label: 'SIN' },
]

export default function WaveformSelect({ value, onChange }: WaveformSelectProps) {
  return (
    <div className="flex flex-col gap-0.5">
      {WAVEFORMS.map((w) => (
        <button
          key={w.value}
          onClick={() => onChange(w.value)}
          className={`px-1.5 py-0.5 text-xs rounded transition-colors ${
            value === w.value
              ? 'bg-accent text-white'
              : 'bg-gray-800 text-gray-500 hover:text-gray-300'
          }`}
        >
          {w.label}
        </button>
      ))}
    </div>
  )
}
