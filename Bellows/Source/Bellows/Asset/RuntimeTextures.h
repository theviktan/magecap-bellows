#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/Texture.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	struct Image;

	// A texture a script makes and draws on. Its pixels are kept on the CPU as 8-bit RGBA, top row first,
	// like an image file's, so reading one back gives exactly what was set. A change reaches the GPU once,
	// before the next frame is drawn (RuntimeTextures::UploadChanged), however many pixels changed.
	// Anything that takes a texture path takes its path ("Runtime/Textures/<name>.png"): materials,
	// sprites, UI images, particles.
	class RuntimeTexture
	{
	public:
		static constexpr uint32_t MaxSize = 4096;

		RuntimeTexture(std::string name, uint32_t width, uint32_t height, const glm::u8vec4& fill);

		const std::string& GetName() const { return m_Name; }
		const std::string& GetPath() const { return m_Path; }
		uint32_t GetWidth() const { return m_Width; }
		uint32_t GetHeight() const { return m_Height; }
		// Grows with every change, so code holding a copy can tell it's out of date.
		uint64_t GetVersion() const { return m_Version; }

		// x from the left, y from the top. Pixels outside the texture are ignored (GetPixel gives clear black).
		// After a camera drew into it (DrawFrom), the first of these reads its pixels back from the GPU.
		void SetPixel(uint32_t x, uint32_t y, const glm::u8vec4& color);
		glm::u8vec4 GetPixel(uint32_t x, uint32_t y) const;
		void Fill(const glm::u8vec4& color);
		// The part of the rectangle inside the texture.
		void FillRect(int64_t x, int64_t y, int64_t width, int64_t height, const glm::u8vec4& color);
		// Every pixel at once, Width * Height * 4 bytes; false (and nothing changed) for another size.
		bool SetPixels(const std::vector<uint8_t>& pixels);
		const std::vector<uint8_t>& GetPixels() const { SyncFromGpu(); return m_Pixels; }
		Image ToImage() const;

		// The GPU texture for a color space, made the first time it's asked for. Color maps read the pixels
		// as sRGB, as an image file's are; data maps (normals, roughness) as they are.
		Ref<Texture2D> GetTexture(TextureColorSpace colorSpace);
		// Sends the pixels to the GPU textures made so far, if they changed since the last time.
		void Upload();
		// Draws a picture the size of the texture into it on the GPU, mips and all: a camera's finished view,
		// whose values are display colors, as an image file's are. Its pixels are read back from the GPU only
		// when a script asks for them (GetPixel, save), so a camera can draw into it every frame.
		void DrawFrom(nvrhi::ITexture* image);
		// True after DrawFrom until the pixels are read back.
		bool IsDrawnOnGpu() const { return m_GpuAhead; }
	private:
		void SyncFromGpu() const;
		std::vector<nvrhi::FramebufferHandle>& GetMipFramebuffers(TextureColorSpace colorSpace);
	private:
		std::string m_Name;
		std::string m_Path;
		uint32_t m_Width = 0;
		uint32_t m_Height = 0;
		mutable std::vector<uint8_t> m_Pixels;
		uint64_t m_Version = 1;
		mutable uint64_t m_UploadedVersion = 1;
		mutable bool m_GpuAhead = false;
		std::array<Ref<Texture2D>, 2> m_Textures;
		std::array<std::vector<nvrhi::FramebufferHandle>, 2> m_MipFramebuffers;
	};

	// The textures scripts made, by name. They last until the project closes (AssetManager::ClearCache),
	// so they carry over from one scene to the next, as script-made materials do.
	namespace RuntimeTextures {

		constexpr std::string_view PathPrefix = "Runtime/Textures/";

		bool IsPath(std::string_view assetPath);
		// "Runtime/Textures/<name>.png".
		std::string PathFor(std::string_view name);
		// Why a name can't be used, or nothing when it can: 1 to 64 characters, none of / \ : * ? " < > |.
		std::string CheckName(std::string_view name);

		// A new texture, or the one with that name already, filled again, when it's the same size (so a
		// game that makes its textures on start can be played again in the editor). Null with 'outError'
		// set for a bad name or size, or a texture of that name at another size.
		Ref<RuntimeTexture> Create(const std::string& name, uint32_t width, uint32_t height, const glm::u8vec4& fill, std::string& outError);
		// By name or by path; null when there's none.
		Ref<RuntimeTexture> Find(std::string_view nameOrPath);
		// Forgets it. Whatever still holds its GPU texture (a material, a sprite) keeps the last pixels.
		bool Remove(std::string_view nameOrPath);
		std::vector<std::string> GetNames();

		// Sends every changed texture's pixels to the GPU. Called before a scene is drawn.
		void UploadChanged();
		void Clear();

	}

}
