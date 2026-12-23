#pragma once

#include "Bellows/UI/UITheme.h"

#include <string>
#include <vector>

namespace Bellows::UIThemeEditing {

	// What the theme editor and bellows.editor do to a theme, without any UI.

	// The built-in themes a new theme can start from, by the names menus show: "MageCap", "Light", "Dark", "High Contrast".
	const std::vector<std::string>& GetStartingLooks();
	// A starting look's built-in theme path, by its menu name or its path; empty when it is neither.
	std::string StartingLookPath(const std::string& look);

	// Writes a new theme at an asset path (".btheme"), a copy of a starting look. False with a message
	// when the path isn't a theme's, a file is already there, the look is unknown or it can't be written.
	bool CreateTheme(const std::string& assetPath, const std::string& startFrom, std::string& error);

	// Whether a built-in theme: those can't be changed, only copied.
	bool IsBuiltin(const std::string& assetPath);

	// Style class names are what UIRect.style_class takes: letters, digits, '-' and '_', starting with a
	// letter, at most 32 characters. Empty when 'name' can be used (as a new name, or as a new name for
	// 'renaming'), otherwise what's wrong with it.
	std::string CheckClassName(const UITheme& theme, const std::string& name, const std::string& renaming = "");
	// A new class whose Button looks like the theme's plain button. False (and no change) for a bad name.
	bool AddClass(UITheme& theme, const std::string& name);
	bool RenameClass(UITheme& theme, const std::string& from, const std::string& to);
	bool RemoveClass(UITheme& theme, const std::string& name);
	// Gives a class its own style for a widget (a copy of the plain one), or takes it away again.
	bool AddClassWidget(UITheme& theme, const std::string& name, UIThemeWidget widget);
	bool RemoveClassWidget(UITheme& theme, const std::string& name, UIThemeWidget widget);
	// The style a class (or "" for the plain styles) gives a widget, to edit: nullptr when the class has
	// none of its own for it.
	UIWidgetStyle* FindStyle(UITheme& theme, const std::string& styleClass, UIThemeWidget widget);

}
