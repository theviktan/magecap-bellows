#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Bellows {

	// The effects a mixer bus can run its sound through, in a chain.
	enum class AudioEffectType
	{
		LowPass,
		HighPass,
		Reverb,
		Delay,
		Compressor,
		Limiter
	};

	// One adjustable setting of an effect: its name (as scripts write it), the range it's kept in, and
	// its unit for the editor.
	struct AudioEffectSetting
	{
		const char* Name;
		const char* Label;
		float Min;
		float Max;
		float Default;
		const char* Unit;
		const char* Description;
	};

	namespace AudioEffects {

		constexpr size_t MaxSettings = 5;

		// Every effect, in the order the editor lists them.
		const std::vector<AudioEffectType>& GetTypes();
		// "low_pass", "reverb"... as scripts write them; and the name back to the type.
		const char* GetName(AudioEffectType type);
		std::optional<AudioEffectType> FromName(const std::string& name);
		// "LowPass", "Reverb"... as project files write them.
		const char* GetFileName(AudioEffectType type);
		std::optional<AudioEffectType> FromFileName(const std::string& name);
		// "Low-pass filter", "Reverb"... for the editor.
		const char* GetLabel(AudioEffectType type);
		const std::vector<AudioEffectSetting>& GetSettings(AudioEffectType type);
		// The setting's place in GetSettings, or nothing.
		std::optional<size_t> FindSetting(AudioEffectType type, const std::string& name);

	}

	// An effect as a project saves it: its type, whether it's on, and its settings in GetSettings' order.
	struct AudioEffectConfig
	{
		AudioEffectType Type = AudioEffectType::LowPass;
		bool Enabled = true;
		std::array<float, AudioEffects::MaxSettings> Values {};

		static AudioEffectConfig Make(AudioEffectType type);
		float Get(const std::string& setting) const;
		// Kept in the setting's range; false for a name the effect hasn't.
		bool Set(const std::string& setting, float value);
	};

	// Runs one effect over interleaved float samples, in place. Settings can be changed between blocks
	// (Configure); the processor keeps its state (filter memory, the reverb's tail) across changes.
	class AudioEffectProcessor
	{
	public:
		virtual ~AudioEffectProcessor() = default;

		static std::unique_ptr<AudioEffectProcessor> Create(AudioEffectType type, uint32_t channels, uint32_t sampleRate);

		virtual void Configure(const AudioEffectConfig& config) = 0;
		virtual void Process(float* samples, uint32_t frames) = 0;
		// Forgets what's playing (the delay's echoes, the reverb's tail).
		virtual void Reset() = 0;
	};

}
