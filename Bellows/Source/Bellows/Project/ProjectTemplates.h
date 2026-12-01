#pragma once

#include "Bellows/Project/Project.h"

#include <filesystem>

namespace Bellows {

	// What Project::Create writes for each template.
	namespace ProjectTemplates {

		// Writes the template's start scene to 'startScene', and the assets it uses (images, tilesets,
		// scripts) into the asset folder 'assets'. False when the scene can't be written; an asset that
		// can't be written only logs a warning, and the scene does without it.
		bool WriteStartScene(ProjectTemplate kind, ProjectDimension dimension, const std::filesystem::path& startScene,
			const std::filesystem::path& assets);

		// The Platformer template (PlatformerTemplate.cpp).
		bool WritePlatformer(const std::filesystem::path& startScene, const std::filesystem::path& assets);

	}

}
