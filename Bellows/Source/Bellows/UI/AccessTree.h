#pragma once

#include "Bellows/UI/UILayout.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Bellows {

	// What a screen reader is told about a game's UI: plain data the scene builds every frame it's
	// asked for, which the ScreenReader hands to the system (UI Automation on Windows, AT-SPI on Linux).
	enum class AccessRole : uint8_t
	{
		Window = 0,		// The root: the game's window
		Group,			// A canvas or a container holding other nodes
		Dialog,			// A modal canvas
		Label,			// Text
		Button,
		CheckBox,
		Slider,
		ComboBox,		// A dropdown; its options are its children
		ListOption,		// One of a dropdown's options
		TextInput,
		PasswordInput,
		ScrollView,
		Image,			// An image with a name of its own
	};
	const char* AccessRoleToString(AccessRole role);

	struct AccessNode
	{
		uint64_t Id = 0;				// The entity's UUID; the window is c_AccessRootId
		AccessRole Role = AccessRole::Group;
		std::string Label;				// What it's called ("Start Game")
		std::string Value;				// What it holds: a text field's text, a dropdown's choice, a label's text
		std::string Description;		// More words, read after the label (its tooltip)
		UIRectangle Bounds;				// Window pixels
		bool Focusable = false;
		bool Disabled = false;
		std::optional<bool> Toggled;	// Check boxes
		std::optional<bool> Selected;	// A dropdown's options
		// Sliders.
		std::optional<double> NumericValue;
		double MinValue = 0.0, MaxValue = 0.0, Step = 0.0;
		bool Live = false;				// Read aloud whenever it changes (subtitles)
		bool Multiline = false;
		std::vector<uint64_t> Children;
	};

	struct AccessTree
	{
		static constexpr uint64_t c_AccessRootId = 1;
		static constexpr uint64_t c_SubtitlesId = 2;

		std::vector<AccessNode> Nodes;	// The window first
		uint64_t Focus = c_AccessRootId;

		const AccessNode* Find(uint64_t id) const;
		// The id of a dropdown's option, made from the dropdown's: options have no entity of their own.
		static uint64_t GetOptionId(uint64_t dropdown, size_t index);
		bool operator==(const AccessTree& other) const = default;
	};

	// What a screen reader asked the game to do with one of its nodes.
	enum class AccessActionKind : uint8_t { Focus = 0, Click, Increment, Decrement, SetValue, SetNumericValue };

	struct AccessAction
	{
		AccessActionKind Kind = AccessActionKind::Focus;
		uint64_t Target = 0;
		std::string Text;				// SetValue
		double Number = 0.0;			// SetNumericValue
	};

	inline bool operator==(const AccessNode& a, const AccessNode& b)
	{
		return a.Id == b.Id && a.Role == b.Role && a.Label == b.Label && a.Value == b.Value && a.Description == b.Description
			&& a.Bounds.Min == b.Bounds.Min && a.Bounds.Max == b.Bounds.Max && a.Focusable == b.Focusable && a.Disabled == b.Disabled
			&& a.Toggled == b.Toggled && a.Selected == b.Selected && a.NumericValue == b.NumericValue && a.MinValue == b.MinValue && a.MaxValue == b.MaxValue
			&& a.Step == b.Step && a.Live == b.Live && a.Multiline == b.Multiline && a.Children == b.Children;
	}

}
