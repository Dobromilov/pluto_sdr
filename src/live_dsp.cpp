#include "live_dsp.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace {
constexpr double pi = 3.14159265358979323846;
void fft(std::vector<IQ>& a, bool inverse = false) {
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const IQ step = std::polar(1.0, (inverse ? 2 : -2) * pi / double(len));
        for (std::size_t i = 0; i < n; i += len) {
            IQ w = 1;
            for (std::size_t j = 0; j < len / 2; ++j) {
                const IQ u = a[i+j], v = a[i+j+len/2] * w;
                a[i+j] = u+v; a[i+j+len/2] = u-v; w *= step;
            }
        }
    }
    if (inverse) for (auto& z : a) z /= double(n);
}
IQ interpolate(const std::vector<IQ>& input, double t) {
    const auto i = static_cast<std::size_t>(t);
    const double fraction = t - double(i);
    return input[i] * (1 - fraction) + input[i+1] * fraction;
}
}

TimingRecovery::TimingRecovery(std::size_t sps) { reset(sps); }
void TimingRecovery::reset(std::size_t sps) {
    sps_ = std::max<std::size_t>(2, sps);
    taps_.clear(); sum_ = {}; history_.clear();
    next_ = double(2*sps_); omega_ = double(sps_); base_ = 0;
}
TimingOutput TimingRecovery::process(const std::vector<IQ>& input, std::vector<IQ>& matched) {
    TimingOutput out;
    matched.clear(); matched.reserve(input.size());
    for (const auto& z : input) {
        taps_.push_back(z); sum_ += z;
        if (taps_.size() > sps_) { sum_ -= taps_.front(); taps_.pop_front(); }
        matched.push_back(sum_ / double(sps_));
    }
    history_.insert(history_.end(), matched.begin(), matched.end());
    while (next_ + 1 < double(history_.size())) {
        const IQ a = interpolate(history_, next_ - double(sps_));
        const IQ m = interpolate(history_, next_ - double(sps_) / 2);
        const IQ b = interpolate(history_, next_);
        const double energy = std::norm(a) + std::norm(b) + 2*std::norm(m);
        double error = 0;
        // Freeze the loop in pauses/noise; continue advancing the symbol clock.
        if (energy > 0.008) {
            error = std::clamp(std::real((b-a)*std::conj(m)) / energy, -1.0, 1.0);
            omega_ = std::clamp(omega_ - 0.0005 * error, double(sps_)*0.98, double(sps_)*1.02);
            out.symbols.push_back(b);
            out.error.push_back(error);
            out.phase.push_back(std::fmod(double(base_) + next_, double(sps_)));
        }
        next_ += omega_ - 0.08 * error;
    }
    // Keep one symbol of history for TED and one neighbour for interpolation.
    const auto discard = next_ > double(sps_+2)
        ? static_cast<std::size_t>(next_ - double(sps_+2)) : 0;
    if (discard) {
        history_.erase(history_.begin(), history_.begin()+static_cast<std::ptrdiff_t>(discard));
        next_ -= double(discard); base_ += discard;
    }
    return out;
}

PacketResult decode_window(const std::vector<IQ>& capture, const SignalFrame& frame, double fs) {
    PacketResult result;
    const std::size_t pilot_size = frame.preamble.size();
    const std::size_t count = pilot_size + frame.symbols.size() * frame.sps;
    if (capture.size() < count || pilot_size == 0 || fs <= 0) return result;
    auto samples = capture;
    const IQ dc = std::accumulate(samples.begin(), samples.end(), IQ{}) / double(samples.size());
    for (auto& z : samples) z -= dc;
    const int power = frame.qpsk ? 4 : 2;
    std::vector<IQ> raised(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        raised[i] = samples[i]*samples[i];
        if (power == 4) raised[i] *= raised[i];
    }
    IQ phase_sum = {};
    for (std::size_t i = frame.sps; i < samples.size(); ++i)
        phase_sum += std::conj(raised[i-frame.sps])*raised[i];
    const double coarse = std::arg(phase_sum) / double(power*frame.sps);
    for (std::size_t i = 0; i < samples.size(); ++i) samples[i] *= std::polar(1.0, -coarse*double(i));
    std::size_t fft_size = 1;
    while (fft_size < samples.size()+pilot_size-1) fft_size <<= 1;
    std::vector<IQ> a(fft_size), b(fft_size);
    std::copy(samples.begin(), samples.end(), a.begin());
    for (std::size_t i = 0; i < pilot_size; ++i) b[i] = std::conj(frame.preamble[pilot_size-1-i]);
    fft(a); fft(b);
    for (std::size_t i = 0; i < fft_size; ++i) a[i] *= b[i];
    fft(a, true);
    double energy = 0;
    for (std::size_t i = 0; i < pilot_size; ++i) energy += std::norm(samples[i]);
    for (std::size_t start = 0; start+count <= samples.size(); ++start) {
        if (start) energy += std::norm(samples[start+pilot_size-1]) - std::norm(samples[start-1]);
        const double score = energy > 1e-10 ? std::abs(a[start+pilot_size-1]) / std::sqrt(energy*double(pilot_size)) : 0;
        if (score > result.score) { result.score = score; result.start = start; }
    }
    if (result.score < 0.55) return result;
    std::vector<IQ> pilots(64);
    for (std::size_t k = 0; k < 64; ++k) {
        for (std::size_t j = 0; j < frame.sps; ++j) pilots[k] += samples[result.start+k*frame.sps+j];
        pilots[k] *= std::conj(frame.preamble[k*frame.sps]) / double(frame.sps);
    }
    IQ fine_sum = {};
    for (std::size_t i = 8; i < pilots.size(); ++i) fine_sum += std::conj(pilots[i-8])*pilots[i];
    const double fine = std::arg(fine_sum) / double(8*frame.sps);
    std::vector<IQ> symbols(64+frame.symbols.size());
    for (std::size_t k = 0; k < symbols.size(); ++k)
        for (std::size_t j = 0; j < frame.sps; ++j) {
            const std::size_t t = k*frame.sps+j;
            symbols[k] += samples[result.start+t]*std::polar(1.0,-fine*double(t))/double(frame.sps);
        }
    IQ gain = {};
    for (std::size_t k = 0; k < 64; ++k) gain += symbols[k]*std::conj(frame.preamble[k*frame.sps]);
    gain /= 64.0;
    if (std::abs(gain) < 1e-8) return result;
    result.symbols.assign(symbols.begin()+64, symbols.end());
    std::vector<bool> bits;
    for (auto& z : result.symbols) {
        z /= gain; bits.push_back(z.real()<0);
        if (frame.qpsk) bits.push_back(z.imag()<0);
    }
    result.bit_count = bits.size();
    for (std::size_t i = 0; i < bits.size(); ++i) if (bits[i] != frame.bits[i]) ++result.bit_errors;
    for (std::size_t i = 0; i+7 < bits.size(); i += 8) {
        unsigned char c = 0;
        for (std::size_t j = 0; j < 8; ++j) c = static_cast<unsigned char>((c<<1) | bits[i+j]);
        result.text.push_back(c >= 32 && c < 127 ? static_cast<char>(c) : '.');
    }
    result.frequency_hz = (coarse+fine)*fs/(2*pi);
    result.found = true;
    return result;
}

void spectrum(const std::vector<IQ>& samples, double fs, std::vector<double>& x, std::vector<double>& y) {
    constexpr std::size_t n = 2048;
    std::vector<IQ> a(n);
    const auto size = std::min(samples.size(), n);
    double window_sum = 0;
    for (std::size_t i = 0; i < size; ++i) {
        const double w = 0.5 - 0.5*std::cos(2*pi*double(i)/double(n-1));
        a[i] = samples[i]*w; window_sum += w;
    }
    fft(a); x.resize(n); y.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        x[i] = (double(i)-double(n)/2)*fs/double(n)/1000;
        y[i] = 20*std::log10(std::max(1e-7, std::abs(a[(i+n/2)%n])/std::max(1.0,window_sum)));
    }
}
