#pragma once

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Texture.h"

#include <deque>
#include <filesystem>
#include <string>
#include <unordered_map>

namespace Bellows {

	class SceneRenderer;

	// Rendered previews of models and materials for the Content panel (design F, redesign step 6). A
	// model is framed whole; a material is shown on a sphere. Each is drawn once, cut out of its
	// background (transparent around it) and kept in the project's .bellows/Thumbnails folder, so it's
	// made again only when its file changes.
	class AssetThumbnails
	{
	public:
		static constexpr uint32_t Size = 128;		// Pixels on a side

		AssetThumbnails();
		~AssetThumbnails();

		// Model and material assets have previews.
		static bool HasPreview(AssetType type);

		// The preview of an asset, or null while it's waiting to be drawn or when it can't be.
		Ref<Texture2D> Get(const std::string& assetPath);
		// Draws the next waiting preview, if any (one a frame, so browsing stays smooth).
		void Update();

		// Renders an asset's preview, cut out of its background. Invalid when the asset can't be shown.
		static Image Render(SceneRenderer& renderer, const std::string& assetPath);
	private:
		struct Entry
		{
			Ref<Texture2D> Texture;
			std::filesystem::file_time_type WriteTime;
			bool Waiting = false;
			bool Failed = false;
		};

		std::filesystem::path CachePath(const std::string& assetPath, std::filesystem::file_time_type writeTime) const;

		std::unordered_map<std::string, Entry> m_Entries;
		std::deque<std::string> m_Waiting;
		Scope<SceneRenderer> m_Renderer;
	};

}
