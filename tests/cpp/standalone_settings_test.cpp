#include "rhodes/mark_i_settings.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const char* message) {
    if (!condition) { throw std::runtime_error(message); }
}

} // namespace

int main() {
    using namespace rhodes::mark_i_ui;
    try {
        const InstrumentSettings custom{-31.766653633428305, 7};
        const auto bytes = encode_settings(custom);
        require(decode_settings(bytes) == custom, "settings round-trip exactly");
        require(!decode_settings("").has_value(), "empty file is rejected");
        for (const char* bad : {"RhodesMarkI-Settings-1\n0\n13\n", "RhodesMarkI-Settings-1\n101\n2\n",
                                "RhodesMarkI-Settings-1\nnan\n2\n", "RhodesMarkI-Settings-1\n0\n2\nextra",
                                "RhodesMarkI-Settings-1\n0\n-1\n", "RhodesMarkI-Settings-2\n0\n2\n",
                                "RhodesMarkI-Settings-1\n0\n"}) {
            require(!decode_settings(bad).has_value(), "invalid settings are rejected");
        }

        const auto hz = [](double cents) { return rhodes::mark_i_a4_hz(cents); };
        require(std::abs(hz(step_tune_cents(0.0, 1)) - 440.5) < 1e-9, "one step raises A4 by 0.5 Hz");
        require(std::abs(hz(step_tune_cents(0.0, -16)) - 432.0) < 1e-9, "sixteen steps reach 432 Hz");
        require(std::abs(hz(step_tune_cents(step_tune_cents(0.0, 3), -3)) - 440.0) < 1e-9,
                "steps are reversible");
        require(step_tune_cents(0.0, 1000) == rhodes::kMarkITuneRangeCents &&
                step_tune_cents(0.0, -1000) == -rhodes::kMarkITuneRangeCents, "steps clamp to range");
#if defined(__linux__)
        require(load_settings("/nonexistent/rhodes-settings") == InstrumentSettings{},
                "missing settings use defaults");
#endif
        std::cout << "Standalone settings tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
}
