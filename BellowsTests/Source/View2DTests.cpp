#include <doctest/doctest.h>

#include "View2D.h"

#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <cmath>
#include <limits>

using namespace Bellows;

TEST_CASE("2D grid steps: kept usable, labeled in pixels when whole, and heavier lines on whole units")
{
	CHECK(View2D::ClampGridStep(0.5f) == 0.5f);
	CHECK(View2D::ClampGridStep(0.0f) == View2D::MinGridStep);
	CHECK(View2D::ClampGridStep(-3.0f) == View2D::MinGridStep);
	CHECK(View2D::ClampGridStep(1.0e6f) == View2D::MaxGridStep);
	CHECK(View2D::ClampGridStep(std::numeric_limits<float>::quiet_NaN(), 2.0f) == 2.0f);
	CHECK(View2D::ClampGridStep(std::numeric_limits<float>::infinity(), 2.0f) == 2.0f);

	// A pixel grid's heavier lines mark each world unit (a tile); other steps every 10 cells.
	CHECK(View2D::MajorEvery(1.0f / 16.0f) == 16);
	CHECK(View2D::MajorEvery(0.5f) == 2);
	CHECK(View2D::MajorEvery(0.25f) == 4);
	CHECK(View2D::MajorEvery(0.3f) == 10);
	CHECK(View2D::MajorEvery(1.0f) == 10);
	CHECK(View2D::MajorEvery(32.0f) == 10);
	CHECK(View2D::MajorEvery(1.0f / 4096.0f) == 10);	// More than 1000 cells a unit
	CHECK(View2D::MajorEvery(0.0f) == 10);

	CHECK(View2D::StepLabel(1.0f / 16.0f, 16.0f) == "1 px");
	CHECK(View2D::StepLabel(0.5f, 16.0f) == "8 px");
	CHECK(View2D::StepLabel(1.0f, 16.0f) == "16 px");
	CHECK(View2D::StepLabel(0.0625f, 100.0f) == "0.0625 units");	// 6.25 pixels isn't whole, so it's in units
	CHECK(View2D::StepLabel(1.0f, 0.0f) == "1 unit");
	CHECK(View2D::StepLabel(2.5f, 0.0f) == "2.5 units");
}

TEST_CASE("2D snapping: onto the grid, or onto a guide within reach, only along the axes moved")
{
	CHECK(View2D::SnapToGrid(0.3f, 0.5f) == 0.5f);
	CHECK(View2D::SnapToGrid(0.2f, 0.5f) == 0.0f);
	CHECK(View2D::SnapToGrid(-0.74f, 0.5f) == -0.5f);
	CHECK(View2D::SnapToGrid(-0.2f, 0.5f) == 0.0f);
	CHECK_FALSE(std::signbit(View2D::SnapToGrid(-0.2f, 0.5f)));	// Never -0
	CHECK(View2D::SnapToGrid(1.03f, 1.0f / 16.0f) == 1.0f);
	CHECK(View2D::SnapToGrid(0.3f, 0.0f) == 0.3f);		// No step, no snapping
	CHECK(View2D::SnapToGrid(0.3f, -1.0f) == 0.3f);

	SceneGuides guides;
	guides.Vertical = { 3.2f, 10.0f };
	guides.Horizontal = { -1.7f };
	CHECK(View2D::NearestGuide(guides.Vertical, 3.3f, 0.25f) == 0u);
	CHECK(View2D::NearestGuide(guides.Vertical, 9.9f, 0.25f) == 1u);
	CHECK_FALSE(View2D::NearestGuide(guides.Vertical, 6.0f, 0.25f));
	CHECK_FALSE(View2D::NearestGuide({}, 0.0f, 1.0f));

	// Near a guide on X, it lands there; Y has none near, so it lands on the grid.
	View2D::SnapResult result = View2D::Snap({ 3.1f, 0.4f }, { true, true }, 0.5f, guides, 0.25f);
	CHECK(result.Position == glm::vec2(3.2f, 0.5f));
	CHECK(result.VerticalGuide == 0u);
	CHECK_FALSE(result.HorizontalGuide);

	// Only the axes being dragged snap; the other keeps its value.
	result = View2D::Snap({ 3.1f, -1.6f }, { false, true }, 0.5f, guides, 0.25f);
	CHECK(result.Position == glm::vec2(3.1f, -1.7f));
	CHECK_FALSE(result.VerticalGuide);
	CHECK(result.HorizontalGuide == 0u);

	// A guide wins over the grid only within reach.
	result = View2D::Snap({ 4.0f, 0.0f }, { true, false }, 1.0f, guides, 0.25f);
	CHECK(result.Position.x == 4.0f);
	CHECK_FALSE(result.VerticalGuide);
}

TEST_CASE("2D rulers: labeled marks 1, 2 or 5 times a power of ten apart, subdivided, with short labels")
{
	// At 0.01 units per pixel, labels at least 64 pixels apart need 0.64 units: 1.
	CHECK(View2D::RulerStep(0.01f, 64.0f) == doctest::Approx(1.0f));
	CHECK(View2D::RulerStep(0.02f, 64.0f) == doctest::Approx(2.0f));
	CHECK(View2D::RulerStep(0.05f, 64.0f) == doctest::Approx(5.0f));
	CHECK(View2D::RulerStep(0.1f, 64.0f) == doctest::Approx(10.0f));
	CHECK(View2D::RulerStep(0.001f, 64.0f) == doctest::Approx(0.1f));
	CHECK(View2D::RulerStep(0.0002f, 64.0f) == doctest::Approx(0.02f));
	CHECK(View2D::RulerStep(10.0f, 64.0f) == doctest::Approx(1000.0f));
	CHECK(View2D::RulerStep(0.0f, 64.0f) == 1.0f);
	CHECK(View2D::RulerStep(std::numeric_limits<float>::quiet_NaN(), 64.0f) == 1.0f);

	CHECK(View2D::RulerSubdivisions(1.0f) == 5);
	CHECK(View2D::RulerSubdivisions(5.0f) == 5);
	CHECK(View2D::RulerSubdivisions(20.0f) == 4);
	CHECK(View2D::RulerSubdivisions(0.2f) == 4);

	CHECK(View2D::RulerLabel(15.0f, 5.0f) == "15");
	CHECK(View2D::RulerLabel(1.5f, 0.5f) == "1.5");
	CHECK(View2D::RulerLabel(2.0f, 0.5f) == "2");
	CHECK(View2D::RulerLabel(0.25f, 0.05f) == "0.25");
	CHECK(View2D::RulerLabel(-0.0f, 1.0f) == "0");
	CHECK(View2D::RulerLabel(-0.00001f, 0.1f) == "0");
	CHECK(View2D::RulerLabel(-3.0f, 1.0f) == "-3");
	CHECK(View2D::RulerLabel(3.5f, View2D::MinGridStep) == "3.5");
}

TEST_CASE("A scene's guides are saved with it, copied for play, and damaged ones are left out")
{
	Scene scene("Guided");
	CHECK(SceneSerializer::SerializeToJson(scene).contains("Guides") == false);	// None, none written
	scene.GetGuides().Vertical = { -2.5f, 4.0f };
	scene.GetGuides().Horizontal = { 1.25f };
	const Json json = SceneSerializer::SerializeToJson(scene);
	REQUIRE(json.contains("Guides"));
	CHECK(json["Guides"]["Vertical"] == Json::array({ -2.5, 4.0 }));

	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	CHECK(loaded.GetGuides() == scene.GetGuides());
	// Loading a file without guides clears them.
	Scene bare("Bare");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, SceneSerializer::SerializeToJson(bare)));
	CHECK(loaded.GetGuides().IsEmpty());

	Ref<Scene> source = CreateRef<Scene>("Source");
	source->GetGuides().Horizontal = { 7.0f };
	CHECK(Scene::Copy(source)->GetGuides() == source->GetGuides());

	Json damaged = json;
	damaged["Guides"]["Vertical"] = Json::array({ 1.0, "two", nullptr, 3.0, 1.0e30 });
	damaged["Guides"]["Horizontal"] = "not a list";
	Scene repaired("Repaired");
	REQUIRE(SceneSerializer::DeserializeFromJson(repaired, damaged));
	CHECK(repaired.GetGuides().Vertical == std::vector<float> { 1.0f, 3.0f });
	CHECK(repaired.GetGuides().Horizontal.empty());

	Json tooMany = json;
	tooMany["Guides"]["Vertical"] = Json::array();
	for (size_t i = 0; i < SceneGuides::MaxPerAxis + 10; i++)
		tooMany["Guides"]["Vertical"].push_back(static_cast<double>(i));
	damaged["Guides"] = 5;
	Scene capped("Capped");
	REQUIRE(SceneSerializer::DeserializeFromJson(capped, tooMany));
	CHECK(capped.GetGuides().Vertical.size() == SceneGuides::MaxPerAxis);
	REQUIRE(SceneSerializer::DeserializeFromJson(capped, damaged));
	CHECK(capped.GetGuides().IsEmpty());
}
