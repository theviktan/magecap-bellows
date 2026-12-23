#include "bwpch.h"
#include "Bellows/Scene/Scene.h"

#include "Bellows/Core/PlayerControls.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/UI/Accessibility.h"
#include "Bellows/UI/UITextEdit.h"
#include "Bellows/UI/UIWidgets.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace Bellows {

	namespace {

		// A text's words as a screen reader reads them: no tags, no images (U+FFFC), trimmed.
		std::string PlainText(const TextComponent& text)
		{
			std::string plain = text.Rich ? StripRichText(text.Text) : text.Text;
			static constexpr std::string_view c_ObjectReplacement = "\xEF\xBF\xBC";
			for (size_t at = plain.find(c_ObjectReplacement); at != std::string::npos; at = plain.find(c_ObjectReplacement, at))
				plain.erase(at, c_ObjectReplacement.size());
			const size_t first = plain.find_first_not_of(" \t\r\n");
			if (first == std::string::npos)
				return {};
			const size_t last = plain.find_last_not_of(" \t\r\n");
			return plain.substr(first, last - first + 1);
		}

	}

	AccessTree Scene::BuildAccessTree() const
	{
		AccessTree tree;
		AccessNode window;
		window.Id = AccessTree::c_AccessRootId;
		window.Role = AccessRole::Window;
		window.Bounds = { glm::vec2(0.0f), glm::vec2(static_cast<float>(m_ViewportWidth), static_cast<float>(m_ViewportHeight)) };
		tree.Nodes.push_back(std::move(window));

		const auto textOf = [this](entt::entity handle) -> std::string
		{
			const auto* text = m_Registry.try_get<TextComponent>(handle);
			return text ? PlainText(*text) : std::string();
		};
		// The first words inside an element (a button's label is often a child Text). A text field's words are
		// what the player typed (a password, maybe), never a name for what holds it, so its subtree is passed over.
		const auto firstTextIn = [this, &textOf](size_t index) -> std::string
		{
			for (size_t i = index + 1; i < m_UIElements[index].SubtreeEnd; i++)
			{
				if (m_Registry.all_of<UITextInputComponent>(m_UIElements[i].Handle))
				{
					i = m_UIElements[i].SubtreeEnd - 1;
					continue;
				}
				if (std::string words = textOf(m_UIElements[i].Handle); !words.empty())
					return words;
			}
			return {};
		};
		const auto nameOf = [this](entt::entity handle) -> std::string
		{
			const auto* tag = m_Registry.try_get<TagComponent>(handle);
			return tag ? tag->Tag : std::string();
		};

		// While a modal canvas shows, every input goes to it: nothing else can be used, so nothing else is read.
		size_t start = 0, end = m_UIElements.size();
		if (m_UIModalCanvas != entt::null)
		{
			for (size_t i = 0; i < m_UIElements.size(); i++)
			{
				if (m_UIElements[i].Handle == m_UIModalCanvas)
				{
					start = i;
					end = m_UIElements[i].SubtreeEnd;
					break;
				}
			}
		}

		// The nodes whose descendants are still being visited, with the element index after their subtree.
		std::vector<std::pair<size_t, size_t>> open;
		for (size_t i = start; i < end; i++)
		{
			const UIElement& element = m_UIElements[i];
			while (!open.empty() && open.back().second <= i)
				open.pop_back();
			const size_t parentNode = open.empty() ? 0 : open.back().first;

			const entt::entity handle = element.Handle;
			const UUID id = m_Registry.get<IDComponent>(handle).ID;
			const auto* rect = m_Registry.try_get<UIRectComponent>(handle);
			const std::string accessibleName = rect ? rect->AccessibleName : std::string();
			const std::string tooltip = rect ? rect->Tooltip : std::string();

			AccessNode node;
			node.Id = static_cast<uint64_t>(id);
			node.Bounds = element.Rect;
			node.Disabled = !element.Interactable;
			node.Focusable = CanTakeUIFocus(id);
			bool leaf = false;		// A widget is read as a whole: what's inside it isn't read again

			const auto labelOr = [&](std::string fallback)
			{
				node.Label = !accessibleName.empty() ? accessibleName : std::move(fallback);
				if (node.Label.empty())
					node.Label = nameOf(handle);
				if (tooltip != node.Label)
					node.Description = tooltip;
			};

			if (handle == element.Canvas)
			{
				const auto& canvas = m_Registry.get<UICanvasComponent>(handle);
				node.Role = canvas.Modal ? AccessRole::Dialog : AccessRole::Group;
				if (canvas.Modal)
					node.Label = nameOf(handle);
				node.Focusable = false;
				node.Disabled = false;
			}
			else if (const auto* binding = m_Registry.try_get<UIBindingComponent>(handle))
			{
				node.Role = AccessRole::Button;
				std::string shown = textOf(handle);
				if (shown.empty())
					shown = firstTextIn(i);
				if (binding->Kind == UIBindingKind::ResetAll)
					labelOr(shown);
				else
				{
					const char* side = binding->Kind == UIBindingKind::Keyboard ? "keyboard" : "gamepad";
					// "Jump, keyboard: Space": the key is part of the name, which every screen reader reads.
					labelOr(PlayerControls::GetActionTitle(binding->Action) + ", " + side + (shown.empty() ? "" : ": " + shown));
				}
				leaf = true;
			}
			else if (const auto* toggle = m_Registry.try_get<UIToggleComponent>(handle))
			{
				node.Role = AccessRole::CheckBox;
				node.Toggled = toggle->On;
				std::string words = textOf(handle);
				labelOr(words.empty() ? firstTextIn(i) : words);
				leaf = true;
			}
			else if (const auto* slider = m_Registry.try_get<UISliderComponent>(handle))
			{
				node.Role = AccessRole::Slider;
				node.NumericValue = slider->Value;
				node.MinValue = std::min(slider->Min, slider->Max);
				node.MaxValue = std::max(slider->Min, slider->Max);
				node.Step = UISliderKeyStep(slider->Min, slider->Max, slider->Step);
				labelOr(firstTextIn(i));
				leaf = true;
			}
			else if (const auto* dropdown = m_Registry.try_get<UIDropdownComponent>(handle))
			{
				node.Role = AccessRole::ComboBox;
				const bool chosen = dropdown->Selected >= 0 && dropdown->Selected < static_cast<int>(dropdown->Options.size());
				if (chosen)
					node.Value = dropdown->Options[static_cast<size_t>(dropdown->Selected)];
				labelOr({});
				const size_t dropdownNode = tree.Nodes.size();
				tree.Nodes.push_back(std::move(node));
				tree.Nodes[parentNode].Children.push_back(tree.Nodes[dropdownNode].Id);
				for (size_t option = 0; option < dropdown->Options.size(); option++)
				{
					AccessNode entry;
					entry.Id = AccessTree::GetOptionId(static_cast<uint64_t>(id), option);
					entry.Role = AccessRole::ListOption;
					entry.Label = dropdown->Options[option];
					entry.Selected = static_cast<int>(option) == dropdown->Selected;
					entry.Bounds = element.Rect;
					entry.Disabled = !element.Interactable;
					tree.Nodes[dropdownNode].Children.push_back(entry.Id);
					tree.Nodes.push_back(std::move(entry));
				}
				i = element.SubtreeEnd - 1;
				continue;
			}
			else if (const auto* input = m_Registry.try_get<UITextInputComponent>(handle))
			{
				node.Role = input->Password ? AccessRole::PasswordInput : AccessRole::TextInput;
				node.Multiline = input->MultiLine;
				// A password's characters are never read out.
				if (!input->Password)
				{
					const auto* text = m_Registry.try_get<TextComponent>(handle);
					node.Value = text ? text->Text : std::string();
				}
				labelOr(input->Placeholder);
				leaf = true;
			}
			else if (m_Registry.all_of<UIButtonComponent>(handle))
			{
				node.Role = AccessRole::Button;
				std::string words = textOf(handle);
				labelOr(words.empty() ? firstTextIn(i) : words);
				leaf = true;
			}
			else if (m_Registry.all_of<UIScrollComponent>(handle))
			{
				node.Role = AccessRole::ScrollView;
				node.Label = accessibleName;
			}
			else if (std::string words = textOf(handle); !words.empty())
			{
				node.Role = AccessRole::Label;
				node.Label = accessibleName;
				node.Value = std::move(words);
				node.Description = tooltip;
			}
			else if (!accessibleName.empty())
			{
				// A named image or panel, or something focusable a game made of its own.
				node.Role = m_Registry.all_of<UIImageComponent>(handle) && element.SubtreeEnd == i + 1 ? AccessRole::Image : AccessRole::Group;
				node.Label = accessibleName;
				node.Description = tooltip;
			}
			else if (node.Focusable)
			{
				node.Role = AccessRole::Group;
				labelOr(firstTextIn(i));
			}
			else
			{
				// Nothing to read: its descendants hang from the nearest node above.
				continue;
			}

			const size_t index = tree.Nodes.size();
			tree.Nodes[parentNode].Children.push_back(node.Id);
			tree.Nodes.push_back(std::move(node));
			if (leaf)
				i = element.SubtreeEnd - 1;
			else
				open.emplace_back(index, element.SubtreeEnd);
		}

		// Subtitles are one line, read whenever it changes.
		if (!m_Subtitles.empty() && Accessibility::Get().Subtitles)
		{
			AccessNode subtitles;
			subtitles.Id = AccessTree::c_SubtitlesId;
			subtitles.Role = AccessRole::Label;
			subtitles.Live = true;
			subtitles.Bounds = m_SubtitleBounds;
			for (const Subtitle& subtitle : m_Subtitles)
			{
				if (!subtitles.Value.empty())
					subtitles.Value += "\n";
				subtitles.Value += subtitle.Speaker.empty() ? subtitle.Text : subtitle.Speaker + ": " + subtitle.Text;
			}
			tree.Nodes[0].Children.push_back(subtitles.Id);
			tree.Nodes.push_back(std::move(subtitles));
		}

		if (m_UIFocused && tree.Find(static_cast<uint64_t>(m_UIFocused)))
			tree.Focus = static_cast<uint64_t>(m_UIFocused);
		return tree;
	}

	void Scene::DoAccessAction(const AccessAction& action)
	{
		// A dropdown's option is an id made from its dropdown's.
		UUID target = action.Target;
		int option = -1;
		const UIElement* element = FindUIElement(target);
		if (!element)
		{
			for (auto [handle, dropdown] : m_Registry.view<UIDropdownComponent>().each())
			{
				const UUID id = m_Registry.get<IDComponent>(handle).ID;
				for (size_t i = 0; i < dropdown.Options.size() && option < 0; i++)
				{
					if (AccessTree::GetOptionId(static_cast<uint64_t>(id), i) == action.Target)
					{
						target = id;
						option = static_cast<int>(i);
					}
				}
				if (option >= 0)
					break;
			}
			element = option >= 0 ? FindUIElement(target) : nullptr;
		}
		// Only the modal canvas can be used while one shows, as with the player's own input.
		if (!element || !element->Interactable || (m_UIModalCanvas != entt::null && element->Canvas != m_UIModalCanvas))
			return;

		Entity entity = TryGetEntityByUUID(target);
		std::vector<UIEvent> events;
		const auto focus = [&]()
		{
			if (CanTakeUIFocus(target))
			{
				ChangeUIFocus(target, events);
				ScrollUIIntoView(target);
			}
		};

		if (option >= 0)
		{
			if (action.Kind == AccessActionKind::Click)
			{
				focus();
				SelectUIDropdownOption(target, option, events);
			}
		}
		else
		{
			switch (action.Kind)
			{
				case AccessActionKind::Focus:
					focus();
					break;
				case AccessActionKind::Click:
					if (!IsUIWidget(element->Handle))
						break;
					focus();
					events.push_back({ "clicked", target });
					// The options are the dropdown's children here, so a click doesn't open its list.
					if (!entity.HasComponent<UIDropdownComponent>())
						ActivateUIWidget(target, events);
					ApplyUIBindingClicks(events);
					break;
				case AccessActionKind::Increment:
				case AccessActionKind::Decrement:
					if (const auto* slider = entity.TryGetComponent<UISliderComponent>())
					{
						const float direction = action.Kind == AccessActionKind::Increment ? 1.0f : -1.0f;
						const float sign = slider->Max >= slider->Min ? 1.0f : -1.0f;
						SetUISliderValue(target, slider->Value + direction * sign * UISliderKeyStep(slider->Min, slider->Max, slider->Step), events);
					}
					break;
				case AccessActionKind::SetNumericValue:
					if (entity.HasComponent<UISliderComponent>())
						SetUISliderValue(target, static_cast<float>(action.Number), events);
					break;
				case AccessActionKind::SetValue:
					if (auto* input = entity.TryGetComponent<UITextInputComponent>(); input && entity.HasComponent<TextComponent>())
					{
						std::string& value = entity.GetComponent<TextComponent>().Text;
						const std::string before = value;
						UITextSelection all;
						all.Anchor = 0;
						all.Caret = value.size();
						InsertUIText(value, all, action.Text, input->MultiLine, input->MaxLength);
						if (value != before)
							events.push_back({ "changed", target, value });
						input->RuntimeSelection = all;
					}
					break;
			}
		}
		PlayUISounds(events, 0, false);
		EmitUIEvents(events);
	}

}
