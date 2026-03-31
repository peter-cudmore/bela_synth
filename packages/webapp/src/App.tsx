import PatchBrowser from './components/PatchBrowser/PatchBrowser.tsx'
import PatchEditor from './components/PatchEditor/PatchEditor.tsx'

export default function App() {
  return (
    <div className="flex h-screen overflow-hidden">
      {/* Sidebar — patch browser */}
      <aside className="w-64 shrink-0 flex flex-col border-r border-gray-700">
        <header className="px-4 py-3 border-b border-gray-700">
          <span className="text-accent font-semibold tracking-wide">BELA</span>
          <span className="text-gray-400 text-sm ml-2">Patch Editor</span>
        </header>
        <div className="flex-1 overflow-hidden">
          <PatchBrowser />
        </div>
      </aside>

      {/* Main — patch editor */}
      <main className="flex-1 overflow-y-auto">
        <PatchEditor />
      </main>
    </div>
  )
}
