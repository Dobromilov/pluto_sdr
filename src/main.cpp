#include "config.hpp"
#include "signal.hpp"
#include "sdr_runner.hpp"
#include "convolution.hpp"

#include <cmath>
#include <complex>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char* argv[]) {
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode != "tx" && mode != "rx" && mode != "export") {
        std::cerr << "Usage: pluto_sdr tx [URI] [--bpsk | --qpsk]\n"
                  << "       pluto_sdr rx [URI]\n"
                  << "       pluto_sdr export [--bpsk | --qpsk]\n";
        return 1;
    }
    const bool export_only = mode == "export";
    bool use_qpsk = false;
    bool modulation_selected = false;
    const char* dev_addr = "";
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if ((arg == "--bpsk" || arg == "--qpsk") && mode != "rx") {
            if (modulation_selected) {
                std::cerr << "Укажи только один флаг модуляции: --bpsk или --qpsk\n";
                return 1;
            }
            use_qpsk = arg == "--qpsk";
            modulation_selected = true;
        } else if (!export_only && dev_addr[0] == '\0' && !arg.empty() && arg[0] != '-') {
            dev_addr = argv[i];
        } else {
            std::cerr << "Недопустимый аргумент для режима " << mode << ": " << arg << '\n';
            return 1;
        }
    }
    config cfg;
    std::vector<std::complex<double>> tx_samples;
    if (mode == "tx" || export_only) {
        cfg.is_tx = true;
        if (!export_only) {
            std::cout << "start tx\n";
        }

        const auto frame = make_signal("Work - DOBROMILOV", use_qpsk, cfg.samples_per_symbol);
        const auto& bits = frame.bits;
        const auto& symbols = frame.symbols;
        const auto& upsampled = frame.upsampled;
        const auto& shaped = frame.shaped;
        const auto& preamble = frame.preamble;
        tx_samples = frame.samples;

        if (!save_iq_csv("tx_symbols.csv", symbols) ||
            !save_iq_csv("tx_upsampled.csv", upsampled) ||
            !save_iq_csv("tx_shaped.csv", shaped) ||
            !save_iq_csv("tx_preamble.csv", preamble)) {
            return 1;
        }
        std::cout << (use_qpsk ? "QPSK: " : "BPSK: ") << bits.size() << " бит, "
                  << tx_samples.size() << " отсчётов в пакете\n";
        if (export_only) {
            std::cout << "Экспортированы tx_preamble.csv и tx_symbols.csv\n";
            return 0;
        }

    } else {
        cfg.is_tx = false;
        std::cout << "start rx\n";
    }

    return run_sdr(cfg, dev_addr, tx_samples);
}
