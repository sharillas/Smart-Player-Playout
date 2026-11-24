#include "hap_decoder.h"

#include <windows.h>

#include <algorithm>

namespace smartplayer {

HapDecoder::HapDecoder(int workers) {
    const int total = std::min(workers, kHapMaxWorkers);
    for (int i = 1; i < total; ++i) threads_.emplace_back([this] { workerLoop(); });
}

HapDecoder::~HapDecoder() {
    {
        std::lock_guard<std::mutex> lk(m_);
        stop_ = true;
    }
    cvWork_.notify_all();
    for (auto& t : threads_) t.join();
}

void HapDecoder::runJob(const Job& job) {
    for (;;) {
        const std::size_t i = next_.fetch_add(1);
        if (i >= job.total) return;
        if (!hapDecodeChunk(job.packet, job.size, *job.tex, i, job.dst, job.dstBytes)) failed_ = true;
        ++done_;
    }
}

void HapDecoder::workerLoop() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    unsigned seen = 0;
    std::unique_lock<std::mutex> lk(m_);
    for (;;) {
        cvWork_.wait(lk, [&] { return stop_ || gen_ != seen; });
        if (stop_) return;
        seen = gen_;
        ++active_;
        const Job job = job_;
        lk.unlock();
        runJob(job);
        lk.lock();
        --active_;
        cvDone_.notify_all();
    }
}

bool HapDecoder::decode(const std::uint8_t* packet, std::size_t size, int width, int height, VideoFrame& out,
                        std::string* error) {
    const HapParse parsed = parseHapFrame(packet, size, width, height);
    if (!parsed.ok) {
        if (error) *error = parsed.error;
        return false;
    }
    const HapTexture& tex = parsed.frame.texture;
    out.kind = VideoFrame::Kind::Hap;
    out.hapFormat = tex.format;
    out.width = width;
    out.height = height;
    out.hap.resize(tex.bytes);

    Job job;
    job.packet = packet;
    job.size = size;
    job.tex = &tex;
    job.dst = out.hap.data();
    job.dstBytes = out.hap.size();
    job.total = tex.chunks.size();

    if (threads_.empty() || job.total < 2) {
        for (std::size_t i = 0; i < job.total; ++i) {
            if (!hapDecodeChunk(packet, size, tex, i, job.dst, job.dstBytes)) {
                if (error) *error = "HAP chunk decompression failed";
                return false;
            }
        }
        return true;
    }

    {
        std::unique_lock<std::mutex> lk(m_);
        cvDone_.wait(lk, [&] { return active_ == 0; }); // nenhuma thread ainda no trabalho anterior
        job_ = job;
        next_ = 0;
        done_ = 0;
        failed_ = false;
        ++gen_;
    }
    cvWork_.notify_all();
    runJob(job); // quem chama tambem trabalha
    {
        std::unique_lock<std::mutex> lk(m_);
        cvDone_.wait(lk, [&] { return done_.load() >= job.total && active_ == 0; });
    }
    if (failed_) {
        if (error) *error = "HAP chunk decompression failed";
        return false;
    }
    return true;
}

} // namespace smartplayer
