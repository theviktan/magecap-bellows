#include "bwpch.h"
#include "Bellows/UI/Accessibility.h"

#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Log.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace Bellows {

	namespace {

		struct State
		{
			AccessibilitySettings Settings;
			uint64_t Version = 1;
			bool Playing = false;
			std::filesystem::path PlayerFile;
		};

		State& GetState()
		{
			static State s_State;
			return s_State;
		}

		float ClampOr(float value, float low, float high, float fallback)
		{
			return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
		}

	}

	const char* ColorBlindModeToString(ColorBlindMode mode)
	{
		switch (mode)
		{
			case ColorBlindMode::Protanopia: return "protanopia";
			case ColorBlindMode::Deuteranopia: return "deuteranopia";
			case ColorBlindMode::Tritanopia: return "tritanopia";
			case ColorBlindMode::None: break;
		}
		return "none";
	}

	std::optional<ColorBlindMode> ColorBlindModeFromString(std::string_view text)
	{
		std::string lower(text);
		std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		for (ColorBlindMode mode : { ColorBlindMode::None, ColorBlindMode::Protanopia, ColorBlindMode::Deuteranopia, ColorBlindMode::Tritanopia })
		{
			if (lower == ColorBlindModeToString(mode))
				return mode;
		}
		return std::nullopt;
	}

	void AccessibilitySettings::Clamp()
	{
		const AccessibilitySettings defaults;
		TextScale = ClampOr(TextScale, c_MinTextScale, c_MaxTextScale, defaults.TextScale);
		ColorBlindStrength = ClampOr(ColorBlindStrength, 0.0f, 1.0f, defaults.ColorBlindStrength);
		SubtitleScale = ClampOr(SubtitleScale, c_MinSubtitleScale, c_MaxSubtitleScale, defaults.SubtitleScale);
		SubtitleBackground = ClampOr(SubtitleBackground, 0.0f, 1.0f, defaults.SubtitleBackground);
		if (static_cast<uint8_t>(ColorBlind) > static_cast<uint8_t>(ColorBlindMode::Tritanopia))
			ColorBlind = ColorBlindMode::None;
	}

	Json AccessibilitySettings::ToJson() const
	{
		Json json;
		json["TextScale"] = TextScale;
		json["ColorBlind"] = ColorBlindModeToString(ColorBlind);
		json["ColorBlindStrength"] = ColorBlindStrength;
		json["ReduceMotion"] = ReduceMotion;
		json["HighContrast"] = HighContrast;
		json["Subtitles"] = Subtitles;
		json["SubtitleScale"] = SubtitleScale;
		json["SubtitleBackground"] = SubtitleBackground;
		return json;
	}

	AccessibilitySettings AccessibilitySettings::FromJson(const Json& json)
	{
		return FromJson(json, AccessibilitySettings {});
	}

	AccessibilitySettings AccessibilitySettings::FromJson(const Json& json, const AccessibilitySettings& defaults)
	{
		AccessibilitySettings settings = defaults;
		if (!json.is_object())
			return settings;
		JsonRead(json, "TextScale", settings.TextScale);
		std::string colorBlind = ColorBlindModeToString(settings.ColorBlind);
		JsonRead(json, "ColorBlind", colorBlind);
		if (const std::optional<ColorBlindMode> mode = ColorBlindModeFromString(colorBlind))
			settings.ColorBlind = *mode;
		JsonRead(json, "ColorBlindStrength", settings.ColorBlindStrength);
		JsonRead(json, "ReduceMotion", settings.ReduceMotion);
		JsonRead(json, "HighContrast", settings.HighContrast);
		JsonRead(json, "Subtitles", settings.Subtitles);
		JsonRead(json, "SubtitleScale", settings.SubtitleScale);
		JsonRead(json, "SubtitleBackground", settings.SubtitleBackground);
		settings.Clamp();
		return settings;
	}

	namespace Accessibility {

		const AccessibilitySettings& Get()
		{
			return GetState().Settings;
		}

		void Set(const AccessibilitySettings& settings)
		{
			State& state = GetState();
			AccessibilitySettings clamped = settings;
			clamped.Clamp();
			if (clamped == state.Settings)
				return;
			state.Settings = clamped;
			state.Version++;
			if (state.Playing && !state.PlayerFile.empty() && !FileSystem::WriteTextFile(state.PlayerFile, clamped.ToJson().dump(1, '\t')))
				BW_CORE_WARN("Couldn't save the player's accessibility settings to {}: the folder isn't writable or the disk is full",
					state.PlayerFile.string());
		}

		uint64_t GetVersion()
		{
			return GetState().Version;
		}

		void BeginPlay(const AccessibilitySettings& defaults, const std::filesystem::path& playerFile)
		{
			State& state = GetState();
			AccessibilitySettings settings = defaults;
			settings.Clamp();
			std::error_code error;
			if (!playerFile.empty() && std::filesystem::is_regular_file(playerFile, error))
			{
				const std::optional<std::string> text = FileSystem::ReadTextFile(playerFile);
				std::optional<Json> json;
				if (text)
				{
					try
					{
						json = Json::parse(*text);
					}
					catch (const Json::exception&)
					{
					}
				}
				if (json && json->is_object())
				{
					settings = AccessibilitySettings::FromJson(*json, settings);
				}
				else if (text)
				{
					// Kept where the next save won't overwrite it; the game starts with the defaults.
					std::filesystem::path damaged = playerFile;
					damaged.replace_extension(".damaged.json");
					std::filesystem::rename(playerFile, damaged, error);
					BW_CORE_WARN("The player's accessibility settings ({}) are damaged; using the project's instead", playerFile.string());
				}
				else
				{
					BW_CORE_WARN("Couldn't read the player's accessibility settings ({}); using the project's instead", playerFile.string());
				}
			}
			state.Playing = false;
			Set(settings);
			state.Version++;
			state.PlayerFile = playerFile;
			state.Playing = true;
		}

		void EndPlay(const AccessibilitySettings& defaults)
		{
			State& state = GetState();
			state.Playing = false;
			state.PlayerFile.clear();
			Set(defaults);
		}

		bool IsPlaying()
		{
			return GetState().Playing;
		}

		std::filesystem::path GetPlayerFile(const std::filesystem::path& userFolder)
		{
			return userFolder / "Settings" / "Accessibility.json";
		}

	}

}
