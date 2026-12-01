#include "convolution.hpp"
#include <cstddef>
#include <complex>
#include <algorithm>
#include <stdexcept>

MatchedFilter::MatchedFilter(std::size_t samples_per_symbol) {
    if (samples_per_symbol == 0)
        throw std::invalid_argument("Matched filter requires at least one tap");
    history.resize(samples_per_symbol, IQ{});
}

std::complex<double> MatchedFilter::process(IQ sample) {
    sum -= history[position];   // Убираем самый старый отсчёт
    history[position] = sample;
    sum += sample;              // Добавляем новый
    position = (position + 1) % history.size();
    return sum;
}

void MatchedFilter::reset() {
    std::fill(history.begin(), history.end(), IQ{});
    sum = IQ{};
    position = 0;
}

std::vector<std::complex<double>> convolve(
    const std::vector<std::complex<double>>& signal,
    const std::vector<double>& filter
) {
    if (signal.empty() || filter.empty()) {
        return {};
    }

    // При полной свёртке длина результата равна N + M - 1.
    std::vector<std::complex<double>> result(
        signal.size() + filter.size() - 1,
        std::complex<double>(0.0, 0.0)
    );

    // Каждый входной отсчёт добавляет свою масштабированную копию фильтра.
    for (std::size_t i = 0; i < signal.size(); ++i) {
        for (std::size_t j = 0; j < filter.size(); ++j) {
            result[i + j] += signal[i] * filter[j];
        }
    }

    return result;
}
