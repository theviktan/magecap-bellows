#include <doctest/doctest.h>

#include "EditorCamera.h"

#include <glm/glm.hpp>

#include <cmath>

using namespace Bellows;

namespace {

	// Where a world point lands in normalized device coordinates.
	glm::vec3 Project(const EditorCamera& camera, const glm::vec3& point)
	{
		const glm::vec4 clip = camera.GetProjectionMatrix() * camera.GetViewMatrix() * glm::vec4(point, 1.0f);
		return glm::vec3(clip) / clip.w;
	}

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-3f)
	{
		return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(tolerance)));
	}

}

TEST_CASE("The editor camera's 2D view looks flat at the X-Y plane, centered and sized as asked")
{
	EditorCamera camera;
	camera.SetViewportSize(1600.0f, 900.0f);
	CHECK_FALSE(camera.Is2D());

	camera.Set2D(true);
	REQUIRE(camera.Is2D());
	camera.Frame2D({ 3.0f, -2.0f }, 10.0f);
	CHECK(camera.GetViewHeight2D() == doctest::Approx(10.0f));
	CHECK(Near(Project(camera, { 3.0f, -2.0f, 0.0f }) * glm::vec3(1, 1, 0), glm::vec3(0.0f)));
	// The view is 10 units high, and as wide as the viewport's shape makes it.
	CHECK(Near(Project(camera, { 3.0f, 3.0f, 0.0f }) * glm::vec3(1, 1, 0), { 0.0f, 1.0f, 0.0f }));
	CHECK(Near(Project(camera, { 3.0f + 5.0f * 16.0f / 9.0f, -2.0f, 0.0f }) * glm::vec3(1, 1, 0), { 1.0f, 0.0f, 0.0f }));
	// Flat: moving along Z doesn't move a point on screen, and things well in front and behind are in view.
	CHECK(Near(Project(camera, { 4.0f, -1.0f, 200.0f }) * glm::vec3(1, 1, 0), Project(camera, { 4.0f, -1.0f, -200.0f }) * glm::vec3(1, 1, 0)));
	CHECK(Project(camera, { 0.0f, 0.0f, 200.0f }).z > 0.0f);
	CHECK(Project(camera, { 0.0f, 0.0f, -200.0f }).z < 1.0f);
	CHECK(camera.GetForward() == glm::vec3(0.0f, 0.0f, -1.0f));
	CHECK(camera.GetFocusPoint() == glm::vec3(3.0f, -2.0f, 0.0f));
	const RenderCamera render = camera.GetRenderCamera();
	CHECK(render.NearClip > 0.0f);

	// Focus frames a thing around its middle; SetPose centers on its target.
	camera.Focus({ 7.0f, 1.0f, 0.0f }, 2.0f);
	CHECK(camera.GetFocusPoint() == glm::vec3(7.0f, 1.0f, 0.0f));
	CHECK(camera.GetViewHeight2D() == doctest::Approx(4.8f));
	camera.SetPose({ 100.0f, 100.0f, 100.0f }, { -4.0f, 6.0f, 9.0f });
	CHECK(camera.GetFocusPoint() == glm::vec3(-4.0f, 6.0f, 0.0f));
	CHECK(camera.GetViewHeight2D() == doctest::Approx(4.8f));

	// Back to 3D: straight in front of the same middle, at a distance that shows about the same height.
	camera.Set2D(false);
	CHECK_FALSE(camera.Is2D());
	CHECK(camera.GetFocusPoint().x == doctest::Approx(-4.0f));
	CHECK(camera.GetFocusPoint().y == doctest::Approx(6.0f));
	const float distance = glm::length(camera.GetPosition() - camera.GetFocusPoint());
	CHECK(distance * std::tan(camera.GetFieldOfView() * 0.5f) * 2.0f == doctest::Approx(4.8f).epsilon(0.01));
	CHECK(Near(camera.GetForward(), { 0.0f, 0.0f, -1.0f }));

	// And into 2D again from a 3D view: what it looked at, at about the size it showed.
	camera.SetPose({ 0.0f, 10.0f, 10.0f }, { 2.0f, 0.0f, 0.0f });
	const float lookDistance = glm::length(camera.GetPosition() - camera.GetFocusPoint());
	camera.Set2D(true);
	CHECK(camera.GetFocusPoint() == glm::vec3(2.0f, 0.0f, 0.0f));
	CHECK(camera.GetViewHeight2D() == doctest::Approx(lookDistance * std::tan(camera.GetFieldOfView() * 0.5f) * 2.0f));

	// Sizes that aren't numbers or are out of range are kept sensible.
	camera.Frame2D({ std::nanf(""), 0.0f }, std::nanf(""));
	CHECK(camera.GetFocusPoint() == glm::vec3(0.0f));
	CHECK(camera.GetViewHeight2D() == doctest::Approx(12.0f));
	camera.Frame2D({ 0.0f, 0.0f }, 0.0f);
	CHECK(camera.GetViewHeight2D() > 0.0f);
}
