#pragma once

#include "playerinfodialog.h"

class MpvInfoDialog final : public PlayerInfoDialog
{
    Q_OBJECT
public:
    explicit MpvInfoDialog(QWidget *parent = nullptr);
};
