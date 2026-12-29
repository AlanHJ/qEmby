#include "detailbottominfowidget.h"
#include "detailtagbutton.h"
#include "elidedlabel.h"
#include "flowlayout.h"
#include "horizontalwidgetgallery.h"
#include "../utils/layoututils.h"
#include "../utils/mediaitemutils.h"
#include <QDesktopServices> 
#include <QDebug>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMargins>
#include <QPushButton>
#include <QShowEvent>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>


DetailBottomInfoWidget::DetailBottomInfoWidget(QWidget *parent)
    : QWidget(parent) {
  using Metrics = LayoutUtils::DetailSectionMetrics;
  auto *mainLayout = new QVBoxLayout(this);
  mainLayout->setContentsMargins(Metrics::HorizontalMargin, 0, Metrics::HorizontalMargin, 0);
  mainLayout->setSpacing(0);

  
  setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

  auto *tagsTitle = new QLabel(tr("Tags"), this);
  m_tagsBottomWidget = new QWidget(this);
  m_tagsBottomLayout = new FlowLayout(m_tagsBottomWidget, 0, Metrics::TagSpacing, Metrics::TagSpacing);

  auto *studiosTitle = new QLabel(tr("Studios"), this);
  m_studiosWidget = new QWidget(this);
  m_studiosLayout = new FlowLayout(m_studiosWidget, 0, Metrics::TagSpacing, Metrics::TagSpacing);

  
  auto *externalLinksTitle = new QLabel(tr("External Links"), this);
  m_externalLinksWidget = new QWidget(this);
  m_externalLinksLayout = new FlowLayout(m_externalLinksWidget, 0, Metrics::TagSpacing, Metrics::TagSpacing);

  auto *mediaInfoTitle = new QLabel(tr("Media Info"), this);

  m_fileInfoWidget = new QWidget(this);
  auto *fileInfoLayout = new QVBoxLayout(m_fileInfoWidget);
  fileInfoLayout->setContentsMargins(0, 0, 0, 0);
  fileInfoLayout->setSpacing(Metrics::InlineSpacing);

  m_filePathLabel = new QLabel(m_fileInfoWidget);
  m_filePathLabel->setObjectName("detail-filepath");
  m_filePathLabel->setWordWrap(true);
  m_filePathLabel->setTextInteractionFlags(Qt::TextBrowserInteraction);

  m_fileMetaLabel = new QLabel(m_fileInfoWidget);
  m_fileMetaLabel->setObjectName("detail-filemeta");

  fileInfoLayout->addWidget(m_filePathLabel);
  fileInfoLayout->addWidget(m_fileMetaLabel);

  m_mediaInfoGallery = new HorizontalWidgetGallery(this);
  m_mediaInfoGallery->setObjectName("detail-media-info-gallery");
  m_mediaInfoGallery->setSpacing(Metrics::ContentSpacing);

  m_tagsBottomWrapper = wrapMaxWidth(m_tagsBottomWidget, Metrics::TextMaxWidth);
  m_tagsSection = createSection(tagsTitle, {m_tagsBottomWrapper});
  mainLayout->addWidget(m_tagsSection);

  m_studiosWrapper = wrapMaxWidth(m_studiosWidget, Metrics::TextMaxWidth);
  m_studiosSection = createSection(studiosTitle, {m_studiosWrapper});
  mainLayout->addWidget(m_studiosSection);

  
  m_externalLinksWrapper = wrapMaxWidth(m_externalLinksWidget, Metrics::TextMaxWidth);
  m_externalLinksSection = createSection(externalLinksTitle, {m_externalLinksWrapper});
  mainLayout->addWidget(m_externalLinksSection);

  m_mediaInfoSection = createSection(mediaInfoTitle, {m_fileInfoWidget, m_mediaInfoGallery});
  mainLayout->addWidget(m_mediaInfoSection);

  auto watchFlowGeometry = [this](QWidget *widget, QWidget *wrapper) {
    if (widget)
      widget->installEventFilter(this);
    if (wrapper)
      wrapper->installEventFilter(this);
  };
  watchFlowGeometry(m_tagsBottomWidget, m_tagsBottomWrapper);
  watchFlowGeometry(m_studiosWidget, m_studiosWrapper);
  watchFlowGeometry(m_externalLinksWidget, m_externalLinksWrapper);

  clear();
}

QWidget *DetailBottomInfoWidget::createSection(QLabel *title, const QList<QWidget *> &contents) {
  auto *section = new QWidget(this);
  section->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  auto *sectionLayout = new QVBoxLayout(section);
  
  sectionLayout->setContentsMargins(0, LayoutUtils::DetailSectionMetrics::SectionSpacing, 0, 0);
  sectionLayout->setSpacing(LayoutUtils::DetailSectionMetrics::ContentSpacing);
  title->setObjectName("detail-section-title");
  sectionLayout->addWidget(title);
  for (QWidget *content : contents)
    sectionLayout->addWidget(content);
  return section;
}

QWidget *DetailBottomInfoWidget::wrapMaxWidth(QWidget *child, int maxW) {
  child->setMaximumWidth(maxW);
  child->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
  QWidget *wrapper = new QWidget(this);
  wrapper->setObjectName("detail-maxWidth-wrapper");
  wrapper->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
  auto *hl = new QHBoxLayout(wrapper);
  hl->setContentsMargins(0, 0, 0, 0);
  hl->setSpacing(0);
  hl->addWidget(child, 1);
  hl->addStretch(0);
  return wrapper;
}

void DetailBottomInfoWidget::setLeadingContentInset(int inset) {
  const int contentInset = qMax(0, inset);
  if (m_leadingContentInset != contentInset) {
    m_leadingContentInset = contentInset;
    qDebug() << "[DetailBottomInfoWidget] Leading spacing adjusted"
             << "previousContentInset=" << m_leadingContentInset
             << "topSpacing=" << LayoutUtils::DetailSectionMetrics::sectionTopSpacing(m_leadingContentInset);
  }
  updateSectionSpacing();
}

void DetailBottomInfoWidget::updateSectionSpacing() {
  bool firstVisible = true;
  for (QWidget *section : {m_tagsSection, m_studiosSection,
                           m_externalLinksSection, m_mediaInfoSection}) {
    if (section->isHidden())
      continue;
    const int topSpacing = LayoutUtils::DetailSectionMetrics::sectionTopSpacing(
        firstVisible ? m_leadingContentInset : 0);
    QLayout *sectionLayout = section->layout();
    if (sectionLayout->contentsMargins().top() != topSpacing)
      sectionLayout->setContentsMargins(0, topSpacing, 0, 0);
    firstVisible = false;
  }
}

void DetailBottomInfoWidget::clear() {
  m_localPathButton = nullptr;
  m_localPath.clear();
  clearLayout(m_tagsBottomLayout);
  clearLayout(m_studiosLayout);
  clearLayout(m_externalLinksLayout); 
  m_mediaInfoGallery->clear();

  m_tagsSection->hide();
  m_studiosSection->hide();
  m_externalLinksSection->hide();
  m_mediaInfoSection->hide();
  updateFlowLayoutHeights();
}

void DetailBottomInfoWidget::setLocalPathEnabled(bool enabled) {
  m_localPathEnabled = enabled;
  if (m_localPathButton)
    m_localPathButton->setEnabled(enabled);
}

void DetailBottomInfoWidget::setLocalPath(const QString &path) {
  if (path == m_localPath)
    return;

  m_localPath = path;
  qDebug() << "[DetailBottomInfoWidget] Local path link changed" << "mapped=" << !path.isEmpty();
  if (m_localPathButton) {
    m_externalLinksLayout->removeWidget(m_localPathButton);
    m_localPathButton->hide();
    m_localPathButton->deleteLater();
    m_localPathButton = nullptr;
  }
  if (!path.isEmpty()) {
    auto *button = new DetailTagButton(tr("Open Local Path"), m_externalLinksWidget);
    m_localPathButton = button;
    button->setToolTip(QDir::toNativeSeparators(path));
    button->setEnabled(m_localPathEnabled);
    connect(button, &QPushButton::clicked, this, &DetailBottomInfoWidget::openLocalPathRequested);
    m_externalLinksLayout->addWidget(button);
    button->show();
  }
  m_externalLinksSection->setVisible(m_externalLinksLayout->count() > 0);
  updateSectionSpacing();
  scheduleFlowLayoutHeightUpdate();
}

void DetailBottomInfoWidget::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  scheduleFlowLayoutHeightUpdate();
}

void DetailBottomInfoWidget::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  scheduleFlowLayoutHeightUpdate();
}

bool DetailBottomInfoWidget::eventFilter(QObject *watched, QEvent *event) {
  const bool watchesFlowGeometry =
      watched == m_tagsBottomWidget || watched == m_tagsBottomWrapper ||
      watched == m_studiosWidget || watched == m_studiosWrapper ||
      watched == m_externalLinksWidget ||
      watched == m_externalLinksWrapper;

  if (watchesFlowGeometry) {
    switch (event->type()) {
    case QEvent::LayoutRequest:
    case QEvent::Resize:
    case QEvent::Show:
      scheduleFlowLayoutHeightUpdate();
      break;
    default:
      break;
    }
  }

  return QWidget::eventFilter(watched, event);
}

void DetailBottomInfoWidget::scheduleFlowLayoutHeightUpdate() {
  if (m_flowLayoutHeightUpdatePending)
    return;

  m_flowLayoutHeightUpdatePending = true;
  QTimer::singleShot(0, this, [this]() {
    m_flowLayoutHeightUpdatePending = false;
    updateFlowLayoutHeights();
  });
}

int DetailBottomInfoWidget::resolveFlowLayoutWidth(QWidget *widget) const {
  if (!widget)
    return 0;

  const int maxWidth =
      widget->maximumWidth() < QWIDGETSIZE_MAX ? widget->maximumWidth() : 0;
  auto clampWidth = [maxWidth](int width) {
    if (maxWidth > 0)
      width = qMin(width, maxWidth);
    return qMax(0, width);
  };
  auto horizontalMargins = [this]() {
    if (QLayout *mainLayout = this->layout()) {
      const QMargins margins = mainLayout->contentsMargins();
      return margins.left() + margins.right();
    }
    return 0;
  };
  auto contentWidthFrom = [&horizontalMargins](const QWidget *source) {
    if (!source)
      return 0;
    return qMax(0, source->contentsRect().width() - horizontalMargins());
  };

  QWidget *wrapper = widget->parentWidget();
  const int wrapperWidth = wrapper ? wrapper->contentsRect().width() : 0;
  if (isVisible() && wrapper && wrapper->isVisible() && wrapperWidth > 0)
    return clampWidth(wrapperWidth);

  
  
  
  if (!isVisible() && maxWidth > 0) {
    const int parentContentWidth = contentWidthFrom(parentWidget());
    if (parentContentWidth > 160)
      return clampWidth(parentContentWidth);
    return maxWidth;
  }

  int targetWidth = contentWidthFrom(this);
  if (targetWidth <= 0 && parentWidget())
    targetWidth = contentWidthFrom(parentWidget());
  if (targetWidth <= 0)
    targetWidth = widget->width();
  if (targetWidth <= 0 && maxWidth > 0)
    targetWidth = maxWidth;

  return clampWidth(targetWidth);
}

void DetailBottomInfoWidget::updateFlowLayoutHeight(QWidget *widget,
                                                    FlowLayout *layout) {
  if (!widget || !layout)
    return;

  int targetHeight = 0;
  if (layout->count() > 0) {
    const int targetWidth = resolveFlowLayoutWidth(widget);

    if (targetWidth > 0) {
      targetHeight = layout->heightForWidth(targetWidth);
    }
  }

  if (widget->minimumHeight() != targetHeight) {
    widget->setMinimumHeight(targetHeight);
  }
  if (widget->maximumHeight() != targetHeight) {
    widget->setMaximumHeight(targetHeight);
  }

  if (QWidget *wrapper = widget->parentWidget()) {
    if (wrapper->minimumHeight() != targetHeight) {
      wrapper->setMinimumHeight(targetHeight);
    }
    if (wrapper->maximumHeight() != targetHeight) {
      wrapper->setMaximumHeight(targetHeight);
    }
  }
}

void DetailBottomInfoWidget::updateFlowLayoutHeights() {
  updateFlowLayoutHeight(m_tagsBottomWidget, m_tagsBottomLayout);
  updateFlowLayoutHeight(m_studiosWidget, m_studiosLayout);
  updateFlowLayoutHeight(m_externalLinksWidget, m_externalLinksLayout);
  updateGeometry();
}

void DetailBottomInfoWidget::clearLayout(QLayout *layout) {
  if (!layout)
    return;
  QLayoutItem *child;
  while ((child = layout->takeAt(0)) != nullptr) {
    if (child->widget()) {
      child->widget()->hide();
      child->widget()->setParent(nullptr);
      child->widget()->deleteLater();
    } else if (child->layout()) {
      clearLayout(child->layout());
    }
    delete child;
  }
}

QString DetailBottomInfoWidget::formatSize(long long bytes) {
  if (bytes < 1024)
    return QString::number(bytes) + " B";
  if (bytes < 1024 * 1024)
    return QString::number(bytes / 1024.0, 'f', 1) + " KB";
  if (bytes < 1024 * 1024 * 1024)
    return QString::number(bytes / 1048576.0, 'f', 1) + " MB";
  return QString::number(bytes / 1073741824.0, 'f', 1) + " GB";
}

void DetailBottomInfoWidget::addInfoRow(QGridLayout *layout, int &row,
                                        const QString &key,
                                        const QString &value) {
  if (value.trimmed().isEmpty())
    return;
  
  auto *keyLabel = new ElidedLabel();
  keyLabel->setObjectName("stream-info-key");
  keyLabel->setFixedWidth(76);
  keyLabel->setTextFormat(Qt::PlainText);
  keyLabel->setFullText(key);

  auto *valueLabel = new ElidedLabel();
  valueLabel->setObjectName("stream-info-value");
  valueLabel->setTextFormat(Qt::PlainText);
  valueLabel->setFullText(value);
  layout->addWidget(keyLabel, row, 0);
  layout->addWidget(valueLabel, row, 1);
  row++;
}

void DetailBottomInfoWidget::setInfo(const MediaItem &item,
                                     const QList<MediaSourceInfo> &sources) {
  clear();

  for (const QString &tag : item.tags) {
    if (tag.trimmed().isEmpty())
      continue;
    auto *btn = new DetailTagButton(tag, m_tagsBottomWidget);
    connect(btn, &QPushButton::clicked, this,
            [this, tag]() { Q_EMIT filterClicked("Tag", tag); });
    m_tagsBottomLayout->addWidget(btn);
  }
  m_tagsSection->setVisible(m_tagsBottomLayout->count() > 0);

  for (const auto &studio : item.studios) {
    if (studio.name.trimmed().isEmpty())
      continue;
    auto *btn = new DetailTagButton(studio.name, m_studiosWidget);
    connect(btn, &QPushButton::clicked, this,
            [this, name = studio.name]() { Q_EMIT filterClicked("Studio", name); });
    m_studiosLayout->addWidget(btn);
  }
  m_studiosSection->setVisible(m_studiosLayout->count() > 0);

  for (const auto &link : item.externalUrls) {
    if (link.name.trimmed().isEmpty() || link.url.trimmed().isEmpty())
      continue;
    auto *btn = new DetailTagButton(link.name, m_externalLinksWidget);
    connect(btn, &QPushButton::clicked, this,
            [link]() { QDesktopServices::openUrl(QUrl(link.url)); });
    m_externalLinksLayout->addWidget(btn);
  }
  m_externalLinksSection->setVisible(m_externalLinksLayout->count() > 0);

  updateFlowLayoutHeights();
  scheduleFlowLayoutHeightUpdate();

  if (sources.isEmpty()) {
    updateSectionSpacing();
    return;
  }

  const auto &source = sources.first();
  const QString actualPath = source.path.isEmpty()
      ? MediaItemUtils::recoveredPathText(item.path, item.mediaSources)
      : source.path;
  const QString filePath = QUrl::fromPercentEncoding(actualPath.toUtf8());
  m_filePathLabel->setText(filePath);
  m_filePathLabel->setVisible(!filePath.trimmed().isEmpty());

  QStringList metaParts;
  QString container =
      source.container.isEmpty() ? item.container : source.container;
  if (!container.isEmpty())
    metaParts << container.toUpper();

  long long size = source.size > 0 ? source.size : item.size;
  if (size > 0)
    metaParts << formatSize(size);
  if (!item.dateCreated.isEmpty())
    metaParts << tr("Added %1").arg(item.dateCreated);
  m_fileMetaLabel->setText(metaParts.join("  •  "));
  m_fileMetaLabel->setVisible(!metaParts.isEmpty());

  
  const bool hasFileInfo = !m_filePathLabel->isHidden() || !m_fileMetaLabel->isHidden();
  const bool hasStreams = !source.mediaStreams.isEmpty();
  m_fileInfoWidget->setVisible(hasFileInfo);
  m_mediaInfoGallery->setVisible(hasStreams);
  m_mediaInfoSection->setVisible(hasFileInfo || hasStreams);
  updateSectionSpacing();
  if (!hasStreams)
    return;

  for (const auto &stream : source.mediaStreams) {
    QWidget *card = new QWidget();
    card->setObjectName("stream-card");
    
    card->setFixedWidth(256);
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(14, 12, 14, 12);
    layout->setSpacing(10);
    layout->setAlignment(Qt::AlignTop);

    QString typeText = stream.type;
    if (typeText == "Video")
      typeText = tr("Video");
    else if (typeText == "Audio")
      typeText = tr("Audio");
    else if (typeText == "Subtitle")
      typeText = tr("Subtitle");

    QLabel *typeLabel = new QLabel(typeText, card);
    typeLabel->setObjectName("stream-type");
    layout->addWidget(typeLabel);

    QGridLayout *grid = new QGridLayout();
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(LayoutUtils::DetailSectionMetrics::ContentSpacing);
    grid->setVerticalSpacing(LayoutUtils::DetailSectionMetrics::InlineSpacing);
    int row = 0;

    addInfoRow(grid, row, tr("Title"), stream.displayTitle);
    addInfoRow(grid, row, tr("Codec"), stream.codec.toUpper());

    if (stream.type == "Video") {
      if (!stream.language.isEmpty())
        addInfoRow(grid, row, tr("Language"), stream.language);
      if (!stream.codecTag.isEmpty())
        addInfoRow(grid, row, tr("Codec Tag"), stream.codecTag);
      if (!stream.profile.isEmpty())
        addInfoRow(grid, row, tr("Profile"), stream.profile);
      if (stream.level > 0)
        addInfoRow(grid, row, tr("Level"), QString::number(stream.level));
      if (stream.width > 0 && stream.height > 0)
        addInfoRow(grid, row, tr("Resolution"),
                   QString("%1x%2").arg(stream.width).arg(stream.height));
      if (!stream.aspectRatio.isEmpty())
        addInfoRow(grid, row, tr("Aspect Ratio"), stream.aspectRatio);
      if (stream.isInterlaced)
        addInfoRow(grid, row, tr("Interlaced"), tr("Yes"));
      if (stream.realFrameRate > 0)
        addInfoRow(grid, row, tr("Framerate"),
                   QString::number(stream.realFrameRate, 'f', 2));
      if (stream.bitRate > 0)
        addInfoRow(grid, row, tr("Bitrate"),
                   QString("%1 kbps").arg(stream.bitRate / 1000));
      if (stream.bitDepth > 0)
        addInfoRow(grid, row, tr("Bit Depth"),
                   QString("%1 bit").arg(stream.bitDepth));
      if (!stream.pixelFormat.isEmpty())
        addInfoRow(grid, row, tr("Pixel Format"), stream.pixelFormat);
      if (stream.refFrames > 0)
        addInfoRow(grid, row, tr("Ref Frames"),
                   QString::number(stream.refFrames));
    } else if (stream.type == "Audio") {
      if (!stream.language.isEmpty())
        addInfoRow(grid, row, tr("Language"), stream.language);
      if (!stream.codecTag.isEmpty())
        addInfoRow(grid, row, tr("Codec Tag"), stream.codecTag);
      if (!stream.profile.isEmpty())
        addInfoRow(grid, row, tr("Profile"), stream.profile);
      if (!stream.channelLayout.isEmpty())
        addInfoRow(grid, row, tr("Layout"), stream.channelLayout);
      if (stream.channels > 0)
        addInfoRow(grid, row, tr("Channels"),
                   QString("%1 ch").arg(stream.channels));
      if (stream.bitRate > 0)
        addInfoRow(grid, row, tr("Bitrate"),
                   QString("%1 kbps").arg(stream.bitRate / 1000));
      if (stream.sampleRate > 0)
        addInfoRow(grid, row, tr("Sample Rate"),
                   QString("%1 Hz").arg(stream.sampleRate));
      if (stream.isDefault)
        addInfoRow(grid, row, tr("Default"), tr("Yes"));
    } else if (stream.type == "Subtitle") {
      QString displayLang = stream.displayLanguage.isEmpty()
                                ? stream.language
                                : stream.displayLanguage;
      if (!displayLang.isEmpty())
        addInfoRow(grid, row, tr("Language"), displayLang);
      if (stream.index >= 0)
        addInfoRow(grid, row, tr("Index"), QString::number(stream.index));
      if (stream.isDefault)
        addInfoRow(grid, row, tr("Default"), tr("Yes"));
      if (stream.isForced)
        addInfoRow(grid, row, tr("Forced"), tr("Yes"));
      if (stream.isHearingImpaired)
        addInfoRow(grid, row, tr("Hearing Impaired"), tr("Yes"));
      if (stream.isExternal)
        addInfoRow(grid, row, tr("External"), tr("Yes"));
      if (stream.isTextSubtitleStream)
        addInfoRow(grid, row, tr("Text Stream"), tr("Yes"));
      if (stream.supportsExternalStream)
        addInfoRow(grid, row, tr("Ext. Stream Supported"), tr("Yes"));
      if (stream.isExternalUrl)
        addInfoRow(grid, row, tr("External URL"), tr("Yes"));
      if (!stream.deliveryMethod.isEmpty())
        addInfoRow(grid, row, tr("Delivery Method"), stream.deliveryMethod);
      if (!stream.protocol.isEmpty() && stream.protocol != "None")
        addInfoRow(grid, row, tr("Protocol"), stream.protocol);
      if (!stream.extendedVideoType.isEmpty() &&
          stream.extendedVideoType != "None")
        addInfoRow(grid, row, tr("Ext. Video Type"), stream.extendedVideoType);
      if (!stream.extendedVideoSubType.isEmpty() &&
          stream.extendedVideoSubType != "None")
        addInfoRow(grid, row, tr("Ext. Video SubType"),
                   stream.extendedVideoSubType);
      if (stream.attachmentSize > 0)
        addInfoRow(grid, row, tr("Size"), formatSize(stream.attachmentSize));
      QFileInfo fi(stream.path);
      if (!stream.path.isEmpty())
        addInfoRow(grid, row, tr("Path"), fi.completeBaseName());
      if (!stream.deliveryUrl.isEmpty())
        addInfoRow(grid, row, tr("Delivery URL"), stream.deliveryUrl);
    }

    layout->addLayout(grid);
    m_mediaInfoGallery->addWidget(card);
  }
  m_mediaInfoGallery->adjustHeightToContent();
}
