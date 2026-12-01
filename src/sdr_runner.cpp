#include <SoapySDR/Constants.h>
#include <SoapySDR/Device.h>
#include <SoapySDR/Formats.h>
#include <SoapySDR/Errors.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <csignal>
#include <iostream>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <chrono>

#include "config.hpp"
#include "sdr_runner.hpp"
#include "iq_feed.hpp"
#include "convolution.hpp"
#include <memory>

static volatile std::sig_atomic_t running = 1;

static void stop_sdr(int) {
    running = 0;
}

static SoapySDRDevice* open_pluto(const config& cfg, const char* dev_addr) {
    const char* uri = dev_addr[0] ? dev_addr : "usb:";
    SoapySDRKwargs args = {};
    SoapySDRKwargs_set(&args, "driver", "plutosdr");
    SoapySDRKwargs_set(&args, "uri", uri);
    // Сначала настраиваем радио через libiio, затем включаем direct в setupStream.
    SoapySDRKwargs_set(&args, "direct", "0");
    SoapySDRKwargs_set(&args, "loopback", std::to_string(cfg.loopback).c_str());
    SoapySDRDevice* sdr = SoapySDRDevice_make(&args);
    if (!sdr) {
        const char* error = SoapySDRDevice_lastError();
        std::fprintf(stderr, "Не удалось открыть Pluto (%s, URI %s): %s\n",
                     cfg.is_tx ? "TX" : "RX", uri,
                     error && error[0] ? error : "драйвер не сообщил причину");
    }
    SoapySDRKwargs_clear(&args);
    return sdr;
}

static void fill_tx_buffer(std::vector<int16_t>& buffer,
                           const std::vector<std::complex<double>>& tx_samples) {
    constexpr double amplitude = 16000.0;
    for (size_t i = 0; i < tx_samples.size(); ++i) {
        const auto& sample = tx_samples[i];
        buffer[2 * i] = static_cast<int16_t>(
            std::lround(amplitude * std::clamp(sample.real(), -1.0, 1.0)));
        buffer[2 * i + 1] = static_cast<int16_t>(
            std::lround(amplitude * std::clamp(sample.imag(), -1.0, 1.0)));
    }
}

static bool check_result(int result, const char* operation) {
    if (result == 0) return true;
    std::fprintf(stderr, "%s: %s\n", operation, SoapySDRDevice_lastError());
    return false;
}

// Вызывается после обработки TIMEOUT и OVERFLOW в цикле.
static bool check_rx_buffer(int sr, int flags, bool require_time) {
    if (sr <= 0 || sr > SIZE_BUF) {
        std::fprintf(stderr, "RX: неожиданный результат %d (%s)\n", sr,
                     sr < 0 ? SoapySDR_errToStr(sr) : "недопустимое число сэмплов");
        return false;
    }
    if (require_time && (flags & SOAPY_SDR_HAS_TIME) == 0) {
        std::fprintf(stderr, "RX: буфер без timestamp, flags=%d\n", flags);
        return false;
    }
    return true;
}

int run_sdr(const config& cfg, const char* dev_addr,
            const std::vector<std::complex<double>>& tx_samples, const SdrHooks* hooks) {
    if (cfg.is_tx && tx_samples.empty()) {
        std::cerr << "TX: пустой пакет\n";
        return 1;
    }
    running = 1;
    if (!hooks) {
        std::signal(SIGINT, stop_sdr);
        std::signal(SIGTERM, stop_sdr);
    }
    SoapySDRDevice* sdr = open_pluto(cfg, dev_addr);
    if (!sdr) {
        if (hooks && hooks->status) hooks->status("Pluto недоступен: проверьте подключение, URI и драйвер");
        return 1;
    }

    const bool configured =
        check_result(SoapySDRDevice_setSampleRate(sdr, SOAPY_SDR_RX, cfg.channel, cfg.sample_rate), "setSampleRate RX") &&
        check_result(SoapySDRDevice_setSampleRate(sdr, SOAPY_SDR_TX, cfg.channel, cfg.sample_rate), "setSampleRate TX") &&
        check_result(SoapySDRDevice_setFrequency(sdr, SOAPY_SDR_RX, cfg.channel, cfg.is_tx ? cfg.freq2 : cfg.freq1, NULL), "setFrequency RX") &&
        check_result(SoapySDRDevice_setFrequency(sdr, SOAPY_SDR_TX, cfg.channel, cfg.is_tx ? cfg.freq1 : cfg.freq2, NULL), "setFrequency TX") &&
        check_result(SoapySDRDevice_setGain(sdr, SOAPY_SDR_RX, cfg.channel, cfg.rx_gain), "setGain RX") &&
        check_result(SoapySDRDevice_setGain(sdr, SOAPY_SDR_TX, cfg.channel, cfg.tx_gain), "setGain TX");
    if (!configured) {
        SoapySDRDevice_unmake(sdr);
        return 1;
    }

    // Драйвер может вывести ошибку setSampleRate, но вернуть успех: читаем значение обратно.
    const double rx_rate = SoapySDRDevice_getSampleRate(sdr, SOAPY_SDR_RX, cfg.channel);
    const double tx_rate = SoapySDRDevice_getSampleRate(sdr, SOAPY_SDR_TX, cfg.channel);
    if (!std::isfinite(rx_rate) || !std::isfinite(tx_rate) ||
        std::abs(rx_rate - cfg.sample_rate) > 1.0 || std::abs(tx_rate - cfg.sample_rate) > 1.0) {
        std::fprintf(stderr, "Частота дискретизации не настроена: RX=%.0f, TX=%.0f, нужно %.0f Гц\n",
                     rx_rate, tx_rate, cfg.sample_rate);
        SoapySDRDevice_unmake(sdr);
        return 1;
    }

    size_t channels[] = { cfg.channel };
    size_t channel_count = 1;
    SoapySDRKwargs stream_args = {};
    SoapySDRKwargs_set(&stream_args, "direct", std::to_string(cfg.direct).c_str());
    SoapySDRKwargs_set(&stream_args, "timestamp_every", std::to_string(cfg.timestamp_every).c_str());
    SoapySDRStream* rxStream = SoapySDRDevice_setupStream(sdr, SOAPY_SDR_RX, SOAPY_SDR_CS16, channels, channel_count, &stream_args);
    if (!rxStream) {
        std::fprintf(stderr, "Не удалось создать RX-поток: %s\n", SoapySDRDevice_lastError());
        SoapySDRKwargs_clear(&stream_args);
        SoapySDRDevice_unmake(sdr);
        return 1;
    }

    // Оба тракта настроены, но передаёт только узел с is_tx=true.
    SoapySDRStream* txStream = nullptr;
    if (cfg.is_tx) {
        txStream = SoapySDRDevice_setupStream(sdr, SOAPY_SDR_TX, SOAPY_SDR_CS16, channels, channel_count, &stream_args);
        if (!txStream) {
            std::fprintf(stderr, "Не удалось создать TX-поток: %s\n", SoapySDRDevice_lastError());
            SoapySDRKwargs_clear(&stream_args);
            SoapySDRDevice_closeStream(sdr, rxStream);
            SoapySDRDevice_unmake(sdr);
            return 1;
        }
    }
    SoapySDRKwargs_clear(&stream_args);

    std::vector<int16_t> pluto_tx_buffer;
    size_t tx_mtu = 0;
    if (txStream) {
        tx_mtu = SoapySDRDevice_getStreamMTU(sdr, txStream);
        if (tx_samples.size() > tx_mtu) {
            std::fprintf(stderr, "TX: пакет %zu отсчётов не помещается в буфер %zu\n",
                         tx_samples.size(), tx_mtu);
            SoapySDRDevice_closeStream(sdr, txStream);
            SoapySDRDevice_closeStream(sdr, rxStream);
            SoapySDRDevice_unmake(sdr);
            return 1;
        }
        // Нулевой хвост дополняет пакет до полного буфера драйвера.
        pluto_tx_buffer.resize(2 * tx_mtu, 0);
        fill_tx_buffer(pluto_tx_buffer, tx_samples);
    }

    const bool rx_active = check_result(SoapySDRDevice_activateStream(sdr, rxStream, 0, 0, 0), "activateStream RX");
    const bool tx_active = rx_active && cfg.is_tx && check_result(SoapySDRDevice_activateStream(sdr, txStream, 0, 0, 0), "activateStream TX");
    if (!rx_active || (cfg.is_tx && !tx_active)) {
        if (rx_active) SoapySDRDevice_deactivateStream(sdr, rxStream, 0, 0);
        SoapySDRDevice_closeStream(sdr, rxStream);
        if (txStream) SoapySDRDevice_closeStream(sdr, txStream);
        SoapySDRDevice_unmake(sdr);
        return 1;
    }

    std::vector<int16_t> pluto_rx_buffer(2 * SIZE_BUF, 0);
    // Состояние согласованного фильтра живёт между всеми RX-буферами.
    MatchedFilter rx_filter(cfg.samples_per_symbol);
    std::vector<std::complex<double>> filtered_rx(SIZE_BUF);
    FILE* file = nullptr;
    long long last_time = 0;
    size_t buffers_read = 0;
    int result = 0;

    if (!cfg.is_tx && (!hooks || hooks->record_rx)) {
        file = std::fopen(hooks ? hooks->capture_path.c_str() : "rx_samples.pcm", "wb");
        if (!file) {
            std::perror("Не удалось открыть rx_samples.pcm");
            result = 1;
            running = 0;
        }
    }

    // Один цикл, как на фото: RX -> timestamp -> обработка по is_tx.
    auto last_rx = std::chrono::steady_clock::now();
    auto last_print = last_rx;
    std::unique_ptr<IQPublisher> gui_feed;
    if (!cfg.is_tx) {
        gui_feed = std::make_unique<IQPublisher>("rx_live.iq", cfg.sample_rate, cfg.samples_per_symbol);
        if (gui_feed->available()) std::printf("GUI: RX после свёртки с %zu единицами → rx_live.iq; запустите ./sdr_gui\n",cfg.samples_per_symbol);
        else std::fprintf(stderr,"GUI недоступен: %s (приём и PCM продолжаются)\n",gui_feed->error().c_str());
    }
    if (hooks && hooks->status) hooks->status(cfg.is_tx ? "TX: передача с аппаратным timestamp" : "RX: поток запущен");
    while (running && (!hooks || !hooks->stop || !hooks->stop->load())) {
        void* rx_buffs[] = { pluto_rx_buffer.data() };
        int flags = 0;
        long long timeNs = 0;
        int sr = SoapySDRDevice_readStream(sdr, rxStream, rx_buffs, SIZE_BUF, &flags, &timeNs, cfg.timeout_us);
        if (!running) break;
        if (sr == SOAPY_SDR_TIMEOUT) {
            if (hooks && std::chrono::steady_clock::now()-last_rx > std::chrono::milliseconds(1500)) {
                if (hooks->status) hooks->status("Нет отсчётов SDR: устройство отключено или USB-поток остановлен");
                result = 1;
                break;
            }
            continue;
        }
        if (sr == SOAPY_SDR_OVERFLOW) {
            std::fprintf(stderr, "RX overflow: пропущены сэмплы\n");
            if (gui_feed) gui_feed->reset();
            rx_filter.reset();
            if (hooks && hooks->overflow) hooks->overflow();
            continue;
        }
        if (!check_rx_buffer(sr, flags, cfg.is_tx || cfg.direct!=0)) {
            if (hooks && hooks->status) hooks->status("Ошибка чтения реального SDR-потока");
            result = 1;
            break;
        }
        last_rx = std::chrono::steady_clock::now();

        if (!cfg.is_tx) {
            if (!hooks && (buffers_read == 0 || last_rx-last_print >= std::chrono::milliseconds(250))) {
                std::printf("Buffer: %zu - Samples: %d, Flags: %d, Time: %lld, TimeDiff: %lld\n",
                        buffers_read, sr, flags, timeNs,
                        buffers_read == 0 ? 0LL : timeNs - last_time);
                last_print = last_rx;
            }
            // RX -> согласованный фильтр -> GUI. Вычисляем каждый отсчёт,
            // даже если GUI пропускает кадры; повторной свёртки в iq_feed нет.
            for (std::size_t k = 0; k < static_cast<std::size_t>(sr); ++k) {
                filtered_rx[k] = rx_filter.process({double(pluto_rx_buffer[2*k]),
                                                    double(pluto_rx_buffer[2*k+1])});
            }
            if (gui_feed) gui_feed->push(filtered_rx.data(), static_cast<std::size_t>(sr));
            const size_t words = 2 * static_cast<size_t>(sr);
            if (file && std::fwrite(pluto_rx_buffer.data(), sizeof(int16_t), words, file) != words) {
                std::perror("Ошибка записи RX");
                result = 1;
                break;
            }
            if (hooks && hooks->samples)
                hooks->samples(pluto_rx_buffer.data(), static_cast<size_t>(sr), false, timeNs);
        }

        last_time = timeNs;
        long long tx_time = timeNs + (4 * 1000 * 1000);

        if (cfg.is_tx) {
                const void* tx_buffs[] = { pluto_tx_buffer.data() };
                // Драйвер добавляет timestamp отдельно от передаваемых I/Q.
                flags = SOAPY_SDR_HAS_TIME;
                int st = SoapySDRDevice_writeStream(sdr, txStream, tx_buffs, tx_mtu, &flags, tx_time, cfg.timeout_us);
                if (st < 0 || static_cast<size_t>(st) != tx_mtu) {
                    std::fprintf(stderr, "TX: результат %d / %zu (%s)\n", st, tx_mtu,
                                 st < 0 ? SoapySDR_errToStr(st) : "буфер передан не полностью");
                    result = 1;
                    break;
                }
                if (hooks && hooks->samples)
                    hooks->samples(pluto_tx_buffer.data(), tx_mtu, true, tx_time);
        }
        buffers_read++;
    }

    if (file && std::fclose(file) != 0) {
        std::perror("Ошибка закрытия RX-файла");
        result = 1;
    }
    if (!check_result(SoapySDRDevice_deactivateStream(sdr, rxStream, 0, 0), "deactivateStream RX")) result = 1;
    if (tx_active && !check_result(SoapySDRDevice_deactivateStream(sdr, txStream, 0, 0), "deactivateStream TX")) result = 1;
    if (!check_result(SoapySDRDevice_closeStream(sdr, rxStream), "closeStream RX")) result = 1;
    if (txStream && !check_result(SoapySDRDevice_closeStream(sdr, txStream), "closeStream TX")) result = 1;
    if (!check_result(SoapySDRDevice_unmake(sdr), "unmake")) result = 1;
    return result;
}
