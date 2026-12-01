#pragma once

#include "Bellows/Core/UUID.h"
#include "Bellows/Scene/Components.h"

#include <glm/glm.hpp>

namespace Bellows {

	class EditorLayer;

	// The selected entity's Animator state machine as a graph: its states as boxes, its transitions as
	// arrows, and the selected one's settings beside them. While the game (or the Animator's Preview)
	// runs, the state it's in is lit, with how far its clip has played.
	class StateMachinePanel
	{
	public:
		static constexpr const char* WindowName = "State Machine";

		explicit StateMachinePanel(EditorLayer& editor)
			: m_Editor(editor) {}

		void OnImGuiRender(bool* open);
	private:
		void DrawGraph(AnimatorComponent& animator);
		void DrawDetails(AnimatorComponent& animator, const MeshSkin* skin);
		void DrawStateDetails(AnimatorComponent& animator, const MeshSkin* skin, AnimationState& state);
		void DrawTransitionDetails(AnimatorComponent& animator, AnimationTransition& transition);
		void AddState(AnimatorComponent& animator, glm::vec2 position, const MeshSkin* skin);
		void DeleteState(AnimatorComponent& animator, int state);
	private:
		EditorLayer& m_Editor;
		UUID m_Entity = 0;				// Whose graph is shown; another entity starts with nothing selected
		glm::vec2 m_Pan { 0.0f };		// Where the graph's origin is, from the canvas's top-left corner
		bool m_Centered = false;		// The graph has been placed in the canvas once
		int m_SelectedState = -1;
		int m_SelectedTransition = -1;
		int m_LinkFrom = NotLinking;	// Making a transition: from this state (AnyState for any state)
		glm::vec2 m_MenuAt { 0.0f };	// Where the canvas's menu was opened, in the graph's space
		int m_MenuState = NotLinking;	// The state the menu was opened on (AnyState, or NotLinking for the canvas)
		const MeshSkin* m_Skin = nullptr;	// The shown Animator's model's clips, this frame (null: none)

		static constexpr int AnyState = -1;
		static constexpr int NotLinking = -2;
	};

}
