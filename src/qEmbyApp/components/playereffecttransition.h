#pragma once

#include "../utils/playereffectshader.h"

#include <QByteArray>
#include <QColor>
#include <QElapsedTimer>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QIcon>
#include <QList>
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QRegion>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>
#include <array>
#include <span>

class QPainter;

class PlayerEffectTransition final : public QWidget
{
    Q_OBJECT
    Q_PROPERTY(QColor veilColor MEMBER m_veilColor)
    Q_PROPERTY(QColor titleColor MEMBER m_titleColor)

public:
    struct HudButton {
        QPointer<QPushButton> widget;
        QIcon idle;
        QIcon active;
        qreal lightProgress() const;
        QRectF artworkRect() const;
        void setLight(qreal progress) const;
    };
    explicit PlayerEffectTransition(QWidget *parent);
    void prepareTitle(const QString &title);
    void play(bool enabled, const HudButton &button, double initialCoverage);
    void advanceFromPresentation();
    bool isRunning() const { return m_paintClock.isValid(); }
    bool usesVideoSurface() const { return isRunning() && !m_widgetFallback; }
    void useWidgetFallback();
    struct Layer {
        QPoint origin;
        QImage pixels;
        std::span<const PlayerEffectShader::Draw> draws;
        bool usesShader() const { return !draws.empty(); }
        QSize textureSize(QSize current) const {
            if (usesShader()) return pixels.size();
            
            return current.expandedTo(QSize((pixels.width() + 127) / 128 * 128,
                                            (pixels.height() + 63) / 64 * 64));
        }
    };
    static constexpr std::size_t LayerCount = 2;
    using Layers = std::array<Layer, LayerCount>; 
    const Layers &renderLayers(qreal dpr, bool gpuEffects);
    bool targets(const QPushButton *button) const { return m_button.widget == button; }
    void stop();
    void setBackdrop(const QImage &sample);

signals:
    void coverageChanged(double fraction);
    void frameRequested();
    void backdropRequested();
    void finished();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    struct TitleParticle {
        QPointF origin;
        QPointF drift;
        qreal size;
        qreal release;
        qreal flutter;
        qreal phase;
    };
    struct TitleArtwork {
        QPainterPath outline;
        QPainterPath litEdge;
        QPainterPath shadowStroke;
        QPainterPath glintStroke;
        QPainterPath erosionMask;
        qreal erosionTravel = 0;
        QRectF bounds;
        QList<TitleParticle> particles;
        void prepareParticles();
    };
    struct Grain {
        QRectF bounds;
        qreal opacity;
    };
    QList<Grain> m_grains;
    QRectF m_grainBounds;
    void updateGrains();
    qreal titleFit() const;
    void advanceTo(int elapsedMs);
    struct TitlePose {
        QPointF center;
        qreal scale;
        qreal opacity;
    };
    TitlePose titlePose(int ms) const;
    int titleEndMs() const;
    QRect titleDamage(int ms) const;
    struct WaveBand {
        qreal leadingEdge = 0;
        qreal span = 0;
        QRectF clip;
        qreal strength = 1;
        qreal settling = 0;
        QRectF visibleRect() const;
        QRectF glintRect(int index, qreal age) const;
    };
    int waveStartMs() const;
    int waveDurationMs() const;
    using WaveBands = std::array<WaveBand, 2>;
    WaveBands waveBands(int elapsedMs) const;
    QRegion transitionDamage(int previousMs, int nextMs) const;
    qreal waveOpacity() const;
    void paintWaves(QPainter *painter, const WaveBands &bands, qreal opacity, qreal dpr);
    void prepareWaveDraw(std::size_t index, const WaveBand &band, const QRectF &video,
                         qreal age, qreal light, qreal surface, qreal dpr);
    void recordPaint();
    void paintWaveRefraction(QPainter &painter, const QRectF &video, const WaveBand &band,
                             qreal opacity) const;
    QRectF backdropRect(const QPointF &center) const;
    qreal backdropArrival() const;
    qreal featherWidth() const;
    void paintTitle(QPainter &painter) const;
    void paintTitleBase(QPainter &painter) const;
    struct TitleLight {
        qreal progress;
        qreal reflection;
        qreal ridge;
        qreal halfBand;
        QPointF center;
        QPointF reflectionCenter;
    };
    TitleLight titleLight() const;
    bool prepareTitleLayer(Layer &layer, const QRect &pixels, qreal dpr);
    QImage m_titleAtlas;
    PlayerEffectShader::Draw m_titleDraw;
    int m_gpuTitlePaints = 0;
    void paintTitleInk(QPainter &painter) const;

    bool m_leftToRight = true;
    double m_initialCoverage = 0;
    HudButton m_button;
    qreal m_buttonStartLight = 0;
    QRect m_lastTitleDamage;
    QVariantAnimation m_animation;
    QTimer m_nextFrame;
    int m_elapsedMs = 0;
    int m_lastPresentationMs = -1;
    int m_refreshIntervalMs = 16;
    int m_backdropArrivalMs = 0;
    QPixmap m_backdrop;
    QImage m_waveSample;
    std::array<PlayerEffectShader::Draw, 2> m_waveDraws;
    static constexpr std::size_t StripCount = PlayerEffectShader::StripCount;
    std::array<qreal, StripCount + 1> m_waveDisplacement;
    std::array<QByteArray, LayerCount> m_storage;
    Layers m_layers;
    bool m_widgetFallback = false;
    int m_layerTimeMs = -1;
    bool m_layerGpuEffects = false;
    QSize m_layerSize;
    qreal m_layerDpr = 0;
    qint64 m_rasterNs = 0;
    qint64 m_maxRasterNs = 0;
    qint64 m_rasterPixels = 0;
    struct WaveStats {
        int paints = 0;
        int gpuPaints = 0;
        int refracted = 0;
        int echoRefracted = 0;
        int lastPaintMs = -1;
        int maxGapMs = 0;
        qint64 rasterNs = 0;
    } m_waveStats;
    QFont m_artworkFont;
    QHash<QString, TitleArtwork> m_preparedTitles;
    TitleArtwork m_title;
    QElapsedTimer m_paintClock;
    int m_lastPaintMs = 0;
    int m_paintCount = 0;
    int m_longestGapMs = 0;
    int m_longestGapEndMs = 0;
    int m_slowPaintIntervals = 0;
    QColor m_veilColor;
    QColor m_titleColor;
};
