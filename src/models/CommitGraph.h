#pragma once

#include "models/GitTypes.h"

#include <QList>
#include <QStringList>

struct GraphRow {
    int nodeLane = 0;
    QStringList lanesBefore;
    QStringList lanesAfter;

    bool operator==(const GraphRow &other) const {
        return nodeLane == other.nodeLane && lanesBefore == other.lanesBefore
            && lanesAfter == other.lanesAfter;
    }
    bool operator!=(const GraphRow &other) const { return !(*this == other); }
};

// Commit graph lane layout. Lanes are stable columns: a closed lane keeps
// its slot (as an empty entry) so rows already drawn never renumber when a
// branch merges or older pages are appended. Parents that already have a lane
// reuse it instead of forking a duplicate.
// Direct port of layoutLanes in Commits.tsx, with duplicate/stale lane fixes.
class CommitGraph {
public:
    static QList<GraphRow> layout(const QList<CommitInfo> &commits);
    static QString laneColor(int lane);
    static int mapLane(int lane, int totalCols, int displayCols);
};
