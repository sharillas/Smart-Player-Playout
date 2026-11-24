#pragma once
// Botao de palco: grande, plano e legivel a 2 m. O papel decide o aspeto (ver theme::styleSheet).

#include <QPushButton>

class StageButton : public QPushButton {
public:
    enum class Role { Chip, Go, Plain, Stop, Panic };

    StageButton(const QString& text, Role role, QWidget* parent = nullptr);
    Role role() const { return role_; }

private:
    Role role_;
};
