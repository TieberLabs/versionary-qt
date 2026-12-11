#include "CommitGraph.h"

namespace {
const char *kLaneColors[] = {
    "#64b5f6", "#81c784", "#ffb74d", "#e57373",
    "#ba68c8", "#4dd0e1", "#aed581", "#ffd54f",
};
constexpr int kLaneColorCount = 8;
} // namespace

QList<GraphRow> CommitGraph::layout(const QList<CommitInfo> &commits) {
    QList<GraphRow> rows;
    // Lane slots keep their column index forever. A closed lane is stored as
    // an empty string so lanes never renumber when a branch merges: column
    // identity (and therefore every already painted row) stays stable. Slots
    // are reused for new lanes, which the renderer draws as a lane starting
    // at the current row.
    QStringList active;

    const auto allocateLane = [&]() {
        for (int i = 0; i < active.size(); ++i)
            if (active.at(i).isEmpty())
                return i;
        active.append(QString());
        return static_cast<int>(active.size() - 1);
    };

    for (const CommitInfo &c : commits) {
        GraphRow row;
        row.lanesBefore = active;

        // A commit can list the same parent twice; the graph only needs one
        // lane per distinct parent.
        QStringList parents;
        parents.reserve(c.parents.size());
        for (const QString &p : c.parents) {
            if (!p.isEmpty() && !parents.contains(p))
                parents.push_back(p);
        }

        const bool wasTracked = active.indexOf(c.oid) >= 0;
        int nodeLane = active.indexOf(c.oid);
        if (nodeLane < 0) {
            if (parents.isEmpty()) {
                // Unconnected root/tip: draw a lone node in a free slot and
                // close it immediately (no rail below).
                nodeLane = allocateLane();
                active[nodeLane] = c.oid;
                row.nodeLane = nodeLane;
                active[nodeLane].clear();
                row.lanesAfter = active;
                rows.push_back(row);
                continue;
            }
            const int parentLane = active.indexOf(parents.first());
            if (parentLane >= 0) {
                // Child of a tracked tip that somehow is not a lane yet:
                // draw it on the parent's lane instead of forking a new one.
                nodeLane = parentLane;
            } else {
                nodeLane = allocateLane();
                active[nodeLane] = c.oid;
            }
        }
        row.nodeLane = nodeLane;

        if (parents.isEmpty()) {
            active[nodeLane].clear(); // tip: close the lane slot
        } else if (wasTracked) {
            const int parentLane = active.indexOf(parents.first());
            if (parentLane >= 0 && parentLane != nodeLane) {
                // First parent is already tracked by another lane (two
                // branches converging on the same commit): this lane ends
                // at the commit and the parent lane continues. Closing the
                // slot here — instead of writing the parent twice — avoids
                // the stale duplicate lanes the previous algorithm left
                // behind after a merge.
                active[nodeLane].clear();
            } else {
                active[nodeLane] = parents.first();
            }
        } else {
            // New lane: continue it with the first parent.
            active[nodeLane] = parents.first();
        }

        for (int i = 1; i < parents.size(); ++i) {
            if (active.indexOf(parents.at(i)) >= 0)
                continue; // parent already has a lane: reuse it, no fork
            const int slot = allocateLane();
            active[slot] = parents.at(i);
        }

        row.lanesAfter = active;
        rows.push_back(row);
    }
    return rows;
}

QString CommitGraph::laneColor(int lane) {
    return kLaneColors[lane % kLaneColorCount];
}

int CommitGraph::mapLane(int lane, int totalCols, int displayCols) {
    if (totalCols <= displayCols)
        return lane;
    if (totalCols <= 1)
        return 0;
    const int scaled = qRound(double(lane) / double(totalCols - 1) * double(displayCols - 1));
    return qBound(0, scaled, displayCols - 1);
}
