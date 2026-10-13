// SPDX-License-Identifier: MIT
// Biblioteca de herramientas: fresas en V, fresas rectas, brocas y láser.
#pragma once

#include "machine/MachineProfile.h"
#include "tools/Tool.h"

#include <QDialog>

#include <vector>

class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTreeWidget;

namespace adza::app {

class ToolLibraryStore;

class ToolLibraryDialog : public QDialog {
    Q_OBJECT
public:
    ToolLibraryDialog(ToolLibraryStore *store, const machine::MachineProfile *machine, QWidget *parent = nullptr);

    const std::vector<tools::Tool> &tools() const { return lib_; }

signals:
    void librarySaved();

protected:
    void reject() override;

private:
    void rebuildTree(const std::string &selectId = {});
    void populate();
    void collect();
    void updateDerived();
    void setDirty(bool d = true);
    bool save();
    void addTool(tools::ToolType t);
    int indexOf(const std::string &id) const;

    ToolLibraryStore *store_;
    const machine::MachineProfile *machine_;
    std::vector<tools::Tool> lib_;
    int current_ = -1;
    bool dirty_ = false;
    bool loading_ = false;

    QTreeWidget *tree_;
    QWidget *editor_;
    QFormLayout *form_;
    QLabel *typeLabel_;
    QLineEdit *name_;
    QDoubleSpinBox *diameter_, *tip_, *angle_, *flute_, *depth_, *stepDown_, *feedXY_, *feedZ_, *rpm_, *overlap_,
        *power_;
    QSpinBox *passes_;
    QPlainTextEdit *notes_;
    QLabel *widthInfo_;
    QDoubleSpinBox *calcWidth_;
    QLabel *calcResult_;
    QWidget *calcRow_;
    QLabel *validation_;
    QPushButton *btnSave_;
};

} // namespace adza::app
