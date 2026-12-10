#include <doctest/doctest.h>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <array>
#include <string>

// The editor's panels (the Inspector, State Machine, Sprite Frames, the tileset's tile animation, the Timeline's
// key) show fields for whatever is selected. Ron, Dec 7 2026: typing a button's text, then clicking the next
// button, gave the next one the same text and name. ImGui knows a field by its ID, and every entity's Text
// field had the same one, so the field still being typed in carried on as the next entity's and wrote its text
// there when the edit ended. Each panel now pushes the selected thing's own ID first. This test drives ImGui
// with real mouse and key events through that sequence, with and without the ID.

namespace {

	struct Entity
	{
		std::string Text;
	};

	// One editor frame: the selection's Text field, scoped by the selection's ID when 'scoped' is set, the way
	// the panels draw it.
	void DrawInspector(std::array<Entity, 2>& entities, int selected, bool scoped)
	{
		ImGui::NewFrame();
		ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
		ImGui::SetNextWindowSize(ImVec2(300.0f, 200.0f));
		ImGui::Begin("Inspector", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
		if (scoped)
			ImGui::PushID(selected);
		ImGui::SetCursorPos(ImVec2(10.0f, 10.0f));
		ImGui::SetNextItemWidth(200.0f);
		ImGui::InputText("Text", &entities[selected].Text);
		if (scoped)
			ImGui::PopID();
		ImGui::End();
		ImGui::Render();
	}

	// Types into the first entity's Text field, then picks the second while the field is still being edited
	// (the Hierarchy click), and returns both entities' text afterward.
	std::array<Entity, 2> TypeThenSelectNext(bool scoped)
	{
		ImGuiContext* previous = ImGui::GetCurrentContext();
		ImGuiContext* context = ImGui::CreateContext();
		ImGui::SetCurrentContext(context);
		ImGuiIO& io = ImGui::GetIO();
		io.IniFilename = nullptr;
		io.DisplaySize = ImVec2(400.0f, 300.0f);
		io.DeltaTime = 1.0f / 60.0f;
		io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;	// No renderer: the font atlas is left unuploaded

		std::array<Entity, 2> entities { Entity { "Button" }, Entity { "Button" } };
		int selected = 0;
		auto frame = [&] { DrawInspector(entities, selected, scoped); };
		frame();

		// Click into the field, select its text and type over it.
		io.AddMousePosEvent(20.0f, 18.0f);
		frame();
		io.AddMouseButtonEvent(0, true);
		frame();
		io.AddMouseButtonEvent(0, false);
		frame();
		io.AddKeyEvent(ImGuiMod_Ctrl, true);
		io.AddKeyEvent(ImGuiKey_A, true);
		frame();
		io.AddKeyEvent(ImGuiKey_A, false);
		io.AddKeyEvent(ImGuiMod_Ctrl, false);
		frame();
		io.AddInputCharactersUTF8("Start");
		frame();

		// The Hierarchy click: the selection changes before the Inspector draws, and the press lands outside
		// the field.
		io.AddMousePosEvent(350.0f, 250.0f);
		frame();
		selected = 1;
		io.AddMouseButtonEvent(0, true);
		frame();
		io.AddMouseButtonEvent(0, false);
		frame();
		frame();

		ImGui::DestroyContext(context);
		ImGui::SetCurrentContext(previous);
		return entities;
	}

}

TEST_CASE("A field being typed in when the selection changes keeps its text to its own entity")
{
	// With the selection's own ID, the first entity has the typed text and the second keeps its own.
	const std::array<Entity, 2> scoped = TypeThenSelectNext(true);
	CHECK(scoped[0].Text == "Start");
	CHECK(scoped[1].Text == "Button");

	// Without it, the bug Ron found: the second entity takes the first one's text. This half shows the test
	// reproduces the steps that went wrong, so the half above means something.
	const std::array<Entity, 2> shared = TypeThenSelectNext(false);
	CHECK(shared[0].Text == "Start");
	CHECK(shared[1].Text == "Start");
}
