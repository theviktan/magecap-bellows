"""Reports FeatureTest2D: waits for FeatureTest2D.forge, checks the 2D scene from Python too, and logs
"FEATURE TEST 2D PASSED" or "FEATURE TEST 2D FAILED".

With BELLOWS_FEATURE_TEST=1 (as ctest runs it) the game quits when the test is done, with exit code 1
when anything failed.
"""

import os

import bellows
from bellows import Vec3


def close(a, b, tolerance=1e-3):
    if isinstance(a, (int, float)):
        return abs(a - b) <= tolerance
    return all(abs(x - y) <= tolerance for x, y in zip(a, b))


class FeatureTest2D(bellows.Script):
    """Checks, after the ForgeScript test, that Python sees the same 2D world."""

    def on_create(self):
        self.checks = 0
        self.failures = []
        self.started = bellows.time()
        self.finished = False
        # Held from the start: the ForgeScript runner renames its entity when it's done.
        self.runner = bellows.find_entity("ForgeScript Test Runner")

    def check(self, condition, description):
        self.checks += 1
        if not condition:
            self.failures.append(description)

    def on_update(self, dt):
        if self.finished:
            return
        runner = self.runner
        done = runner is None or not runner.name.startswith("ForgeScript Test Runner")
        if not done and bellows.time() - self.started < 120.0:
            return
        self.check(runner is not None and runner.name.startswith("ForgeScript Test Passed"), f"FeatureTest2D.forge ({runner.name if runner else 'missing'})")
        self.test_python()
        self.finish()

    def test_python(self):
        level = bellows.find_entity("Level").get_component(bellows.TileMap)
        self.check(level.get_collision(5, 0) == "Solid" and level.get_collision(27, 6) == "Platform", "Python reads the level's tiles")
        hit = bellows.raycast_2d(Vec3(20.0, 10.0, 0.0), Vec3(0.0, -1.0, 0.0), 30.0)
        self.check(hit is not None and hit.entity is not None, "Python's raycast_2d hits something below the lift")
        hero = bellows.find_entity("Hero")
        body = hero.get_component(bellows.RigidBody2D)
        self.check(body.type == "Dynamic" and body.fixed_rotation and close(body.friction, 0.0), "Python reads the hero's RigidBody2D")
        self.check(close(hero.position.y, 1.0, 0.02), f"the hero stands on the tiles ({hero.position})")
        camera = bellows.find_entity("Main Camera").get_component(bellows.Camera2D)
        self.check(camera.follow == hero and camera.pixel_perfect, "Python reads the Camera2D")
        animator = hero.get_component(bellows.SpriteAnimator)
        self.check(animator.clips == ["Idle", "Wave"], "Python reads the hero's sprite clips")

    def finish(self):
        self.finished = True
        if self.failures:
            bellows.log_error(f"FEATURE TEST 2D FAILED: {len(self.failures)} of {self.checks} checks failed")
            for failure in self.failures:
                bellows.log_error(f"  - {failure}")
        else:
            forge = self.runner.name.removeprefix("ForgeScript Test Passed ").strip("()")
            bellows.log(f"FEATURE TEST 2D PASSED ({self.checks} checks here, and FeatureTest2D.forge's {forge})")
        if os.environ.get("BELLOWS_FEATURE_TEST") == "1":
            bellows.quit(1 if self.failures else 0)
