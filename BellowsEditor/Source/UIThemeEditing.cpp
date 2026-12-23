#include "UIThemeEditing.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"

#include <algorithm>
#include <cctype>

namespace Bellows::UIThemeEditing {

	namespace {

		struct Look
		{
			const char* Name;
			const char* Path;
		};

		constexpr Look c_Looks[] = {
			{ "MageCap", c_DefaultUIThemePath },
			{ "Light", c_LightUIThemePath },
			{ "Dark", c_DarkUIThemePath },
			{ "High Contrast", c_HighContrastUIThemePath },
		};

		constexpr size_t c_MaxClassName = 32;

		bool EndsWith(const std::string& text, const std::string& end)
		{
			return text.size() >= end.size() && std::equal(end.rbegin(), end.rend(), text.rbegin(),
				[](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); });
		}

	}

	const std::vector<std::string>& GetStartingLooks()
	{
		static const std::vector<std::string> c_Names = [] {
			std::vector<std::string> names;
			for (const Look& look : c_Looks)
				names.emplace_back(look.Name);
			return names;
		}();
		return c_Names;
	}

	std::string StartingLookPath(const std::string& look)
	{
		for (const Look& candidate : c_Looks)
		{
			if (look == candidate.Name || look == candidate.Path)
				return candidate.Path;
		}
		return {};
	}

	bool CreateTheme(const std::string& assetPath, const std::string& startFrom, std::string& error)
	{
		const std::string lookPath = StartingLookPath(startFrom.empty() ? std::string("MageCap") : startFrom);
		if (lookPath.empty())
		{
			error = "There's no starting look '" + startFrom + "': use MageCap, Light, Dark or High Contrast";
			return false;
		}
		if (assetPath.empty() || !EndsWith(assetPath, ".btheme") || IsBuiltin(assetPath) || assetPath.rfind("Builtin/", 0) == 0)
		{
			error = "A theme's path is a project path ending in .btheme, like \"Themes/Menu.btheme\"; '" + assetPath + "' isn't";
			return false;
		}
		const std::filesystem::path path = AssetManager::GetAbsolutePath(assetPath);
		if (FileSystem::Exists(path))
		{
			error = "There's already a file at '" + assetPath + "'";
			return false;
		}
		const UITheme* look = GetBuiltinUITheme(lookPath);
		if (!look || !FileSystem::CreateDirectories(path.parent_path()) || !FileSystem::WriteTextFile(path, WriteUITheme(*look)))
		{
			error = "Couldn't write the theme '" + assetPath + "'";
			return false;
		}
		AssetManager::Invalidate(assetPath);
		return true;
	}

	bool IsBuiltin(const std::string& assetPath)
	{
		return GetBuiltinUITheme(assetPath) != nullptr;
	}

	std::string CheckClassName(const UITheme& theme, const std::string& name, const std::string& renaming)
	{
		if (name.empty())
			return "A style class needs a name";
		if (name.size() > c_MaxClassName)
			return "A style class's name is at most 32 characters";
		if (!std::isalpha(static_cast<unsigned char>(name[0])))
			return "A style class's name starts with a letter";
		const bool simple = std::all_of(name.begin(), name.end(), [](char c)
		{
			return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_';
		});
		if (!simple)
			return "A style class's name has only letters, digits, - and _";
		if (name != renaming && theme.Classes.contains(name))
			return "There's already a style class named '" + name + "'";
		return {};
	}

	bool AddClass(UITheme& theme, const std::string& name)
	{
		if (!CheckClassName(theme, name).empty())
			return false;
		theme.Classes[name][UIThemeWidget::Button] = theme.Get(UIThemeWidget::Button);
		return true;
	}

	bool RenameClass(UITheme& theme, const std::string& from, const std::string& to)
	{
		auto it = theme.Classes.find(from);
		if (it == theme.Classes.end() || !CheckClassName(theme, to, from).empty())
			return false;
		if (from == to)
			return true;
		auto styles = std::move(it->second);
		theme.Classes.erase(it);
		theme.Classes[to] = std::move(styles);
		return true;
	}

	bool RemoveClass(UITheme& theme, const std::string& name)
	{
		return theme.Classes.erase(name) > 0;
	}

	bool AddClassWidget(UITheme& theme, const std::string& name, UIThemeWidget widget)
	{
		auto it = theme.Classes.find(name);
		if (it == theme.Classes.end() || it->second.contains(widget))
			return false;
		it->second[widget] = theme.Get(widget);
		return true;
	}

	bool RemoveClassWidget(UITheme& theme, const std::string& name, UIThemeWidget widget)
	{
		auto it = theme.Classes.find(name);
		return it != theme.Classes.end() && it->second.erase(widget) > 0;
	}

	UIWidgetStyle* FindStyle(UITheme& theme, const std::string& styleClass, UIThemeWidget widget)
	{
		if (styleClass.empty())
			return &theme.Get(widget);
		auto it = theme.Classes.find(styleClass);
		if (it == theme.Classes.end())
			return nullptr;
		auto style = it->second.find(widget);
		return style != it->second.end() ? &style->second : nullptr;
	}

}
