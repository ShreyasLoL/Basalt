import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { SandboxParticipantHistory } from "./SandboxParticipantHistory";

afterEach(() => { cleanup(); vi.unstubAllGlobals(); });
const instance = "a".repeat(32);
const common = { environment: "SANDBOX", access: "PRIVILEGED_RESEARCH", world_id: "test-world", instance_id: instance,
  participant_id: "1", instrument_id: "1", revision: "4", virtual_time_ns: "100", storage_uncertain: false };

it("continues past an empty scan and displays only the participant's executions", async () => {
  const fetcher = vi.fn(async (input: RequestInfo | URL, init?: RequestInit) => {
    expect(new Headers(init?.headers).get("X-Basalt-Instance")).toBe(instance);
    return Response.json(String(input).includes("before=100")
      ? { ...common, scanned: 20, next_before: null, executions: [{ trade_id: "99", order_id: "8", role: "BUYER", price_minor: "50", quantity: "2", virtual_time_ns: "10" }] }
      : { ...common, scanned: 50, next_before: "100", executions: [] });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxParticipantHistory worldId="test-world" instanceId={instance} participantId="1" instrumentId={1} symbol="ORE" currency="BSC" />);
  fireEvent.click(screen.getByRole("button", { name: "Load participant history" }));
  expect(await screen.findByText("No participant executions in this scan.")).toBeInTheDocument();
  fireEvent.click(screen.getByRole("button", { name: "Older participant history" }));
  expect(await screen.findByRole("region", { name: "Participant historical executions" })).toHaveTextContent("BUYER");
  expect(screen.getByText("99")).toBeInTheDocument();
  expect(screen.getByRole("button", { name: "Older participant history" })).toBeDisabled();
});

it("rejects a page attributed to another participant", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...common, participant_id: "2", scanned: 0, next_before: null, executions: [] })));
  render(<SandboxParticipantHistory worldId="test-world" instanceId={instance} participantId="1" instrumentId={1} symbol="ORE" currency="BSC" />);
  fireEvent.click(screen.getByRole("button", { name: "Load participant history" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("cannot be displayed safely");
});

it("labels directly indexed participant pages", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...common, index_mode: "PARTICIPANT", scanned: 1, next_before: null,
    executions: [{ trade_id: "1", order_id: "8", role: "BUYER", price_minor: "50", quantity: "2", virtual_time_ns: "10" }] })));
  render(<SandboxParticipantHistory worldId="test-world" instanceId={instance} participantId="1" instrumentId={1} symbol="ORE" currency="BSC" />);
  fireEvent.click(screen.getByRole("button", { name: "Load participant history" }));
  expect(await screen.findByText(/Found 1 participant executions/)).toBeInTheDocument();
});

it("preserves full-width participant and instrument identifiers", async () => {
  const participant = "18446744073709551615", instrument = "18446744073709551614";
  const fetcher = vi.fn(async (input: RequestInfo | URL) => {
    expect(String(input)).toContain(`/participants/${participant}/markets/${instrument}/executions`);
    return Response.json({ ...common, participant_id: participant, instrument_id: instrument, index_mode: "PARTICIPANT", scanned: 0, next_before: null, executions: [] });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxParticipantHistory worldId="test-world" instanceId={instance} participantId={participant} instrumentId={instrument} symbol="ORE" currency="BSC" />);
  fireEvent.click(screen.getByRole("button", { name: "Load participant history" }));
  expect(await screen.findByText("No participant executions on this page.")).toBeInTheDocument();
});
