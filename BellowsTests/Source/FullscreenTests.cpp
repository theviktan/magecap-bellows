#include <doctest/doctest.h>

#include "Bellows/Core/Window.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptEngine.h"

#include <string>

using namespace Bellows;

TEST_CASE("Alt+Enter and F11 are the fullscreen shortcut; held keys and other keys aren't")
{
	CHECK(Window::IsFullscreenShortcut(KeyCode::F11, false, false));
	CHECK(Window::IsFullscreenShortcut(KeyCode::F11, true, false));
	CHECK(Window::IsFullscreenShortcut(KeyCode::Enter, true, false));
	CHECK(Window::IsFullscreenShortcut(KeyCode::KPEnter, true, false));
	CHECK_FALSE(Window::IsFullscreenShortcut(KeyCode::Enter, false, false));	// Enter alone is the game's
	CHECK_FALSE(Window::IsFullscreenShortcut(KeyCode::F11, false, true));		// A held key repeats: one switch
	CHECK_FALSE(Window::IsFullscreenShortcut(KeyCode::Enter, true, true));
	CHECK_FALSE(Window::IsFullscreenShortcut(KeyCode::F10, false, false));
	CHECK_FALSE(Window::IsFullscreenShortcut(KeyCode::Space, true, false));
}

TEST_CASE("Scripts switch fullscreen through the host, and are told when nothing can go fullscreen")
{
	std::string output;
	// No host window (the editor's viewport, a headless run): never fullscreen, and set_fullscreen says so.
	Scripting::SetFullscreenHandlers(nullptr, nullptr);
	REQUIRE(ScriptEngine::ExecuteSource("print(bellows.is_fullscreen(), bellows.set_fullscreen(True), bellows.is_fullscreen())", output));
	CHECK(output.find("False False False") != std::string::npos);

	bool fullscreen = false;
	int switches = 0;
	Scripting::SetFullscreenHandlers([&]() { return fullscreen; }, [&](bool on) { fullscreen = on; switches++; });
	REQUIRE(ScriptEngine::ExecuteSource("print(bellows.set_fullscreen(True), bellows.is_fullscreen())", output));
	CHECK(output.find("True True") != std::string::npos);
	CHECK(fullscreen);
	REQUIRE(ScriptEngine::ExecuteSource("bellows.set_fullscreen(False)\nprint(bellows.is_fullscreen())", output));
	CHECK(output.find("False") != std::string::npos);
	CHECK_FALSE(fullscreen);
	CHECK(switches == 2);
	Scripting::SetFullscreenHandlers(nullptr, nullptr);
}
