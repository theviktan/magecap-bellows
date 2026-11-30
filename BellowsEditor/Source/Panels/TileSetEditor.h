#pragma once

#include "Bellows/Scene/TileSet.h"

#include <cstdint>
#include <string>

namespace Bellows {

	// The Inspector's editor for a tileset's tiles (under its image settings): which tiles are solid,
	// the terrains and the neighbors each terrain tile joins up with, and animated tiles.
	class TileSetEditor
	{
	public:
		enum class Mode : uint8_t { Collision = 0, Terrains, Animation };

		// True when it changed the tileset (to be saved).
		bool Draw(TileSet& tileSet);
	private:
		bool DrawTerrainList(TileSet& tileSet);
		bool DrawAnimation(TileSet& tileSet, int tileCount);
	private:
		const TileSet* m_Shown = nullptr;	// The tileset the choices below belong to
		Mode m_Mode = Mode::Collision;
		int m_Terrain = 0;					// The terrain clicks on tiles mark
		int m_AnimatedTile = -1;			// The tile whose animation is shown
		std::string m_NameEdit;
		int m_NameEditTerrain = -1;
		bool m_NameRefused = false;
	};

}
