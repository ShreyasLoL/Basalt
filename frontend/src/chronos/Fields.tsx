interface NumberFieldProps {
  label: string; value: number; onChange: (n: number) => void; min?: number; max?: number;
}

export function NumberField({ label, value, min = 0, max = Number.MAX_SAFE_INTEGER, onChange }: NumberFieldProps) {
  // valueAsNumber can round a fraction to a valid seed, order ID or price.
  // Check the original decimal text before converting it to a JS number.
  function update(text: string) {
    const number = /^\d+$/.test(text) ? Number(text) : NaN;
    onChange(Number.isSafeInteger(number) ? number : NaN);
  }
  return <label>{label}<input type="number" inputMode="numeric" min={min} max={max} step={1}
    value={Number.isFinite(value) ? value : ""} onChange={e => update(e.currentTarget.value)} /></label>;
}

interface TimeFieldProps { label: string; value: string; onChange: (value: string) => void }

export function TimeField({ label, value, onChange }: TimeFieldProps) {
  return <label>{label}<input inputMode="numeric" value={value} maxLength={19} onChange={e => onChange(e.target.value)} /></label>;
}
