#include "bwpch.h"
#include "Bellows/Core/PlayerControls.h"

#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Input.h"
#include "Bellows/Core/InputNames.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <algorithm>
#include <cctype>

namespace Bellows {

	namespace {

		struct State
		{
			InputActionMap Project;					// The project's actions, as play started
			bool Playing = false;
			std::filesystem::path PlayerFile;
		};

		State& GetState()
		{
			static State s_State;
			return s_State;
		}

		// "LeftShift" -> "Left Shift", "DPadUp" -> "D-Pad Up", "D1" -> "1".
		std::string Spaced(const std::string& name)
		{
			if (name.size() == 2 && name[0] == 'D' && std::isdigit(static_cast<unsigned char>(name[1])))
				return name.substr(1);
			std::string out;
			for (size_t i = 0; i < name.size(); i++)
			{
				const bool upper = std::isupper(static_cast<unsigned char>(name[i])) != 0;
				const bool afterLower = i > 0 && std::islower(static_cast<unsigned char>(name[i - 1])) != 0;
				const bool digitStart = i > 0 && std::isdigit(static_cast<unsigned char>(name[i])) && !std::isdigit(static_cast<unsigned char>(name[i - 1]));
				if ((upper && afterLower) || digitStart)
					out += ' ';
				out += name[i];
			}
			const size_t pad = out.find("DPad");
			if (pad != std::string::npos)
				out.replace(pad, 4, "D-Pad");
			return out;
		}

		// What the player changed: each action whose inputs differ from the project's, with all of its inputs.
		Json ChangesToJson()
		{
			const State& state = GetState();
			Json json = Json::object();
			for (const auto& [action, bindings] : InputMap::GetActions())
			{
				const auto project = state.Project.find(action);
				if (project != state.Project.end() && project->second == bindings)
					continue;
				Json list = Json::array();
				for (const InputBinding& binding : bindings)
					list.push_back(binding.ToString());
				json[action] = std::move(list);
			}
			return json;
		}

		void Save()
		{
			const State& state = GetState();
			if (!state.Playing || state.PlayerFile.empty())
				return;
			Json json;
			json["Actions"] = ChangesToJson();
			if (!FileSystem::WriteTextFile(state.PlayerFile, json.dump(1, '\t')))
				BW_CORE_WARN("Couldn't save the player's controls to {}: the folder isn't writable or the disk is full", state.PlayerFile.string());
		}

	}

	namespace PlayerControls {

		const char* SideToString(Side side)
		{
			return side == Side::Gamepad ? "gamepad" : "keyboard";
		}

		std::optional<Side> SideFromString(const std::string& text)
		{
			std::string lower(text);
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (lower == "keyboard")
				return Side::Keyboard;
			if (lower == "gamepad")
				return Side::Gamepad;
			return std::nullopt;
		}

		Side SideOf(const InputBinding& binding)
		{
			return binding.Source == InputBinding::Device::Gamepad ? Side::Gamepad : Side::Keyboard;
		}

		void BeginPlay(const InputActionMap& projectActions, const std::filesystem::path& playerFile)
		{
			State& state = GetState();
			state.Project = projectActions;
			state.Playing = false;
			InputActionMap actions = projectActions;
			std::error_code error;
			if (!playerFile.empty() && std::filesystem::is_regular_file(playerFile, error))
			{
				const std::optional<std::string> text = FileSystem::ReadTextFile(playerFile);
				Json json = text ? Json::parse(*text, nullptr, false) : Json();
				if (text && json.is_object() && json.contains("Actions") && json["Actions"].is_object())
				{
					for (const auto& [action, list] : json["Actions"].items())
					{
						// Only actions the project still has; inputs that don't read are left out.
						auto it = actions.find(action);
						if (it == actions.end() || !list.is_array())
							continue;
						std::vector<InputBinding> bindings;
						for (const Json& item : list)
						{
							if (const std::optional<InputBinding> binding = item.is_string() ? InputBinding::Parse(item.get<std::string>()) : std::nullopt)
								bindings.push_back(*binding);
						}
						it->second = std::move(bindings);
					}
				}
				else if (text)
				{
					std::filesystem::path damaged = playerFile;
					damaged.replace_extension(".damaged.json");
					std::filesystem::rename(playerFile, damaged, error);
					BW_CORE_WARN("The player's controls ({}) are damaged; using the project's instead", playerFile.string());
				}
				else
				{
					BW_CORE_WARN("Couldn't read the player's controls ({}); using the project's instead", playerFile.string());
				}
			}
			InputMap::SetActions(std::move(actions));
			state.PlayerFile = playerFile;
			state.Playing = true;
		}

		void EndPlay(const InputActionMap& projectActions)
		{
			State& state = GetState();
			state.Playing = false;
			state.PlayerFile.clear();
			state.Project = projectActions;
			InputMap::SetActions(projectActions);
		}

		bool IsPlaying()
		{
			return GetState().Playing;
		}

		std::filesystem::path GetPlayerFile(const std::filesystem::path& userFolder)
		{
			return userFolder / "Settings" / "Controls.json";
		}

		bool Rebind(const std::string& action, const InputBinding& binding, std::string* outTakenFrom)
		{
			if (outTakenFrom)
				outTakenFrom->clear();
			InputActionMap actions = InputMap::GetActions();
			auto target = actions.find(action);
			if (target == actions.end())
				return false;
			const Side side = SideOf(binding);
			// One input does one thing: another action that had it loses it. The UI's own actions (ui_accept,
			// ui_up, ...) keep theirs, so menus can always be used.
			for (auto& [name, bindings] : actions)
			{
				if (name == action || name.rfind("ui_", 0) == 0)
					continue;
				const auto taken = std::remove(bindings.begin(), bindings.end(), binding);
				if (taken != bindings.end())
				{
					bindings.erase(taken, bindings.end());
					if (outTakenFrom && outTakenFrom->empty())
						*outTakenFrom = name;
				}
			}
			std::vector<InputBinding>& bindings = target->second;
			std::erase_if(bindings, [side](const InputBinding& existing) { return SideOf(existing) == side; });
			bindings.push_back(binding);
			InputMap::SetActions(std::move(actions));
			Save();
			return true;
		}

		std::optional<InputBinding> GetBinding(const std::string& action, Side side)
		{
			const InputActionMap& actions = InputMap::GetActions();
			const auto it = actions.find(action);
			if (it == actions.end())
				return std::nullopt;
			for (const InputBinding& binding : it->second)
			{
				if (SideOf(binding) == side)
					return binding;
			}
			return std::nullopt;
		}

		void Reset()
		{
			State& state = GetState();
			InputMap::SetActions(state.Project);
			Save();
		}

		std::string GetActionTitle(const std::string& action)
		{
			std::string title;
			bool start = true;
			for (char c : action)
			{
				if (c == '_' || c == '-' || c == ' ')
				{
					title += ' ';
					start = true;
					continue;
				}
				title += start ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
				start = false;
			}
			return title;
		}

		std::string GetLabel(const InputBinding& binding)
		{
			switch (binding.Source)
			{
				case InputBinding::Device::Key:
				{
					const char* name = GetKeyCodeName(static_cast<KeyCode>(binding.Code));
					return name ? Spaced(name) : "Key " + std::to_string(binding.Code);
				}
				case InputBinding::Device::Mouse:
				{
					const char* name = GetMouseButtonName(static_cast<MouseButton>(binding.Code));
					return (name ? Spaced(name) : "Button " + std::to_string(binding.Code)) + " Mouse";
				}
				case InputBinding::Device::Gamepad:
				{
					const char* name = GetGamepadButtonName(static_cast<GamepadButton>(binding.Code));
					return "Gamepad " + (name ? Spaced(name) : std::to_string(binding.Code));
				}
			}
			return {};
		}

		std::optional<InputBinding> GetPressedBinding()
		{
			for (const KeyName& key : GetKeyCodeNames())
			{
				if (Input::IsKeyPressed(key.Code, InputAccess::Raw))
					return InputBinding::Key(key.Code);
			}
			for (const MouseButtonName& button : GetMouseButtonNames())
			{
				if (Input::IsMouseButtonPressed(button.Button, InputAccess::Raw))
					return InputBinding::Mouse(button.Button);
			}
			for (const GamepadButtonName& button : GetGamepadButtonNames())
			{
				if (Input::IsGamepadButtonPressed(button.Button, InputAccess::Raw))
					return InputBinding::Gamepad(button.Button);
			}
			return std::nullopt;
		}

	}

}
