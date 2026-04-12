import { useEffect, useState } from 'react'
import PatchBrowser from './components/PatchBrowser/PatchBrowser.tsx'
import PatchEditor from './components/PatchEditor/PatchEditor.tsx'
import SettingsPanel from './components/SettingsPanel/SettingsPanel.tsx'
import { usePatchStore } from './store/patchStore.ts'

export default function App() {
  const subscribeToEvents = usePatchStore((s) => s.subscribeToEvents)
  const fetchCurrentParams = usePatchStore((s) => s.fetchCurrentParams)

  useEffect(() => {
    fetchCurrentParams()
    return subscribeToEvents()
  }, [fetchCurrentParams, subscribeToEvents])

  const [showSettings, setShowSettings] = useState(false)

  return (
    <div className="relative flex h-screen overflow-hidden">
      {/* Sidebar — patch browser */}
      <aside className="w-64 shrink-0 flex flex-col border-r border-gray-700">
        <header className="px-4 py-3 border-b border-gray-700 flex items-center justify-between">
          <div>
            <span className="text-accent font-semibold tracking-wide">BELA</span>
            <span className="text-gray-400 text-sm ml-2">Patch Editor</span>
          </div>
          <button
            className="text-gray-500 hover:text-white transition-colors p-1"
            onClick={() => setShowSettings((v) => !v)}
            title="Settings"
          >
            ⚙
          </button>
        </header>
        <div className="flex-1 overflow-hidden">
          <PatchBrowser />
        </div>
      </aside>

      {/* Main — patch editor */}
      <main className="flex-1 overflow-y-auto">
        <PatchEditor />
      </main>

      {/* Settings overlay */}
      {showSettings && <SettingsPanel onClose={() => setShowSettings(false)} />}
    </div>
  )
}
