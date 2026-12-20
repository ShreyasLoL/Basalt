export interface NumberFieldProps {
  label: string; value: number; onChange: (n: number) => void; min?: number; max?: number;
}

export function NumberField({ label, value, min = 0, max = Number.MAX_SAFE_INTEGER, onChange }: NumberFieldProps) {
  return <label>{label}<input type="number" min={min} max={max} step={1}
    value={Number.isFinite(value) ? value : ""} onChange={e => onChange(e.target.valueAsNumber)} /></label>;
}

export interface TimeFieldProps { label: string; value: string; onChange: (value: string) => void }

export function TimeField({ label, value, onChange }: TimeFieldProps) {
  return <label>{label}<input inputMode="numeric" value={value} maxLength={19} onChange={e => onChange(e.target.value)} /></label>;
}
