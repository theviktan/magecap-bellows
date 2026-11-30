#pragma once

#include "TilePainting.h"

#include "Bellows/Scene/TileSet.h"

#include <string>

namespace Bellows {

	class EditorLayer;

	// The tiles of the selected TileMap's tileset to paint with, and the tile tools: Select, Paint,
	// Erase, Rectangle and Pick. With a tool other than Select, pressing in the viewport paints the map
	// (EditorLayer runs the strokes).
	class TilePalettePanel
	{
	public:
		static constexpr const char* WindowName = "Tile Palette";

		explicit TilePalettePanel(EditorLayer& editor)
			: m_Editor(editor) {}

		void OnImGuiRender(bool* open);

		TileTool GetTool() const { return m_Tool; }
		void SetTool(TileTool tool) { m_Tool = tool; }
		// The tile Paint and Rectangle put down, by its number in the tileset.
		int GetTile() const { return m_Tile; }
		// Choosing a tile stops painting a terrain.
		void SetTile(int tile) { m_Tile = tile; m_Terrain = -1; }
		// The terrain Paint, Erase and Rectangle paint instead of a tile (its place in the tileset's list),
		// or -1 to paint tiles.
		int GetTerrain() const { return m_Terrain; }
		void SetTerrain(int terrain) { m_Terrain = terrain; }
	private:
		void DrawToolbar(bool editing, const std::string& tileSetPath);
		void DrawTerrains(const TileSet& tileSet, bool editing);
	private:
		EditorLayer& m_Editor;
		TileTool m_Tool = TileTool::Select;
		int m_Tile = 0;
		int m_Terrain = -1;
		float m_Zoom = 0.0f;	// Screen pixels per image pixel; 0 fits the tiles to the panel
	};

}
