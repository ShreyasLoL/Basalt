import { expect, it } from "vitest";
import { navigationFor, readRoute, START_PAGE, workspaceUrl } from "./navigation";

const home = new URL("http://localhost/?world=study#main-content");

it("round trips every visible workspace including system pages in each environment", () => {
  for (const environment of Object.keys(START_PAGE) as (keyof typeof START_PAGE)[]) {
    const entry = workspaceUrl(home, START_PAGE[environment]);
    const slugs = new Set<string>();
    for (const group of navigationFor(environment)) {
      for (const workspace of group.items) {
        const url = workspaceUrl(entry, workspace);
        expect(readRoute(url)).toEqual({ environment, workspace });
        expect(url.searchParams.get("world")).toBe("study");
        expect(url.hash).toBe("");
        expect(slugs.has(url.search)).toBe(false);
        slugs.add(url.search);
      }
    }
  }
  expect(home.hash).toBe("#main-content");
});

it("uses a workspace's own environment even with a stale system context", () => {
  const stale = new URL("?workspace=chronos&environment=sandbox", home);
  expect(readRoute(stale)).toEqual({ workspace: "Chronos", environment: "Research Laboratory" });
  expect(workspaceUrl(stale, "Settings").searchParams.get("environment")).toBe("laboratory");
  expect(readRoute(new URL("?workspace=unknown", home)).workspace).toBe("Economy Sandbox");
});
