#pragma once

#include <cstddef>

#define SIZE_BUF 1920

struct config {
    bool is_tx;
    size_t channel = 0;
    double sample_rate = 2e6;
    size_t samples_per_symbol = 4;
    double freq1 = 1800e6;
    double freq2 = 1850e6;
    double rx_gain = 60.0;
    double tx_gain = 60.0;
    long timeout_us = 400000;
    int direct = 1; // поток идет через usb:…
    size_t timestamp_every = 1920;
    int loopback = 0;
    size_t iteration_count = 100;
};
