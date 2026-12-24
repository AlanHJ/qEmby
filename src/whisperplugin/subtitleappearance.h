#pragma once

#include <QString>
#include <QColor>

struct SubtitleAppearance {
    QString fontFamily;
    int size = 31;
    int outline = 2;
    int shadow = 1;
    int vertical = 95;
    int alignment = 1;
    int backgroundOpacity = 85;
    QColor textColor{Qt::white};
    QColor outlineColor{Qt::black};
    QColor shadowColor{Qt::black};
    QColor backgroundColor{QStringLiteral("#181C24")};
    bool bold = false;
    bool italic = false;
    bool floating = false;
    bool pinned = true;
    bool locked = false;

    static SubtitleAppearance load();
    static void setFloatingMode(bool floating);
    void save() const;
    int bilingualSourceSize() const { return qRound(size * 0.75); }
    QString assText(const QString &text, const QString &source) const;
};
