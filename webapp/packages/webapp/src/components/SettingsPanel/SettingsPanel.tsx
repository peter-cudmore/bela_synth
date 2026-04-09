import { useEffect, useRef } from 'react'
import { usePatchStore } from '../../store/patchStore.ts'

interface Props {
  onClose: () => void
}

export default function SettingsPanel({ onClose }: Props) {
  const config       = usePatchStore((s) => s.config)
  const midiPorts    = usePatchStore((s) => s.midiPorts)
  const fetchConfig  = usePatchStore((s) => s.fetchConfig)
  const updateConfig = usePatchStore((s) => s.updateConfig)
  const fetchMidiPorts = usePatchStore((s) => s.fetchMidiPorts)

  useEffect(() => {
    fetchConfig()
    fetchMidiPorts()
  }, [fetchConfig, fetchMidiPorts])

  const patchesDirRef = useRef<HTMLInputElement>(null)

  if (!config) {
    return (
      <div className="absolute inset-0 z-50 flex items-start justify-end p-4 pointer-events-none">
        <div className="bg-gray-900 border border-gray-700 rounded-lg p-6 w-80 pointer-events-auto shadow-xl">
          <p className="text-gray-400 text-sm">Loading…</p>
        </div>
      </div>
    )
  }

  return (
    <div
      className="absolute inset-0 z-50 flex items-start justify-end p-4"
      onClick={onClose}
    >
      <div
        className="bg-gray-900 border border-gray-700 rounded-lg p-6 w-80 shadow-xl"
        onClick={(e) => e.stopPropagation()}
      >
        <div className="flex items-center justify-between mb-5">
          <h2 className="text-white font-semibold tracking-wide">Settings</h2>
          <button
            className="text-gray-500 hover:text-white transition-colors"
            onClick={onClose}
          >
            ✕
          </button>
        </div>

        {/* MIDI Port */}
        <div className="mb-5">
          <label className="block text-gray-400 text-xs uppercase tracking-wider mb-2">
            MIDI Port
          </label>
          {midiPorts.length > 0 ? (
            <select
              className="w-full bg-gray-800 border border-gray-600 text-white text-sm rounded px-3 py-2 focus:outline-none focus:border-accent"
              value={config.midi_port}
              onChange={(e) => updateConfig({ midi_port: e.target.value })}
            >
              {midiPorts.map((p) => (
                <option key={p.id} value={p.id}>
                  {p.name}
                </option>
              ))}
            </select>
          ) : (
            <input
              type="text"
              className="w-full bg-gray-800 border border-gray-600 text-white text-sm rounded px-3 py-2 focus:outline-none focus:border-accent"
              value={config.midi_port}
              onChange={(e) => updateConfig({ midi_port: e.target.value })}
            />
          )}
          <p className="text-gray-600 text-xs mt-1">e.g. hw:1,0,0</p>
        </div>

        {/* Patches Directory */}
        <div>
          <label className="block text-gray-400 text-xs uppercase tracking-wider mb-2">
            Patches Folder
          </label>
          <div className="flex gap-2">
            <input
              ref={patchesDirRef}
              type="text"
              className="flex-1 bg-gray-800 border border-gray-600 text-white text-sm rounded px-3 py-2 focus:outline-none focus:border-accent"
              defaultValue={config.patches_dir}
            />
            <button
              className="bg-gray-700 hover:bg-gray-600 text-white text-sm px-3 py-2 rounded transition-colors"
              onClick={() => {
                if (patchesDirRef.current)
                  updateConfig({ patches_dir: patchesDirRef.current.value })
              }}
            >
              Save
            </button>
          </div>
        </div>
      </div>
    </div>
  )
}
