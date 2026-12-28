import { ApiError } from "../api";
import { execute } from "./runApi";
import type { Plan } from "./model";

export type Waiting = (waiting:boolean) => void;
export const waitMessage = "Local run limit reached. Keeping completed trials and retrying this trial in one minute.";

// The Chronos server refuses the request before starting any simulation.
// Only retry this specific refusal, once, after its one-minute rate window.
export async function runTrial(plan:Plan, signal:AbortSignal, waiting?:Waiting) {
  signal.throwIfAborted();
  try {
    return await execute(plan,signal);
  } catch (error) {
    if (!(error instanceof ApiError && error.status === 429 && error.code === "CHRONOS_RATE")) throw error;
  }
  signal.throwIfAborted();
  waiting?.(true);
  try {
    await new Promise<void>((resolve,reject) => {
      signal.throwIfAborted();
      const timer = window.setTimeout(() => {
        signal.removeEventListener("abort",abort);
        resolve();
      },60000);
      function abort() {
        window.clearTimeout(timer);
        reject(signal.reason);
      }
      signal.addEventListener("abort",abort,{ once:true });
    });
  } finally {
    waiting?.(false);
  }
  signal.throwIfAborted();
  return execute(plan,signal);
}
