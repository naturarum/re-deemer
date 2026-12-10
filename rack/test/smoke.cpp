// Replicates the Rack module's control-block assembly with DEFAULT param
// values, then measures the output envelope — looking for the reported
// "2 s on / 2 s off" and dead TIME/FDBK.
#include "te2.h"
#include <cstdio>
#include <cmath>
#include <initializer_list>

static te2_params defaults_like_module() {
    te2_params ep;
    te2_default_params(&ep);
    // Exactly what the module computes with all knobs at default and no
    // cables connected:
    ep.delay_time = std::pow(2.f, std::log2(0.35f));
    ep.feedback = 0.45f;
    ep.tape_in = 1.f;
    ep.tape_level = 0.8f;
    ep.dry_level = 1.f;
    ep.out_drive = 0.f;
    ep.mod_amount = 0.f;
    ep.mod_speed_hz = std::pow(2.f, std::log2(0.5f));
    ep.hpf_hz = std::pow(2.f, std::log2(30.f));
    ep.lpf_hz = std::pow(2.f, std::log2(7000.f));
    ep.res = 0.f;
    ep.motor_kill = false;
    ep.slip = 0.f;
    ep.tape_kind = 1;
    ep.stock = 0;
    ep.aging_on = true;
    ep.aging_freeze = false;
    ep.condition = 0.35f;
    ep.noise_amount = 1.f;
    ep.os_factor = 1;
    for (int i = 0; i < 7; i++) {
        ep.white_faders[i] = 0.5f;
        ep.gray_faders[i] = 0.5f;
        ep.black_faders[i] = 0.5f;
    }
    ep.white_on = ep.gray_on = ep.black_on = false;
    ep.white_target = ep.gray_target = ep.black_target = 0;
    ep.white_drift = ep.gray_drift = ep.black_drift = 0.f;
    ep.cycle_run = false;
    ep.cycle_len = 8;
    ep.cycle_rate = 1.f;
    ep.external_clock = false;
    ep.host_step_valid = false;
    ep.manual_position = 1;
    ep.anomaly_amount = 0.3f;
    ep.anomaly_polarity = 0;
    ep.res_gate_enabled = false;
    ep.gate_held = false;
    ep.transport = 0;
    ep.pause = false;
    ep.stop = false;
    ep.wind = 0;
    ep.loop_len_s = 2.f;
    return ep;
}

int main() {
    printf("abi=%u (header %u)  sizeof C=%zu  sizeof Rust=%zu\n",
        te2_abi_version(), TE2_ABI_VERSION,
        sizeof(te2_params), te2_params_size());
    if (sizeof(te2_params) != te2_params_size()) {
        printf("LAYOUT MISMATCH!\n");
        return 1;
    }

    te2_handle* h = te2_create(48000.0);
    te2_params ep = defaults_like_module();
    te2_set_params(h, &ep);

    // Feed a click every second; print RMS per half-second over 12 s.
    float l, r;
    printf("envelope (dB per 0.5s): ");
    for (int half = 0; half < 24; half++) {
        double acc = 0;
        for (int k = 0; k < 24000; k++) {
            float x = (k == 0 && half % 2 == 0) ? 0.8f : 0.f;
            te2_process(h, x, x, &l, &r);
            acc += (double) l * l;
            // Re-push params every 32 frames like the module does.
            if (k % 32 == 0) te2_set_params(h, &ep);
        }
        printf("%.0f ", 10.0 * std::log10(acc / 24000 + 1e-12));
    }
    printf("\n");

    // TIME response: echo arrival with delay 0.15 vs 0.6.
    for (float t : {0.15f, 0.6f}) {
        te2_destroy(h);
        h = te2_create(48000.0);
        ep = defaults_like_module();
        ep.delay_time = t;
        ep.feedback = 0.f;
        ep.dry_level = 0.f;
        ep.tape_level = 1.f;
        ep.noise_amount = 0.f;
        ep.condition = 0.f;
        te2_set_params(h, &ep);
        for (int k = 0; k < 48000; k++) te2_process(h, 0, 0, &l, &r);
        int first = -1;
        for (int k = 0; k < 48000; k++) {
            float x = (k == 0) ? 1.f : 0.f;
            te2_process(h, x, x, &l, &r);
            if (first < 0 && std::fabs(l) > 0.02f) first = k;
            if (k % 32 == 0) te2_set_params(h, &ep);
        }
        printf("delay set %.2fs -> echo at %.3fs\n", t, first / 48000.0);
    }
    te2_destroy(h);
    return 0;
}
