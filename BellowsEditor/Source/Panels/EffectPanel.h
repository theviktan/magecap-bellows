#pragma once

#include "Bellows/Core/UUID.h"
#include "Bellows/Scene/Entity.h"

namespace Bellows {

	class EditorLayer;

	// The effect tab's timeline: the open effect's length, its looping preview and its layers as bars on
	// a time ruler. Drag a bar to move its start, its right edge to set how long it lasts; click a layer's
	// name to pick it (the Inspector edits what it shows). Add Layer puts a new kind of layer in.
	class EffectPanel
	{
	public:
		static constexpr const char* WindowName = "Effect";

		explicit EffectPanel(EditorLayer& editor)
			: m_Editor(editor) {}

		// Drawn only while an effect is open.
		void OnImGuiRender();
	private:
		void DrawToolbar(Entity root);
		void DrawLayers(Entity root);
		void DrawAddLayerMenu(Entity root);
	private:
		EditorLayer& m_Editor;
		UUID m_Dragging = 0;			// The layer whose bar is held
		bool m_DraggingEnd = false;		// Its right edge (how long it lasts) rather than the bar
		float m_DragOffset = 0.0f;		// Seconds from the bar's start to where it was grabbed
		float m_PixelsPerSecond = 220.0f;
	};

}
