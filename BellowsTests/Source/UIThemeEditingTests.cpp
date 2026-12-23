#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "UIThemeEditing.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"

#include <filesystem>

using namespace Bellows;

TEST_CASE("New themes start as a copy of a built-in look, and never overwrite a file")
{
	CHECK(UIThemeEditing::GetStartingLooks() == std::vector<std::string> { "MageCap", "Light", "Dark", "High Contrast" });
	CHECK(UIThemeEditing::StartingLookPath("Dark") == c_DarkUIThemePath);
	CHECK(UIThemeEditing::StartingLookPath(c_LightUIThemePath) == c_LightUIThemePath);
	CHECK(UIThemeEditing::StartingLookPath("Neon").empty());
	CHECK(UIThemeEditing::IsBuiltin(c_DarkUIThemePath));
	CHECK_FALSE(UIThemeEditing::IsBuiltin("Themes/Menu.btheme"));

	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "UIThemeEditing";
	std::filesystem::remove_all(assets);
	std::filesystem::create_directories(assets);
	AssetManager::SetAssetDirectory(assets);

	std::string error;
	REQUIRE(UIThemeEditing::CreateTheme("Themes/Night.btheme", "Dark", error));
	CHECK(WriteUITheme(*AssetManager::GetUITheme("Themes/Night.btheme")) == WriteUITheme(*GetBuiltinUITheme(c_DarkUIThemePath)));
	REQUIRE(UIThemeEditing::CreateTheme("Themes/Plain.btheme", "", error));	// The MageCap look by default
	CHECK(WriteUITheme(*AssetManager::GetUITheme("Themes/Plain.btheme")) == WriteUITheme(GetDefaultUITheme()));

	CHECK_FALSE(UIThemeEditing::CreateTheme("Themes/Night.btheme", "Light", error));
	CHECK(error.find("already a file") != std::string::npos);
	CHECK_FALSE(UIThemeEditing::CreateTheme("Themes/Night.json", "Light", error));
	CHECK(error.find(".btheme") != std::string::npos);
	CHECK_FALSE(UIThemeEditing::CreateTheme("Builtin/Light.btheme", "Light", error));
	CHECK_FALSE(UIThemeEditing::CreateTheme("Themes/Neon.btheme", "Neon", error));
	CHECK(error.find("MageCap, Light, Dark or High Contrast") != std::string::npos);
	CHECK_FALSE(FileSystem::Exists(assets / "Themes" / "Neon.btheme"));
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Style classes are added, renamed and removed by valid names, with styles of their own per widget")
{
	UITheme theme = GetDefaultUITheme();
	CHECK(UIThemeEditing::CheckClassName(theme, "").find("needs a name") != std::string::npos);
	CHECK(UIThemeEditing::CheckClassName(theme, "9lives").find("starts with a letter") != std::string::npos);
	CHECK(UIThemeEditing::CheckClassName(theme, "big button").find("only letters") != std::string::npos);
	CHECK(UIThemeEditing::CheckClassName(theme, std::string(33, 'a')).find("32") != std::string::npos);
	CHECK(UIThemeEditing::CheckClassName(theme, "primary").find("already") != std::string::npos);
	CHECK(UIThemeEditing::CheckClassName(theme, "primary", "primary").empty());	// Keeping its own name
	CHECK(UIThemeEditing::CheckClassName(theme, "quiet-link_2").empty());

	REQUIRE(UIThemeEditing::AddClass(theme, "quiet"));
	CHECK_FALSE(UIThemeEditing::AddClass(theme, "quiet"));
	CHECK(theme.Get(UIThemeWidget::Button, "quiet").Get(UIWidgetState::Normal).Background == theme.Get(UIThemeWidget::Button).Get(UIWidgetState::Normal).Background);
	CHECK(UIThemeEditing::FindStyle(theme, "quiet", UIThemeWidget::Toggle) == nullptr);
	CHECK(UIThemeEditing::FindStyle(theme, "", UIThemeWidget::Toggle) == &theme.Get(UIThemeWidget::Toggle));

	REQUIRE(UIThemeEditing::AddClassWidget(theme, "quiet", UIThemeWidget::Toggle));
	CHECK_FALSE(UIThemeEditing::AddClassWidget(theme, "quiet", UIThemeWidget::Toggle));
	UIWidgetStyle* toggle = UIThemeEditing::FindStyle(theme, "quiet", UIThemeWidget::Toggle);
	REQUIRE(toggle);
	toggle->CornerRadius = 99.0f;
	CHECK(theme.Get(UIThemeWidget::Toggle, "quiet").CornerRadius == 99.0f);

	CHECK_FALSE(UIThemeEditing::RenameClass(theme, "quiet", "danger"));	// Taken
	REQUIRE(UIThemeEditing::RenameClass(theme, "quiet", "subtle"));
	CHECK(theme.Get(UIThemeWidget::Toggle, "subtle").CornerRadius == 99.0f);
	CHECK_FALSE(theme.Classes.contains("quiet"));

	CHECK(UIThemeEditing::RemoveClassWidget(theme, "subtle", UIThemeWidget::Toggle));
	CHECK(theme.Get(UIThemeWidget::Toggle, "subtle").CornerRadius == theme.Get(UIThemeWidget::Toggle).CornerRadius);
	CHECK(UIThemeEditing::RemoveClass(theme, "subtle"));
	CHECK_FALSE(UIThemeEditing::RemoveClass(theme, "subtle"));

	// What it makes reads back from a file the same.
	REQUIRE(UIThemeEditing::AddClass(theme, "wide"));
	const std::optional<UITheme> read = ParseUITheme(WriteUITheme(theme));
	REQUIRE(read);
	CHECK(read->Classes.contains("wide"));
}
