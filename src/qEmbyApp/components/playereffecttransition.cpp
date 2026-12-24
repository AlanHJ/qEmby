#include "playereffecttransition.h"
#include "playereffecttextbutton.h"

#include <QDebug>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QRadialGradient>
#include <QRandomGenerator>
#include <QScreen>
#include <cmath>
#include <utility>

namespace {
constexpr int fadeInMs = 90;
constexpr int backdropFadeMs = 72;
constexpr int fadeOutMs = 175;
constexpr int titleArrivalMs = 480;
constexpr int titleGlintStartMs = titleArrivalMs;
constexpr int titleGlintEndMs = titleGlintStartMs + 760;
constexpr int titleHoldMs = 360;
constexpr int reflectionSettleMs = 420;
constexpr int dockStartMs = titleGlintEndMs + titleHoldMs;
constexpr int titleFlightMs = 600;
constexpr int dockEndMs = dockStartMs + titleFlightMs;
constexpr int buttonLightMs = 360;
constexpr int dissolveStartMs = titleFlightMs + 320;
constexpr int titleErosionMs = 680;
constexpr int particleFlightMs = 540;
constexpr int titleExitMs = titleErosionMs + particleFlightMs;
constexpr qreal titleExpansion = 0.42;
constexpr int closingWaveDurationMs = 1280;
constexpr int snapshotLeadMs = 100;
constexpr qreal crestPhase = 0.30;
constexpr qreal ripplePeriod = 0.32;
constexpr qreal tau = 6.283185307179586;
}

qreal PlayerEffectTransition::HudButton::lightProgress() const
{
    const auto *textButton = qobject_cast<PlayerEffectTextButton *>(widget.data());
    return textButton ? textButton->lightProgress() : 0;
}

QRectF PlayerEffectTransition::HudButton::artworkRect() const
{
    if (const auto *textButton = qobject_cast<PlayerEffectTextButton *>(widget.data()))
        return textButton->letteringRect();
    QRectF artwork(QPointF(), widget->iconSize());
    artwork.moveCenter(QRectF(widget->rect()).center());
    return artwork;
}

void PlayerEffectTransition::HudButton::setLight(qreal progress) const
{
    if (!widget) return;
    if (auto *textButton = qobject_cast<PlayerEffectTextButton *>(widget.data())) {
        textButton->setLightProgress(progress);
        return;
    }
    if (progress <= 0 || progress >= 1) {
        widget->setIcon(progress >= 1 ? active : idle);
        return;
    }
    const QSize size = widget->iconSize();
    const qreal dpr = widget->devicePixelRatioF();
    QPixmap frame(size * dpr);
    frame.setDevicePixelRatio(dpr);
    frame.fill(Qt::transparent);
    const QRect iconRect{QPoint(), size};
    const qreal edge = size.width() * progress;
    {
        QPainter painter(&frame);
        painter.setClipRect(QRectF(edge, 0, size.width() - edge, size.height()));
        idle.paint(&painter, iconRect);
        painter.setClipRect(QRectF(0, 0, edge, size.height()));
        active.paint(&painter, iconRect);
    }
    widget->setIcon(QIcon(frame));
}

PlayerEffectTransition::PlayerEffectTransition(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    hide();

    
    for (std::size_t i = 0; i < m_waveDisplacement.size(); ++i) {
        const qreal phase = qreal(i) / (m_waveDisplacement.size() - 1);
        const qreal rise = qMin(qreal(1), phase / crestPhase);
        const qreal envelope = rise * rise * (3 - 2 * rise) * (1 - phase) * (1 - phase);
        m_waveDisplacement[i] = 0.085 * envelope * std::sin(tau * (phase - crestPhase) / ripplePeriod);
    }
    for (std::size_t i = 0; i < StripCount; ++i) {
        const qreal phase = (i + 0.5) / StripCount;
        const qreal strength = qMin(qreal(1), phase / crestPhase) * (1 - phase);
        for (auto &draw : m_waveDraws)
            draw.values[PlayerEffectShader::LensOffset + i] =
                QVector4D(m_waveDisplacement[i], m_waveDisplacement[i + 1], strength, 0);
    }
    m_nextFrame.setSingleShot(true);
    m_nextFrame.setTimerType(Qt::PreciseTimer);
    connect(&m_nextFrame, &QTimer::timeout, this, &PlayerEffectTransition::advanceFromPresentation);
    m_animation.setStartValue(0);
    connect(&m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        if (m_animation.state() != QAbstractAnimation::Running) return;
        
        if (m_lastPresentationMs < 0 || m_paintClock.elapsed() - m_lastPresentationMs > m_refreshIntervalMs + 2)
            advanceTo(value.toInt());
    });
    connect(&m_animation, &QVariantAnimation::finished, this, [this] {
        stop();
        emit finished();
    });
}

void PlayerEffectTransition::advanceFromPresentation()
{
    if (m_animation.state() != QAbstractAnimation::Running) return;
    m_lastPresentationMs = int(m_paintClock.elapsed());
    const int remaining = m_refreshIntervalMs - (m_lastPresentationMs - m_elapsedMs);
    if (remaining <= 1) {
        m_nextFrame.stop();
        advanceTo(qMin(m_lastPresentationMs, m_animation.duration()));
    } else if (usesVideoSurface() && !m_nextFrame.isActive()) {
        
        m_nextFrame.start(remaining);
    }
}

void PlayerEffectTransition::advanceTo(int elapsedMs)
{
    if (elapsedMs <= m_elapsedMs) return;
    const int previous = m_elapsedMs;
    m_elapsedMs = elapsedMs;
    if (m_elapsedMs >= waveStartMs() && width() > 0) {
        const auto crest = waveBands(m_elapsedMs).front();
        const double coverage = qBound(0.0, (crest.leadingEdge + crest.span * crestPhase) / width(), 1.0);
        if (!m_leftToRight) {
            
            const double remaining = m_initialCoverage > 0 ? qMin(1.0, coverage / m_initialCoverage) : 0.0;
            m_button.setLight(m_buttonStartLight * remaining);
        }
        emit coverageChanged(coverage);
    }
    updateGrains();
    const int requestAt = waveStartMs() - snapshotLeadMs;
    if (previous < requestAt && m_elapsedMs >= requestAt)
        emit backdropRequested();
    const int lightStart = m_animation.duration() - buttonLightMs;
    if (m_leftToRight && m_elapsedMs >= lightStart && previous < m_animation.duration() && m_buttonStartLight < 1) {
        const qreal t = qMin(qreal(1), qreal(m_elapsedMs - lightStart) / buttonLightMs);
        m_button.setLight(m_buttonStartLight + (1 - m_buttonStartLight) * t);
    }
    if (usesVideoSurface()) {
        emit frameRequested();
        return;
    }
    const QRect titleRect = titleDamage(m_elapsedMs);
    const auto damage = transitionDamage(previous, m_elapsedMs) + m_lastTitleDamage + titleRect;
    m_lastTitleDamage = titleRect;
    if (!damage.isEmpty()) update(damage);
}

void PlayerEffectTransition::prepareTitle(const QString &title)
{
    if (title.isEmpty()) return;
    ensurePolished();
    if (m_artworkFont != font()) {
        m_preparedTitles.clear();
        m_artworkFont = font();
    }
    if (m_preparedTitles.contains(title)) return;
    QElapsedTimer timer;
    timer.start();
    auto &art = m_preparedTitles[title];
    art.outline.addText(QPointF(), font(), title);
    art.bounds = art.outline.boundingRect();
    const qreal bevel = art.bounds.height() * 0.045;
    art.litEdge = art.outline.subtracted(art.outline.translated(bevel, bevel * 0.8));
    QPainterPathStroker stroke;
    stroke.setCapStyle(Qt::RoundCap);
    stroke.setJoinStyle(Qt::RoundJoin);
    stroke.setCurveThreshold(0.05);
    stroke.setWidth(4);
    art.shadowStroke = stroke.createStroke(art.outline.translated(0, 2));
    stroke.setWidth(3);
    art.glintStroke = stroke.createStroke(art.litEdge);
    art.prepareParticles();
    qDebug() << "[PlayerEffectTransition] Prepared title | ms:" << timer.elapsed()
             << "| particles:" << art.particles.size();
}

void PlayerEffectTransition::play(bool enabled, const HudButton &button, double initialCoverage)
{
    stop();
    if (!button.widget) return;
    m_button = button;
    m_buttonStartLight = button.lightProgress();
    m_button.setLight(m_buttonStartLight);
    m_leftToRight = enabled;
    m_initialCoverage = initialCoverage;
    m_elapsedMs = 0;
    m_lastPresentationMs = -1;
    const qreal hz = screen() ? screen()->refreshRate() : 0;
    m_refreshIntervalMs = qBound(3, qRound(1000 / (hz > 0 ? hz : 60)), 42);
    const QString title = button.widget->accessibleName();
    prepareTitle(title);
    m_title = m_preparedTitles.value(title);
    const int duration = waveStartMs() + waveDurationMs();
    m_animation.setDuration(duration);
    m_animation.setEndValue(duration);
    m_animation.setCurrentTime(0);
    m_lastPaintMs = 0;
    m_paintCount = 0;
    m_longestGapMs = 0;
    m_longestGapEndMs = 0;
    m_slowPaintIntervals = 0;
    m_rasterNs = m_maxRasterNs = m_rasterPixels = 0;
    m_waveStats = {};
    m_gpuTitlePaints = 0;
    m_layerTimeMs = -1;
    m_widgetFallback = false;
    m_lastTitleDamage = titleDamage(0);
    m_paintClock.start();
    m_animation.start();
    emit frameRequested();
    if (waveStartMs() == 0) emit backdropRequested();
}

void PlayerEffectTransition::stop()
{
    const bool repaintSurface = usesVideoSurface();
    if (isRunning()) {
        qDebug() << "[PlayerEffectTransition] tide | left to right:" << m_leftToRight << "| size:" << size()
                 << "| DPR:" << devicePixelRatioF() << "| paints:" << m_paintCount
                 << "| longest active paint interval (ms):" << m_longestGapMs
                 << "| interval ended at (ms):" << m_longestGapEndMs
                 << "| intervals over 32 ms:" << m_slowPaintIntervals
                 << "| videoSurface:" << repaintSurface
                 << "| rasterAvgMs:" << m_rasterNs / 1e6 / qMax(1, m_paintCount)
                 << "| rasterMaxMs:" << m_maxRasterNs / 1e6
                 << "| avgLayerPixels:" << m_rasterPixels / qMax(1, m_paintCount)
                 << "| wavePaints:" << m_waveStats.paints
                 << "| gpuWavePaints:" << m_waveStats.gpuPaints
                 << "| gpuTitlePaints:" << m_gpuTitlePaints
                 << "| mainRefractionPaints:" << m_waveStats.refracted
                 << "| echoRefractionPaints:" << m_waveStats.echoRefracted
                 << "| waveMaxGapMs:" << m_waveStats.maxGapMs
                 << "| waveCpuAvgMs:" << m_waveStats.rasterNs / 1e6 / qMax(1, m_waveStats.paints);
    }
    m_paintClock.invalidate();
    m_nextFrame.stop();
    m_animation.stop();
    m_button.setLight(m_leftToRight ? 1 : 0);
    m_button = {};
    hide();
    m_backdrop = QPixmap();
    m_waveSample = {};
    m_titleAtlas = {};
    m_grains.clear();
    m_grainBounds = {};
    m_layers = {};
    m_storage = {};
    if (repaintSurface) emit frameRequested();
}

void PlayerEffectTransition::useWidgetFallback()
{
    if (!usesVideoSurface()) return;
    m_widgetFallback = true;
    qWarning() << "[PlayerEffectTransition] Using widget compositor";
    
    QMetaObject::invokeMethod(this, [this] {
        if (isRunning() && m_widgetFallback) {
            show();
            emit frameRequested();
        }
    }, Qt::QueuedConnection);
}

void PlayerEffectTransition::setBackdrop(const QImage &sample)
{
    const int start = waveStartMs();
    if (!isRunning() || sample.isNull() || m_elapsedMs < start - snapshotLeadMs ||
        m_elapsedMs > start + waveDurationMs() / 2) return;
    m_backdrop = QPixmap::fromImage(sample);
    m_waveSample = sample.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    m_backdropArrivalMs = m_elapsedMs;
    m_layerTimeMs = -1;
}

qreal PlayerEffectTransition::featherWidth() const
{
    return qBound(qreal(32), qMin(width(), height()) * 0.18, qreal(190));
}

QRectF PlayerEffectTransition::backdropRect(const QPointF &center) const
{
    const QSizeF videoSize = m_backdrop.deviceIndependentSize().scaled(QSizeF(size()), Qt::KeepAspectRatio);
    return QRectF(center - QPointF(videoSize.width() / 2, videoSize.height() / 2), videoSize);
}

qreal PlayerEffectTransition::backdropArrival() const
{
    return qBound(qreal(0), qreal(m_elapsedMs - m_backdropArrivalMs) / backdropFadeMs, qreal(1));
}

void PlayerEffectTransition::TitleArtwork::prepareParticles()
{
    particles.clear();
    erosionMask = {};
    erosionTravel = 0;
    if (bounds.isEmpty()) return;
    QRandomGenerator random(0xA4);
    const QRectF ink = bounds.adjusted(-4, -4, 4, 6); 
    const qreal height = bounds.height();
    const qreal step = qMax(qreal(1.5), std::sqrt(ink.width() * ink.height() / 1400));
    const qreal roughness = height * 0.09;
    erosionTravel = ink.height() + roughness;
    erosionMask.moveTo(ink.topLeft());
    qreal edgeY = ink.bottom();
    erosionMask.lineTo(ink.left(), edgeY);
    for (qreal x = ink.left(); x < ink.right(); x += step) {
        const qreal nextX = qMin(x + step, ink.right());
        const qreal nextY = ink.bottom() + roughness *
            (0.45 + 0.32 * std::sin((nextX - ink.left()) * 3 / height) + 0.2 * random.generateDouble());
        erosionMask.lineTo(nextX, nextY);
        for (qreal y = bounds.top(); y < bounds.bottom(); y += step) {
            const QPointF point(x + step * random.generateDouble(), y + step * random.generateDouble());
            if (!outline.contains(point)) continue;
            
            const qreal edgeAtPoint = edgeY + (nextY - edgeY) * (point.x() - x) / (nextX - x);
            const qreal release = (edgeAtPoint - point.y()) / erosionTravel;
            const qreal zoom = 1 + titleExpansion * release;
            const QPointF origin = bounds.center() + (point - bounds.center()) * zoom;
            const QPointF drift(height * (1.15 + 1.55 * random.generateDouble()),
                                -height * (0.30 + 0.78 * random.generateDouble()));
            const qreal radius = step * zoom * (0.30 + 0.34 * random.generateDouble());
            const qreal flutter = height * (0.06 + 0.09 * random.generateDouble());
            const qreal phase = (point.x() + 0.4 * point.y()) / height * 3.0;
            particles.append({origin, drift, radius, release, flutter, phase});
        }
        edgeY = nextY;
    }
    erosionMask.lineTo(ink.topRight());
    erosionMask.closeSubpath();
}

qreal PlayerEffectTransition::titleFit() const
{
    return qMin(width() * 0.32 / m_title.bounds.width(), height() * 0.105 / m_title.bounds.height());
}

int PlayerEffectTransition::waveStartMs() const
{
    if (m_title.bounds.isEmpty()) return 0;
    return m_leftToRight ? dockStartMs : dissolveStartMs;
}

int PlayerEffectTransition::waveDurationMs() const
{
    return m_leftToRight ? titleFlightMs + buttonLightMs : closingWaveDurationMs;
}

int PlayerEffectTransition::titleEndMs() const
{
    return m_leftToRight ? dockEndMs : dissolveStartMs + titleExitMs;
}

PlayerEffectTransition::TitlePose PlayerEffectTransition::titlePose(int ms) const
{
    const QPointF center(width() / 2.0, height() / 2.0);
    const qreal fit = titleFit();
    if (m_leftToRight && ms <= dockStartMs) {
        const qreal enter = qMin(qreal(1), qreal(ms) / titleArrivalMs);
        const qreal arrival = 1 - (1 - enter) * (1 - enter);
        return {center, fit * (0.86 + 0.14 * arrival), arrival};
    }
    if (!m_button.widget || (!m_leftToRight && ms >= titleFlightMs))
        return {center, fit, 1};

    
    const auto *button = m_button.widget.data();
    const QRectF artwork = m_button.artworkRect();
    const QPointF anchor = mapFromGlobal(button->mapToGlobal(artwork.center()));
    const qreal t = qBound(qreal(0), (m_leftToRight ? qreal(ms - dockStartMs)
                                                    : qreal(titleFlightMs - ms)) / titleFlightMs, qreal(1));
    const qreal travel = t * t * (3 - 2 * t);
    QPointF position = center + (anchor - center) * travel;
    position.ry() -= std::abs(anchor.y() - center.y()) * 0.48 * travel * (1 - travel);
    const qreal buttonFit = qMin(artwork.width() / m_title.bounds.width(),
                                 artwork.height() / m_title.bounds.height());
    const qreal opacity = qMin(qreal(1), (1 - t) / 0.16);
    return {position, fit + (buttonFit - fit) * travel, opacity};
}

QRect PlayerEffectTransition::titleDamage(int ms) const
{
    if (m_title.bounds.isEmpty() || ms >= titleEndMs()) return {};
    QRectF ink = m_title.bounds.adjusted(-4, -4, 4, 6);
    const QPointF origin = m_title.bounds.center();
    if (!m_leftToRight && ms >= dissolveStartMs) {
        const qreal erosion = qMin(qreal(1), qreal(ms - dissolveStartMs) / titleErosionMs);
        const qreal zoom = 1 + titleExpansion * erosion;
        ink = erosion >= 1 ? m_grainBounds :
            QRectF(origin + (ink.topLeft() - origin) * zoom, ink.size() * zoom).united(m_grainBounds);
        if (ink.isEmpty()) return {};
    }
    const auto pose = titlePose(ms);
    return QRectF(pose.center + (ink.topLeft() - origin) * pose.scale, ink.size() * pose.scale)
        .adjusted(-1, -1, 1, 1).toAlignedRect();
}

QRectF PlayerEffectTransition::WaveBand::visibleRect() const
{
    return QRectF(qMin(leadingEdge, leadingEdge + span), 0, std::abs(span), clip.height()).intersected(clip);
}

PlayerEffectTransition::WaveBands PlayerEffectTransition::waveBands(int elapsedMs) const
{
    WaveBands bands{};
    if (elapsedMs < waveStartMs()) return bands;
    const qreal t = qBound(qreal(0), qreal(elapsedMs - waveStartMs()) / waveDurationMs(), qreal(1));
    const qreal progress = t * t * (3 - 2 * t);
    const qreal swell = 4 * progress * (1 - progress);
    const qreal wake = qMin(featherWidth(), width() * 0.18);
    const qreal mainWidth = wake * (0.86 + 0.34 * swell - 0.34 * progress);
    const qreal gap = wake * (0.58 + 0.75 * swell);
    const qreal echoWidth = wake * (0.22 + 0.18 * (1 - progress) + 0.18 * swell);
    const qreal distance = (width() + gap + echoWidth) * progress;
    qreal mainFront = m_leftToRight ? distance : width() - distance;
    const qreal behind = m_leftToRight ? -1 : 1;
    if (m_initialCoverage != (m_leftToRight ? 0.0 : 1.0)) {
        
        const qreal start = width() * m_initialCoverage - behind * mainWidth * crestPhase;
        mainFront += (start - (m_leftToRight ? 0 : width())) * (1 - progress);
    }
    const QRectF viewport(rect());
    bands[0] = {mainFront, behind * mainWidth, viewport, 1, progress * progress};
    bands[1] = {mainFront + behind * gap, behind * echoWidth, viewport, 0.50 * swell, progress};
    return bands;
}

QRegion PlayerEffectTransition::transitionDamage(int previousMs, int nextMs) const
{
    QRegion damage;
    for (int ms : {previousMs, nextMs}) {
        for (const auto &band : waveBands(ms)) {
            const QRectF visible = band.visibleRect();
            if (!visible.isEmpty())
                damage += visible.adjusted(-1, -1, 1, 1).toAlignedRect();
        }
    }
    return damage.intersected(rect());
}

void PlayerEffectTransition::updateGrains()
{
    m_grains.clear();
    m_grainBounds = {};
    const int exitAgeMs = m_elapsedMs - dissolveStartMs;
    if (m_leftToRight || exitAgeMs <= 0 || exitAgeMs >= titleExitMs) return;
    m_grains.reserve(m_title.particles.size());
    for (const auto &particle : std::as_const(m_title.particles)) {
        const qreal age = (exitAgeMs - particle.release * titleErosionMs) / particleFlightMs;
        if (age < 0 || age >= 1) continue;
        const qreal gust = age * (0.38 + 0.62 * age);
        const qreal curl = particle.flutter * std::sin(tau * 0.5 * age) * std::sin(particle.phase + tau * age);
        const QPointF position = particle.origin + QPointF(particle.drift.x() * gust, particle.drift.y() * age + curl);
        const qreal radius = particle.size * (1 - 0.72 * age);
        const QRectF bounds(position - QPointF(radius, radius), QSizeF(2 * radius, 2 * radius));
        m_grains.append(Grain{bounds, 1 - age * age * (3 - 2 * age)});
        m_grainBounds |= bounds;
    }
}

void PlayerEffectTransition::paintTitle(QPainter &painter) const
{
    if (m_title.bounds.isEmpty() || m_elapsedMs >= titleEndMs()) return;
    const auto pose = titlePose(m_elapsedMs);
    const int exitAgeMs = m_leftToRight ? 0 : qMax(0, m_elapsedMs - dissolveStartMs);
    const qreal erosion = qMin(qreal(1), qreal(exitAgeMs) / titleErosionMs);
    painter.save();
    painter.translate(pose.center);
    painter.scale(pose.scale, pose.scale);
    if (erosion < 1) {
        painter.save();
        const qreal zoom = 1 + titleExpansion * erosion;
        painter.scale(zoom, zoom);
        painter.translate(-m_title.bounds.center());
        painter.setOpacity(pose.opacity);
        if (erosion > 0)
            painter.setClipPath(m_title.erosionMask.translated(0, -erosion * m_title.erosionTravel), Qt::IntersectClip);
        paintTitleInk(painter);
        painter.restore();
    }
    if (exitAgeMs > 0) {
        painter.translate(-m_title.bounds.center());
        painter.setPen(Qt::NoPen);
        painter.setBrush(m_titleColor.isValid() ? m_titleColor : QColor(Qt::white));
        for (const auto &grain : m_grains) {
            painter.setOpacity(grain.opacity);
            painter.drawEllipse(grain.bounds);
        }
    }
    painter.restore();
}

void PlayerEffectTransition::paintTitleBase(QPainter &painter) const
{
    const auto highlight = m_titleColor.isValid() ? m_titleColor : QColor(Qt::white);
    const auto silver = highlight.darker(135);
    auto shadow = m_veilColor.isValid() ? m_veilColor : QColor(Qt::black);
    shadow.setAlphaF(0.78);
    painter.fillPath(m_title.shadowStroke, shadow);

    QLinearGradient letters(m_title.bounds.topLeft(), m_title.bounds.bottomLeft());
    letters.setColorAt(0, highlight);
    letters.setColorAt(0.42, highlight.darker(114));
    letters.setColorAt(0.58, silver);
    letters.setColorAt(1, highlight.darker(108));
    painter.fillPath(m_title.outline, letters);
}

PlayerEffectTransition::TitleLight PlayerEffectTransition::titleLight() const
{
    const qreal progress = m_leftToRight ? qBound(qreal(0), qreal(m_elapsedMs - titleGlintStartMs) /
        (titleGlintEndMs - titleGlintStartMs), qreal(1)) : 0;
    const qreal rise = qBound(qreal(0), (progress - 0.78) / 0.22, qreal(1));
    const qreal t = qBound(qreal(0), qreal(m_elapsedMs - titleGlintEndMs) / reflectionSettleMs, qreal(1));
    const qreal settle = 1 - (1 - t) * (1 - t) * (1 - t);
    const qreal h = m_title.bounds.height();
    const qreal halfBand = qMin(h * 0.80, m_title.bounds.width() * 0.25);
    const qreal margin = 1.2 * halfBand + 0.18 * h;
    const qreal x = m_title.bounds.left() - margin + (m_title.bounds.width() + 2 * margin) * progress;
    const QPointF center(x, m_title.bounds.center().y());
    const qreal y = m_title.bounds.top() + 0.34 * h;
    return {progress, rise * rise * (3 - 2 * rise), 0.36 + 0.18 * settle, halfBand, center,
            QPointF(x + 0.36 * (y - center.y()) + 0.36 * halfBand, y)};
}

void PlayerEffectTransition::paintTitleInk(QPainter &painter) const
{
    paintTitleBase(painter);
    const auto highlight = m_titleColor.isValid() ? m_titleColor : QColor(Qt::white);
    const auto silver = highlight.darker(135);
    auto shadow = m_veilColor.isValid() ? m_veilColor : QColor(Qt::black);
    const auto [glintProgress, reflection, ridge, halfBand, center, reflectionCenter] = titleLight();

    if (reflection > 0) {
        const qreal h = m_title.bounds.height();
        const QPointF start(m_title.bounds.center().x(), m_title.bounds.top());
        QLinearGradient metal(start, start + QPointF(h * 0.12, h));
        const QColor polish = highlight.lighter(120);
        metal.setColorAt(0, silver);
        metal.setColorAt(ridge - 0.14, highlight);
        metal.setColorAt(ridge - 0.035, polish);
        metal.setColorAt(ridge, polish);
        metal.setColorAt(ridge + 0.035, highlight.darker(215));
        metal.setColorAt(1, silver);
        painter.save();
        painter.setOpacity(painter.opacity() * reflection);
        painter.fillPath(m_title.outline, metal);
        painter.fillPath(m_title.litEdge, polish);
        painter.restore();
    }
    if (glintProgress > 0 && glintProgress < 1) {
        const QPointF slant(halfBand, -0.36 * halfBand);
        const auto peak = highlight.lighter(130);
        shadow.setAlphaF(0.58);
        QLinearGradient face(center - slant, center + slant);
        face.setColorAt(0, Qt::transparent);
        face.setColorAt(0.30, silver);
        face.setColorAt(0.44, peak);
        face.setColorAt(0.57, peak);
        face.setColorAt(0.65, shadow);
        face.setColorAt(1, Qt::transparent);
        painter.fillPath(m_title.outline, face);

        
        
        QRadialGradient edge(reflectionCenter, halfBand * 0.74);
        edge.setColorAt(0, peak);
        edge.setColorAt(0.48, peak);
        edge.setColorAt(1, Qt::transparent);
        painter.save();
        painter.setOpacity(painter.opacity() * 0.32);
        painter.fillPath(m_title.glintStroke, edge);
        painter.restore();
        painter.fillPath(m_title.litEdge, edge);
    }
}

bool PlayerEffectTransition::prepareTitleLayer(Layer &layer, const QRect &pixels, qreal dpr)
{
    
    
    const auto pose = titlePose(m_elapsedMs);
    const qreal scale = pose.scale * dpr;
    if (scale <= 0 || pixels.width() > 4096 || pixels.height() > 4096) return false;
    if (m_titleAtlas.isNull()) {
        m_titleAtlas = QImage(pixels.size() * 2, QImage::Format_RGBA8888_Premultiplied);
        if (m_titleAtlas.isNull()) return false;
        m_rasterPixels += m_titleAtlas.sizeInBytes() / 4;
        m_titleAtlas.fill(Qt::transparent);
        QPainter p(&m_titleAtlas);
        p.setRenderHint(QPainter::Antialiasing);
        for (int i = 0; i < 4; ++i) {
            p.save();
            p.translate((i % 2) * pixels.width(), (i / 2) * pixels.height());
            p.setClipRect(QRect(QPoint(), pixels.size()));
            p.translate(pose.center * dpr - pixels.topLeft());
            p.scale(scale, scale);
            p.translate(-m_title.bounds.center());
            if (i == 0) paintTitleBase(p);
            else if (i == 1) p.fillPath(m_title.outline, Qt::white);
            else if (i == 2) p.fillPath(m_title.litEdge, Qt::white);
            else p.fillPath(m_title.glintStroke, Qt::white);
            p.restore();
        }
    }
    const auto light = titleLight();
    const auto highlight = m_titleColor.isValid() ? m_titleColor : QColor(Qt::white);
    const auto shadow = m_veilColor.isValid() ? m_veilColor : QColor(Qt::black);
    const QPointF center = pose.center * dpr;
    const QPointF glint = center + (light.center - m_title.bounds.center()) * scale;
    const QPointF edge = center + (light.reflectionCenter - m_title.bounds.center()) * scale;
    auto &w = m_titleDraw.values;
    m_titleDraw.clip = pixels;
    w[0] = QVector4D(pixels.x(), pixels.y(), qRound(height() * dpr), -1);
    w[1] = QVector4D(1.0 / pixels.width(), 1.0 / pixels.height(), light.reflection, light.ridge);
    w[2] = QVector4D(center.x(), center.y(), m_title.bounds.height() * scale, light.halfBand * scale);
    w[3] = QVector4D(glint.x(), glint.y(), edge.x(), edge.y());
    const QColor colors[]{highlight, highlight.darker(135), highlight.lighter(120),
                          highlight.darker(215), highlight.lighter(130), shadow};
    for (int i = 0; i < 6; ++i)
        w[4 + i] = QVector4D(colors[i].redF(), colors[i].greenF(), colors[i].blueF(), 1);
    w[9] *= 0.58f;
    w[10] = QVector4D(light.progress, 0, 0, 0);
    layer.pixels = m_titleAtlas;
    layer.draws = std::span<const PlayerEffectShader::Draw>(&m_titleDraw, 1);
    ++m_gpuTitlePaints;
    return true;
}

void PlayerEffectTransition::paintWaveRefraction(QPainter &painter, const QRectF &video, const WaveBand &band,
                                                qreal opacity) const
{
    
    
    const qreal sourceScale = m_backdrop.width() / video.width();
    const int segments = int(m_waveDisplacement.size()) - 1;
    const qreal stripWidth = band.span / segments;
    qreal x = band.leadingEdge;
    qreal sample = (x - video.left()) * sourceScale;
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (int i = 1; i <= segments; ++i) {
        const qreal nextX = band.leadingEdge + i * stripWidth;
        const qreal nextSample = (nextX - video.left() + band.span * m_waveDisplacement[i]) * sourceScale;
        const qreal phase = (i - 0.5) / segments;
        const qreal strength = qMin(qreal(1), phase / crestPhase) * (1 - phase);
        const QRectF dst(qMin(x, nextX), video.top(), std::abs(stripWidth), video.height());
        const QRectF src(qMin(sample, nextSample), 0, std::abs(nextSample - sample), m_backdrop.height());
        painter.setOpacity(opacity * strength);
        painter.drawPixmap(dst, m_backdrop, src);
        x = nextX;
        sample = nextSample;
    }
}

QRectF PlayerEffectTransition::WaveBand::glintRect(int index, qreal age) const
{
    const qreal phase = age * 3.2 + index * 2.3;
    const qreal position = 0.15 + index * 0.34 + 0.12 * std::sin(phase);
    const qreal along = clip.height() * (position + (0.54 - position) * settling);
    const qreal ry = clip.height() * (0.19 + 0.05 * std::cos(phase)) * (1 - 0.78 * settling);
    const qreal rx = qMax(qreal(1), std::abs(span) * 0.038);
    const qreal ridge = index == 1 ? crestPhase + ripplePeriod : crestPhase;
    return QRectF(leadingEdge + ridge * span - rx, along - ry, 2 * rx, 2 * ry);
}

void PlayerEffectTransition::prepareWaveDraw(std::size_t index, const WaveBand &band, const QRectF &video,
                                            qreal age, qreal light, qreal surface, qreal dpr)
{
    auto &draw = m_waveDraws[index];
    const QRectF visible = band.visibleRect();
    draw.clip = QRectF(visible.topLeft() * dpr, visible.size() * dpr).toAlignedRect();
    auto &w = draw.values;
    const qreal span = band.span * dpr;
    w[0] = QVector4D(band.leadingEdge * dpr, 1 / span, qRound(height() * dpr), std::abs(span));
    w[1] = QVector4D(video.left() * dpr, video.top() * dpr, 1 / (video.width() * dpr), 1 / (video.height() * dpr));
    w[2] = QVector4D(surface, light, surface * backdropArrival(), crestPhase);
    const QColor reflection = m_titleColor.isValid() ? m_titleColor : QColor(Qt::white);
    const QColor shadow = m_veilColor.isValid() ? m_veilColor : QColor(Qt::black);
    w[3] = QVector4D(reflection.redF(), reflection.greenF(), reflection.blueF(), crestPhase + ripplePeriod);
    w[4] = QVector4D(shadow.redF(), shadow.greenF(), shadow.blueF(), 0);
    for (int i = 0; i < 3; ++i) {
        const QRectF rect = band.glintRect(i, age);
        w[5 + i] = QVector4D(rect.center().x() * dpr, rect.center().y() * dpr,
                             2 / (rect.width() * dpr), 2 / (rect.height() * dpr));
    }
}

void PlayerEffectTransition::paintWaves(QPainter *raster, const WaveBands &bands, qreal opacity, qreal dpr)
{
    if (m_elapsedMs < waveStartMs() || size().isEmpty() || opacity <= 0) return;
    if (bands[0].visibleRect().isEmpty() && bands[1].visibleRect().isEmpty()) return;
    QElapsedTimer timer;
    timer.start();
    const int now = int(m_paintClock.elapsed());
    if (m_waveStats.lastPaintMs >= 0)
        m_waveStats.maxGapMs = qMax(m_waveStats.maxGapMs, now - m_waveStats.lastPaintMs);
    m_waveStats.lastPaintMs = now;
    ++m_waveStats.paints;
    if (!raster) ++m_waveStats.gpuPaints;
    const QRectF video = m_backdrop.isNull() ? QRectF() : backdropRect(QRectF(rect()).center());
    const qreal age = qreal(m_elapsedMs - waveStartMs()) / waveDurationMs();
    QLinearGradient relief(0, 0, 1, 0);
    QRadialGradient glint(QPointF(), 1);
    if (raster) {
        const QColor reflection = m_titleColor.isValid() ? m_titleColor : QColor(Qt::white);
        const QColor shadow = m_veilColor.isValid() ? m_veilColor : QColor(Qt::black);

        
        
        relief.setCoordinateMode(QGradient::ObjectBoundingMode);
        QColor light = reflection;
        QColor dark = shadow;
        relief.setColorAt(0, Qt::transparent);
        dark.setAlpha(40);
        relief.setColorAt(0.22, dark);
        light.setAlpha(92);
        relief.setColorAt(crestPhase, light);
        light.setAlpha(18);
        relief.setColorAt(0.35, light);
        dark.setAlpha(46);
        relief.setColorAt(0.43, dark);
        relief.setColorAt(0.52, Qt::transparent);
        light.setAlpha(31);
        relief.setColorAt(crestPhase + ripplePeriod, light);
        relief.setColorAt(0.70, Qt::transparent);
        relief.setColorAt(1, Qt::transparent);

        light.setAlpha(155);
        glint.setColorAt(0, light);
        light.setAlpha(48);
        glint.setColorAt(0.43, light);
        light.setAlpha(0);
        glint.setColorAt(1, light);
    }

    for (std::size_t index = 0; index < bands.size(); ++index) {
        const auto &band = bands[index];
        m_waveDraws[index].clip = {};
        const QRectF visible = band.visibleRect();
        if (visible.isEmpty()) continue;
        const qreal lightOpacity = opacity * band.strength;
        const qreal surfaceOpacity = lightOpacity * (1 - 0.88 * band.settling);
        const qreal refraction = surfaceOpacity * backdropArrival();
        if (visible.intersects(video) && refraction > 0) {
            if (index == 0) ++m_waveStats.refracted;
            else ++m_waveStats.echoRefracted;
        }
        if (!raster) {
            prepareWaveDraw(index, band, video, age, lightOpacity, surfaceOpacity, dpr);
            continue;
        }
        QPainter &painter = *raster;
        painter.save();
        painter.setClipRect(visible, Qt::IntersectClip);
        if (visible.intersects(video)) {
            painter.save();
            painter.setClipRect(video, Qt::IntersectClip);
            if (refraction > 0) paintWaveRefraction(painter, video, band, refraction);
            painter.restore();
        }
        painter.translate(band.leadingEdge, 0);
        painter.scale(band.span < 0 ? -1 : 1, 1);
        const qreal thickness = std::abs(band.span);
        const qreal length = visible.height();
        painter.setOpacity(surfaceOpacity);
        painter.fillRect(QRectF(0, 0, thickness, length), relief);
        painter.restore();

        
        painter.save();
        painter.setClipRect(visible, Qt::IntersectClip);
        for (int i = 0; i < 3; ++i) {
            const QRectF spot = band.glintRect(i, age);
            painter.save();
            painter.setOpacity(lightOpacity * (i == 1 ? 0.42 : 1.0));
            painter.translate(spot.center());
            painter.scale(spot.width() / 2, spot.height() / 2);
            painter.fillRect(QRectF(-1, -1, 2, 2), glint);
            painter.restore();
        }
        painter.restore();
    }
    m_waveStats.rasterNs += timer.nsecsElapsed();
}

qreal PlayerEffectTransition::waveOpacity() const
{
    const qreal entering = qBound(qreal(0), qreal(m_elapsedMs - waveStartMs()) / fadeInMs, qreal(1));
    const qreal leaving = qBound(qreal(0), qreal(m_animation.duration() - m_elapsedMs) / fadeOutMs, qreal(1));
    return entering * entering * (3 - 2 * entering) * leaving * leaving * (3 - 2 * leaving);
}

void PlayerEffectTransition::recordPaint()
{
    const int now = int(m_paintClock.elapsed());
    if (m_paintCount) {
        const int interval = now - m_lastPaintMs;
        if (interval > m_longestGapMs) {
            m_longestGapMs = interval;
            m_longestGapEndMs = now;
        }
        if (interval > 32) ++m_slowPaintIntervals;
    }
    ++m_paintCount;
    m_lastPaintMs = now;
}

const PlayerEffectTransition::Layers &PlayerEffectTransition::renderLayers(qreal dpr, bool gpuEffects)
{
    if (m_layerTimeMs == m_elapsedMs && m_layerSize == size() && m_layerDpr == dpr &&
        m_layerGpuEffects == gpuEffects) return m_layers;
    const bool sameGrid = m_layerSize == size() && m_layerDpr == dpr;
    if (!sameGrid) m_titleAtlas = {};
    
    
    const bool holdTitle = sameGrid && !m_leftToRight && m_layerTimeMs >= titleFlightMs &&
                           m_elapsedMs < dissolveStartMs && !m_layers[1].pixels.isNull();
    m_layerGpuEffects = gpuEffects;
    m_layerTimeMs = m_elapsedMs;
    m_layerSize = size();
    m_layerDpr = dpr;
    recordPaint();
    QElapsedTimer timer;
    timer.start();
    const auto bands = waveBands(m_elapsedMs);
    const qreal opacity = waveOpacity();
    
    
    const QRectF water = bands[0].visibleRect().united(bands[1].visibleRect());
    for (std::size_t i = 0; i < m_layers.size(); ++i) {
        if (i == 1 && holdTitle) continue;
        auto &layer = m_layers[i];
        layer = {};
        const QRectF area = i == 0 ? water : QRectF(titleDamage(m_elapsedMs));
        if (area.isEmpty() || (i == 0 && opacity <= 0)) continue;
        if (i == 0 && gpuEffects && !m_waveSample.isNull() && !m_backdrop.isNull()) {
            layer.pixels = m_waveSample;
            layer.draws = m_waveDraws;
            paintWaves(nullptr, bands, opacity, dpr);
            continue;
        }
        const QRectF clipped = area.adjusted(-1, -1, 1, 1).intersected(QRectF(rect()));
        if (clipped.isEmpty()) continue;
        const QRect pixels = QRectF(clipped.topLeft() * dpr, clipped.size() * dpr).toAlignedRect();
        if (i == 1 && gpuEffects && m_leftToRight && m_elapsedMs >= titleGlintStartMs &&
            m_elapsedMs <= dockStartMs && prepareTitleLayer(layer, pixels, dpr)) continue;
        const qsizetype bytes = qsizetype(pixels.width()) * pixels.height() * 4;
        auto &storage = m_storage[i];
        if (storage.size() < bytes) storage.resize(bytes);
        layer.origin = pixels.topLeft();
        constexpr auto format = Q_BYTE_ORDER == Q_LITTLE_ENDIAN
            ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGBA8888_Premultiplied;
        layer.pixels = QImage(reinterpret_cast<uchar *>(storage.data()), pixels.width(), pixels.height(), format);
        layer.pixels.fill(Qt::transparent);
        QPainter painter(&layer.pixels);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.translate(-layer.origin);
        painter.scale(dpr, dpr);
        if (i == 0) paintWaves(&painter, bands, opacity, dpr);
        else paintTitle(painter);
        m_rasterPixels += bytes / 4;
    }
    const qint64 ns = timer.nsecsElapsed();
    m_rasterNs += ns;
    m_maxRasterNs = qMax(m_maxRasterNs, ns);
    if (m_paintCount == 1)
        qDebug() << "[PlayerEffectTransition] First paint | start to paint (ms):" << m_lastPaintMs
                 << "| draw (ms):" << ns / 1e6;
    return m_layers;
}

void PlayerEffectTransition::paintEvent(QPaintEvent *)
{
    if (!isRunning() || !m_widgetFallback) return;
    recordPaint();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    paintWaves(&painter, waveBands(m_elapsedMs), waveOpacity(), devicePixelRatioF());
    paintTitle(painter);
}
