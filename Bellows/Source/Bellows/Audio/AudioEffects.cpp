#include "bwpch.h"
#include "Bellows/Audio/AudioEffects.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Bellows {

	namespace {

		struct EffectInfo
		{
			AudioEffectType Type;
			const char* Name;
			const char* FileName;
			const char* Label;
			std::vector<AudioEffectSetting> Settings;
		};

		const std::vector<EffectInfo>& GetInfos()
		{
			static const std::vector<EffectInfo> s_Infos = {
				{ AudioEffectType::LowPass, "low_pass", "LowPass", "Low-pass filter", {
					{ "cutoff", "Cutoff", 20.0f, 20000.0f, 1000.0f, "Hz", "Sounds above this pitch are turned down: lower sounds muffled, as through a wall or underwater" },
					{ "resonance", "Resonance", 0.1f, 10.0f, 0.707f, "", "How much the sound right at the cutoff stands out (0.707 is flat)" } } },
				{ AudioEffectType::HighPass, "high_pass", "HighPass", "High-pass filter", {
					{ "cutoff", "Cutoff", 20.0f, 20000.0f, 200.0f, "Hz", "Sounds below this pitch are turned down: higher sounds thin, as on a radio or phone" },
					{ "resonance", "Resonance", 0.1f, 10.0f, 0.707f, "", "How much the sound right at the cutoff stands out (0.707 is flat)" } } },
				{ AudioEffectType::Reverb, "reverb", "Reverb", "Reverb", {
					{ "room_size", "Room size", 0.0f, 1.0f, 0.5f, "", "How long the echoes of the room last: small rooms near 0, halls and caves near 1" },
					{ "damping", "Damping", 0.0f, 1.0f, 0.5f, "", "How quickly high sounds die away in the echoes (soft rooms damp more)" },
					{ "width", "Width", 0.0f, 1.0f, 1.0f, "", "How wide the echoes spread between left and right" },
					{ "wet", "Wet", 0.0f, 1.0f, 0.3f, "", "How loud the echoes are" },
					{ "dry", "Dry", 0.0f, 1.0f, 1.0f, "", "How loud the sound itself is" } } },
				{ AudioEffectType::Delay, "delay", "Delay", "Delay", {
					{ "time", "Time", 0.01f, 2.0f, 0.35f, "s", "Time between the sound and its echo" },
					{ "feedback", "Feedback", 0.0f, 0.95f, 0.35f, "", "How much of each echo comes back again (0: one echo)" },
					{ "wet", "Wet", 0.0f, 1.0f, 0.4f, "", "How loud the echoes are" },
					{ "dry", "Dry", 0.0f, 1.0f, 1.0f, "", "How loud the sound itself is" } } },
				{ AudioEffectType::Compressor, "compressor", "Compressor", "Compressor", {
					{ "threshold", "Threshold", -60.0f, 0.0f, -18.0f, "dB", "Sound louder than this is turned down" },
					{ "ratio", "Ratio", 1.0f, 20.0f, 4.0f, ":1", "How much it's turned down: at 4, sound 8 dB over the threshold comes out 2 dB over" },
					{ "attack", "Attack", 0.1f, 200.0f, 10.0f, "ms", "How quickly it turns down a sound that gets loud" },
					{ "release", "Release", 5.0f, 2000.0f, 120.0f, "ms", "How quickly it lets the sound back up once it's quieter" },
					{ "makeup", "Makeup", 0.0f, 24.0f, 0.0f, "dB", "Turns everything up afterwards, to make up for what was turned down" } } },
				{ AudioEffectType::Limiter, "limiter", "Limiter", "Limiter", {
					{ "ceiling", "Ceiling", -24.0f, 0.0f, -1.0f, "dB", "The loudest the sound can be: nothing gets past it" },
					{ "release", "Release", 1.0f, 1000.0f, 50.0f, "ms", "How quickly it lets the sound back up after a loud moment" } } },
			};
			return s_Infos;
		}

		const EffectInfo& GetInfo(AudioEffectType type)
		{
			for (const EffectInfo& info : GetInfos())
			{
				if (info.Type == type)
					return info;
			}
			return GetInfos().front();
		}

		float DecibelsToGain(float decibels)
		{
			return std::pow(10.0f, decibels / 20.0f);
		}

		// A sample count's per-sample smoothing factor: how much of the old value stays each sample for
		// it to move 63% of the way in 'milliseconds'.
		float SmoothingFactor(float milliseconds, uint32_t sampleRate)
		{
			const float samples = std::max(milliseconds * 0.001f * static_cast<float>(sampleRate), 1.0f);
			return std::exp(-1.0f / samples);
		}

		// Low- and high-pass filters: the RBJ audio cookbook's biquads, one per channel, in transposed direct
		// form II (in doubles, so low cutoffs stay stable).
		class BiquadFilter final : public AudioEffectProcessor
		{
		public:
			BiquadFilter(bool highPass, uint32_t channels, uint32_t sampleRate)
				: m_HighPass(highPass), m_Channels(channels), m_SampleRate(sampleRate), m_State(channels)
			{
			}

			void Configure(const AudioEffectConfig& config) override
			{
				const double nyquist = 0.5 * m_SampleRate;
				const double cutoff = std::clamp(static_cast<double>(config.Values[0]), 10.0, nyquist * 0.98);
				const double q = std::max(static_cast<double>(config.Values[1]), 0.05);
				const double w0 = 2.0 * std::numbers::pi * cutoff / m_SampleRate;
				const double cosine = std::cos(w0);
				const double alpha = std::sin(w0) / (2.0 * q);
				const double a0 = 1.0 + alpha;
				if (m_HighPass)
				{
					m_B0 = (1.0 + cosine) * 0.5 / a0;
					m_B1 = -(1.0 + cosine) / a0;
				}
				else
				{
					m_B0 = (1.0 - cosine) * 0.5 / a0;
					m_B1 = (1.0 - cosine) / a0;
				}
				m_B2 = m_B0;
				m_A1 = -2.0 * cosine / a0;
				m_A2 = (1.0 - alpha) / a0;
			}

			void Process(float* samples, uint32_t frames) override
			{
				for (uint32_t frame = 0; frame < frames; frame++)
				{
					for (uint32_t channel = 0; channel < m_Channels; channel++)
					{
						float& sample = samples[frame * m_Channels + channel];
						State& state = m_State[channel];
						const double x = sample;
						const double y = m_B0 * x + state.Z1;
						state.Z1 = m_B1 * x - m_A1 * y + state.Z2;
						state.Z2 = m_B2 * x - m_A2 * y;
						sample = static_cast<float>(y);
					}
				}
			}

			void Reset() override
			{
				std::fill(m_State.begin(), m_State.end(), State {});
			}

		private:
			struct State
			{
				double Z1 = 0.0;
				double Z2 = 0.0;
			};
			bool m_HighPass;
			uint32_t m_Channels;
			uint32_t m_SampleRate;
			double m_B0 = 1.0, m_B1 = 0.0, m_B2 = 0.0, m_A1 = 0.0, m_A2 = 0.0;
			std::vector<State> m_State;
		};

		// An echo: each channel's sound comes back 'time' later, and part of each echo comes back again.
		class DelayEffect final : public AudioEffectProcessor
		{
		public:
			DelayEffect(uint32_t channels, uint32_t sampleRate)
				: m_Channels(channels), m_SampleRate(sampleRate),
				m_Length(static_cast<size_t>(2.0 * sampleRate) + 2), m_Buffer(m_Length * channels, 0.0f)
			{
			}

			void Configure(const AudioEffectConfig& config) override
			{
				m_DelaySamples = std::clamp(config.Values[0] * static_cast<float>(m_SampleRate), 1.0f, static_cast<float>(m_Length - 2));
				m_Feedback = config.Values[1];
				m_Wet = config.Values[2];
				m_Dry = config.Values[3];
			}

			void Process(float* samples, uint32_t frames) override
			{
				const size_t whole = static_cast<size_t>(m_DelaySamples);
				const float fraction = m_DelaySamples - static_cast<float>(whole);
				for (uint32_t frame = 0; frame < frames; frame++)
				{
					const size_t first = (m_Write + m_Length - whole) % m_Length;
					const size_t second = (first + m_Length - 1) % m_Length;
					for (uint32_t channel = 0; channel < m_Channels; channel++)
					{
						float& sample = samples[frame * m_Channels + channel];
						// Between two stored samples, for a delay that isn't a whole number of samples.
						const float echo = m_Buffer[first * m_Channels + channel] * (1.0f - fraction) + m_Buffer[second * m_Channels + channel] * fraction;
						m_Buffer[m_Write * m_Channels + channel] = sample + echo * m_Feedback;
						sample = sample * m_Dry + echo * m_Wet;
					}
					m_Write = (m_Write + 1) % m_Length;
				}
			}

			void Reset() override
			{
				std::fill(m_Buffer.begin(), m_Buffer.end(), 0.0f);
			}

		private:
			uint32_t m_Channels;
			uint32_t m_SampleRate;
			size_t m_Length;
			std::vector<float> m_Buffer;
			size_t m_Write = 0;
			float m_DelaySamples = 1.0f;
			float m_Feedback = 0.0f;
			float m_Wet = 0.0f;
			float m_Dry = 1.0f;
		};

		// Reverb after Jezar's public-domain Freeverb: eight damped comb filters into four all-pass filters
		// for each of the left and right sides, the right side's a little longer so the two differ.
		class ReverbEffect final : public AudioEffectProcessor
		{
		public:
			ReverbEffect(uint32_t channels, uint32_t sampleRate)
				: m_Channels(channels)
			{
				// Freeverb's lengths are for 44.1 kHz; other rates scale them, so a room sounds the same size.
				const float scale = static_cast<float>(sampleRate) / 44100.0f;
				static constexpr int c_Combs[] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
				static constexpr int c_AllPasses[] = { 556, 441, 341, 225 };
				static constexpr int c_StereoSpread = 23;
				for (int side = 0; side < 2; side++)
				{
					for (int i = 0; i < 8; i++)
						m_Combs[side][i].Buffer.assign(static_cast<size_t>(std::max(1.0f, (c_Combs[i] + side * c_StereoSpread) * scale)), 0.0f);
					for (int i = 0; i < 4; i++)
						m_AllPasses[side][i].Buffer.assign(static_cast<size_t>(std::max(1.0f, (c_AllPasses[i] + side * c_StereoSpread) * scale)), 0.0f);
				}
			}

			void Configure(const AudioEffectConfig& config) override
			{
				m_Feedback = config.Values[0] * 0.28f + 0.7f;
				m_Damping = config.Values[1] * 0.4f;
				const float width = config.Values[2];
				const float wet = config.Values[3] * 3.0f;
				m_Wet1 = wet * (width * 0.5f + 0.5f);
				m_Wet2 = wet * ((1.0f - width) * 0.5f);
				m_Dry = config.Values[4];
			}

			void Process(float* samples, uint32_t frames) override
			{
				const bool stereo = m_Channels >= 2;
				for (uint32_t frame = 0; frame < frames; frame++)
				{
					float* at = samples + frame * m_Channels;
					const float left = at[0];
					const float right = stereo ? at[1] : at[0];
					const float input = (left + right) * 0.015f;
					float outLeft = 0.0f;
					float outRight = 0.0f;
					for (int i = 0; i < 8; i++)
					{
						outLeft += m_Combs[0][i].Process(input, m_Feedback, m_Damping);
						outRight += m_Combs[1][i].Process(input, m_Feedback, m_Damping);
					}
					for (int i = 0; i < 4; i++)
					{
						outLeft = m_AllPasses[0][i].Process(outLeft);
						outRight = m_AllPasses[1][i].Process(outRight);
					}
					if (stereo)
					{
						at[0] = left * m_Dry + outLeft * m_Wet1 + outRight * m_Wet2;
						at[1] = right * m_Dry + outRight * m_Wet1 + outLeft * m_Wet2;
					}
					else
					{
						at[0] = left * m_Dry + (outLeft + outRight) * 0.5f * (m_Wet1 + m_Wet2);
					}
				}
			}

			void Reset() override
			{
				for (int side = 0; side < 2; side++)
				{
					for (Comb& comb : m_Combs[side])
					{
						std::fill(comb.Buffer.begin(), comb.Buffer.end(), 0.0f);
						comb.Store = 0.0f;
					}
					for (AllPass& allPass : m_AllPasses[side])
						std::fill(allPass.Buffer.begin(), allPass.Buffer.end(), 0.0f);
				}
			}

		private:
			struct Comb
			{
				std::vector<float> Buffer;
				size_t Index = 0;
				float Store = 0.0f;

				float Process(float input, float feedback, float damping)
				{
					const float output = Buffer[Index];
					Store = output * (1.0f - damping) + Store * damping;
					Buffer[Index] = input + Store * feedback;
					Index = (Index + 1) % Buffer.size();
					return output;
				}
			};
			struct AllPass
			{
				std::vector<float> Buffer;
				size_t Index = 0;

				float Process(float input)
				{
					const float stored = Buffer[Index];
					Buffer[Index] = input + stored * 0.5f;
					Index = (Index + 1) % Buffer.size();
					return stored - input;
				}
			};
			uint32_t m_Channels;
			std::array<std::array<Comb, 8>, 2> m_Combs;
			std::array<std::array<AllPass, 4>, 2> m_AllPasses;
			float m_Feedback = 0.84f;
			float m_Damping = 0.2f;
			float m_Wet1 = 0.0f;
			float m_Wet2 = 0.0f;
			float m_Dry = 1.0f;
		};

		// Feed-forward compressor: follows the loudest channel's level in decibels (quickly up, slowly
		// down) and turns down what's over the threshold by the ratio, the same for every channel.
		class CompressorEffect final : public AudioEffectProcessor
		{
		public:
			CompressorEffect(uint32_t channels, uint32_t sampleRate)
				: m_Channels(channels), m_SampleRate(sampleRate)
			{
			}

			void Configure(const AudioEffectConfig& config) override
			{
				m_Threshold = config.Values[0];
				m_Ratio = std::max(config.Values[1], 1.0f);
				m_Attack = SmoothingFactor(config.Values[2], m_SampleRate);
				m_Release = SmoothingFactor(config.Values[3], m_SampleRate);
				m_Makeup = config.Values[4];
			}

			void Process(float* samples, uint32_t frames) override
			{
				for (uint32_t frame = 0; frame < frames; frame++)
				{
					float* at = samples + frame * m_Channels;
					float peak = 0.0f;
					for (uint32_t channel = 0; channel < m_Channels; channel++)
						peak = std::max(peak, std::abs(at[channel]));
					const float level = 20.0f * std::log10(std::max(peak, 1e-6f));
					const float factor = level > m_Envelope ? m_Attack : m_Release;
					m_Envelope = level + (m_Envelope - level) * factor;
					const float over = m_Envelope - m_Threshold;
					const float reduction = over > 0.0f ? over * (1.0f / m_Ratio - 1.0f) : 0.0f;
					const float gain = DecibelsToGain(reduction + m_Makeup);
					for (uint32_t channel = 0; channel < m_Channels; channel++)
						at[channel] *= gain;
				}
			}

			void Reset() override
			{
				m_Envelope = -120.0f;
			}

		private:
			uint32_t m_Channels;
			uint32_t m_SampleRate;
			float m_Threshold = -18.0f;
			float m_Ratio = 4.0f;
			float m_Attack = 0.0f;
			float m_Release = 0.0f;
			float m_Makeup = 0.0f;
			float m_Envelope = -120.0f;
		};

		// Peak limiter: a sample louder than the ceiling is turned down to it at once (so nothing gets past),
		// and the gain comes back up over the release time.
		class LimiterEffect final : public AudioEffectProcessor
		{
		public:
			LimiterEffect(uint32_t channels, uint32_t sampleRate)
				: m_Channels(channels), m_SampleRate(sampleRate)
			{
			}

			void Configure(const AudioEffectConfig& config) override
			{
				m_Ceiling = DecibelsToGain(config.Values[0]);
				m_Release = SmoothingFactor(config.Values[1], m_SampleRate);
			}

			void Process(float* samples, uint32_t frames) override
			{
				for (uint32_t frame = 0; frame < frames; frame++)
				{
					float* at = samples + frame * m_Channels;
					float peak = 0.0f;
					for (uint32_t channel = 0; channel < m_Channels; channel++)
						peak = std::max(peak, std::abs(at[channel]));
					const float needed = peak > m_Ceiling ? m_Ceiling / peak : 1.0f;
					m_Gain = needed < m_Gain ? needed : needed + (m_Gain - needed) * m_Release;
					for (uint32_t channel = 0; channel < m_Channels; channel++)
						at[channel] = std::clamp(at[channel] * m_Gain, -m_Ceiling, m_Ceiling);
				}
			}

			void Reset() override
			{
				m_Gain = 1.0f;
			}

		private:
			uint32_t m_Channels;
			uint32_t m_SampleRate;
			float m_Ceiling = 1.0f;
			float m_Release = 0.0f;
			float m_Gain = 1.0f;
		};

	}

	namespace AudioEffects {

		const std::vector<AudioEffectType>& GetTypes()
		{
			static const std::vector<AudioEffectType> s_Types = [] {
				std::vector<AudioEffectType> types;
				for (const EffectInfo& info : GetInfos())
					types.push_back(info.Type);
				return types;
			}();
			return s_Types;
		}

		const char* GetName(AudioEffectType type) { return GetInfo(type).Name; }
		const char* GetFileName(AudioEffectType type) { return GetInfo(type).FileName; }
		const char* GetLabel(AudioEffectType type) { return GetInfo(type).Label; }
		const std::vector<AudioEffectSetting>& GetSettings(AudioEffectType type) { return GetInfo(type).Settings; }

		std::optional<AudioEffectType> FromName(const std::string& name)
		{
			for (const EffectInfo& info : GetInfos())
			{
				if (name == info.Name)
					return info.Type;
			}
			return std::nullopt;
		}

		std::optional<AudioEffectType> FromFileName(const std::string& name)
		{
			for (const EffectInfo& info : GetInfos())
			{
				if (name == info.FileName)
					return info.Type;
			}
			return std::nullopt;
		}

		std::optional<size_t> FindSetting(AudioEffectType type, const std::string& name)
		{
			const std::vector<AudioEffectSetting>& settings = GetSettings(type);
			for (size_t i = 0; i < settings.size(); i++)
			{
				if (name == settings[i].Name)
					return i;
			}
			return std::nullopt;
		}

	}

	AudioEffectConfig AudioEffectConfig::Make(AudioEffectType type)
	{
		AudioEffectConfig config;
		config.Type = type;
		const std::vector<AudioEffectSetting>& settings = AudioEffects::GetSettings(type);
		for (size_t i = 0; i < settings.size(); i++)
			config.Values[i] = settings[i].Default;
		return config;
	}

	float AudioEffectConfig::Get(const std::string& setting) const
	{
		const std::optional<size_t> index = AudioEffects::FindSetting(Type, setting);
		return index ? Values[*index] : 0.0f;
	}

	bool AudioEffectConfig::Set(const std::string& setting, float value)
	{
		const std::optional<size_t> index = AudioEffects::FindSetting(Type, setting);
		if (!index)
			return false;
		const AudioEffectSetting& range = AudioEffects::GetSettings(Type)[*index];
		Values[*index] = std::isfinite(value) ? std::clamp(value, range.Min, range.Max) : range.Default;
		return true;
	}

	std::unique_ptr<AudioEffectProcessor> AudioEffectProcessor::Create(AudioEffectType type, uint32_t channels, uint32_t sampleRate)
	{
		channels = std::max(channels, 1u);
		sampleRate = std::max(sampleRate, 8000u);
		std::unique_ptr<AudioEffectProcessor> processor;
		switch (type)
		{
			case AudioEffectType::LowPass: processor = std::make_unique<BiquadFilter>(false, channels, sampleRate); break;
			case AudioEffectType::HighPass: processor = std::make_unique<BiquadFilter>(true, channels, sampleRate); break;
			case AudioEffectType::Reverb: processor = std::make_unique<ReverbEffect>(channels, sampleRate); break;
			case AudioEffectType::Delay: processor = std::make_unique<DelayEffect>(channels, sampleRate); break;
			case AudioEffectType::Compressor: processor = std::make_unique<CompressorEffect>(channels, sampleRate); break;
			case AudioEffectType::Limiter: processor = std::make_unique<LimiterEffect>(channels, sampleRate); break;
		}
		processor->Configure(AudioEffectConfig::Make(type));
		return processor;
	}

}
