#pragma once
// Ficheiros otimizados (spec codecs, seccao 7): identidade da fonte, nomes, pasta e qual ficheiro tocar.
// Portatil (sem Windows nem Qt). Nunca lanca. Os originais nunca se alteram: so se le.
#include "smartplayer/core/media_model.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace smartplayer {

// Bytes lidos do inicio e do fim da fonte para a impressao digital (a validar: ha fontes de 16 GB).
inline constexpr std::uint64_t kFingerprintBytes = 1024 * 1024;

struct SourceFingerprint {
    std::uint64_t size = 0;
    std::int64_t mtime = 0;           // segundos (so informativo: a decisao usa tamanho e hash)
    std::uint64_t headTailHash = 0;   // FNV-1a 64 do inicio e do fim (e do tamanho)
    bool ok = false;
};
// ok=false se nao for um ficheiro legivel.
SourceFingerprint fingerprintFile(const std::filesystem::path&);

struct OptimizedIdentity {
    SourceFingerprint source;
    std::string target;       // "hap", "hap_alpha", "hap_q", "h264_intra"
    std::string options;      // texto livre (ex. "chunks=4")
    std::string toolVersion;
    std::string machineKey;   // ver machineKey()
    std::uint64_t outputSize = 0;
};
std::string optimizedIdentityToJson(const OptimizedIdentity&);
// Lixo, vazio ou tipos errados dao source.ok=false.
OptimizedIdentity optimizedIdentityFromJson(const std::string&);

// "<nome>.<8 hex>.<alvo>.mov" sem caracteres proibidos no Windows.
std::string optimizedFileName(const std::string& sourceStem, const SourceFingerprint&, const std::string& target);
// <pasta do projeto>/optimized
std::filesystem::path optimizedDir(const std::filesystem::path& projectFile);
// "<ficheiro>.json" ao lado do otimizado
std::filesystem::path identityFileFor(const std::filesystem::path& optimizedFile);
// "<GPU em uso (ou a primeira)>|<threads da CPU>": quando muda, o ficheiro foi feito para outra maquina.
std::string machineKey(const MachineProfile&);

enum class OptimizedUse { None, Use, SourceChanged, FileMissing, FileChanged };
// Le a identidade do disco. Use so se a identidade e valida, o ficheiro existe com o tamanho gravado e a fonte
// tem o mesmo tamanho e hash. Caminhos em UTF-8.
OptimizedUse resolveOptimized(const std::string& sourcePath, const std::string& optimizedPath);
// O caminho a tocar: o otimizado com Use, senao o original. `why` recebe o resultado.
std::string playablePath(const std::string& sourcePath, const std::string& optimizedPath, OptimizedUse* why = nullptr);

} // namespace smartplayer
