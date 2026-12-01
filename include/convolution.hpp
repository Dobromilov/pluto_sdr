#pragma once

#include <complex>
#include <cstddef>
#include <vector>

// Потоковый согласованный фильтр для прямоугольного TX-импульса.
// Один экземпляр на RX-поток; reset() только при разрыве потока.
// Выход — свёртка с [1, ..., 1], без нормировки и преобразования в int16.
class MatchedFilter {
    using IQ = std::complex<double>;
    std::vector<IQ> history;
    IQ sum{};
    std::size_t position = 0;
public:
    explicit MatchedFilter(std::size_t samples_per_symbol = 4);
    IQ process(IQ sample);
    void reset();
};

// Полная линейная свёртка комплексного сигнала с вещественным фильтром.
std::vector<std::complex<double>> convolve(
    const std::vector<std::complex<double>>& signal,
    const std::vector<double>& filter
);
