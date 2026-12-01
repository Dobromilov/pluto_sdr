#pragma once
#include <complex>
#include <string>
#include <vector>

using IQ = std::complex<double>;
struct SignalFrame {
    std::string text;
    bool qpsk = false;
    std::size_t sps = 4;
    std::vector<bool> bits;
    std::vector<IQ> symbols, upsampled, shaped, preamble, samples;
};
std::vector<bool> bits_generation();
std::vector<IQ> bpsk_modulate(const std::vector<bool>& bits);
std::vector<IQ> qpsk_modulate(const std::vector<bool>& bits);
std::vector<IQ> upsample(const std::vector<IQ>& symbols, std::size_t sps);
bool save_iq_csv(const std::string& filename, const std::vector<IQ>& samples);
SignalFrame make_signal(const std::string& text, bool qpsk, std::size_t sps);
