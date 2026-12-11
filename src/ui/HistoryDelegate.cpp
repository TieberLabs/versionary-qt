#include "HistoryDelegate.h"
#include "ThemeColors.h"

#include <QApplication>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>

namespace {
constexpr int kDotRadius = 4;
struct Badge {
    QString text;
    QColor bg;
    QColor fg;
};

bool isHeadCommit(const QStringList &decorations) {
    for (const QString &d : decorations) {
        if (d.startsWith("HEAD"))
            return true;
    }
    return false;
}

QList<Badge> refBadges(const QStringList &decorations) {
    QList<Badge> out;
    for (QString ref : decorations) {
        if (ref == "HEAD")
            continue;
        if (ref.contains("tag:")) {
            ref.remove("tag: ");
            out << Badge{ref.trimmed(), {"#fff3e0"}, {"#ef6c00"}};
        } else if (ref.startsWith("HEAD")) {
            out << Badge{ref, {"#e3f2fd"}, {"#1565c0"}};
        } else if (ref.contains("origin/")) {
            out << Badge{ref, {"#e8f5e9"}, {"#2e7d32"}};
        } else if (!ref.isEmpty()) {
            out << Badge{ref, {"#ede7f6"}, {"#5e35b1"}};
        }
    }
    return out;
}

qreal laneX(int lane) {
    return HistoryDelegate::kLanePad + lane * HistoryDelegate::kLaneWidth;
}

// Draws one rail per lane slot. Slots keep their column; a closed lane is an
// empty string and a reused lane changes oid in the same column, so both cases
// break at the commit row instead of drawing a misleading continuous line.
void paintRails(QPainter *p, const GraphRow &row, int laneCols, qreal midY, qreal botY) {
    const int beforeCount = row.lanesBefore.size();
    const int afterCount = row.lanesAfter.size();
    const int cols = qMax(beforeCount, afterCount);
    for (int j = 0; j < cols; ++j) {
        const bool hasBefore = j < beforeCount && !row.lanesBefore.at(j).isEmpty();
        const bool hasAfter = j < afterCount && !row.lanesAfter.at(j).isEmpty();
        if (!hasBefore && !hasAfter)
            continue;
        const QString before = hasBefore ? row.lanesBefore.at(j) : QString();
        const QString after = hasAfter ? row.lanesAfter.at(j) : QString();
        const bool continuous = hasBefore && hasAfter && before == after;
        const qreal x = laneX(qMin(j, laneCols - 1));
        QPen pen(QColor(CommitGraph::laneColor(j)));
        pen.setWidth(2);
        p->setPen(pen);
        if (continuous) {
            p->drawLine(QPointF(x, 0), QPointF(x, botY));
        } else {
            if (hasBefore)
                p->drawLine(QPointF(x, 0), QPointF(x, midY));
            if (hasAfter)
                p->drawLine(QPointF(x, midY), QPointF(x, botY));
            p->setBrush(QColor(CommitGraph::laneColor(j)));
            p->drawEllipse(QPointF(x, midY), kDotRadius - 1, kDotRadius - 1);
        }
    }
}

void paintParentEdges(QPainter *p, const GraphRow &row, const QStringList &parents,
                      int laneCols, qreal midY, qreal botY) {
    const qreal x0 = laneX(qMin(row.nodeLane, laneCols - 1));
    for (const QString &parent : parents) {
        const int tgt = row.lanesAfter.indexOf(parent);
        if (tgt < 0)
            continue;
        const qreal x1 = laneX(qMin(tgt, laneCols - 1));
        QPen pen(QColor(CommitGraph::laneColor(tgt)));
        pen.setWidth(2);
        p->setPen(pen);
        if (qFuzzyCompare(x0, x1)) {
            p->drawLine(QPointF(x0, midY), QPointF(x1, botY));
        } else {
            QPainterPath path;
            path.moveTo(x0, midY);
            path.cubicTo(x0, (midY + botY) / 2, x1, (midY + botY) / 2, x1, botY);
            p->drawPath(path);
        }
    }
}
} // namespace

HistoryDelegate::HistoryDelegate(QObject *parent) : QStyledItemDelegate(parent) {}

void HistoryDelegate::setRows(const QList<CommitInfo> &commits, const QList<GraphRow> &graph) {
    m_commits = commits;
    m_graph = graph;
    int maxLane = 1;
    for (const GraphRow &row : graph) {
        maxLane = qMax(maxLane, row.nodeLane + 1);
        maxLane = qMax(maxLane, row.lanesBefore.size());
        maxLane = qMax(maxLane, row.lanesAfter.size());
    }
    m_laneCols = qBound(1, maxLane, kMaxLanes);
}

QSize HistoryDelegate::sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const {
    return {0, kRowHeight};
}

void HistoryDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                            const QModelIndex &index) const {
    const int row = index.row();
    if (row < 0 || row >= m_commits.size()) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }
    const CommitInfo &c = m_commits.at(row);
    if (row >= m_graph.size()) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }
    const GraphRow &graph = m_graph.at(row);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    // Background (flat panel base, like the original rows)
    const QPalette &pal = option.palette;
    if (option.state & QStyle::State_Selected) {
        painter->fillRect(option.rect, ThemeColors::selectedBg(pal));
    } else if (option.state & QStyle::State_MouseOver) {
        painter->fillRect(option.rect, ThemeColors::hoverBg(pal));
    } else {
        painter->fillRect(option.rect, pal.color(QPalette::Base));
    }
    if (isHeadCommit(c.decorations)) {
        QPen gold(QColor("#f2c94c"));
        gold.setWidth(1);
        painter->setPen(gold);
        painter->drawRect(option.rect.adjusted(0, 0, -1, -1));
    }

    const QRect r = option.rect;
    const qreal midY = r.top() + kRowHeight / 2.0;
    const qreal botY = r.bottom() + 1;
    // One column count for the whole list: rows with fewer lanes must not
    // narrow the graph cell, otherwise the separator is jagged.
    const int displayCols = m_laneCols;
    const qreal graphW = kLanePad * 2 + displayCols * kLaneWidth;

    // Graph cell separator
    painter->setPen(ThemeColors::panelBorder(pal));
    painter->drawLine(QPointF(r.left() + graphW, r.top() + 4),
                      QPointF(r.left() + graphW, r.bottom() - 4));

    // Rails, edges, node dot (clipped to the graph cell)
    painter->save();
    painter->setClipRect(QRectF(r.left(), r.top(), graphW, kRowHeight));
    painter->translate(r.left(), r.top());
    paintRails(painter, graph, displayCols, midY - r.top(), botY - r.top());
    paintParentEdges(painter, graph, c.parents, displayCols, midY - r.top(), botY - r.top());
    const qreal xNode = laneX(qMin(graph.nodeLane, displayCols - 1));
    painter->setPen(QPen(QColor("#0b1d3a"), 1.2));
    painter->setBrush(QColor(CommitGraph::laneColor(graph.nodeLane)));
    painter->drawEllipse(QPointF(xNode, midY - r.top()), kDotRadius, kDotRadius);
    painter->restore();

    // Text
    const qreal textX = r.left() + graphW + 10;
    const qreal textW = r.right() - textX - 8;
    QFont subjectFont = option.font;
    subjectFont.setWeight(QFont::DemiBold);
    QFont smallFont = option.font;
    smallFont.setPointSize(qMax(8, option.font.pointSize() - 1));
    QFont badgeFont = smallFont;
    QFont monoFont("monospace");
    monoFont.setPointSize(smallFont.pointSize());

    QList<Badge> badges = refBadges(c.decorations);
    if (!c.signatureStatus.isEmpty()) {
        QColor bg, fg;
        if (c.isVerified()) {
            bg = "#e8f5e9";
            fg = "#2e7d32";
        } else if (c.signatureStatus == 'B') {
            bg = "#ffebee";
            fg = "#c62828";
        } else if (c.signatureStatus == 'E') {
            bg = "#fff8e1";
            fg = "#ef6c00";
        } else {
            bg = "#eceff1";
            fg = "#546e7a";
        }
        badges.append(Badge{c.signatureLabel(), bg, fg});
    }
    QFontMetrics badgeFm(badgeFont);

    // Line 1: subject only, full width.
    QFontMetrics subjectFm(subjectFont);
    const QString subject =
        subjectFm.elidedText(c.message.split('\n').first().trimmed(), Qt::ElideRight,
                             qMax(20, int(textW - 8)));
    painter->setPen(pal.color(QPalette::Text));
    painter->setFont(subjectFont);
    const qreal line1Y = r.top() + 22;
    painter->drawText(QPointF(textX, line1Y), subject);

    // Line 2: ref badges (tags/branches) on their own line.
    qreal bx = textX;
    const qreal line2Y = r.top() + 44;
    painter->setFont(badgeFont);
    for (const Badge &b : badges) {
        const qreal bw = badgeFm.horizontalAdvance(b.text) + 12;
        const QRectF pill(bx, line2Y - 14, bw, 18);
        if (pill.right() > r.right() - 4)
            break;
        painter->setPen(Qt::NoPen);
        painter->setBrush(b.bg);
        painter->drawRoundedRect(pill, 6, 6);
        painter->setPen(b.fg);
        painter->drawText(pill, Qt::AlignCenter, b.text);
        bx += bw + 6;
    }

    // Line 3: avatar + author + sha + date
    const qreal line3Y = r.top() + 66;
    const int avatarD = 18;
    const QRectF avatarRect(textX, line3Y - 14, avatarD, avatarD);
    painter->setPen(Qt::NoPen);
    painter->setBrush(ThemeColors::avatarBg(c.author.name));
    painter->drawEllipse(avatarRect);
    painter->setPen(Qt::white);
    painter->setFont(smallFont);
    painter->drawText(avatarRect, Qt::AlignCenter,
                      c.author.name.left(1).toUpper());
    QFontMetrics smallFm(smallFont);
    qreal tx = textX + avatarD + 8;
    painter->setPen(pal.color(QPalette::Text));
    const QString author = smallFm.elidedText(c.author.name, Qt::ElideRight, 160);
    painter->drawText(QPointF(tx, line3Y), author);
    tx += smallFm.horizontalAdvance(author) + 10;
    painter->setPen(ThemeColors::shaFg(pal));
    painter->setFont(monoFont);
    const QString sha = c.shortOid();
    const QFontMetrics monoFm(monoFont);
    const qreal shaW = monoFm.horizontalAdvance(sha) + 12;
    painter->setBrush(ThemeColors::shaBg(pal));
    painter->setPen(Qt::NoPen);
    painter->drawRoundedRect(QRectF(tx, line3Y - 14, shaW, 18), 6, 6);
    painter->setPen(ThemeColors::shaFg(pal));
    painter->drawText(QRectF(tx, line3Y - 14, shaW, 18), Qt::AlignCenter, sha);
    tx += shaW + 10;
    painter->setFont(smallFont);
    painter->drawText(QPointF(tx, line3Y), c.dateString());

    painter->restore();
}
