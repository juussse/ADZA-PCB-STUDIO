// SPDX-License-Identifier: MIT
// Panel de capas: visibilidad, función asignada, color, opacidad e información.
#pragma once

#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QTreeWidget;
class QTreeWidgetItem;

namespace adza::app {

class ProjectModel;

class LayerPanel : public QWidget {
    Q_OBJECT
public:
    explicit LayerPanel(ProjectModel *model, QWidget *parent = nullptr);

    int currentIndex() const;

signals:
    void currentLayerChanged(int index);

private:
    void rebuild();
    void refreshRow(int index);
    void showProperties(int index);
    void updateColorButton(const QColor &c);

    ProjectModel *model_;
    QTreeWidget *tree_;
    QComboBox *function_;
    QPushButton *color_;
    QSlider *opacity_;
    QLabel *info_;
    QWidget *props_;
    bool updating_ = false;
};

} // namespace adza::app
