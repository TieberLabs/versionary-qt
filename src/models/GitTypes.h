#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>

struct CommitAuthor {
    QString name;
    QString email;
    qint64 timestamp = 0;
};

struct CommitInfo {
    QString oid;
    QString shortOid() const { return oid.left(7); }
    QString message; // subject line
    QStringList parents;
    CommitAuthor author;
    QStringList decorations;
    // Signature state from git log --format=%G? (G good, B bad, U good but
    // untrusted, N unsigned, E missing key). Empty when unknown.
    QString signatureStatus;
    QString signerName; // %GS
    QString signerKey;  // %GK

    bool hasSignature() const { return !signatureStatus.isEmpty() && signatureStatus != 'N'; }
    bool isVerified() const { return signatureStatus == 'G' || signatureStatus == 'U'; }
    QString signatureLabel() const {
        if (signatureStatus.isEmpty())
            return {};
        if (isVerified())
            return "Verified";
        if (signatureStatus == 'B')
            return "Bad signature";
        if (signatureStatus == 'E')
            return "Signature unverifiable";
        return "Unverified";
    }

    QString dateString() const {
        return QDateTime::fromSecsSinceEpoch(author.timestamp).toString("yyyy-MM-dd hh:mm");
    }
};

struct CommitFileChange {
    QString status; // A/M/D/R/...
    QString path;
    QString newPath;
};

struct CommitDetails {
    QString oid;
    QStringList parents;
    CommitAuthor author;
    QString body;
    QStringList decorations;
    QList<CommitFileChange> files;
    QString signatureStatus;
    QString signerName;
    QString signerKey;

    bool hasSignature() const { return !signatureStatus.isEmpty() && signatureStatus != 'N'; }
    bool isVerified() const { return signatureStatus == 'G' || signatureStatus == 'U'; }
};

struct HeadState {
    QString branch;
    bool detached = false;
    QString oid;
    QString label() const {
        if (!branch.isEmpty())
            return branch;
        return oid.isEmpty() ? "HEAD" : "HEAD detached at " + oid;
    }
};

struct BranchLists {
    QStringList local;
    QStringList remote;
};

struct FileDiff {
    bool ok = false;
    QString error;
    QString filepath;
    QString base;
    QString target;
    QString patch;
};
