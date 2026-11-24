#include "smartplayer/core/autostart_task.h"

namespace smartplayer {

namespace {
std::string xmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out += c;
        }
    }
    return out;
}
} // namespace

std::string buildAutostartTaskXml(const std::string& exe, const std::string& arguments, AutostartTaskKind kind,
                                  const std::string& userId) {
    const std::string user = userId.empty() ? std::string() : "      <UserId>" + xmlEscape(userId) + "</UserId>\n";
    std::string trigger;
    if (kind == AutostartTaskKind::Logon) {
        trigger = "    <LogonTrigger>\n      <Enabled>true</Enabled>\n" + user + "      <Delay>PT15S</Delay>\n    </LogonTrigger>\n";
    } else {
        // Início fixo no passado: a tarefa repete de minuto a minuto desde sempre, sem depender do arranque.
        trigger =
            "    <TimeTrigger>\n"
            "      <Repetition>\n        <Interval>PT1M</Interval>\n        <StopAtDurationEnd>false</StopAtDurationEnd>\n      </Repetition>\n"
            "      <StartBoundary>2026-01-01T00:00:00</StartBoundary>\n      <Enabled>true</Enabled>\n"
            "    </TimeTrigger>\n";
    }
    const std::string description = kind == AutostartTaskKind::Logon
                                        ? "Smart Player: arranque ao iniciar sessao"
                                        : "Smart Player: guarda (levanta o motor se desaparecer)";
    return "<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\n"
           "  <RegistrationInfo>\n    <Description>" + xmlEscape(description) + "</Description>\n  </RegistrationInfo>\n"
           "  <Triggers>\n" + trigger + "  </Triggers>\n"
           "  <Principals>\n    <Principal id=\"Author\">\n      <LogonType>InteractiveToken</LogonType>\n"
           "      <RunLevel>LeastPrivilege</RunLevel>\n    </Principal>\n  </Principals>\n"
           "  <Settings>\n"
           "    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\n"
           "    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\n"
           "    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\n"
           "    <StartWhenAvailable>true</StartWhenAvailable>\n"
           "    <AllowStartOnDemand>true</AllowStartOnDemand>\n"
           "    <Enabled>true</Enabled>\n"
           "    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\n"
           "  </Settings>\n"
           "  <Actions Context=\"Author\">\n    <Exec>\n      <Command>" + xmlEscape(exe) + "</Command>\n"
           "      <Arguments>" + xmlEscape(arguments) + "</Arguments>\n    </Exec>\n  </Actions>\n"
           "</Task>\n";
}

} // namespace smartplayer
