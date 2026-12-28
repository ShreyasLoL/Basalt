import { runLimits } from "./limits";
import { execute } from "./runApi";
import { pairedConfig, type Study } from "./study";
import type { Session } from "./useSession";

export async function replayPair(study: Study, seed: number, signal: AbortSignal) {
  const row = study.rows.find(r => r.seed === seed);
  if (!row) throw new Error("Seed outside this study.");
  const until = study.until_ns;
  async function verify(side: "baseline" | "current"): Promise<Session> {
    signal.throwIfAborted();
    const config = pairedConfig(study[side], seed, study.mode);
    const result = await execute({ schema:1, config, until_ns:until, trace_limit: runLimits.pageRows }, signal);
    signal.throwIfAborted();
    if (result.status !== "horizon" || result.checkpoint.sha256 !== row![side].digest)
      throw new Error("The " + side + " did not reproduce for seed " + seed + ". The original comparison is unchanged.");
    return { result, until, offset:0 };
  }
  const baseline = await verify("baseline");
  const current = await verify("current");
  return { baseline, current, seed };
}

export type VerifiedPair = Awaited<ReturnType<typeof replayPair>>;
