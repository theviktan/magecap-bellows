#include <doctest/doctest.h>

#include "Bellows/Audio/AudioEffects.h"
#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Audio/AudioMixer.h"

#include <miniaudio.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>
#include <vector>

using namespace Bellows;

namespace {

	constexpr uint32_t c_Rate = 48000;

	// A stereo sine, both channels alike.
	std::vector<float> Sine(float frequency, float amplitude, uint32_t frames)
	{
		std::vector<float> samples(frames * 2);
		for (uint32_t i = 0; i < frames; i++)
		{
			const float value = amplitude * std::sin(2.0f * std::numbers::pi_v<float> * frequency * static_cast<float>(i) / c_Rate);
			samples[i * 2] = value;
			samples[i * 2 + 1] = value;
		}
		return samples;
	}

	// Root mean square of the left channel from 'first' on (after a filter or envelope has settled).
	float Level(const std::vector<float>& samples, uint32_t first)
	{
		double sum = 0.0;
		uint32_t count = 0;
		for (size_t i = static_cast<size_t>(first) * 2; i < samples.size(); i += 2, count++)
			sum += static_cast<double>(samples[i]) * samples[i];
		return count ? static_cast<float>(std::sqrt(sum / count)) : 0.0f;
	}

	float Decibels(float ratio)
	{
		return 20.0f * std::log10(ratio);
	}

	std::vector<float> Run(AudioEffectType type, std::vector<float> samples, const std::vector<std::pair<const char*, float>>& settings = {})
	{
		AudioEffectConfig config = AudioEffectConfig::Make(type);
		for (const auto& [name, value] : settings)
			REQUIRE(config.Set(name, value));
		std::unique_ptr<AudioEffectProcessor> processor = AudioEffectProcessor::Create(type, 2, c_Rate);
		processor->Configure(config);
		// In blocks of 480 frames, as the audio thread hands them over.
		for (size_t at = 0; at < samples.size(); at += 960)
			processor->Process(samples.data() + at, static_cast<uint32_t>(std::min<size_t>(480, (samples.size() - at) / 2)));
		return samples;
	}

}

TEST_CASE("Audio effects: every effect has its settings, names and ranges")
{
	CHECK(AudioEffects::GetTypes().size() == 6);
	for (AudioEffectType type : AudioEffects::GetTypes())
	{
		CHECK(AudioEffects::FromName(AudioEffects::GetName(type)) == type);
		CHECK(AudioEffects::FromFileName(AudioEffects::GetFileName(type)) == type);
		const std::vector<AudioEffectSetting>& settings = AudioEffects::GetSettings(type);
		REQUIRE(settings.size() <= AudioEffects::MaxSettings);
		const AudioEffectConfig config = AudioEffectConfig::Make(type);
		for (size_t i = 0; i < settings.size(); i++)
		{
			CHECK(settings[i].Min <= settings[i].Default);
			CHECK(settings[i].Default <= settings[i].Max);
			CHECK(config.Values[i] == settings[i].Default);
		}
	}
	CHECK_FALSE(AudioEffects::FromName("chorus"));
	AudioEffectConfig filter = AudioEffectConfig::Make(AudioEffectType::LowPass);
	CHECK(filter.Set("cutoff", 50000.0f));
	CHECK(filter.Get("cutoff") == 20000.0f);
	CHECK(filter.Set("cutoff", std::nanf("")));
	CHECK(filter.Get("cutoff") == 1000.0f);
	CHECK_FALSE(filter.Set("room_size", 0.5f));
}

TEST_CASE("Audio effects: the filters let through what they should and turn down what they shouldn't")
{
	// A low-pass at 500 Hz: a 100 Hz tone passes, an 8 kHz tone is down by more than 40 dB.
	const float low = Level(Run(AudioEffectType::LowPass, Sine(100.0f, 0.5f, c_Rate / 2), { { "cutoff", 500.0f } }), 4800);
	const float high = Level(Run(AudioEffectType::LowPass, Sine(8000.0f, 0.5f, c_Rate / 2), { { "cutoff", 500.0f } }), 4800);
	const float input = Level(Sine(100.0f, 0.5f, c_Rate / 2), 4800);
	CHECK(Decibels(low / input) > -1.0f);
	CHECK(Decibels(high / input) < -40.0f);

	// A high-pass at 2 kHz: the other way round.
	const float highPassLow = Level(Run(AudioEffectType::HighPass, Sine(100.0f, 0.5f, c_Rate / 2), { { "cutoff", 2000.0f } }), 4800);
	const float highPassHigh = Level(Run(AudioEffectType::HighPass, Sine(8000.0f, 0.5f, c_Rate / 2), { { "cutoff", 2000.0f } }), 4800);
	CHECK(Decibels(highPassLow / input) < -40.0f);
	CHECK(Decibels(highPassHigh / input) > -1.0f);

	// At the cutoff, with a flat resonance, the tone is about 3 dB down; more resonance lifts it.
	const float atCutoff = Level(Run(AudioEffectType::LowPass, Sine(1000.0f, 0.5f, c_Rate / 2), { { "cutoff", 1000.0f } }), 4800);
	const float resonant = Level(Run(AudioEffectType::LowPass, Sine(1000.0f, 0.5f, c_Rate / 2), { { "cutoff", 1000.0f }, { "resonance", 4.0f } }), 4800);
	CHECK(Decibels(atCutoff / input) == doctest::Approx(-3.0f).epsilon(0.1));
	CHECK(Decibels(resonant / input) > 10.0f);
}

TEST_CASE("Audio effects: the delay echoes after its time, and its echoes fade with the feedback")
{
	// One click, then silence: echoes at 0.1 s, 0.2 s... each half the last.
	std::vector<float> samples(static_cast<size_t>(c_Rate) * 2, 0.0f);	// One second, stereo
	samples[0] = samples[1] = 1.0f;
	samples = Run(AudioEffectType::Delay, samples, { { "time", 0.1f }, { "feedback", 0.5f }, { "wet", 1.0f }, { "dry", 1.0f } });
	const uint32_t step = c_Rate / 10;
	CHECK(samples[0] == 1.0f);
	CHECK(samples[static_cast<size_t>(step) * 2] == doctest::Approx(1.0f));
	CHECK(samples[static_cast<size_t>(step) * 2 * 2] == doctest::Approx(0.5f));
	CHECK(samples[static_cast<size_t>(step) * 3 * 2] == doctest::Approx(0.25f));
	// Nothing between the echoes.
	CHECK(samples[static_cast<size_t>(step / 2) * 2] == 0.0f);
}

TEST_CASE("Audio effects: the reverb rings on after the sound, longer in a bigger room, and fades")
{
	auto tail = [](float roomSize)
	{
		std::vector<float> samples(static_cast<size_t>(c_Rate) * 4 * 2, 0.0f);	// Four seconds, stereo
		for (uint32_t i = 0; i < 480; i++)
			samples[i * 2] = samples[i * 2 + 1] = 0.5f * std::sin(static_cast<float>(i));
		return Run(AudioEffectType::Reverb, samples, { { "room_size", roomSize }, { "wet", 0.5f }, { "dry", 0.0f } });
	};
	const std::vector<float> small = tail(0.2f);
	const std::vector<float> large = tail(0.95f);
	for (float sample : large)
		REQUIRE(std::isfinite(sample));
	// Still ringing half a second later, more so in the big room; fading by four seconds.
	auto levelAt = [](const std::vector<float>& samples, float seconds)
	{
		const uint32_t first = static_cast<uint32_t>(seconds * c_Rate);
		return Level(std::vector<float>(samples.begin() + first * 2, samples.begin() + (first + 4800) * 2), 0);
	};
	CHECK(levelAt(large, 0.5f) > 1e-4f);
	CHECK(levelAt(large, 0.5f) > levelAt(small, 0.5f) * 4.0f);
	CHECK(levelAt(large, 3.8f) < levelAt(large, 0.5f) * 0.25f);
	// The width spreads the two sides apart.
	CHECK(large[c_Rate] != large[c_Rate + 1]);
}

TEST_CASE("Audio effects: the compressor turns down what's over the threshold by its ratio")
{
	// A tone peaking at 0 dB, threshold -20 dB, ratio 4: 20 dB over comes out 5 dB over, 15 dB down.
	const std::vector<float> input = Sine(440.0f, 1.0f, c_Rate);
	const std::vector<float> output = Run(AudioEffectType::Compressor, input,
		{ { "threshold", -20.0f }, { "ratio", 4.0f }, { "attack", 1.0f }, { "release", 300.0f } });
	CHECK(Decibels(Level(output, c_Rate / 2) / Level(input, c_Rate / 2)) == doctest::Approx(-15.0f).epsilon(0.07));
	// Under the threshold, nothing changes; makeup turns everything up.
	const std::vector<float> quiet = Sine(440.0f, 0.05f, c_Rate);
	CHECK(Level(Run(AudioEffectType::Compressor, quiet, { { "threshold", -20.0f } }), c_Rate / 2) == doctest::Approx(Level(quiet, c_Rate / 2)).epsilon(0.001));
	CHECK(Decibels(Level(Run(AudioEffectType::Compressor, quiet, { { "threshold", -20.0f }, { "makeup", 6.0f } }), c_Rate / 2) / Level(quiet, c_Rate / 2))
		== doctest::Approx(6.0f).epsilon(0.01));
}

TEST_CASE("Audio effects: nothing gets past the limiter's ceiling")
{
	std::mt19937 random(7);
	std::uniform_real_distribution<float> loud(-4.0f, 4.0f);
	std::vector<float> samples(c_Rate * 2);
	for (float& sample : samples)
		sample = loud(random);
	const float ceiling = std::pow(10.0f, -6.0f / 20.0f);
	for (float sample : Run(AudioEffectType::Limiter, samples, { { "ceiling", -6.0f } }))
		REQUIRE(std::abs(sample) <= ceiling + 1e-6f);
	// Quiet sound passes untouched.
	const std::vector<float> quiet = Sine(440.0f, 0.1f, 4800);
	const std::vector<float> through = Run(AudioEffectType::Limiter, quiet, { { "ceiling", -6.0f } });
	for (size_t i = 0; i < quiet.size(); i++)
		REQUIRE(through[i] == doctest::Approx(quiet[i]));
}

TEST_CASE("Audio mixer: buses, outputs and effects are kept sound, and saved in the project file")
{
	AudioMixerConfig mixer;
	CHECK(mixer.GetNames() == std::vector<std::string> { "Master", "Music", "Effects" });
	CHECK(mixer.CheckNewName("Voice") == std::nullopt);
	CHECK(mixer.CheckNewName("Music").has_value());
	CHECK(mixer.CheckNewName("").has_value());
	CHECK(mixer.CheckNewName(std::string(40, 'a')).has_value());
	CHECK(mixer.CheckNewName(" Voice").has_value());

	mixer.Buses.push_back({ "Voice", "Music", 0.8f, { AudioEffectConfig::Make(AudioEffectType::HighPass) } });
	mixer.Buses.push_back({ "Radio", "Voice", 1.0f, {} });
	CHECK(mixer.WouldLoop("Voice", "Radio"));
	CHECK_FALSE(mixer.WouldLoop("Radio", "Music"));
	// A loop, a missing output and a duplicate name are put right.
	mixer.Find("Voice")->Output = "Radio";
	mixer.Buses.push_back({ "Lost", "Nowhere", 1.0f, {} });
	mixer.Buses.push_back({ "Radio", "Master", 1.0f, {} });
	mixer.Normalize();
	CHECK(mixer.GetNames() == std::vector<std::string> { "Master", "Music", "Effects", "Voice", "Radio", "Lost" });
	CHECK((mixer.Find("Voice")->Output == "Master" || mixer.Find("Radio")->Output == "Master"));
	CHECK(mixer.Find("Lost")->Output == "Master");
	CHECK(mixer.Find("Master")->Output.empty());

	mixer.Find("Master")->Effects.push_back(AudioEffectConfig::Make(AudioEffectType::Limiter));
	REQUIRE(mixer.Find("Voice")->Effects[0].Set("cutoff", 300.0f));
	mixer.Find("Voice")->Effects[0].Enabled = false;
	const Json json = mixer.ToJson();
	CHECK(json["Buses"][3]["Effects"][0]["Type"] == "HighPass");
	CHECK(json["Buses"][3]["Effects"][0]["Cutoff"] == 300.0);
	const AudioMixerConfig loaded = AudioMixerConfig::FromJson(json);
	CHECK(loaded.ToJson() == json);
	CHECK_FALSE(loaded.Find("Voice")->Effects[0].Enabled);

	// A project file from before 0.10 has only the three volumes.
	const AudioMixerConfig old = AudioMixerConfig::FromJson(Json { { "Master", 0.9 }, { "Music", 0.3 }, { "Effects", 1.0 } });
	CHECK(old.GetNames() == std::vector<std::string> { "Master", "Music", "Effects" });
	CHECK(old.Find("Music")->Volume == doctest::Approx(0.3f));
	CHECK(old.Find("Master")->Volume == doctest::Approx(0.9f));
	// Damaged entries are left out, never trusted.
	const AudioMixerConfig damaged = AudioMixerConfig::FromJson(Json::parse(R"({ "Buses": [ 4, { "Name": "X", "Volume": "loud",
		"Effects": [ { "Type": "Chorus" }, { "Type": "Delay", "Time": 99 }, "x" ] } ] })"));
	CHECK(damaged.GetNames() == std::vector<std::string> { "Master", "Music", "Effects", "X" });
	REQUIRE(damaged.Find("X")->Effects.size() == 1);
	CHECK(damaged.Find("X")->Effects[0].Get("time") == 2.0f);
}

TEST_CASE("Audio mixer: sound runs through each bus's effects, into the bus it feeds")
{
	REQUIRE(AudioEngine::IsInitialized());
	ma_engine* engine = AudioEngine::GetEngine();
	const uint32_t channels = ma_engine_get_channels(engine);

	AudioMixerConfig mixer;
	mixer.Buses.push_back({ "Voice", "Music", 1.0f, {} });
	AudioEngine::ApplyMixer(mixer);
	CHECK(AudioEngine::GetBusNames() == std::vector<std::string> { "Master", "Music", "Effects", "Voice" });
	REQUIRE(AudioEngine::GetBusGroup("Voice") != nullptr);

	// An 8 kHz tone on Voice.
	ma_waveform tone;
	const ma_waveform_config toneConfig = ma_waveform_config_init(ma_format_f32, channels, ma_engine_get_sample_rate(engine), ma_waveform_type_sine, 0.25, 8000.0);
	REQUIRE(ma_waveform_init(&toneConfig, &tone) == MA_SUCCESS);
	ma_sound sound;
	REQUIRE(ma_sound_init_from_data_source(engine, &tone, MA_SOUND_FLAG_NO_SPATIALIZATION, AudioEngine::GetBusGroup("Voice"), &sound) == MA_SUCCESS);
	REQUIRE(ma_sound_start(&sound) == MA_SUCCESS);
	auto listen = [&]()
	{
		std::vector<float> output(static_cast<size_t>(9600) * channels);
		ma_engine_read_pcm_frames(engine, output.data(), 9600, nullptr);
		std::vector<float> stereo(9600 * 2);
		for (size_t i = 0; i < 9600; i++)
			stereo[i * 2] = stereo[i * 2 + 1] = output[i * channels];
		return Level(stereo, 4800);
	};
	const float plain = listen();
	CHECK(plain > 0.1f);

	// A low-pass on Voice muffles it; one on Music, which Voice feeds, does too.
	const std::optional<size_t> filter = AudioEngine::AddBusEffect("Voice", AudioEffectType::LowPass);
	REQUIRE(filter == 0u);
	CHECK(AudioEngine::SetBusEffectValue("Voice", 0, "cutoff", 300.0f));
	CHECK(Decibels(listen() / plain) < -30.0f);
	// Turned off, it lets the tone through again; on, it muffles it again.
	CHECK(AudioEngine::SetBusEffectEnabled("Voice", 0, false));
	listen();
	CHECK(Decibels(listen() / plain) > -1.0f);
	CHECK(AudioEngine::SetBusEffectEnabled("Voice", 0, true));
	listen();
	CHECK(Decibels(listen() / plain) < -30.0f);
	CHECK(AudioEngine::RemoveBusEffect("Voice", 0));
	CHECK(AudioEngine::AddBusEffect("Music", AudioEffectType::LowPass) == 0u);
	CHECK(AudioEngine::SetBusEffectValue("Music", 0, "cutoff", 300.0f));
	CHECK(Decibels(listen() / plain) < -30.0f);
	// Muting Music silences Voice, which goes through it.
	CHECK(AudioEngine::RemoveBusEffect("Music", 0));
	CHECK(AudioEngine::SetBusMuted("Music", true));
	CHECK(listen() < 1e-4f);
	CHECK(AudioEngine::SetBusMuted("Music", false));

	// A limiter on Master keeps the loudest sound under its ceiling.
	AudioEngine::SetBusVolume("Voice", 4.0f);
	CHECK(AudioEngine::AddBusEffect("Master", AudioEffectType::Limiter) == 0u);
	CHECK(AudioEngine::SetBusEffectValue("Master", 0, "ceiling", -12.0f));
	std::vector<float> loud(static_cast<size_t>(4800) * channels);
	ma_engine_read_pcm_frames(engine, loud.data(), 4800, nullptr);
	for (float sample : loud)
		REQUIRE(std::abs(sample) <= std::pow(10.0f, -12.0f / 20.0f) + 1e-5f);

	// Limits: unknown buses, indexes and settings are refused; a chain holds 8 effects.
	CHECK_FALSE(AudioEngine::AddBusEffect("Nowhere", AudioEffectType::Delay));
	CHECK_FALSE(AudioEngine::SetBusEffectValue("Master", 5, "ceiling", 0.0f));
	CHECK_FALSE(AudioEngine::SetBusEffectValue("Master", 0, "cutoff", 0.0f));
	for (size_t i = 1; i < AudioMixerConfig::MaxEffects; i++)
		CHECK(AudioEngine::AddBusEffect("Effects", AudioEffectType::Reverb));
	CHECK(AudioEngine::AddBusEffect("Effects", AudioEffectType::Reverb));
	CHECK_FALSE(AudioEngine::AddBusEffect("Effects", AudioEffectType::Reverb));

	ma_sound_uninit(&sound);
	ma_waveform_uninit(&tone);
	// The next tests start from the plain mixer.
	AudioEngine::ApplyMixer(AudioMixerConfig());
	CHECK(AudioEngine::GetBusNames() == std::vector<std::string> { "Master", "Music", "Effects" });
	CHECK(AudioEngine::GetMixer().Find("Effects")->Effects.empty());
}
