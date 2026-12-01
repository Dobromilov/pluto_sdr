#include "signal.hpp"
#include "convolution.hpp"
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

// Сохраняем комплексные значения в две колонки для Python: I и Q.
bool save_iq_csv(
    const std::string& filename,
    const std::vector<std::complex<double>>& samples
) {
    std::ofstream file(filename);
    if (!file) {
        std::cerr << "Не удалось открыть файл: " << filename << '\n';
        return false;
    }

    file << "I,Q\n" << std::setprecision(17);
    for (const auto& sample : samples) {
        file << sample.real() << ',' << sample.imag() << '\n';
    }

    file.close();
    if (!file) {
        std::cerr << "Ошибка записи: " << filename << '\n';
        return false;
    }
    return true;
}

// генератор бит для передачи статичный, похже станет динамичным
std::vector<bool> bits_generation(){
    std::string text = "Work - DOBROMILOV";
    std::vector<bool> bits;

    for (unsigned char c : text)
        for (int i = 7; i >= 0; --i)
            bits.push_back((c >> i) & 1);
    return bits;
}

// модуляция для BPSK
std::vector<std::complex<double>> bpsk_modulate(
    const std::vector<bool>& bits
) {
    std::vector<std::complex<double>> symbols;

    for (bool bit : bits) {
        if (bit == false) {
            symbols.push_back(std::complex<double>(1.0, 0.0));
        } else {
            symbols.push_back(std::complex<double>(-1.0, 0.0));
        }
    }
    return symbols;
}

// Первый бит пары задаёт знак I, второй — знак Q.
std::vector<std::complex<double>> qpsk_modulate(const std::vector<bool>& bits) {
    if (bits.size() % 2) throw std::invalid_argument("QPSK requires even bit count");
    const double level = 1.0 / std::sqrt(2.0);
    std::vector<std::complex<double>> symbols;
    symbols.reserve(bits.size() / 2);
    for (std::size_t i = 0; i < bits.size(); i += 2) {
        const double real = bits[i] ? -level : level;
        const double imag = bits[i + 1] ? -level : level;
        symbols.emplace_back(real, imag);
    }
    return symbols;
}

std::vector<std::complex<double>> upsample(
    const std::vector<std::complex<double>>& symbols,
    size_t samples_per_symbol
) {
    if (symbols.empty() || samples_per_symbol == 0) {
        return {};
    }

    std::vector<std::complex<double>> result(
        symbols.size() * samples_per_symbol,
        std::complex<double>(0.0, 0.0)
    );

    for (size_t i = 0; i < symbols.size(); ++i) {
        result[i * samples_per_symbol] = symbols[i];
    }
    return result;
}


SignalFrame make_signal(const std::string& text, bool qpsk, std::size_t sps) {
    if (text.empty() || text.size() > 256 || sps < 2 || sps > 32)
        throw std::invalid_argument("Message: 1..256 bytes, samples/symbol: 2..32");
    SignalFrame f;
    f.text = text; f.qpsk = qpsk; f.sps = sps;
    for (unsigned char c : text)
        for (int bit = 7; bit >= 0; --bit) f.bits.push_back((c >> bit) & 1);
    f.symbols = qpsk ? qpsk_modulate(f.bits) : bpsk_modulate(f.bits);
    f.upsampled = upsample(f.symbols, sps);
    const std::vector<double> pulse(sps, 1.0);
    f.shaped = convolve(f.upsampled, pulse);
    constexpr std::uint64_t word = 0xE4A91C6F85B327D0ULL;
    std::vector<bool> pilot;
    for (int bit = 63; bit >= 0; --bit) pilot.push_back((word >> bit) & 1U);
    f.preamble = convolve(upsample(bpsk_modulate(pilot), sps), pulse);
    f.preamble.resize(64 * sps);
    f.samples = f.preamble;
    f.samples.insert(f.samples.end(), f.shaped.begin(), f.shaped.end());
    return f;
}
