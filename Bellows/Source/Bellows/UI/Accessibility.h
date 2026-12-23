#pragma once

#include "Bellows/Serialization/JsonUtils.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

namespace Bellows {

	// The kind of color blindness the screen filter corrects for.
	enum class ColorBlindMode : uint8_t
	{
		None = 0,
		Protanopia,		// Red-weak
		Deuteranopia,	// Green-weak, the most common
		Tritanopia,		// Blue-weak
	};
	// "none", "protanopia", "deuteranopia", "tritanopia".
	const char* ColorBlindModeToString(ColorBlindMode mode);
	// Any letter case.
	std::optional<ColorBlindMode> ColorBlindModeFromString(std::string_view text);

	// A player's accessibility choices. A project sets what a new player starts with (Project Settings >
	// Accessibility); a player's own choices are saved for them and win from then on.
	struct AccessibilitySettings
	{
		static constexpr float c_MinTextScale = 0.5f, c_MaxTextScale = 3.0f;
		static constexpr float c_MinSubtitleScale = 0.5f, c_MaxSubtitleScale = 3.0f;

		float TextScale = 1.0f;					// Multiplies every game UI text's size; layouts grow with it
		ColorBlindMode ColorBlind = ColorBlindMode::None;
		float ColorBlindStrength = 1.0f;		// 0 (no change) to 1 (full correction)
		bool ReduceMotion = false;				// Calms fades, moving letters and camera shake; games can read it too
		bool HighContrast = false;				// Draws UI that uses the game's theme with the High Contrast theme
		bool Subtitles = true;
		float SubtitleScale = 1.0f;				// Multiplies the subtitle text's size
		float SubtitleBackground = 0.6f;		// The opacity of the box behind subtitles, 0 to 1

		// Keeps every value in its range (and a non-number at its default).
		void Clamp();
		Json ToJson() const;
		// Missing or unreadable values keep the defaults given.
		static AccessibilitySettings FromJson(const Json& json, const AccessibilitySettings& defaults);
		static AccessibilitySettings FromJson(const Json& json);

		bool operator==(const AccessibilitySettings&) const = default;
	};

	// The settings in force. While a game plays they are the player's: the project's defaults, then the
	// player's own file over them; every change during play is saved to that file at once. Outside play
	// (the editor) they are the project's defaults.
	namespace Accessibility {

		const AccessibilitySettings& Get();
		// Clamps, and saves the player's file when a game is playing.
		void Set(const AccessibilitySettings& settings);
		// Moves on every change, so whatever depends on the settings knows to look again.
		uint64_t GetVersion();

		// Play starts: the project's defaults, then the player's file over them (a damaged one is moved
		// aside to '<name>.damaged.json' with a warning, and the defaults are used).
		void BeginPlay(const AccessibilitySettings& defaults, const std::filesystem::path& playerFile);
		// Play stops: back to the defaults, saving nothing.
		void EndPlay(const AccessibilitySettings& defaults);
		bool IsPlaying();
		// Where a game keeps its player's settings: <user folder>/Settings/Accessibility.json.
		std::filesystem::path GetPlayerFile(const std::filesystem::path& userFolder);

	}

}
