#include "AssetThumbnails.h"

#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Project/Project.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>


namespace Bellows {

	namespace {

		// Previews are drawn at twice their size and shrunk, which smooths their edges.
		constexpr uint32_t c_Supersample = 2;
		// Bump to throw away every cached preview (a change to how they're drawn).
		constexpr const char* c_CacheVersion = "1";

		uint64_t Fnv1a(const std::string& text)
		{
			uint64_t hash = 14695981039346656037ull;
			for (unsigned char c : text)
			{
				hash ^= c;
				hash *= 1099511628211ull;
			}
			return hash;
		}

	}

	AssetThumbnails::AssetThumbnails() = default;
	AssetThumbnails::~AssetThumbnails() = default;

	bool AssetThumbnails::HasPreview(AssetType type)
	{
		return type == AssetType::Mesh || type == AssetType::Material;
	}

	std::filesystem::path AssetThumbnails::CachePath(const std::string& assetPath, std::filesystem::file_time_type writeTime) const
	{
		const Ref<Project> project = Project::GetActive();
		if (!project)
			return {};
		const std::string key = fmt::format("{}|{}|{}", assetPath, writeTime.time_since_epoch().count(), c_CacheVersion);
		return project->GetEditorDataDirectory() / "Thumbnails" / fmt::format("{:016x}.png", Fnv1a(key));
	}

	Ref<Texture2D> AssetThumbnails::Get(const std::string& assetPath)
	{
		std::error_code error;
		const auto writeTime = std::filesystem::last_write_time(AssetManager::GetAbsolutePath(assetPath), error);
		if (error)
			return nullptr;

		Entry& entry = m_Entries[assetPath];
		if (entry.WriteTime == writeTime && (entry.Texture || entry.Waiting || entry.Failed))
			return entry.Texture;

		// New, or the file changed: use the preview on disk when it's for this version of the file.
		entry = Entry();
		entry.WriteTime = writeTime;
		const std::filesystem::path cached = CachePath(assetPath, writeTime);
		if (!cached.empty() && std::filesystem::exists(cached, error))
		{
			const Buffer data = FileSystem::ReadBinaryFile(cached);
			if (data)
			{
				const auto decoded = Texture2D::Decode(data.Data(), data.Size(), cached.string());
				if (decoded && decoded->Width == Size && decoded->Height == Size && decoded->GetPixels8())
				{
					entry.Texture = Texture2D::CreateFromRGBA8(decoded->Width, decoded->Height, decoded->GetPixels8(), TextureColorSpace::Linear,
						"Thumbnail " + assetPath);
					if (entry.Texture)
						return entry.Texture;
				}
			}
		}
		entry.Waiting = true;
		m_Waiting.push_back(assetPath);
		return nullptr;
	}

	void AssetThumbnails::Update()
	{
		while (!m_Waiting.empty())
		{
			const std::string assetPath = m_Waiting.front();
			m_Waiting.pop_front();
			auto it = m_Entries.find(assetPath);
			if (it == m_Entries.end() || !it->second.Waiting)
				continue;
			Entry& entry = it->second;
			entry.Waiting = false;

			if (!m_Renderer)
			{
				m_Renderer = CreateScope<SceneRenderer>();
				// A thumbnail shows the asset itself, not the look a camera in it gives the game.
				m_Renderer->GetSettings().ShowScreenEffects = false;
			}
			const Image image = Render(*m_Renderer, assetPath);
			if (!image.IsValid())
			{
				entry.Failed = true;
				return;
			}
			entry.Texture = Texture2D::CreateFromRGBA8(image.Width, image.Height, image.Pixels.data(), TextureColorSpace::Linear, "Thumbnail " + assetPath);
			entry.Failed = !entry.Texture;
			const std::filesystem::path cached = CachePath(assetPath, entry.WriteTime);
			std::error_code error;
			if (!cached.empty())
			{
				std::filesystem::create_directories(cached.parent_path(), error);
				if (error || !image.SavePNG(cached))
					BW_WARN("Could not keep the preview of '{}' in {}", assetPath, cached.parent_path().string());
			}
			return;		// One a frame
		}
	}

	Image AssetThumbnails::Render(SceneRenderer& renderer, const std::string& assetPath)
	{
		const AssetType type = AssetManager::GetAssetType(assetPath);
		if (!HasPreview(type))
			return {};

		Scene scene("Thumbnail");
		SceneRendererSettings& settings = scene.GetSettings().Rendering;
		settings.BloomEnabled = false;
		settings.FXAAEnabled = false;
		settings.ShowGrid = false;
		settings.Vignette = 0.0f;
		settings.ShowSelectionOutline = false;

		scene.CreateEntity("Sky").AddComponent<SkyLightComponent>();
		Entity sun = scene.CreateEntity("Sun");
		sun.AddComponent<DirectionalLightComponent>();
		sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-45.0f, 35.0f, 0.0f)));

		Entity subject = scene.CreateEntity("Subject");
		MeshRendererComponent& meshRenderer = subject.AddComponent<MeshRendererComponent>();
		AABB bounds;
		if (type == AssetType::Mesh)
		{
			const Ref<Mesh> mesh = AssetManager::GetMesh(assetPath);
			if (!mesh)
				return {};
			meshRenderer.MeshPath = assetPath;
			bounds = mesh->GetBoundingBox();
		}
		else
		{
			const Ref<Mesh> sphere = AssetManager::GetMesh("Builtin/Sphere");
			if (!sphere || !AssetManager::GetMaterial(assetPath))
				return {};
			meshRenderer.MeshPath = "Builtin/Sphere";
			meshRenderer.MaterialPath = assetPath;
			bounds = sphere->GetBoundingBox();
		}
		if (!bounds.IsValid())
			return {};

		// Framed whole, from the front and a little above and to the right.
		constexpr float c_FieldOfView = 30.0f;
		const glm::vec3 center = bounds.GetCenter();
		const float radius = std::max(glm::length(bounds.GetExtents()), 1e-3f);
		const float distance = radius / std::sin(glm::radians(c_FieldOfView * 0.5f)) * 1.04f;
		RenderCamera camera;
		camera.Position = center + glm::normalize(glm::vec3(0.75f, 0.55f, 1.0f)) * distance;
		camera.View = glm::lookAt(camera.Position, center, glm::vec3(0.0f, 1.0f, 0.0f));
		camera.NearClip = distance * 0.01f;
		camera.FarClip = distance * 4.0f;
		camera.Projection = Math::PerspectiveProjection(glm::radians(c_FieldOfView), 1.0f, camera.NearClip, camera.FarClip);

		const uint32_t renderSize = Size * c_Supersample;
		renderer.SetViewportSize(renderSize, renderSize);
		// The first frame loads what the scene uses.
		for (int frame = 0; frame < 2; frame++)
			scene.OnRender(renderer, camera);
		const Image color = Renderer::ReadbackTexture(renderer.GetFinalImage());
		const Image mask = Renderer::ReadbackTexture(renderer.GetEntityIDImage());
		if (!color.IsValid() || color.Width != renderSize || color.Height != renderSize)
			return {};
		const bool masked = mask.IsValid() && mask.Width == renderSize && mask.Height == renderSize;

		// Shrinks it, keeping only the subject's pixels: the sky becomes transparent, with soft edges.
		Image result;
		result.Width = Size;
		result.Height = Size;
		result.Pixels.assign(static_cast<size_t>(Size) * Size * 4, 0);
		for (uint32_t y = 0; y < Size; y++)
		{
			for (uint32_t x = 0; x < Size; x++)
			{
				glm::uvec3 sum(0);
				uint32_t covered = 0;
				for (uint32_t dy = 0; dy < c_Supersample; dy++)
				{
					for (uint32_t dx = 0; dx < c_Supersample; dx++)
					{
						const uint32_t sx = x * c_Supersample + dx, sy = y * c_Supersample + dy;
						if (masked && mask.GetPixel(sx, sy).r == 0)
							continue;
						const glm::u8vec4 pixel = color.GetPixel(sx, sy);
						sum += glm::uvec3(pixel.r, pixel.g, pixel.b);
						covered++;
					}
				}
				if (covered == 0)
					continue;
				uint8_t* out = result.Pixels.data() + (static_cast<size_t>(y) * Size + x) * 4;
				out[0] = static_cast<uint8_t>(sum.r / covered);
				out[1] = static_cast<uint8_t>(sum.g / covered);
				out[2] = static_cast<uint8_t>(sum.b / covered);
				out[3] = static_cast<uint8_t>(covered * 255 / (c_Supersample * c_Supersample));
			}
		}
		return result;
	}

}
