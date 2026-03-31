interface PanelProps {
  title: string
  children: React.ReactNode
  className?: string
}

export default function Panel({ title, children, className = '' }: PanelProps) {
  return (
    <div className={`bg-surface-raised border border-gray-700 rounded-lg overflow-hidden ${className}`}>
      <div className="px-3 py-1.5 border-b border-gray-700 text-xs font-semibold text-gray-500 uppercase tracking-widest">
        {title}
      </div>
      <div className="p-3">{children}</div>
    </div>
  )
}
