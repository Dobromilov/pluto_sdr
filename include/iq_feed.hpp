#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <complex>

struct IQFrame {
    std::vector<float> i,q,magnitude;
    std::uint64_t total_samples=0;
    std::uint64_t received_ns=0;
    double sample_rate=0;
    std::uint32_t filter_length=1;
};
enum class FeedState { Waiting, Live, Stopped, Stale, Error };
// A bounded, process-shared latest-frame file. Publishing never waits for GUI.
class IQPublisher {
public:
    // filter_length describes the supplied samples; this transport does no DSP.
    explicit IQPublisher(const std::string& path="rx_live.iq",double sample_rate=2e6,
                         std::size_t filter_length=1);
    ~IQPublisher();
    bool available()const;
    const std::string& error()const;
    void push(const int16_t* interleaved,std::size_t count,bool force=false);
    void push(const std::complex<double>* filtered,std::size_t count,bool force=false);
    void reset(); // Drop published ring history after missing RX samples.
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
class IQSubscriber {
public:
    explicit IQSubscriber(std::string path="rx_live.iq",unsigned stale_ms=500);
    ~IQSubscriber();
    void poll();
    FeedState state()const;
    std::shared_ptr<const IQFrame> frame()const;
    const std::string& message()const;
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
std::uint64_t iq_monotonic_ns();
