#include "process_tuning.h"

#include <windows.h>

namespace smartplayer::winutil {

void applyProcessTuning(unsigned long priorityClass) {
    if (priorityClass == REALTIME_PRIORITY_CLASS) priorityClass = HIGH_PRIORITY_CLASS;
    SetPriorityClass(GetCurrentProcess(), priorityClass);

    PROCESS_POWER_THROTTLING_STATE state{};
    state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    state.StateMask = 0; // controlo ligado e estado 0 = estrangulamento desligado
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state));
}

} // namespace smartplayer::winutil
