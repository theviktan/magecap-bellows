#include "bwpch.h"
#include "Bellows/Renderer/LightProbes.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Bellows {

	namespace {

		constexpr char c_Magic[4] = { 'B', 'G', 'I', 'P' };
		// 1: GI Volumes' grids. 2: then Reflection Probes' captures.
		constexpr uint32_t c_FileVersion = 2;

		// What a .bgi file starts with (little-endian, as every platform Bellows runs on is).
		struct FileHeader
		{
			char Magic[4];
			uint32_t Version;
			uint32_t GridCount;
			uint32_t ReflectionProbeCount;	// Version 2 on; 0 before
		};
		static_assert(sizeof(FileHeader) == 16, "FileHeader is written as it is in memory, so it has no padding");

		// Each grid: this, then its probes (12 floats each: C0, Cx, Cy, Cz), then one byte per probe for
		// whether it's valid, padded to 4 bytes.
		struct FileGrid
		{
			uint64_t Volume;
			float BoxToWorld[16];
			uint32_t Counts[3];
			uint32_t Reserved;
		};
		static_assert(sizeof(FileGrid) == 88, "FileGrid is written as it is in memory, so it has no padding");

		// Each Reflection Probe, after every grid: this, then its faces (ReflectionProbeCapture::Faces).
		struct FileReflectionProbe
		{
			uint64_t Probe;
			float BoxToWorld[16];
			float Position[3];
			uint32_t Size;
		};
		static_assert(sizeof(FileReflectionProbe) == 88, "FileReflectionProbe is written as it is in memory, so it has no padding");

		// A half float that is a number (not infinity or NaN): its exponent isn't all ones.
		bool FiniteHalf(uint16_t value) { return (value & 0x7C00u) != 0x7C00u; }

		size_t Align4(size_t size) { return (size + 3) & ~size_t(3); }

		// Brighter than anything a scene lights (the sun at full is about 100,000 lux): a value past it
		// is a damaged file.
		constexpr float c_MaxValue = 1e7f;

		bool Reasonable(const glm::vec3& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z)
				&& std::abs(value.x) <= c_MaxValue && std::abs(value.y) <= c_MaxValue && std::abs(value.z) <= c_MaxValue;
		}

	}

	namespace SH {

		void Accumulate(ProbeSH& sh, const glm::vec3& direction, const glm::vec3& radiance, float solidAngle)
		{
			const glm::vec3 weighted = radiance * solidAngle;
			sh.C0 += weighted * c_Y0;
			sh.Cx += weighted * (c_Y1 * direction.x);
			sh.Cy += weighted * (c_Y1 * direction.y);
			sh.Cz += weighted * (c_Y1 * direction.z);
		}

		glm::vec3 Irradiance(const ProbeSH& sh, const glm::vec3& normal)
		{
			// The cosine lobe scales band 0 by pi and band 1 by 2 pi / 3 (Ramamoorthi and Hanrahan 2001);
			// divided by pi, that's 1 and 2/3.
			constexpr float c_Band1 = c_Y1 * 2.0f / 3.0f;
			const glm::vec3 value = sh.C0 * c_Y0 + (sh.Cx * normal.x + sh.Cy * normal.y + sh.Cz * normal.z) * c_Band1;
			return glm::max(value, glm::vec3(0.0f));
		}

		float CubeTexelSolidAngle(float x, float y, uint32_t size)
		{
			// The area of the texel on the unit cube's face, seen from its middle (Driscoll's formula,
			// evaluated at the texel's middle: close enough at the sizes probes use).
			const float texel = 2.0f / static_cast<float>(size);
			const float distanceSquared = 1.0f + x * x + y * y;
			return texel * texel / (distanceSquared * std::sqrt(distanceSquared));
		}

		void AccumulateCubeFace(ProbeSH& sh, std::span<const glm::vec4> pixels, uint32_t size, const glm::mat3& cameraToWorld)
		{
			if (size == 0 || pixels.size() < static_cast<size_t>(size) * size)
				return;
			const float texel = 2.0f / static_cast<float>(size);
			for (uint32_t y = 0; y < size; y++)
			{
				const float v = 1.0f - (static_cast<float>(y) + 0.5f) * texel;
				for (uint32_t x = 0; x < size; x++)
				{
					const float u = (static_cast<float>(x) + 0.5f) * texel - 1.0f;
					const glm::vec3 direction = glm::normalize(cameraToWorld * glm::vec3(u, v, -1.0f));
					const glm::vec4& pixel = pixels[static_cast<size_t>(y) * size + x];
					Accumulate(sh, direction, glm::max(glm::vec3(pixel), glm::vec3(0.0f)), CubeTexelSolidAngle(u, v, size));
				}
			}
		}

	}

	namespace Cube {

		glm::vec3 TexelDirection(uint32_t face, uint32_t x, uint32_t y, uint32_t size)
		{
			// The cube map's own coordinates on the face, -1 to 1: s to the right, t downwards.
			const float s = (static_cast<float>(x) + 0.5f) * 2.0f / static_cast<float>(size) - 1.0f;
			const float t = (static_cast<float>(y) + 0.5f) * 2.0f / static_cast<float>(size) - 1.0f;
			switch (face)
			{
				case 0:		return { 1.0f, -t, -s };
				case 1:		return { -1.0f, -t, s };
				case 2:		return { s, 1.0f, t };
				case 3:		return { s, -1.0f, -t };
				case 4:		return { s, -t, 1.0f };
				default:	return { -s, -t, -1.0f };
			}
		}

	}

	glm::vec3 LightProbeGrid::GetProbePosition(uint32_t x, uint32_t y, uint32_t z) const
	{
		const glm::vec3 last = glm::vec3(Counts) - 1.0f;
		const glm::vec3 local = glm::vec3(x, y, z) / glm::max(last, glm::vec3(1.0f)) - 0.5f;
		return glm::vec3(BoxToWorld * glm::vec4(local, 1.0f));
	}

	glm::vec3 LightProbeGrid::GetSpacing() const
	{
		const glm::vec3 extent(glm::length(glm::vec3(BoxToWorld[0])), glm::length(glm::vec3(BoxToWorld[1])), glm::length(glm::vec3(BoxToWorld[2])));
		return extent / glm::max(glm::vec3(Counts) - 1.0f, glm::vec3(1.0f));
	}

	glm::uvec3 LightProbeGrid::CountsFor(const glm::vec3& size, float spacing)
	{
		const float step = std::isfinite(spacing) ? std::max(spacing, 0.05f) : 1.0f;
		glm::uvec3 counts;
		for (int axis = 0; axis < 3; axis++)
		{
			const float extent = std::isfinite(size[axis]) ? std::abs(size[axis]) : 0.0f;
			const float count = std::round(extent / step) + 1.0f;
			counts[axis] = static_cast<uint32_t>(std::clamp(count, 2.0f, static_cast<float>(c_MaxProbesPerAxis)));
		}
		return counts;
	}

	const LightProbeGrid* LightProbeData::Find(UUID volume) const
	{
		auto it = std::find_if(Grids.begin(), Grids.end(), [volume](const LightProbeGrid& grid) { return grid.Volume == volume; });
		return it != Grids.end() ? &*it : nullptr;
	}

	const ReflectionProbeCapture* LightProbeData::FindReflectionProbe(UUID probe) const
	{
		auto it = std::find_if(ReflectionProbes.begin(), ReflectionProbes.end(), [probe](const ReflectionProbeCapture& capture) { return capture.Probe == probe; });
		return it != ReflectionProbes.end() ? &*it : nullptr;
	}

	std::vector<uint8_t> LightProbeData::Save() const
	{
		std::vector<uint8_t> bytes;
		auto append = [&bytes](const void* data, size_t size)
		{
			const auto* begin = static_cast<const uint8_t*>(data);
			bytes.insert(bytes.end(), begin, begin + size);
		};

		FileHeader header {};
		std::memcpy(header.Magic, c_Magic, sizeof(c_Magic));
		header.Version = c_FileVersion;
		header.GridCount = static_cast<uint32_t>(Grids.size());
		header.ReflectionProbeCount = static_cast<uint32_t>(ReflectionProbes.size());
		append(&header, sizeof(header));

		for (const LightProbeGrid& grid : Grids)
		{
			FileGrid fileGrid {};
			fileGrid.Volume = static_cast<uint64_t>(grid.Volume);
			std::memcpy(fileGrid.BoxToWorld, &grid.BoxToWorld[0][0], sizeof(fileGrid.BoxToWorld));
			fileGrid.Counts[0] = grid.Counts.x;
			fileGrid.Counts[1] = grid.Counts.y;
			fileGrid.Counts[2] = grid.Counts.z;
			append(&fileGrid, sizeof(fileGrid));

			const size_t count = grid.GetProbeCount();
			for (size_t i = 0; i < count; i++)
			{
				const ProbeSH probe = i < grid.Probes.size() ? grid.Probes[i] : ProbeSH {};
				const float values[12] = { probe.C0.r, probe.C0.g, probe.C0.b, probe.Cx.r, probe.Cx.g, probe.Cx.b,
					probe.Cy.r, probe.Cy.g, probe.Cy.b, probe.Cz.r, probe.Cz.g, probe.Cz.b };
				append(values, sizeof(values));
			}
			for (size_t i = 0; i < count; i++)
				bytes.push_back(i < grid.Valid.size() && grid.Valid[i] ? 1 : 0);
			bytes.resize(bytes.size() + (Align4(count) - count), 0);
		}

		for (const ReflectionProbeCapture& capture : ReflectionProbes)
		{
			FileReflectionProbe fileProbe {};
			fileProbe.Probe = static_cast<uint64_t>(capture.Probe);
			std::memcpy(fileProbe.BoxToWorld, &capture.BoxToWorld[0][0], sizeof(fileProbe.BoxToWorld));
			fileProbe.Position[0] = capture.Position.x;
			fileProbe.Position[1] = capture.Position.y;
			fileProbe.Position[2] = capture.Position.z;
			fileProbe.Size = capture.Size;
			append(&fileProbe, sizeof(fileProbe));
			// A capture missing values (made by hand) is written black, so the file stays whole.
			std::vector<uint16_t> faces = capture.Faces;
			faces.resize(capture.GetValueCount(), 0);
			append(faces.data(), faces.size() * sizeof(uint16_t));
		}
		return bytes;
	}

	Scope<LightProbeData> LightProbeData::Load(std::span<const uint8_t> bytes, std::string& reason)
	{
		size_t offset = 0;
		auto read = [&bytes, &offset](void* destination, size_t size)
		{
			if (bytes.size() - offset < size)
				return false;
			std::memcpy(destination, bytes.data() + offset, size);
			offset += size;
			return true;
		};

		FileHeader header {};
		if (!read(&header, sizeof(header)) || std::memcmp(header.Magic, c_Magic, sizeof(c_Magic)) != 0)
		{
			reason = "it isn't a baked GI file";
			return nullptr;
		}
		if (header.Version > c_FileVersion)
		{
			reason = "it was baked by a newer version of Bellows";
			return nullptr;
		}
		if (header.Version < 2)
			header.ReflectionProbeCount = 0;
		if (header.Version == 0 || header.GridCount > c_MaxGrids || header.ReflectionProbeCount > c_MaxReflectionProbes)
		{
			reason = "it is damaged";
			return nullptr;
		}

		Scope<LightProbeData> data = CreateScope<LightProbeData>();
		data->Grids.reserve(header.GridCount);
		for (uint32_t g = 0; g < header.GridCount; g++)
		{
			FileGrid fileGrid {};
			if (!read(&fileGrid, sizeof(fileGrid)))
			{
				reason = "it ends too soon";
				return nullptr;
			}
			LightProbeGrid grid;
			grid.Volume = UUID(fileGrid.Volume);
			std::memcpy(&grid.BoxToWorld[0][0], fileGrid.BoxToWorld, sizeof(fileGrid.BoxToWorld));
			for (int column = 0; column < 4; column++)
			{
				if (!Reasonable(glm::vec3(grid.BoxToWorld[column])) || !std::isfinite(grid.BoxToWorld[column].w))
				{
					reason = "a volume's box is damaged";
					return nullptr;
				}
			}
			grid.Counts = glm::uvec3(fileGrid.Counts[0], fileGrid.Counts[1], fileGrid.Counts[2]);
			for (int axis = 0; axis < 3; axis++)
			{
				if (grid.Counts[axis] < 2 || grid.Counts[axis] > LightProbeGrid::c_MaxProbesPerAxis)
				{
					reason = "a volume's probe count is damaged";
					return nullptr;
				}
			}
			if (data->Find(grid.Volume))
			{
				reason = "a volume is in it twice";
				return nullptr;
			}

			const size_t count = grid.GetProbeCount();
			grid.Probes.resize(count);
			for (size_t i = 0; i < count; i++)
			{
				float values[12];
				if (!read(values, sizeof(values)))
				{
					reason = "it ends too soon";
					return nullptr;
				}
				ProbeSH& probe = grid.Probes[i];
				probe.C0 = glm::vec3(values[0], values[1], values[2]);
				probe.Cx = glm::vec3(values[3], values[4], values[5]);
				probe.Cy = glm::vec3(values[6], values[7], values[8]);
				probe.Cz = glm::vec3(values[9], values[10], values[11]);
				if (!Reasonable(probe.C0) || !Reasonable(probe.Cx) || !Reasonable(probe.Cy) || !Reasonable(probe.Cz))
				{
					reason = "a probe's light is damaged";
					return nullptr;
				}
			}
			grid.Valid.resize(count);
			if (!read(grid.Valid.data(), count))
			{
				reason = "it ends too soon";
				return nullptr;
			}
			for (uint8_t& valid : grid.Valid)
				valid = valid != 0 ? 1 : 0;
			uint8_t padding[3];
			if (!read(padding, Align4(count) - count))
			{
				reason = "it ends too soon";
				return nullptr;
			}
			data->Grids.push_back(std::move(grid));
		}

		data->ReflectionProbes.reserve(header.ReflectionProbeCount);
		for (uint32_t p = 0; p < header.ReflectionProbeCount; p++)
		{
			FileReflectionProbe fileProbe {};
			if (!read(&fileProbe, sizeof(fileProbe)))
			{
				reason = "it ends too soon";
				return nullptr;
			}
			ReflectionProbeCapture capture;
			capture.Probe = UUID(fileProbe.Probe);
			std::memcpy(&capture.BoxToWorld[0][0], fileProbe.BoxToWorld, sizeof(fileProbe.BoxToWorld));
			for (int column = 0; column < 4; column++)
			{
				if (!Reasonable(glm::vec3(capture.BoxToWorld[column])) || !std::isfinite(capture.BoxToWorld[column].w))
				{
					reason = "a reflection probe's box is damaged";
					return nullptr;
				}
			}
			capture.Position = glm::vec3(fileProbe.Position[0], fileProbe.Position[1], fileProbe.Position[2]);
			if (!Reasonable(capture.Position))
			{
				reason = "a reflection probe's place is damaged";
				return nullptr;
			}
			capture.Size = fileProbe.Size;
			if (capture.Size < ReflectionProbeCapture::c_MinSize || capture.Size > ReflectionProbeCapture::c_MaxSize || (capture.Size & (capture.Size - 1)) != 0)
			{
				reason = "a reflection probe's size is damaged";
				return nullptr;
			}
			if (data->FindReflectionProbe(capture.Probe))
			{
				reason = "a reflection probe is in it twice";
				return nullptr;
			}
			// Checked before making room, so a damaged size can't ask for memory the file doesn't hold.
			if (bytes.size() - offset < capture.GetValueCount() * sizeof(uint16_t))
			{
				reason = "it ends too soon";
				return nullptr;
			}
			capture.Faces.resize(capture.GetValueCount());
			if (!read(capture.Faces.data(), capture.Faces.size() * sizeof(uint16_t)))
			{
				reason = "it ends too soon";
				return nullptr;
			}
			if (!std::all_of(capture.Faces.begin(), capture.Faces.end(), FiniteHalf))
			{
				reason = "a reflection probe's light is damaged";
				return nullptr;
			}
			data->ReflectionProbes.push_back(std::move(capture));
		}
		if (offset != bytes.size())
		{
			reason = "it has extra bytes at the end";
			return nullptr;
		}
		return data;
	}

}
