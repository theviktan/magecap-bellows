#pragma once

#include "Bellows/Core/Base.h"

#include <glm/glm.hpp>

#include <array>
#include <deque>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Bellows {

	// A rectangle of a terrain's samples, inclusive. Empty when Min > Max.
	struct TerrainRegion
	{
		int MinX = 1, MinZ = 1, MaxX = 0, MaxZ = 0;

		bool IsEmpty() const { return MinX > MaxX || MinZ > MaxZ; }
		void Add(const TerrainRegion& other);
	};

	enum class TerrainBrush : uint8_t
	{
		Raise,		// Up by Strength meters a step at the center
		Lower,		// Down by Strength meters
		Smooth,		// Towards the average of the neighbors, Strength 0-1 of the way
		Flatten,	// Towards Target, Strength 0-1 of the way
	};

	// What a terrain is made of, kept in a .bterrain file: a square grid of heights (in meters), up to
	// eight painted layer weights at every height sample, and holes, one per grid cell. Coordinates
	// are the grid's: a sample (x, z) with x and z from 0 to the resolution, a cell (x, z) from 0 to
	// the resolution - 1. Where on the ground that lands, and how big a cell is, is the Terrain
	// component's business (TerrainComponent).
	class TerrainData
	{
	public:
		static constexpr uint32_t c_MaxLayers = 8;
		static constexpr uint32_t c_MinResolution = 16;
		static constexpr uint32_t c_MaxResolution = 4096;
		static constexpr uint32_t c_DefaultResolution = 256;

		// A flat terrain at height 0, painted all over with layer 0. The resolution (cells along a side)
		// is clamped to c_MinResolution-c_MaxResolution.
		explicit TerrainData(uint32_t resolution = c_DefaultResolution);

		uint32_t GetResolution() const { return m_Resolution; }
		uint32_t GetSampleCount() const { return m_Resolution + 1; }

		float GetHeight(uint32_t x, uint32_t z) const { return m_Heights[Index(x, z)]; }
		void SetHeight(uint32_t x, uint32_t z, float height);
		const std::vector<float>& GetHeights() const { return m_Heights; }
		// The height between samples, at grid coordinates (fractions allowed, clamped to the grid), as
		// the triangles drawn and collided with have it.
		float SampleHeight(float x, float z) const;
		// The grid's slope at a sample as an unnormalized normal, for cells 'cellSize' wide.
		glm::vec3 SampleNormal(uint32_t x, uint32_t z, float cellSize) const;
		// The lowest and highest heights.
		glm::vec2 GetHeightRange() const;

		// Layer weights 0-255 at a sample; they add up to 255 (or 0 nowhere: at least one layer shows).
		uint8_t GetWeight(uint32_t x, uint32_t z, uint32_t layer) const { return m_Weights[Index(x, z) * c_MaxLayers + layer]; }
		// Paints a sample all one layer.
		void SetLayer(uint32_t x, uint32_t z, uint32_t layer);
		// Eight weights per sample, sample by sample, row by row.
		const std::vector<uint8_t>& GetWeights() const { return m_Weights; }

		bool IsHole(uint32_t cellX, uint32_t cellZ) const;
		void SetHole(uint32_t cellX, uint32_t cellZ, bool hole);
		// True when any cell is a hole.
		bool HasHoles() const;

		// Brushes, at grid coordinates with a radius in samples. They fall off smoothly to nothing at the
		// edge and return the samples (or, for holes, the samples around the cells) they changed.
		TerrainRegion ApplyBrush(TerrainBrush brush, glm::vec2 center, float radius, float strength, float target = 0.0f);
		// Paints a layer, 'strength' (0-1) of the way to all that layer at the center.
		TerrainRegion Paint(uint32_t layer, glm::vec2 center, float radius, float strength);
		// Cuts holes (or fills them) in every cell whose center is inside the radius.
		TerrainRegion SetHoles(glm::vec2 center, float radius, bool hole);

		// Writes a rectangle back as it was saved (an undo): 'heights' and 'weights' for its samples row by
		// row, 'holes' one byte per cell from Min to Max - 1. False, with nothing changed, when the sizes
		// don't fit the region or the region doesn't fit the grid.
		bool RestoreRegion(const TerrainRegion& region, std::span<const float> heights, std::span<const uint8_t> weights, std::span<const uint8_t> holes);

		// Raises (or lowers) everything by 'offset' meters.
		void Offset(float offset);

		// Moves up with every change, so whoever mirrors the data (the renderer, physics) knows it's out of
		// date: each keeps the version it last caught up with.
		uint64_t GetVersion() const { return m_Version; }
		void MarkChanged(const TerrainRegion& region);
		void MarkAllChanged();
		// The samples changed since 'version' (all of them when that's too long ago to know).
		TerrainRegion GetChangesSince(uint64_t version) const;

		Ref<TerrainData> Clone() const;

		// The .bterrain file: a small header, then the heights, weights and hole bits, little-endian.
		std::vector<uint8_t> Serialize() const;
		// Reads a .bterrain file; null with 'error' set when it isn't one or is damaged.
		static Ref<TerrainData> Deserialize(std::span<const uint8_t> bytes, std::string& error);
	private:
		size_t Index(uint32_t x, uint32_t z) const { return static_cast<size_t>(z) * GetSampleCount() + x; }
		TerrainRegion Clip(glm::vec2 center, float radius) const;
	private:
		uint32_t m_Resolution = c_DefaultResolution;
		std::vector<float> m_Heights;
		std::vector<uint8_t> m_Weights;
		std::vector<uint8_t> m_Holes;	// One bit per cell
		// The latest changes, newest last, each with the version it made.
		std::deque<std::pair<uint64_t, TerrainRegion>> m_History;
		uint64_t m_Version = 0;
	};

}
