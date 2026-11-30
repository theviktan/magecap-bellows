#pragma once

#include "Bellows/Scene/Scene.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <optional>
#include <string>

namespace Bellows {

	// The 2D view's rulers along the viewport's top and left edges, and the guides dragged out of them:
	// drag from a ruler to make a guide, drag a guide to move it, and drop it back on a ruler (or
	// right-click it) to remove it. The guides are the scene's (Scene::GetGuides), so saving and undo
	// cover them; each finished change is handed to the editor to commit.
	class ViewportGuides
	{
	public:
		// The viewport as this frame shows it.
		struct Frame
		{
			glm::vec2 ViewportPosition { 0.0f };	// Screen pixels
			glm::vec2 ViewportSize { 1.0f };
			glm::mat4 ViewProjection { 1.0f };		// The 2D view's camera
			float GridStep = 0.0f;					// Guides being dragged snap to it; 0 doesn't snap
			bool Hovered = false;					// The mouse is on the viewport, not on a floating toolbar
			bool CameraActive = false;				// The view is being panned (a right click starts that too)
			bool GizmoHovered = false;				// The gizmo's handles come first
		};

		static float GetRulerSize();

		// Hovering and dragging, before the gizmo and picking: true while the rulers or a guide have the
		// mouse, so nothing else takes its clicks.
		bool Update(const Frame& frame, SceneGuides& guides);
		// The guide lines, under the gizmo. 'snappedVertical' and 'snappedHorizontal' are the guides an
		// entity being moved has landed on, drawn brighter.
		void DrawGuides(const Frame& frame, const SceneGuides& guides, std::optional<size_t> snappedVertical,
			std::optional<size_t> snappedHorizontal) const;
		// The rulers, over everything in the viewport but its floating toolbars.
		void DrawRulers(const Frame& frame) const;

		bool IsDragging() const { return m_Drag.has_value(); }
		// The undo description of a change finished this frame ("Add guide", "Move guide", ...), once.
		std::string TakeFinishedChange();
	private:
		struct Drag
		{
			bool Vertical = false;					// A vertical guide (at an X), or a horizontal one (at a Y)
			std::optional<size_t> Index;			// The guide moved; none for a new one from a ruler
			float Value = 0.0f;
			bool OverRuler = false;					// Let go here, it's removed (or not made)
		};
		struct Hover
		{
			bool Vertical = false;
			size_t Index = 0;
		};

		bool OverTopRuler(const Frame& frame, glm::vec2 mouse) const;
		bool OverLeftRuler(const Frame& frame, glm::vec2 mouse) const;
	private:
		std::optional<Drag> m_Drag;
		std::optional<Hover> m_Hover;
		std::optional<Hover> m_MenuGuide;			// The guide the right-click menu is for
		std::string m_FinishedChange;
	};

}
