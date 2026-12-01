#pragma once

#include "Bellows/Project/Project.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"

#include <glm/glm.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace Bellows {

	// What Project::Create writes for each template.
	namespace ProjectTemplates {

		// Writes the template's start scene to 'startScene', and the assets it uses (images, tilesets,
		// scripts) into the asset folder 'assets'. False when the scene can't be written; an asset that
		// can't be written only logs a warning, and the scene does without it.
		bool WriteStartScene(ProjectTemplate kind, ProjectDimension dimension, const std::filesystem::path& startScene,
			const std::filesystem::path& assets);

		// The game templates, each in its own file (PlatformerTemplate.cpp, TopDownTemplate.cpp, PuzzleTemplate.cpp).
		bool WritePlatformer(const std::filesystem::path& startScene, const std::filesystem::path& assets);
		bool WriteTopDown(const std::filesystem::path& startScene, const std::filesystem::path& assets);
		bool WritePuzzle(const std::filesystem::path& startScene, const std::filesystem::path& assets);

		// Pieces the game templates share.
		namespace Parts {

			// Write an asset into the asset folder 'assets'. A failure only costs that asset, so it's a
			// warning, and false.
			bool WriteText(const std::filesystem::path& assets, const std::string& path, std::string_view text);
			bool WriteImage(const std::filesystem::path& assets, const std::string& path, const Image& image);

			// A pixel-art sprite at 16 pixels per unit, drawn sharp, showing 'region' of 'texture' (all of it
			// when its size is 0).
			SpriteRendererComponent& AddSprite(Entity entity, const std::string& texture, glm::vec4 region, glm::vec2 pivot, int order);
			RigidBody2DComponent& AddBody(Entity entity, RigidBodyType type, bool trigger);

			// A UI rect in 'canvas' of 'size' reference pixels whose 'pivot' sits on the 'anchor' point, moved
			// by 'offset'; the pointer passes through it.
			Entity AddRect(Scene& scene, Entity canvas, const std::string& name, glm::vec2 anchor, glm::vec2 pivot, glm::vec2 size,
				glm::vec2 offset);
			// Screen text in a HUD: white with a dark outline, so it reads over any game.
			Entity AddLabel(Scene& scene, Entity canvas, const std::string& name, const std::string& text, float size,
				glm::vec2 anchor, glm::vec2 pivot, glm::vec2 boxSize, glm::vec2 offset, TextAlignment alignment);

		}

	}

}
