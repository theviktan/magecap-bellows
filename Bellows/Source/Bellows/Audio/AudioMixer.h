#pragma once

#include "Bellows/Audio/AudioEffects.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <optional>
#include <string>
#include <vector>

namespace Bellows {

	// One bus of the mixer: where its sound goes, how loud, and the effects it runs through on the way.
	struct AudioBusConfig
	{
		std::string Name;
		std::string Output = "Master";	// Empty for Master, which goes to the speakers
		float Volume = 1.0f;
		std::vector<AudioEffectConfig> Effects;
	};

	// The project's mixer, as Project Settings saves it in the .bproject: Master, Music and Effects
	// (always there, in that order) and the buses the game adds.
	struct AudioMixerConfig
	{
		static constexpr size_t MaxBuses = 32;
		static constexpr size_t MaxEffects = 8;
		static constexpr size_t MaxNameLength = 32;

		std::vector<AudioBusConfig> Buses;

		AudioMixerConfig();

		// Master, Music and Effects: never renamed or removed, so scripts and scenes that name them work.
		static bool IsBuiltIn(const std::string& bus);
		AudioBusConfig* Find(const std::string& bus);
		const AudioBusConfig* Find(const std::string& bus) const;
		std::vector<std::string> GetNames() const;

		// Why a name can't be a new bus's (empty, too long, taken), or nothing when it can.
		std::optional<std::string> CheckNewName(const std::string& name) const;
		// True when sending 'bus' into 'output' would bring the sound back round to 'bus'.
		bool WouldLoop(const std::string& bus, const std::string& output) const;

		// Each bus's output is a bus there is without a loop, built-ins first, volumes and settings kept in
		// range, and no more than the limits.
		void Normalize();

		Json ToJson() const;
		// The project file's "Audio" section; one from before 0.10 has only the three volumes.
		static AudioMixerConfig FromJson(const Json& audio);
	};

}
