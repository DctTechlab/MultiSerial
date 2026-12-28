#include "motion.h"
#include "theme.h"
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QToolButton>
#include <QVariantAnimation>
#include <cmath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace ui {

namespace {
MotionOverride g_motionOverride = MotionOverride::System;
}

void setMotionOverride(MotionOverride value) { g_motionOverride = value; }

bool motionEnabled() {
    if (g_motionOverride != MotionOverride::System) return g_motionOverride == MotionOverride::On;
#ifdef Q_OS_WIN
    BOOL animate = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0))
        return animate != FALSE;
#endif
    return QApplication::isEffectEnabled(Qt::UI_AnimateCombo);
}

namespace {
enum class Feedback { Press, Reveal };

// Painted over the control, outside its layout. Animation never changes
// the log viewport's geometry or grabs a snapshot of the serial data.
class FeedbackOverlay final : public QWidget {
public:
    FeedbackOverlay(QWidget *target, Feedback kind) : QWidget(target), m_kind(kind) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        target->installEventFilter(this);
        m_animation.setStartValue(0.0);
        m_animation.setEndValue(1.0);
        m_animation.setDuration(kind == Feedback::Press ? 195 : 160);
        m_animation.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_animation, &QVariantAnimation::valueChanged, this, [this] { update(); });
        connect(&m_animation, &QVariantAnimation::finished, this, &QWidget::hide);
    }

    void play(const QPointF &origin) {
        m_animation.stop();
        m_origin = origin;
        setGeometry(parentWidget()->rect());
        show();
        raise();
        m_animation.start();
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::Resize && !isHidden())
            setGeometry(parentWidget()->rect());
        else if (event->type() == QEvent::Hide) {
            m_animation.stop();
            hide();
        }
        return false;
    }

    void paintEvent(QPaintEvent *) override {
        const qreal progress = m_animation.currentValue().toReal();
        const qreal remaining = 1.0 - qreal(m_animation.currentTime()) / m_animation.duration();
        QPainter painter(this);
        if (m_kind == Feedback::Reveal) {
            QColor veil(colors().surface);
            veil.setAlphaF(0.82 * remaining);
            QColor clear = veil;
            clear.setAlpha(0);
            const qreal edge = width() * (1.4 * progress - 0.4);
            QLinearGradient sweep(edge, 0, edge + width() * 0.4 + 1, 0);
            sweep.setColorAt(0.0, clear);
            sweep.setColorAt(1.0, veil);
            painter.fillRect(rect(), sweep);
            return;
        }

        const bool primary = parentWidget()->property("role").toString() == QStringLiteral("primary")
                             || parentWidget()->objectName() == QStringLiteral("primary");
        QColor ink(primary ? colors().onAccent : colors().accent);
        ink.setAlphaF(0.24 * remaining);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 5, 5);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setClipPath(clip);
        painter.setPen(Qt::NoPen);
        painter.setBrush(ink);
        const qreal reach = std::hypot(qMax(m_origin.x(), width() - m_origin.x()),
                                       qMax(m_origin.y(), height() - m_origin.y()));
        const qreal radius = 3.0 + reach * progress;
        painter.drawEllipse(m_origin, radius, radius);
    }

private:
    Feedback m_kind;
    QVariantAnimation m_animation;
    QPointF m_origin;
};

void playFeedback(QWidget *target, Feedback kind, QPointF origin = {}) {
    if (!target->isVisible() || !motionEnabled()) return;
    const QString name = kind == Feedback::Press ? QStringLiteral("pressFeedback") : QStringLiteral("panelReveal");
    auto *layer = dynamic_cast<FeedbackOverlay *>(target->findChild<QWidget *>(name, Qt::FindDirectChildrenOnly));
    if (!layer) {
        layer = new FeedbackOverlay(target, kind);
        layer->setObjectName(name);
    }
    layer->play(origin);
}

class ButtonMotionFilter final : public QObject {
public:
    using QObject::QObject;
protected:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::KeyPress)
            return false;
        auto *button = qobject_cast<QAbstractButton *>(object);
        if (!button || !button->isEnabled() || (!qobject_cast<QPushButton *>(button) && !qobject_cast<QToolButton *>(button)))
            return false;
        if (event->type() == QEvent::MouseButtonPress) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton) playFeedback(button, Feedback::Press, mouse->position());
        } else {
            const auto *key = static_cast<QKeyEvent *>(event);
            if (!key->isAutoRepeat() && key->key() == Qt::Key_Space)
                playFeedback(button, Feedback::Press, button->rect().center());
        }
        return false;
    }
};
}

void installMotion(QApplication &app) {
    static QPointer<ButtonMotionFilter> filter;
    if (filter) return;
    filter = new ButtonMotionFilter(&app);
    app.installEventFilter(filter);
}

void reveal(QWidget *widget) {
    playFeedback(widget, Feedback::Reveal);
}
}
