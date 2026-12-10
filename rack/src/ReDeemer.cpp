// RE-DEEMER for VCV Rack — the full instrument: tape engine, positions &
// sets with the 21-fader matrix, cycle with external clock, the hardware's
// CV complement plus Rack-native extras, live cassette window and VU.
// Stocks / aging / quality live in the context menu (the "machine room").

#include "plugin.hpp"
#include "te2.h"

#include <atomic>

static const float SIDE_SECONDS = 30.f * 60.f; // C60 side, like the DAW UI

struct ReDeemer : Module {
	// PARAM ORDER IS FROZEN. Rack patches store values by index, so
	// reordering or inserting entries silently scrambles every existing
	// patch (this bit us once, pre-release). Append new params at the end,
	// before PARAMS_LEN, only. Same rule for inputs/outputs/lights.
	enum ParamId {
		TIME_PARAM,      // log2 seconds
		FDBK_PARAM,
		TAPE_IN_PARAM,
		TP_LVL_PARAM,
		DRY_LVL_PARAM,
		OUT_DRV_PARAM,
		OUT_LVL_PARAM,
		HPF_PARAM,       // log2 Hz
		LPF_PARAM,       // log2 Hz
		RES_PARAM,
		GATE_PARAM,      // latch
		MOD_AMT_PARAM,
		MOD_SPD_PARAM,   // log2 Hz
		ANMLY_PARAM,
		ANMLY_POL_PARAM, // 0/1/2 = -/off/+
		NOISE_PARAM,
		MECH_PARAM,
		TAPE_TYPE_PARAM, // 0/1/2 = NM/CH/MT
		W_SEL_PARAM,     // 0/1/2
		G_SEL_PARAM,
		B_SEL_PARAM,
		W_ON_PARAM,
		G_ON_PARAM,
		B_ON_PARAM,
		W_DRIFT_PARAM,
		G_DRIFT_PARAM,
		B_DRIFT_PARAM,
		CYCLE_LEN_PARAM, // 1..8 snap
		CYCLE_RATE_PARAM, // log2 steps/s
		CYC_RUN_PARAM,   // latch
		TRANSPORT_PARAM, // 0/1/2 = echo/play/loop
		LOOP_LEN_PARAM,  // log2 s
		PAUSE_PARAM,     // latch
		STOP_PARAM,      // latch
		RW_PARAM,        // momentary
		FF_PARAM,        // momentary
		MTR_PARAM,       // momentary
		ENUMS(FADER_PARAMS, 21), // W2..W8, G2..G8, B2..B8
		ENUMS(POS_PARAMS, 8),    // momentary position buttons
		ENUMS(AV_PARAMS, 7),     // attenuverters for the mod-row CV ins
		PARAMS_LEN
	};
	enum InputId {
		IN_L_INPUT,
		IN_R_INPUT,
		// Modulation row (attenuverted), hardware order.
		CV_DRY_INPUT,
		CV_DRV_INPUT,
		CV_TAPEIN_INPUT,
		CV_MODAMT_INPUT,
		CV_MODSPD_INPUT,
		CV_ANMLY_INPUT,
		CV_SLIP_INPUT,
		LOOP_TRIG_INPUT,
		// Front five.
		MTR_GATE_INPUT,
		REC_TRIG_INPUT,
		TPLVL_CV_INPUT,
		RES_CV_INPUT,
		TAP_TRIG_INPUT,
		// Rack-native extras.
		VOCT_INPUT,
		CLOCK_INPUT,
		POS_CV_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		OUT_L_OUTPUT,
		OUT_R_OUTPUT,
		WHITE_CV_OUTPUT,
		GRAY_CV_OUTPUT,
		BLACK_CV_OUTPUT,
		EOC_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		ENUMS(POS_LIGHTS, 8),
		LIGHTS_LEN
	};

	te2_handle* engine = NULL;
	te2_params ep;
	int control = 0;
	float pendingAge = -1.f;
	float builtSampleRate = 0.f;

	// Machine room (context menu) state. Aging defaults OFF in Rack:
	// unlike a DAW, the transport here never stops, so a C60 would be
	// fully worn after an hour of the rack simply being open.
	int stock = 0;        // the reference chrome
	bool agingOn = false;
	bool agingFreeze = false;
	// Eco (2x) by default: a Rack module processes 24/7 (unlike a DAW plugin
	// that only runs while a track plays), and the oversampled magnetics are
	// the engine's dominant cost — 4x roughly doubles it for a difference that
	// is subtle at 48 kHz. Bump per-instance via the context menu when wanted.
	int quality = 0;      // 2x (Eco)
	int manualPos = 1;

	// Trigger conditioning.
	dsp::SchmittTrigger clockTrig, tapTrig, recTrig, loopTrig;
	dsp::PulseGenerator eocPulse;
	double lastTapTime = -1.0;

	// Editor-facing copies for the widgets (audio thread writes).
	std::atomic<float> aVu{0.f}, aSpeed{0.f}, aFootage{0.f}, aAge{0.f};
	std::atomic<int> aPos{1};
	// Menu-thread request for a fresh cassette, consumed on the audio thread
	// (the engine must only ever be touched from process()).
	std::atomic<bool> ejectRequest{false};
	int channels = 2;

	ReDeemer() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);

		configParam(TIME_PARAM, std::log2(0.06f), std::log2(1.5f),
			std::log2(0.35f), "Time", " s", 2.f);
		configParam(FDBK_PARAM, 0.f, 1.5f, 0.45f, "Feedback", "%", 0.f, 100.f);
		configParam(TAPE_IN_PARAM, 0.f, 8.f, 1.f, "Tape in");
		configParam(TP_LVL_PARAM, 0.f, 1.25f, 0.8f, "Tape level");
		configParam(DRY_LVL_PARAM, 0.f, 1.25f, 1.f, "Dry level");
		configParam(OUT_DRV_PARAM, 0.f, 1.f, 0.f, "Output drive", "%", 0.f, 100.f);
		configParam(OUT_LVL_PARAM, 0.f, 2.f, 1.f, "Output level");
		configParam(HPF_PARAM, std::log2(20.f), std::log2(2000.f),
			std::log2(30.f), "Highpass", " Hz", 2.f);
		configParam(LPF_PARAM, std::log2(100.f), std::log2(18000.f),
			std::log2(7000.f), "Lowpass", " Hz", 2.f);
		configParam(RES_PARAM, 0.f, 1.f, 0.f, "Resonance", "%", 0.f, 100.f);
		configSwitch(GATE_PARAM, 0.f, 1.f, 0.f, "Resonance gate",
			{"Open", "Gated by position buttons"});
		configParam(MOD_AMT_PARAM, 0.f, 1.f, 0.f, "Mod amount", "%", 0.f, 100.f);
		configParam(MOD_SPD_PARAM, std::log2(0.1f), std::log2(150.f),
			std::log2(0.5f), "Mod speed", " Hz", 2.f);
		configParam(ANMLY_PARAM, 0.f, 1.f, 0.3f, "Anomaly amount", "%", 0.f, 100.f);
		configSwitch(ANMLY_POL_PARAM, 0.f, 2.f, 1.f, "Anomaly polarity",
			{"Minus", "Off", "Plus"});
		configParam(NOISE_PARAM, 0.f, 1.5f, 1.f, "Tape noise", "%", 0.f, 100.f);
		configParam(MECH_PARAM, 0.f, 1.f, 0.35f, "Mechanism condition", "%", 0.f, 100.f);
		configSwitch(TAPE_TYPE_PARAM, 0.f, 2.f, 1.f, "Deck tape type",
			{"I Normal", "II Chrome", "IV Metal"});
		configSwitch(W_SEL_PARAM, 0.f, 2.f, 0.f, "White set target",
			{"Time", "Resonance", "Mod speed"});
		configSwitch(G_SEL_PARAM, 0.f, 2.f, 0.f, "Gray set target",
			{"Feedback", "Mod amount", "Lowpass"});
		configSwitch(B_SEL_PARAM, 0.f, 2.f, 0.f, "Black set target",
			{"Tape level", "Dry level", "Highpass"});
		configSwitch(W_ON_PARAM, 0.f, 1.f, 0.f, "White set", {"Off", "On"});
		configSwitch(G_ON_PARAM, 0.f, 1.f, 0.f, "Gray set", {"Off", "On"});
		configSwitch(B_ON_PARAM, 0.f, 1.f, 0.f, "Black set", {"Off", "On"});
		configParam(W_DRIFT_PARAM, 0.f, 14.f, 0.f, "White drift", " s");
		configParam(G_DRIFT_PARAM, 0.f, 14.f, 0.f, "Gray drift", " s");
		configParam(B_DRIFT_PARAM, 0.f, 14.f, 0.f, "Black drift", " s");
		configParam(CYCLE_LEN_PARAM, 1.f, 8.f, 8.f, "Cycle length");
		paramQuantities[CYCLE_LEN_PARAM]->snapEnabled = true;
		configParam(CYCLE_RATE_PARAM, std::log2(0.125f), std::log2(4000.f),
			0.f, "Cycle rate", " steps/s", 2.f);
		configSwitch(CYC_RUN_PARAM, 0.f, 1.f, 0.f, "Cycle", {"Stopped", "Running"});
		configSwitch(TRANSPORT_PARAM, 0.f, 2.f, 0.f, "Transport",
			{"Rec/echo", "Play", "Loop (erase bypass)"});
		configParam(LOOP_LEN_PARAM, std::log2(0.5f), std::log2(30.f),
			2.f, "Loop length", " s", 2.f); // 4 s, the engine's own default
		configSwitch(PAUSE_PARAM, 0.f, 1.f, 0.f, "Pause", {"Rolling", "Paused"});
		configSwitch(STOP_PARAM, 0.f, 1.f, 0.f, "Stop", {"Rolling", "Stopped"});
		configButton(RW_PARAM, "Rewind (hold, in Play)");
		configButton(FF_PARAM, "Fast-forward (hold, in Play)");
		configButton(MTR_PARAM, "Motor kill (hold)");

		static const char* setNames[3] = {"White", "Gray", "Black"};
		for (int s = 0; s < 3; s++)
			for (int i = 0; i < 7; i++)
				configParam(FADER_PARAMS + s * 7 + i, 0.f, 1.f, 0.5f,
					string::f("%s %d", setNames[s], i + 2));
		for (int i = 0; i < 8; i++)
			configButton(POS_PARAMS + i, string::f("Position %d (hold = gate)", i + 1));
		static const char* avNames[7] = {
			"Dry level CV", "Out drive CV", "Tape in CV", "Mod amount CV",
			"Mod speed CV", "Anomaly CV", "Slip CV"};
		for (int i = 0; i < 7; i++)
			configParam(AV_PARAMS + i, -1.f, 1.f, 0.f,
				string::f("%s attenuverter", avNames[i]));

		configInput(IN_L_INPUT, "Left / mono audio");
		configInput(IN_R_INPUT, "Right audio");
		configInput(CV_DRY_INPUT, "Dry level CV");
		configInput(CV_DRV_INPUT, "Output drive CV");
		configInput(CV_TAPEIN_INPUT, "Tape in CV");
		configInput(CV_MODAMT_INPUT, "Mod amount CV");
		configInput(CV_MODSPD_INPUT, "Mod speed CV (1V/oct)");
		configInput(CV_ANMLY_INPUT, "Anomaly amount CV");
		configInput(CV_SLIP_INPUT, "Slip clutch CV (motor drag)");
		configInput(LOOP_TRIG_INPUT, "Loop mode toggle trigger");
		configInput(MTR_GATE_INPUT, "Motor gate (5V runs, 0V stops)");
		configInput(REC_TRIG_INPUT, "Record/play toggle trigger");
		configInput(TPLVL_CV_INPUT, "Tape level CV");
		configInput(RES_CV_INPUT, "Resonance CV");
		configInput(TAP_TRIG_INPUT, "Tap tempo trigger");
		configInput(VOCT_INPUT, "Tape speed 1V/oct");
		configInput(CLOCK_INPUT, "Cycle clock (replaces internal rate)");
		configInput(POS_CV_INPUT, "Position CV (0-10V = 1-8, gate)");
		configOutput(OUT_L_OUTPUT, "Left audio");
		configOutput(OUT_R_OUTPUT, "Right audio");
		configOutput(WHITE_CV_OUTPUT, "White set CV (±5V)");
		configOutput(GRAY_CV_OUTPUT, "Gray set CV (±5V)");
		configOutput(BLACK_CV_OUTPUT, "Black set CV (±5V)");
		configOutput(EOC_OUTPUT, "End of cycle trigger");
		configBypass(IN_L_INPUT, OUT_L_OUTPUT);
		configBypass(IN_R_INPUT, OUT_R_OUTPUT);

		// --- Hover help: the manual lives in the interface. Rack renders
		// these under the name/value in the hover tooltip. Same plain-language
		// voice as the iOS HELP cards (re-deemer-ios Help.swift).
		auto pd = [this](int p, const char* d) {
			paramQuantities[p]->description = d;
		};
		auto ind = [this](int p, const char* d) {
			inputInfos[p]->description = d;
		};
		auto outd = [this](int p, const char* d) {
			outputInfos[p]->description = d;
		};

		pd(TIME_PARAM, "Delay time — and the tape speed. Turning it repitches "
			"everything already on the tape (the signature move).");
		pd(FDBK_PARAM, "Echo regeneration. Past 100% it runs away — bounded by "
			"tape saturation, not a digital clamp.");
		pd(TAPE_IN_PARAM, "How hot the signal hits the tape: drives saturation "
			"and compression. The VU reads this.");
		pd(TP_LVL_PARAM, "Level of the tape echo — the wet signal.");
		pd(DRY_LVL_PARAM, "Level of the untouched dry signal.");
		pd(OUT_DRV_PARAM, "Op-amp output drive on the tape + dry mix.");
		pd(OUT_LVL_PARAM, "Final output level, after the drive stage.");
		pd(HPF_PARAM, "High-pass filter in the echo path. Cutting lows before "
			"the record head frees tape headroom, so repeats stay cleaner.");
		pd(LPF_PARAM, "Low-pass filter in the echo path. Every repeat passes "
			"through again, darkening as it regenerates.");
		pd(RES_PARAM, "Lowpass resonance. Near the top it self-oscillates into "
			"a pure tone whose pitch is the cutoff.");
		pd(GATE_PARAM, "Play the self-oscillating resonance as an 8-note synth "
			"from the 1-8 position buttons.");
		pd(MOD_AMT_PARAM, "Depth of sine modulation on the motor speed — from "
			"a gentle wobble to seasick.");
		pd(MOD_SPD_PARAM, "Modulation rate, 0.1 Hz up to audio-rate FM "
			"territory.");
		pd(ANMLY_PARAM, "Anomaly depth: a single speed blip on the cycle's "
			"final step, from a quick flick to a long wobble.");
		pd(ANMLY_POL_PARAM, "Anomaly direction: bend pitch down (-) or up (+). "
			"Middle = off.");
		pd(NOISE_PARAM, "Tape hiss level. Recorded onto the tape, so it "
			"regenerates through the feedback loop like real hiss.");
		pd(MECH_PARAM, "Mechanism wear: wow, flutter, dropouts and bias sag. "
			"0 = freshly serviced, full = thrift-store wreck.");
		pd(TAPE_TYPE_PARAM, "Deck bias switch: I Normal (warm, saturates "
			"early), II Chrome (cleaner), IV Metal (most headroom).");
		pd(W_SEL_PARAM, "What the White faders control across positions: "
			"Time, Resonance, or Mod speed.");
		pd(G_SEL_PARAM, "What the Gray faders control across positions: "
			"Feedback, Mod amount, or Lowpass.");
		pd(B_SEL_PARAM, "What the Black faders control across positions: "
			"Tape level, Dry level, or Highpass.");
		pd(W_ON_PARAM, "Engage the White set — its faders take over the "
			"selected control on positions 2-8.");
		pd(G_ON_PARAM, "Engage the Gray set — its faders take over the "
			"selected control on positions 2-8.");
		pd(B_ON_PARAM, "Engage the Black set — its faders take over the "
			"selected control on positions 2-8.");
		pd(W_DRIFT_PARAM, "Glide time between positions for the White set.");
		pd(G_DRIFT_PARAM, "Glide time between positions for the Gray set.");
		pd(B_DRIFT_PARAM, "Glide time between positions for the Black set.");
		pd(CYCLE_LEN_PARAM, "How many positions the cycle rotates through "
			"(1-8). The anomaly fires on the final step.");
		pd(CYCLE_RATE_PARAM, "Free-running cycle speed, from seconds per step "
			"up to audio-rate stepping. Out of the path while CLK is patched.");
		pd(CYC_RUN_PARAM, "Run the cycle: rotate through positions 1 up to the "
			"length limit at the CYCLE rate (or the CLK input).");
		pd(TRANSPORT_PARAM, "ECHO records + repeats; PLAY manipulates what's "
			"on tape without recording over it; LOOP layers sound-on-sound.");
		pd(LOOP_LEN_PARAM, "Length of the LOOP-mode loop, in seconds of tape "
			"footage — the heard duration scales with TIME.");
		pd(PAUSE_PARAM, "Freeze the transport mid-flight — the tape holds "
			"still until released.");
		pd(STOP_PARAM, "Park the transport: the motor spins down, the echo "
			"tails out and the tape sits still.");
		pd(RW_PARAM, "In PLAY: winds the tape backwards — everything on it "
			"screams by in reverse.");
		pd(FF_PARAM, "In PLAY: winds the tape forwards at speed.");
		pd(MTR_PARAM, "Hold: cut the motor. Pitch drags down to a dead stop; "
			"release to wind back up.");
		for (int i = 0; i < 21; i++)
			pd(FADER_PARAMS + i, "One position's value for this set. When the "
				"cycle (or a 1-8 button) lands on this column, the set's "
				"target glides here over the drift time.");
		for (int i = 0; i < 8; i++)
			pd(POS_PARAMS + i, "Selects the active position. 1 is the panel "
				"itself; 2-8 are the fader columns. Hold for a momentary "
				"gate.");
		for (int i = 0; i < 7; i++)
			pd(AV_PARAMS + i, "Scales the CV at the jack below: center = off, "
				"left of center = inverted.");

		const char* cv5 = "±5V sweeps the knob's full range, scaled by the "
			"attenuverter above the jack.";
		ind(IN_L_INPUT, "Stereo pair with R; patch only L for mono.");
		ind(IN_R_INPUT, "Right side of the stereo input pair.");
		ind(CV_DRY_INPUT, cv5);
		ind(CV_DRV_INPUT, cv5);
		ind(CV_TAPEIN_INPUT, cv5);
		ind(CV_MODAMT_INPUT, cv5);
		ind(CV_MODSPD_INPUT, "1V/oct around the MOD SPD knob, scaled by the "
			"attenuverter above the jack.");
		ind(CV_ANMLY_INPUT, cv5);
		ind(CV_SLIP_INPUT, "Motor drag — the mechanism losing its grip on the "
			"tape. Scaled by the attenuverter above the jack.");
		ind(LOOP_TRIG_INPUT, "A trigger toggles LOOP (sound-on-sound) on and "
			"off.");
		ind(MTR_GATE_INPUT, "A patched gate runs the motor: 5V engages, 0V "
			"kills it — pitch drags down like holding MTR.");
		ind(REC_TRIG_INPUT, "A trigger toggles between ECHO (recording) and "
			"PLAY.");
		ind(TPLVL_CV_INPUT, "5V sweeps TP LVL's full range around the knob.");
		ind(RES_CV_INPUT, "5V sweeps RES's full range around the knob.");
		ind(TAP_TRIG_INPUT, "Two triggers set the delay time — tap tempo.");
		ind(VOCT_INPUT, "Tape speed follows 1V/oct — play the echo's pitch. "
			"+1V doubles the speed and halves the delay.");
		ind(CLOCK_INPUT, "External clock steps the cycle; replaces the "
			"internal rate while patched.");
		ind(POS_CV_INPUT, "0-10V selects position 1-8; gates work too.");
		outd(OUT_L_OUTPUT, "Stereo pair with R; take only L for mono.");
		outd(OUT_R_OUTPUT, "Right side of the stereo output pair.");
		outd(WHITE_CV_OUTPUT, "The White set's current (drifting) fader value "
			"as CV — patch the sequencer anywhere.");
		outd(GRAY_CV_OUTPUT, "The Gray set's current (drifting) fader value "
			"as CV.");
		outd(BLACK_CV_OUTPUT, "The Black set's current (drifting) fader value "
			"as CV.");
		outd(EOC_OUTPUT, "A trigger at the cycle's final step — where the "
			"anomaly fires.");

		// Randomize dials a sound; it shouldn't stop the deck or hold a
		// momentary key down.
		for (int p : {TRANSPORT_PARAM, PAUSE_PARAM, STOP_PARAM, RW_PARAM,
				FF_PARAM, MTR_PARAM, OUT_LVL_PARAM})
			paramQuantities[p]->randomizeEnabled = false;
		for (int i = 0; i < 8; i++)
			paramQuantities[POS_PARAMS + i]->randomizeEnabled = false;

		te2_default_params(&ep);
		rebuildEngine(APP->engine->getSampleRate());
	}

	~ReDeemer() override {
		if (engine)
			te2_destroy(engine);
	}

	void rebuildEngine(float sampleRate) {
		// te2_create allocates the multi-megabyte reel and runs the magnetics
		// calibration sims — expensive. Rack calls onSampleRateChange once
		// right after the constructor, so without this guard every module
		// instantiation builds the engine twice; rebuild only on a genuine
		// rate change.
		if (engine && sampleRate == builtSampleRate)
			return;
		if (engine)
			te2_destroy(engine);
		engine = te2_create(sampleRate);
		builtSampleRate = engine ? sampleRate : 0.f;
		channels = 2; // a fresh engine runs stereo until process() says otherwise
		if (engine && pendingAge >= 0.f) {
			te2_set_age(engine, pendingAge);
			pendingAge = -1.f;
		}
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override {
		rebuildEngine(e.sampleRate);
	}

	void onReset() override {
		stock = 0;
		agingOn = false;
		agingFreeze = false;
		quality = 0; // Eco (2x), see the field default
		manualPos = 1;
		if (engine)
			te2_reset(engine);
		channels = 2;
		if (engine)
			te2_set_channels(engine, 2);
	}

	json_t* dataToJson() override {
		json_t* rootJ = json_object();
		json_object_set_new(rootJ, "tapeAge",
			json_real(engine ? te2_age(engine) : 0.0));
		json_object_set_new(rootJ, "stock", json_integer(stock));
		json_object_set_new(rootJ, "agingOn", json_boolean(agingOn));
		json_object_set_new(rootJ, "agingFreeze", json_boolean(agingFreeze));
		json_object_set_new(rootJ, "quality", json_integer(quality));
		json_object_set_new(rootJ, "manualPos", json_integer(manualPos));
		return rootJ;
	}

	void dataFromJson(json_t* rootJ) override {
		json_t* j;
		if ((j = json_object_get(rootJ, "tapeAge"))) {
			float age = (float) json_number_value(j);
			if (engine)
				te2_set_age(engine, age);
			else
				pendingAge = age;
		}
		if ((j = json_object_get(rootJ, "stock")))
			stock = clamp((int) json_integer_value(j), 0, te2_stock_count() - 1);
		if ((j = json_object_get(rootJ, "agingOn")))
			agingOn = json_boolean_value(j);
		if ((j = json_object_get(rootJ, "agingFreeze")))
			agingFreeze = json_boolean_value(j);
		if ((j = json_object_get(rootJ, "quality")))
			quality = clamp((int) json_integer_value(j), 0, 2);
		if ((j = json_object_get(rootJ, "manualPos")))
			manualPos = clamp((int) json_integer_value(j), 1, 8);
	}

	void process(const ProcessArgs& args) override {
		if (!engine)
			return;

		// --- Triggers, every frame for tight timing. ---
		if (clockTrig.process(inputs[CLOCK_INPUT].getVoltage(), 0.1f, 1.f))
			te2_clock_step(engine);
		if (tapTrig.process(inputs[TAP_TRIG_INPUT].getVoltage(), 0.1f, 1.f)) {
			double now = args.frame * args.sampleTime;
			if (lastTapTime >= 0.0) {
				double dt = now - lastTapTime;
				if (dt >= 0.06 && dt <= 1.5)
					params[TIME_PARAM].setValue(std::log2((float) dt));
			}
			lastTapTime = now;
		}
		if (recTrig.process(inputs[REC_TRIG_INPUT].getVoltage(), 0.1f, 1.f)) {
			// Toggle record/echo <-> play, like the hardware's REC jack.
			float t = params[TRANSPORT_PARAM].getValue();
			params[TRANSPORT_PARAM].setValue(t == 1.f ? 0.f : 1.f);
		}
		if (loopTrig.process(inputs[LOOP_TRIG_INPUT].getVoltage(), 0.1f, 1.f)) {
			float t = params[TRANSPORT_PARAM].getValue();
			params[TRANSPORT_PARAM].setValue(t == 2.f ? 0.f : 2.f);
		}

		// --- Control-rate parameter assembly. ---
		if (control == 0) {
			if (ejectRequest.exchange(false, std::memory_order_relaxed))
				te2_eject(engine);
			// Mono fast path: with nothing on IN R and OUT R the right
			// channel is computed for nobody — run one channel (same left
			// output, about half the CPU).
			int want = (inputs[IN_R_INPUT].isConnected()
				|| outputs[OUT_R_OUTPUT].isConnected()) ? 2 : 1;
			if (want != channels) {
				channels = want;
				te2_set_channels(engine, channels);
			}
			auto av = [this](int i) {
				return params[AV_PARAMS + i].getValue();
			};
			float voct = inputs[VOCT_INPUT].getVoltage();
			// +1V doubles tape speed = halves the delay.
			ep.delay_time = std::pow(2.f,
				clamp(params[TIME_PARAM].getValue() - voct, -5.6f, 1.f));
			ep.feedback = params[FDBK_PARAM].getValue();
			ep.tape_in = clamp(params[TAPE_IN_PARAM].getValue()
				+ av(2) * inputs[CV_TAPEIN_INPUT].getVoltage() / 5.f * 4.f,
				0.f, 8.f);
			ep.tape_level = clamp(params[TP_LVL_PARAM].getValue()
				+ inputs[TPLVL_CV_INPUT].getVoltage() / 5.f * 1.25f,
				0.f, 1.25f);
			ep.dry_level = clamp(params[DRY_LVL_PARAM].getValue()
				+ av(0) * inputs[CV_DRY_INPUT].getVoltage() / 5.f * 1.25f,
				0.f, 1.25f);
			ep.out_drive = clamp(params[OUT_DRV_PARAM].getValue()
				+ av(1) * inputs[CV_DRV_INPUT].getVoltage() / 5.f,
				0.f, 1.f);
			ep.mod_amount = clamp(params[MOD_AMT_PARAM].getValue()
				+ av(3) * inputs[CV_MODAMT_INPUT].getVoltage() / 5.f,
				0.f, 1.f);
			ep.mod_speed_hz = std::pow(2.f,
				clamp(params[MOD_SPD_PARAM].getValue()
					+ av(4) * inputs[CV_MODSPD_INPUT].getVoltage(),
					std::log2(0.1f), std::log2(150.f)));
			ep.hpf_hz = std::pow(2.f, params[HPF_PARAM].getValue());
			ep.lpf_hz = std::pow(2.f, params[LPF_PARAM].getValue());
			ep.res = clamp(params[RES_PARAM].getValue()
				+ inputs[RES_CV_INPUT].getVoltage() / 5.f,
				0.f, 1.f);
			// MTR gate, per the hardware spec: a patched cable runs the
			// motor from the gate — 5 V engages, 0 V (or no signal on a
			// connected cable) kills it. The MTR button still force-kills.
			bool mtr_gate_kills = inputs[MTR_GATE_INPUT].isConnected()
				&& inputs[MTR_GATE_INPUT].getVoltage() < 1.f;
			ep.motor_kill = params[MTR_PARAM].getValue() > 0.5f || mtr_gate_kills;
			ep.slip = clamp(av(6) * inputs[CV_SLIP_INPUT].getVoltage() / 5.f,
				0.f, 1.f);
			ep.tape_kind = (int32_t) params[TAPE_TYPE_PARAM].getValue();
			ep.stock = stock;
			ep.aging_on = agingOn;
			ep.aging_freeze = agingFreeze;
			ep.condition = params[MECH_PARAM].getValue();
			ep.noise_amount = params[NOISE_PARAM].getValue();
			ep.os_factor = quality;

			for (int i = 0; i < 7; i++) {
				ep.white_faders[i] = params[FADER_PARAMS + i].getValue();
				ep.gray_faders[i] = params[FADER_PARAMS + 7 + i].getValue();
				ep.black_faders[i] = params[FADER_PARAMS + 14 + i].getValue();
			}
			ep.white_on = params[W_ON_PARAM].getValue() > 0.5f;
			ep.gray_on = params[G_ON_PARAM].getValue() > 0.5f;
			ep.black_on = params[B_ON_PARAM].getValue() > 0.5f;
			ep.white_target = (int32_t) params[W_SEL_PARAM].getValue();
			ep.gray_target = (int32_t) params[G_SEL_PARAM].getValue();
			ep.black_target = (int32_t) params[B_SEL_PARAM].getValue();
			ep.white_drift = params[W_DRIFT_PARAM].getValue();
			ep.gray_drift = params[G_DRIFT_PARAM].getValue();
			ep.black_drift = params[B_DRIFT_PARAM].getValue();
			ep.cycle_run = params[CYC_RUN_PARAM].getValue() > 0.5f;
			ep.cycle_len = (int32_t) params[CYCLE_LEN_PARAM].getValue();
			ep.cycle_rate = std::pow(2.f, params[CYCLE_RATE_PARAM].getValue());
			ep.external_clock = inputs[CLOCK_INPUT].isConnected();
			ep.anomaly_amount = clamp(params[ANMLY_PARAM].getValue()
				+ av(5) * inputs[CV_ANMLY_INPUT].getVoltage() / 5.f,
				0.f, 1.f);
			ep.anomaly_polarity =
				(int32_t) params[ANMLY_POL_PARAM].getValue() - 1;
			ep.res_gate_enabled = params[GATE_PARAM].getValue() > 0.5f;

			// Position: buttons set it; held buttons (or a POS gate) gate
			// the RES synth. POS CV overrides while connected.
			bool held = false;
			for (int i = 0; i < 8; i++) {
				if (params[POS_PARAMS + i].getValue() > 0.5f) {
					manualPos = i + 1;
					held = true;
				}
			}
			if (inputs[POS_CV_INPUT].isConnected()) {
				float v = inputs[POS_CV_INPUT].getVoltage();
				manualPos = clamp((int) (v * 8.f / 10.f) + 1, 1, 8);
				held = held || v >= 1.f;
			}
			ep.manual_position = manualPos;
			ep.gate_held = held;

			ep.transport = (int32_t) params[TRANSPORT_PARAM].getValue();
			ep.pause = params[PAUSE_PARAM].getValue() > 0.5f;
			ep.stop = params[STOP_PARAM].getValue() > 0.5f;
			ep.wind = params[FF_PARAM].getValue() > 0.5f ? 2
				: params[RW_PARAM].getValue() > 0.5f ? 1 : 0;
			ep.loop_len_s = std::pow(2.f, params[LOOP_LEN_PARAM].getValue());

			te2_set_params(engine, &ep);

			// Feed the panel widgets and lights.
			aVu.store(te2_vu(engine), std::memory_order_relaxed);
			aSpeed.store((float) te2_motor_speed(engine), std::memory_order_relaxed);
			aFootage.store((float) te2_footage_seconds(engine), std::memory_order_relaxed);
			aAge.store(te2_age(engine), std::memory_order_relaxed);
			int pos = te2_position(engine);
			aPos.store(pos, std::memory_order_relaxed);
			for (int i = 0; i < 8; i++)
				lights[POS_LIGHTS + i].setBrightness(pos == i + 1 ? 1.f : 0.f);
		}
		control = (control + 1) & 31;

		// --- Audio. Rack's nominal +-5 V maps to 0.5 inside the engine
		// (a healthy DAW track level), not digital full scale — full-level
		// modular sources land in the warm zone instead of permanently
		// crushing the tape. TAPE IN still goes to 8 for the slam. ---
		// Polyphonic cables are summed: one tape machine, one tape.
		float l = inputs[IN_L_INPUT].getVoltageSum() / 10.f;
		float r = inputs[IN_R_INPUT].isConnected()
			? inputs[IN_R_INPUT].getVoltageSum() / 10.f
			: l;
		float outL = 0.f, outR = 0.f;
		te2_process(engine, l, r, &outL, &outR);
		float lvl = params[OUT_LVL_PARAM].getValue();
		outputs[OUT_L_OUTPUT].setVoltage(outL * 10.f * lvl);
		outputs[OUT_R_OUTPUT].setVoltage(outR * 10.f * lvl);

		// --- CV outputs. ---
		float w, g, b;
		te2_set_values(engine, &w, &g, &b);
		outputs[WHITE_CV_OUTPUT].setVoltage(w * 10.f - 5.f);
		outputs[GRAY_CV_OUTPUT].setVoltage(g * 10.f - 5.f);
		outputs[BLACK_CV_OUTPUT].setVoltage(b * 10.f - 5.f);
		if (te2_take_eoc(engine))
			eocPulse.trigger(1e-3f);
		outputs[EOC_OUTPUT].setVoltage(eocPulse.process(args.sampleTime) ? 10.f : 0.f);
	}
};

// ---------------------------------------------------------------------------
// Widgets
// ---------------------------------------------------------------------------

// Palette — mirrors crates/te2-plugin/src/ui/theme.rs (the visual master).
namespace re {
static const NVGcolor PANEL_BG    = nvgRGB(0x12, 0x12, 0x13);
static const NVGcolor PANEL_EDGE  = nvgRGB(0x2a, 0x2a, 0x2c);
static const NVGcolor INK         = nvgRGB(0xd8, 0xd4, 0xcc);
static const NVGcolor INK_DIM     = nvgRGB(0x8a, 0x88, 0x82);
static const NVGcolor KNOB_BODY   = nvgRGB(0x1e, 0x1e, 0x20);
static const NVGcolor KNOB_EDGE   = nvgRGB(0x3a, 0x3a, 0x3e);
static const NVGcolor KNOB_MARK   = nvgRGB(0xea, 0xe8, 0xe2);
static const NVGcolor DARK_MARK   = nvgRGB(0x18, 0x16, 0x14); // marks on light caps
static const NVGcolor FADER_TRACK = nvgRGB(0x08, 0x08, 0x09);
static const NVGcolor CAP_WHITE   = nvgRGB(0xe8, 0xe6, 0xe0);
static const NVGcolor CAP_GRAY    = nvgRGB(0x9a, 0x9a, 0x96);
static const NVGcolor CAP_BLACK   = nvgRGB(0x4a, 0x4a, 0x48);
static const NVGcolor LED_RED     = nvgRGB(0xe8, 0x30, 0x20);
static const NVGcolor LED_GREEN   = nvgRGB(0x40, 0xd8, 0x48);
static const NVGcolor LED_YELLOW  = nvgRGB(0xe8, 0xd0, 0x40);
static const NVGcolor VU_FACE     = nvgRGB(0xe9, 0xdf, 0xc0);
static const NVGcolor VU_NEEDLE   = nvgRGB(0x18, 0x14, 0x10);
static const NVGcolor VU_RED      = nvgRGB(0xc8, 0x32, 0x20);
static const NVGcolor SHELL       = nvgRGB(0x20, 0x1c, 0x1a);
static const NVGcolor SHELL_EDGE  = nvgRGB(0x3a, 0x34, 0x30);
static const NVGcolor TAPE_PACK   = nvgRGB(0x4a, 0x32, 0x28);
static const NVGcolor TAPE_EDGE   = nvgRGB(0x5e, 0x42, 0x34);

/// Typographic roles. The panel silkscreen speaks Barlow (bundled, OFL) — a
/// DIN-flavored grotesque, the language of professionally printed Eurorack
/// faceplates. Roles, not filenames, so the family swaps in one place.
/// Deck is the one skeuomorphic voice: bold italic condensed caps, the
/// printed-cassette-label idiom of early-90s tape gear (Sony UX/HF labels).
/// (No hairline weight: the fine tier prints in Head so the smallest text
/// is never also the thinnest.)
enum class Face { Brand, Head, Label, Deck };

/// The full size scale. Three sizes, period — hierarchy is carried by
/// weight, tracking, chips, and dimming, the way real silkscreens do it.
/// (Units are pre-scale; SilkWidget draws at ×1.75 px.)
constexpr float SZ_BRAND = 12.5f; // the wordmark, nothing else
constexpr float SZ_LABEL = 5.2f;  // every functional label on the panel
constexpr float SZ_FINE  = 3.8f;  // slot marks only (switch positions, ON)

/// One font-load point for every text-drawing widget. Rack memoizes loadFont
/// per-Window; per-draw lookup is the documented pattern (never cache handles).
inline std::shared_ptr<Font> font(Face f = Face::Label) {
	const char* file;
	switch (f) {
		case Face::Brand: file = "res/fonts/Barlow-Bold.ttf"; break;
		case Face::Head:  file = "res/fonts/BarlowCondensed-SemiBold.ttf"; break;
		case Face::Deck:  file = "res/fonts/BarlowCondensed-BoldItalic.ttf"; break;
		default:          file = "res/fonts/Barlow-SemiBold.ttf"; break;
	}
	return APP->window->loadFont(asset::plugin(pluginInstance, file));
}
} // namespace re

// Layout (mm). One table drives widget placement AND silkscreen so the two
// can't drift apart.
// [LAYOUT-SYNC] The jack-field values are mirrored by dev/gen_panel.py
// (JACK_INSETS) for the printed plates — keep both in step.
namespace lay {
constexpr float SEL_Y = 12.f;                          // set selector row
constexpr float GROUP_X[3] = {88.f, 136.f, 184.f};     // W/G/B cluster origins
constexpr float FADER_X0 = 90.f, FADER_PITCH = 19.f;   // matrix columns
constexpr float FADER_Y = 35.f;
constexpr float POS_LED_Y = 55.5f, POS_Y = 60.f, POS_NUM_Y = 65.5f;
// Cycle tower: both rows centered in the printed box (29.5..65.5, center
// 47.5) with equal top/bottom margins and clear air between the rows.
// Cycle box distribution rule: N elements sharing a space put their centers
// at k/(N+1) of its width. Row 1 (three knobs, like with like) and row 2
// (CYC trigger + tape-type switch at 1/3 and 2/3 of the box's 232..278).
// Vertically: equal margins — box top to row-1 unit = inter-row gap =
// row-2 unit to box bottom (5.5mm each); row-2 captions share one baseline
// 4.5mm above their controls.
constexpr float CYC_X[3] = {239.f, 255.f, 271.f};      // 1-8 / CYCLE / LOOP
constexpr float CYC_Y = 39.1f, CYC_LBL_Y = 46.1f;
constexpr float CYC_BTN_X = 247.3f, TAPE_TYPE_X = 262.7f;
constexpr float CYC2_Y = 58.f, CYC2_LBL_Y = 53.5f;
constexpr float TAPE_SLOT_Y = 53.5f;                   // I/II/IV marks
constexpr float ROW_A_Y = 76.f, ROW_A_LBL_Y = 84.f;
// Row B rides 1.5mm higher and the jack plates start 1mm lower than the
// original layout, so the row-B labels breathe instead of kissing the plates.
// The whole row is panel-centered: TIME's left edge and MTR's right edge sit
// 19.1mm off their panel edges (row A's grid is likewise centered on 142.24).
constexpr float ROW_B_Y = 94.5f, ROW_B_LBL_Y = 102.f;
// Transport (index 7) sits at equal air between the OUT knob's edge and the
// STP button's edge — it used to hug the buttons (4.5mm) and float from the
// knob (14.4mm).
constexpr float ROW_B_X[13] = {24.6f, 52.6f, 78.6f, 100.6f, 122.6f, 144.6f,
	166.6f, 189.6f, 210.6f, 223.6f, 236.6f, 249.6f, 262.6f};
constexpr float JACK_Y = 119.5f, AV_Y = 112.f;
constexpr float HDR_Y = 108.f, JLBL_Y = 125.5f;
constexpr float IN_X[2] = {16.25f, 25.75f}; // centered on the IN plate (11..31)
constexpr float MOD_X0 = 41.f, CTRL_X0 = 114.5f, TRIG_X0 = 170.5f, SET_X0 = 215.f;
constexpr float JACK_PITCH = 9.5f;
constexpr float OUT_X[2] = {259.f, 268.5f};
constexpr float HDR_X[6] = {21.f, 69.5f, 133.5f, 184.75f, 229.25f, 263.75f};
// Row A: 10 uniform slots centered on the faceplate (x=142.24).
inline float ax(int i) { return 142.24f + ((float) i - 4.5f) * 24.f; }
// 1-8 positions: 2-8 under their fader columns, 1 one pitch to the left.
inline float posX(int i) {
	return i == 0 ? FADER_X0 - FADER_PITCH : FADER_X0 + (i - 1) * FADER_PITCH;
}
} // namespace lay

// Display names for the te2 tape stocks (te2-dsp/src/tape/stock.rs — index
// order frozen by the C ABI). The names are invented: tier x formulation
// (premium/standard/budget, ferric/chrome/metal). The engine carries the same
// labels; this table keeps the panel's print independent of it.
static const char* STOCK_DISPLAY[] = {
	"REFERENCE CHROME",  // the transparent default
	"STUDIO CHROME",
	"METAL MASTER",
	"PURE METAL 60",
	"CHROME SUPREME",
	"PRECISION II",
	"DAILY FERRIC",
	"EVERYDAY CHROME",
	"STANDARD II",
	"BARGAIN FERRIC",
	"BUDGET FERRIC",
	"DRUGSTORE SPECIAL",
	"FLEA MARKET 60",
	"NO-NAME FERRIC",
};
static const int STOCK_DISPLAY_N =
	(int) (sizeof(STOCK_DISPLAY) / sizeof(*STOCK_DISPLAY));

static const char* stockDisplayName(int i) {
	if (i >= 0 && i < STOCK_DISPLAY_N)
		return STOCK_DISPLAY[i];
	// Upstream grew a stock this table doesn't know: show its raw name so the
	// gap is visible in dev (the widget ctor WARNs about the count mismatch).
	return te2_stock_label(i);
}

/// The cassette window: live spools on real footage, label printed with the
/// loaded stock, paper yellowing with wear. nanovg port of the DAW widget.
/// The bay frame prints on the base layer; the cassette glows on layer 1.
struct CassetteWidget : TransparentWidget {
	ReDeemer* module = NULL;
	float angleL = 0.f, angleR = 1.7f;
	double lastTime = -1.0;

	void draw(const DrawArgs& args) override {
		// Machined bay frame — the same panel-mount language as the VU bezel.
		const float pad = 8.f;
		float W = box.size.x, H = box.size.y;
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, pad - 3.f, pad - 3.f,
			W - 2.f * pad + 6.f, H - 2.f * pad + 6.f, 5.f);
		nvgFillColor(args.vg, re::KNOB_BODY);
		nvgFill(args.vg);
		nvgStrokeColor(args.vg, re::KNOB_EDGE);
		nvgStrokeWidth(args.vg, 1.2f);
		nvgStroke(args.vg);
		TransparentWidget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer != 1)
			return;
		nvgSave(args.vg);
		// Inset the whole cassette inside its box so it doesn't crowd the
		// panel edge / neighbouring controls.
		const float pad = 8.f;
		nvgTranslate(args.vg, pad, pad);
		float W = box.size.x - 2.f * pad, H = box.size.y - 2.f * pad;

		float speed = module ? module->aSpeed.load(std::memory_order_relaxed) : 1.f;
		float footage = module ? module->aFootage.load(std::memory_order_relaxed) : 0.f;
		float wear = module && module->agingOn
			? module->aAge.load(std::memory_order_relaxed) : 0.f;
		const char* label = stockDisplayName(module ? module->stock : 0);

		double now = system::getTime();
		float dt = (lastTime > 0.0) ? (float) (now - lastTime) : 0.f;
		lastTime = now;
		dt = std::fmin(dt, 0.1f);

		// Spool fraction: ping-pong over a C60 side.
		float x = std::fmod(std::fabs(footage) / SIDE_SECONDS, 2.f);
		float frac = x > 1.f ? 2.f - x : x;
		if (footage < 0.f)
			frac = 1.f - frac; // crude mirror for rewound-past-zero
		float hub = H * 0.16f;
		float rFull = H * 0.31f;
		float rMin = hub + 2.f;
		auto pack = [&](float f) {
			return std::sqrt(rMin * rMin + (rFull * rFull - rMin * rMin) * f);
		};
		float packL = pack(1.f - frac);
		float packR = pack(frac);
		angleL += speed * dt * 80.f / std::fmax(packL, 1.f);
		angleR += speed * dt * 80.f / std::fmax(packR, 1.f);

		// Shell.
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, 0, 0, W, H, 4.f);
		nvgFillColor(args.vg, re::SHELL);
		nvgFill(args.vg);
		nvgStrokeColor(args.vg, re::SHELL_EDGE);
		nvgStroke(args.vg);

		// Label strip, yellowing with wear.
		auto lerp8 = [&](int a, int b) {
			return (unsigned char) (a + (b - a) * wear);
		};
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, 6, 4, W - 12, H * 0.18f, 2.f);
		nvgFillColor(args.vg, nvgRGB(lerp8(0xd8, 0xae), lerp8(0xcf, 0x9c), lerp8(0xb8, 0x78)));
		nvgFill(args.vg);
		// Printed stock label: bold italic condensed caps, the type of
		// early-90s factory cassette labels (Sony UX/HF). Printed, not
		// typed — a monospace here reads as "default font" at review.
		std::shared_ptr<Font> font = re::font(re::Face::Deck);
		if (font) {
			// Label tier, not widget-relative: the sticker prints at the
			// panel's one label size so the three-size inventory stays
			// literal under measurement.
			float fs = re::SZ_LABEL * 1.75f;
			nvgFontFaceId(args.vg, font->handle);
			nvgFontSize(args.vg, fs);
			nvgTextLetterSpacing(args.vg, fs * 0.05f);
			nvgFillColor(args.vg, nvgRGB(0x33, 0x2e, 0x28));
			nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
			nvgText(args.vg, W / 2, 4 + H * 0.09f, label, NULL);
			nvgTextLetterSpacing(args.vg, 0.f);
		}

		// Hub window.
		float cy = H * 0.60f;
		float lx = W * 0.3f, rx = W * 0.7f;
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, lx - rFull - 5, cy - rFull - 2,
			(rx - lx) + 2 * rFull + 10, 2 * rFull + 4, rFull * 0.6f);
		nvgFillColor(args.vg, nvgRGB(0x0e, 0x0d, 0x0c));
		nvgFill(args.vg);
		nvgStrokeColor(args.vg, nvgRGB(0x42, 0x3a, 0x34));
		nvgStroke(args.vg);

		// Tape run between the packs.
		nvgBeginPath(args.vg);
		nvgMoveTo(args.vg, lx, cy + packL);
		nvgLineTo(args.vg, rx, cy + packR);
		nvgStrokeWidth(args.vg, 1.5f);
		nvgStrokeColor(args.vg, re::TAPE_PACK);
		nvgStroke(args.vg);

		auto reel = [&](float cx, float r, float angle) {
			nvgBeginPath(args.vg);
			nvgCircle(args.vg, cx, cy, r);
			nvgFillColor(args.vg, re::TAPE_PACK);
			nvgFill(args.vg);
			nvgStrokeColor(args.vg, re::TAPE_EDGE);
			nvgStroke(args.vg);
			nvgBeginPath(args.vg);
			nvgCircle(args.vg, cx, cy, hub);
			nvgFillColor(args.vg, nvgRGB(0x14, 0x12, 0x11));
			nvgFill(args.vg);
			nvgStrokeColor(args.vg, re::INK);
			nvgStrokeWidth(args.vg, 1.2f);
			nvgStroke(args.vg);
			for (int i = 0; i < 6; i++) {
				float a = angle + i * (float) M_PI / 3.f;
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, cx + std::cos(a) * hub * 0.35f,
					cy + std::sin(a) * hub * 0.35f);
				nvgLineTo(args.vg, cx + std::cos(a) * hub * 0.85f,
					cy + std::sin(a) * hub * 0.85f);
				nvgStrokeWidth(args.vg, 1.6f);
				nvgStroke(args.vg);
			}
			nvgStrokeWidth(args.vg, 1.f);
		};
		reel(lx, packL, angleL);
		reel(rx, packR, angleR);

		nvgRestore(args.vg);
	}
};

/// Cream VU with real dB ballistics — port of the plugin's vu.rs. The bezel
/// prints on the base layer (dims in a dark room); the lit face + needle live
/// on layer 1, like a backlit meter.
struct VuWidget : TransparentWidget {
	ReDeemer* module = NULL;
	float smooth = 0.f;

	void draw(const DrawArgs& args) override {
		// Panel-mount bezel — the deck's jewel frame (vu.rs:12-19).
		float W = box.size.x, H = box.size.y;
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, -3.f, -3.f, W + 6.f, H + 6.f, 4.f);
		nvgFillColor(args.vg, re::KNOB_BODY);
		nvgFill(args.vg);
		nvgStrokeColor(args.vg, re::KNOB_EDGE);
		nvgStrokeWidth(args.vg, 1.2f);
		nvgStroke(args.vg);
		TransparentWidget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer != 1)
			return;
		float W = box.size.x, H = box.size.y;
		float vu = module ? module->aVu.load(std::memory_order_relaxed) : 0.3f;
		smooth += 0.2f * (vu - smooth);

		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, 0, 0, W, H, 2.5f);
		nvgFillColor(args.vg, re::VU_FACE);
		nvgFill(args.vg);
		nvgStrokeColor(args.vg, nvgTransRGBA(re::VU_NEEDLE, 128));
		nvgStroke(args.vg);

		// Geometry: pivot low in the face, arc ±50° off vertical (vu.rs).
		float cx = W / 2.f, py = H - 4.f;
		float len = H * 0.72f;
		auto dir = [](float t) {
			float a = (-50.f + t * 100.f - 90.f) * (float) M_PI / 180.f;
			return Vec(std::cos(a), std::sin(a));
		};

		// Ticks; red past 0 VU. The face mirrors the desktop plugin's meter
		// (vu.rs is the master) — at 26mm a numbered studio scale turns to
		// clutter, so the even tick fan stays.
		std::shared_ptr<Font> font = re::font(re::Face::Head);
		for (int i = 0; i <= 10; i++) {
			float t = i / 10.f;
			Vec d = dir(t);
			float o = (i % 5 == 0) ? 0.74f : 0.80f;
			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, cx + d.x * len * 0.88f, py + d.y * len * 0.88f);
			nvgLineTo(args.vg, cx + d.x * len * o, py + d.y * len * o);
			nvgStrokeColor(args.vg, t > 0.78f ? re::VU_RED : re::VU_NEEDLE);
			nvgStrokeWidth(args.vg, (i % 5 == 0) ? 1.1f : 0.65f);
			nvgStroke(args.vg);
		}

		// Legend prints on the face; the needle passes over it, like the
		// physical meter it is drawn after — never the other way around.
		if (font) {
			nvgFontFaceId(args.vg, font->handle);
			nvgFontSize(args.vg, re::SZ_LABEL * 1.75f);
			nvgTextLetterSpacing(args.vg, 1.2f);
			nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
			nvgFillColor(args.vg, re::VU_NEEDLE);
			nvgText(args.vg, cx, py - 9.f, "VU", NULL);
			nvgTextLetterSpacing(args.vg, 0.f);
		}

		// Needle on the real dB law: -20..+3 dB around 0 VU = 0.5 linear.
		float db = 20.f * std::log10(std::fmax(smooth, 1e-5f) / 0.5f);
		float norm = clamp((db + 20.f) / 23.f, 0.f, 1.f);
		Vec d = dir(norm);
		nvgBeginPath(args.vg);
		nvgMoveTo(args.vg, cx, py);
		nvgLineTo(args.vg, cx + d.x * len, py + d.y * len);
		nvgStrokeColor(args.vg, re::VU_NEEDLE);
		nvgStrokeWidth(args.vg, 1.8f);
		nvgStroke(args.vg);
		nvgBeginPath(args.vg);
		nvgCircle(args.vg, cx, py, 2.6f);
		nvgFillColor(args.vg, re::VU_NEEDLE);
		nvgFill(args.vg);
	}
};

/// All panel silkscreen as runtime text (nanosvg can't render <text>).
/// Each label carries a Style: face role, size, color, tracking (em), align,
/// and an optional "chip" mode — inverted print (filled rounded rect, panel-
/// colored text), the Eurorack idiom for outputs and special tags.
struct SilkWidget : TransparentWidget {
	struct Style {
		re::Face face = re::Face::Label;
		float size = re::SZ_LABEL; // pre-scale units; drawn at ×1.75 px
		NVGcolor color = re::INK;
		// Default air for the label tier: silkscreen never ships a font's
		// tight text metrics — ink gain closes sub-0.3mm gaps on a 1.9mm cap.
		float tracking = 0.04f; // letterspacing in em
		int align = NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE;
		bool chip = false;
		NVGcolor chipInk = re::PANEL_BG; // text color inside a chip
	};
	struct Label {
		float x, y;
		std::string text;
		Style s;
	};
	std::vector<Label> labels;

	void add(float xMm, float yMm, std::string text, Style s) {
		labels.push_back({mm2px(xMm), mm2px(yMm), std::move(text), s});
	}
	/// Plain centered label: size + color, default face.
	void add(float xMm, float yMm, std::string text, float size = re::SZ_LABEL,
		NVGcolor color = re::INK) {
		Style s;
		s.size = size;
		s.color = color;
		add(xMm, yMm, std::move(text), s);
	}

	void draw(const DrawArgs& args) override {
		for (const Label& l : labels) {
			std::shared_ptr<Font> font = re::font(l.s.face);
			if (!font) {
				// A packaging mistake (missing res/fonts/) must scream in the
				// log, not ship a blank panel.
				static bool warned = false;
				if (!warned) {
					WARN("RE-DEEMER: silkscreen font failed to load");
					warned = true;
				}
				continue;
			}
			nvgFontFaceId(args.vg, font->handle);
			float px = l.s.size * 1.75f;
			nvgFontSize(args.vg, px);
			nvgTextLetterSpacing(args.vg, l.s.tracking * px);
			nvgTextAlign(args.vg, l.s.align);
			if (l.s.chip) {
				float b[4];
				nvgTextBounds(args.vg, l.x, l.y, l.text.c_str(), NULL, b);
				float padX = px * 0.30f, padY = px * 0.14f;
				nvgBeginPath(args.vg);
				nvgRoundedRect(args.vg, b[0] - padX, b[1] - padY,
					(b[2] - b[0]) + 2.f * padX, (b[3] - b[1]) + 2.f * padY, 1.6f);
				nvgFillColor(args.vg, l.s.color);
				nvgFill(args.vg);
				nvgFillColor(args.vg, l.s.chipInk);
			} else {
				nvgFillColor(args.vg, l.s.color);
			}
			nvgText(args.vg, l.x, l.y, l.text.c_str(), NULL);
		}
		nvgTextLetterSpacing(args.vg, 0.f);
	}
};

// ---------------------------------------------------------------------------
// Bespoke controls — nanovg ports of the plugin's widgets (crates/te2-plugin/
// src/ui/widgets.rs) so the Rack module reads as the same instrument as the
// plugin. Control labels stay owned by SilkWidget. Colors mirror theme.rs.
// ---------------------------------------------------------------------------
/// Flat knob: body + edge ring + a 270° pointer (7 o'clock → 5 o'clock) with
/// end-of-travel ticks. Optional colored cap draws a two-segment pointer so
/// each half contrasts (ports knob / knob_capped).
struct ReKnob : Knob {
	float radius = 12.f;
	bool hasCap = false;
	NVGcolor cap = re::CAP_WHITE;

	ReKnob() { box.size = Vec(radius * 2.4f, radius * 2.4f); }

	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		float cx = box.size.x / 2.f, cy = box.size.y / 2.f, r = radius;

		// Depth, Audible-style: soft matte, not chrome. A drop shadow seats
		// the knob on the panel, a top-lit body gradient rounds it, and a
		// faint rim catch-light sells the bevel. All runtime nanovg paints —
		// the SVG gradient limits don't apply here.
		NVGpaint shadow = nvgRadialGradient(vg, cx, cy + r * 0.12f,
			r * 0.85f, r * 1.25f, nvgRGBA(0, 0, 0, 110), nvgRGBA(0, 0, 0, 0));
		nvgBeginPath(vg);
		nvgCircle(vg, cx, cy + r * 0.12f, r * 1.3f);
		nvgFillPaint(vg, shadow);
		nvgFill(vg);

		NVGpaint bodyPaint = nvgLinearGradient(vg, cx, cy - r, cx, cy + r,
			nvgRGB(0x27, 0x27, 0x2b), nvgRGB(0x16, 0x16, 0x18));
		nvgBeginPath(vg); nvgCircle(vg, cx, cy, r);
		nvgFillPaint(vg, bodyPaint); nvgFill(vg);
		nvgStrokeColor(vg, re::KNOB_EDGE); nvgStrokeWidth(vg, 1.5f); nvgStroke(vg);

		nvgBeginPath(vg);
		nvgArc(vg, cx, cy, r - 1.f,
			(float) M_PI * -0.85f, (float) M_PI * -0.15f, NVG_CW);
		nvgStrokeColor(vg, nvgRGBA(0xff, 0xff, 0xff, 22));
		nvgStrokeWidth(vg, 1.2f);
		nvgStroke(vg);

		if (hasCap) {
			nvgBeginPath(vg); nvgCircle(vg, cx, cy, r * 0.55f);
			nvgFillColor(vg, cap); nvgFill(vg);
			// Same light direction as the body: a whisper of sheen.
			NVGpaint sheen = nvgLinearGradient(vg,
				cx, cy - r * 0.55f, cx, cy + r * 0.55f,
				nvgRGBA(0xff, 0xff, 0xff, 26), nvgRGBA(0, 0, 0, 30));
			nvgBeginPath(vg); nvgCircle(vg, cx, cy, r * 0.55f);
			nvgFillPaint(vg, sheen); nvgFill(vg);
			nvgStrokeColor(vg, nvgRGBA(0, 0, 0, 160)); nvgStrokeWidth(vg, 0.8f); nvgStroke(vg);
		}

		float norm = 0.5f;
		if (ParamQuantity* pq = getParamQuantity()) norm = pq->getScaledValue();
		float a = (-225.f + norm * 270.f) * (float) M_PI / 180.f;
		float dx = std::cos(a), dy = std::sin(a);
		auto seg = [&](float r0, float r1, NVGcolor col) {
			nvgBeginPath(vg);
			nvgMoveTo(vg, cx + dx * r0, cy + dy * r0);
			nvgLineTo(vg, cx + dx * r1, cy + dy * r1);
			nvgStrokeColor(vg, col); nvgStrokeWidth(vg, 2.f); nvgStroke(vg);
		};
		if (hasCap) {
			bool light = (cap.r + cap.g + cap.b) > (360.f / 255.f);
			seg(r * 0.18f, r * 0.52f, light ? re::DARK_MARK : re::KNOB_MARK);
			seg(r * 0.58f, r * 0.92f, re::KNOB_MARK);
		} else {
			seg(r * 0.25f, r * 0.92f, re::KNOB_MARK);
		}
		for (float t : {-225.f, 45.f}) {
			float ta = t * (float) M_PI / 180.f, tx = std::cos(ta), ty = std::sin(ta);
			nvgBeginPath(vg);
			nvgMoveTo(vg, cx + tx * (r + 2.f), cy + ty * (r + 2.f));
			nvgLineTo(vg, cx + tx * (r + 5.f), cy + ty * (r + 5.f));
			nvgStrokeColor(vg, re::INK_DIM); nvgStrokeWidth(vg, 1.2f); nvgStroke(vg);
		}
	}
};
struct ReKnobLarge : ReKnob { ReKnobLarge() { radius = 16.f; box.size = Vec(radius * 2.4f, radius * 2.4f); } };
struct ReTrimpot  : ReKnob { ReTrimpot()  { radius = 7.f;  box.size = Vec(radius * 2.4f, radius * 2.4f); } };

/// ARP-style fader: thin track + a colored cap at the value (ports fader()).
/// Absolute, like a real fader: the cap tracks the visible cursor on click and
/// drag. Subclasses ParamWidget (NOT Knob) on purpose — Knob locks/hides the
/// cursor and applies drag acceleration, which fought absolute tracking and felt
/// janky. Same pattern as ReTransport: consume the press, follow the pointer.
struct ReFader : ParamWidget {
	NVGcolor cap = re::CAP_WHITE;
	float dragY = 0.f;
	ReFader() { box.size = mm2px(Vec(5.f, 32.f)); }

	// Widget-local y -> normalized value (track top = 1, bottom = 0).
	float normFromY(float y) {
		float top = 6.f, h = box.size.y - 12.f;
		return clamp((top + h - y) / h, 0.f, 1.f);
	}
	void setFromY(float y) {
		if (ParamQuantity* pq = getParamQuantity()) pq->setScaledValue(normFromY(y));
	}
	void onButton(const ButtonEvent& e) override {
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT
			&& (e.mods & RACK_MOD_MASK) == 0) {
			dragY = e.pos.y;
			setFromY(dragY);
			e.consume(this);
			return;
		}
		ParamWidget::onButton(e);   // right-click menu, etc.
	}
	void onDragMove(const DragMoveEvent& e) override {
		dragY += e.mouseDelta.y;
		setFromY(dragY);
	}

	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		float cx = box.size.x / 2.f;
		float top = 6.f, h = box.size.y - 12.f;
		nvgBeginPath(vg); nvgRoundedRect(vg, cx - 2.f, top, 4.f, h, 2.f);
		nvgFillColor(vg, re::FADER_TRACK); nvgFill(vg);
		nvgStrokeColor(vg, re::PANEL_EDGE); nvgStrokeWidth(vg, 0.8f); nvgStroke(vg);

		float norm = 0.5f;
		if (ParamQuantity* pq = getParamQuantity()) norm = pq->getScaledValue();
		float cap_y = top + h - norm * h;
		// Cap spans the 5.5mm column pitch minus a hairline, so adjacent
		// caps in a trio nearly touch — like a real fader bank.
		float capW = mm2px(5.5f) - 0.6f;
		nvgBeginPath(vg);
		nvgRoundedRect(vg, cx - capW / 2.f, cap_y - 4.5f, capW, 9.f, 2.f);
		nvgFillColor(vg, cap); nvgFill(vg);
		nvgStrokeColor(vg, nvgRGBA(0, 0, 0, 160)); nvgStrokeWidth(vg, 0.8f); nvgStroke(vg);
	}
};

/// Three-position selector: track + thumb at the current slot (ports switch3).
/// The combined label (e.g. "NM CH MT") is owned by SilkWidget.
struct ReSwitch3 : Switch {
	ReSwitch3() { box.size = mm2px(Vec(11.f, 4.2f)); }
	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		float w = box.size.x, h = box.size.y;
		nvgBeginPath(vg); nvgRoundedRect(vg, 0, 0, w, h, 2.5f);
		nvgFillColor(vg, re::FADER_TRACK); nvgFill(vg);
		nvgStrokeColor(vg, re::PANEL_EDGE); nvgStrokeWidth(vg, 0.8f); nvgStroke(vg);
		int idx = 0;
		if (ParamQuantity* pq = getParamQuantity())
			idx = (int) std::round(pq->getScaledValue() * 2.f);
		float slot = w / 3.f, tw = slot - 3.f, th = h - 3.f;
		float tx = slot * (idx + 0.5f);
		nvgBeginPath(vg); nvgRoundedRect(vg, tx - tw / 2, (h - th) / 2, tw, th, 1.5f);
		nvgFillColor(vg, re::CAP_WHITE); nvgFill(vg);
	}
};

/// Tactile button: rounded-rect body, lit when on, optional accent dot
/// (ports toggle_button/momentary_button/draw_button). Label via SilkWidget.
struct ReButton : Switch {
	NVGcolor accent = re::LED_RED;
	bool hasAccent = false;
	ReButton() { momentary = false; box.size = mm2px(Vec(5.5f, 4.5f)); }
	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		float w = box.size.x, h = box.size.y;
		bool on = false;
		if (ParamQuantity* pq = getParamQuantity()) on = pq->getValue() > 0.5f;
		nvgBeginPath(vg); nvgRoundedRect(vg, 0, 0, w, h, 2.5f);
		nvgFillColor(vg, on ? re::KNOB_EDGE : re::KNOB_BODY); nvgFill(vg);
		nvgStrokeColor(vg, re::PANEL_EDGE); nvgStrokeWidth(vg, 1.f); nvgStroke(vg);
		if (hasAccent) {
			NVGcolor a = accent;
			if (!on) a.a *= 0.35f;
			nvgBeginPath(vg); nvgCircle(vg, w / 2, 3.5f, 1.8f);
			nvgFillColor(vg, a); nvgFill(vg);
		}
	}
};
struct ReButtonMomentary : ReButton { ReButtonMomentary() { momentary = true; } };

/// Position lamp: a SmallLight whose halo is reined in — the stock bloom is
/// sized for lone panel LEDs and swallows a tight 1-8 row.
struct RePosLight : SmallLight<RedLight> {
	void drawHalo(const DrawArgs& args) override {
		float br = settings::haloBrightness;
		if (br == 0.f)
			return;
		float radius = std::min(box.size.x, box.size.y) / 2.f;
		float halo = radius * 2.5f;
		NVGcolor c = color;
		c.a *= 0.4f * br;
		NVGpaint p = nvgRadialGradient(args.vg, radius, radius,
			radius, halo, c, nvgRGBA(0, 0, 0, 0));
		nvgBeginPath(args.vg);
		nvgCircle(args.vg, radius, radius, halo);
		nvgFillPaint(args.vg, p);
		nvgFill(args.vg);
	}
};

/// Round position button: knob-styled disc + ring (ports the 1-8 disc). The
/// red LED stays a separate RePosLight placed above it.
struct RePositionButton : Switch {
	RePositionButton() { momentary = true; box.size = mm2px(Vec(5.5f, 5.5f)); }
	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		float cx = box.size.x / 2.f, cy = box.size.y / 2.f, r = box.size.x * 0.42f;
		nvgBeginPath(vg); nvgCircle(vg, cx, cy, r);
		nvgFillColor(vg, re::KNOB_BODY); nvgFill(vg);
		nvgStrokeColor(vg, re::KNOB_EDGE); nvgStrokeWidth(vg, 1.2f); nvgStroke(vg);
	}
};

/// Transport selector drawn as three colored radio buttons (REC red / PLAY
/// green / LOOP yellow), matching the plugin. One ParamWidget over the whole
/// strip; a left click picks the segment under the cursor (value 0/1/2).
struct ReTransport : ParamWidget {
	float dragX = 0.f;
	ReTransport() { box.size = mm2px(Vec(19.f, 5.5f)); }

	// Select the segment (0/1/2) under a widget-local x.
	void setFromX(float x) {
		if (ParamQuantity* pq = getParamQuantity())
			pq->setValue((float) clamp((int) (x / box.size.x * 3.f), 0, 2));
	}
	// Click AND drag always land on the segment under the cursor, so it always
	// follows the click — no base-widget drag can nudge it off.
	void onButton(const ButtonEvent& e) override {
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT
			&& (e.mods & RACK_MOD_MASK) == 0) {
			dragX = e.pos.x;
			setFromX(dragX);
			e.consume(this);
			return;
		}
		ParamWidget::onButton(e);
	}
	void onDragMove(const DragMoveEvent& e) override {
		dragX += e.mouseDelta.x;
		setFromX(dragX);
	}

	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		int val = 0;
		if (ParamQuantity* pq = getParamQuantity()) val = (int) std::round(pq->getValue());
		const NVGcolor accents[3] = {re::LED_RED, re::LED_GREEN, re::LED_YELLOW};
		float bw = box.size.x / 3.f, h = box.size.y;
		for (int i = 0; i < 3; i++) {
			bool on = (i == val);
			float x = i * bw + 1.f;
			nvgBeginPath(vg); nvgRoundedRect(vg, x, 0, bw - 2.f, h, 2.f);
			nvgFillColor(vg, on ? re::KNOB_EDGE : re::KNOB_BODY); nvgFill(vg);
			nvgStrokeColor(vg, re::PANEL_EDGE); nvgStrokeWidth(vg, 0.8f); nvgStroke(vg);
			NVGcolor a = accents[i];
			if (!on) a.a *= 0.30f;
			nvgBeginPath(vg); nvgCircle(vg, x + (bw - 2.f) / 2.f, h / 2.f, 2.2f);
			nvgFillColor(vg, a); nvgFill(vg);
		}
	}
};

/// Hex-nut audio jack: a flat-top hexagon nut (beveled metal edge) around a
/// recessed center hole. Echoes the proto's large 1/4" audio jacks. Subclasses
/// PortWidget (not SvgPort — no SVG) and overrides only draw(), so the inherited
/// cable-drag handlers stay intact. Never touches module/getPort(), so it's safe
/// in the module browser.
struct ReHexPort : PortWidget {
	ReHexPort() { box.size = mm2px(Vec(9.6f, 9.6f)); }

	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		float cx = box.size.x / 2.f, cy = box.size.y / 2.f;
		float rNut = box.size.x * 0.46f;
		auto hex = [&](float r) {
			nvgBeginPath(vg);
			for (int i = 0; i < 6; i++) {
				float a = (float) M_PI / 180.f * (60.f * i);
				float x = cx + r * std::cos(a), y = cy + r * std::sin(a);
				if (i == 0) nvgMoveTo(vg, x, y); else nvgLineTo(vg, x, y);
			}
			nvgClosePath(vg);
		};
		hex(rNut);
		nvgFillColor(vg, re::KNOB_EDGE); nvgFill(vg);
		hex(rNut * 0.86f);
		nvgFillColor(vg, re::KNOB_BODY); nvgFill(vg);
		nvgStrokeColor(vg, re::PANEL_EDGE); nvgStrokeWidth(vg, 0.8f); nvgStroke(vg);

		float rHole = box.size.x * 0.20f;
		nvgBeginPath(vg); nvgCircle(vg, cx, cy, rHole + 1.2f);
		nvgFillColor(vg, re::KNOB_EDGE); nvgFill(vg);
		nvgBeginPath(vg); nvgCircle(vg, cx, cy, rHole);
		nvgFillColor(vg, re::FADER_TRACK); nvgFill(vg);
		nvgStrokeColor(vg, nvgRGBA(0, 0, 0, 200)); nvgStrokeWidth(vg, 0.8f); nvgStroke(vg);
	}
};

/// Round CV/gate jack: a small disc with a knurled "dashed" ring around a
/// recessed center hole. Echoes the proto's small round CV jacks. `tint` colors
/// the disc so the SET CV OUT jacks read white/gray/black; default neutral. Same
/// PortWidget/draw-only contract as ReHexPort.
struct ReDashPort : PortWidget {
	NVGcolor tint = re::KNOB_BODY;
	ReDashPort() { box.size = mm2px(Vec(8.6f, 8.6f)); }

	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		float cx = box.size.x / 2.f, cy = box.size.y / 2.f;
		float rDisc = box.size.x * 0.44f;
		nvgBeginPath(vg); nvgCircle(vg, cx, cy, rDisc);
		nvgFillColor(vg, tint); nvgFill(vg);
		nvgStrokeColor(vg, re::KNOB_EDGE); nvgStrokeWidth(vg, 1.2f); nvgStroke(vg);

		// Knurled ring: short radial dashes. Dark marks on light caps, light on
		// dark — the luminance idiom ReKnob uses for its capped pointer.
		const int N = 16;
		float rIn = rDisc * 0.78f, rOut = rDisc * 0.98f;
		bool light = (tint.r + tint.g + tint.b) > (360.f / 255.f);
		NVGcolor dash = light ? nvgTransRGBA(re::DARK_MARK, 180)
		                      : nvgTransRGBA(re::KNOB_EDGE, 220);
		nvgStrokeColor(vg, dash); nvgStrokeWidth(vg, 1.f);
		for (int i = 0; i < N; i++) {
			float a = 2.f * (float) M_PI / N * i;
			float dx = std::cos(a), dy = std::sin(a);
			nvgBeginPath(vg);
			nvgMoveTo(vg, cx + dx * rIn, cy + dy * rIn);
			nvgLineTo(vg, cx + dx * rOut, cy + dy * rOut);
			nvgStroke(vg);
		}

		float rHole = box.size.x * 0.18f;
		nvgBeginPath(vg); nvgCircle(vg, cx, cy, rHole + 1.f);
		nvgFillColor(vg, re::KNOB_EDGE); nvgFill(vg);
		nvgBeginPath(vg); nvgCircle(vg, cx, cy, rHole);
		nvgFillColor(vg, re::FADER_TRACK); nvgFill(vg);
		nvgStrokeColor(vg, nvgRGBA(0, 0, 0, 200)); nvgStrokeWidth(vg, 0.7f); nvgStroke(vg);
	}
};

struct ReDeemerWidget : ModuleWidget {
	explicit ReDeemerWidget(ReDeemer* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/ReDeemer.svg")));

		if (te2_stock_count() != STOCK_DISPLAY_N)
			WARN("RE-DEEMER: %d tape stocks upstream but %d display names — "
			     "new stocks will show their raw engine label",
				te2_stock_count(), STOCK_DISPLAY_N);

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(
			Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(
			Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(
			Vec(box.size.x - 2 * RACK_GRID_WIDTH,
				RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		// --- Cassette + VU. The VU is centered over the cycle cluster below it
		// (cluster center x=255). ---
		CassetteWidget* cassette = createWidget<CassetteWidget>(mm2px(Vec(6, 6)));
		cassette->box.size = mm2px(Vec(70, 32));
		cassette->module = module;
		addChild(cassette);
		VuWidget* vu = createWidget<VuWidget>(mm2px(Vec(242, 10)));
		vu->box.size = mm2px(Vec(26, 17));
		vu->module = module;
		addChild(vu);

		// --- Set selectors / ON / DRIFT, above the fader matrix. ---
		const int selP[3] = {ReDeemer::W_SEL_PARAM, ReDeemer::G_SEL_PARAM,
			ReDeemer::B_SEL_PARAM};
		const int onP[3] = {ReDeemer::W_ON_PARAM, ReDeemer::G_ON_PARAM,
			ReDeemer::B_ON_PARAM};
		const int driftP[3] = {ReDeemer::W_DRIFT_PARAM, ReDeemer::G_DRIFT_PARAM,
			ReDeemer::B_DRIFT_PARAM};
		for (int s = 0; s < 3; s++) {
			addParam(createParamCentered<ReSwitch3>(
				mm2px(Vec(lay::GROUP_X[s], lay::SEL_Y)), module, selP[s]));
			addParam(createParamCentered<ReButton>(
				mm2px(Vec(lay::GROUP_X[s] + 13.f, lay::SEL_Y)), module, onP[s]));
			auto* drift = createParamCentered<ReTrimpot>(
				mm2px(Vec(lay::GROUP_X[s] + 23.f, lay::SEL_Y)), module, driftP[s]);
			drift->hasCap = true;
			drift->cap = (s == 0) ? re::CAP_WHITE : (s == 1) ? re::CAP_GRAY : re::CAP_BLACK;
			addParam(drift);
		}

		// --- Fader matrix: 7 columns x W/G/B. ---
		for (int col = 0; col < 7; col++) {
			float cx = lay::FADER_X0 + col * lay::FADER_PITCH;
			auto fader = [&](float x, int p, NVGcolor c) {
				auto* f = createParamCentered<ReFader>(
					mm2px(Vec(x, lay::FADER_Y)), module, p);
				f->cap = c;
				addParam(f);
			};
			fader(cx - 5.5f, ReDeemer::FADER_PARAMS + col, re::CAP_WHITE);
			fader(cx, ReDeemer::FADER_PARAMS + 7 + col, re::CAP_GRAY);
			fader(cx + 5.5f, ReDeemer::FADER_PARAMS + 14 + col, re::CAP_BLACK);
		}

		// --- Position buttons + LEDs. Positions 2-8 sit directly under their
		// fader columns; position 1 (the panel value, no column) sits one
		// column-width to the left (lay::posX). ---
		for (int i = 0; i < 8; i++) {
			addChild(createLightCentered<RePosLight>(
				mm2px(Vec(lay::posX(i), lay::POS_LED_Y)), module,
				ReDeemer::POS_LIGHTS + i));
			addParam(createParamCentered<RePositionButton>(
				mm2px(Vec(lay::posX(i), lay::POS_Y)), module,
				ReDeemer::POS_PARAMS + i));
		}

		// --- Cycle group (right), centered under the VU (cluster center x=255). ---
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::CYC_X[0], lay::CYC_Y)), module, ReDeemer::CYCLE_LEN_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::CYC_X[1], lay::CYC_Y)), module, ReDeemer::CYCLE_RATE_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::CYC_X[2], lay::CYC_Y)), module, ReDeemer::LOOP_LEN_PARAM));
		addParam(createParamCentered<ReButton>(
			mm2px(Vec(lay::CYC_BTN_X, lay::CYC2_Y)), module, ReDeemer::CYC_RUN_PARAM));
		addParam(createParamCentered<ReSwitch3>(
			mm2px(Vec(lay::TAPE_TYPE_X, lay::CYC2_Y)), module, ReDeemer::TAPE_TYPE_PARAM));

		// --- Knob row A: modulation + filters + anomaly. Equal spacing,
		// centered on the module width (lay::ax). ---
		const float rowA = lay::ROW_A_Y;
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::ax(0), rowA)), module, ReDeemer::MOD_AMT_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::ax(1), rowA)), module, ReDeemer::MOD_SPD_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::ax(2), rowA)), module, ReDeemer::HPF_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::ax(3), rowA)), module, ReDeemer::LPF_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::ax(4), rowA)), module, ReDeemer::RES_PARAM));
		addParam(createParamCentered<ReButton>(
			mm2px(Vec(lay::ax(5), rowA)), module, ReDeemer::GATE_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::ax(6), rowA)), module, ReDeemer::ANMLY_PARAM));
		addParam(createParamCentered<ReSwitch3>(
			mm2px(Vec(lay::ax(7), rowA)), module, ReDeemer::ANMLY_POL_PARAM));
		addParam(createParamCentered<ReTrimpot>(
			mm2px(Vec(lay::ax(8), rowA)), module, ReDeemer::NOISE_PARAM));
		addParam(createParamCentered<ReTrimpot>(
			mm2px(Vec(lay::ax(9), rowA)), module, ReDeemer::MECH_PARAM));

		// --- Knob row B: the tape, then the transport (lay::ROW_B_X order). ---
		const float rowB = lay::ROW_B_Y;
		addParam(createParamCentered<ReKnobLarge>(
			mm2px(Vec(lay::ROW_B_X[0], rowB)), module, ReDeemer::TIME_PARAM));
		addParam(createParamCentered<ReKnobLarge>(
			mm2px(Vec(lay::ROW_B_X[1], rowB)), module, ReDeemer::FDBK_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::ROW_B_X[2], rowB)), module, ReDeemer::TAPE_IN_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::ROW_B_X[3], rowB)), module, ReDeemer::TP_LVL_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::ROW_B_X[4], rowB)), module, ReDeemer::DRY_LVL_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::ROW_B_X[5], rowB)), module, ReDeemer::OUT_DRV_PARAM));
		addParam(createParamCentered<ReKnob>(
			mm2px(Vec(lay::ROW_B_X[6], rowB)), module, ReDeemer::OUT_LVL_PARAM));

		// Transport (bottom-left of the knob field).
		addParam(createParamCentered<ReTransport>(
			mm2px(Vec(lay::ROW_B_X[7], rowB)), module, ReDeemer::TRANSPORT_PARAM));
		addParam(createParamCentered<ReButton>(
			mm2px(Vec(lay::ROW_B_X[8], rowB)), module, ReDeemer::STOP_PARAM));
		addParam(createParamCentered<ReButton>(
			mm2px(Vec(lay::ROW_B_X[9], rowB)), module, ReDeemer::PAUSE_PARAM));
		addParam(createParamCentered<ReButtonMomentary>(
			mm2px(Vec(lay::ROW_B_X[10], rowB)), module, ReDeemer::RW_PARAM));
		addParam(createParamCentered<ReButtonMomentary>(
			mm2px(Vec(lay::ROW_B_X[11], rowB)), module, ReDeemer::FF_PARAM));
		addParam(createParamCentered<ReButtonMomentary>(
			mm2px(Vec(lay::ROW_B_X[12], rowB)), module, ReDeemer::MTR_PARAM));

		// --- Jack field: one tidy bottom band. Proto patch-point language:
		// hex-nut jacks (ReHexPort) for the 4 audio I/O, knurled round jacks
		// (ReDashPort) for the 17 CV, the SET CV OUT discs tinted W/G/B. Jacks
		// at y=116; mod-CV attenuverters at y=106; group labels y≈104; per-jack
		// abbrevs at y=121. Grouping is neutral recessed insets in the SVG. ---
		const float jy = lay::JACK_Y, avY = lay::AV_Y;

		// IN (audio) — hex-nut jacks.
		addInput(createInputCentered<ReHexPort>(
			mm2px(Vec(lay::IN_X[0], jy)), module, ReDeemer::IN_L_INPUT));
		addInput(createInputCentered<ReHexPort>(
			mm2px(Vec(lay::IN_X[1], jy)), module, ReDeemer::IN_R_INPUT));

		// MODULATION — 7 attenuverted CV ins.
		const int modIn[7] = {ReDeemer::CV_DRY_INPUT, ReDeemer::CV_DRV_INPUT,
			ReDeemer::CV_TAPEIN_INPUT, ReDeemer::CV_MODAMT_INPUT,
			ReDeemer::CV_MODSPD_INPUT, ReDeemer::CV_ANMLY_INPUT,
			ReDeemer::CV_SLIP_INPUT};
		for (int i = 0; i < 7; i++) {
			float x = lay::MOD_X0 + i * lay::JACK_PITCH;
			addParam(createParamCentered<ReTrimpot>(
				mm2px(Vec(x, avY)), module, ReDeemer::AV_PARAMS + i));
			addInput(createInputCentered<ReDashPort>(
				mm2px(Vec(x, jy)), module, modIn[i]));
		}

		// CONTROL — CV / gate ins.
		const int ctrlIn[5] = {ReDeemer::MTR_GATE_INPUT, ReDeemer::TPLVL_CV_INPUT,
			ReDeemer::RES_CV_INPUT, ReDeemer::VOCT_INPUT, ReDeemer::POS_CV_INPUT};
		for (int i = 0; i < 5; i++)
			addInput(createInputCentered<ReDashPort>(
				mm2px(Vec(lay::CTRL_X0 + i * lay::JACK_PITCH, jy)), module, ctrlIn[i]));

		// TRIGGER ins.
		const int trigIn[4] = {ReDeemer::REC_TRIG_INPUT, ReDeemer::LOOP_TRIG_INPUT,
			ReDeemer::TAP_TRIG_INPUT, ReDeemer::CLOCK_INPUT};
		for (int i = 0; i < 4; i++)
			addInput(createInputCentered<ReDashPort>(
				mm2px(Vec(lay::TRIG_X0 + i * lay::JACK_PITCH, jy)), module, trigIn[i]));

		// SET CV OUT (WHITE/GRAY/BLACK tinted) + EOC (neutral). The tint carries
		// the set identity, so the panel no longer needs a colored plate here.
		const int setOut[4] = {ReDeemer::WHITE_CV_OUTPUT, ReDeemer::GRAY_CV_OUTPUT,
			ReDeemer::BLACK_CV_OUTPUT, ReDeemer::EOC_OUTPUT};
		const NVGcolor setTint[4] = {re::CAP_WHITE, re::CAP_GRAY, re::CAP_BLACK,
			re::KNOB_BODY};
		for (int i = 0; i < 4; i++) {
			auto* p = createOutputCentered<ReDashPort>(
				mm2px(Vec(lay::SET_X0 + i * lay::JACK_PITCH, jy)), module, setOut[i]);
			p->tint = setTint[i];
			addOutput(p);
		}

		// OUT (audio) — hex-nut jacks.
		addOutput(createOutputCentered<ReHexPort>(
			mm2px(Vec(lay::OUT_X[0], jy)), module, ReDeemer::OUT_L_OUTPUT));
		addOutput(createOutputCentered<ReHexPort>(
			mm2px(Vec(lay::OUT_X[1], jy)), module, ReDeemer::OUT_R_OUTPUT));

		// --- Silkscreen. ---
		// Three sizes on the whole panel: SZ_BRAND (the wordmark), SZ_LABEL
		// (every functional label), SZ_FINE (slot marks). Hierarchy comes from
		// weight, tracking, chips, and dimming — never from more sizes.
		SilkWidget* silk = createWidget<SilkWidget>(Vec(0, 0));
		silk->box.size = box.size;
		const NVGcolor dim = re::INK_DIM;
		const NVGcolor cream = re::INK;
		using Style = SilkWidget::Style;
		auto head = [](float size, NVGcolor c, float track = 0.28f) {
			Style s; s.face = re::Face::Head; s.size = size; s.color = c;
			s.tracking = track; return s;
		};
		auto chip = [](float size, NVGcolor c, NVGcolor ink) {
			Style s; s.face = re::Face::Head; s.size = size; s.color = c;
			s.tracking = 0.16f; s.chip = true; s.chipInk = ink; return s;
		};
		// The fine tier: slot marks (switch positions, button captions). One
		// face, one size, one ink — the condensed width is the role's marker.
		auto fine = []() {
			Style s; s.face = re::Face::Head; s.size = re::SZ_FINE;
			s.color = re::INK; s.tracking = 0.06f; return s;
		};

		// Model tag lives by the meter, like hardware — on the same baseline
		// as the WHITE/GRAY/BLACK set chips (y=7), clear of the VU bezel.
		silk->add(255, 7.f, "RE-2", head(re::SZ_LABEL, cream, 0.14f));

		// Brand lockup — maker over model over designation. Centered on the
		// cassette bay's visual axis (x=41) and vertically midway between the
		// bay's bottom edge (~36.3) and the section rule (69).
		{
			silk->add(41, 45.5f, "naturarum", head(re::SZ_LABEL, dim, 0.42f));
			Style brand;
			brand.face = re::Face::Brand;
			brand.size = re::SZ_BRAND;
			brand.color = cream;
			brand.tracking = 0.09f;
			silk->add(41, 53.f, "RE-DEEMER", brand);
			silk->add(41, 60.f, "CASSETTE TAPE ECHO",
				head(re::SZ_LABEL, dim, 0.30f));
		}

		// W/G/B set headers: plain tracked caps like every other group header,
		// centered on the toggle+button+knob group. The set colors already
		// live on the hardware (fader caps, trimpot caps) — chips stay
		// reserved for one job on this panel: marking outputs.
		const char* setNames[] = {"WHITE", "GRAY", "BLACK"};
		for (int s = 0; s < 3; s++)
			silk->add(lay::GROUP_X[s] + 10.2f, 7.f, setNames[s],
				head(re::SZ_LABEL, cream));
		// The set ON buttons were the panel's last mystery squares.
		for (int s = 0; s < 3; s++)
			silk->add(lay::GROUP_X[s] + 13.f, 16.8f, "ON", fine());
		// Set-target legends: what each set's faders drive, in slot order.
		// One line under the toggle (words collide at the 3.67mm slot
		// pitch); every abbreviation is panel vocabulary — each word names
		// a control printed elsewhere, so the legend cross-references.
		const char* selLegends[] = {"TIME RES MSPD", "FDBK MAMT LPF",
			"TPLV DRY HPF"};
		for (int s = 0; s < 3; s++)
			silk->add(lay::GROUP_X[s], 16.8f, selLegends[s], fine());

		// Cycle tower. 1-8 / CYCLE / CYC labels sit BELOW their knobs: the VU
		// above leaves no room overhead.
		silk->add(lay::CYC_X[0], lay::CYC_LBL_Y, "1-8", re::SZ_LABEL, cream);
		silk->add(lay::CYC_X[1], lay::CYC_LBL_Y, "CYCLE", re::SZ_LABEL, cream);
		silk->add(lay::CYC_X[2], lay::CYC_LBL_Y, "LOOP", re::SZ_LABEL, cream);
		silk->add(lay::CYC_BTN_X, lay::CYC2_LBL_Y, "CYC", re::SZ_LABEL, cream);
		// Deck tape type: per-slot marks aligned over the switch thumbs.
		// I / II / IV — cassette formulation classes, the way period decks
		// marked the selector (narrower than NM/CH/MT at slot pitch, too).
		const char* tapeSlots[] = {"I", "II", "IV"};
		for (int i = 0; i < 3; i++)
			silk->add(lay::TAPE_TYPE_X + (i - 1) * (11.f / 3.f), lay::TAPE_SLOT_Y,
				tapeSlots[i], fine());

		// Two-word labels take a double space: at a 1.9mm cap the font's
		// native word space collapses under ink gain (MODAMT), so the break
		// is widened to ~0.7mm the way a print setter would.
		const char* rowANames[] = {"MOD  AMT", "MOD  SPD", "HPF", "LPF", "RES",
			"GATE", "ANMLY", NULL, "NOISE", "MECH"};
		for (int i = 0; i < 10; i++)
			if (rowANames[i])
				silk->add(lay::ax(i), lay::ROW_A_LBL_Y, rowANames[i],
					re::SZ_LABEL, cream);
		// Anomaly polarity: marks BELOW the thumbs, on the row's own label
		// baseline — every control in row A carries its text underneath, and
		// the row rhythm outranks cross-panel switch symmetry. On the label
		// baseline they take the label size, like everything else on it.
		const char* polSlots[] = {"-", "0", "+"};
		for (int i = 0; i < 3; i++)
			silk->add(lay::ax(7) + (i - 1) * (11.f / 3.f), lay::ROW_A_LBL_Y,
				polSlots[i]);

		const char* rowBNames[] = {"TIME", "FDBK", "TAPE  IN", "TP  LVL",
			"DRY  LVL", "OUT  DRV", "OUT", NULL, "STP", "PAUSE",
			"RW", "FF", "MTR"};
		for (int i = 0; i < 13; i++)
			if (rowBNames[i])
				silk->add(lay::ROW_B_X[i], lay::ROW_B_LBL_Y, rowBNames[i],
					re::SZ_LABEL, cream);
		// Transport slots: the machine's three states under their segments —
		// condensed so a full word fits each 6.3mm slot at label height.
		const char* transSlots[] = {"ECHO", "PLAY", "LOOP"};
		for (int i = 0; i < 3; i++) {
			Style slot = head(re::SZ_LABEL, cream, 0.04f);
			silk->add(lay::ROW_B_X[7] + (i - 1) * (19.f / 3.f), lay::ROW_B_LBL_Y,
				transSlots[i], slot);
		}

		// Jack group headers (centered over each plate). Output groups get
		// inverted chips — the Eurorack marker for "this is an output".
		silk->add(lay::HDR_X[0], lay::HDR_Y, "IN", head(re::SZ_LABEL, cream));
		silk->add(lay::HDR_X[1], lay::HDR_Y, "MODULATION",
			head(re::SZ_LABEL, cream));
		silk->add(lay::HDR_X[2], lay::HDR_Y, "CONTROL", head(re::SZ_LABEL, cream));
		silk->add(lay::HDR_X[3], lay::HDR_Y, "TRIGGER", head(re::SZ_LABEL, cream));
		silk->add(lay::HDR_X[4], lay::HDR_Y, "SET CV OUT",
			chip(re::SZ_LABEL, cream, re::PANEL_BG));
		silk->add(lay::HDR_X[5], lay::HDR_Y, "OUT",
			chip(re::SZ_LABEL, cream, re::PANEL_BG));

		// Per-jack abbreviations (the SET-out discs carry W/G/B color) — the
		// same Label face and size as the knob names, dimmed one step: at
		// browse scale the macro controls stay the headline tier and the
		// jack bay reads as the secondary field it is.
		auto jlabel = [&](float x, const char* t) {
			silk->add(x, lay::JLBL_Y, t, re::SZ_LABEL, dim);
		};
		jlabel(lay::IN_X[0], "L");
		jlabel(lay::IN_X[1], "R");
		const char* modNames[] = {"DRY", "DRV", "TPIN", "MAMT", "MSPD", "ANM", "SLIP"};
		for (int i = 0; i < 7; i++)
			jlabel(lay::MOD_X0 + i * lay::JACK_PITCH, modNames[i]);
		const char* ctrlNames[] = {"MTR", "TPLV", "RES", "V/OCT", "POS"};
		for (int i = 0; i < 5; i++) {
			if (i == 3) {
				// V/OCT: the V–slash pair collides at default metrics and
				// reads as an ink-bleed defect — open the whole string.
				Style s; s.color = dim; s.tracking = 0.12f;
				silk->add(lay::CTRL_X0 + i * lay::JACK_PITCH, lay::JLBL_Y,
					"V/OCT", s);
			} else
				jlabel(lay::CTRL_X0 + i * lay::JACK_PITCH, ctrlNames[i]);
		}
		const char* trigNames[] = {"REC", "LOOP", "TAP", "CLK"};
		for (int i = 0; i < 4; i++)
			jlabel(lay::TRIG_X0 + i * lay::JACK_PITCH, trigNames[i]);
		const char* setNms[] = {"WHT", "GRY", "BLK", "EOC"};
		for (int i = 0; i < 4; i++)
			jlabel(lay::SET_X0 + i * lay::JACK_PITCH, setNms[i]);
		jlabel(lay::OUT_X[0], "L");
		jlabel(lay::OUT_X[1], "R");

		for (int i = 0; i < 8; i++)
			silk->add(lay::posX(i), lay::POS_NUM_Y,
				string::f("%d", i + 1), re::SZ_LABEL, dim);
		addChild(silk);
	}

	void appendContextMenu(Menu* menu) override {
		ReDeemer* module = getModule<ReDeemer>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Machine room"));
		menu->addChild(createMenuLabel(string::f("Tape wear: %.0f%%%s",
			module->aAge.load() * 100.f,
			!module->agingOn ? " (aging off)"
			                 : module->agingFreeze ? " (frozen)" : "")));

		// The tape drawer, grouped by tier. Ranges mirror the tier comments in
		// te2-dsp stock.rs (index order frozen by the C ABI); any stock added
		// upstream beyond the known table still shows up, ungrouped.
		menu->addChild(createSubmenuItem("Tape stock",
			stockDisplayName(module->stock),
			[module](Menu* sub) {
				struct Tier { const char* name; int first, last; };
				static const Tier tiers[] = {
					{"Premium", 0, 5},
					{"Standard", 6, 8},
					{"Budget", 9, 13},
				};
				auto stockItem = [module, sub](int i) {
					sub->addChild(createCheckMenuItem(stockDisplayName(i), "",
						[module, i]() { return module->stock == i; },
						[module, i]() {
							module->stock = i;
							// A new cassette sets the deck's tape-type switch
							// to its native type, as on the desktop plugin.
							APP->engine->setParamValue(module,
								ReDeemer::TAPE_TYPE_PARAM,
								(float) te2_stock_kind(i));
						}));
				};
				for (const Tier& t : tiers) {
					sub->addChild(createMenuLabel(t.name));
					for (int i = t.first; i <= t.last && i < te2_stock_count(); i++)
						stockItem(i);
				}
				for (int i = STOCK_DISPLAY_N; i < te2_stock_count(); i++)
					stockItem(i);
			}));

		// One three-state control instead of two toggles about one feature.
		menu->addChild(createIndexSubmenuItem("Tape aging",
			{"Off", "On (tape wears as it runs)", "Frozen (keep current wear)"},
			[module]() -> size_t {
				if (!module->agingOn)
					return 0;
				return module->agingFreeze ? 2 : 1;
			},
			[module](size_t i) {
				module->agingOn = (i != 0);
				module->agingFreeze = (i == 2);
			}));
		menu->addChild(createIndexSubmenuItem("Quality (oversampling)",
			{"Eco (2x)", "Standard (4x)", "Ultra (8x)"},
			[module]() { return (size_t) module->quality; },
			[module](size_t i) { module->quality = (int) i; }));
		menu->addChild(createMenuItem(
			"New cassette (wipe tape + wear)", "",
			[module]() {
				module->ejectRequest.store(true, std::memory_order_relaxed);
			}));
	}
};

Model* modelReDeemer = createModel<ReDeemer, ReDeemerWidget>("ReDeemer");
