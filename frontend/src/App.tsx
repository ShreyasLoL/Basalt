import { isSandboxWorkspace, isSystemWorkspace, SANDBOX_VIEWS, START_PAGE, useWorkspaceNavigation, type WorkspaceName, type EnvironmentName } from "./navigation";
import { PageHeader } from "./WorkspaceUI";
import { lazy, Suspense, useCallback, useEffect, useRef, useState } from "react";
import { Benchmarks } from "./Benchmarks";
import { Sandbox } from "./Sandbox";
import { SandboxControlBar } from "./SandboxControlBar";
import { SandboxWorldProvider, SandboxWorldSelector, useSandboxSelection } from "./SandboxWorldSelection";
import { connectWebSocket } from "./api";
import { useWorkstation } from "./store";
import { sourceLabel, StatusDot, QualityBadge } from "./GatewayStatus";
import { DataSources, SystemMonitor, Settings } from "./SystemWorkspaces";
import { StrategyLab, type QueuedRun, Backtesting, Analytics } from "./GatewayResearch";
import { Replay } from "./MarketReplay";
import { PaperTrading, TradingRecords, PortfolioRisk } from "./PaperAccounts";
import { Overview, MarketWatchWorkspace, InstrumentWorkstation, OrdersScreen } from "./MarketWorkspaces";

const ChronosLab = lazy(() => import("./chronos/ChronosLab")
  .catch(() => ({ default: () => <p role="alert">Chronos files unavailable. Reconnect to the local server and reload.</p> })));

const AxiomLab = lazy(() => import("./AxiomLab").then(module => ({ default: module.AxiomLab }))
  .catch(() => ({ default: () => <p role="alert">Research files unavailable. Reconnect to the local server and reload.</p> })));

const iconPaths: Partial<Record<WorkspaceName, string>> = {
  "Economy Sandbox": "M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z",
  "Sandbox Companies": "M3 21h18M5 21V4h9v17m0-13h5v13M9 8h1m-1 4h1m-1 4h1",
  "Sandbox Exchange": "M3 7h18l-4-4M21 17H3l4 4",
  "Sandbox Ownership": "M12 3v9h9a9 9 0 1 1-9-9Zm4 0v5h5a8 8 0 0 0-5-5Z",
  "Sandbox Events": "M3 5h18v16H3zM7 3v4m10-4v4M3 10h18M7 15h3",
  "Data Sources": "M4 6a8 3 0 1 0 16 0a8 3 0 1 0-16 0M4 6v12a8 3 0 0 0 16 0V6M4 12a8 3 0 0 0 16 0",
  "System Monitor": "M2 12h5l3-8 4 16 3-8h5",
  "Settings": "M3 7h4m4 0h10M3 17h10m4 0h4M7 5h4v4H7zm6 10h4v4h-4z",
};

function workspaceLabel(name: WorkspaceName) {
  return name === "Economy Sandbox" ? "Overview" : name.replace(/^Sandbox /, "");
}

function WorkspaceIcon({ name }: { name: WorkspaceName }) {
  const path = iconPaths[name];
  return path ? <svg aria-hidden="true" width="16" height="16" viewBox="0 0 24 24" fill="none"
    stroke="currentColor" strokeWidth="1.7" strokeLinecap="round" strokeLinejoin="round"><path d={path} /></svg>
    : <span className="nav-indicator" />;
}

export default function App() {
  return <SandboxWorldProvider><AppContent /></SandboxWorldProvider>;
}

function AppContent() {
  const { target: selectedSandbox } = useSandboxSelection();
  const sandboxKey = selectedSandbox ? `${selectedSandbox.instanceId}:${selectedSandbox.routeId}` : "default";
  const mode = useWorkstation((state) => state.mode);
  const connected = useWorkstation((state) => state.connected);
  const error = useWorkstation((state) => state.error);
  const health = useWorkstation((state) => state.health);
  const lastUpdated = useWorkstation((state) => state.lastUpdated);
  const primarySource = useWorkstation(state => state.marketWatch.find(row => row.instrumentId === state.selectedInstrumentId)?.source ?? null);
  const quality = useWorkstation(state => state.marketWatch.find(row => row.instrumentId === state.selectedInstrumentId)?.quality ?? "DISCONNECTED");
  const refresh = useWorkstation((state) => state.refresh);
  const setSelected = useWorkstation((state) => state.setSelectedInstrument);
  const applyFrames = useWorkstation((state) => state.applyStreamFrames);
  const setStreamConnected = useWorkstation((state) => state.setStreamConnected);
  const [runs, setRuns] = useState<QueuedRun[]>([]);
  const [inspectedRun, setInspectedRun] = useState("");
  const rememberRun = useCallback((run: QueuedRun) => {
    setRuns(current => [run, ...current.filter(item => item.id !== run.id)].slice(0, 50));
  }, []);
  const { workspace, environment, setWorkspace, groups } = useWorkspaceNavigation();
  const [toast, setToast] = useState<{ message: string; error: boolean } | null>(null);
  const [filter, setFilter] = useState("");
  const content = useRef<HTMLDivElement>(null);
  const previousWorkspace = useRef(workspace);
  useEffect(() => {
    document.title = workspace + " · BASALT";
    if (previousWorkspace.current !== workspace) {
      if (document.scrollingElement) document.scrollingElement.scrollTop = 0;
      content.current?.focus({ preventScroll: true });
      previousWorkspace.current = workspace;
    }
  }, [workspace]);

  const pollActive = environment !== "Economy Sandbox" || isSystemWorkspace(workspace);
  useEffect(() => {
    if (!pollActive) return;
    void refresh();
    const interval = window.setInterval(() => void refresh(), 1_000);
    return () => window.clearInterval(interval);
  }, [refresh, pollActive]);

  useEffect(() => {
    if (environment === "Economy Sandbox" || mode !== "v1" || health?.websocketAvailable === false) {
      setStreamConnected(false);
      return;
    }
    return connectWebSocket(
      applyFrames,
      setStreamConnected,
      () => useWorkstation.getState().lastEventSeq,
      () => {
        useWorkstation.getState().markReplayGap();
        void refresh({ reconcile: true });
      },
    );
  }, [mode, health?.websocketAvailable, applyFrames, setStreamConnected, refresh, environment]);

  useEffect(() => {
    if (!toast) return;
    const timeout = window.setTimeout(() => setToast(null), 6_000);
    return () => window.clearTimeout(timeout);
  }, [toast]);

  const notify = useCallback((message: string, isError = false) => {
    setToast({ message, error: isError });
  }, []);

  const selectInstrument = useCallback((instrumentId: string) => {
    setSelected(instrumentId);
    setWorkspace("Instrument Workstation");
  }, [setSelected, setWorkspace]);

  function renderWorkspace() {
    switch (workspace) {
      case "Economy Sandbox":
      case "Sandbox Companies":
      case "Sandbox Exchange":
      case "Sandbox Ownership":
      case "Sandbox Events":
        return <Sandbox key={sandboxKey} view={SANDBOX_VIEWS[workspace]}
          onOpenExchange={() => setWorkspace("Sandbox Exchange")} onOpenEvents={() => setWorkspace("Sandbox Events")} />;
      case "Overview":
        return <Overview onNavigate={setWorkspace} />;
      case "Market Watch":
        return <MarketWatchWorkspace filter={filter} onFilter={setFilter} onSelect={selectInstrument} onClearFilter={() => setFilter("")} />;
      case "Instrument Workstation":
        return <InstrumentWorkstation onMessage={notify} />;
      case "Orders":
      case "Executions":
      case "Charts":
        return <TradingRecords workspace={workspace} onMessage={notify} />;
      case "Order Book":
        return <OrdersScreen onMessage={notify} />;
      case "Strategy Lab":
        return <StrategyLab />;
      case "Paper Trading":
        return <PaperTrading onMessage={notify} />;
      case "Portfolio & Risk":
        return <PortfolioRisk onMessage={notify} />;
      case "Backtesting":
        return <Backtesting onMessage={notify} runs={runs} onQueued={rememberRun} onInspect={id => { setInspectedRun(id); setWorkspace("Analytics"); }} />;
      case "Market Replay":
        return <Replay onChronos={() => setWorkspace("Chronos")} />;
      case "Chronos":
        return <Suspense fallback={<p role="status">Loading Chronos…</p>}><ChronosLab /></Suspense>;
      case "Economic Research":
        return <Suspense fallback={<p role="status">Loading local research tools…</p>}><AxiomLab /></Suspense>;
      case "Benchmarks":
        return <><PageHeader title="Benchmarks" subtitle="Measure matching-engine workloads on the local gateway." /><Benchmarks connected={connected} /></>;
      case "Analytics":
        return <Analytics queuedRun={inspectedRun} />;
      case "Data Sources":
        return <DataSources />;
      case "System Monitor":
        return <SystemMonitor />;
      case "Settings":
        return <Settings />;
    }
  }

  const sidebarStatusDot = !connected ? "ERROR" : health?.state ?? "UNKNOWN";
  const sidebarStatusText = !connected
    ? "Waiting for local service"
    : mode === "legacy"
      ? "Legacy CLOB compatibility"
      : health?.state === "OK" ? "Local service online" : "Service health · " + (health?.state ?? "UNKNOWN");

  return (
    <div className={environment === "Economy Sandbox" ? "app-shell sandbox-shell" : "app-shell"}>
      <a className="skip-link" href="#main-content">Skip to workspace content</a>
      <aside className="sidebar">
        <div className="brand">
          <svg className="basalt-mark" viewBox="0 0 36 36" aria-hidden="true">
            <path fill="#95e2bf" d="m18 2 16 8-16 8-16-8z" />
            <path fill="#52b593" d="m2 14 16 8 16-8v6l-16 8-16-8z" />
            <path fill="#32816f" d="m2 24 16 8 16-8v4l-16 8-16-8z" />
          </svg>
          <div><strong>BASALT</strong><span>RESEARCH WORKSTATION</span></div>
        </div>
        <label className="environment-picker">Operating environment
          <select value={environment} onChange={event => {
            const value = event.target.value as EnvironmentName;
            setWorkspace(START_PAGE[value]);
          }}>
            {Object.keys(START_PAGE).map(name => <option key={name}>{name}</option>)}
          </select>
        </label>
        <label className="workspace-picker">Workspace
          <select value={workspace} onChange={event => setWorkspace(event.target.value as WorkspaceName)}>
            {groups.map(group => <optgroup label={group.group} key={group.group}>
              {group.items.map(item => <option key={item} value={item} aria-label={item === "Economy Sandbox" ? "Overview" : item}>{workspaceLabel(item)}</option>)}
            </optgroup>)}
          </select>
        </label>
        <nav aria-label="Workspaces">
          {groups.map((group) => (
            <div className="nav-group" key={group.group}>
              <div className="nav-heading">{group.group}</div>
              {group.items.map((item) => (
                <button
                  key={item}
                  aria-label={item === "Economy Sandbox" ? "Overview" : item}
                  className={"nav-item " + (workspace === item ? "selected" : "")}
                  onClick={() => setWorkspace(item)}
                  aria-current={workspace === item ? "page" : undefined}
                >
                  {environment === "Economy Sandbox" ? <WorkspaceIcon name={item} /> : <span className="nav-indicator" />}
                  {workspaceLabel(item)}
                </button>
              ))}
            </div>
          ))}
        </nav>
        <div className="sidebar-footer">
          {environment === "Economy Sandbox" ? <small>Local simulation · No live orders</small> : <>
            <div className="status-line"><StatusDot state={sidebarStatusDot} /><span>{sidebarStatusText}</span></div>
            <small>{health?.version ? "Gateway " + health.version : "Local gateway"} · {mode.toUpperCase()}</small>
          </>}
        </div>
      </aside>

      <main className={environment === "Economy Sandbox" ? "main-shell sandbox-main" : "main-shell"}>
        {environment !== "Economy Sandbox" && <header className="topbar">
          <div className="breadcrumb"><span className="session-indicator" aria-hidden="true" /><strong>Local session</strong><i>/</i><span>{environment}</span></div>
          <div className="topbar-actions">
            <div className="feed-indicator"><StatusDot state={quality} /><span>{sourceLabel(primarySource)}</span><QualityBadge quality={quality} /></div>
            <button className="icon-button" onClick={() => void refresh({ forceV1Probe: true })} aria-label="Refresh market and system state" title="Refresh">↻</button>
          </div>
        </header>}

        {environment === "Economy Sandbox" && <><SandboxWorldSelector /><SandboxControlBar key={sandboxKey} diagnostics={workspace === "System Monitor"} /></>}

        {environment === "Economy Sandbox" && isSystemWorkspace(workspace) && <p className="environment-note">{workspace === "System Monitor" ? "Gateway telemetry below describes the local service." : "System diagnostics describe the local gateway, separate from the active Sandbox world."}</p>}
        {environment === "Real Markets" && <p className="environment-note">Legacy and paper-market interfaces; external provider availability is shown in Data Sources.</p>}
        {environment === "Research Laboratory" && workspace !== "Chronos" && <p className="environment-note">Sandbox research uses explicitly selected synthetic world data. Other research gateway capabilities may be unavailable.</p>}

        {isSandboxWorkspace(workspace) ? null : error ? (
          <div className="connection-banner" role="alert">
            <span>{error}{lastUpdated && mode === "disconnected" ? " Displaying the last successful snapshot from " + new Date(lastUpdated).toLocaleTimeString() + "." : ""}</span>
            <button className="text-button" onClick={() => void refresh({ forceV1Probe: true })}>Retry</button>
          </div>
        ) : mode === "legacy" ? (
          <div className="connection-banner degraded-banner" role="status">
            <span>Legacy CLOB compatibility mode — REST v1, WebSocket streaming, and historical bars are unavailable on this server. Re-probing v1 every 30s.</span>
            <button className="text-button" onClick={() => void refresh({ forceV1Probe: true })}>Retry</button>
          </div>
        ) : null}
        {toast && <div className={"toast " + (toast.error ? "error" : "success")} role={toast.error ? "alert" : "status"} aria-live={toast.error ? "assertive" : "polite"}>{toast.message}<button type="button" onClick={() => setToast(null)} aria-label="Dismiss notification">×</button></div>}

        <div className="workspace-content" id="main-content" ref={content} role="region" aria-label={workspace} tabIndex={-1}>{renderWorkspace()}</div>
        <footer className="app-footer">
          <span>BASALT · LOCAL-FIRST MARKET RESEARCH</span>
          <span>{environment === "Economy Sandbox" ? "Sandbox · local world" : (lastUpdated ? "Updated " + new Date(lastUpdated).toLocaleTimeString() : "Awaiting data") + " · " + mode.toUpperCase()}</span>
        </footer>
      </main>
    </div>
  );
}
