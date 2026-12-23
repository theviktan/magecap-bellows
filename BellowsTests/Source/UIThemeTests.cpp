#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Renderer/ColorBlindFilter.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/UI/UIStyle.h"
#include "Bellows/UI/UITheme.h"

#include <glm/gtc/epsilon.hpp>

using namespace Bellows;

namespace {

	bool Near(const glm::vec4& a, const glm::vec4& b)
	{
		return glm::all(glm::epsilonEqual(a, b, 1.0f / 255.0f));
	}

}

TEST_CASE("Theme colors read as #RRGGBB, #RRGGBBAA or numbers, and write back as hex")
{
	CHECK(Near(*ParseUIColor("#F5873A"), UIColors::Accent));
	CHECK(Near(*ParseUIColor("#ff000080"), glm::vec4(1.0f, 0.0f, 0.0f, 128.0f / 255.0f)));
	CHECK_FALSE(ParseUIColor("F5873A"));
	CHECK_FALSE(ParseUIColor("#F5873"));
	CHECK_FALSE(ParseUIColor("#GG873A"));
	CHECK(UIColorToString(glm::vec4(1.0f, 0.5f, 0.0f, 1.0f)) == "#FF8000");
	CHECK(UIColorToString(glm::vec4(0.0f, 0.0f, 0.0f, 0.5f)) == "#00000080");
}

TEST_CASE("The default theme is the MageCap look the widgets drew before themes")
{
	const UITheme& theme = GetDefaultUITheme();
	CHECK(theme.Font.empty());
	CHECK(Near(theme.Accent, UIColors::Accent));
	const UIWidgetStyle& button = theme.Get(UIThemeWidget::Button);
	CHECK(Near(button.Get(UIWidgetState::Normal).Background, UIColors::NavyLight));
	CHECK(Near(button.Get(UIWidgetState::Hover).Background, UIColors::Slate));
	CHECK(Near(button.Get(UIWidgetState::Pressed).Background, UIColors::Accent));
	const UIStateStyle& toggle = theme.Get(UIThemeWidget::Toggle).Get(UIWidgetState::Normal);
	CHECK(Near(toggle.Background, UIColors::Navy));
	CHECK(Near(toggle.Border, UIColors::OffWhite));
	CHECK(toggle.BorderWidth == 2.0f);
	CHECK(Near(theme.Get(UIThemeWidget::Slider).Get(UIWidgetState::Pressed).Text, UIColors::AccentLight));
	CHECK(Near(theme.Get(UIThemeWidget::DropdownList).Get(UIWidgetState::Hover).Background, UIColors::Slate));
	// Builtin/MageCap.btheme is the default itself, by name or by an empty path.
	CHECK(AssetManager::GetUITheme(c_DefaultUIThemePath).get() == AssetManager::GetUITheme("").get());
	CHECK(Near(AssetManager::GetUITheme("")->Accent, theme.Accent));
}

TEST_CASE("A theme file lists only what it changes; Normal sets every state first")
{
	std::string warnings;
	const std::optional<UITheme> theme = ParseUITheme(R"({
		"Accent": "#00C8FF",
		"TextSize": 32,
		"Button": {
			"CornerRadius": 4,
			"Normal": { "Background": "#202020", "Text": [1, 1, 0] },
			"Hover": { "Background": "#404040" }
		},
		"Classes": {
			"danger": { "Button": { "Normal": { "Background": "#C02020" } } }
		}
	})", nullptr, &warnings);
	REQUIRE(theme);
	CHECK(warnings.empty());
	CHECK(Near(theme->Accent, *ParseUIColor("#00C8FF")));
	CHECK(theme->TextSize == 32.0f);
	const UIWidgetStyle& button = theme->Get(UIThemeWidget::Button);
	CHECK(button.CornerRadius == 4.0f);
	CHECK(Near(button.Get(UIWidgetState::Normal).Background, *ParseUIColor("#202020")));
	CHECK(Near(button.Get(UIWidgetState::Pressed).Background, *ParseUIColor("#202020")));	// From Normal
	CHECK(Near(button.Get(UIWidgetState::Hover).Background, *ParseUIColor("#404040")));
	CHECK(Near(button.Get(UIWidgetState::Disabled).Text, glm::vec4(1.0f, 1.0f, 0.0f, 1.0f)));
	// What the file doesn't mention stays the default's.
	CHECK(Near(theme->Get(UIThemeWidget::Toggle).Get(UIWidgetState::Normal).Background, UIColors::Navy));
	CHECK(theme->Get(UIThemeWidget::Button).Get(UIWidgetState::Normal).BorderWidth == 0.0f);

	// A class starts from the theme's own style (this file's), not the default's.
	const UIWidgetStyle& danger = theme->Get(UIThemeWidget::Button, "danger");
	CHECK(Near(danger.Get(UIWidgetState::Normal).Background, *ParseUIColor("#C02020")));
	CHECK(danger.CornerRadius == 4.0f);
	CHECK(&theme->Get(UIThemeWidget::Button, "missing") == &theme->Get(UIThemeWidget::Button));
	CHECK(&theme->Get(UIThemeWidget::Toggle, "danger") == &theme->Get(UIThemeWidget::Toggle));
}

TEST_CASE("Mistakes in a theme are reported and keep the defaults")
{
	std::string error, warnings;
	CHECK_FALSE(ParseUITheme("[1, 2]", &error));
	CHECK(error.find("JSON object") != std::string::npos);
	CHECK_FALSE(ParseUITheme("{ not json", &error));

	const std::optional<UITheme> theme = ParseUITheme(R"({ "Accent": "orange", "TextSize": -4, "Slider": { "Normal": { "BorderWidth": "thick" } }, "Classes": 3 })",
		nullptr, &warnings);
	REQUIRE(theme);
	CHECK(Near(theme->Accent, UIColors::Accent));
	CHECK(theme->TextSize == GetDefaultUITheme().TextSize);
	CHECK(theme->Get(UIThemeWidget::Slider).Get(UIWidgetState::Normal).BorderWidth == 2.0f);
	CHECK(warnings.find("Accent should be a color") != std::string::npos);
	CHECK(warnings.find("TextSize should be a positive number") != std::string::npos);
	CHECK(warnings.find("Slider.Normal.BorderWidth should be") != std::string::npos);
	CHECK(warnings.find("Classes should be") != std::string::npos);
}

TEST_CASE("A written theme reads back the same, and assets load and fall back to the default")
{
	UITheme theme = GetDefaultUITheme();
	theme.Font = "Fonts/Title.ttf";
	theme.Get(UIThemeWidget::Slider).Get(UIWidgetState::Hover).Background = glm::vec4(0.2f, 0.4f, 0.6f, 0.8f);
	theme.Classes["primary"][UIThemeWidget::Button] = theme.Get(UIThemeWidget::Button);
	theme.Classes["primary"][UIThemeWidget::Button].CornerRadius = 20.0f;
	const std::string text = WriteUITheme(theme);
	const std::optional<UITheme> read = ParseUITheme(text);
	REQUIRE(read);
	CHECK(WriteUITheme(*read) == text);
	CHECK(read->Font == "Fonts/Title.ttf");
	CHECK(read->Get(UIThemeWidget::Button, "primary").CornerRadius == 20.0f);

	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "Themes";
	REQUIRE(FileSystem::WriteTextFile(assets / "Themes" / "Copy.btheme", text));
	AssetManager::SetAssetDirectory(assets);
	AssetManager::Invalidate("Themes/Copy.btheme");
	CHECK(AssetManager::GetUITheme("Themes/Copy.btheme")->Font == "Fonts/Title.ttf");
	CHECK(AssetManager::GetAssetType("Themes/Copy.btheme") == AssetType::Theme);
	// A missing theme is reported and draws with the default instead.
	CHECK(AssetManager::GetUITheme("Themes/Missing.btheme").get() == AssetManager::GetUITheme("").get());
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("The default theme's edges and classes keep text and controls readable")
{
	const UITheme& theme = GetDefaultUITheme();
	const glm::vec4 edge = *ParseUIColor("#7076AE");
	CHECK(Near(theme.Get(UIThemeWidget::TextInput).Get(UIWidgetState::Normal).Border, edge));
	CHECK(Near(theme.Get(UIThemeWidget::Dropdown).Get(UIWidgetState::Normal).Border, edge));
	CHECK(Near(theme.Get(UIThemeWidget::TextInput).Get(UIWidgetState::Focused).Border, UIColors::Accent));
	CHECK(theme.Get(UIThemeWidget::Toggle).Get(UIWidgetState::Disabled).Text.a < 1.0f);

	// "primary" puts navy text on the accent; "danger" a red that off-white reads on.
	const UIWidgetStyle& primary = theme.Get(UIThemeWidget::Button, "primary");
	CHECK(Near(primary.Get(UIWidgetState::Normal).Background, UIColors::Accent));
	CHECK(Near(primary.Get(UIWidgetState::Normal).Text, UIColors::Navy));
	CHECK(Near(theme.Get(UIThemeWidget::Button, "danger").Get(UIWidgetState::Normal).Background, *ParseUIColor("#A83232")));
	// Classes style buttons only; other widgets keep the plain look.
	CHECK(&theme.Get(UIThemeWidget::Toggle, "primary") == &theme.Get(UIThemeWidget::Toggle));
}

TEST_CASE("A button's colors are its own once set, and its theme's otherwise")
{
	const UIWidgetStyle& style = GetDefaultUITheme().Get(UIThemeWidget::Button);
	UIButtonComponent button;
	CHECK(Near(button.GetColor(UIWidgetState::Hover, style), UIColors::Slate));
	CHECK(Near(button.GetColor(UIWidgetState::Focused, style), UIColors::NavyLight));
	button.NormalColor = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
	CHECK(Near(button.GetColor(UIWidgetState::Normal, style), glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)));
	CHECK(Near(button.GetColor(UIWidgetState::Focused, style), glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)));	// Focus looks normal
	CHECK(Near(button.GetColor(UIWidgetState::Pressed, style), UIColors::Accent));
}

TEST_CASE("A theme's sounds read and write with it; values of the wrong kind keep none")
{
	std::string warnings;
	const std::optional<UITheme> theme = ParseUITheme(
		R"({ "Sounds": { "Click": "Audio/Click.wav", "Hover": "Audio/Hover.ogg", "Toggle": 3, "Volume": 7 } })", nullptr, &warnings);
	REQUIRE(theme);
	CHECK(theme->Sounds.Click == "Audio/Click.wav");
	CHECK(theme->Sounds.Hover == "Audio/Hover.ogg");
	CHECK(theme->Sounds.Toggle.empty());
	CHECK(theme->Sounds.Focus.empty());
	CHECK(theme->Sounds.Volume == 1.0f);	// Held to 1
	CHECK(warnings.find("Sounds.Toggle") != std::string::npos);

	// The default theme has none, and a written theme reads back the same.
	CHECK(GetDefaultUITheme().Sounds == UIThemeSounds {});
	const std::optional<UITheme> again = ParseUITheme(WriteUITheme(*theme));
	REQUIRE(again);
	CHECK(again->Sounds == theme->Sounds);

	const std::optional<UITheme> bad = ParseUITheme(R"({ "Sounds": "Audio/Click.wav" })", nullptr, &warnings);
	REQUIRE(bad);
	CHECK(bad->Sounds == UIThemeSounds {});
	const std::optional<UITheme> quiet = ParseUITheme(R"({ "Sounds": { "Volume": -1 } })", nullptr, &warnings);
	REQUIRE(quiet);
	CHECK(quiet->Sounds.Volume == 1.0f);
}

TEST_CASE("Themes style scroll bars, tooltips and four text styles, and write them back")
{
	const UITheme& defaults = GetDefaultUITheme();
	CHECK(defaults.ScrollbarWidth == 6.0f);
	CHECK(defaults.TooltipDelay == 0.5f);
	CHECK(defaults.GetTextStyle(UITextStyleKind::Title).Size == 48.0f);
	CHECK(defaults.GetTextStyle(UITextStyleKind::Heading).Size == 36.0f);
	CHECK(defaults.GetTextStyle(UITextStyleKind::Body).Size == 28.0f);
	CHECK(defaults.GetTextStyle(UITextStyleKind::Caption).Size == 20.0f);
	CHECK(defaults.GetTextStyle(UITextStyleKind::Caption).Color.a < 1.0f);
	// Scroll bars look as they did before themes: a faint track and a brighter thumb.
	const UIStateStyle& scrollbar = defaults.Get(UIThemeWidget::Scrollbar).Get(UIWidgetState::Normal);
	CHECK(Near(scrollbar.Background, glm::vec4(1.0f, 1.0f, 1.0f, 0.12f)));
	CHECK(Near(scrollbar.Text, glm::vec4(1.0f, 1.0f, 1.0f, 0.55f)));
	CHECK(defaults.Get(UIThemeWidget::Scrollbar).Get(UIWidgetState::Hover).Text.a > scrollbar.Text.a);
	CHECK(Near(defaults.Get(UIThemeWidget::Tooltip).Get(UIWidgetState::Normal).Text, UIColors::OffWhite));

	std::string warnings;
	const std::optional<UITheme> theme = ParseUITheme(R"({
		"Font": "Fonts/Body.ttf",
		"ScrollbarWidth": 10,
		"TooltipDelay": 0.25,
		"Scrollbar": { "Normal": { "Text": "#FF0000" } },
		"Tooltip": { "CornerRadius": 2 },
		"TextStyles": {
			"Title": { "Font": "Fonts/Title.ttf", "Size": 64, "Color": "#F5873A" },
			"Caption": { "Size": 16 }
		}
	})", nullptr, &warnings);
	REQUIRE(theme);
	CHECK(warnings.empty());
	CHECK(theme->ScrollbarWidth == 10.0f);
	CHECK(theme->TooltipDelay == 0.25f);
	CHECK(Near(theme->Get(UIThemeWidget::Scrollbar).Get(UIWidgetState::Hover).Text, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)));
	CHECK(theme->Get(UIThemeWidget::Tooltip).CornerRadius == 2.0f);
	const UITextStyle title = theme->GetTextStyle(UITextStyleKind::Title);
	CHECK(title.Font == "Fonts/Title.ttf");
	CHECK(title.Size == 64.0f);
	CHECK(Near(title.Color, UIColors::Accent));
	// A style with no font of its own uses the theme's; what a style leaves out stays the default's.
	CHECK(theme->GetTextStyle(UITextStyleKind::Caption).Font == "Fonts/Body.ttf");
	CHECK(theme->GetTextStyle(UITextStyleKind::Caption).Size == 16.0f);
	CHECK(theme->GetTextStyle(UITextStyleKind::Body).Size == 28.0f);

	const std::string text = WriteUITheme(*theme);
	const std::optional<UITheme> again = ParseUITheme(text);
	REQUIRE(again);
	CHECK(WriteUITheme(*again) == text);
	CHECK(again->GetTextStyle(UITextStyleKind::Title) == title);

	const std::optional<UITheme> bad = ParseUITheme(R"({ "ScrollbarWidth": 0, "TooltipDelay": -1, "TextStyles": { "Huge": {}, "Body": { "Size": "big" } } })",
		nullptr, &warnings);
	REQUIRE(bad);
	CHECK(bad->ScrollbarWidth == 6.0f);
	CHECK(bad->TooltipDelay == 0.5f);
	CHECK(bad->GetTextStyle(UITextStyleKind::Body).Size == 28.0f);
	CHECK(warnings.find("ScrollbarWidth") != std::string::npos);
	CHECK(warnings.find("TooltipDelay") != std::string::npos);
	CHECK(warnings.find("Huge") != std::string::npos);
	CHECK(warnings.find("TextStyles.Body.Size") != std::string::npos);

	CHECK(UITextStyleKindFromString("heading") == UITextStyleKind::Heading);
	CHECK(UITextStyleKindFromString("") == UITextStyleKind::None);
	CHECK_FALSE(UITextStyleKindFromString("bold"));
}

TEST_CASE("Blending two themes mixes colors and sizes, and switches choices halfway")
{
	UITheme from = GetDefaultUITheme();
	UITheme to = GetDefaultUITheme();
	to.Font = "Fonts/Other.ttf";
	to.Accent = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
	from.Accent = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
	to.Get(UIThemeWidget::Button).Get(UIWidgetState::Normal).Background = glm::vec4(1.0f);
	from.Get(UIThemeWidget::Button).Get(UIWidgetState::Normal).Background = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
	to.TextStyles[static_cast<size_t>(UITextStyleKind::Title) - 1].Size = 64.0f;

	const UITheme half = BlendUIThemes(from, to, 0.5f);
	CHECK(Near(half.Accent, glm::vec4(0.5f, 0.0f, 0.5f, 1.0f)));
	CHECK(Near(half.Get(UIThemeWidget::Button).Get(UIWidgetState::Normal).Background, glm::vec4(0.5f, 0.5f, 0.5f, 1.0f)));
	CHECK(half.GetTextStyle(UITextStyleKind::Title).Size == doctest::Approx(56.0f));
	CHECK(half.Font == "Fonts/Other.ttf");
	CHECK(BlendUIThemes(from, to, 0.25f).Font.empty());
	CHECK(WriteUITheme(BlendUIThemes(from, to, 0.0f)) == WriteUITheme(from));
	CHECK(WriteUITheme(BlendUIThemes(from, to, 1.0f)) == WriteUITheme(to));
	CHECK(WriteUITheme(BlendUIThemes(from, to, 7.0f)) == WriteUITheme(to));	// Held to 0..1
}

namespace {

	// WCAG 2.2 contrast between two opaque colors (sRGB, 0 to 1).
	float Contrast(const glm::vec4& a, const glm::vec4& b)
	{
		const auto luminance = [](const glm::vec4& color)
		{
			float sum = 0.0f;
			const float weights[3] = { 0.2126f, 0.7152f, 0.0722f };
			for (int i = 0; i < 3; i++)
			{
				const float c = color[i];
				sum += weights[i] * (c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f));
			}
			return sum;
		};
		const float la = luminance(a), lb = luminance(b);
		return (std::max(la, lb) + 0.05f) / (std::min(la, lb) + 0.05f);
	}

}

TEST_CASE("The built-in Light and Dark themes load by name and keep text and controls readable")
{
	CHECK(GetBuiltinUIThemePaths() == std::vector<std::string> { "Builtin/MageCap.btheme", "Builtin/Light.btheme", "Builtin/Dark.btheme",
		"Builtin/HighContrast.btheme" });
	CHECK(GetBuiltinUITheme("Builtin/Other.btheme") == nullptr);
	CHECK(GetBuiltinUITheme(c_DefaultUIThemePath) == &GetDefaultUITheme());
	for (const char* path : { c_LightUIThemePath, c_DarkUIThemePath })
	{
		CAPTURE(path);
		const UITheme* theme = GetBuiltinUITheme(path);
		REQUIRE(theme);
		// The asset manager hands out the same look, by name, with no file.
		CHECK(AssetManager::Exists(path));
		CHECK(AssetManager::GetAssetType(path) == AssetType::Theme);
		CHECK(WriteUITheme(*AssetManager::GetUITheme(path)) == WriteUITheme(*theme));
		CHECK(AssetManager::GetUITheme(path).get() == AssetManager::GetUITheme(path).get());

		const glm::vec4 panel = theme->Get(UIThemeWidget::Panel).Get(UIWidgetState::Normal).Background;
		// Every text style reads on the panel (captions too).
		for (UITextStyleKind kind : { UITextStyleKind::Title, UITextStyleKind::Heading, UITextStyleKind::Body, UITextStyleKind::Caption })
			CHECK(Contrast(theme->GetTextStyle(kind).Color, panel) >= 4.5f);
		// Button labels read on their buttons, primary and danger ones too.
		const UIStateStyle& button = theme->Get(UIThemeWidget::Button).Get(UIWidgetState::Normal);
		CHECK(Contrast(button.Text, button.Background) >= 4.5f);
		for (const char* styleClass : { "primary", "danger" })
		{
			const UIStateStyle& special = theme->Get(UIThemeWidget::Button, styleClass).Get(UIWidgetState::Normal);
			CHECK(Contrast(special.Text, special.Background) >= 4.5f);
		}
		// Edges of controls that sit on the panel are 3:1 against what is around them.
		const UIStateStyle& input = theme->Get(UIThemeWidget::TextInput).Get(UIWidgetState::Normal);
		CHECK(Contrast(input.Border, panel) >= 3.0f);
		const UIStateStyle& toggle = theme->Get(UIThemeWidget::Toggle).Get(UIWidgetState::Normal);
		CHECK(Contrast(toggle.Border, panel) >= 3.0f);
		const UIStateStyle& dropdown = theme->Get(UIThemeWidget::Dropdown).Get(UIWidgetState::Normal);
		CHECK(Contrast(dropdown.Border, panel) >= 3.0f);
		CHECK(Contrast(dropdown.Text, dropdown.Background) >= 4.5f);
		const UIStateStyle& tooltip = theme->Get(UIThemeWidget::Tooltip).Get(UIWidgetState::Normal);
		CHECK(Contrast(tooltip.Text, tooltip.Background) >= 4.5f);
		CHECK(Contrast(theme->Accent, panel) >= 3.0f);	// The focus ring
	}
}

TEST_CASE("The High Contrast theme keeps text at 7:1 and every edge at 3:1")
{
	const UITheme* theme = GetBuiltinUITheme(c_HighContrastUIThemePath);
	REQUIRE(theme);
	CHECK(AssetManager::Exists(c_HighContrastUIThemePath));
	CHECK(WriteUITheme(*AssetManager::GetUITheme(c_HighContrastUIThemePath)) == WriteUITheme(*theme));
	const glm::vec4 panel = theme->Get(UIThemeWidget::Panel).Get(UIWidgetState::Normal).Background;
	for (UITextStyleKind kind : { UITextStyleKind::Title, UITextStyleKind::Heading, UITextStyleKind::Body, UITextStyleKind::Caption })
		CHECK(Contrast(theme->GetTextStyle(kind).Color, panel) >= 7.0f);
	// Every widget's label on its own background, in every state but Disabled (WCAG exempts it, but it still reads at 4.5:1).
	for (size_t w = 0; w < UIThemeWidgetCount; w++)
	{
		const UIThemeWidget widget = static_cast<UIThemeWidget>(w);
		if (widget == UIThemeWidget::Scrollbar || widget == UIThemeWidget::Slider)
			continue;
		for (size_t s = 0; s < UIWidgetStateCount; s++)
		{
			const UIWidgetState state = static_cast<UIWidgetState>(s);
			const UIStateStyle& style = theme->Get(widget).Get(state);
			CAPTURE(UIThemeWidgetToString(widget));
			CAPTURE(UIWidgetStateToString(state));
			CHECK(Contrast(style.Text, style.Background) >= (state == UIWidgetState::Disabled ? 4.5f : 7.0f));
			if (style.BorderWidth > 0.0f)
				CHECK(Contrast(style.Border, panel) >= 3.0f);
		}
	}
	for (const char* styleClass : { "primary", "danger" })
	{
		const UIStateStyle& special = theme->Get(UIThemeWidget::Button, styleClass).Get(UIWidgetState::Normal);
		CHECK(Contrast(special.Text, special.Background) >= 7.0f);
		CHECK(Contrast(special.Border, panel) >= 3.0f);
	}
	CHECK(Contrast(theme->Accent, panel) >= 3.0f);
}

namespace {

	// CIE L*a*b* (D65) of an sRGB color, to judge how different two colors look.
	glm::vec3 ToLab(const glm::vec3& linear)
	{
		const glm::mat3 toXYZ = glm::transpose(glm::mat3(glm::vec3(0.4124f, 0.3576f, 0.1805f), glm::vec3(0.2126f, 0.7152f, 0.0722f),
			glm::vec3(0.0193f, 0.1192f, 0.9505f)));
		glm::vec3 xyz = toXYZ * linear / glm::vec3(0.95047f, 1.0f, 1.08883f);
		const auto f = [](float t) { return t > 0.008856f ? std::cbrt(t) : 7.787f * t + 16.0f / 116.0f; };
		const glm::vec3 g(f(xyz.x), f(xyz.y), f(xyz.z));
		return glm::vec3(116.0f * g.y - 16.0f, 500.0f * (g.x - g.y), 200.0f * (g.y - g.z));
	}

	glm::vec3 Linear(const glm::vec4& color)
	{
		glm::vec3 out;
		for (int i = 0; i < 3; i++)
			out[i] = color[i] <= 0.04045f ? color[i] / 12.92f : std::pow((color[i] + 0.055f) / 1.055f, 2.4f);
		return out;
	}

	// How different two colors look to a player with that kind of color blindness (CIE76 delta E).
	float SeenDifference(const glm::vec4& a, const glm::vec4& b, ColorBlindMode mode)
	{
		const glm::mat3 simulation = ColorBlindFilter::GetSimulation(mode);
		return glm::length(ToLab(glm::clamp(simulation * Linear(a), 0.0f, 1.0f)) - ToLab(glm::clamp(simulation * Linear(b), 0.0f, 1.0f)));
	}

	glm::vec4 Seen(const glm::vec4& color, ColorBlindMode mode)
	{
		const glm::vec3 linear = glm::clamp(ColorBlindFilter::GetSimulation(mode) * Linear(color), 0.0f, 1.0f);
		glm::vec4 out(0.0f, 0.0f, 0.0f, color.a);
		for (int i = 0; i < 3; i++)
			out[i] = linear[i] <= 0.0031308f ? linear[i] * 12.92f : 1.055f * std::pow(linear[i], 1.0f / 2.4f) - 0.055f;
		return out;
	}

}

TEST_CASE("The built-in themes stay readable and their buttons distinct for every kind of color blindness")
{
	for (const std::string& path : GetBuiltinUIThemePaths())
	{
		const UITheme* theme = GetBuiltinUITheme(path);
		REQUIRE(theme);
		const glm::vec4 panel = theme->Get(UIThemeWidget::Panel).Get(UIWidgetState::Normal).Background;
		const UIStateStyle& primary = theme->Get(UIThemeWidget::Button, "primary").Get(UIWidgetState::Normal);
		const UIStateStyle& danger = theme->Get(UIThemeWidget::Button, "danger").Get(UIWidgetState::Normal);
		const UIStateStyle& button = theme->Get(UIThemeWidget::Button).Get(UIWidgetState::Normal);
		for (ColorBlindMode mode : { ColorBlindMode::Protanopia, ColorBlindMode::Deuteranopia, ColorBlindMode::Tritanopia })
		{
			CAPTURE(path);
			CAPTURE(ColorBlindModeToString(mode));
			// A primary and a danger button (or their borders, where they're outlined) look clearly different.
			const float fills = SeenDifference(primary.Background, danger.Background, mode);
			const float edges = SeenDifference(primary.Border, danger.Border, mode);
			INFO("fills " << fills << ", edges " << edges);
			CHECK(std::max(fills, edges) >= 20.0f);
			// Text still reads as it's seen.
			CHECK(Contrast(Seen(button.Text, mode), Seen(button.Background, mode)) >= 4.5f);
			CHECK(Contrast(Seen(theme->TextColor, mode), Seen(panel, mode)) >= 4.5f);
			// The focus ring is still seen against the panel.
			CHECK(Contrast(Seen(theme->Accent, mode), Seen(panel, mode)) >= 2.0f);
		}
	}
}

TEST_CASE("A theme's ColorBlind section changes its colors while a filter is on, and is written back")
{
	std::string warnings;
	const std::optional<UITheme> theme = ParseUITheme(R"({
		"Accent": "#FF0000",
		"Button": { "Normal": { "Background": "#202020" } },
		"ColorBlind": { "Accent": "#0072B2", "Classes": { "danger": { "Button": { "Normal": { "Background": "#D55E00" } } } } }
	})", nullptr, &warnings);
	REQUIRE(theme);
	CHECK(warnings.empty());
	REQUIRE(theme->ColorBlind);
	CHECK(Near(theme->Accent, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)));
	CHECK(Near(theme->ColorBlind->Accent, glm::vec4(0.0f, 0x72 / 255.0f, 0xB2 / 255.0f, 1.0f)));
	// Over the file's own theme, not the default: the button keeps its background.
	CHECK(Near(theme->ColorBlind->Get(UIThemeWidget::Button).Get(UIWidgetState::Normal).Background, glm::vec4(0x20 / 255.0f, 0x20 / 255.0f, 0x20 / 255.0f, 1.0f)));
	CHECK(Near(theme->ColorBlind->Get(UIThemeWidget::Button, "danger").Get(UIWidgetState::Normal).Background,
		glm::vec4(0xD5 / 255.0f, 0x5E / 255.0f, 0.0f, 1.0f)));
	CHECK_FALSE(theme->ColorBlind->ColorBlind);

	// Written and read again, the section is still there.
	const std::optional<UITheme> again = ParseUITheme(WriteUITheme(*theme));
	REQUIRE(again);
	REQUIRE(again->ColorBlind);
	CHECK(Near(again->ColorBlind->Accent, theme->ColorBlind->Accent));

	// A section that isn't an object is reported, and the theme still loads.
	const std::optional<UITheme> wrong = ParseUITheme(R"({ "ColorBlind": 3 })", nullptr, &warnings);
	REQUIRE(wrong);
	CHECK_FALSE(wrong->ColorBlind);
	CHECK(warnings.find("ColorBlind") != std::string::npos);
}
