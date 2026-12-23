#pragma once

#include "Bellows/Core/InputMap.h"

#include <filesystem>
#include <optional>
#include <string>

namespace Bellows {

	// A player's own controls: the keys and gamepad buttons they rebound in a game's controls screen, kept
	// over the project's input actions and saved for them. Each action has a keyboard side (keys and mouse
	// buttons) and a gamepad side; a rebind replaces one side with one input.
	namespace PlayerControls {

		enum class Side : uint8_t { Keyboard = 0, Gamepad };
		// "keyboard" or "gamepad", in any letter case.
		std::optional<Side> SideFromString(const std::string& text);
		Side SideOf(const InputBinding& binding);

		// Play starts: the project's actions (InputMap::SetActions), then the player's saved changes over
		// them, for the actions the project still has. A damaged file is moved aside ('.damaged.json').
		void BeginPlay(const InputActionMap& projectActions, const std::filesystem::path& playerFile);
		// Play stops: the project's actions again, saving nothing.
		void EndPlay(const InputActionMap& projectActions);
		// Between BeginPlay and EndPlay. Rebinding and resetting work only then, so the editor's actions
		// are never changed outside play.
		bool IsPlaying();
		// <user folder>/Settings/Controls.json.
		std::filesystem::path GetPlayerFile(const std::filesystem::path& userFolder);

		// Binds 'binding' to the action, in place of whatever was on that side, and saves it for the player.
		// False, with nothing changed, outside play.
		// An action that had the same input loses it (one input does one thing), except the UI's own ui_
		// actions, which keep theirs; the name of the action that lost it is returned ("" when none). False
		// for an unknown action, with nothing changed.
		bool Rebind(const std::string& action, const InputBinding& binding, std::string* outTakenFrom = nullptr);
		// The action's input on that side, the first if it has several; nullopt when it has none.
		std::optional<InputBinding> GetBinding(const std::string& action, Side side);
		// Every action back to the project's, and the player's file with it.
		void Reset();

		// An action's name as players read it: "move_left" -> "Move Left".
		std::string GetActionTitle(const std::string& action);
		// A name for players: "Space", "W", "Left Mouse", "Gamepad A".
		std::string GetLabel(const InputBinding& binding);
		// The key, mouse button or gamepad button that went down this frame (raw, so menus that take all
		// input still see it), keyboard first; nullopt when none did.
		std::optional<InputBinding> GetPressedBinding();

	}

}
