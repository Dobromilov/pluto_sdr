#pragma once
#include "config.hpp"
#include "signal.hpp"
#include <atomic>
#include <cstdint>
#include <functional>

// Hooks are called on the SDR thread. The sample pointer is valid only during the call.
struct SdrHooks {
    std::atomic<bool>* stop = nullptr;
    std::function<void(const int16_t*, std::size_t, bool, long long)> samples;
    std::function<void(const std::string&)> status;
    std::function<void()> overflow;
    bool record_rx = true;
    std::string capture_path = "rx_samples.pcm";
};
int run_sdr(const config& cfg, const char* dev_addr,
            const std::vector<IQ>& tx_samples, const SdrHooks* hooks = nullptr);
