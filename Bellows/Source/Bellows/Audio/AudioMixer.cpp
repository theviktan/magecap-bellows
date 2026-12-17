#include "bwpch.h"
#include "Bellows/Audio/AudioMixer.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace Bellows {

	namespace {

		const char* const c_BuiltIn[] = { "Master", "Music", "Effects" };

		// A setting's key in the project file: "room_size" is written "RoomSize", as the file writes its keys.
		std::string FileKey(const char* setting)
		{
			std::string key;
			bool upper = true;
			for (const char* c = setting; *c; c++)
			{
				if (*c == '_')
				{
					upper = true;
					continue;
				}
				key += upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(*c))) : *c;
				upper = false;
			}
			return key;
		}

		float ReadVolume(const Json& json, const char* key, float fallback)
		{
			float volume = fallback;
			JsonRead(json, key, volume);
			return std::isfinite(volume) ? std::clamp(volume, 0.0f, 4.0f) : fallback;
		}

	}

	AudioMixerConfig::AudioMixerConfig()
	{
		for (const char* name : c_BuiltIn)
		{
			AudioBusConfig bus;
			bus.Name = name;
			bus.Output = bus.Name == "Master" ? std::string() : std::string("Master");
			Buses.push_back(std::move(bus));
		}
	}

	bool AudioMixerConfig::IsBuiltIn(const std::string& bus)
	{
		return std::find(std::begin(c_BuiltIn), std::end(c_BuiltIn), bus) != std::end(c_BuiltIn);
	}

	AudioBusConfig* AudioMixerConfig::Find(const std::string& bus)
	{
		auto it = std::find_if(Buses.begin(), Buses.end(), [&](const AudioBusConfig& config) { return config.Name == bus; });
		return it != Buses.end() ? &*it : nullptr;
	}

	const AudioBusConfig* AudioMixerConfig::Find(const std::string& bus) const
	{
		return const_cast<AudioMixerConfig*>(this)->Find(bus);
	}

	std::vector<std::string> AudioMixerConfig::GetNames() const
	{
		std::vector<std::string> names;
		names.reserve(Buses.size());
		for (const AudioBusConfig& bus : Buses)
			names.push_back(bus.Name);
		return names;
	}

	std::optional<std::string> AudioMixerConfig::CheckNewName(const std::string& name) const
	{
		if (name.empty() || std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isspace(c); }))
			return "A bus needs a name.";
		if (name.size() > MaxNameLength)
			return "A bus's name can be at most " + std::to_string(MaxNameLength) + " characters long.";
		if (name.front() == ' ' || name.back() == ' ')
			return "A bus's name can't start or end with a space.";
		if (Find(name))
			return "There's a bus named '" + name + "' already.";
		if (Buses.size() >= MaxBuses)
			return "A project can have at most " + std::to_string(MaxBuses) + " buses.";
		return std::nullopt;
	}

	bool AudioMixerConfig::WouldLoop(const std::string& bus, const std::string& output) const
	{
		std::unordered_set<std::string> seen = { bus };
		for (std::string at = output; !at.empty();)
		{
			if (!seen.insert(at).second)
				return true;
			const AudioBusConfig* next = Find(at);
			if (!next)
				return false;
			at = next->Output;
		}
		return false;
	}

	void AudioMixerConfig::Normalize()
	{
		// Built-ins first, in their order; then the game's buses, each name once.
		std::vector<AudioBusConfig> ordered;
		for (const char* name : c_BuiltIn)
		{
			AudioBusConfig* found = Find(name);
			AudioBusConfig bus = found ? *found : AudioBusConfig { name };
			bus.Name = name;
			ordered.push_back(std::move(bus));
		}
		std::unordered_set<std::string> names(std::begin(c_BuiltIn), std::end(c_BuiltIn));
		for (AudioBusConfig& bus : Buses)
		{
			if (ordered.size() >= MaxBuses)
				break;
			if (bus.Name.empty() || bus.Name.size() > MaxNameLength || !names.insert(bus.Name).second)
				continue;
			ordered.push_back(std::move(bus));
		}
		Buses = std::move(ordered);

		for (AudioBusConfig& bus : Buses)
		{
			bus.Volume = std::isfinite(bus.Volume) ? std::clamp(bus.Volume, 0.0f, 4.0f) : 1.0f;
			if (bus.Effects.size() > MaxEffects)
				bus.Effects.resize(MaxEffects);
			for (AudioEffectConfig& effect : bus.Effects)
			{
				const std::vector<AudioEffectSetting>& settings = AudioEffects::GetSettings(effect.Type);
				for (size_t i = 0; i < settings.size(); i++)
					effect.Set(settings[i].Name, effect.Values[i]);
			}
		}
		// Master goes to the speakers; every other bus to a bus there is, without a loop.
		Buses[0].Output.clear();
		for (AudioBusConfig& bus : Buses)
		{
			if (bus.Name == "Master")
				continue;
			if (bus.Output.empty() || bus.Output == bus.Name || !Find(bus.Output))
				bus.Output = "Master";
		}
		for (AudioBusConfig& bus : Buses)
		{
			if (bus.Name != "Master" && WouldLoop(bus.Name, bus.Output))
				bus.Output = "Master";
		}
	}

	Json AudioMixerConfig::ToJson() const
	{
		Json buses = Json::array();
		for (const AudioBusConfig& bus : Buses)
		{
			Json entry = Json::object();
			entry["Name"] = bus.Name;
			if (!bus.Output.empty())
				entry["Output"] = bus.Output;
			entry["Volume"] = bus.Volume;
			Json effects = Json::array();
			for (const AudioEffectConfig& effect : bus.Effects)
			{
				Json item = Json::object();
				item["Type"] = AudioEffects::GetFileName(effect.Type);
				item["Enabled"] = effect.Enabled;
				const std::vector<AudioEffectSetting>& settings = AudioEffects::GetSettings(effect.Type);
				for (size_t i = 0; i < settings.size(); i++)
				{
					item[FileKey(settings[i].Name)] = effect.Values[i];
				}
				effects.push_back(std::move(item));
			}
			entry["Effects"] = std::move(effects);
			buses.push_back(std::move(entry));
		}
		return Json { { "Buses", std::move(buses) } };
	}

	AudioMixerConfig AudioMixerConfig::FromJson(const Json& audio)
	{
		AudioMixerConfig config;
		if (!audio.is_object())
			return config;
		auto buses = audio.find("Buses");
		if (buses == audio.end() || !buses->is_array())
		{
			// Before 0.10: { "Master": 1.0, "Music": 1.0, "Effects": 1.0 }.
			for (AudioBusConfig& bus : config.Buses)
				bus.Volume = ReadVolume(audio, bus.Name.c_str(), 1.0f);
			return config;
		}

		config.Buses.clear();
		for (const Json& entry : *buses)
		{
			if (!entry.is_object())
				continue;
			AudioBusConfig bus;
			JsonRead(entry, "Name", bus.Name);
			JsonRead(entry, "Output", bus.Output);
			bus.Volume = ReadVolume(entry, "Volume", 1.0f);
			if (auto effects = entry.find("Effects"); effects != entry.end() && effects->is_array())
			{
				for (const Json& item : *effects)
				{
					if (!item.is_object())
						continue;
					std::string typeName;
					JsonRead(item, "Type", typeName);
					const std::optional<AudioEffectType> type = AudioEffects::FromFileName(typeName);
					if (!type)
						continue;
					AudioEffectConfig effect = AudioEffectConfig::Make(*type);
					JsonRead(item, "Enabled", effect.Enabled);
					const std::vector<AudioEffectSetting>& settings = AudioEffects::GetSettings(*type);
					for (size_t i = 0; i < settings.size(); i++)
					{
						float value = settings[i].Default;
						JsonRead(item, FileKey(settings[i].Name).c_str(), value);
						effect.Set(settings[i].Name, value);
					}
					bus.Effects.push_back(effect);
				}
			}
			config.Buses.push_back(std::move(bus));
		}
		config.Normalize();
		return config;
	}

}
