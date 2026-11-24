#include "ui/stage_button.h"

namespace {
const char* roleName(StageButton::Role r) {
    switch (r) {
    case StageButton::Role::Chip: return "chip";
    case StageButton::Role::Go: return "go";
    case StageButton::Role::Plain: return "plain";
    case StageButton::Role::Stop: return "stop";
    case StageButton::Role::Panic: return "panic";
    }
    return "plain";
}
} // namespace

StageButton::StageButton(const QString& text, Role role, QWidget* parent) : QPushButton(text, parent), role_(role) {
    setProperty("role", roleName(role));
    setCheckable(role == Role::Chip);
    setCursor(Qt::PointingHandCursor);
    // Clicar nao rouba o foco: o Espaco continua a ser o GO do teclado, nunca "carregar no ultimo botao".
    setFocusPolicy(Qt::TabFocus);
    setMinimumHeight(role == Role::Chip ? 34 : (role == Role::Go || role == Role::Panic) ? 50 : 40);
}
