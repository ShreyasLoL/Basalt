import { useCallback, useEffect, useState } from "react";

export const SANDBOX_VIEWS = {
  "Economy Sandbox": "overview",
  "Sandbox Companies": "companies",
  "Sandbox Exchange": "exchange",
  "Sandbox Ownership": "ownership",
  "Sandbox Events": "events",
} as const;
const SANDBOX_NAV = Object.keys(SANDBOX_VIEWS) as (keyof typeof SANDBOX_VIEWS)[];

const NAV = [
  { group: "ECONOMY", environment: "Economy Sandbox", items: SANDBOX_NAV },
  { group: "MARKETS", environment: "Real Markets", items: ["Overview", "Market Watch", "Instrument Workstation", "Charts", "Order Book"] },
  { group: "PAPER TRADING", environment: "Real Markets", items: ["Paper Trading", "Orders", "Executions", "Portfolio & Risk"] },
  { group: "RESEARCH", environment: "Research Laboratory", items: ["Strategy Lab", "Backtesting", "Market Replay", "Analytics", "Benchmarks", "Economic Research", "Chronos"] },
  { group: "SYSTEM", environment: null, items: ["Data Sources", "System Monitor", "Settings"] },
] as const;

export type WorkspaceName = (typeof NAV)[number]["items"][number];
export type EnvironmentName = NonNullable<(typeof NAV)[number]["environment"]>;

export const START_PAGE = {
  "Economy Sandbox": "Economy Sandbox",
  "Real Markets": "Overview",
  "Research Laboratory": "Strategy Lab",
} as const satisfies Record<EnvironmentName, WorkspaceName>;

const SLUG = {
  "Economy Sandbox": "sandbox",
  "Real Markets": "markets",
  "Research Laboratory": "laboratory",
} as const satisfies Record<EnvironmentName, string>;

function workspaceSlug(name: WorkspaceName) {
  return name.toLowerCase().replaceAll(" & ", "-").replaceAll(" ", "-");
}

function groupOf(workspace: WorkspaceName) {
  return NAV.find(group => group.items.some(item => item === workspace))!;
}

export function isSandboxWorkspace(workspace: WorkspaceName) {
  return groupOf(workspace).environment === "Economy Sandbox";
}

export function isSystemWorkspace(workspace: WorkspaceName) {
  return groupOf(workspace).environment === null;
}

export function navigationFor(environment: EnvironmentName) {
  return NAV.filter(group => group.environment === null || group.environment === environment);
}

export function readRoute(url: URL) {
  const name = url.searchParams.get("workspace");
  const context = url.searchParams.get("environment");
  for (const group of NAV) {
    for (const workspace of group.items) {
      if (workspaceSlug(workspace) !== name) continue;
      const environment = group.environment ??
        (Object.keys(SLUG) as EnvironmentName[]).find(key => SLUG[key] === context) ?? "Research Laboratory";
      return { workspace, environment };
    }
  }
  return { workspace: "Economy Sandbox", environment: "Economy Sandbox" } as const;
}

export function workspaceUrl(current: URL, next: WorkspaceName) {
  const url = new URL(current);
  url.searchParams.set("workspace", workspaceSlug(next));
  if (isSystemWorkspace(next)) url.searchParams.set("environment", SLUG[readRoute(current).environment]);
  else url.searchParams.delete("environment");
  if (url.hash === "#main-content") url.hash = "";
  return url;
}

function currentRoute() {
  return readRoute(new URL(window.location.href));
}

export function useWorkspaceNavigation() {
  const [route, setRoute] = useState(currentRoute);
  const setWorkspace = useCallback((next: WorkspaceName) => {
    const current = new URL(window.location.href);
    if (next === readRoute(current).workspace) return;
    const url = workspaceUrl(current, next);
    window.history.pushState(null, "", url);
    setRoute(readRoute(url));
  }, []);
  useEffect(() => {
    const restore = () => setRoute(currentRoute());
    window.addEventListener("popstate", restore);
    return () => window.removeEventListener("popstate", restore);
  }, []);
  return { ...route, setWorkspace, groups: navigationFor(route.environment) };
}
