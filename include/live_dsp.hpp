#pragma once
#include "signal.hpp"
#include <deque>

struct TimingOutput {
    std::vector<IQ> symbols;
    std::vector<double> error, phase;
};

// Stateful boxcar matched filter and interpolating Gardner clock recovery.
// State survives USB buffer boundaries; reset only on a discontinuity/new session.
class TimingRecovery {
public:
    explicit TimingRecovery(std::size_t sps = 4);
    void reset(std::size_t sps);
    TimingOutput process(const std::vector<IQ>& input, std::vector<IQ>& matched);
private:
    std::size_t sps_ = 4;
    std::deque<IQ> taps_;
    IQ sum_ = {};
    std::vector<IQ> history_;
    double next_ = 8, omega_ = 4;
    std::uint64_t base_ = 0;
};

struct PacketResult {
    bool found = false;
    std::size_t start = 0;
    double score = 0, frequency_hz = 0;
    std::size_t bit_errors = 0, bit_count = 0;
    std::string text;
    std::vector<IQ> symbols;
};
PacketResult decode_window(const std::vector<IQ>& capture, const SignalFrame& frame, double sample_rate);
void spectrum(const std::vector<IQ>& samples, double sample_rate,
              std::vector<double>& frequency_khz, std::vector<double>& power_dbfs);
