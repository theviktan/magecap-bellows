#include "bwpch.h"
#include "Bellows/Scene/SpriteSystem.h"

#include "Bellows/Asset/AssetManager.h"

namespace Bellows {

	const char* SpriteDrawModeToString(SpriteDrawMode mode)
	{
		switch (mode)
		{
			case SpriteDrawMode::Simple:	return "Simple";
			case SpriteDrawMode::Sliced:	return "Sliced";
		}
		return "Simple";
	}

	std::optional<SpriteDrawMode> SpriteDrawModeFromString(std::string_view text)
	{
		if (text == "Simple") return SpriteDrawMode::Simple;
		if (text == "Sliced") return SpriteDrawMode::Sliced;
		return std::nullopt;
	}

	namespace SpriteSystem {

		namespace {

			bool IsFinite(glm::vec2 value) { return std::isfinite(value.x) && std::isfinite(value.y); }

			float PixelsPerUnit(const SpriteRendererComponent& sprite)
			{
				return std::isfinite(sprite.PixelsPerUnit) ? std::max(sprite.PixelsPerUnit, 0.001f) : 100.0f;
			}

			bool HasImage(glm::vec2 imageSize) { return IsFinite(imageSize) && imageSize.x >= 1.0f && imageSize.y >= 1.0f; }

			// Without an image a sprite is a one-unit square of its Color: an image of PixelsPerUnit pixels.
			glm::vec2 NoImageSize(const SpriteRendererComponent& sprite) { return glm::vec2(PixelsPerUnit(sprite)); }

			void AddQuad(std::vector<SpriteVertex>& out, const glm::mat4& world, glm::vec2 min, glm::vec2 max,
				glm::vec2 uvMin, glm::vec2 uvMax, const glm::vec4& color, uint32_t entityID)
			{
				if (max.x - min.x <= 0.0f || max.y - min.y <= 0.0f)
					return;
				// uvMin goes with the quad's bottom-left; an image's V grows downward, so it's the bottom's V.
				// Each corner keeps its point in the sprite's own units too, for a custom shader's vertex().
				const SpriteVertex corners[4] = {
					{ glm::vec3(world * glm::vec4(min.x, min.y, 0.0f, 1.0f)), { uvMin.x, uvMin.y }, color, entityID, { min.x, min.y } },
					{ glm::vec3(world * glm::vec4(max.x, min.y, 0.0f, 1.0f)), { uvMax.x, uvMin.y }, color, entityID, { max.x, min.y } },
					{ glm::vec3(world * glm::vec4(max.x, max.y, 0.0f, 1.0f)), { uvMax.x, uvMax.y }, color, entityID, { max.x, max.y } },
					{ glm::vec3(world * glm::vec4(min.x, max.y, 0.0f, 1.0f)), { uvMin.x, uvMax.y }, color, entityID, { min.x, max.y } },
				};
				for (int index : { 0, 1, 2, 0, 2, 3 })
					out.push_back(corners[index]);
			}

		}

		glm::vec4 GetRegion(const SpriteRendererComponent& sprite, glm::vec2 imageSize)
		{
			if (!HasImage(imageSize))
				return glm::vec4(0.0f, 0.0f, NoImageSize(sprite));
			const glm::vec4 region = sprite.Region;
			const bool finite = std::isfinite(region.x) && std::isfinite(region.y) && std::isfinite(region.z) && std::isfinite(region.w);
			if (!finite || region.z <= 0.0f || region.w <= 0.0f)
				return glm::vec4(0.0f, 0.0f, imageSize);
			const glm::vec2 min = glm::clamp(glm::vec2(region.x, region.y), glm::vec2(0.0f), imageSize);
			const glm::vec2 max = glm::clamp(glm::vec2(region.x + region.z, region.y + region.w), min, imageSize);
			if (max.x - min.x <= 0.0f || max.y - min.y <= 0.0f)
				return glm::vec4(0.0f, 0.0f, imageSize);
			return glm::vec4(min, max - min);
		}

		glm::vec2 GetSize(const SpriteRendererComponent& sprite, glm::vec2 imageSize)
		{
			if (sprite.DrawMode == SpriteDrawMode::Sliced)
				return IsFinite(sprite.Size) ? glm::max(sprite.Size, glm::vec2(0.0f)) : glm::vec2(1.0f);
			const glm::vec4 region = GetRegion(sprite, imageSize);
			return glm::vec2(region.z, region.w) / PixelsPerUnit(sprite);
		}

		void BuildVertices(const SpriteRendererComponent& sprite, glm::vec2 imageSize, const glm::mat4& world, uint32_t entityID,
			std::vector<SpriteVertex>& out)
		{
			if (!HasImage(imageSize))
				imageSize = NoImageSize(sprite);
			const glm::vec4 region = GetRegion(sprite, imageSize);
			const glm::vec2 size = GetSize(sprite, imageSize);
			const glm::vec2 pivot = IsFinite(sprite.Pivot) ? sprite.Pivot : glm::vec2(0.5f);
			const glm::vec2 origin = -pivot * size;
			glm::vec4 color = sprite.Color;
			if (!std::isfinite(color.r + color.g + color.b + color.a))
				color = glm::vec4(1.0f);

			// The region's texture coordinates: left to right, and bottom (larger V) to top.
			float u[2] = { region.x / imageSize.x, (region.x + region.z) / imageSize.x };
			float v[2] = { (region.y + region.w) / imageSize.y, region.y / imageSize.y };
			if (sprite.FlipX)
				std::swap(u[0], u[1]);
			if (sprite.FlipY)
				std::swap(v[0], v[1]);

			if (sprite.DrawMode != SpriteDrawMode::Sliced)
			{
				AddQuad(out, world, origin, origin + size, { u[0], v[0] }, { u[1], v[1] }, color, entityID);
				return;
			}

			// Nine-slice: the border's pixels at PixelsPerUnit on the outside, shrunk together when the size
			// is too small for them, and the middle stretched over the rest. A flipped sprite's borders swap.
			glm::vec4 border = glm::max(sprite.Border, glm::vec4(0.0f));	// left, top, right, bottom (pixels)
			if (!std::isfinite(border.x + border.y + border.z + border.w))
				border = glm::vec4(0.0f);
			border.x = std::min(border.x, region.z);
			border.z = std::min(border.z, region.z - border.x);
			border.y = std::min(border.y, region.w);
			border.w = std::min(border.w, region.w - border.y);
			if (sprite.FlipX)
				std::swap(border.x, border.z);
			if (sprite.FlipY)
				std::swap(border.y, border.w);
			const float ppu = PixelsPerUnit(sprite);
			glm::vec2 low(border.x / ppu, border.w / ppu);		// Left and bottom, in units
			glm::vec2 high(border.z / ppu, border.y / ppu);		// Right and top
			for (int axis = 0; axis < 2; axis++)
			{
				const float total = low[axis] + high[axis];
				if (total > size[axis] && total > 0.0f)
				{
					low[axis] *= size[axis] / total;
					high[axis] *= size[axis] / total;
				}
			}
			const float xs[4] = { origin.x, origin.x + low.x, origin.x + size.x - high.x, origin.x + size.x };
			const float ys[4] = { origin.y, origin.y + low.y, origin.y + size.y - high.y, origin.y + size.y };
			// Texture coordinates of the same lines; a flip has already reversed u and v.
			const float uStep[2] = { (sprite.FlipX ? -border.x : border.x) / imageSize.x, (sprite.FlipX ? -border.z : border.z) / imageSize.x };
			const float vStep[2] = { (sprite.FlipY ? border.w : -border.w) / imageSize.y, (sprite.FlipY ? border.y : -border.y) / imageSize.y };
			const float us[4] = { u[0], u[0] + uStep[0], u[1] - uStep[1], u[1] };
			const float vs[4] = { v[0], v[0] + vStep[0], v[1] - vStep[1], v[1] };
			for (int row = 0; row < 3; row++)
			{
				for (int column = 0; column < 3; column++)
				{
					AddQuad(out, world, { xs[column], ys[row] }, { xs[column + 1], ys[row + 1] },
						{ us[column], vs[row] }, { us[column + 1], vs[row + 1] }, color, entityID);
				}
			}
		}

		std::optional<AnimatorFrame> GetAnimatorFrame(const SpriteAnimatorComponent& animator)
		{
			if (!animator.RuntimeFrames || animator.RuntimeClip < 0)
				return std::nullopt;
			const std::vector<SpriteClip>& clips = animator.RuntimeFrames->GetClips();
			if (static_cast<size_t>(animator.RuntimeClip) >= clips.size())
				return std::nullopt;
			const SpriteClip& clip = clips[animator.RuntimeClip];
			const int frameIndex = animator.RuntimeState.Frame;
			if (frameIndex < 0 || static_cast<size_t>(frameIndex) >= clip.Frames.size())
				return std::nullopt;
			const SpriteFrame& frame = clip.Frames[frameIndex];
			AnimatorFrame shown;
			if (!frame.Texture.empty())
				shown.Texture = frame.Texture;
			else
			{
				shown.Texture = clip.Texture;
				shown.Grid = clip.Grid;
				shown.Cell = frame.Cell;
			}
			if (shown.Texture.empty())
				return std::nullopt;
			return shown;
		}

		const SpriteRendererComponent& ResolveDrawn(SpriteRendererComponent& sprite, SpriteAnimatorComponent* animator,
			SpriteRendererComponent& scratch, Ref<Texture2D>& texture)
		{
			if (animator)
			{
				if (const std::optional<AnimatorFrame> frame = GetAnimatorFrame(*animator))
				{
					if (animator->RuntimeTexturePath != frame->Texture)
					{
						animator->RuntimeTexture = AssetManager::GetTexture(frame->Texture, TextureColorSpace::Linear);
						animator->RuntimeTexturePath = frame->Texture;
					}
					if (animator->RuntimeTexture)
					{
						const glm::ivec2 image(static_cast<int>(animator->RuntimeTexture->GetWidth()), static_cast<int>(animator->RuntimeTexture->GetHeight()));
						std::optional<glm::ivec4> cell;
						if (frame->Grid)
							cell = frame->Grid->GetCellRect(frame->Cell, image, 1 << 20);
						// A cell the sheet doesn't have leaves the sprite as it is.
						if (!frame->Grid || cell)
						{
							scratch = sprite;
							scratch.TexturePath = frame->Texture;
							scratch.Region = cell ? glm::vec4(*cell) : glm::vec4(0.0f);
							texture = animator->RuntimeTexture;
							return scratch;
						}
					}
				}
			}
			if (sprite.LoadedTexturePath != sprite.TexturePath)
			{
				sprite.RuntimeTexture = sprite.TexturePath.empty() ? nullptr : AssetManager::GetTexture(sprite.TexturePath, TextureColorSpace::Linear);
				sprite.LoadedTexturePath = sprite.TexturePath;
			}
			texture = sprite.RuntimeTexture;
			return sprite;
		}

		CameraView ComputeView(const CameraComponent& camera, const Camera2DComponent& camera2D, glm::vec2 position, glm::vec2 viewportSize)
		{
			CameraView view;
			viewportSize = glm::max(IsFinite(viewportSize) ? viewportSize : glm::vec2(1.0f), glm::vec2(1.0f));
			const float zoom = std::isfinite(camera2D.Zoom) ? std::max(camera2D.Zoom, 0.001f) : 1.0f;
			const float size = std::isfinite(camera.OrthographicSize) ? std::max(camera.OrthographicSize, 0.001f) : 10.0f;
			float height = size / zoom;
			const float ppu = std::isfinite(camera2D.PixelsPerUnit) ? std::max(camera2D.PixelsPerUnit, 0.001f) : 100.0f;
			if (camera2D.PixelPerfect)
			{
				// The largest whole number of screen pixels per sprite pixel that still shows the height asked for.
				view.PixelScale = std::max(1.0f, std::floor(viewportSize.y / (height * ppu)));
				height = viewportSize.y / (view.PixelScale * ppu);
			}
			view.HalfSize = glm::vec2(height * 0.5f * viewportSize.x / viewportSize.y, height * 0.5f);

			view.Center = IsFinite(position) ? position : glm::vec2(0.0f);
			if (camera2D.UseLimits && IsFinite(camera2D.LimitMin) && IsFinite(camera2D.LimitMax))
			{
				const glm::vec2 min = glm::min(camera2D.LimitMin, camera2D.LimitMax);
				const glm::vec2 max = glm::max(camera2D.LimitMin, camera2D.LimitMax);
				for (int axis = 0; axis < 2; axis++)
				{
					if (max[axis] - min[axis] <= view.HalfSize[axis] * 2.0f)
						view.Center[axis] = (min[axis] + max[axis]) * 0.5f;
					else
						view.Center[axis] = std::clamp(view.Center[axis], min[axis] + view.HalfSize[axis], max[axis] - view.HalfSize[axis]);
				}
			}
			if (camera2D.PixelPerfect)
			{
				// The view's bottom-left corner on a screen pixel, so every sprite pixel covers whole pixels.
				const float pixel = 1.0f / (view.PixelScale * ppu);
				const glm::vec2 corner = glm::round((view.Center - view.HalfSize) / pixel) * pixel;
				view.Center = corner + view.HalfSize;
			}
			return view;
		}

		glm::vec2 Follow(glm::vec2 current, glm::vec2 target, float smoothing, float seconds)
		{
			if (!IsFinite(target))
				return current;
			if (!IsFinite(current) || !std::isfinite(smoothing) || smoothing <= 0.0f || !std::isfinite(seconds))
				return target;
			// Closes the same share of the gap in the same time at any frame rate.
			const float closed = 1.0f - std::exp(-std::max(seconds, 0.0f) / smoothing);
			return glm::mix(current, target, closed);
		}

	}

}
