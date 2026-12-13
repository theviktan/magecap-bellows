#include "bwpch.h"
#include "Bellows/Renderer/AreaLights.h"

#include <glm/gtc/constants.hpp>

namespace Bellows {

	const char* AreaLightShapeName(AreaLightShape shape)
	{
		switch (shape)
		{
			case AreaLightShape::Rectangle: return "Rectangle";
			case AreaLightShape::Disk: return "Disk";
			case AreaLightShape::Sphere: return "Sphere";
			case AreaLightShape::Tube: return "Tube";
		}
		return "Rectangle";
	}

	std::optional<AreaLightShape> AreaLightShapeFromName(std::string_view name)
	{
		for (AreaLightShape shape : { AreaLightShape::Rectangle, AreaLightShape::Disk, AreaLightShape::Sphere, AreaLightShape::Tube })
			if (name == AreaLightShapeName(shape))
				return shape;
		return std::nullopt;
	}

}

namespace Bellows::AreaLighting {

	namespace {

#include "Bellows/Renderer/LTCTables.inl"

		static_assert(std::size(c_LTCMatrix) == c_TableSize * c_TableSize * 4);
		static_assert(std::size(c_LTCAmplitude) == c_TableSize * c_TableSize * 4);

		// Where a value from 0 to 1 lands among the texels: their centers are at (i + 0.5) / 64.
		float TableCoordinate(float value)
		{
			return (glm::clamp(value, 0.0f, 1.0f) * static_cast<float>(c_TableSize - 1) + 0.5f) / static_cast<float>(c_TableSize);
		}

		// Two unit directions across 'normal'; the first toward 'toward' when it isn't along the normal.
		void Frame(const glm::vec3& normal, const glm::vec3& toward, glm::vec3& tangent, glm::vec3& bitangent)
		{
			tangent = toward - normal * glm::dot(normal, toward);
			if (glm::dot(tangent, tangent) < 1e-10f)
			{
				const glm::vec3 other = std::abs(normal.z) < 0.9f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
				tangent = other - normal * glm::dot(normal, other);
			}
			tangent = glm::normalize(tangent);
			bitangent = glm::cross(normal, tangent);
		}

	}

	std::span<const float> GetMatrixTable() { return c_LTCMatrix; }
	std::span<const float> GetAmplitudeTable() { return c_LTCAmplitude; }

	glm::vec4 SampleTable(std::span<const float> table, glm::vec2 uv)
	{
		const float size = static_cast<float>(c_TableSize);
		const glm::vec2 texel = glm::clamp(uv, glm::vec2(0.0f), glm::vec2(1.0f)) * size - 0.5f;
		const glm::vec2 base = glm::floor(texel);
		const glm::vec2 fraction = texel - base;
		auto fetch = [&table](int x, int y)
		{
			const int last = static_cast<int>(c_TableSize) - 1;
			const size_t index = (static_cast<size_t>(std::clamp(y, 0, last)) * c_TableSize + static_cast<size_t>(std::clamp(x, 0, last))) * 4;
			return glm::vec4(table[index], table[index + 1], table[index + 2], table[index + 3]);
		};
		const int x = static_cast<int>(base.x), y = static_cast<int>(base.y);
		const glm::vec4 top = glm::mix(fetch(x, y), fetch(x + 1, y), fraction.x);
		const glm::vec4 bottom = glm::mix(fetch(x, y + 1), fetch(x + 1, y + 1), fraction.x);
		return glm::mix(top, bottom, fraction.y);
	}

	glm::vec2 LobeUV(float roughness, float NdotV)
	{
		const float view = std::sqrt(1.0f - glm::clamp(NdotV, 0.0f, 1.0f));
		return { TableCoordinate(view), TableCoordinate(std::max(roughness, c_MinRoughness)) };
	}

	float PolygonFormFactor(std::span<const glm::vec3> points)
	{
		if (points.size() < 3)
			return 0.0f;
		// The polygon's vector form factor: each edge adds its angle times the unit normal of the plane
		// through it and the shaded point, over 2 pi.
		glm::vec3 vector(0.0f), toward(0.0f);
		for (size_t i = 0; i < points.size(); i++)
		{
			const glm::vec3 a = glm::normalize(points[i]);
			const glm::vec3 b = glm::normalize(points[(i + 1) % points.size()]);
			const float cosine = glm::clamp(glm::dot(a, b), -1.0f, 1.0f);
			const float sine = std::sqrt(std::max(1.0f - cosine * cosine, 1e-12f));
			vector += glm::cross(a, b) * (std::acos(cosine) / sine);
			toward += a;
		}
		vector /= glm::two_pi<float>();
		// Either way round, it points toward the polygon.
		if (glm::dot(vector, toward) < 0.0f)
			vector = -vector;
		const float length = glm::length(vector);
		if (length <= 1e-8f)
			return 0.0f;
		// The cap with the same vector form factor, cut at the horizon.
		const glm::vec2 capUV(TableCoordinate(vector.z / length * 0.5f + 0.5f), TableCoordinate(length));
		return length * SampleTable(c_LTCAmplitude, capUV).z;
	}

	uint32_t LightPolygon(const AreaLightGeometry& light, const glm::vec3& point, std::array<glm::vec3, c_MaxPolygonPoints>& corners)
	{
		const glm::vec3 front = glm::cross(light.Up, light.Right);
		const glm::vec3 offset = point - light.Center;
		switch (light.Shape)
		{
			case AreaLightShape::Rectangle:
			case AreaLightShape::Disk:
			{
				if (!light.TwoSided && glm::dot(offset, front) <= 0.0f)
					return 0;
				if (light.Shape == AreaLightShape::Rectangle)
				{
					const glm::vec3 x = light.Right * (0.5f * light.Width), y = light.Up * (0.5f * light.Height);
					corners[0] = light.Center - x - y;
					corners[1] = light.Center + x - y;
					corners[2] = light.Center + x + y;
					corners[3] = light.Center - x + y;
					return 4;
				}
				for (uint32_t i = 0; i < c_DiskPoints; i++)
				{
					const float angle = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(c_DiskPoints);
					corners[i] = light.Center + (light.Right * std::cos(angle) + light.Up * std::sin(angle)) * light.Radius;
				}
				return c_DiskPoints;
			}
			case AreaLightShape::Sphere:
			{
				// The disk through the center, facing the point, that covers the same cone as the sphere.
				const float distance = glm::length(offset);
				const glm::vec3 toward = distance > 1e-6f ? offset / distance : light.Up;
				const float clamped = std::max(distance, light.Radius * 1.02f);
				const float radius = light.Radius * clamped / std::sqrt(clamped * clamped - light.Radius * light.Radius);
				glm::vec3 x, y;
				Frame(toward, light.Right, x, y);
				for (uint32_t i = 0; i < c_DiskPoints; i++)
				{
					const float angle = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(c_DiskPoints);
					corners[i] = light.Center + (x * std::cos(angle) + y * std::sin(angle)) * radius;
				}
				return c_DiskPoints;
			}
			case AreaLightShape::Tube:
			{
				// The capsule's outline from the point: a stadium in the plane through its axis, facing it.
				const glm::vec3 axis = light.Right;
				const glm::vec3 across = offset - axis * glm::dot(offset, axis);
				glm::vec3 toward, side;
				if (glm::dot(across, across) > 1e-12f)
				{
					toward = glm::normalize(across);
					side = glm::cross(toward, axis);
				}
				else
					Frame(axis, light.Up, toward, side);
				const glm::vec3 end = axis * (0.5f * light.Length);
				constexpr uint32_t c_CapPoints = c_MaxPolygonPoints / 2 - 2;	// 6 a cap
				uint32_t count = 0;
				for (int cap = 0; cap < 2; cap++)
				{
					const glm::vec3 center = cap == 0 ? light.Center + end : light.Center - end;
					for (uint32_t i = 0; i < c_CapPoints; i++)
					{
						// -90 to 90 degrees round the far end, then 90 to 270 round the near one.
						const float angle = glm::pi<float>() * (static_cast<float>(i) / static_cast<float>(c_CapPoints - 1) - 0.5f + static_cast<float>(cap));
						corners[count++] = center + (axis * std::cos(angle) + side * std::sin(angle)) * light.Radius;
					}
				}
				return count;
			}
		}
		return 0;
	}

	float EmittingArea(const AreaLightGeometry& light)
	{
		switch (light.Shape)
		{
			case AreaLightShape::Rectangle: return light.Width * light.Height;
			case AreaLightShape::Disk:
			case AreaLightShape::Sphere: return glm::pi<float>() * light.Radius * light.Radius;
			case AreaLightShape::Tube: return 2.0f * light.Radius * light.Length + glm::pi<float>() * light.Radius * light.Radius;
		}
		return 1.0f;
	}

	Result Evaluate(const AreaLightGeometry& light, const glm::vec3& point, const glm::vec3& N, const glm::vec3& V, float roughness)
	{
		Result result;
		std::array<glm::vec3, c_MaxPolygonPoints> corners;
		const uint32_t count = LightPolygon(light, point, corners);
		if (count == 0)
			return result;

		glm::vec3 tangent, bitangent;
		Frame(N, V, tangent, bitangent);
		std::array<glm::vec3, c_MaxPolygonPoints> local, transformed;
		const glm::vec2 uv = LobeUV(roughness, glm::dot(N, V));
		const glm::vec4 m = SampleTable(c_LTCMatrix, uv);
		for (uint32_t i = 0; i < count; i++)
		{
			const glm::vec3 offset = corners[i] - point;
			local[i] = { glm::dot(tangent, offset), glm::dot(bitangent, offset), glm::dot(N, offset) };
			transformed[i] = { m.x * local[i].x + m.y * local[i].z, local[i].y, m.z * local[i].x + m.w * local[i].z };
		}
		result.Diffuse = PolygonFormFactor(std::span(local.data(), count));
		result.Specular = PolygonFormFactor(std::span(transformed.data(), count));
		result.LobeTotals = glm::vec2(SampleTable(c_LTCAmplitude, uv));
		return result;
	}

}
