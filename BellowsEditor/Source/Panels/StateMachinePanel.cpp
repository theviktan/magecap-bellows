#include "StateMachinePanel.h"

#include "EditorLayer.h"
#include "EditorTheme.h"
#include "EditorUI.h"
#include "IconsLucide.h"

#include "Bellows/Scene/AnimatorSystem.h"
#include "Bellows/Scene/Entity.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace Bellows {

	namespace {

		// A state's box on the graph, and the Any State box's place (fixed, left of the origin).
		constexpr glm::vec2 c_NodeSize { 150.0f, 46.0f };
		constexpr glm::vec2 c_AnyStatePosition { -260.0f, 0.0f };
		constexpr float c_DetailsWidth = 300.0f;

		ImVec2 ToImVec(glm::vec2 v) { return ImVec2(v.x, v.y); }
		glm::vec2 ToVec(ImVec2 v) { return glm::vec2(v.x, v.y); }

		// The distance from 'point' to the segment from 'a' to 'b'.
		float DistanceToSegment(glm::vec2 point, glm::vec2 a, glm::vec2 b)
		{
			const glm::vec2 ab = b - a;
			const float lengthSquared = glm::dot(ab, ab);
			const float t = lengthSquared > 0.0f ? std::clamp(glm::dot(point - a, ab) / lengthSquared, 0.0f, 1.0f) : 0.0f;
			return glm::length(point - (a + ab * t));
		}

		// Where the line from a box's center toward 'toward' leaves the box.
		glm::vec2 BoxEdge(glm::vec2 center, glm::vec2 half, glm::vec2 toward)
		{
			const glm::vec2 d = toward - center;
			if (std::abs(d.x) < 1e-4f && std::abs(d.y) < 1e-4f)
				return center;
			const float tx = std::abs(d.x) > 1e-4f ? half.x / std::abs(d.x) : 1e9f;
			const float ty = std::abs(d.y) > 1e-4f ? half.y / std::abs(d.y) : 1e9f;
			return center + d * std::min(std::min(tx, ty), 1.0f);
		}

		// The tests that suit a parameter's type, and their names.
		std::vector<TransitionTest> TestsFor(AnimatorParameterType type)
		{
			switch (type)
			{
				case AnimatorParameterType::Flag:		return { TransitionTest::IsTrue, TransitionTest::IsFalse };
				case AnimatorParameterType::Trigger:	return { TransitionTest::Triggered };
				case AnimatorParameterType::Number:		break;
			}
			return { TransitionTest::Greater, TransitionTest::Less, TransitionTest::Equal, TransitionTest::NotEqual };
		}

		const char* TestLabel(TransitionTest test)
		{
			switch (test)
			{
				case TransitionTest::Greater:	return "is above";
				case TransitionTest::Less:		return "is below";
				case TransitionTest::Equal:		return "is";
				case TransitionTest::NotEqual:	return "is not";
				case TransitionTest::IsTrue:	return "is on";
				case TransitionTest::IsFalse:	return "is off";
				case TransitionTest::Triggered:	return "is set";
			}
			return "";
		}

		// A name no state has, from 'base' ("Idle", "Idle 2", ...).
		std::string UniqueStateName(const AnimatorComponent& animator, const std::string& base)
		{
			std::string name = base.empty() ? std::string("State") : base.substr(0, AnimationState::MaxNameLength - 4);
			const std::string start = name;
			for (int n = 2; animator.FindState(name) >= 0; n++)
				name = start + " " + std::to_string(n);
			return name;
		}

	}

	void StateMachinePanel::OnImGuiRender(bool* open)
	{
		UI::PrepareDockedBackground(WindowName);
		if (!ImGui::Begin(WindowName, open))
		{
			ImGui::End();
			return;
		}

		Entity entity = m_Editor.GetPrimarySelection();
		AnimatorComponent* animator = entity ? entity.TryGetComponent<AnimatorComponent>() : nullptr;
		if (!animator)
		{
			UI::CenteredText("Select an entity with an Animator to see its state machine");
			m_Entity = 0;
			ImGui::End();
			return;
		}
		if (entity.GetUUID() != m_Entity)
		{
			m_Entity = entity.GetUUID();
			m_SelectedState = -1;
			m_SelectedTransition = -1;
			m_LinkFrom = NotLinking;
			m_Centered = false;
		}
		// A state or transition removed elsewhere (undo, a script) is no longer selected.
		if (m_SelectedState >= static_cast<int>(animator->States.size()))
			m_SelectedState = -1;
		if (m_SelectedTransition >= static_cast<int>(animator->Transitions.size()))
			m_SelectedTransition = -1;

		const MeshRendererComponent* meshRenderer = entity.TryGetComponent<MeshRendererComponent>();
		const MeshSkin* skin = meshRenderer && meshRenderer->RuntimeMesh ? meshRenderer->RuntimeMesh->GetSkin() : nullptr;
		m_Skin = skin;

		const float detailsWidth = c_DetailsWidth * Theme::GetScale();
		const float graphWidth = std::max(ImGui::GetContentRegionAvail().x - detailsWidth - ImGui::GetStyle().ItemSpacing.x, 100.0f);
		if (ImGui::BeginChild("##Graph", ImVec2(graphWidth, 0.0f), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
			DrawGraph(*animator);
		ImGui::EndChild();
		ImGui::SameLine();
		if (ImGui::BeginChild("##Details", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders))
			DrawDetails(*animator, skin);
		ImGui::EndChild();
		ImGui::End();
	}

	void StateMachinePanel::DrawGraph(AnimatorComponent& animator)
	{
		const float scale = Theme::GetScale();
		const ImVec2 canvasMin = ImGui::GetCursorScreenPos();
		const ImVec2 canvasSize(std::max(ImGui::GetContentRegionAvail().x, 50.0f), std::max(ImGui::GetContentRegionAvail().y, 50.0f));
		const ImVec2 canvasMax(canvasMin.x + canvasSize.x, canvasMin.y + canvasSize.y);
		if (!m_Centered)
		{
			m_Pan = glm::vec2(canvasSize.x * 0.5f, canvasSize.y * 0.4f);
			if (!animator.States.empty())
				m_Pan -= animator.States.front().Position * scale;
			m_Centered = true;
		}
		const auto toScreen = [&](glm::vec2 graph) { return glm::vec2(canvasMin.x, canvasMin.y) + m_Pan + graph * scale; };
		const auto toGraph = [&](glm::vec2 screen) { return (screen - glm::vec2(canvasMin.x, canvasMin.y) - m_Pan) / scale; };
		const glm::vec2 half = c_NodeSize * 0.5f * scale;

		ImGui::InvisibleButton("##Canvas", canvasSize, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
		const bool canvasHovered = ImGui::IsItemHovered();
		const glm::vec2 mouse = ToVec(ImGui::GetIO().MousePos);

		ImDrawList* draw = ImGui::GetWindowDrawList();
		draw->PushClipRect(canvasMin, canvasMax, true);
		draw->AddRectFilled(canvasMin, canvasMax, Theme::Field);
		// A grid that moves with the graph.
		const float step = 32.0f * scale;
		for (float x = std::fmod(m_Pan.x, step); x < canvasSize.x; x += step)
			draw->AddLine(ImVec2(canvasMin.x + x, canvasMin.y), ImVec2(canvasMin.x + x, canvasMax.y), Theme::Separator);
		for (float y = std::fmod(m_Pan.y, step); y < canvasSize.y; y += step)
			draw->AddLine(ImVec2(canvasMin.x, canvasMin.y + y), ImVec2(canvasMax.x, canvasMin.y + y), Theme::Separator);

		// Each box's center on screen: the states, then Any State.
		const auto center = [&](int state) { return toScreen((state == AnyState ? c_AnyStatePosition : animator.States[static_cast<size_t>(state)].Position) + c_NodeSize * 0.5f); };
		const auto stateAt = [&](glm::vec2 screen) -> int
		{
			for (int i = static_cast<int>(animator.States.size()) - 1; i >= 0; i--)
			{
				const glm::vec2 c = center(i);
				if (std::abs(screen.x - c.x) <= half.x && std::abs(screen.y - c.y) <= half.y)
					return i;
			}
			const glm::vec2 any = center(AnyState);
			if (std::abs(screen.x - any.x) <= half.x && std::abs(screen.y - any.y) <= half.y)
				return AnyState;
			return NotLinking;
		};

		// The transitions: an arrow from box to box, moved aside when there's one each way, with its
		// head halfway along.
		int hoveredTransition = -1;
		for (size_t t = 0; t < animator.Transitions.size(); t++)
		{
			const AnimationTransition& transition = animator.Transitions[t];
			const int from = transition.From.empty() ? AnyState : animator.FindState(transition.From);
			const int to = animator.FindState(transition.To);
			if (to < 0 || (from < 0 && from != AnyState))
				continue;
			glm::vec2 a = center(from), b = center(to);
			glm::vec2 direction = b - a;
			const float length = glm::length(direction);
			if (length < 1.0f)
				continue;
			direction /= length;
			const glm::vec2 side(-direction.y, direction.x);
			const bool twoWay = std::any_of(animator.Transitions.begin(), animator.Transitions.end(), [&](const AnimationTransition& other)
				{ return other.From == transition.To && other.To == transition.From; });
			if (twoWay)
			{
				a += side * 7.0f * scale;
				b += side * 7.0f * scale;
			}
			a = BoxEdge(a, half, b);
			b = BoxEdge(b, half, a);
			if (canvasHovered && DistanceToSegment(mouse, a, b) < 6.0f * scale)
				hoveredTransition = static_cast<int>(t);
			const bool selected = static_cast<int>(t) == m_SelectedTransition;
			const ImU32 color = selected ? Theme::Accent : hoveredTransition == static_cast<int>(t) ? Theme::Text : Theme::NeutralBright;
			draw->AddLine(ToImVec(a), ToImVec(b), color, (selected ? 2.5f : 1.75f) * scale);
			const glm::vec2 middle = (a + b) * 0.5f;
			const float head = 7.0f * scale;
			draw->AddTriangleFilled(ToImVec(middle + direction * head), ToImVec(middle - direction * head + side * head * 0.8f),
				ToImVec(middle - direction * head - side * head * 0.8f), color);
		}

		// The transition being made follows the mouse.
		if (m_LinkFrom != NotLinking)
		{
			const glm::vec2 a = center(m_LinkFrom);
			draw->AddLine(ToImVec(a), ToImVec(mouse), Theme::Accent, 2.0f * scale);
		}

		// The boxes.
		const int current = animator.RuntimeState;
		const bool live = animator.RuntimePreview || m_Editor.GetSceneState() != SceneState::Edit;
		// The start state's place (none: NotLinking, which no box has).
		const int startState = animator.States.empty() ? NotLinking : animator.StartState.empty() ? 0 : animator.FindState(animator.StartState);
		const auto drawBox = [&](int state, const char* title, const char* subtitle)
		{
			const glm::vec2 c = center(state);
			const ImVec2 min = ToImVec(c - half), max = ToImVec(c + half);
			const bool selected = state != AnyState && state == m_SelectedState;
			const bool running = live && state == current;
			const float rounding = 6.0f * scale;
			draw->AddRectFilled(min, max, state == AnyState ? Theme::PanelRaised : Theme::CardBackground, rounding);
			if (state == startState)
				draw->AddRectFilled(min, ImVec2(min.x + 5.0f * scale, max.y), Theme::Accent, rounding, ImDrawFlags_RoundLeft);
			if (running)
			{
				// How far the state's clip has played this time round.
				const float duration = animator.RuntimePlayer.GetDuration();
				const float share = duration > 0.0f ? std::clamp(animator.RuntimePlayer.GetTime() / duration, 0.0f, 1.0f) : 0.0f;
				draw->AddRectFilled(ImVec2(min.x + 4.0f * scale, max.y - 5.0f * scale), ImVec2(min.x + 4.0f * scale + (max.x - min.x - 8.0f * scale) * share,
					max.y - 3.0f * scale), Theme::Accent, 2.0f * scale);
			}
			draw->AddRect(min, max, running ? IM_COL32(110, 200, 120, 255) : selected ? Theme::Accent : Theme::BorderStrong, rounding,
				(running || selected ? 2.0f : 1.0f) * scale);
			const ImVec2 titleSize = ImGui::CalcTextSize(title);
			draw->AddText(ImVec2(c.x - titleSize.x * 0.5f, min.y + 6.0f * scale), Theme::Text, title);
			if (subtitle && *subtitle)
			{
				const float small = ImGui::GetFontSize() * 0.85f;
				const ImVec2 subtitleSize = ImGui::GetFont()->CalcTextSizeA(small, FLT_MAX, 0.0f, subtitle);
				draw->AddText(ImGui::GetFont(), small, ImVec2(c.x - subtitleSize.x * 0.5f, max.y - small - 7.0f * scale), Theme::TextMuted, subtitle);
			}
		};
		drawBox(AnyState, "Any State", "transitions from every state");
		for (size_t i = 0; i < animator.States.size(); i++)
		{
			const AnimationState& state = animator.States[i];
			drawBox(static_cast<int>(i), state.Name.c_str(), state.Motion.empty() ? "nothing" : state.Motion.c_str());
		}
		if (animator.States.empty())
		{
			const char* hint = "Right-click to add a state";
			const ImVec2 size = ImGui::CalcTextSize(hint);
			draw->AddText(ImVec2((canvasMin.x + canvasMax.x - size.x) * 0.5f, (canvasMin.y + canvasMax.y) * 0.5f + 40.0f * scale), Theme::TextMuted, hint);
		}
		draw->PopClipRect();

		// Mouse: left picks (or finishes a transition) and drags a state; middle or right drag pans; right
		// click opens the menu.
		const int hoveredState = canvasHovered ? stateAt(mouse) : NotLinking;
		if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			if (m_LinkFrom != NotLinking)
			{
				if (hoveredState >= 0 && !(m_LinkFrom == AnyState && hoveredState < 0)
					&& animator.Transitions.size() < AnimationTransition::MaxTransitions)
				{
					AnimationTransition transition;
					transition.From = m_LinkFrom == AnyState ? std::string() : animator.States[static_cast<size_t>(m_LinkFrom)].Name;
					transition.To = animator.States[static_cast<size_t>(hoveredState)].Name;
					animator.Transitions.push_back(std::move(transition));
					m_SelectedTransition = static_cast<int>(animator.Transitions.size()) - 1;
					m_SelectedState = -1;
					m_Editor.CommitChange("Add transition");
				}
				m_LinkFrom = NotLinking;
			}
			else if (hoveredState >= 0)
			{
				m_SelectedState = hoveredState;
				m_SelectedTransition = -1;
			}
			else if (hoveredTransition >= 0)
			{
				m_SelectedTransition = hoveredTransition;
				m_SelectedState = -1;
			}
			else
			{
				m_SelectedState = -1;
				m_SelectedTransition = -1;
			}
		}
		// A selected state follows the mouse while the left button is held; the drag is one undo step.
		if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) && m_SelectedState >= 0 && m_LinkFrom == NotLinking
			&& hoveredTransition < 0)
		{
			animator.States[static_cast<size_t>(m_SelectedState)].Position += ToVec(ImGui::GetIO().MouseDelta) / scale;
		}
		if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 4.0f)))
			m_Pan += ToVec(ImGui::GetIO().MouseDelta);

		if (canvasHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::GetIO().MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < 16.0f * scale * scale)
		{
			if (m_LinkFrom != NotLinking)
				m_LinkFrom = NotLinking;
			else
			{
				m_MenuAt = toGraph(mouse);
				m_MenuState = hoveredState;
				if (hoveredState >= 0)
				{
					m_SelectedState = hoveredState;
					m_SelectedTransition = -1;
				}
				ImGui::OpenPopup("##GraphMenu");
			}
		}
		if (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
			m_LinkFrom = NotLinking;
		if (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !ImGui::IsAnyItemActive())
		{
			if (m_SelectedState >= 0)
				DeleteState(animator, m_SelectedState);
			else if (m_SelectedTransition >= 0)
			{
				animator.Transitions.erase(animator.Transitions.begin() + m_SelectedTransition);
				m_SelectedTransition = -1;
				m_Editor.CommitChange("Delete transition");
			}
		}

		if (ImGui::BeginPopup("##GraphMenu"))
		{
			if (m_MenuState == NotLinking)
			{
				ImGui::BeginDisabled(animator.States.size() >= AnimationState::MaxStates);
				if (ImGui::MenuItem(ICON_PLUS "  Add State"))
					AddState(animator, m_MenuAt - c_NodeSize * 0.5f, m_Skin);
				ImGui::EndDisabled();
			}
			else
			{
				if (ImGui::MenuItem(ICON_ARROW_RIGHT "  Make Transition"))
					m_LinkFrom = m_MenuState;
				ImGui::SetItemTooltip("Then click the state it goes to");
				if (m_MenuState >= 0)
				{
					if (ImGui::MenuItem(ICON_FLAG "  Set as Start State", nullptr, m_MenuState == startState))
					{
						animator.StartState = animator.States[static_cast<size_t>(m_MenuState)].Name;
						m_Editor.CommitChange("Start state");
					}
					if (ImGui::MenuItem(ICON_TRASH_2 "  Delete State"))
						DeleteState(animator, m_MenuState);
				}
			}
			ImGui::EndPopup();
		}
	}

	void StateMachinePanel::AddState(AnimatorComponent& animator, glm::vec2 position, const MeshSkin* skin)
	{
		if (animator.States.size() >= AnimationState::MaxStates)
			return;
		AnimationState state;
		state.Name = UniqueStateName(animator, animator.States.empty() ? "Idle" : "State");
		state.Position = position;
		if (skin && !AnimatorSystem::GetClips(animator, *skin).empty())
			state.Motion = AnimatorSystem::GetClips(animator, *skin).front()->GetName();
		animator.States.push_back(std::move(state));
		m_SelectedState = static_cast<int>(animator.States.size()) - 1;
		m_SelectedTransition = -1;
		m_Editor.CommitChange("Add state");
	}

	void StateMachinePanel::DeleteState(AnimatorComponent& animator, int index)
	{
		if (index < 0 || static_cast<size_t>(index) >= animator.States.size())
			return;
		const std::string name = animator.States[static_cast<size_t>(index)].Name;
		// Its transitions go with it.
		std::erase_if(animator.Transitions, [&](const AnimationTransition& transition) { return transition.From == name || transition.To == name; });
		if (animator.StartState == name)
			animator.StartState.clear();
		animator.States.erase(animator.States.begin() + index);
		m_SelectedState = -1;
		m_SelectedTransition = -1;
		m_Editor.CommitChange("Delete state");
	}

	void StateMachinePanel::DrawDetails(AnimatorComponent& animator, const MeshSkin* skin)
	{
		// Each entity's state or transition gets its own widget IDs, so a field still being typed in when
		// another one is picked doesn't carry its text over to it.
		const std::string entityID = std::to_string(static_cast<uint64_t>(m_Entity));
		if (m_SelectedState >= 0)
		{
			ImGui::PushID(entityID.c_str());
			ImGui::PushID("State");
			ImGui::PushID(m_SelectedState);
			DrawStateDetails(animator, skin, animator.States[static_cast<size_t>(m_SelectedState)]);
			ImGui::PopID();
			ImGui::PopID();
			ImGui::PopID();
			return;
		}
		if (m_SelectedTransition >= 0)
		{
			ImGui::PushID(entityID.c_str());
			ImGui::PushID("Transition");
			ImGui::PushID(m_SelectedTransition);
			DrawTransitionDetails(animator, animator.Transitions[static_cast<size_t>(m_SelectedTransition)]);
			ImGui::PopID();
			ImGui::PopID();
			ImGui::PopID();
			return;
		}
		UI::SectionHeader("State Machine");
		UI::TextMutedWrapped("Each state plays a clip or blend space. Transitions move between states when their conditions on the "
			"Animator's parameters hold (and, with an exit time, once the clip has played that far).");
		ImGui::Spacing();
		UI::TextMutedWrapped("Right-click the graph to add a state; right-click a state to make a transition from it, then click "
			"where it goes. Drag states to arrange them; drag with the right or middle button to move around. Delete removes "
			"the selected state or transition.");
		ImGui::Spacing();
		ImGui::Text("%zu states, %zu transitions", animator.States.size(), animator.Transitions.size());
		if (!animator.States.empty())
			UI::TextMutedWrapped("With states, the Animator plays its start state when the game starts (its Clip is unused).");
		ImGui::Spacing();
		ImGui::BeginDisabled(animator.States.size() >= AnimationState::MaxStates);
		if (ImGui::Button(ICON_PLUS "  Add State", ImVec2(-FLT_MIN, 0.0f)))
			AddState(animator, glm::vec2(40.0f * static_cast<float>(animator.States.size() % 5), 80.0f * static_cast<float>(animator.States.size() / 5)), skin);
		ImGui::EndDisabled();
	}

	void StateMachinePanel::DrawStateDetails(AnimatorComponent& animator, const MeshSkin* skin, AnimationState& state)
	{
		UI::SectionHeader("State");
		if (UI::BeginPropertyGrid("State"))
		{
			std::string name = state.Name;
			if (UI::Property("Name", name, "What transitions and scripts call it; unique on this Animator"))
			{
				if (name.size() > AnimationState::MaxNameLength)
					name.resize(AnimationState::MaxNameLength);
				// Transitions and the start state follow a rename.
				if (!name.empty() && animator.FindState(name) < 0)
				{
					for (AnimationTransition& transition : animator.Transitions)
					{
						if (transition.From == state.Name)
							transition.From = name;
						if (transition.To == state.Name)
							transition.To = name;
					}
					if (animator.StartState == state.Name)
						animator.StartState = name;
					state.Name = name;
				}
			}

			// What it plays: nothing, a clip or a blend space.
			std::vector<std::string> names = { "Nothing" };
			if (skin)
			{
				for (const Ref<AnimationClip>& clip : AnimatorSystem::GetClips(animator, *skin))
					names.push_back(clip->GetName());
			}
			for (const BlendSpace& space : animator.BlendSpaces)
				names.push_back(space.Name);
			const size_t choices = names.size();
			int selected = 0;
			for (size_t n = 1; n < choices; n++)
			{
				if (names[n] == state.Motion && selected == 0)
					selected = static_cast<int>(n);
			}
			if (selected == 0 && !state.Motion.empty())
			{
				selected = static_cast<int>(names.size());
				names.push_back(state.Motion + " (missing)");
			}
			std::vector<const char*> items;
			for (const std::string& item : names)
				items.push_back(item.c_str());
			if (UI::PropertyCombo("Motion", selected, items.data(), static_cast<int>(items.size()), "The clip or blend space the state plays"))
			{
				if (selected == 0)
					state.Motion.clear();
				else if (selected < static_cast<int>(choices))
					state.Motion = names[static_cast<size_t>(selected)];
			}
			UI::PropertySlider("Speed", state.Speed, -AnimationPlayer::MaxSpeed, AnimationPlayer::MaxSpeed, "%.2f",
				"Times as fast (the Animator's Speed scales it too); negative plays backward");
			UI::Property("Loop", state.Loop, "Off: the clip plays once and holds its end (a transition with an exit time of 1 then moves on)");
			UI::EndPropertyGrid();
		}

		const int index = animator.FindState(state.Name);
		const int startState = animator.StartState.empty() ? 0 : animator.FindState(animator.StartState);
		if (index == startState)
			UI::TextMuted(ICON_FLAG "  The start state");
		else if (ImGui::Button(ICON_FLAG "  Set as Start State", ImVec2(-FLT_MIN, 0.0f)))
		{
			animator.StartState = state.Name;
			m_Editor.CommitChange("Start state");
		}

		UI::SectionHeader("Transitions out");
		bool any = false;
		for (size_t t = 0; t < animator.Transitions.size(); t++)
		{
			const AnimationTransition& transition = animator.Transitions[t];
			if (transition.From != state.Name)
				continue;
			any = true;
			ImGui::PushID(static_cast<int>(t));
			const std::string label = "to " + transition.To + (transition.Conditions.empty() && !transition.HasExitTime ? "  (at once)" : "");
			if (ImGui::Selectable(label.c_str()))
			{
				m_SelectedTransition = static_cast<int>(t);
				m_SelectedState = -1;
			}
			ImGui::PopID();
		}
		if (!any)
			UI::TextMutedWrapped("None. Right-click the state in the graph and choose Make Transition.");
		ImGui::Spacing();
		if (ImGui::Button(ICON_TRASH_2 "  Delete State", ImVec2(-FLT_MIN, 0.0f)))
			DeleteState(animator, index);
	}

	void StateMachinePanel::DrawTransitionDetails(AnimatorComponent& animator, AnimationTransition& transition)
	{
		UI::SectionHeader("Transition");
		const std::string title = (transition.From.empty() ? std::string("Any State") : transition.From) + "  " ICON_ARROW_RIGHT "  " + transition.To;
		ImGui::TextUnformatted(title.c_str());
		if (UI::BeginPropertyGrid("Transition"))
		{
			UI::PropertySlider("Fade", transition.Fade, 0.0f, AnimationPlayer::MaxFadeSeconds, "%.2f s", "Seconds of crossfade into the next state");
			UI::Property("Exit Time", transition.HasExitTime, "Wait until the state's clip has played this far before moving on");
			if (transition.HasExitTime)
				UI::PropertySlider("At", transition.ExitTime, 0.0f, 4.0f, "%.2f", "How much of the clip: 0.5 is halfway, 1 its end, 2 twice round");
			UI::EndPropertyGrid();
		}

		UI::SectionHeader("Conditions");
		if (transition.Conditions.empty())
			UI::TextMutedWrapped(transition.HasExitTime ? "None: it moves on at its exit time." : "None: it moves on at once.");
		size_t remove = transition.Conditions.size();
		for (size_t c = 0; c < transition.Conditions.size(); c++)
		{
			TransitionCondition& condition = transition.Conditions[c];
			ImGui::PushID(static_cast<int>(c));
			const int parameterIndex = animator.FindParameter(condition.Parameter);
			const AnimatorParameterType type = parameterIndex >= 0 ? animator.Parameters[static_cast<size_t>(parameterIndex)].Type : AnimatorParameterType::Number;

			const float removeWidth = ImGui::GetFrameHeight();
			ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - removeWidth - ImGui::GetStyle().ItemSpacing.x, 60.0f));
			const std::string preview = parameterIndex >= 0 ? condition.Parameter : condition.Parameter + " (missing)";
			if (ImGui::BeginCombo("##Parameter", preview.c_str()))
			{
				for (const AnimatorParameter& parameter : animator.Parameters)
				{
					if (ImGui::Selectable(parameter.Name.c_str(), parameter.Name == condition.Parameter))
					{
						condition.Parameter = parameter.Name;
						const std::vector<TransitionTest> tests = TestsFor(parameter.Type);
						if (std::find(tests.begin(), tests.end(), condition.Test) == tests.end())
							condition.Test = tests.front();
						m_Editor.CommitChange("Condition parameter");
					}
				}
				ImGui::EndCombo();
			}
			ImGui::SameLine();
			if (ImGui::Button(ICON_X, ImVec2(removeWidth, 0.0f)))
				remove = c;
			ImGui::SetItemTooltip("Remove this condition");

			const std::vector<TransitionTest> tests = TestsFor(type);
			const bool number = type == AnimatorParameterType::Number;
			ImGui::SetNextItemWidth(number ? ImGui::GetContentRegionAvail().x * 0.5f : -FLT_MIN);
			if (ImGui::BeginCombo("##Test", TestLabel(condition.Test)))
			{
				for (const TransitionTest test : tests)
				{
					if (ImGui::Selectable(TestLabel(test), test == condition.Test))
					{
						condition.Test = test;
						m_Editor.CommitChange("Condition test");
					}
				}
				ImGui::EndCombo();
			}
			if (number)
			{
				ImGui::SameLine();
				ImGui::SetNextItemWidth(-FLT_MIN);
				ImGui::DragFloat("##Value", &condition.Value, 0.05f, 0.0f, 0.0f, "%.2f");
				if (!std::isfinite(condition.Value))
					condition.Value = 0.0f;
			}
			ImGui::Separator();
			ImGui::PopID();
		}
		if (remove < transition.Conditions.size())
		{
			transition.Conditions.erase(transition.Conditions.begin() + static_cast<std::ptrdiff_t>(remove));
			m_Editor.CommitChange("Remove condition");
		}
		ImGui::BeginDisabled(animator.Parameters.empty() || transition.Conditions.size() >= TransitionCondition::MaxConditions);
		if (ImGui::Button(ICON_PLUS "  Add Condition", ImVec2(-FLT_MIN, 0.0f)))
		{
			TransitionCondition condition;
			condition.Parameter = animator.Parameters.front().Name;
			condition.Test = TestsFor(animator.Parameters.front().Type).front();
			transition.Conditions.push_back(std::move(condition));
			m_Editor.CommitChange("Add condition");
		}
		ImGui::EndDisabled();
		if (animator.Parameters.empty())
			UI::TextMutedWrapped("Add parameters in the Animator's Inspector card first.");
		ImGui::Spacing();
		if (ImGui::Button(ICON_TRASH_2 "  Delete Transition", ImVec2(-FLT_MIN, 0.0f)))
		{
			animator.Transitions.erase(animator.Transitions.begin() + m_SelectedTransition);
			m_SelectedTransition = -1;
			m_Editor.CommitChange("Delete transition");
		}
	}

}
