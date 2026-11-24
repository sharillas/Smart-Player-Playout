#include "smartplayer/core/outputs_overview.h"

#include <algorithm>

namespace smartplayer {

namespace {
const protocol::DisplayInfo* findTarget(const std::vector<protocol::DisplayInfo>& displays, const Output& o) {
    if (!o.displayId.empty()) {
        for (const auto& d : displays)
            if (d.id == o.displayId) return &d;
        return nullptr;
    }
    for (const auto& d : displays)
        if (d.index == o.monitor) return &d;
    return nullptr;
}
} // namespace

OutputsOverview buildOutputsOverview(const std::vector<protocol::DisplayInfo>& displays,
                                     const std::vector<Output>& outputs,
                                     const std::vector<protocol::OutputStatus>& status, bool engineConnected) {
    OutputsOverview ov;
    ov.displays.reserve(displays.size());
    for (const auto& d : displays) {
        OverviewDisplay row;
        row.display = d;
        ov.displays.push_back(std::move(row));
    }
    for (const auto& o : outputs) {
        OverviewOutput row;
        row.id = o.id;
        row.name = o.name;
        row.type = o.type;
        row.enabled = o.enabled;
        const protocol::OutputStatus* st = nullptr;
        for (const auto& s : status)
            if (s.id == o.id) st = &s;
        if (st) {
            row.detail = st->detail;
            row.error = st->error;
        }
        row.active = engineConnected && o.enabled && st && st->ok;
        const protocol::DisplayInfo* target = o.type == OutputType::Display ? findTarget(displays, o) : nullptr;
        if (target) {
            row.display = *target;
            if (row.active) {
                for (auto& d : ov.displays) {
                    if (d.display.id != target->id) continue;
                    d.inUse = true;
                    d.outputNames.push_back(o.name);
                }
            }
        }
        ov.outputs.push_back(std::move(row));
    }
    return ov;
}

} // namespace smartplayer
