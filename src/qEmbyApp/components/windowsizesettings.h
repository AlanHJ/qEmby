#pragma once

#include <QWidget>
#include "../utils/windowplacement.h"

class WindowSizeSettings final : public QWidget
{
    Q_OBJECT
public:
    explicit WindowSizeSettings(WindowUtils::WindowRole role, QWidget *parent = nullptr);
};
