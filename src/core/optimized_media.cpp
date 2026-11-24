#include "smartplayer/core/optimized_media.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

namespace smartplayer {
namespace {
namespace fs = std::filesystem;
using nlohmann::json;

fs::path fsPath(const std::string& utf8) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

constexpr std::uint64_t kFnvOffset = 1469598103934665603ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

std::uint64_t fnv(std::uint64_t h, const unsigned char* p, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) h = (h ^ p[i]) * kFnvPrime;
    return h;
}

bool readRange(std::ifstream& f, std::uint64_t offset, std::uint64_t count, std::uint64_t& h) {
    std::vector<unsigned char> buf(static_cast<std::size_t>(std::min<std::uint64_t>(count, 64 * 1024)));
    f.clear();
    f.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    while (count > 0) {
        const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(count, buf.size()));
        f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(want));
        const std::size_t got = static_cast<std::size_t>(f.gcount());
        if (got == 0) return false;
        h = fnv(h, buf.data(), got);
        count -= got;
    }
    return true;
}

std::string hex(std::uint64_t v) {
    char b[32];
    std::snprintf(b, sizeof(b), "%016llx", static_cast<unsigned long long>(v));
    return b;
}
bool parseHex(const std::string& s, std::uint64_t& out) {
    if (s.empty() || s.size() > 16) return false;
    std::uint64_t v = 0;
    for (const char c : s) {
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        v = (v << 4) | static_cast<std::uint64_t>(d);
    }
    out = v;
    return true;
}
std::string getStr(const json& j, const char* key) {
    const auto it = j.find(key);
    return (it != j.end() && it->is_string()) ? it->get<std::string>().substr(0, 256) : std::string();
}
} // namespace

SourceFingerprint fingerprintFile(const fs::path& path) {
    SourceFingerprint fp;
    try {
        std::error_code ec;
        if (!fs::is_regular_file(path, ec) || ec) return fp;
        const std::uint64_t size = fs::file_size(path, ec);
        if (ec) return fp;
        const auto t = fs::last_write_time(path, ec);
        std::ifstream f(path, std::ios::binary);
        if (!f) return fp;
        std::uint64_t h = fnv(kFnvOffset, reinterpret_cast<const unsigned char*>(&size), sizeof(size));
        if (size <= 2 * kFingerprintBytes) {
            if (size > 0 && !readRange(f, 0, size, h)) return fp;
        } else if (!readRange(f, 0, kFingerprintBytes, h) || !readRange(f, size - kFingerprintBytes, kFingerprintBytes, h)) {
            return fp;
        }
        fp.size = size;
        fp.mtime = ec ? 0 : std::chrono::duration_cast<std::chrono::seconds>(t.time_since_epoch()).count();
        fp.headTailHash = h == 0 ? 1 : h;
        fp.ok = true;
    } catch (...) {
        fp = SourceFingerprint{};
    }
    return fp;
}

std::string optimizedIdentityToJson(const OptimizedIdentity& id) {
    json j;
    j["source"] = {{"size", id.source.size}, {"mtime", id.source.mtime}, {"hash", hex(id.source.headTailHash)}};
    j["target"] = id.target;
    j["options"] = id.options;
    j["toolVersion"] = id.toolVersion;
    j["machineKey"] = id.machineKey;
    j["outputSize"] = id.outputSize;
    return j.dump(2);
}

OptimizedIdentity optimizedIdentityFromJson(const std::string& text) {
    OptimizedIdentity id;
    try {
        const json j = json::parse(text, nullptr, false);
        if (!j.is_object()) return id;
        const auto s = j.find("source");
        if (s == j.end() || !s->is_object()) return id;
        const auto size = s->find("size");
        const auto hash = s->find("hash");
        if (size == s->end() || !size->is_number_unsigned() || hash == s->end() || !hash->is_string()) return id;
        std::uint64_t h = 0;
        if (!parseHex(hash->get<std::string>(), h) || h == 0) return id;
        const auto mt = s->find("mtime");
        id.source.size = size->get<std::uint64_t>();
        id.source.mtime = (mt != s->end() && mt->is_number_integer()) ? mt->get<std::int64_t>() : 0;
        id.source.headTailHash = h;
        id.source.ok = true;
        id.target = getStr(j, "target");
        id.options = getStr(j, "options");
        id.toolVersion = getStr(j, "toolVersion");
        id.machineKey = getStr(j, "machineKey");
        const auto os = j.find("outputSize");
        if (os != j.end() && os->is_number_unsigned()) id.outputSize = os->get<std::uint64_t>();
    } catch (...) {
        return OptimizedIdentity{};
    }
    return id;
}

std::string optimizedFileName(const std::string& sourceStem, const SourceFingerprint& fp, const std::string& target) {
    std::string stem;
    for (const char c : sourceStem) {
        const unsigned char u = static_cast<unsigned char>(c);
        stem += (u < 0x20 || std::string("<>:\"/\\|?*").find(c) != std::string::npos) ? '_' : c;
        if (stem.size() >= 60) break;
    }
    while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.')) stem.pop_back();
    if (stem.empty()) stem = "clip";
    const std::uint32_t h8 = static_cast<std::uint32_t>(fp.headTailHash ^ (fp.headTailHash >> 32) ^ fp.size);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08x", static_cast<unsigned>(h8));
    std::string t;
    for (const char c : target) t += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
    return stem + "." + buf + "." + t + ".mov";
}

fs::path optimizedDir(const fs::path& projectFile) { return projectFile.parent_path() / "optimized"; }

fs::path identityFileFor(const fs::path& optimizedFile) {
    fs::path p = optimizedFile;
    p += ".json";
    return p;
}

std::string machineKey(const MachineProfile& m) {
    std::string gpu;
    for (const auto& g : m.gpus)
        if (g.inUse) {
            gpu = g.name;
            break;
        }
    if (gpu.empty() && !m.gpus.empty()) gpu = m.gpus.front().name;
    return gpu + "|" + std::to_string(m.cpuThreads);
}

OptimizedUse resolveOptimized(const std::string& sourcePath, const std::string& optimizedPath) {
    try {
        if (optimizedPath.empty()) return OptimizedUse::None;
        const fs::path opt = fsPath(optimizedPath);
        std::ifstream jf(identityFileFor(opt), std::ios::binary);
        if (!jf) return OptimizedUse::None;
        const std::string text((std::istreambuf_iterator<char>(jf)), std::istreambuf_iterator<char>());
        const OptimizedIdentity id = optimizedIdentityFromJson(text);
        if (!id.source.ok) return OptimizedUse::None;
        std::error_code ec;
        if (!fs::is_regular_file(opt, ec) || ec) return OptimizedUse::FileMissing;
        if (fs::file_size(opt, ec) != id.outputSize || ec) return OptimizedUse::FileChanged;
        const SourceFingerprint now = fingerprintFile(fsPath(sourcePath));
        if (!now.ok || now.size != id.source.size || now.headTailHash != id.source.headTailHash)
            return OptimizedUse::SourceChanged;
        return OptimizedUse::Use;
    } catch (...) {
        return OptimizedUse::None;
    }
}

std::string playablePath(const std::string& sourcePath, const std::string& optimizedPath, OptimizedUse* why) {
    const OptimizedUse u = resolveOptimized(sourcePath, optimizedPath);
    if (why) *why = u;
    return u == OptimizedUse::Use ? optimizedPath : sourcePath;
}

} // namespace smartplayer
