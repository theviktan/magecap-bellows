#include "bwpch.h"
#include "Bellows/Asset/RuntimeTextures.h"

#include "Bellows/Renderer/Blitter.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Renderer.h"

#include <algorithm>
#include <map>

namespace Bellows {

	namespace {

		constexpr std::string_view c_Extension = ".png";
		constexpr size_t c_MaxNameLength = 64;

		// Draws cameras' views into textures, and their mips; made when first needed, let go with the textures.
		Scope<Blitter>& GetBlitter()
		{
			static Scope<Blitter> s_Blitter;
			return s_Blitter;
		}

		std::map<std::string, Ref<RuntimeTexture>, std::less<>>& GetRegistry()
		{
			static std::map<std::string, Ref<RuntimeTexture>, std::less<>> s_Textures;
			return s_Textures;
		}

		// A name from a name or a path: "Minimap" from "Runtime/Textures/Minimap.png".
		std::string_view NameOf(std::string_view nameOrPath)
		{
			if (RuntimeTextures::IsPath(nameOrPath))
			{
				nameOrPath.remove_prefix(RuntimeTextures::PathPrefix.size());
				nameOrPath.remove_suffix(c_Extension.size());
			}
			return nameOrPath;
		}

	}

	RuntimeTexture::RuntimeTexture(std::string name, uint32_t width, uint32_t height, const glm::u8vec4& fill)
		: m_Name(std::move(name)), m_Width(width), m_Height(height)
	{
		m_Path = RuntimeTextures::PathFor(m_Name);
		m_Pixels.resize(static_cast<size_t>(width) * height * 4);
		Fill(fill);
		m_UploadedVersion = m_Version;
	}

	void RuntimeTexture::SetPixel(uint32_t x, uint32_t y, const glm::u8vec4& color)
	{
		if (x >= m_Width || y >= m_Height)
			return;
		SyncFromGpu();
		uint8_t* pixel = &m_Pixels[(static_cast<size_t>(y) * m_Width + x) * 4];
		if (pixel[0] == color.r && pixel[1] == color.g && pixel[2] == color.b && pixel[3] == color.a)
			return;
		pixel[0] = color.r;
		pixel[1] = color.g;
		pixel[2] = color.b;
		pixel[3] = color.a;
		++m_Version;
	}

	glm::u8vec4 RuntimeTexture::GetPixel(uint32_t x, uint32_t y) const
	{
		if (x >= m_Width || y >= m_Height)
			return glm::u8vec4(0);
		SyncFromGpu();
		const uint8_t* pixel = &m_Pixels[(static_cast<size_t>(y) * m_Width + x) * 4];
		return { pixel[0], pixel[1], pixel[2], pixel[3] };
	}

	void RuntimeTexture::Fill(const glm::u8vec4& color)
	{
		FillRect(0, 0, m_Width, m_Height, color);
	}

	void RuntimeTexture::FillRect(int64_t x, int64_t y, int64_t width, int64_t height, const glm::u8vec4& color)
	{
		const int64_t left = std::max<int64_t>(x, 0);
		const int64_t top = std::max<int64_t>(y, 0);
		const int64_t right = std::min<int64_t>(x + std::max<int64_t>(width, 0), m_Width);
		const int64_t bottom = std::min<int64_t>(y + std::max<int64_t>(height, 0), m_Height);
		if (left >= right || top >= bottom)
			return;
		// A rectangle covering everything replaces what a camera drew; a smaller one keeps the rest of it.
		if (left == 0 && top == 0 && right == m_Width && bottom == m_Height)
			m_GpuAhead = false;
		else
			SyncFromGpu();
		for (int64_t row = top; row < bottom; row++)
		{
			uint8_t* pixel = &m_Pixels[(static_cast<size_t>(row) * m_Width + static_cast<size_t>(left)) * 4];
			for (int64_t column = left; column < right; column++, pixel += 4)
			{
				pixel[0] = color.r;
				pixel[1] = color.g;
				pixel[2] = color.b;
				pixel[3] = color.a;
			}
		}
		++m_Version;
	}

	bool RuntimeTexture::SetPixels(const std::vector<uint8_t>& pixels)
	{
		if (pixels.size() != m_Pixels.size())
			return false;
		m_GpuAhead = false;
		m_Pixels = pixels;
		++m_Version;
		return true;
	}

	Image RuntimeTexture::ToImage() const
	{
		SyncFromGpu();
		Image image;
		image.Width = m_Width;
		image.Height = m_Height;
		image.Pixels = m_Pixels;
		return image;
	}

	Ref<Texture2D> RuntimeTexture::GetTexture(TextureColorSpace colorSpace)
	{
		Ref<Texture2D>& texture = m_Textures[static_cast<size_t>(colorSpace)];
		if (!texture)
		{
			// Made from the pixels as they are now, so it needs nothing from the next upload. A camera can
			// draw into it, a mip at a time.
			SyncFromGpu();
			texture = Texture2D::CreateFromRGBA8(m_Width, m_Height, m_Pixels.data(), colorSpace, m_Path, true, true);
			if (texture && m_Textures[1 - static_cast<size_t>(colorSpace)] == nullptr)
				m_UploadedVersion = m_Version;
		}
		return texture;
	}

	void RuntimeTexture::SyncFromGpu() const
	{
		if (!m_GpuAhead)
			return;
		m_GpuAhead = false;
		const Ref<Texture2D>& drawn = m_Textures[static_cast<size_t>(TextureColorSpace::Linear)];
		if (!drawn || !drawn->GetHandle())
			return;
		// The linear texture holds the bytes as drawn (display colors), mip 0 first.
		Image image = Renderer::ReadbackTexture(drawn->GetHandle());
		if (image.IsValid() && image.Width == m_Width && image.Height == m_Height)
			m_Pixels = std::move(image.Pixels);
		m_UploadedVersion = m_Version;
	}

	std::vector<nvrhi::FramebufferHandle>& RuntimeTexture::GetMipFramebuffers(TextureColorSpace colorSpace)
	{
		const size_t index = static_cast<size_t>(colorSpace);
		std::vector<nvrhi::FramebufferHandle>& framebuffers = m_MipFramebuffers[index];
		const Ref<Texture2D>& texture = m_Textures[index];
		if (framebuffers.empty() && texture && texture->GetHandle())
		{
			for (uint32_t mip = 0; mip < texture->GetMipCount(); mip++)
			{
				framebuffers.push_back(Renderer::GetDevice()->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(
					nvrhi::FramebufferAttachment().setTexture(texture->GetHandle()).setSubresources(nvrhi::TextureSubresourceSet(mip, 1, 0, 1)))));
			}
		}
		return framebuffers;
	}

	void RuntimeTexture::DrawFrom(nvrhi::ITexture* image)
	{
		if (!image || !Renderer::IsInitialized())
			return;
		// Pixels drawn since the last frame are kept from now on only as far as the camera leaves them.
		Upload();
		const Ref<Texture2D> linear = GetTexture(TextureColorSpace::Linear);
		if (!linear || !linear->GetHandle())
			return;
		Scope<Blitter>& blitter = GetBlitter();
		// A camera's view and both mip chains are up to 27 blits a frame, for each camera, frames in flight.
		if (!blitter)
			blitter = CreateScope<Blitter>(1024);

		const Ref<Texture2D>& srgb = m_Textures[static_cast<size_t>(TextureColorSpace::SRGB)];
		std::vector<nvrhi::FramebufferHandle>& linearMips = GetMipFramebuffers(TextureColorSpace::Linear);
		std::vector<nvrhi::FramebufferHandle>* srgbMips = srgb && srgb->GetHandle() ? &GetMipFramebuffers(TextureColorSpace::SRGB) : nullptr;
		Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
		{
			// The view, as its bytes are, into the linear texture; each smaller mip averages the one above.
			blitter->Blit(commandList, image, linearMips[0]);
			for (uint32_t mip = 1; mip < linearMips.size(); mip++)
				blitter->BlitMip(commandList, linear->GetHandle(), mip - 1, linearMips[mip]);
			if (srgbMips)
			{
				// The same bytes for color maps, whose mips average in linear light, as a loaded image's do.
				const nvrhi::TextureSlice top = nvrhi::TextureSlice().setMipLevel(0);
				commandList->copyTexture(srgb->GetHandle(), top, linear->GetHandle(), top);
				for (uint32_t mip = 1; mip < srgbMips->size(); mip++)
					blitter->BlitMip(commandList, srgb->GetHandle(), mip - 1, (*srgbMips)[mip]);
			}
		});
		m_GpuAhead = true;
	}

	void RuntimeTexture::Upload()
	{
		if (m_GpuAhead || m_UploadedVersion == m_Version)
			return;
		for (const Ref<Texture2D>& texture : m_Textures)
		{
			if (texture)
				texture->Update(m_Pixels.data());
		}
		m_UploadedVersion = m_Version;
	}

	namespace RuntimeTextures {

		bool IsPath(std::string_view assetPath)
		{
			return assetPath.starts_with(PathPrefix) && assetPath.ends_with(c_Extension)
				&& assetPath.size() > PathPrefix.size() + c_Extension.size();
		}

		std::string PathFor(std::string_view name)
		{
			return std::string(PathPrefix) + std::string(name) + std::string(c_Extension);
		}

		std::string CheckName(std::string_view name)
		{
			if (name.empty())
				return "A texture needs a name";
			if (name.size() > c_MaxNameLength)
				return "A texture's name is 64 characters at most";
			if (name.find_first_of("/\\:*?\"<>|") != std::string_view::npos)
				return "A texture's name can't have / \\ : * ? \" < > or | in it";
			if (name.front() == ' ' || name.back() == ' ' || name.front() == '.' || name.back() == '.')
				return "A texture's name can't start or end with a space or a dot";
			return {};
		}

		Ref<RuntimeTexture> Create(const std::string& name, uint32_t width, uint32_t height, const glm::u8vec4& fill, std::string& outError)
		{
			outError = CheckName(name);
			if (!outError.empty())
				return nullptr;
			if (width < 1 || height < 1 || width > RuntimeTexture::MaxSize || height > RuntimeTexture::MaxSize)
			{
				outError = "A texture is 1 to " + std::to_string(RuntimeTexture::MaxSize) + " pixels wide and high";
				return nullptr;
			}

			auto& registry = GetRegistry();
			if (auto it = registry.find(name); it != registry.end())
			{
				const Ref<RuntimeTexture>& existing = it->second;
				if (existing->GetWidth() != width || existing->GetHeight() != height)
				{
					outError = "There's already a texture named '" + name + "' (" + std::to_string(existing->GetWidth()) + " by "
						+ std::to_string(existing->GetHeight()) + " pixels). Use another name, or remove() that one first";
					return nullptr;
				}
				existing->Fill(fill);
				return existing;
			}

			Ref<RuntimeTexture> texture = CreateRef<RuntimeTexture>(name, width, height, fill);
			registry.emplace(name, texture);
			return texture;
		}

		Ref<RuntimeTexture> Find(std::string_view nameOrPath)
		{
			auto& registry = GetRegistry();
			const auto it = registry.find(NameOf(nameOrPath));
			return it != registry.end() ? it->second : nullptr;
		}

		bool Remove(std::string_view nameOrPath)
		{
			auto& registry = GetRegistry();
			const auto it = registry.find(NameOf(nameOrPath));
			if (it == registry.end())
				return false;
			registry.erase(it);
			return true;
		}

		std::vector<std::string> GetNames()
		{
			std::vector<std::string> names;
			for (const auto& [name, texture] : GetRegistry())
				names.push_back(name);
			return names;
		}

		void UploadChanged()
		{
			if (!Renderer::IsInitialized())
				return;
			for (const auto& [name, texture] : GetRegistry())
				texture->Upload();
		}

		void Clear()
		{
			GetRegistry().clear();
			GetBlitter().reset();
		}

	}

}
