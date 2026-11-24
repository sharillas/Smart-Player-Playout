#include "ui/panic_button.h"

PanicButton::PanicButton(QWidget* parent) : StageButton(tr("PANIC"), Role::Panic, parent) {
    setToolTip(tr("Stops everything now and leaves the output black, as if starting from zero."));
    connect(this, &QPushButton::clicked, this, &PanicButton::panicRequested);
}
