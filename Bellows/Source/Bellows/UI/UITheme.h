#pragma once

#include <glm/glm.hpp>

#include <memory>

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	enum class UIWidgetState : uint8_t { Normal = 0, Hover, Pressed, Focused, Disabled };
	constexpr size_t UIWidgetStateCount = 5;

	// How a widget (or one of its parts) looks in one state. Text is the color of its label.
	struct UIStateStyle
	{
		glm::vec4 Background { 0.0f };
		glm::vec4 Border { 0.0f };
		float BorderWidth = 0.0f;
		glm::vec4 Text { 1.0f };
	};

	struct UIWidgetStyle
	{
		float CornerRadius = 0.0f;
		UIStateStyle States[UIWidgetStateCount];

		const UIStateStyle& Get(UIWidgetState state) const { return States[static_cast<size_t>(state)]; }
		UIStateStyle& Get(UIWidgetState state) { return States[static_cast<size_t>(state)]; }
	};

	// The widget types a theme styles. A panel is a plain UIImage; a toggle's style is its check box
	// (the check is the accent); a slider's is its track (Background) and knob (Text, its outline the
	// Border), its fill the accent; a dropdown list's Normal is the open list and Hover its highlighted row.
	// A scroll bar's track is Background and its thumb Text (Hover while the pointer is over its scroll
	// area); a tooltip's box is Background with its Border, and its words Text.
	enum class UIThemeWidget : uint8_t { Panel = 0, Button, Toggle, Slider, Dropdown, DropdownList, TextInput, Scrollbar, Tooltip };
	constexpr size_t UIThemeWidgetCount = 9;

	// The kinds of text a theme sizes and colors: a Text picks one with its style.
	enum class UITextStyleKind : uint8_t { None = 0, Title, Heading, Body, Caption };
	constexpr size_t UITextStyleCount = 4;		// Not counting None

	struct UITextStyle
	{
		std::string Font;				// Font asset path; empty for the theme's font
		float Size = 28.0f;				// Reference pixels
		glm::vec4 Color { 1.0f };

		bool operator==(const UITextStyle&) const = default;
	};

	// Sounds a theme plays for common actions on its canvas's UI, as audio asset paths (empty: none). They
	// play on the Effects bus, not in the world.
	struct UIThemeSounds
	{
		std::string Click;		// A button or dropdown clicked (pointer, Enter or a gamepad's accept), an option chosen
		std::string Toggle;		// A toggle switched on or off (instead of Click)
		std::string Hover;		// The pointer moving onto a widget that can be used
		std::string Focus;		// Keys or a gamepad moving the focus to another widget
		float Volume = 1.0f;	// 0 to 1

		bool operator==(const UIThemeSounds&) const = default;
	};

	// A UI theme: the look every widget on a canvas gets unless it sets its own. Stored as a .btheme
	// asset (JSON) that lists only what it changes from the default; "Builtin/MageCap.btheme" is the
	// default itself, built into the engine.
	struct UITheme
	{
		std::string Font;						// Font asset path; empty for the built-in Inter
		float TextSize = 28.0f;					// Reference pixels
		glm::vec4 TextColor { 1.0f };
		glm::vec4 Accent { 1.0f };				// Focus ring, toggle check, slider fill, text selection
		glm::vec4 AccentLight { 1.0f };			// A slider knob while dragged, the selected dropdown option
		float FocusRingWidth = 2.0f;
		float FocusRingGap = 3.0f;
		float ScrollbarWidth = 6.0f;			// Reference pixels
		float TooltipDelay = 0.5f;				// Seconds the pointer rests on a UIRect before its tooltip shows
		UIWidgetStyle Widgets[UIThemeWidgetCount];
		UITextStyle TextStyles[UITextStyleCount];	// Title, Heading, Body, Caption
		// Named variants ("primary", "danger") that a UIRect picks with its style class: complete widget
		// styles, starting from the theme's own and changed by the file.
		std::map<std::string, std::map<UIThemeWidget, UIWidgetStyle>> Classes;
		UIThemeSounds Sounds;
		// Colors used while the player has a color-blind filter on: the file's "ColorBlind" section, the
		// same keys as a theme, over this one (ColorBlindSection keeps its text so a save writes it back).
		// Null when the theme has none.
		std::string ColorBlindSection;
		std::shared_ptr<const UITheme> ColorBlind;

		const UIWidgetStyle& Get(UIThemeWidget widget) const { return Widgets[static_cast<size_t>(widget)]; }
		UIWidgetStyle& Get(UIThemeWidget widget) { return Widgets[static_cast<size_t>(widget)]; }
		// The widget's style for a style class, or the theme's own when the class is empty or unknown.
		const UIWidgetStyle& Get(UIThemeWidget widget, const std::string& styleClass) const;
		// A text style (not None); its Font is the theme's when it has none of its own.
		UITextStyle GetTextStyle(UITextStyleKind kind) const;
	};

	constexpr const char* c_DefaultUIThemePath = "Builtin/MageCap.btheme";
	// Built-in alternatives games can use as they are or start their own from (Ron approved their look, Dec 22).
	constexpr const char* c_LightUIThemePath = "Builtin/Light.btheme";
	constexpr const char* c_DarkUIThemePath = "Builtin/Dark.btheme";
	// Black, white and yellow, for players who turn on High Contrast (text at least 7:1, WCAG AAA).
	constexpr const char* c_HighContrastUIThemePath = "Builtin/HighContrast.btheme";

	// The MageCap look: navy, slate, off-white and an orange accent, matching the icon family.
	const UITheme& GetDefaultUITheme();
	// A built-in theme by its path (the MageCap default, Light, Dark or High Contrast), or nullptr for any other path.
	const UITheme* GetBuiltinUITheme(std::string_view path);
	// The built-in themes' paths: MageCap, Light, Dark, High Contrast.
	const std::vector<std::string>& GetBuiltinUIThemePaths();

	const char* UIWidgetStateToString(UIWidgetState state);
	const char* UIThemeWidgetToString(UIThemeWidget widget);
	// "None", "Title", "Heading", "Body", "Caption"; FromString is case-insensitive, and "" is None.
	const char* UITextStyleKindToString(UITextStyleKind kind);
	std::optional<UITextStyleKind> UITextStyleKindFromString(std::string_view text);

	// A theme 't' of the way from 'from' to 'to' (0 to 1): colors and sizes blend; fonts, sounds and other
	// choices that can't are 'to's from halfway. Style classes are those of 'to', blended with 'from's of the
	// same name (or its plain styles).
	UITheme BlendUIThemes(const UITheme& from, const UITheme& to, float t);

	// Reads a theme from JSON text. Values it doesn't list (and values it gets wrong, which are reported
	// in 'warnings' when given) keep the default theme's. Returns nullopt when the text isn't a JSON object.
	std::optional<UITheme> ParseUITheme(const std::string& text, std::string* outError = nullptr, std::string* outWarnings = nullptr);
	std::optional<UITheme> LoadUITheme(const std::filesystem::path& path, std::string* outError = nullptr);
	// Writes every value, so a saved copy is a complete starting point for a game's own theme.
	std::string WriteUITheme(const UITheme& theme);

	// Colors in theme files: "#RRGGBB" or "#RRGGBBAA" (sRGB), or [r, g, b, a] from 0 to 1.
	std::optional<glm::vec4> ParseUIColor(const std::string& text);
	std::string UIColorToString(const glm::vec4& color);

}
