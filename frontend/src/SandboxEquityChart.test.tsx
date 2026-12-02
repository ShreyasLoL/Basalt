import { expect, it } from "vitest";
import { equityChartData } from "./SandboxEquityChart";
it("plots exact large values against elapsed virtual time", () => {
  const data = equityChartData([
    { time_ns: "90071992547409930", equity_research_units: "900719925474099300" },
    { time_ns: "90071992547409940", equity_research_units: "900719925474099310" },
    { time_ns: "90071992547409970", equity_research_units: "900719925474099320" },
  ]);
  expect(data?.points).toBe("0,100 25,50 100,0");
  expect(data?.minimum).toBe("900719925474099300");
});
it("keeps a flat series centered and rejects unordered time", () => {
  const points = [{ time_ns: "2", equity_research_units: "-10" }, { time_ns: "4", equity_research_units: "-10" }];
  expect(equityChartData(points)?.points).toBe("0,50 100,50");
  expect(equityChartData([...points].reverse())).toBeNull();
  expect(equityChartData(points.slice(0, 1))).toBeNull();
});
