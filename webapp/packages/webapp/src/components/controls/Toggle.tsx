interface ToggleProps {
  value: boolean
  label: string
  onChange: (value: boolean) => void
}

export default function Toggle({ value, label, onChange }: ToggleProps) {
  return (
    <button
      onClick={() => onChange(!value)}
      className={`flex flex-col items-center gap-1 select-none group`}
    >
      <div className={`w-8 h-4 rounded-full transition-colors relative ${value ? 'bg-accent' : 'bg-gray-700'}`}>
        <div className={`absolute top-0.5 w-3 h-3 rounded-full transition-transform bg-white ${value ? 'translate-x-4' : 'translate-x-0.5'}`} />
      </div>
      <span className="text-xs text-gray-600">{label}</span>
    </button>
  )
}
