#pragma once
#include <QtWidgets>

inline bool english = false;
inline QString txt(const char *ru, const char *en) { return QString::fromUtf8(english ? en : ru); }

inline void theme(bool light) {
    qApp->setStyle("Fusion");
    QPalette p;
    QColor base(light ? "#ffffff" : "#111721"), panel(light ? "#f3f6fa" : "#192230");
    QColor fg(light ? "#17283b" : "#edf4fb"), dim(light ? "#52647a" : "#a1b3c9");
    QColor selected(light ? "#d3f4ea" : "#17443f"), accent(light ? "#087960" : "#6be4bf");
    QColor stroke(light ? "#d9e2ec" : "#2d3b4e");
    p.setColor(QPalette::Window, base);
    p.setColor(QPalette::Base, panel);
    p.setColor(QPalette::Button, panel);
    p.setColor(QPalette::WindowText, fg);
    p.setColor(QPalette::ButtonText, fg);
    p.setColor(QPalette::Text, fg);
    p.setColor(QPalette::PlaceholderText, dim);
    p.setColor(QPalette::Highlight, selected);
    p.setColor(QPalette::HighlightedText, fg);
    p.setColor(QPalette::Link, accent);
    p.setColor(QPalette::Mid, stroke);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, dim);
    qApp->setPalette(p);
    qApp->setStyleSheet(QString(R"(
        QWidget {font-size: 14px;}
        QWidget#rail {background:%2; border-right:1px solid %6;}
        QLabel#brand {font-size:22px;font-weight:700;}
        QLabel#title {font-size:25px;font-weight:700;}
        QLabel#muted {color:%4;font-size:13px;}
        QLabel#badge {background:%5; color:%3; font-weight:600; padding:4px 8px; border-radius:8px;}
        QLineEdit,QComboBox {background:%1; border:1px solid %6; padding:8px; border-radius:7px;min-height:18px;}
        QLineEdit:focus,QComboBox:focus,QPushButton:focus {border:1px solid %3;}
        QPushButton, QToolButton {background:%2; border:1px solid %6; border-radius:7px; padding:8px 11px;}
        QPushButton:hover,QToolButton:hover {background:%5;}
        QPushButton#primary {color:%1; background:%3;font-weight:600;border:1px solid %3;padding:10px 18px;}
        QPushButton#primary:hover {border-color:%4;}
        QPushButton#primary:focus {border-color:%4;}
        QListWidget {background:transparent; border:none;outline:0;}
        QListWidget:focus {border:1px solid %6;}
        QListWidget::item {border-radius:8px; padding:0px;}
        QListWidget::item:hover {background:%1;}
        QListWidget::item:selected {background:%5;}
        QTabWidget::pane {border:0; border-top:1px solid %6;}
        QTabBar::tab {padding:12px 15px; background:%2; color:%4; border-bottom:3px solid transparent;}
        QTabBar::tab:selected {color:%3; border-color:%3;}
        QTabBar::tab:hover {background:%5;}
        QStatusBar {border-top:1px solid %6;color:%4;padding:2px 6px;}
        QFrame#card {background:%2;border-radius:12px;border:1px solid %6;}
        QToolTip {color:%7;background:%1;border:1px solid %6;padding:5px;}
    )")
                            .arg(base.name(), panel.name(), accent.name(), dim.name(), selected.name(),
                                 stroke.name(), fg.name()));
}

inline QLabel *label(const QString &text, const QString &role = {}) {
    auto *l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setObjectName(role);
    return l;
}

inline QPushButton *button(const QString &text, bool primary = false) {
    auto *b = new QPushButton(text);
    if (primary) b->setObjectName("primary");
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

inline QWidget *rowFor(const QString &name, const QString &path, bool favorite, bool opened) {
    auto *w = new QWidget;
    w->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(10, 6, 9, 6);
    h->setSpacing(10);
    auto *initial = label(
        name.left(name.size() >= 2 && (name[0].isDigit() || name[0].isHighSurrogate()) ? 2 : 1).toUpper(),
        "badge");
    initial->setAlignment(Qt::AlignCenter);
    initial->setFixedSize(34, 34);
    h->addWidget(initial);
    auto *v = new QVBoxLayout;
    v->setSpacing(3);
    auto *a = label("");
    auto font = a->font();
    font.setBold(true);
    a->setFont(font);
    a->setText(QFontMetrics(font).elidedText(name, Qt::ElideRight, 153));
    auto *b = label("", "muted");
    b->setText(b->fontMetrics().elidedText(path, Qt::ElideMiddle, 163));
    v->addWidget(a);
    v->addWidget(b);
    h->addLayout(v, 1);
    auto *state =
        label((favorite ? QStringLiteral("★ ") : QString()) + (opened ? QStringLiteral("●") : QString()));
    state->setStyleSheet("color:palette(link)");
    h->addWidget(state);
    return w;
}
