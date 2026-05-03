import { MAX_COMPRESSOR_PRE_GAIN_DB, MAX_COMPRESSOR_TIME_S, MAX_LEVEL_GAIN, MIN_COMPRESSOR_TIME_S, type Patch } from '@bela/types'
import Panel from '../controls/Panel.tsx'
import Knob from '../controls/Knob.tsx'
import Toggle from '../controls/Toggle.tsx'
import { usePatchStore } from '../../store/patchStore.ts'

function EffectBlock({ title, enabled, onToggle, children }: {
  title: string
  enabled: boolean
  onToggle: (v: boolean) => void
  children: React.ReactNode
}) {
  return (
    <div className={`flex-1 flex flex-col gap-2 px-3 py-2 rounded border transition-colors ${enabled ? 'border-gray-600' : 'border-gray-800'}`}>
      <div className="flex items-center justify-between">
        <span className="text-xs font-semibold text-gray-400 uppercase tracking-wider">{title}</span>
        <Toggle value={enabled} label="" onChange={onToggle} />
      </div>
      <div className={`grid grid-cols-2 gap-2 justify-items-center transition-opacity ${enabled ? 'opacity-100' : 'opacity-30 pointer-events-none'}`}>
        {children}
      </div>
    </div>
  )
}

export default function EffectsChain() {
  const { editingPatch, updateParam } = usePatchStore()
  if (!editingPatch) return null

  const { effects } = editingPatch
  const fx = (partial: Partial<Patch['effects']>) =>
    updateParam((p) => ({ ...p, effects: { ...p.effects, ...partial } }))

  return (
    <Panel title="Effects Chain" className="w-fit">
      <div className="flex flex-col gap-3">

        <EffectBlock title="Distortion" enabled={effects.distortion.enabled}
          onToggle={(v) => fx({ distortion: { ...effects.distortion, enabled: v } })}>
          <Knob value={effects.distortion.drive} min={0} max={1} label="Drive" onChange={(v) => fx({ distortion: { ...effects.distortion, drive: v } })} decimals={2} />
          <Knob value={effects.distortion.level} min={0} max={MAX_LEVEL_GAIN} label="Level" onChange={(v) => fx({ distortion: { ...effects.distortion, level: v } })} scale="gain" />
        </EffectBlock>

        <EffectBlock title="Chorus" enabled={effects.chorus.enabled}
          onToggle={(v) => fx({ chorus: { ...effects.chorus, enabled: v } })}>
          <Knob value={effects.chorus.rate}  min={0.1} max={5} label="Rate"  onChange={(v) => fx({ chorus: { ...effects.chorus, rate:  v } })} scale="log" decimals={2} unit="Hz" />
          <Knob value={effects.chorus.depth} min={0}   max={1} label="Depth" onChange={(v) => fx({ chorus: { ...effects.chorus, depth: v } })} decimals={2} />
          <Knob value={effects.chorus.mix}   min={0}   max={1} label="Mix"   onChange={(v) => fx({ chorus: { ...effects.chorus, mix:   v } })} decimals={2} />
        </EffectBlock>

        <EffectBlock title="Phaser" enabled={effects.phaser.enabled}
          onToggle={(v) => fx({ phaser: { ...effects.phaser, enabled: v } })}>
          <Knob value={effects.phaser.rate}     min={0.1} max={5} label="Rate"  onChange={(v) => fx({ phaser: { ...effects.phaser, rate:     v } })} scale="log" decimals={2} unit="Hz" />
          <Knob value={effects.phaser.depth}    min={0}   max={1} label="Depth" onChange={(v) => fx({ phaser: { ...effects.phaser, depth:    v } })} decimals={2} />
          <Knob value={effects.phaser.feedback} min={0}   max={1} label="Fdbk"  onChange={(v) => fx({ phaser: { ...effects.phaser, feedback: v } })} decimals={2} />
          <Knob value={effects.phaser.mix}      min={0}   max={1} label="Mix"   onChange={(v) => fx({ phaser: { ...effects.phaser, mix:      v } })} decimals={2} />
        </EffectBlock>

        <EffectBlock title="Comp / Lim" enabled={effects.compressor.enabled}
          onToggle={(v) => fx({ compressor: { ...effects.compressor, enabled: v } })}>
          <Knob value={effects.compressor.threshold} min={-60} max={0} label="Thr" onChange={(v) => fx({ compressor: { ...effects.compressor, threshold: v } })} decimals={1} unit="dB" />
          <Knob value={effects.compressor.ratio} min={1} max={20} label="Ratio" onChange={(v) => fx({ compressor: { ...effects.compressor, ratio: v } })} decimals={1} />
          <Knob value={effects.compressor.attack} min={MIN_COMPRESSOR_TIME_S} max={MAX_COMPRESSOR_TIME_S} label="Atk" onChange={(v) => fx({ compressor: { ...effects.compressor, attack: v } })} scale="log" decimals={3} unit="s" />
          <Knob value={effects.compressor.release} min={MIN_COMPRESSOR_TIME_S} max={MAX_COMPRESSOR_TIME_S} label="Rel" onChange={(v) => fx({ compressor: { ...effects.compressor, release: v } })} scale="log" decimals={2} unit="s" />
          <Knob value={effects.compressor.preGainDb} min={0} max={MAX_COMPRESSOR_PRE_GAIN_DB} label="Pre" onChange={(v) => fx({ compressor: { ...effects.compressor, preGainDb: v } })} decimals={1} unit="dB" />
        </EffectBlock>

        <EffectBlock title="Delay" enabled={effects.delay.enabled}
          onToggle={(v) => fx({ delay: { ...effects.delay, enabled: v } })}>
          <Knob value={effects.delay.time}     min={0.001} max={2}   label="Time" onChange={(v) => fx({ delay: { ...effects.delay, time:     v } })} decimals={3} unit="s" scale="log" />
          <Knob value={effects.delay.feedback} min={0}     max={0.95} label="Fdbk" onChange={(v) => fx({ delay: { ...effects.delay, feedback: v } })} decimals={2} />
          <Knob value={effects.delay.mix}      min={0}     max={1}    label="Mix"  onChange={(v) => fx({ delay: { ...effects.delay, mix:      v } })} decimals={2} />
        </EffectBlock>

      </div>
    </Panel>
  )
}
