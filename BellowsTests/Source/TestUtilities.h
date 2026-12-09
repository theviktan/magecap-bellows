#pragma once

#include "Bellows/Core/Application.h"

#include <filesystem>

namespace BellowsTests {

	// Shared headless application for GPU tests ([gpu] test cases). Created on first use.
	Bellows::Application& GetTestApplication();
	void ShutdownTestApplication();
	// Frees the GPU memory of resources the finished test released. The engine does that once a frame;
	// tests draw without frames, so the test runner calls this after each test case.
	void CollectGpuGarbage();

	// Folder for test output (screenshots, temporary projects). Cleared once per test run.
	std::filesystem::path GetTestOutputDirectory();

	// Root of the source repository (for test assets).
	std::filesystem::path GetSourceDirectory();

}
