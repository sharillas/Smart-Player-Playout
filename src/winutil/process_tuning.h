#pragma once
// Prioridade e energia do processo: o motor e o watchdog nunca podem ser
// estrangulados pelo Windows (modo de eficiência / power throttling).

namespace smartplayer::winutil {

// `priorityClass` é um dos *_PRIORITY_CLASS do Windows (nunca REALTIME_PRIORITY_CLASS:
// pode deixar rato, teclado e o próprio watchdog sem tempo de CPU).
void applyProcessTuning(unsigned long priorityClass);

} // namespace smartplayer::winutil
