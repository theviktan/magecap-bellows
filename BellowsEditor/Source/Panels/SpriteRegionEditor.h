#pragma once

#include "Bellows/Core/UUID.h"
#include "Bellows/Renderer/Texture.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/SheetGrid.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>

namespace Bellows {

	// The Inspector's sprite slicer, under a Sprite Renderer: its image with the part shown, to pick
	// the Region from (a cell of a sheet, a block of cells, or any rectangle) and, for a sliced sprite,
	// to drag its Border. It changes the component directly; each finished drag is one undo step.
	class SpriteRegionEditor
	{
	public:
		enum class Mode : uint8_t { Cells = 0, Rectangle, Border };

		void Draw(SpriteRendererComponent& sprite, UUID entity);
	private:
		void DrawView(SpriteRendererComponent& sprite, const Texture2D& texture);
	private:
		// The sprite the choices below are for: a different entity or image starts over.
		UUID m_Entity = UUID(0);
		std::string m_Texture;
		Mode m_Mode = Mode::Cells;
		SheetGrid m_Grid;
		bool m_Dragging = false;
		int m_DragCell = -1;					// Cells: the cell the drag started on
		glm::vec2 m_DragStart { 0.0f };			// Rectangle: where it started, in image pixels
		int m_DragEdge = -1;					// Border: 0 left, 1 top, 2 right, 3 bottom
	};

}
