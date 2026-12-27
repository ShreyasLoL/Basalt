import { EmptyState } from "./WorkspaceUI";
import { memo } from "react";
import type { ActivityRecord } from "./types";

export const ActivityList = memo(function ActivityList({ records }: { records: ActivityRecord[] }) {
  if (records.length === 0) {
    return <EmptyState title="No system events" detail="Order, risk, feed and recovery events will be recorded here." />;
  }
  return (
    <div className="event-list">
      {records.map((record) => (
        <div className="event-row" key={record.eventSeq}>
          <span className="mono quiet">#{record.eventSeq}</span>
          <span className={"event-type " + record.action.toLowerCase()}>{record.action}</span>
          <div className="event-copy"><strong>{record.status}</strong><span>{record.message}</span></div>
        </div>
      ))}
    </div>
  );
});
