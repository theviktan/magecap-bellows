#pragma once

#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"

#include <glm/glm.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	const char* SpriteDrawModeToString(SpriteDrawMode mode);
	std::optional<SpriteDrawMode> SpriteDrawModeFromString(std::string_view text);

	namespace SpriteSystem {

		// 'imageSize' is the sprite's image in pixels, or 0 without one: then the sprite is a one-unit square.

		// The part of an image of 'imageSize' pixels the sprite shows, in pixels from its top-left (x, y,
		// width, height): its Region kept inside the image, or the whole image when the Region has no size.
		glm::vec4 GetRegion(const SpriteRendererComponent& sprite, glm::vec2 imageSize);
		// The sprite's size in the entity's own units (before its scale): the region at PixelsPerUnit, or
		// Size when it's sliced.
		glm::vec2 GetSize(const SpriteRendererComponent& sprite, glm::vec2 imageSize);
		// Appends the sprite's quads (six vertices each, one quad, or up to nine when sliced) in world space.
		void BuildVertices(const SpriteRendererComponent& sprite, glm::vec2 imageSize, const glm::mat4& world, uint32_t entityID,
			std::vector<SpriteVertex>& out);

		// The frame a SpriteAnimator shows now: an image, and for a cell of a sheet, the sheet's grid and
		// the cell. Nothing when it has no frame (no set, no such clip, an empty clip or no image).
		struct AnimatorFrame
		{
			std::string Texture;
			std::optional<SheetGrid> Grid;	// Unset: the whole image
			int Cell = 0;
		};
		std::optional<AnimatorFrame> GetAnimatorFrame(const SpriteAnimatorComponent& animator);

		// The sprite as it's drawn, with its image loaded (needs a GPU; null for none): the sprite itself,
		// or, while 'animator' (may be null) shows a frame, a copy in 'scratch' showing that frame.
		const SpriteRendererComponent& ResolveDrawn(SpriteRendererComponent& sprite, SpriteAnimatorComponent* animator,
			SpriteRendererComponent& scratch, Ref<Texture2D>& texture);

		// What a 2D camera shows: the center of its view on X and Y, and half its width and height.
		struct CameraView
		{
			glm::vec2 Center { 0.0f };
			glm::vec2 HalfSize { 1.0f };
			float PixelScale = 0.0f;	// Pixel perfect: screen pixels per sprite pixel; otherwise 0
		};
		// The view of a camera at 'position' (world X and Y) on a viewport of 'viewportSize' pixels: its
		// height (OrthographicSize / Zoom, or the whole-pixel size that fits it when pixel perfect), kept
		// inside its limits, and moved in whole screen pixels when pixel perfect.
		CameraView ComputeView(const CameraComponent& camera, const Camera2DComponent& camera2D, glm::vec2 position, glm::vec2 viewportSize);

		// Where a camera following 'target' (world X and Y) is after 'seconds', from 'current'.
		glm::vec2 Follow(glm::vec2 current, glm::vec2 target, float smoothing, float seconds);

	}

}
