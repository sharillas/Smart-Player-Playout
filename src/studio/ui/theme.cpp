#include "ui/theme.h"

#include <QApplication>
#include <QPalette>
#include <QStyleFactory>

namespace theme {

using smartplayer::TimeState;

QColor stateBand(TimeState s) {
    switch (s) {
    case TimeState::Playing: return QColor(0x10261b);
    case TimeState::Warn: return QColor(0x2a2110);
    case TimeState::Danger: return QColor(0x2d1412);
    case TimeState::AwaitingGo: return QColor(0x0f3347);
    case TimeState::Idle:
    case TimeState::Paused:
    case TimeState::Loading: break;
    }
    return QColor(0x131822);
}

QColor stateFill(TimeState s) {
    switch (s) {
    case TimeState::Idle: return QColor(0x1a2230);
    case TimeState::Playing: return QColor(0x17402a);
    case TimeState::Warn: return QColor(0x5a4512);
    case TimeState::Danger: return QColor(0x6b231f);
    case TimeState::AwaitingGo: return QColor(0x15506d);
    case TimeState::Paused:
    case TimeState::Loading: break;
    }
    return QColor(0x232b3a);
}

QColor stateText(TimeState s) {
    switch (s) {
    case TimeState::Idle: return QColor(0x8b97a8);
    case TimeState::Playing: return QColor(0x7fd1a3);
    case TimeState::Warn: return QColor(0xf5b73d);
    case TimeState::Danger: return QColor(0xff6b61);
    case TimeState::AwaitingGo: return QColor(0x7fd3fb);
    case TimeState::Paused:
    case TimeState::Loading: break;
    }
    return QColor(0xaab6c6);
}

QFont font(int pixelSize, bool medium) {
    QFont f;
    f.setFamilies({QStringLiteral("Segoe UI"), QStringLiteral("Inter"), QStringLiteral("Sans Serif")});
    f.setPixelSize(pixelSize);
    f.setWeight(medium ? QFont::DemiBold : QFont::Normal);
    return f;
}

QString styleSheet() {
    QString s = QStringLiteral(R"(
QPushButton[role="chip"] {
    background: @panel; color: @textDim; border: 1px solid @line;
    border-radius: 6px; padding: 0 14px; font-size: 13px;
}
QPushButton[role="chip"]:hover { border-color: @accent; color: @text; }
QPushButton[role="chip"]:checked { background: @accentDim; border-color: @accent; color: #7fd3fb; }
QPushButton[role="chip"]:disabled { color: @textMuted; border-color: @meterOff; }
QPushButton[role="go"] {
    background: @ok; color: #06130c; border: none;
    border-radius: 8px; padding: 0 24px; font-size: 18px; font-weight: 600;
}
QPushButton[role="go"]:hover { background: #5fe79c; }
QPushButton[role="go"]:pressed { background: #2fb86c; }
QPushButton[role="go"]:disabled { background: @line; color: @textMuted; }
QPushButton[role="plain"] {
    background: @panel; color: @text; border: 1px solid @line;
    border-radius: 6px; padding: 0 16px; font-size: 14px;
}
QPushButton[role="plain"]:hover { border-color: @accent; }
QPushButton[role="plain"]:pressed { background: @accentDim; }
QPushButton[role="plain"]:disabled { color: @textMuted; border-color: @meterOff; }
QPushButton[role="stop"] {
    background: #2d1412; color: #ff6b61; border: 1px solid #6b231f;
    border-radius: 6px; padding: 0 16px; font-size: 14px;
}
QPushButton[role="stop"]:hover { border-color: @danger; }
QPushButton[role="stop"]:pressed { background: #6b231f; }
QPushButton[role="stop"]:disabled { color: @textMuted; background: @panel; border-color: @meterOff; }
QPushButton[role="panic"] {
    background: #4a1a17; color: #ffd9d6; border: 2px solid @danger;
    border-radius: 8px; padding: 0 16px; font-size: 15px; font-weight: 700; letter-spacing: 1px;
}
QPushButton[role="panic"]:hover { background: #6b231f; }
QPushButton[role="panic"]:pressed { background: @danger; color: #1a0605; }
QPushButton[role="panic"]:disabled { color: @textMuted; background: @panel; border: 1px solid @meterOff; }
QToolTip { background: @panel; color: @text; border: 1px solid @line; padding: 4px 8px; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: @line; border-radius: 5px; min-height: 24px; }
QScrollBar::handle:vertical:hover { background: @textMuted; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: @line; border-radius: 5px; min-width: 24px; }
QScrollBar::handle:horizontal:hover { background: @textMuted; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }
)");
    struct Token {
        const char* name;
        QColor color;
    };
    const Token tokens[] = {{"@accentDim", accentDim()}, {"@accent", accent()},   {"@textDim", textDim()},
                            {"@textMuted", textMuted()}, {"@text", text()},       {"@panel", panel()},
                            {"@line", line()},           {"@ok", ok()},           {"@danger", danger()},
                            {"@meterOff", meterOff()}};
    for (const Token& t : tokens) s.replace(QLatin1String(t.name), t.color.name());
    return s;
}

void apply(QApplication& app) {
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette pal;
    pal.setColor(QPalette::Window, bg());
    pal.setColor(QPalette::WindowText, text());
    pal.setColor(QPalette::Base, panel());
    pal.setColor(QPalette::AlternateBase, bg());
    pal.setColor(QPalette::ToolTipBase, panel());
    pal.setColor(QPalette::ToolTipText, text());
    pal.setColor(QPalette::Text, text());
    pal.setColor(QPalette::Button, panel());
    pal.setColor(QPalette::ButtonText, text());
    pal.setColor(QPalette::BrightText, danger());
    pal.setColor(QPalette::Highlight, accent());
    pal.setColor(QPalette::HighlightedText, QColor(0x04141d));
    pal.setColor(QPalette::Link, accent());
    pal.setColor(QPalette::PlaceholderText, textMuted());
    for (QPalette::ColorRole r : {QPalette::Text, QPalette::ButtonText, QPalette::WindowText})
        pal.setColor(QPalette::Disabled, r, textMuted());
    app.setPalette(pal);
    app.setStyleSheet(styleSheet());
}

} // namespace theme
