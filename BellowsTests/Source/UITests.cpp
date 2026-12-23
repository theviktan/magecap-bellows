#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Input.h"
#include "Bellows/Core/InputMap.h"
#include "Bellows/Core/PlayerControls.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Serialization/JsonUtils.h"
#include "Bellows/UI/AccessTree.h"
#include "Bellows/UI/Accessibility.h"
#include "Bellows/UI/UILayout.h"
#include "Bellows/UI/ScreenReader.h"
#include "Bellows/UI/UIWidgets.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace Bellows;

namespace {

	void CheckRect(const UIRectangle& rect, glm::vec2 min, glm::vec2 max)
	{
		CHECK(rect.Min.x == doctest::Approx(min.x));
		CHECK(rect.Min.y == doctest::Approx(min.y));
		CHECK(rect.Max.x == doctest::Approx(max.x));
		CHECK(rect.Max.y == doctest::Approx(max.y));
	}

}

TEST_CASE("UI canvas scale modes map reference pixels to the screen")
{
	const glm::vec2 reference(1920.0f, 1080.0f);
	// A 4:3 screen, taller than 16:9 for its width.
	const glm::vec2 screen(1024.0f, 768.0f);
	CHECK(ComputeUIScale(reference, UIScaleMode::FitHeight, screen) == doctest::Approx(768.0f / 1080.0f));
	CHECK(ComputeUIScale(reference, UIScaleMode::FitWidth, screen) == doctest::Approx(1024.0f / 1920.0f));
	CHECK(ComputeUIScale(reference, UIScaleMode::Expand, screen) == doctest::Approx(1024.0f / 1920.0f));
	CHECK(ComputeUIScale(reference, UIScaleMode::Expand, glm::vec2(3840.0f, 1080.0f)) == doctest::Approx(1.0f));
	CHECK(ComputeUIScale(reference, UIScaleMode::ConstantPixels, screen) == doctest::Approx(1.0f));
	CHECK(ComputeUIScale(reference, UIScaleMode::FitHeight, glm::vec2(3840.0f, 2160.0f)) == doctest::Approx(2.0f));

	// Degenerate sizes never divide by zero.
	CHECK(ComputeUIScale(glm::vec2(0.0f), UIScaleMode::FitHeight, screen) == doctest::Approx(1.0f));
	CHECK(ComputeUIScale(reference, UIScaleMode::Expand, glm::vec2(0.0f)) == doctest::Approx(1.0f));

	for (UIScaleMode mode : { UIScaleMode::FitHeight, UIScaleMode::FitWidth, UIScaleMode::Expand, UIScaleMode::ConstantPixels })
	{
		CHECK(UIScaleModeFromString(UIScaleModeToString(mode)) == mode);
		CHECK(IsUIScaleModeName(UIScaleModeToString(mode)));
	}
	CHECK(UIScaleModeFromString("sideways") == UIScaleMode::Expand);
	CHECK_FALSE(IsUIScaleModeName("FitHeight"));
}

TEST_CASE("UI rects follow their anchors and offsets")
{
	UIRectangle screen;
	screen.Max = glm::vec2(800.0f, 600.0f);

	SUBCASE("A centered fixed-size rect")
	{
		const UIRectangle rect = ResolveUIRect(glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(-100.0f, -25.0f), glm::vec2(100.0f, 25.0f), screen, 1.0f);
		CheckRect(rect, { 300.0f, 275.0f }, { 500.0f, 325.0f });
	}
	SUBCASE("Pinned to the bottom-right corner, scaled")
	{
		const UIRectangle rect = ResolveUIRect(glm::vec2(1.0f), glm::vec2(1.0f), glm::vec2(-120.0f, -60.0f), glm::vec2(-20.0f, -10.0f), screen, 0.5f);
		CheckRect(rect, { 740.0f, 570.0f }, { 790.0f, 595.0f });
	}
	SUBCASE("Stretched across the top with a margin")
	{
		const UIRectangle rect = ResolveUIRect(glm::vec2(0.0f), glm::vec2(1.0f, 0.0f), glm::vec2(10.0f, 10.0f), glm::vec2(-10.0f, 60.0f), screen, 1.0f);
		CheckRect(rect, { 10.0f, 10.0f }, { 790.0f, 60.0f });
	}
	SUBCASE("Nested inside a parent that does not start at the origin")
	{
		UIRectangle parent;
		parent.Min = glm::vec2(100.0f, 50.0f);
		parent.Max = glm::vec2(300.0f, 150.0f);
		const UIRectangle rect = ResolveUIRect(glm::vec2(0.0f), glm::vec2(1.0f), glm::vec2(5.0f), glm::vec2(-5.0f), parent, 2.0f);
		CheckRect(rect, { 110.0f, 60.0f }, { 290.0f, 140.0f });
	}
	SUBCASE("Crossed offsets give an empty rect, not an inverted one")
	{
		const UIRectangle rect = ResolveUIRect(glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(50.0f), glm::vec2(-50.0f), screen, 1.0f);
		CHECK(rect.GetSize() == glm::vec2(0.0f));
	}
}

TEST_CASE("UI rect rectangles intersect and test points")
{
	UIRectangle a { glm::vec2(0.0f), glm::vec2(100.0f, 50.0f) };
	UIRectangle b { glm::vec2(80.0f, 20.0f), glm::vec2(200.0f, 200.0f) };
	CheckRect(a.Intersect(b), { 80.0f, 20.0f }, { 100.0f, 50.0f });
	UIRectangle far { glm::vec2(500.0f), glm::vec2(600.0f) };
	CHECK(a.Intersect(far).GetSize() == glm::vec2(0.0f));
	CHECK(a.Contains(glm::vec2(0.0f)));
	CHECK(a.Contains(glm::vec2(99.5f, 49.5f)));
	CHECK_FALSE(a.Contains(glm::vec2(100.0f, 10.0f)));	// Max edges belong to the neighbor
	CHECK_FALSE(a.Contains(glm::vec2(-0.1f, 10.0f)));
}

TEST_CASE("UI rect position and size keep the pivot in place")
{
	glm::vec2 offsetMin(-100.0f, -25.0f), offsetMax(100.0f, 25.0f);
	const glm::vec2 centered(0.5f);
	CHECK(GetUIRectPosition(centered, offsetMin, offsetMax) == glm::vec2(0.0f));
	CHECK(GetUIRectSize(offsetMin, offsetMax) == glm::vec2(200.0f, 50.0f));

	SetUIRectSize(centered, offsetMin, offsetMax, glm::vec2(300.0f, 100.0f));
	CHECK(offsetMin == glm::vec2(-150.0f, -50.0f));
	CHECK(offsetMax == glm::vec2(150.0f, 50.0f));

	SetUIRectPosition(centered, offsetMin, offsetMax, glm::vec2(10.0f, -20.0f));
	CHECK(offsetMin == glm::vec2(-140.0f, -70.0f));
	CHECK(offsetMax == glm::vec2(160.0f, 30.0f));
	CHECK(GetUIRectPosition(centered, offsetMin, offsetMax) == glm::vec2(10.0f, -20.0f));

	// A top-left pivot grows the rect to the right and down.
	const glm::vec2 topLeft(0.0f);
	glm::vec2 cornerMin(20.0f, 20.0f), cornerMax(120.0f, 70.0f);
	SetUIRectSize(topLeft, cornerMin, cornerMax, glm::vec2(50.0f, 10.0f));
	CHECK(cornerMin == glm::vec2(20.0f, 20.0f));
	CHECK(cornerMax == glm::vec2(70.0f, 30.0f));
	CHECK(GetUIRectPosition(topLeft, cornerMin, cornerMax) == glm::vec2(20.0f, 20.0f));
}

TEST_CASE("UI layout containers place their children")
{
	const UIRectangle area { glm::vec2(100.0f, 50.0f), glm::vec2(500.0f, 350.0f) };	// 400 by 300
	const auto item = [](float w, float h, UISizing width = UISizing::Fixed, UISizing height = UISizing::Fixed)
	{
		return UILayoutItem { glm::vec2(w, h), width, height };
	};

	SUBCASE("Vertical: one under another, with padding and spacing")
	{
		UILayoutSettings settings;
		settings.Spacing = 10.0f;
		settings.Padding = glm::vec4(20.0f, 30.0f, 20.0f, 30.0f);
		glm::vec2 content;
		const auto rects = ArrangeUILayout(settings, area, { item(100, 40), item(200, 60) }, 1.0f, &content);
		CheckRect(rects[0], { 120.0f, 80.0f }, { 220.0f, 120.0f });
		CheckRect(rects[1], { 120.0f, 130.0f }, { 320.0f, 190.0f });
		CHECK(content == glm::vec2(240.0f, 170.0f));	// 200 wide + padding; 40 + 10 + 60 high + padding
	}
	SUBCASE("Vertical: fill shares what is left, and stretches across")
	{
		UILayoutSettings settings;
		settings.Spacing = 10.0f;
		const auto rects = ArrangeUILayout(settings, area, { item(100, 40), item(0, 0, UISizing::Fill, UISizing::Fill), item(0, 50, UISizing::Fill) }, 1.0f);
		CheckRect(rects[0], { 100.0f, 50.0f }, { 200.0f, 90.0f });
		CheckRect(rects[1], { 100.0f, 100.0f }, { 500.0f, 290.0f });	// 300 - 40 - 50 - 2 * 10 = 190
		CheckRect(rects[2], { 100.0f, 300.0f }, { 500.0f, 350.0f });
	}
	SUBCASE("Horizontal: centered as a group, items centered across, at twice the scale")
	{
		UILayoutSettings settings;
		settings.Direction = UILayoutDirection::Horizontal;
		settings.Spacing = 10.0f;
		settings.MainAlignment = UIAlignment::Center;
		settings.CrossAlignment = UIAlignment::Center;
		const auto rects = ArrangeUILayout(settings, area, { item(50, 20), item(40, 50) }, 2.0f);
		// 100 + 20 + 80 = 200 wide of 400, so it starts 100 in; heights 40 and 100 of 300.
		CheckRect(rects[0], { 200.0f, 180.0f }, { 300.0f, 220.0f });
		CheckRect(rects[1], { 320.0f, 150.0f }, { 400.0f, 250.0f });
	}
	SUBCASE("Horizontal: aligned to the end")
	{
		UILayoutSettings settings;
		settings.Direction = UILayoutDirection::Horizontal;
		settings.MainAlignment = UIAlignment::End;
		settings.CrossAlignment = UIAlignment::End;
		const auto rects = ArrangeUILayout(settings, area, { item(50, 20) }, 1.0f);
		CheckRect(rects[0], { 450.0f, 330.0f }, { 500.0f, 350.0f });
	}
	SUBCASE("Grid: equal columns, rows as tall as their tallest child")
	{
		UILayoutSettings settings;
		settings.Direction = UILayoutDirection::Grid;
		settings.Columns = 3;
		settings.Spacing = 20.0f;
		glm::vec2 content;
		const auto rects = ArrangeUILayout(settings, area,
			{ item(0, 40, UISizing::Fill), item(50, 60), item(0, 30, UISizing::Fill, UISizing::Fill), item(0, 50, UISizing::Fill) }, 1.0f, &content);
		// (400 - 2 * 20) / 3 = 120 per column; row 0 is 60 high, row 1 is 50.
		CheckRect(rects[0], { 100.0f, 50.0f }, { 220.0f, 90.0f });
		CheckRect(rects[1], { 240.0f, 50.0f }, { 290.0f, 110.0f });
		CheckRect(rects[2], { 380.0f, 50.0f }, { 500.0f, 110.0f });	// Fills its row's height
		CheckRect(rects[3], { 100.0f, 130.0f }, { 220.0f, 180.0f });
		CHECK(content.y == doctest::Approx(130.0f));
	}
	SUBCASE("Nothing to place, or no room")
	{
		CHECK(ArrangeUILayout(UILayoutSettings(), area, {}, 1.0f).empty());
		const UIRectangle tiny { glm::vec2(0.0f), glm::vec2(10.0f) };
		UILayoutSettings settings;
		settings.Padding = glm::vec4(20.0f);
		const auto rects = ArrangeUILayout(settings, tiny, { item(0, 0, UISizing::Fill, UISizing::Fill) }, 1.0f);
		CHECK(rects[0].GetSize() == glm::vec2(0.0f));
	}
	for (UILayoutDirection direction : { UILayoutDirection::Vertical, UILayoutDirection::Horizontal, UILayoutDirection::Grid })
		CHECK(UILayoutDirectionFromString(UILayoutDirectionToString(direction)) == direction);
	for (UIAlignment alignment : { UIAlignment::Start, UIAlignment::Center, UIAlignment::End })
		CHECK(UIAlignmentFromString(UIAlignmentToString(alignment)) == alignment);
	CHECK(UISizingFromString("fill") == UISizing::Fill);
	CHECK_FALSE(IsUISizingName("stretch"));
}

TEST_CASE("UI widgets place their parts and snap slider values")
{
	CHECK(SnapUISliderValue(0.37f, 0.0f, 1.0f, 0.25f) == doctest::Approx(0.25f));
	CHECK(SnapUISliderValue(0.38f, 0.0f, 1.0f, 0.25f) == doctest::Approx(0.5f));
	CHECK(SnapUISliderValue(7.0f, 2.0f, 12.0f, 3.0f) == doctest::Approx(8.0f));	// Steps count from min
	CHECK(SnapUISliderValue(99.0f, 0.0f, 10.0f, 0.0f) == doctest::Approx(10.0f));
	CHECK(SnapUISliderValue(5.0f, 10.0f, 0.0f, 0.0f) == doctest::Approx(5.0f));	// Min and max either way round
	CHECK(SnapUISliderValue(std::nanf(""), 0.0f, 1.0f, 0.0f) == doctest::Approx(0.0f));
	CHECK(UISliderKeyStep(0.0f, 100.0f, 0.0f) == doctest::Approx(5.0f));
	CHECK(UISliderKeyStep(0.0f, 100.0f, 2.0f) == doctest::Approx(2.0f));

	// A 220 by 40 slider: a 10 pixel knob keeps the track 10 in from each end.
	const UIRectangle slider { glm::vec2(100.0f, 50.0f), glm::vec2(320.0f, 90.0f) };
	const UISliderGeometry geometry = ComputeUISliderGeometry(slider, 0.5f, 0.0f, 1.0f, 1.0f);
	CHECK(geometry.Track.Min.x == doctest::Approx(110.0f));
	CHECK(geometry.Track.Max.x == doctest::Approx(310.0f));
	CHECK(geometry.Knob == glm::vec2(210.0f, 70.0f));
	CHECK(UISliderValueAt(slider, 210.0f, 0.0f, 1.0f, 0.0f, 1.0f) == doctest::Approx(0.5f));
	CHECK(UISliderValueAt(slider, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f) == doctest::Approx(0.0f));
	CHECK(UISliderValueAt(slider, 500.0f, 0.0f, 10.0f, 1.0f, 1.0f) == doctest::Approx(10.0f));
	CHECK(UISliderValueAt(slider, 175.0f, 0.0f, 10.0f, 1.0f, 1.0f) == doctest::Approx(3.0f));	// 3.25 snaps to 3

	const UIRectangle toggle { glm::vec2(0.0f, 0.0f), glm::vec2(300.0f, 40.0f) };
	const UIRectangle box = ComputeUIToggleBox(toggle, 1.0f);
	CHECK(box.GetSize() == glm::vec2(28.0f));
	CHECK(box.Min == glm::vec2(0.0f, 6.0f));
	CHECK(ComputeUIToggleLabelArea(toggle, 1.0f).Min.x == doctest::Approx(40.0f));

	// A dropdown near the bottom opens upward; one with room below opens downward.
	const glm::vec2 screen(800.0f, 600.0f);
	const UIRectangle low { glm::vec2(100.0f, 500.0f), glm::vec2(300.0f, 540.0f) };
	const UIRectangle list = ComputeUIDropdownList(low, 3, screen);
	CHECK(list.Min == glm::vec2(100.0f, 380.0f));
	CHECK(list.Max == glm::vec2(300.0f, 500.0f));
	CHECK(UIDropdownRowAt(list, 3, glm::vec2(150.0f, 385.0f)) == 0);
	CHECK(UIDropdownRowAt(list, 3, glm::vec2(150.0f, 499.0f)) == 2);
	CHECK(UIDropdownRowAt(list, 3, glm::vec2(350.0f, 450.0f)) == -1);
	const UIRectangle high { glm::vec2(100.0f, 50.0f), glm::vec2(300.0f, 90.0f) };
	CHECK(ComputeUIDropdownList(high, 3, screen).Min.y == doctest::Approx(90.0f));
}

TEST_CASE("UI navigation moves to the nearest rect in the pressed direction")
{
	// A 2 by 2 grid of buttons and a wide one under it:
	//   [0] [1]
	//   [2] [3]
	//   [   4   ]
	const auto box = [](float x, float y, float w, float h) { return UIRectangle { glm::vec2(x, y), glm::vec2(x + w, y + h) }; };
	const std::vector<UIRectangle> rects { box(0, 0, 100, 40), box(120, 0, 100, 40), box(0, 60, 100, 40), box(120, 60, 100, 40), box(0, 120, 220, 40) };
	CHECK(FindUINavigationTarget(rects[0], rects, UINavigationDirection::Right, 0) == 1);
	CHECK(FindUINavigationTarget(rects[0], rects, UINavigationDirection::Down, 0) == 2);
	CHECK(FindUINavigationTarget(rects[3], rects, UINavigationDirection::Left, 3) == 2);
	CHECK(FindUINavigationTarget(rects[3], rects, UINavigationDirection::Up, 3) == 1);
	CHECK(FindUINavigationTarget(rects[3], rects, UINavigationDirection::Down, 3) == 4);
	CHECK(FindUINavigationTarget(rects[4], rects, UINavigationDirection::Up, 4) == 2);	// Equal distance: the first
	// Nothing further that way: no move (no wrapping).
	CHECK(FindUINavigationTarget(rects[1], rects, UINavigationDirection::Right, 1) == -1);
	CHECK(FindUINavigationTarget(rects[0], rects, UINavigationDirection::Up, 0) == -1);
	CHECK(FindUINavigationTarget(rects[0], {}, UINavigationDirection::Down) == -1);
}

TEST_CASE("Scenes lay out their UI canvases in hierarchy and sort order")
{
	Ref<Scene> scene = CreateRef<Scene>("UI");
	Entity world = scene->CreateEntity("World");

	// A canvas under a 3D entity still covers the screen.
	Entity hud = scene->CreateEntity("HUD");
	scene->SetParent(hud, world);
	auto& hudCanvas = hud.AddComponent<UICanvasComponent>();
	hudCanvas.ReferenceSize = glm::vec2(400.0f, 300.0f);
	hudCanvas.ScaleMode = UIScaleMode::FitHeight;

	Entity panel = scene->CreateEntity("Panel");
	scene->SetParent(panel, hud);
	auto& panelRect = panel.AddComponent<UIRectComponent>();
	panelRect.AnchorMin = glm::vec2(0.0f);
	panelRect.AnchorMax = glm::vec2(0.0f);
	panelRect.OffsetMin = glm::vec2(10.0f);
	panelRect.OffsetMax = glm::vec2(110.0f, 60.0f);
	panel.AddComponent<UIImageComponent>();

	// A group without a rect passes its parent's rectangle through to its children.
	Entity group = scene->CreateEntity("Group");
	scene->SetParent(group, panel);
	Entity label = scene->CreateEntity("Label");
	scene->SetParent(label, group);
	auto& labelRect = label.AddComponent<UIRectComponent>();
	labelRect.AnchorMin = glm::vec2(0.0f);
	labelRect.AnchorMax = glm::vec2(1.0f);
	labelRect.OffsetMin = glm::vec2(5.0f);
	labelRect.OffsetMax = glm::vec2(-5.0f);
	label.AddComponent<TextComponent>().Text = "Score";

	// A second canvas, drawn first because of its lower sort order.
	Entity background = scene->CreateEntity("Background");
	background.AddComponent<UICanvasComponent>().SortOrder = -1;
	background.AddComponent<UIImageComponent>();

	scene->UpdateUILayout(glm::vec2(800.0f, 600.0f));	// FitHeight: scale 2

	const UIRectangle& panelOnScreen = panel.GetComponent<UIRectComponent>().RuntimeRect;
	CHECK(panelOnScreen.Min == glm::vec2(20.0f, 20.0f));
	CHECK(panelOnScreen.Max == glm::vec2(220.0f, 120.0f));
	const UIRectangle& labelOnScreen = label.GetComponent<UIRectComponent>().RuntimeRect;
	CHECK(labelOnScreen.Min == glm::vec2(30.0f, 30.0f));
	CHECK(labelOnScreen.Max == glm::vec2(210.0f, 110.0f));

	CHECK(scene->IsUIEntity(hud));
	CHECK(scene->IsUIEntity(group));
	CHECK(scene->IsUIEntity(label));
	CHECK_FALSE(scene->IsUIEntity(world));
	CHECK(scene->IsInsideUICanvas(label));
	CHECK_FALSE(scene->IsInsideUICanvas(world));

	std::vector<Entity> order = scene->GetVisibleUIEntities();
	REQUIRE(order.size() == 5);
	CHECK(order[0] == background);
	CHECK(order[1] == hud);
	CHECK(order[2] == panel);
	CHECK(order[3] == group);
	CHECK(order[4] == label);

	SUBCASE("A hidden rect hides everything under it, but is still laid out")
	{
		panel.GetComponent<UIRectComponent>().Visible = false;
		scene->UpdateUILayout(glm::vec2(800.0f, 600.0f));
		CHECK(scene->GetVisibleUIEntities().size() == 2);
		CHECK(scene->IsUIEntity(label));
		CHECK(label.GetComponent<UIRectComponent>().RuntimeRect.Min == glm::vec2(30.0f, 30.0f));
	}
	SUBCASE("A hidden canvas hides its whole UI")
	{
		hud.GetComponent<UICanvasComponent>().Visible = false;
		scene->UpdateUILayout(glm::vec2(800.0f, 600.0f));
		order = scene->GetVisibleUIEntities();
		REQUIRE(order.size() == 1);
		CHECK(order[0] == background);
	}
	SUBCASE("Sort order decides which canvas is on top")
	{
		background.GetComponent<UICanvasComponent>().SortOrder = 5;
		scene->UpdateUILayout(glm::vec2(800.0f, 600.0f));
		CHECK(scene->GetVisibleUIEntities().back() == background);
	}
	SUBCASE("A canvas inside a canvas starts a UI of its own")
	{
		Entity popup = scene->CreateEntity("Popup");
		scene->SetParent(popup, panel);
		popup.AddComponent<UICanvasComponent>().SortOrder = 10;
		Entity button = scene->CreateEntity("Button");
		scene->SetParent(button, popup);
		auto& buttonRect = button.AddComponent<UIRectComponent>();
		buttonRect.AnchorMin = buttonRect.AnchorMax = glm::vec2(0.0f);
		buttonRect.OffsetMin = glm::vec2(0.0f);
		buttonRect.OffsetMax = glm::vec2(50.0f);
		scene->UpdateUILayout(glm::vec2(800.0f, 600.0f));
		// Its rects start from the screen, not from the panel, at its own scale (Expand on 1920 by 1080).
		CHECK(button.GetComponent<UIRectComponent>().RuntimeRect.Min == glm::vec2(0.0f));
		CHECK(button.GetComponent<UIRectComponent>().RuntimeRect.Max.x == doctest::Approx(50.0f * 800.0f / 1920.0f));
		CHECK(scene->GetVisibleUIEntities().back() == button);
	}
	SUBCASE("World text stays world text outside a canvas")
	{
		Entity sign = scene->CreateEntity("Sign");
		sign.AddComponent<TextComponent>();
		scene->UpdateUILayout(glm::vec2(800.0f, 600.0f));
		CHECK_FALSE(scene->IsUIEntity(sign));
	}
}

namespace {

	// A running scene with a menu canvas: a background panel and two focusable buttons stacked in it,
	//   Panel   (100, 100)-(500, 400)
	//   Play    (150, 150)-(450, 200)
	//   Quit    (150, 250)-(450, 300)
	// on an 800 by 600 screen at one reference pixel per screen pixel. UI events are recorded.
	struct UIInputScene
	{
		struct Received
		{
			std::string Name;
			UUID Source = 0;
			UUID Target = 0;
			Scripting::ScriptValueList Values;
		};

		Ref<Scene> SceneRef = CreateRef<Scene>("UI input");
		Entity Canvas, Panel, Play, Quit;
		std::vector<Received> Events;
		Scripting::ScriptEventListenerID Listener = 0;

		UIInputScene()
		{
			Input::ResetState();
			Input::BeginFrame();
			Input::SetViewportRect(glm::vec2(0.0f), glm::vec2(800.0f, 600.0f));
			InputMap::SetActions(InputMap::GetDefaultActions());

			Canvas = SceneRef->CreateEntity("Menu");
			Canvas.AddComponent<UICanvasComponent>().ScaleMode = UIScaleMode::ConstantPixels;
			Panel = AddRect("Panel", Canvas, { 100.0f, 100.0f }, { 500.0f, 400.0f });
			Panel.AddComponent<UIImageComponent>();
			Play = AddRect("Play", Panel, { 50.0f, 50.0f }, { 350.0f, 100.0f });
			Play.GetComponent<UIRectComponent>().Focusable = true;
			Quit = AddRect("Quit", Panel, { 50.0f, 150.0f }, { 350.0f, 200.0f });
			Quit.GetComponent<UIRectComponent>().Focusable = true;

			SceneRef->OnViewportResize(800, 600);
			SceneRef->OnRuntimeStart();
			Listener = Scripting::AddScriptEventListener([this](const std::string& name, const Scripting::ScriptValueList& values,
				const Scripting::ScriptEventDelivery& delivery)
			{
				Events.push_back({ name, delivery.Source ? delivery.Source->ID : UUID(0), delivery.Target ? delivery.Target->ID : UUID(0), values });
			});
		}

		~UIInputScene()
		{
			Scripting::RemoveScriptEventListener(Listener);
			SceneRef->OnRuntimeStop();
			Input::ResetState();
			Input::BeginFrame();
			InputMap::SetActions({});
		}

		Entity AddRect(const char* name, Entity parent, glm::vec2 min, glm::vec2 max)
		{
			Entity entity = SceneRef->CreateEntity(name);
			SceneRef->SetParent(entity, parent);
			auto& rect = entity.AddComponent<UIRectComponent>();
			rect.AnchorMin = rect.AnchorMax = glm::vec2(0.0f);
			rect.OffsetMin = min;
			rect.OffsetMax = max;
			return entity;
		}

		// One frame: the given input changes, then the scene's update (the UI runs first in it).
		void Frame(const std::function<void()>& input = {})
		{
			Input::BeginFrame();
			if (input)
				input();
			SceneRef->OnUpdateRuntime(Timestep(1.0f / 60.0f));
		}

		void Click(glm::vec2 position)
		{
			Frame([&] { Input::InjectMousePosition(position); Input::InjectMouseButton(MouseButton::Left, true); });
			Frame([&] { Input::InjectMouseButton(MouseButton::Left, false); });
		}

		void Tap(KeyCode key)
		{
			Frame([&] { Input::InjectKey(key, true); });
			Frame([&] { Input::InjectKey(key, false); });
		}

		// The first value of each 'changed' raised by 'source' (delivered to it), checking each ends with it.
		Scripting::ScriptValueList ChangesFrom(Entity source) const
		{
			Scripting::ScriptValueList changes;
			for (const Received& event : Events)
			{
				if (event.Name != "changed" || event.Source != source.GetUUID() || event.Target != source.GetUUID())
					continue;
				REQUIRE(event.Values.size() == 2);
				CHECK(event.Values[1] == Scripting::ScriptValue(Scripting::ScriptEntity(source)));
				changes.push_back(event.Values[0]);
			}
			return changes;
		}

		// The names of the recorded events raised by 'source', delivered to that entity itself.
		std::vector<std::string> EventsFrom(Entity source) const
		{
			std::vector<std::string> names;
			for (const Received& event : Events)
			{
				if (event.Source == source.GetUUID() && event.Target == source.GetUUID())
					names.push_back(event.Name);
			}
			return names;
		}
	};

	using Names = std::vector<std::string>;

}

TEST_CASE("A game with no UI sees exactly the input it always did")
{
	UIInputScene ui;
	ui.Canvas.GetComponent<UICanvasComponent>().Visible = false;	// No UI on screen at all
	ui.Frame([] {
		Input::InjectMousePosition(glm::vec2(300.0f, 175.0f));
		Input::InjectKey(KeyCode::W, true);
		Input::InjectKey(KeyCode::Enter, true);
		Input::InjectMouseButton(MouseButton::Left, true);
		Input::InjectGamepadButton(GamepadButton::A, true);
	});
	CHECK(Input::GetCapture() == InputCapture());
	CHECK(Input::IsKeyPressed(KeyCode::W));
	CHECK(Input::IsKeyDown(KeyCode::Enter));
	CHECK(Input::IsMouseButtonPressed(MouseButton::Left));
	CHECK(Input::IsGamepadButtonPressed(GamepadButton::A));
	CHECK(InputMap::IsActionPressed("jump"));
	CHECK(InputMap::IsActionPressed("ui_accept"));
	CHECK_FALSE(ui.SceneRef->UIWantsPointer());
	CHECK_FALSE(ui.SceneRef->UIWantsKeyboard());
	ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, false); });
	CHECK(Input::IsMouseButtonReleased(MouseButton::Left));
	CHECK(ui.Events.empty());
	CHECK_FALSE(ui.SceneRef->GetUIFocused());
}

TEST_CASE("The pointer clicks UI, focuses it, and the game does not see it")
{
	UIInputScene ui;

	SUBCASE("Over a button: hovered, and the press is the UI's")
	{
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 175.0f)); });
		CHECK(ui.SceneRef->GetUIHovered() == ui.Play);
		ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, true); });
		CHECK(ui.SceneRef->UIWantsPointer());
		CHECK_FALSE(Input::IsMouseButtonPressed(MouseButton::Left));
		CHECK_FALSE(Input::IsMouseButtonDown(MouseButton::Left));
		CHECK(Input::IsMouseButtonPressed(MouseButton::Left, InputAccess::Raw));
		CHECK(ui.SceneRef->GetUIPressed() == ui.Play);
		CHECK(ui.SceneRef->GetUIFocused() == ui.Play);
		ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, false); });
		CHECK_FALSE(Input::IsMouseButtonReleased(MouseButton::Left));
		CHECK_FALSE(ui.SceneRef->GetUIPressed());
		CHECK(ui.EventsFrom(ui.Play) == Names { "focused", "clicked" });

		// The click climbs from the button through its parents, in that order.
		std::vector<UUID> targets;
		for (const auto& event : ui.Events)
		{
			if (event.Name == "clicked")
				targets.push_back(event.Target);
		}
		CHECK(targets == std::vector<UUID> { ui.Play.GetUUID(), ui.Panel.GetUUID(), ui.Canvas.GetUUID() });
	}
	SUBCASE("A panel stops the pointer but cannot take focus; text and bare rects let it through")
	{
		ui.Click(glm::vec2(300.0f, 350.0f));	// On the panel, below the buttons
		CHECK(ui.EventsFrom(ui.Panel) == Names { "clicked" });
		CHECK_FALSE(ui.SceneRef->GetUIFocused());

		ui.Panel.RemoveComponent<UIImageComponent>();
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 350.0f)); Input::InjectMouseButton(MouseButton::Left, true); });
		CHECK(Input::IsMouseButtonPressed(MouseButton::Left));
		CHECK_FALSE(ui.SceneRef->GetUIHovered());
	}
	SUBCASE("Pressing on one thing and letting go on another clicks nothing")
	{
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 175.0f)); Input::InjectMouseButton(MouseButton::Left, true); });
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 275.0f)); Input::InjectMouseButton(MouseButton::Left, false); });
		CHECK(ui.EventsFrom(ui.Play) == Names { "focused" });
		CHECK(ui.EventsFrom(ui.Quit).empty());
	}
	SUBCASE("A press that starts in the game stays the game's over the UI")
	{
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(700.0f, 500.0f)); Input::InjectMouseButton(MouseButton::Left, true); });
		CHECK(Input::IsMouseButtonPressed(MouseButton::Left));
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 175.0f)); });
		CHECK(Input::IsMouseButtonDown(MouseButton::Left));
		ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, false); });
		CHECK(Input::IsMouseButtonReleased(MouseButton::Left));
		CHECK(ui.Events.empty());
	}
	SUBCASE("Clicking the game clears focus")
	{
		ui.Click(glm::vec2(300.0f, 175.0f));
		ui.Click(glm::vec2(700.0f, 500.0f));
		CHECK(ui.EventsFrom(ui.Play) == Names { "focused", "clicked", "unfocused" });
	}
	SUBCASE("A rect that is not interactable lets the pointer through, with everything under it")
	{
		ui.Panel.GetComponent<UIRectComponent>().Interactable = false;
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 175.0f)); Input::InjectMouseButton(MouseButton::Left, true); });
		CHECK_FALSE(ui.SceneRef->GetUIHovered());
		CHECK(Input::IsMouseButtonPressed(MouseButton::Left));
		CHECK_FALSE(ui.SceneRef->SetUIFocus(ui.Play));
	}
}

TEST_CASE("Keyboard and gamepad move focus, accept and cancel")
{
	UIInputScene ui;
	// Without focus the arrow keys are the game's.
	ui.Tap(KeyCode::Down);
	CHECK_FALSE(ui.SceneRef->GetUIFocused());

	REQUIRE(ui.SceneRef->SetUIFocus(ui.Play));
	ui.Tap(KeyCode::Down);
	CHECK(ui.SceneRef->GetUIFocused() == ui.Quit);
	ui.Tap(KeyCode::Down);	// Nothing further down: focus stays
	CHECK(ui.SceneRef->GetUIFocused() == ui.Quit);
	ui.Frame([] { Input::InjectGamepadButton(GamepadButton::DPadUp, true); });
	ui.Frame([] { Input::InjectGamepadButton(GamepadButton::DPadUp, false); });
	CHECK(ui.SceneRef->GetUIFocused() == ui.Play);

	// Tab goes round in hierarchy order; Shift+Tab goes back.
	ui.Tap(KeyCode::Tab);
	CHECK(ui.SceneRef->GetUIFocused() == ui.Quit);
	ui.Tap(KeyCode::Tab);
	CHECK(ui.SceneRef->GetUIFocused() == ui.Play);
	ui.Frame([] { Input::InjectKey(KeyCode::LeftShift, true); Input::InjectKey(KeyCode::Tab, true); });
	ui.Frame([] { Input::InjectKey(KeyCode::LeftShift, false); Input::InjectKey(KeyCode::Tab, false); });
	CHECK(ui.SceneRef->GetUIFocused() == ui.Quit);

	ui.Tap(KeyCode::Enter);
	ui.Tap(KeyCode::Escape);
	const Names quit = ui.EventsFrom(ui.Quit);
	REQUIRE(quit.size() >= 3);
	CHECK(Names(quit.end() - 2, quit.end()) == Names { "clicked", "cancelled" });

	// Hiding the focused UI lets focus go.
	ui.Quit.GetComponent<UIRectComponent>().Visible = false;
	ui.Frame();
	CHECK_FALSE(ui.SceneRef->GetUIFocused());
	CHECK(ui.EventsFrom(ui.Quit).back() == "unfocused");

	// Only focusable, shown UI can take focus.
	CHECK_FALSE(ui.SceneRef->SetUIFocus(ui.Panel));
	CHECK_FALSE(ui.SceneRef->SetUIFocus(ui.Quit));
	CHECK(ui.SceneRef->SetUIFocus(Entity()));
}

TEST_CASE("A modal canvas takes every input and keeps focus inside it")
{
	UIInputScene ui;
	REQUIRE(ui.SceneRef->SetUIFocus(ui.Play));

	Entity dialog = ui.SceneRef->CreateEntity("Dialog");
	auto& dialogCanvas = dialog.AddComponent<UICanvasComponent>();
	dialogCanvas.ScaleMode = UIScaleMode::ConstantPixels;
	dialogCanvas.Modal = true;
	Entity yes = ui.AddRect("Yes", dialog, { 600.0f, 500.0f }, { 700.0f, 550.0f });
	yes.GetComponent<UIRectComponent>().Focusable = true;
	yes.AddComponent<UIImageComponent>();

	ui.Frame([] { Input::InjectKey(KeyCode::W, true); Input::InjectGamepadButton(GamepadButton::X, true); });
	// The menu behind the dialog loses focus, and the game gets no keys or buttons.
	CHECK_FALSE(ui.SceneRef->GetUIFocused());
	CHECK(ui.EventsFrom(ui.Play).back() == "unfocused");
	CHECK(ui.SceneRef->UIWantsKeyboard());
	CHECK_FALSE(Input::IsKeyPressed(KeyCode::W));
	CHECK(Input::IsKeyPressed(KeyCode::W, InputAccess::Raw));
	CHECK_FALSE(Input::IsGamepadButtonDown(GamepadButton::X));
	CHECK_FALSE(InputMap::IsActionPressed("move_forward"));
	ui.Frame([] { Input::InjectKey(KeyCode::W, false); Input::InjectGamepadButton(GamepadButton::X, false); });

	// Clicking the menu behind does nothing; the pointer is the dialog's everywhere.
	ui.Click(glm::vec2(300.0f, 175.0f));
	CHECK(ui.EventsFrom(ui.Play) == Names { "focused", "unfocused" });
	CHECK_FALSE(Input::IsMouseButtonReleased(MouseButton::Left));

	// Navigation starts inside the dialog; cancel with nothing focused comes from the dialog itself.
	ui.Tap(KeyCode::Escape);
	CHECK(ui.EventsFrom(dialog) == Names { "cancelled" });
	ui.Tap(KeyCode::Down);
	CHECK(ui.SceneRef->GetUIFocused() == yes);
	CHECK_FALSE(ui.SceneRef->SetUIFocus(ui.Quit));

	// Closing the dialog gives the input back.
	dialogCanvas.Visible = false;
	ui.Frame([] { Input::InjectKey(KeyCode::W, true); });
	CHECK_FALSE(ui.SceneRef->UIWantsKeyboard());
	CHECK(Input::IsKeyPressed(KeyCode::W));
	CHECK_FALSE(ui.SceneRef->GetUIFocused());
}

TEST_CASE("Stopping play gives every input back to the game")
{
	{
		UIInputScene ui;
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 175.0f)); Input::InjectMouseButton(MouseButton::Left, true); });
		CHECK(Input::GetCapture().Pointer);
	}
	CHECK(Input::GetCapture() == InputCapture());
}

TEST_CASE("Layouts and scroll areas place, clip and scroll a scene's UI")
{
	UIInputScene ui;
	// The fixture's buttons would sit among the list's rows; only the rows take focus here.
	ui.Play.GetComponent<UIRectComponent>().Focusable = false;
	ui.Quit.GetComponent<UIRectComponent>().Focusable = false;
	// A scrolling list in the panel: 6 rows of 60 under 10 of padding and spacing, in 300 of height.
	Entity list = ui.AddRect("List", ui.Panel, { 0.0f, 0.0f }, { 400.0f, 300.0f });
	auto& layout = list.AddComponent<UILayoutComponent>();
	layout.Spacing = 10.0f;
	layout.Padding = glm::vec4(10.0f);
	auto& scroll = list.AddComponent<UIScrollComponent>();
	std::vector<Entity> rows;
	for (int i = 0; i < 6; i++)
	{
		Entity row = ui.AddRect(("Row " + std::to_string(i)).c_str(), list, { 0.0f, 0.0f }, { 0.0f, 60.0f });
		auto& rect = row.GetComponent<UIRectComponent>();
		rect.WidthSizing = UISizing::Fill;
		rect.Focusable = true;
		rows.push_back(row);
	}
	ui.Frame();

	// The layout ignores the rows' own anchors and offsets: full width minus padding, stacked.
	const auto rectOf = [](Entity e) { return e.GetComponent<UIRectComponent>().RuntimeRect; };
	CHECK(rectOf(rows[0]).Min == glm::vec2(110.0f, 110.0f));
	CHECK(rectOf(rows[0]).Max == glm::vec2(490.0f, 170.0f));
	CHECK(rectOf(rows[1]).Min.y == doctest::Approx(180.0f));
	// 6 * 60 + 5 * 10 + 2 * 10 = 430 of content in 300.
	CHECK(scroll.RuntimeContentSize.y == doctest::Approx(430.0f));
	CHECK(scroll.RuntimeViewportSize.y == doctest::Approx(300.0f));

	SUBCASE("The wheel scrolls, and the position stays in range")
	{
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 200.0f)); Input::InjectScroll(glm::vec2(0.0f, -1.0f)); });
		CHECK(scroll.ScrollPosition.y == doctest::Approx(60.0f));
		CHECK_FALSE(Input::GetScrollDelta() != glm::vec2(0.0f));	// The game doesn't see the wheel
		ui.Frame();
		CHECK(rectOf(rows[0]).Min.y == doctest::Approx(50.0f));
		ui.Frame([] { Input::InjectScroll(glm::vec2(0.0f, -10.0f)); });
		CHECK(scroll.ScrollPosition.y == doctest::Approx(130.0f));	// 430 - 300
		scroll.ScrollPosition.y = -50.0f;
		ui.Frame();
		CHECK(scroll.ScrollPosition.y == doctest::Approx(0.0f));
	}
	SUBCASE("Scrolled-out rows can't be pointed at")
	{
		scroll.ScrollPosition.y = 130.0f;
		ui.Frame();
		// Row 1 now spans y 50-110, partly above the list, which starts at 100: above it, it is cut away.
		CHECK(rectOf(rows[1]).Min.y == doctest::Approx(50.0f));
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 80.0f)); });
		CHECK_FALSE(ui.SceneRef->GetUIHovered());
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 105.0f)); });
		CHECK(ui.SceneRef->GetUIHovered() == rows[1]);
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 380.0f)); });
		CHECK(ui.SceneRef->GetUIHovered() == rows[5]);
	}
	SUBCASE("Moving focus to a hidden row scrolls it into view")
	{
		REQUIRE(ui.SceneRef->SetUIFocus(rows[0]));
		for (int i = 0; i < 5; i++)
			ui.Tap(KeyCode::Down);
		CHECK(ui.SceneRef->GetUIFocused() == rows[5]);
		CHECK(scroll.ScrollPosition.y == doctest::Approx(130.0f));
		ui.Frame();
		CHECK(rectOf(rows[5]).Max.y <= 400.0f + 0.01f);
		REQUIRE(ui.SceneRef->SetUIFocus(rows[0]));
		CHECK(scroll.ScrollPosition.y == doctest::Approx(0.0f));
	}
	SUBCASE("Hidden children leave the layout")
	{
		rows[0].GetComponent<UIRectComponent>().Visible = false;
		ui.Frame();
		CHECK(rectOf(rows[1]).Min.y == doctest::Approx(110.0f));
	}
	SUBCASE("The editor sees where rects were placed, and which one is under a point")
	{
		const std::optional<Scene::UIRectPlacement> row = ui.SceneRef->GetUIRectPlacement(rows[0]);
		REQUIRE(row);
		CHECK(row->PlacedByLayout);
		CHECK(row->Rect.Min == rectOf(rows[0]).Min);
		CHECK(row->ParentArea.Min == rectOf(list).Min);
		const std::optional<Scene::UIRectPlacement> placedList = ui.SceneRef->GetUIRectPlacement(list);
		REQUIRE(placedList);
		CHECK_FALSE(placedList->PlacedByLayout);
		CHECK(placedList->ParentArea.Min == rectOf(ui.Panel).Min);
		// The front-most rect: a row over the list, the list where no row is, never the canvas.
		CHECK(ui.SceneRef->FindUIRectAt(glm::vec2(300.0f, 120.0f)) == rows[0]);
		CHECK(ui.SceneRef->FindUIRectAt(glm::vec2(300.0f, 105.0f)) == list);
		CHECK_FALSE(ui.SceneRef->FindUIRectAt(glm::vec2(5.0f, 5.0f)));
		rows[1].GetComponent<UIRectComponent>().Visible = false;
		ui.Frame();
		CHECK_FALSE(ui.SceneRef->GetUIRectPlacement(rows[1]));
	}
}

namespace {

	// A tenth of a second of silence as a 16-bit mono WAV file, for the theme's sounds.
	void WriteSilentWav(const std::filesystem::path& path)
	{
		constexpr uint32_t sampleRate = 22050, samples = sampleRate / 10;
		std::vector<uint8_t> file(44 + samples * 2, 0);
		const auto put32 = [&](size_t at, uint32_t value) { std::memcpy(file.data() + at, &value, 4); };
		const auto put16 = [&](size_t at, uint16_t value) { std::memcpy(file.data() + at, &value, 2); };
		std::memcpy(file.data(), "RIFF", 4);
		put32(4, static_cast<uint32_t>(file.size() - 8));
		std::memcpy(file.data() + 8, "WAVEfmt ", 8);
		put32(16, 16);
		put16(20, 1);
		put16(22, 1);
		put32(24, sampleRate);
		put32(28, sampleRate * 2);
		put16(32, 2);
		put16(34, 16);
		std::memcpy(file.data() + 36, "data", 4);
		put32(40, samples * 2);
		std::filesystem::create_directories(path.parent_path());
		REQUIRE(FileSystem::WriteBinaryFile(path, file.data(), file.size()));
	}

}

TEST_CASE("A canvas's theme plays its sounds: a click, a toggle, the pointer onto a widget and keys moving focus")
{
	REQUIRE(AudioEngine::IsInitialized());
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "UIThemeSounds";
	for (const char* name : { "Click", "Toggle", "Hover", "Focus" })
		WriteSilentWav(assets / "Audio" / (std::string(name) + ".wav"));
	std::filesystem::create_directories(assets / "Themes");
	REQUIRE(FileSystem::WriteTextFile(assets / "Themes" / "Loud.btheme", R"({ "Sounds": { "Click": "Audio/Click.wav",
		"Toggle": "Audio/Toggle.wav", "Hover": "Audio/Hover.wav", "Focus": "Audio/Focus.wav", "Volume": 0.5 } })"));
	AssetManager::SetAssetDirectory(assets);

	UIInputScene ui;
	ui.Canvas.GetComponent<UICanvasComponent>().Theme = "Themes/Loud.btheme";
	// A toggle at the panel's bottom left, (150, 315)-(350, 345), and a button after it, (380, 315)-(450, 345):
	// Tab goes from the toggle to the button.
	Entity toggle = ui.AddRect("Music", ui.Panel, { 50.0f, 215.0f }, { 250.0f, 245.0f });
	toggle.AddComponent<UIToggleComponent>();
	Entity button = ui.AddRect("Go", ui.Panel, { 280.0f, 215.0f }, { 350.0f, 245.0f });
	button.AddComponent<UIButtonComponent>();
	ui.Frame();
	uint64_t count = AudioEngine::GetOneShotCount();
	const auto played = [&](const char* sound)
	{
		const bool one = AudioEngine::GetOneShotCount() == count + 1 && AudioEngine::GetLastOneShot() == std::string("Audio/") + sound + ".wav";
		count = AudioEngine::GetOneShotCount();
		return one;
	};
	const auto nothing = [&] { return AudioEngine::GetOneShotCount() == count; };

	// The pointer onto the button: Hover; over the panel (not a widget): nothing.
	ui.Frame([] { Input::InjectMousePosition(glm::vec2(200.0f, 380.0f)); });
	CHECK(nothing());
	ui.Frame([] { Input::InjectMousePosition(glm::vec2(400.0f, 330.0f)); });
	CHECK(played("Hover"));
	ui.Frame();
	CHECK(nothing());	// Still on it: once

	// A click: Click, once for the press and release.
	ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, true); });
	ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, false); });
	CHECK(played("Click"));

	// The toggle: Hover as the pointer arrives, then Toggle for the click, not Click as well.
	ui.Frame([] { Input::InjectMousePosition(glm::vec2(200.0f, 330.0f)); });
	CHECK(played("Hover"));
	ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, true); });
	ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, false); });
	CHECK(played("Toggle"));
	CHECK(toggle.GetComponent<UIToggleComponent>().On);

	// Keys moving the focus: Focus; Enter on a focused button: Click.
	ui.Tap(KeyCode::Tab);
	CHECK(played("Focus"));
	CHECK(ui.SceneRef->GetUIFocused() == button);
	ui.Tap(KeyCode::Enter);
	CHECK(played("Click"));

	// A theme without sounds plays none.
	ui.Canvas.GetComponent<UICanvasComponent>().Theme.clear();
	ui.Frame();
	ui.Click(glm::vec2(400.0f, 330.0f));
	CHECK(nothing());
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("UI widgets: toggles flip, sliders drag and step, dropdowns open and pick")
{
	using Scripting::ScriptValue;
	using Values = Scripting::ScriptValueList;
	UIInputScene ui;
	// Toggle (150, 315)-(450, 345) and slider (150, 355)-(450, 385) in the panel, under the buttons;
	// dropdown (550, 100)-(750, 140) on the canvas, its list (550, 140)-(750, 260) below it.
	Entity toggle = ui.AddRect("Sound", ui.Panel, { 50.0f, 215.0f }, { 350.0f, 245.0f });
	toggle.AddComponent<UIToggleComponent>();
	Entity slider = ui.AddRect("Volume", ui.Panel, { 50.0f, 255.0f }, { 350.0f, 285.0f });
	slider.AddComponent<UISliderComponent>().Step = 0.25f;
	Entity dropdown = ui.AddRect("Quality", ui.Canvas, { 550.0f, 100.0f }, { 750.0f, 140.0f });
	dropdown.AddComponent<UIDropdownComponent>().Options = { "Low", "Medium", "High" };
	dropdown.AddComponent<TextComponent>().Text = "Low";
	ui.Frame();

	SUBCASE("A toggle flips on each click and says so")
	{
		ui.Click(glm::vec2(300.0f, 330.0f));
		CHECK(toggle.GetComponent<UIToggleComponent>().On);
		CHECK(ui.SceneRef->GetUIFocused() == toggle);
		ui.Click(glm::vec2(300.0f, 330.0f));
		CHECK_FALSE(toggle.GetComponent<UIToggleComponent>().On);
		CHECK(ui.ChangesFrom(toggle) == Values { ScriptValue(true), ScriptValue(false) });
		CHECK(ui.EventsFrom(toggle) == Names { "focused", "clicked", "changed", "clicked", "changed" });

		// ui_accept flips the focused toggle too; a toggle that is not interactable ignores everything.
		ui.Tap(KeyCode::Enter);
		CHECK(toggle.GetComponent<UIToggleComponent>().On);
		toggle.GetComponent<UIRectComponent>().Interactable = false;
		ui.Click(glm::vec2(300.0f, 330.0f));
		CHECK(toggle.GetComponent<UIToggleComponent>().On);
	}
	SUBCASE("A slider follows a drag, snapped to its step, even past its ends")
	{
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(150.0f, 370.0f)); Input::InjectMouseButton(MouseButton::Left, true); });
		CHECK(slider.GetComponent<UISliderComponent>().Value == 0.0f);
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(310.0f, 370.0f)); });
		CHECK(slider.GetComponent<UISliderComponent>().Value == 0.5f);
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(700.0f, 500.0f)); });
		CHECK(slider.GetComponent<UISliderComponent>().Value == 1.0f);
		ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, false); });
		// No change, no event: the press at 0 sent nothing.
		CHECK(ui.ChangesFrom(slider) == Values { ScriptValue(0.5), ScriptValue(1.0) });
		CHECK(ui.SceneRef->GetUIFocused() == slider);

		// Focused, left and right move it a step instead of moving focus.
		ui.Tap(KeyCode::Left);
		CHECK(slider.GetComponent<UISliderComponent>().Value == 0.75f);
		CHECK(ui.SceneRef->GetUIFocused() == slider);
		ui.Tap(KeyCode::Right);
		ui.Tap(KeyCode::Right);
		CHECK(slider.GetComponent<UISliderComponent>().Value == 1.0f);
		CHECK(ui.ChangesFrom(slider).size() == 4);
	}
	SUBCASE("A dropdown opens on a click, picks the clicked row, and shows it")
	{
		ui.Click(glm::vec2(650.0f, 120.0f));
		CHECK(ui.SceneRef->UIWantsPointer());
		// The open list takes the click: the panel under the cursor hears nothing.
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(650.0f, 240.0f)); Input::InjectMouseButton(MouseButton::Left, true); });
		CHECK_FALSE(Input::IsMouseButtonPressed(MouseButton::Left));
		ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, false); });
		CHECK(dropdown.GetComponent<UIDropdownComponent>().Selected == 2);
		CHECK(dropdown.GetComponent<TextComponent>().Text == "High");
		CHECK(ui.ChangesFrom(dropdown) == Values { ScriptValue(2.0) });

		// A click outside the list closes it and changes nothing.
		ui.Click(glm::vec2(650.0f, 120.0f));
		ui.Click(glm::vec2(20.0f, 20.0f));
		CHECK(dropdown.GetComponent<UIDropdownComponent>().Selected == 2);
		ui.Click(glm::vec2(650.0f, 160.0f));
		CHECK(dropdown.GetComponent<UIDropdownComponent>().Selected == 2);	// That click only opened it
	}
	SUBCASE("The keyboard opens a focused dropdown, moves through it, and picks or cancels")
	{
		ui.SceneRef->SetUIFocus(dropdown);
		ui.Tap(KeyCode::Enter);
		ui.Tap(KeyCode::Down);
		ui.Tap(KeyCode::Down);
		ui.Tap(KeyCode::Down);	// Stops at the last option
		ui.Tap(KeyCode::Up);
		ui.Tap(KeyCode::Enter);
		CHECK(dropdown.GetComponent<UIDropdownComponent>().Selected == 1);
		CHECK(dropdown.GetComponent<TextComponent>().Text == "Medium");

		// Escape closes it unchanged, and the next keys move focus again.
		ui.Tap(KeyCode::Enter);
		ui.Tap(KeyCode::Down);
		ui.Tap(KeyCode::Escape);
		CHECK(dropdown.GetComponent<UIDropdownComponent>().Selected == 1);
		CHECK(ui.ChangesFrom(dropdown) == Values { ScriptValue(1.0) });
		CHECK(ui.SceneRef->GetUIFocused() == dropdown);
		ui.Tap(KeyCode::Tab);
		CHECK(ui.SceneRef->GetUIFocused() != dropdown);
	}
	SUBCASE("Stopping play closes an open dropdown")
	{
		ui.Click(glm::vec2(650.0f, 120.0f));
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(20.0f, 20.0f)); });
		CHECK(ui.SceneRef->UIWantsPointer());	// Open, the list takes the pointer everywhere
		ui.SceneRef->OnRuntimeStop();
		ui.SceneRef->OnRuntimeStart();
		ui.Frame();
		CHECK_FALSE(ui.SceneRef->UIWantsPointer());
	}
}

TEST_CASE("UI text inputs take typing, edit, select, copy and paste, and submit")
{
	using Scripting::ScriptValue;
	using Values = Scripting::ScriptValueList;
	UIInputScene ui;
	// The field (550, 200)-(750, 240) on the canvas, beside the menu panel.
	Entity field = ui.AddRect("Name", ui.Canvas, { 550.0f, 200.0f }, { 750.0f, 240.0f });
	TextComponent& label = field.AddComponent<TextComponent>();
	label.Text.clear();
	label.Size = 20.0f;
	auto& input = field.AddComponent<UITextInputComponent>();
	input.Placeholder = "Your name";
	ui.Frame();
	const auto value = [&] { return field.GetComponent<TextComponent>().Text; };
	const auto type = [&](const std::string& text) { ui.Frame([&] { Input::InjectText(text); }); };
	const auto chord = [&](KeyCode modifier, KeyCode key)
	{
		ui.Frame([&] { Input::InjectKey(modifier, true); Input::InjectKey(key, true); });
		ui.Frame([&] { Input::InjectKey(modifier, false); Input::InjectKey(key, false); });
	};

	ui.Click(glm::vec2(650.0f, 220.0f));
	REQUIRE(ui.SceneRef->GetUIFocused() == field);

	SUBCASE("Typing goes into the field, not the game, one 'changed' per edit")
	{
		ui.Frame([] { Input::InjectKey(KeyCode::W, true); Input::InjectText("W"); });
		CHECK_FALSE(Input::IsKeyPressed(KeyCode::W));
		CHECK(ui.SceneRef->UIWantsKeyboard());
		ui.Frame([] { Input::InjectKey(KeyCode::W, false); });
		type("ill \xC3\xA9");
		CHECK(value() == "Will \xC3\xA9");
		CHECK(ui.ChangesFrom(field) == Values { ScriptValue(std::string("W")), ScriptValue(std::string("Will \xC3\xA9")) });

		// Left moves the caret instead of focus; Backspace erases before it.
		ui.Tap(KeyCode::Left);
		CHECK(ui.SceneRef->GetUIFocused() == field);
		ui.Tap(KeyCode::Backspace);
		CHECK(value() == "Will\xC3\xA9");
		type("!");
		CHECK(value() == "Will!\xC3\xA9");
	}
	SUBCASE("Shift selects, typing replaces the selection, Ctrl moves by words")
	{
		type("hello brave world");
		ui.Frame([] { Input::InjectKey(KeyCode::LeftControl, true); Input::InjectKey(KeyCode::Left, true); });
		ui.Frame([] { Input::InjectKey(KeyCode::Left, false); Input::InjectKey(KeyCode::LeftShift, true); });
		ui.Tap(KeyCode::Left);		// Ctrl and Shift held: select "brave "
		ui.Tap(KeyCode::Left);
		ui.Frame([] { Input::InjectKey(KeyCode::LeftControl, false); Input::InjectKey(KeyCode::LeftShift, false); });
		CHECK(input.RuntimeSelection.Begin() == 0);
		CHECK(input.RuntimeSelection.End() == 12);
		type("bold ");
		CHECK(value() == "bold world");
		ui.Tap(KeyCode::Home);
		type("[");
		ui.Tap(KeyCode::End);
		type("]");
		CHECK(value() == "[bold world]");
	}
	SUBCASE("Ctrl+A, C, X and V use the clipboard")
	{
		Input::SetClipboardHandlers(nullptr, nullptr);
		type("copy me");
		chord(KeyCode::LeftControl, KeyCode::A);
		chord(KeyCode::LeftControl, KeyCode::C);
		CHECK(Input::GetClipboardText() == "copy me");
		chord(KeyCode::LeftControl, KeyCode::X);
		CHECK(value().empty());
		chord(KeyCode::LeftControl, KeyCode::V);
		chord(KeyCode::LeftControl, KeyCode::V);
		CHECK(value() == "copy mecopy me");

		// A password shows bullets and can't be copied out; pasting into one still works.
		input.Password = true;
		Input::SetClipboardText("secret");
		chord(KeyCode::LeftControl, KeyCode::A);
		chord(KeyCode::LeftControl, KeyCode::C);
		CHECK(Input::GetClipboardText() == "secret");
		chord(KeyCode::LeftControl, KeyCode::V);
		CHECK(value() == "secret");
	}
	SUBCASE("Enter submits, Escape leaves, and max_length stops typing")
	{
		input.MaxLength = 5;
		type("abcdefg");
		CHECK(value() == "abcde");
		ui.Tap(KeyCode::Enter);
		CHECK(ui.EventsFrom(field) == Names { "focused", "clicked", "changed", "submitted" });
		CHECK(ui.SceneRef->GetUIFocused() == field);
		ui.Tap(KeyCode::Escape);
		CHECK_FALSE(ui.SceneRef->GetUIFocused());
		CHECK(ui.EventsFrom(field) == Names { "focused", "clicked", "changed", "submitted", "cancelled", "unfocused" });
		// Unfocused, typing reaches the game again.
		ui.Frame([] { Input::InjectKey(KeyCode::W, true); Input::InjectText("w"); });
		CHECK(Input::IsKeyPressed(KeyCode::W));
		CHECK(value() == "abcde");
	}
	SUBCASE("Multi-line: Enter breaks the line, Ctrl+Enter submits, up and down move the caret")
	{
		input.MultiLine = true;
		type("abc");
		ui.Tap(KeyCode::Enter);
		type("abc");
		CHECK(value() == "abc\nabc");
		ui.Tap(KeyCode::Left);
		CHECK(input.RuntimeSelection.Caret == 6);
		ui.Tap(KeyCode::Up);
		CHECK(ui.SceneRef->GetUIFocused() == field);
		CHECK(input.RuntimeSelection.Caret == 2);		// Above the caret: between "b" and "c" on the first line
		ui.Tap(KeyCode::Down);
		CHECK(input.RuntimeSelection.Caret == 6);
		ui.Tap(KeyCode::Down);						// Past the last line: to the end
		CHECK(input.RuntimeSelection.Caret == 7);
		chord(KeyCode::LeftControl, KeyCode::Enter);
		CHECK(ui.EventsFrom(field).back() == "submitted");
		CHECK(value() == "abc\nabc");
	}
	SUBCASE("Multi-line: long lines wrap at the field's width, and the caret follows the rows")
	{
		input.MultiLine = true;
		type("one two three four five six seven eight nine ten");
		const size_t rows = input.RuntimeView.Rows.size();
		CHECK(rows > 1);								// 200 pixels at 20 pixels per em can't hold it
		CHECK(input.RuntimeScroll.x == 0.0f);			// Wrapped, so nothing scrolls sideways
		ui.Tap(KeyCode::Up);
		CHECK(input.RuntimeSelection.Caret < value().size());	// Up a row inside the same line
		CHECK(input.RuntimeSelection.Caret > 0);
		// The rows are kept, and made again when the text changes from elsewhere.
		label.Text = "short";
		input.RuntimeSelection = {};
		type("!");										// Moves the caret, so the field is looked at again
		CHECK(value() == "!short");
		CHECK(input.RuntimeView.Display == "!short");
		CHECK(input.RuntimeView.Rows.size() == 1);
	}
	SUBCASE("Multi-line: a long text is wrapped once, not again while it stays the same")
	{
		// MCAudit's B-6: 20,000 characters re-wrapped every frame cost about 50 ms on lavapipe.
		input.MultiLine = true;
		std::string text;
		while (text.size() < 20000)
			text += "the quick brown fox jumps over the lazy dog ";
		label.Text = text;
		ui.Tap(KeyCode::End);
		REQUIRE(input.RuntimeView.Valid);
		CHECK(input.RuntimeView.Rows.size() > 100);
		// A new layout is made before the old one is freed, so a rebuild always moves the quads.
		const TextGlyphQuad* quads = input.RuntimeView.Layout.Quads.data();
		ui.Tap(KeyCode::Left);
		ui.Tap(KeyCode::Up);
		ui.Frame();
		CHECK(input.RuntimeView.Layout.Quads.data() == quads);
		type("!");
		CHECK(input.RuntimeView.Layout.Quads.data() != quads);
		CHECK(input.RuntimeView.Display.size() == text.size() + 1);
	}
	SUBCASE("A press places the caret, and a drag selects")
	{
		type("abcdef");
		// The text starts at the field's left margin; a press left of it lands before the first letter.
		ui.Click(glm::vec2(555.0f, 220.0f));
		CHECK(input.RuntimeSelection.Caret == 0);
		type("<");
		CHECK(value() == "<abcdef");
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(555.0f, 220.0f)); Input::InjectMouseButton(MouseButton::Left, true); });
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(745.0f, 220.0f)); });
		ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, false); });
		CHECK(input.RuntimeSelection.Begin() == 0);
		CHECK(input.RuntimeSelection.End() == 7);
	}
}

TEST_CASE("Editing a rect on screen: offsets for a place, anchor presets, drags, handles and snapping")
{
	const UIRectangle parent { { 100.0f, 50.0f }, { 1100.0f, 650.0f } };	// 1000 x 600
	const float scale = 2.0f;

	// Offsets for a screen place resolve back to it, whatever the anchors.
	const UIRectangle place { { 300.0f, 150.0f }, { 500.0f, 250.0f } };
	for (int i = 0; i < UIAnchorPresetCount; i++)
	{
		glm::vec2 anchorMin, anchorMax, offsetMin, offsetMax;
		GetUIAnchorPreset(static_cast<UIAnchorPreset>(i), anchorMin, anchorMax);
		ComputeUIOffsetsFor(place, anchorMin, anchorMax, parent, scale, offsetMin, offsetMax);
		const UIRectangle back = ResolveUIRect(anchorMin, anchorMax, offsetMin, offsetMax, parent, scale);
		INFO(UIAnchorPresetToString(static_cast<UIAnchorPreset>(i)));
		CHECK(back.Min.x == doctest::Approx(place.Min.x));
		CHECK(back.Min.y == doctest::Approx(place.Min.y));
		CHECK(back.Max.x == doctest::Approx(place.Max.x));
		CHECK(back.Max.y == doctest::Approx(place.Max.y));
	}
	glm::vec2 anchorMin, anchorMax;
	GetUIAnchorPreset(UIAnchorPreset::BottomRight, anchorMin, anchorMax);
	CHECK(anchorMin == glm::vec2(1.0f));
	CHECK(anchorMax == glm::vec2(1.0f));
	GetUIAnchorPreset(UIAnchorPreset::MiddleWide, anchorMin, anchorMax);
	CHECK(anchorMin == glm::vec2(0.0f, 0.5f));
	CHECK(anchorMax == glm::vec2(1.0f, 0.5f));
	CHECK(std::string(UIAnchorPresetToString(UIAnchorPreset::Full)) == "Full Rect");

	// Snapping to a preset: point axes keep the size and pivot on the point; stretching axes fill.
	glm::vec2 pivot;
	const UIRectangle topRight = GetUIAnchorPresetRect(UIAnchorPreset::TopRight, place, parent, glm::vec2(0.5f), pivot);
	CHECK(pivot == glm::vec2(1.0f, 0.0f));
	CHECK(topRight.Min == glm::vec2(900.0f, 50.0f));
	CHECK(topRight.Max == glm::vec2(1100.0f, 150.0f));
	const UIRectangle bottomWide = GetUIAnchorPresetRect(UIAnchorPreset::BottomWide, place, parent, glm::vec2(0.25f), pivot);
	CHECK(pivot == glm::vec2(0.25f, 1.0f));
	CHECK(bottomWide.Min == glm::vec2(100.0f, 550.0f));
	CHECK(bottomWide.Max == glm::vec2(1100.0f, 650.0f));
	const UIRectangle full = GetUIAnchorPresetRect(UIAnchorPreset::Full, place, parent, glm::vec2(0.5f), pivot);
	CHECK(full.Min == parent.Min);
	CHECK(full.Max == parent.Max);
	CHECK(pivot == glm::vec2(0.5f));
	const UIRectangle center = GetUIAnchorPresetRect(UIAnchorPreset::Center, place, parent, glm::vec2(0.0f), pivot);
	CHECK(center.Min == glm::vec2(500.0f, 300.0f));
	CHECK(center.GetSize() == place.GetSize());

	// Drags: a move keeps the size; edges and corners resize, but never past each other.
	const UIRectangle moved = DragUIRect(place, UIRectHandle::Move, { 10.0f, -20.0f }, 4.0f);
	CHECK(moved.Min == glm::vec2(310.0f, 130.0f));
	CHECK(moved.GetSize() == place.GetSize());
	const UIRectangle corner = DragUIRect(place, UIRectHandle::BottomRight, { 50.0f, 25.0f }, 4.0f);
	CHECK(corner.Min == place.Min);
	CHECK(corner.Max == glm::vec2(550.0f, 275.0f));
	const UIRectangle squashed = DragUIRect(place, UIRectHandle::Left, { 500.0f, 0.0f }, 4.0f);
	CHECK(squashed.Min.x == 496.0f);
	CHECK(squashed.Max.x == 500.0f);

	// Handles: corners and edges within reach, inside is a move, outside nothing.
	CHECK(FindUIRectHandle(place, { 302.0f, 151.0f }, 6.0f) == UIRectHandle::TopLeft);
	CHECK(FindUIRectHandle(place, { 400.0f, 249.0f }, 6.0f) == UIRectHandle::Bottom);
	CHECK(FindUIRectHandle(place, { 504.0f, 200.0f }, 6.0f) == UIRectHandle::Right);
	CHECK(FindUIRectHandle(place, { 400.0f, 200.0f }, 6.0f) == UIRectHandle::Move);
	CHECK(FindUIRectHandle(place, { 600.0f, 200.0f }, 6.0f) == UIRectHandle::None);
	// A rect smaller than the reach still gives the nearer edge, not always the left one.
	const UIRectangle tiny { { 0.0f, 0.0f }, { 4.0f, 4.0f } };
	CHECK(FindUIRectHandle(tiny, { 4.5f, 2.0f }, 6.0f) == UIRectHandle::Right);

	// Snapping rounds only what the drag moved; a move keeps the size.
	glm::vec2 offsetMin { 13.0f, 7.0f }, offsetMax { 113.0f, 57.0f };
	SnapUIOffsets(UIRectHandle::Move, offsetMin, offsetMax, 8.0f);
	CHECK(offsetMin == glm::vec2(16.0f, 8.0f));
	CHECK(offsetMax == glm::vec2(116.0f, 58.0f));
	SnapUIOffsets(UIRectHandle::Right, offsetMin, offsetMax, 8.0f);
	CHECK(offsetMin == glm::vec2(16.0f, 8.0f));
	CHECK(offsetMax == glm::vec2(120.0f, 58.0f));
}

namespace {

	// A theme with styled text, a short tooltip delay and a blue accent, as an asset of its own.
	std::string WriteStyledTheme()
	{
		const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "UIThemeStyles";
		REQUIRE(FileSystem::WriteTextFile(assets / "Themes" / "Styled.btheme", R"({
			"Accent": "#0000FF",
			"TooltipDelay": 0.15,
			"TextStyles": { "Title": { "Size": 60, "Color": "#FF0000", "Font": "Fonts/Missing.ttf" }, "Caption": { "Size": 18 } }
		})"));
		AssetManager::SetAssetDirectory(assets);
		AssetManager::Invalidate("Themes/Styled.btheme");
		return "Themes/Styled.btheme";
	}

	bool NearColor(const glm::vec4& a, const glm::vec4& b)
	{
		return glm::all(glm::lessThan(glm::abs(a - b), glm::vec4(0.01f)));
	}

}

TEST_CASE("Styled screen text takes its size, font and color from its canvas's theme")
{
	const std::string themePath = WriteStyledTheme();
	UIInputScene ui;
	ui.Canvas.GetComponent<UICanvasComponent>().Theme = themePath;
	Entity title = ui.AddRect("Title", ui.Panel, { 0.0f, 0.0f }, { 400.0f, 80.0f });
	auto& text = title.AddComponent<TextComponent>();
	text.Text = "Main Menu";
	text.Size = 10.0f;
	text.FontPath = "Fonts/Own.ttf";
	text.Style = UITextStyleKind::Title;
	ui.Frame();
	CHECK(text.GetDrawnSize() == 60.0f);
	CHECK(text.GetDrawnFontPath() == "Fonts/Missing.ttf");
	CHECK(NearColor(text.RuntimeStyleColor, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)));
	// What it measures follows the style's size: a 60 size line is far taller than a 10 one.
	CHECK(Scene::MeasureTextSize(text).y > 50.0f);

	SUBCASE("Without a style the text keeps its own size and font")
	{
		text.Style = UITextStyleKind::None;
		ui.Frame();
		CHECK(text.GetDrawnSize() == 10.0f);
		CHECK(text.GetDrawnFontPath() == "Fonts/Own.ttf");
	}
	SUBCASE("A canvas with the built-in theme gives the built-in sizes")
	{
		ui.Canvas.GetComponent<UICanvasComponent>().Theme.clear();
		ui.Frame();
		CHECK(text.GetDrawnSize() == 48.0f);
		CHECK(text.GetDrawnFontPath().empty());
	}
	SUBCASE("Hidden text, or text that leaves the canvas, goes back to its own")
	{
		ui.Canvas.GetComponent<UICanvasComponent>().Visible = false;
		ui.Frame();
		CHECK(text.GetDrawnSize() == 10.0f);
	}
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("A tooltip shows once the pointer rests on its UI, and a press or leaving hides it")
{
	const std::string themePath = WriteStyledTheme();
	UIInputScene ui;
	ui.Canvas.GetComponent<UICanvasComponent>().Theme = themePath;
	ui.Play.GetComponent<UIRectComponent>().Tooltip = "Start a new game";
	ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 175.0f)); });
	CHECK_FALSE(ui.SceneRef->GetShownUITooltip());	// Not yet: the delay is 0.15 seconds
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	ui.Frame();
	CHECK(ui.SceneRef->GetShownUITooltip() == ui.Play.GetUUID());

	SUBCASE("A press hides it until the pointer goes to other UI and back")
	{
		ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, true); });
		CHECK_FALSE(ui.SceneRef->GetShownUITooltip());
		ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, false); });
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		ui.Frame();
		CHECK_FALSE(ui.SceneRef->GetShownUITooltip());
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 275.0f)); });
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 175.0f)); });
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		ui.Frame();
		CHECK(ui.SceneRef->GetShownUITooltip() == ui.Play.GetUUID());
	}
	SUBCASE("UI with no tooltip in front of it hides it, and disabled UI still has one")
	{
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(300.0f, 275.0f)); });	// Quit: no tooltip
		CHECK_FALSE(ui.SceneRef->GetShownUITooltip());
		auto& quit = ui.Quit.GetComponent<UIRectComponent>();
		quit.Tooltip = "Saves first";
		quit.Interactable = false;
		ui.Frame();
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		ui.Frame();
		CHECK(ui.SceneRef->GetShownUITooltip() == ui.Quit.GetUUID());
	}
	SUBCASE("Stopping play hides it")
	{
		ui.SceneRef->OnRuntimeStop();
		CHECK_FALSE(ui.SceneRef->GetShownUITooltip());
		ui.SceneRef->OnRuntimeStart();
	}
	SUBCASE("The panel stops the pointer, so a tooltip on UI behind it doesn't show")
	{
		// A rect behind the panel (an earlier sibling of it on the canvas), under the pointer.
		Entity behind = ui.AddRect("Behind", ui.Canvas, { 0.0f, 0.0f }, { 800.0f, 600.0f });
		behind.GetComponent<UIRectComponent>().Tooltip = "Hidden";
		ui.SceneRef->SetSiblingIndex(behind, 0);
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(150.0f, 380.0f)); });	// On the panel, off both buttons
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		ui.Frame();
		CHECK_FALSE(ui.SceneRef->GetShownUITooltip());
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(50.0f, 50.0f)); });	// Off the panel
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		ui.Frame();
		CHECK(ui.SceneRef->GetShownUITooltip() == behind.GetUUID());
	}
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("The game's UI theme draws every canvas without its own, and scripts switch it with a fade")
{
	const std::string themePath = WriteStyledTheme();
	Scene::ResetGameUITheme();
	UIInputScene ui;
	CHECK(Scene::GetGameUITheme().empty());
	const glm::vec4 orange = GetDefaultUITheme().Accent, blue(0.0f, 0.0f, 1.0f, 1.0f);
	CHECK(NearColor(ui.SceneRef->GetUIThemeFor(ui.Play)->Accent, orange));

	Scene::SetGameUITheme(themePath, 1.0f);
	CHECK(Scene::GetGameUITheme() == themePath);
	for (int i = 0; i < 30; i++)
		ui.Frame();
	CHECK(NearColor(ui.SceneRef->GetUIThemeFor(ui.Play)->Accent, glm::mix(orange, blue, 0.5f)));
	for (int i = 0; i < 31; i++)
		ui.Frame();
	CHECK(NearColor(ui.SceneRef->GetUIThemeFor(ui.Play)->Accent, blue));
	CHECK(ui.SceneRef->GetUIThemeFor(ui.Play).get() == AssetManager::GetUITheme(themePath).get());

	SUBCASE("A canvas with a theme of its own keeps it")
	{
		ui.Canvas.GetComponent<UICanvasComponent>().Theme = c_DefaultUIThemePath;
		ui.Frame();
		CHECK(NearColor(ui.SceneRef->GetUIThemeFor(ui.Play)->Accent, orange));
	}
	SUBCASE("No fade switches at once, even during a fade")
	{
		Scene::SetGameUITheme("", 2.0f);
		ui.Frame();
		Scene::SetGameUITheme(themePath);
		CHECK(NearColor(ui.SceneRef->GetUIThemeFor(ui.Play)->Accent, blue));
	}
	SUBCASE("A new play starts from the project's theme again")
	{
		Scene::ResetGameUITheme();
		CHECK(Scene::GetGameUITheme().empty());
		CHECK(NearColor(ui.SceneRef->GetUIThemeFor(ui.Play)->Accent, orange));
	}
	Scene::ResetGameUITheme();
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Clicking a link in rich screen text sends 'link clicked' with its target")
{
	UIInputScene ui;
	Entity label = ui.AddRect("Label", ui.Panel, { 50.0f, 220.0f }, { 390.0f, 250.0f });
	auto& text = label.AddComponent<TextComponent>();
	text.Rich = true;
	text.Text = "Go to [url=shop]the shop[/url] now";
	text.Size = 20.0f;
	text.Alignment = TextAlignment::Left;
	text.VerticalAlignment = TextVerticalAlignment::Top;
	const glm::vec2 origin(150.0f, 320.0f);

	ui.Frame([] { Input::InjectMousePosition(glm::vec2(10.0f, 10.0f)); });
	REQUIRE(text.RuntimeRichLayout.LinkAreas.size() == 1);
	const RichTextLinkArea area = text.RuntimeRichLayout.LinkAreas[0];
	const glm::vec2 onLink = origin + (area.Min + area.Max) * 0.5f;

	SUBCASE("On the link: the press is the UI's, and letting go there clicks it")
	{
		ui.Frame([&] { Input::InjectMousePosition(onLink); Input::InjectMouseButton(MouseButton::Left, true); });
		CHECK(ui.SceneRef->UIWantsPointer());
		CHECK_FALSE(Input::IsMouseButtonPressed(MouseButton::Left));
		ui.Frame([] { Input::InjectMouseButton(MouseButton::Left, false); });
		std::vector<UUID> targets;
		for (const auto& event : ui.Events)
		{
			if (event.Name != "link clicked")
				continue;
			REQUIRE(event.Values.size() == 2);
			CHECK(event.Values[0] == Scripting::ScriptValue(std::string("shop")));
			CHECK(event.Values[1] == Scripting::ScriptValue(Scripting::ScriptEntity(label)));
			CHECK(event.Source == label.GetUUID());
			targets.push_back(event.Target);
		}
		// It climbs from the text through its parents, like 'clicked'.
		CHECK(targets == std::vector<UUID> { label.GetUUID(), ui.Panel.GetUUID(), ui.Canvas.GetUUID() });
	}
	SUBCASE("Beside the link, or letting go off it, clicks no link")
	{
		ui.Click(origin + glm::vec2(area.Min.x * 0.5f, (area.Min.y + area.Max.y) * 0.5f));
		ui.Frame([&] { Input::InjectMousePosition(onLink); Input::InjectMouseButton(MouseButton::Left, true); });
		ui.Frame([] { Input::InjectMousePosition(glm::vec2(700.0f, 500.0f)); Input::InjectMouseButton(MouseButton::Left, false); });
		for (const auto& event : ui.Events)
			CHECK(event.Name != "link clicked");
	}
	SUBCASE("A link under a button in front of it can't be clicked")
	{
		Entity cover = ui.AddRect("Cover", ui.Canvas, origin - glm::vec2(10.0f), origin + glm::vec2(400.0f, 40.0f));
		cover.GetComponent<UIRectComponent>().Focusable = true;
		ui.Click(onLink);
		CHECK(ui.EventsFrom(cover) == Names { "focused", "clicked" });
		for (const auto& event : ui.Events)
			CHECK(event.Name != "link clicked");
	}
	SUBCASE("A link that typing hasn't reached yet can't be clicked")
	{
		text.VisibleCharacters = 6;	// "Go to " shows; the link starts at the 7th character
		ui.Click(onLink);
		for (const auto& event : ui.Events)
			CHECK(event.Name != "link clicked");
		text.VisibleCharacters = 7;
		ui.Click(onLink);
		CHECK(std::count_if(ui.Events.begin(), ui.Events.end(), [](const auto& event) { return event.Name == "link clicked"; }) == 3);
	}
	SUBCASE("Plain text doesn't read the tags, so it has no links")
	{
		text.Rich = false;
		ui.Click(onLink);
		CHECK(ui.EventsFrom(ui.Panel) == Names { "clicked" });
		for (const auto& event : ui.Events)
			CHECK(event.Name != "link clicked");
	}
}

TEST_CASE("Text types itself out at its typing speed, then says 'typed'")
{
	UIInputScene ui;
	Entity label = ui.AddRect("Dialog", ui.Panel, { 50.0f, 220.0f }, { 390.0f, 250.0f });
	auto& text = label.AddComponent<TextComponent>();
	text.Rich = true;
	text.Text = "[b]Hi[/b] there";	// 8 characters
	text.VisibleCharacters = 0;
	text.TypingSpeed = 30.0f;	// One every other frame at 60 frames a second

	CHECK(ui.SceneRef->GetTextCharacterCount(text) == 8);
	// Turning Rich Text off and on alone reads the same words again: the tags count, then don't.
	text.Rich = false;
	CHECK(ui.SceneRef->GetTextCharacterCount(text) == 15);
	text.Rich = true;
	CHECK(ui.SceneRef->GetTextCharacterCount(text) == 8);
	ui.Frame();
	CHECK(text.VisibleCharacters == 0);
	ui.Frame();
	CHECK(text.VisibleCharacters == 1);
	for (int frame = 0; frame < 12; frame++)
		ui.Frame();
	CHECK(text.VisibleCharacters == 7);
	CHECK(ui.EventsFrom(label).empty());
	ui.Frame();
	ui.Frame();
	CHECK(text.VisibleCharacters == -1);
	CHECK(ui.EventsFrom(label) == Names { "typed" });
	for (int frame = 0; frame < 10; frame++)
		ui.Frame();
	CHECK(ui.EventsFrom(label) == Names { "typed" });

	SUBCASE("A script setting the count types on from there")
	{
		text.VisibleCharacters = 6;
		ui.Frame();
		ui.Frame();
		CHECK(text.VisibleCharacters == 7);
	}
	SUBCASE("Without a typing speed, the count stays where it's set")
	{
		text.TypingSpeed = 0.0f;
		text.VisibleCharacters = 2;
		for (int frame = 0; frame < 10; frame++)
			ui.Frame();
		CHECK(text.VisibleCharacters == 2);
	}
}

TEST_CASE("The player's text size grows screen text and the layouts around it")
{
	UIInputScene ui;
	struct Reset { ~Reset() { Accessibility::EndPlay({}); } } reset;
	// A list of two wrapped labels in a vertical layout, and a button placed by its own anchors.
	Entity list = ui.AddRect("List", ui.Canvas, { 500.0f, 50.0f }, { 780.0f, 150.0f });
	auto& layout = list.AddComponent<UILayoutComponent>();
	layout.Direction = UILayoutDirection::Vertical;
	layout.Spacing = 0.0f;
	Entity rows[2];
	for (int i = 0; i < 2; i++)
	{
		rows[i] = ui.AddRect(i == 0 ? "First" : "Second", list, { 0.0f, 0.0f }, { 280.0f, 30.0f });
		auto& text = rows[i].AddComponent<TextComponent>();
		text.Text = "Words that wrap onto more lines";
		text.Size = 20.0f;
		text.Wrap = true;
	}
	Entity button = ui.AddRect("Button", ui.Canvas, { 500.0f, 400.0f }, { 640.0f, 440.0f });
	auto& label = button.AddComponent<TextComponent>();
	label.Text = "Continue";
	label.Size = 20.0f;
	label.Wrap = true;		// One word: it grows wide rather than breaking

	// A panel with no layout around a label: it grows with what's inside it.
	Entity box = ui.AddRect("Box", ui.Canvas, { 500.0f, 300.0f }, { 700.0f, 360.0f });
	Entity inside = ui.AddRect("Inside", box, { 10.0f, 10.0f }, { 190.0f, 50.0f });
	auto& insideText = inside.AddComponent<TextComponent>();
	insideText.Text = "Inside";
	insideText.Size = 20.0f;
	insideText.Wrap = false;

	ui.Frame();
	const UIRectangle second = rows[1].GetComponent<UIRectComponent>().RuntimeRect;
	const UIRectangle boxRect = box.GetComponent<UIRectComponent>().RuntimeRect;
	const UIRectangle buttonRect = button.GetComponent<UIRectComponent>().RuntimeRect;
	CHECK(second.Min.y == doctest::Approx(80.0f));
	CHECK(buttonRect.GetSize() == glm::vec2(140.0f, 40.0f));

	AccessibilitySettings big;
	big.TextScale = 2.0f;
	Accessibility::Set(big);
	ui.Frame();
	ui.Frame();
	const UIRectangle firstBig = rows[0].GetComponent<UIRectComponent>().RuntimeRect;
	const UIRectangle secondBig = rows[1].GetComponent<UIRectComponent>().RuntimeRect;
	const UIRectangle buttonBig = button.GetComponent<UIRectComponent>().RuntimeRect;
	// The first row is taller (its text wraps onto more lines at double size), so the second moves down.
	CHECK(firstBig.GetSize().y > 60.0f);
	CHECK(firstBig.GetSize().x == doctest::Approx(280.0f));
	CHECK(secondBig.Min.y == doctest::Approx(firstBig.Max.y));
	// The button grows right and down with its one word, and keeps its corner.
	CHECK(buttonBig.Min == buttonRect.Min);
	CHECK(buttonBig.GetSize().x > buttonRect.GetSize().x);
	CHECK(buttonBig.GetSize().y > buttonRect.GetSize().y);
	const UIRectangle boxBig = box.GetComponent<UIRectComponent>().RuntimeRect;
	const UIRectangle insideBig = inside.GetComponent<UIRectComponent>().RuntimeRect;
	CHECK(boxBig.GetSize().y > boxRect.GetSize().y);
	CHECK(insideBig.Max.y <= boxBig.Max.y + 0.5f);
	CHECK(boxBig.GetSize().y - boxRect.GetSize().y == doctest::Approx(insideBig.GetSize().y - 40.0f));

	// Back at normal size, everything is as it was.
	Accessibility::Set({});
	ui.Frame();
	CHECK(rows[1].GetComponent<UIRectComponent>().RuntimeRect.Min.y == doctest::Approx(80.0f));
	CHECK(button.GetComponent<UIRectComponent>().RuntimeRect.GetSize() == glm::vec2(140.0f, 40.0f));
}

TEST_CASE("A binding button rebinds its action to the next input pressed, saves it for the player, and can reset")
{
	UIInputScene ui;
	const std::filesystem::path file = BellowsTests::GetTestOutputDirectory() / "PlayerControls" / "Settings" / "Controls.json";
	std::error_code error;
	std::filesystem::remove_all(file.parent_path().parent_path(), error);
	const InputActionMap project = InputMap::GetActions();
	REQUIRE(InputMap::HasAction("jump"));
	PlayerControls::BeginPlay(project, file);
	struct Reset { InputActionMap Project; ~Reset() { PlayerControls::EndPlay(Project); } } reset { project };

	// The Quit button becomes the jump's keyboard binding.
	auto& binding = ui.Quit.AddComponent<UIBindingComponent>();
	binding.Action = "jump";
	binding.Kind = UIBindingKind::Keyboard;
	CHECK(PlayerControls::GetBinding("jump", PlayerControls::Side::Keyboard) == InputBinding::Key(KeyCode::Space));

	ui.Click(glm::vec2(300.0f, 275.0f));
	CHECK(binding.RuntimeListening);
	CHECK(ui.SceneRef->IsUIBindingListening());
	// While it waits, keys are the UI's: the game doesn't see them, and a gamepad button is passed over.
	ui.Frame([] { Input::InjectGamepadButton(GamepadButton::Y, true); });
	CHECK(binding.RuntimeListening);
	ui.Frame([] { Input::InjectGamepadButton(GamepadButton::Y, false); Input::InjectKey(KeyCode::E, true); });
	CHECK_FALSE(Input::IsKeyPressed(KeyCode::E));
	CHECK_FALSE(binding.RuntimeListening);
	CHECK(PlayerControls::GetBinding("jump", PlayerControls::Side::Keyboard) == InputBinding::Key(KeyCode::E));
	// The gamepad side is untouched.
	CHECK(PlayerControls::GetBinding("jump", PlayerControls::Side::Gamepad) == InputBinding::Gamepad(GamepadButton::A));
	// E was interact's: it moved to jump.
	CHECK_FALSE(PlayerControls::GetBinding("interact", PlayerControls::Side::Keyboard).has_value());
	bool rebound = false;
	for (const auto& event : ui.Events)
	{
		if (event.Name == "rebound" && event.Source == ui.Quit.GetUUID() && event.Target == ui.Quit.GetUUID())
		{
			rebound = true;
			REQUIRE(event.Values.size() == 2);
			CHECK(event.Values[0] == Scripting::ScriptValue(std::string("Key:E")));
		}
	}
	CHECK(rebound);
	ui.Frame([] { Input::InjectKey(KeyCode::E, false); });
	// Saved for the player: the next play starts with it.
	REQUIRE(std::filesystem::exists(file));
	PlayerControls::EndPlay(project);
	CHECK(PlayerControls::GetBinding("jump", PlayerControls::Side::Keyboard) == InputBinding::Key(KeyCode::Space));
	PlayerControls::BeginPlay(project, file);
	CHECK(PlayerControls::GetBinding("jump", PlayerControls::Side::Keyboard) == InputBinding::Key(KeyCode::E));

	SUBCASE("Esc gives up and keeps the binding")
	{
		ui.Events.clear();
		REQUIRE(ui.SceneRef->StartUIBindingListen(ui.Quit));
		ui.Frame([] { Input::InjectKey(KeyCode::Escape, true); });
		CHECK_FALSE(binding.RuntimeListening);
		CHECK(PlayerControls::GetBinding("jump", PlayerControls::Side::Keyboard) == InputBinding::Key(KeyCode::E));
		CHECK(ui.EventsFrom(ui.Quit) == Names { "cancelled" });
	}
	SUBCASE("An input another action had moves here, and that action loses it")
	{
		REQUIRE(InputMap::HasAction("interact"));
		std::string taken;
		CHECK(PlayerControls::Rebind("jump", InputBinding::Key(KeyCode::W), &taken));
		CHECK(PlayerControls::GetBinding("jump", PlayerControls::Side::Keyboard) == InputBinding::Key(KeyCode::W));
		const std::vector<InputBinding>& forward = InputMap::GetActions().at("move_forward");
		CHECK(std::find(forward.begin(), forward.end(), InputBinding::Key(KeyCode::W)) == forward.end());
		CHECK(taken == "move_forward");
		// The UI's own actions keep theirs: Enter still accepts in menus.
		CHECK(PlayerControls::Rebind("interact", InputBinding::Key(KeyCode::Enter), &taken));
		CHECK(taken.empty());
		const std::vector<InputBinding>& accept = InputMap::GetActions().at("ui_accept");
		CHECK(std::find(accept.begin(), accept.end(), InputBinding::Key(KeyCode::Enter)) != accept.end());
		CHECK_FALSE(PlayerControls::Rebind("no_such_action", InputBinding::Key(KeyCode::Q)));
	}
	SUBCASE("A reset button puts every action back to the project's")
	{
		binding.Kind = UIBindingKind::ResetAll;
		ui.Events.clear();
		ui.Click(glm::vec2(300.0f, 275.0f));
		CHECK_FALSE(binding.RuntimeListening);
		CHECK(InputMap::GetActions() == project);
		CHECK(ui.EventsFrom(ui.Quit) == Names { "clicked", "controls reset" });	// It kept focus from the first click
	}
}

TEST_CASE("Input names read well for players")
{
	CHECK(PlayerControls::GetLabel(InputBinding::Key(KeyCode::Space)) == "Space");
	CHECK(PlayerControls::GetLabel(InputBinding::Key(KeyCode::LeftShift)) == "Left Shift");
	CHECK(PlayerControls::GetLabel(InputBinding::Key(KeyCode::D1)) == "1");
	CHECK(PlayerControls::GetLabel(InputBinding::Mouse(MouseButton::Right)) == "Right Mouse");
	CHECK(PlayerControls::GetLabel(InputBinding::Gamepad(GamepadButton::A)) == "Gamepad A");
	CHECK(PlayerControls::GetLabel(InputBinding::Gamepad(GamepadButton::DPadUp)) == "Gamepad D-Pad Up");
	CHECK(PlayerControls::SideFromString("Gamepad") == PlayerControls::Side::Gamepad);
	CHECK_FALSE(PlayerControls::SideFromString("joystick"));
}

TEST_CASE("Screen readers are given the shown UI: widgets with their names, values and states, and the focus")
{
	UIInputScene ui;
	ui.Play.AddComponent<UIButtonComponent>();
	Entity playText = ui.AddRect("Label", ui.Play, { 0.0f, 0.0f }, { 300.0f, 50.0f });
	playText.AddComponent<TextComponent>().Text = "Play";
	ui.Quit.AddComponent<UIButtonComponent>();
	ui.Quit.AddComponent<TextComponent>().Text = "[b]Quit[/b]";
	ui.Quit.GetComponent<TextComponent>().Rich = true;
	ui.Quit.GetComponent<UIRectComponent>().Tooltip = "Leave the game";

	Entity music = ui.AddRect("Music", ui.Panel, { 50.0f, 210.0f }, { 350.0f, 240.0f });
	music.AddComponent<UIToggleComponent>().On = true;
	music.AddComponent<TextComponent>().Text = "Music";
	Entity volume = ui.AddRect("VolumeSlider", ui.Panel, { 50.0f, 250.0f }, { 350.0f, 270.0f });
	auto& slider = volume.AddComponent<UISliderComponent>();
	slider.Min = 0.0f;
	slider.Max = 10.0f;
	slider.Step = 1.0f;
	slider.Value = 4.0f;
	volume.GetComponent<UIRectComponent>().AccessibleName = "Volume";
	Entity quality = ui.AddRect("Quality", ui.Panel, { 50.0f, 280.0f }, { 350.0f, 300.0f });
	quality.AddComponent<UIDropdownComponent>().Options = { "Low", "High" };
	quality.GetComponent<UIDropdownComponent>().Selected = 1;
	quality.GetComponent<UIRectComponent>().AccessibleName = "Quality";
	Entity password = ui.AddRect("Password", ui.Panel, { 50.0f, 310.0f }, { 350.0f, 330.0f });
	password.AddComponent<UITextInputComponent>().Password = true;
	password.GetComponent<UITextInputComponent>().Placeholder = "Password";
	password.AddComponent<TextComponent>().Text = "hunter2";
	Entity heading = ui.AddRect("Heading", ui.Panel, { 50.0f, 0.0f }, { 350.0f, 40.0f });
	heading.AddComponent<TextComponent>().Text = "  Main Menu [img]Missing.png[/img] ";
	heading.GetComponent<TextComponent>().Rich = true;
	ui.Frame();
	REQUIRE(ui.SceneRef->SetUIFocus(volume));

	const AccessTree tree = ui.SceneRef->BuildAccessTree();
	const auto node = [&](Entity entity) -> const AccessNode&
	{
		const AccessNode* found = tree.Find(static_cast<uint64_t>(entity.GetUUID()));
		REQUIRE(found);
		return *found;
	};
	REQUIRE(!tree.Nodes.empty());
	CHECK(tree.Nodes[0].Role == AccessRole::Window);
	CHECK(tree.Nodes[0].Bounds.Max == glm::vec2(800.0f, 600.0f));
	CHECK(tree.Focus == static_cast<uint64_t>(volume.GetUUID()));

	// The canvas holds the widgets; the panel (an unnamed image) isn't a node of its own.
	const AccessNode& canvas = node(ui.Canvas);
	CHECK(canvas.Role == AccessRole::Group);
	CHECK(tree.Nodes[0].Children == std::vector<uint64_t> { canvas.Id });
	CHECK_FALSE(tree.Find(static_cast<uint64_t>(ui.Panel.GetUUID())));
	CHECK(std::find(canvas.Children.begin(), canvas.Children.end(), static_cast<uint64_t>(ui.Play.GetUUID())) != canvas.Children.end());

	// A button is named by its words, its own or a child's, which aren't read again.
	CHECK(node(ui.Play).Role == AccessRole::Button);
	CHECK(node(ui.Play).Label == "Play");
	CHECK(node(ui.Play).Focusable);
	CHECK(node(ui.Play).Bounds.Min == glm::vec2(150.0f, 150.0f));
	CHECK_FALSE(tree.Find(static_cast<uint64_t>(playText.GetUUID())));
	CHECK(node(ui.Quit).Label == "Quit");
	CHECK(node(ui.Quit).Description == "Leave the game");

	CHECK(node(music).Role == AccessRole::CheckBox);
	CHECK(node(music).Toggled == std::optional<bool>(true));
	CHECK(node(music).Label == "Music");
	CHECK(node(volume).Role == AccessRole::Slider);
	CHECK(node(volume).Label == "Volume");
	CHECK(node(volume).NumericValue == std::optional<double>(4.0));
	CHECK(node(volume).MaxValue == 10.0);
	CHECK(node(volume).Step == 1.0);

	// A dropdown's options are its children, the chosen one selected.
	CHECK(node(quality).Role == AccessRole::ComboBox);
	CHECK(node(quality).Value == "High");
	REQUIRE(node(quality).Children.size() == 2);
	const AccessNode* low = tree.Find(AccessTree::GetOptionId(static_cast<uint64_t>(quality.GetUUID()), 0));
	REQUIRE(low);
	CHECK(low->Role == AccessRole::ListOption);
	CHECK(low->Label == "Low");
	CHECK(low->Selected == std::optional<bool>(false));

	// A password's characters are never given out, not even as the name of what holds the field.
	CHECK(node(password).Role == AccessRole::PasswordInput);
	CHECK(node(password).Label == "Password");
	CHECK(node(password).Value.empty());

	// Text is read without its tags, images or the spaces around it.
	CHECK(node(heading).Role == AccessRole::Label);
	CHECK(node(heading).Value == "Main Menu");

	// AccessKit takes the tree: the names reach it, and a second identical build changes nothing.
	const std::string description = ScreenReader::DescribeTree(tree, "Feature Game");
	CHECK(description.find("Feature Game") != std::string::npos);
	CHECK(description.find("Volume") != std::string::npos);
	CHECK(description.find("Leave the game") != std::string::npos);
	CHECK(description.find("hunter2") == std::string::npos);
	CHECK(ui.SceneRef->BuildAccessTree() == tree);
}

TEST_CASE("Screen readers read only a modal canvas while one shows, and subtitles as a live line")
{
	UIInputScene ui;
	ui.Play.AddComponent<UIButtonComponent>();
	Entity dialog = ui.SceneRef->CreateEntity("Quit Dialog");
	auto& canvas = dialog.AddComponent<UICanvasComponent>();
	canvas.ScaleMode = UIScaleMode::ConstantPixels;
	canvas.Modal = true;
	canvas.SortOrder = 5;
	Entity yes = ui.AddRect("Yes", dialog, { 10.0f, 10.0f }, { 110.0f, 60.0f });
	yes.AddComponent<UIButtonComponent>();
	yes.AddComponent<TextComponent>().Text = "Yes";
	// A canvas drawn over the dialog can't be used while the dialog shows, so it isn't read either.
	Entity overlay = ui.SceneRef->CreateEntity("Overlay");
	overlay.AddComponent<UICanvasComponent>().SortOrder = 9;
	Entity tip = ui.AddRect("Tip", overlay, { 300.0f, 10.0f }, { 400.0f, 60.0f });
	tip.AddComponent<UIButtonComponent>();
	ui.SceneRef->ShowSubtitle("Over here!", 3.0f, "Mara");
	ui.Frame();

	AccessTree tree = ui.SceneRef->BuildAccessTree();
	CHECK_FALSE(tree.Find(static_cast<uint64_t>(ui.Play.GetUUID())));
	CHECK_FALSE(tree.Find(static_cast<uint64_t>(ui.Canvas.GetUUID())));
	const AccessNode* modal = tree.Find(static_cast<uint64_t>(dialog.GetUUID()));
	REQUIRE(modal);
	CHECK(modal->Role == AccessRole::Dialog);
	CHECK(modal->Label == "Quit Dialog");
	CHECK(tree.Find(static_cast<uint64_t>(yes.GetUUID())));
	CHECK_FALSE(tree.Find(static_cast<uint64_t>(tip.GetUUID())));
	const AccessNode* subtitles = tree.Find(AccessTree::c_SubtitlesId);
	REQUIRE(subtitles);
	CHECK(subtitles->Live);
	CHECK(subtitles->Value == "Mara: Over here!");
	CHECK(tree.Nodes[0].Children.back() == AccessTree::c_SubtitlesId);

	// The game behind the dialog can't be used from a screen reader either.
	ui.SceneRef->DoAccessAction({ AccessActionKind::Focus, static_cast<uint64_t>(ui.Play.GetUUID()) });
	ui.SceneRef->DoAccessAction({ AccessActionKind::Click, static_cast<uint64_t>(tip.GetUUID()) });
	CHECK_FALSE(ui.SceneRef->GetUIFocused());
	CHECK(std::none_of(ui.Events.begin(), ui.Events.end(), [&](const UIInputScene::Received& received) { return received.Name == "clicked"; }));
	ui.SceneRef->DoAccessAction({ AccessActionKind::Focus, static_cast<uint64_t>(yes.GetUUID()) });
	CHECK(ui.SceneRef->GetUIFocused() == yes);

	// With the dialog hidden, the menu is read again.
	canvas.Visible = false;
	ui.SceneRef->ClearSubtitles();
	ui.Frame();
	tree = ui.SceneRef->BuildAccessTree();
	CHECK(tree.Find(static_cast<uint64_t>(ui.Play.GetUUID())));
	CHECK_FALSE(tree.Find(AccessTree::c_SubtitlesId));
}

TEST_CASE("Screen reader actions work widgets as the player would, with their events")
{
	UIInputScene ui;
	ui.Play.AddComponent<UIButtonComponent>();
	ui.Quit.AddComponent<UIToggleComponent>();
	Entity volume = ui.AddRect("Volume", ui.Panel, { 50.0f, 250.0f }, { 350.0f, 270.0f });
	auto& slider = volume.AddComponent<UISliderComponent>();
	slider.Max = 10.0f;
	slider.Step = 1.0f;
	slider.Value = 4.0f;
	Entity quality = ui.AddRect("Quality", ui.Panel, { 50.0f, 280.0f }, { 350.0f, 300.0f });
	quality.AddComponent<UIDropdownComponent>().Options = { "Low", "High" };
	Entity name = ui.AddRect("Name", ui.Panel, { 50.0f, 310.0f }, { 350.0f, 330.0f });
	name.AddComponent<UITextInputComponent>().MaxLength = 5;
	name.AddComponent<TextComponent>();
	ui.Frame();

	const auto id = [](Entity entity) { return static_cast<uint64_t>(entity.GetUUID()); };
	const auto count = [&](const char* event, Entity source)
	{
		return std::count_if(ui.Events.begin(), ui.Events.end(),
			[&](const UIInputScene::Received& received) { return received.Name == event && received.Source == source.GetUUID() && received.Target == source.GetUUID(); });
	};

	ui.SceneRef->DoAccessAction({ AccessActionKind::Click, id(ui.Play) });
	CHECK(count("clicked", ui.Play) == 1);
	CHECK(ui.SceneRef->GetUIFocused() == ui.Play);
	ui.SceneRef->DoAccessAction({ AccessActionKind::Click, id(ui.Quit) });
	CHECK(ui.Quit.GetComponent<UIToggleComponent>().On);
	CHECK(count("changed", ui.Quit) == 1);

	ui.SceneRef->DoAccessAction({ AccessActionKind::Increment, id(volume) });
	CHECK(slider.Value == 5.0f);
	ui.SceneRef->DoAccessAction({ AccessActionKind::Decrement, id(volume) });
	ui.SceneRef->DoAccessAction({ AccessActionKind::Decrement, id(volume) });
	CHECK(slider.Value == 3.0f);
	AccessAction set { AccessActionKind::SetNumericValue, id(volume) };
	set.Number = 42.0;
	ui.SceneRef->DoAccessAction(set);
	CHECK(slider.Value == 10.0f);
	CHECK(count("changed", volume) == 4);

	// Clicking an option picks it; a click on the dropdown itself doesn't open its list.
	ui.SceneRef->DoAccessAction({ AccessActionKind::Click, AccessTree::GetOptionId(id(quality), 1) });
	CHECK(quality.GetComponent<UIDropdownComponent>().Selected == 1);
	CHECK(count("changed", quality) == 1);
	ui.SceneRef->DoAccessAction({ AccessActionKind::Click, id(quality) });
	CHECK(count("clicked", quality) == 1);
	ui.Frame([] { Input::InjectKey(KeyCode::Down, true); });
	CHECK(quality.GetComponent<UIDropdownComponent>().Selected == 1);

	// Text set by a screen reader keeps the field's limits.
	AccessAction type { AccessActionKind::SetValue, id(name) };
	type.Text = "Rowena\n";
	ui.SceneRef->DoAccessAction(type);
	CHECK(name.GetComponent<TextComponent>().Text == "Rowen");
	CHECK(count("changed", name) == 1);
	ui.SceneRef->DoAccessAction(type);
	CHECK(count("changed", name) == 1);

	// Gone or unknown targets are passed over.
	ui.SceneRef->DoAccessAction({ AccessActionKind::Click, 12345 });
	ui.Play.GetComponent<UIRectComponent>().Interactable = false;
	ui.Frame();
	ui.SceneRef->DoAccessAction({ AccessActionKind::Click, id(ui.Play) });
	CHECK(count("clicked", ui.Play) == 1);
}

TEST_CASE("Screen readers hear a binding button's action, side and key")
{
	UIInputScene ui;
	const InputActionMap project = InputMap::GetActions();
	PlayerControls::BeginPlay(project, BellowsTests::GetTestOutputDirectory() / "ScreenReaderControls" / "Controls.json");
	struct Reset { InputActionMap Project; ~Reset() { PlayerControls::EndPlay(Project); } } reset { project };

	auto& binding = ui.Quit.AddComponent<UIBindingComponent>();
	ui.Quit.AddComponent<UIButtonComponent>();
	ui.Quit.AddComponent<TextComponent>();
	binding.Action = "move_left";
	binding.Kind = UIBindingKind::Keyboard;
	// The button's words are the key, as drawing sets them.
	ui.Quit.GetComponent<TextComponent>().Text = "A";
	ui.Frame();
	const AccessTree tree = ui.SceneRef->BuildAccessTree();
	const AccessNode* node = tree.Find(static_cast<uint64_t>(ui.Quit.GetUUID()));
	REQUIRE(node);
	CHECK(node->Role == AccessRole::Button);
	CHECK(node->Label == "Move Left, keyboard: A");

	// A screen reader's click starts it waiting, as the player's does.
	ui.SceneRef->DoAccessAction({ AccessActionKind::Click, static_cast<uint64_t>(ui.Quit.GetUUID()) });
	CHECK(binding.RuntimeListening);
	CHECK(ui.SceneRef->IsUIBindingListening());
	ui.SceneRef->StopUIBindingListen();
}

TEST_CASE("Outside play, rebinding and resetting leave the editor's actions as they are")
{
	// The last play's project actions are empty, so a reset that went ahead would empty the map.
	PlayerControls::EndPlay({});
	InputMap::SetActions(InputMap::GetDefaultActions());
	REQUIRE_FALSE(PlayerControls::IsPlaying());
	const InputActionMap before = InputMap::GetActions();
	CHECK_FALSE(PlayerControls::Rebind("jump", InputBinding::Key(KeyCode::E)));
	PlayerControls::Reset();
	CHECK(InputMap::GetActions() == before);
	InputMap::SetActions({});
}

TEST_CASE("A password inside a button or a focusable group never becomes its name for a screen reader")
{
	UIInputScene ui;
	// Play is focusable with no words of its own; its first child is a password field.
	Entity field = ui.AddRect("Field", ui.Play, { 0.0f, 0.0f }, { 200.0f, 30.0f });
	field.AddComponent<UITextInputComponent>().Password = true;
	field.AddComponent<TextComponent>().Text = "hunter2";
	Entity caption = ui.AddRect("Caption", ui.Play, { 0.0f, 30.0f }, { 200.0f, 50.0f });
	caption.AddComponent<TextComponent>().Text = "Sign in";
	ui.Quit.AddComponent<UIButtonComponent>();
	Entity secret = ui.AddRect("Secret", ui.Quit, { 0.0f, 0.0f }, { 200.0f, 30.0f });
	secret.AddComponent<UITextInputComponent>().Password = true;
	secret.AddComponent<TextComponent>().Text = "hunter2";
	ui.Frame();

	const AccessTree tree = ui.SceneRef->BuildAccessTree();
	for (const AccessNode& node : tree.Nodes)
	{
		CHECK(node.Label.find("hunter2") == std::string::npos);
		CHECK(node.Value.find("hunter2") == std::string::npos);
	}
	const AccessNode* group = tree.Find(static_cast<uint64_t>(ui.Play.GetUUID()));
	REQUIRE(group);
	CHECK(group->Label == "Sign in");
	const AccessNode* button = tree.Find(static_cast<uint64_t>(ui.Quit.GetUUID()));
	REQUIRE(button);
	CHECK(button->Label == "Quit");
	CHECK(ScreenReader::DescribeTree(tree, "Game").find("hunter2") == std::string::npos);
}

TEST_CASE("Project actions edited during play keep the player's rebinds on top, and their file keeps only what differs")
{
	const std::filesystem::path file = BellowsTests::GetTestOutputDirectory() / "PlayerControlsEdit" / "Controls.json";
	std::error_code error;
	std::filesystem::remove_all(file.parent_path(), error);
	InputActionMap project = InputMap::GetDefaultActions();
	PlayerControls::BeginPlay(project, file);
	struct Stop { ~Stop() { PlayerControls::EndPlay({}); } } stop;
	REQUIRE(PlayerControls::Rebind("pause", InputBinding::Key(KeyCode::F)));

	// The developer changes jump's key while the game plays: the editor lays the player's file over it again.
	project["jump"] = { InputBinding::Key(KeyCode::Q), InputBinding::Gamepad(GamepadButton::A) };
	PlayerControls::BeginPlay(project, file);
	CHECK(PlayerControls::GetBinding("jump", PlayerControls::Side::Keyboard) == InputBinding::Key(KeyCode::Q));
	CHECK(PlayerControls::GetBinding("pause", PlayerControls::Side::Keyboard) == InputBinding::Key(KeyCode::F));

	// The next rebind saves only the player's own changes, not the developer's edit.
	REQUIRE(PlayerControls::Rebind("interact", InputBinding::Key(KeyCode::G)));
	const std::optional<std::string> text = FileSystem::ReadTextFile(file);
	REQUIRE(text);
	const Json saved = Json::parse(*text);
	CHECK(saved["Actions"].contains("pause"));
	CHECK(saved["Actions"].contains("interact"));
	CHECK_FALSE(saved["Actions"].contains("jump"));
	// A reset goes back to the edited actions.
	PlayerControls::Reset();
	CHECK(PlayerControls::GetBinding("jump", PlayerControls::Side::Keyboard) == InputBinding::Key(KeyCode::Q));
	CHECK(InputMap::GetActions() == project);
}
