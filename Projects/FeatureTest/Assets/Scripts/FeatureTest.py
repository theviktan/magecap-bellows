"""Exercises the complete MageCap Bellows scripting API inside the FeatureTest scene.

Attach to one entity of FeatureTest.bscene. The test runs over several frames (physics and
triggers need simulated time), logs every check and finally logs "FEATURE TEST PASSED" or
"FEATURE TEST FAILED". When the environment variable BELLOWS_FEATURE_TEST=1 is set (automated
runs), the game quits afterwards with exit code 0 (pass) or 1 (fail).
"""

import importlib
import math
import os
import pathlib
import struct
import time
import traceback

import bellows
from bellows import Key, MouseButton, Quat, Vec2, Vec3, Vec4


def raises(action, error):
    """True when action() raises the given exception type."""
    try:
        action()
    except error:
        return True
    return False


def close(a, b, tolerance=1e-4):
    if isinstance(a, (int, float)):
        return abs(a - b) <= tolerance
    return all(abs(x - y) <= tolerance for x, y in zip(a, b))


class FeatureTest(bellows.Script):
    """Runs the scripting API test suite while the scene plays."""

    timeout: float = 60.0                    # Seconds before the test gives up

    def on_create(self):
        self.checks = 0
        self.failures = []
        self.finished = False
        self.events = []
        self.steps = self.run()

    def on_event(self, name, *values):
        self.events.append((name, values))

    # -- Helpers -----------------------------------------------------------------------
    def check(self, condition, description):
        self.checks += 1
        if not condition:
            self.failures.append(description)
            bellows.log_warning(f"FeatureTest: FAILED - {description}")

    def wait_frames(self, count):
        for _ in range(count):
            yield

    def wait_seconds(self, seconds):
        end = bellows.time() + seconds
        while bellows.time() < end:
            yield

    def wait_until(self, predicate, seconds):
        end = bellows.time() + seconds
        while not predicate() and bellows.time() < end:
            yield

    # -- Frame loop ----------------------------------------------------------------------
    def on_update(self, dt):
        if self.finished:
            return
        try:
            next(self.steps)
            if bellows.time() > self.timeout:
                raise TimeoutError(f"the test did not finish within {self.timeout} seconds")
        except StopIteration:
            self.finish()
        except Exception:  # noqa: BLE001 - every failure must be reported, then the test ends
            self.failures.append("unexpected exception:\n" + traceback.format_exc())
            self.finish()

    def finish(self):
        self.finished = True
        if self.failures:
            bellows.log_error(f"FEATURE TEST FAILED: {len(self.failures)} of {self.checks} checks failed")
            for failure in self.failures:
                bellows.log_error(f"  - {failure}")
        else:
            bellows.log(f"FEATURE TEST PASSED ({self.checks} checks)")
        if os.environ.get("BELLOWS_FEATURE_TEST") == "1":
            bellows.quit(1 if self.failures else 0)

    # -- The test sequence -------------------------------------------------------------
    def run(self):
        yield from self.test_forgescript()
        self.test_math()
        self.test_time_and_input()
        self.test_scene_queries()
        self.test_entities_and_hierarchy()
        self.test_groups()
        self.test_components()
        self.test_materials()
        self.test_textures()
        self.test_meshes()
        self.test_scripts()
        self.test_camera_projection()
        self.test_audio()
        self.test_screenshots()
        self.test_saved_data()
        self.test_events()
        self.test_ui_focus()
        yield from self.test_navigation()
        yield from self.test_nav_agents()
        yield from self.test_paths()
        yield from self.test_debris()
        yield from self.test_effects()
        yield from self.test_field_changed()
        yield from self.test_destruction()
        yield from self.test_prefabs()
        yield from self.test_physics()
        yield from self.test_physics_2d()
        yield from self.test_tilemaps()
        yield from self.test_sprite_animation()
        yield from self.test_collisions_and_triggers()
        yield from self.test_raycasts()
        yield from self.test_gameplay_scripts()
        yield from self.test_tweens()
        yield from self.test_animation()
        yield from self.test_timeline()
        yield from self.test_character_controller()
        yield from self.test_shape_queries()

    def test_forgescript(self):
        """FeatureTest.forge tests the API from ForgeScript first; it reports by renaming its entity."""
        runner = bellows.find_entity("ForgeScript Test Runner")
        self.check(runner is not None and runner.get_component(bellows.ScriptComponent).path == "Scripts/FeatureTest.forge",
                   "the ForgeScript test runner is in the scene")
        if runner is None:
            return
        yield from self.wait_until(lambda: runner.name.startswith("ForgeScript Test P") or runner.name.startswith("ForgeScript Test F"), 20.0)
        self.check(runner.name.startswith("ForgeScript Test Passed"), f"FeatureTest.forge ({runner.name})")
        self.check(runner.get_component(bellows.ScriptComponent).instance is None, "ForgeScript scripts have no Python instance")

    def test_math(self):
        a, b = Vec3(1.0, 2.0, 3.0), Vec3(4.0, 5.0, 6.0)
        self.check(close(a + b, (5.0, 7.0, 9.0)), "Vec3 addition")
        self.check(close(b - a, (3.0, 3.0, 3.0)), "Vec3 subtraction")
        self.check(close(a * 2.0, (2.0, 4.0, 6.0)) and close(2.0 * a, (2.0, 4.0, 6.0)), "Vec3 scalar multiplication")
        self.check(close(a * b, (4.0, 10.0, 18.0)), "Vec3 component-wise multiplication")
        self.check(close(b / 2.0, (2.0, 2.5, 3.0)), "Vec3 division")
        self.check(close(-a, (-1.0, -2.0, -3.0)), "Vec3 negation")
        self.check(close(a.dot(b), 32.0), "Vec3 dot")
        self.check(close(Vec3(1, 0, 0).cross(Vec3(0, 1, 0)), (0.0, 0.0, 1.0)), "Vec3 cross")
        self.check(close(Vec3(3, 4, 0).length(), 5.0) and close(Vec3(3, 4, 0).length_squared(), 25.0), "Vec3 length")
        self.check(close(Vec3(0, 0, 9).normalized(), (0.0, 0.0, 1.0)), "Vec3 normalized")
        self.check(close(a.distance(b), math.sqrt(27.0)), "Vec3 distance")
        self.check(close(a.lerp(b, 0.5), (2.5, 3.5, 4.5)), "Vec3 lerp")
        c = a.copy()
        c += Vec3(1.0)
        c -= Vec3(0.5)
        c *= 2.0
        self.check(close(c, (3.0, 5.0, 7.0)) and close(a, (1.0, 2.0, 3.0)), "Vec3 in-place operators and copy")
        self.check(list(a) == [1.0, 2.0, 3.0] and len(a) == 3 and a[2] == 3.0, "Vec3 sequence protocol")
        self.check(Vec3((1, 2, 3)) == a and Vec3(7.0) == Vec3(7, 7, 7), "Vec3 constructors")
        self.check("Vec3(" in repr(a), "Vec3 repr")

        v2 = Vec2(3.0, 4.0)
        self.check(close(v2.length(), 5.0) and close(v2.normalized(), (0.6, 0.8)) and close(v2.dot(Vec2(1, 0)), 3.0), "Vec2 operations")
        self.check(close(v2 + Vec2(1.0), (4.0, 5.0)) and list(Vec2((1, 2))) == [1.0, 2.0], "Vec2 arithmetic and construction")

        color = Vec4(0.1, 0.2, 0.3, 1.0)
        self.check(close((color.r, color.g, color.b, color.a), (0.1, 0.2, 0.3, 1.0)), "Vec4 color accessors")
        color.a = 0.5
        self.check(close(color.w, 0.5) and len(color) == 4, "Vec4 write access")
        self.check(close(color * 2.0, (0.2, 0.4, 0.6, 1.0)), "Vec4 arithmetic")

        quarter = Quat.from_axis_angle(Vec3(0, 1, 0), math.pi / 2)
        self.check(close(quarter * Vec3(1, 0, 0), (0.0, 0.0, -1.0)), "Quat rotates vectors")
        self.check(close(Quat.from_euler_degrees(Vec3(10, 45, 0)).to_euler_degrees(), (10.0, 45.0, 0.0), 1e-3), "Quat Euler round trip (degrees)")
        self.check(close(Quat.from_euler(Vec3(0.3, 0.0, 0.0)).to_euler(), (0.3, 0.0, 0.0)), "Quat Euler round trip (radians)")
        identity = quarter * quarter.inverse()
        self.check(close((identity.w, identity.x, identity.y, identity.z), (1.0, 0.0, 0.0, 0.0)), "Quat inverse")
        half = Quat().slerp(quarter, 0.5).normalized()
        self.check(close(half.to_euler_degrees(), (0.0, 45.0, 0.0), 1e-3), "Quat slerp")
        self.check(close(bellows.lerp(2.0, 4.0, 0.25), 2.5) and bellows.clamp(5.0, 0.0, 1.0) == 1.0, "lerp and clamp")
        self.check(isinstance(bellows.VERSION, str) and bellows.VERSION.count(".") == 2, "VERSION string")

    def test_time_and_input(self):
        self.check(bellows.delta_time() >= 0.0 and bellows.time() >= 0.0 and bellows.frame() >= 0, "time functions")
        # Resumed right away, so the rest of the test keeps running.
        self.check(not bellows.is_paused(), "the game starts unpaused")
        bellows.set_paused(True)
        paused = bellows.is_paused()
        bellows.set_paused(False)
        self.check(paused and not bellows.is_paused(), "set_paused and is_paused")

        # The game's speed: physics, animation and time() follow it; 0 and past 32 are refused.
        self.check(bellows.time_scale() == 1.0, "the game starts at normal speed")
        bellows.set_time_scale(4.0)
        sped_up = bellows.time_scale()
        bellows.set_time_scale(1.0)
        self.check(sped_up == 4.0 and bellows.time_scale() == 1.0, "set_time_scale and time_scale")
        for bad in (0.0, 33.0):
            try:
                bellows.set_time_scale(bad)
                self.check(False, f"set_time_scale({bad}) is refused")
            except ValueError:
                self.check(True, f"set_time_scale({bad}) is refused")
        try:
            bellows.step_paused()
            self.check(False, "step_paused needs a paused game")
        except ValueError:
            self.check(True, "step_paused needs a paused game")
        # The editor's runs have a 10-second limit and a shipped game none; a game can set its own.
        limit = bellows.python_time_limit()
        self.check(limit in (0.0, 10.0), f"python_time_limit ({limit})")
        bellows.set_python_time_limit(30)
        raised = bellows.python_time_limit()
        bellows.set_python_time_limit(limit)
        self.check(raised == 30.0 and bellows.python_time_limit() == limit, "set_python_time_limit")
        self.check(raises(lambda: bellows.set_python_time_limit(-1), ValueError), "a negative time limit is refused")
        camera = bellows.primary_camera()
        before = camera.position if camera else None
        bellows.shake_camera(0.5, 0.2)
        self.check(camera is None or camera.position == before, "shake_camera moves the picture, not the camera's Transform")
        self.check(raises(lambda: bellows.shake_camera(11), ValueError) and raises(lambda: bellows.shake_camera(1, -1), ValueError), "camera shake limits")
        # No device input is delivered in automated runs, but every query must work.
        self.check(not bellows.is_key_down(Key.Space) and not bellows.is_key_pressed(Key.W) and not bellows.is_key_released(Key.Escape), "keyboard queries")
        self.check(not bellows.is_key_down("A"), "keys by name")
        ui_actions = ["ui_accept", "ui_cancel", "ui_down", "ui_left", "ui_next", "ui_previous", "ui_right", "ui_up"]
        self.check(bellows.action_names() == ["fire", "jump"] + ui_actions,
                   f"action_names lists the project's actions and the UI's ({bellows.action_names()})")
        self.check(not bellows.ui_wants_pointer() and not bellows.ui_wants_keyboard(), "with no UI under the pointer, input is the game's")
        self.check(not bellows.is_action_down("jump") and not bellows.is_action_pressed("fire") and not bellows.is_action_released("jump"), "input action queries")
        self.check(raises(lambda: bellows.is_action_down("dance"), ValueError), "unknown input actions are rejected")
        self.check(not bellows.is_gamepad_down("A") and not bellows.is_gamepad_pressed("dpad_up") and not bellows.is_gamepad_released("Start"), "gamepad button queries")
        self.check(raises(lambda: bellows.is_gamepad_down("Z"), ValueError), "unknown gamepad buttons are rejected")
        self.check(isinstance(bellows.gamepad_connected(), bool), "gamepad_connected")
        self.check(not bellows.is_mouse_down(MouseButton.Right) and not bellows.is_mouse_pressed() and not bellows.is_mouse_released(MouseButton.Middle), "mouse button queries")
        self.check(isinstance(bellows.mouse_position(), Vec2) and isinstance(bellows.mouse_delta(), Vec2) and isinstance(bellows.scroll_delta(), Vec2), "mouse position queries")
        size = bellows.viewport_size()
        self.check(size.x > 0 and size.y > 0, f"viewport size ({size})")
        bellows.log("FeatureTest: logging works", 42, Vec3(1.0))
        bellows.log_warning("FeatureTest: warnings are visible in the console (expected)")
        print("FeatureTest: print() goes to the console")

    def test_scene_queries(self):
        self.check(bellows.is_playing(), "is_playing")
        self.check(bellows.scene_name() == "FeatureTest", f"scene_name ({bellows.scene_name()})")
        for name in ("Main Camera", "Sun", "Sky", "Ground", "Water Bottle", "Lantern", "Cannon", "Trigger Zone", "Spot Light"):
            self.check(bellows.find_entity(name) is not None, f"authored entity '{name}' exists")
        self.check(bellows.find_entity("Does Not Exist") is None, "find_entity returns None for missing names")
        cameras = bellows.get_entities(bellows.Camera)
        self.check(len(cameras) == 1, "get_entities filters by component")
        self.check(len(bellows.get_entities()) > len(bellows.get_entities("PointLight")) > 0, "get_entities without a filter")
        camera = bellows.primary_camera()
        self.check(camera is not None and camera == cameras[0], "primary_camera")
        self.check(bellows.get_entity(camera.id) == camera, "get_entity by id")
        gravity = bellows.get_gravity()
        self.check(close(gravity, (0.0, -9.81, 0.0), 1e-3), f"default gravity ({gravity})")

    def test_entities_and_hierarchy(self):
        parent = bellows.create_entity("Test Parent")
        child = bellows.create_entity("Test Child", parent)
        grandchild = bellows.create_entity("Test Grandchild")
        grandchild.parent = child
        self.check(child.parent == parent and grandchild.parent == child, "parenting")
        self.check([c.name for c in parent.children] == ["Test Child"], "children")
        self.check(parent.find_child("Test Grandchild") == grandchild, "find_child searches descendants")
        self.check(hash(parent) == hash(bellows.find_entity("Test Parent")) and parent != child, "entity equality and hashing")
        self.check(bool(parent) and parent.valid and "Test Parent" in repr(parent), "entity validity and repr")

        try:
            parent.parent = grandchild
            self.check(False, "hierarchy cycles are rejected")
        except ValueError:
            self.check(True, "hierarchy cycles are rejected")

        parent.name = "Renamed Parent"
        self.check(parent.name == "Renamed Parent", "renaming")

        self.check(parent.keep_across_scenes is False, "entities aren't kept across scenes unless marked")
        parent.keep_across_scenes = True
        self.check(parent.keep_across_scenes, "keep_across_scenes")
        parent.keep_across_scenes = False

        self.check(parent.active and grandchild.active_in_hierarchy, "entities start active")
        parent.active = False
        self.check(not parent.active and grandchild.active and not grandchild.active_in_hierarchy, "active turns an entity off with everything under it")
        parent.active = True
        self.check(grandchild.active_in_hierarchy, "active turns it on again")

        self.check(parent.tags == [] and not parent.has_tag("enemy"), "entities start with no tags")
        self.check(parent.add_tag(" enemy ") and not parent.add_tag("enemy") and child.add_tag("enemy"), "add_tag trims and adds each tag once")
        self.check(parent.add_tag("boss") and parent.tags == ["enemy", "boss"] and parent.has_tag("boss"), "tags keep their order")
        tagged = bellows.find_tagged("enemy")
        self.check([e.name for e in tagged] == ["Renamed Parent", parent.children[0].name], f"find_tagged in hierarchy order ({[e.name for e in tagged]})")
        self.check(parent.remove_tag("boss") and not parent.remove_tag("boss") and parent.tags == ["enemy"], "remove_tag")
        self.check(raises(lambda: parent.add_tag("  "), ValueError) and raises(lambda: parent.add_tag("x" * 65), ValueError), "bad tags are refused")
        self.check(bellows.find_tagged("nobody") == [], "find_tagged with no matches")
        parent.remove_tag("enemy")
        child.remove_tag("enemy")

        parent.position = Vec3(1.0, 2.0, 3.0)
        child.local_position = Vec3(0.0, 1.0, 0.0)
        self.check(close(child.position, (1.0, 3.0, 3.0)), "child world position follows the parent")
        parent.scale = Vec3(2.0)
        self.check(close(child.position, (1.0, 4.0, 3.0)), "parent scale affects children")
        parent.scale = Vec3(1.0)
        parent.rotation = Vec3(0.0, 90.0, 0.0)
        self.check(close(parent.rotation, (0.0, 90.0, 0.0), 1e-3), "entity rotation in degrees")
        self.check(close(parent.forward, (-1.0, 0.0, 0.0), 1e-4), f"forward ({parent.forward})")
        self.check(close(parent.right, (0.0, 0.0, -1.0), 1e-4) and close(parent.up, (0.0, 1.0, 0.0), 1e-4), "right and up")
        parent.rotation = Vec3(0.0)
        parent.rotate(Vec3(0.0, 0.0, 90.0))
        self.check(close(parent.rotation, (0.0, 0.0, 90.0), 1e-3), "rotate")
        parent.translate(Vec3(1.0, 0.0, 0.0))
        self.check(close(parent.position, (2.0, 2.0, 3.0)), "translate")
        parent.look_at(Vec3(2.0, 2.0, -10.0))
        self.check(close(parent.forward, (0.0, 0.0, -1.0), 1e-4), "look_at")

        transform = parent.transform
        transform.position = Vec3(5.0, 0.0, 0.0)
        self.check(close(transform.translation, (5.0, 0.0, 0.0)), "Transform position and translation")
        transform.rotation_degrees = Vec3(0.0, 180.0, 0.0)
        self.check(close(abs(transform.rotation[1]), math.pi, 1e-3) or close(transform.forward, (0.0, 0.0, 1.0), 1e-4), "Transform rotation in radians")
        transform.quaternion = Quat()
        self.check(close(transform.forward, (0.0, 0.0, -1.0)), "Transform quaternion")
        transform.scale = Vec3(1.0, 2.0, 1.0)
        self.check(close(transform.scale, (1.0, 2.0, 1.0)), "Transform scale")
        self.check(close(child.transform.world_position, child.position), "Transform world_position")
        self.check(close(transform.right, (1.0, 0.0, 0.0)) and close(transform.up, (0.0, 1.0, 0.0)), "Transform axes")

        child.parent = None
        self.check(child.parent is None and parent.children == [], "unparenting")
        for entity in (grandchild, child, parent):
            entity.destroy()

    def test_groups(self):
        """Hierarchy groups: top-level entities filed under named folders; children follow them."""
        self.check(bellows.group("Test Bays") is None, "group() finds nothing before it exists")
        bays = bellows.create_group(" Test Bays ", "anchor")
        self.check(bays.name == "Test Bays" and bays.icon == "anchor" and bays.valid, "create_group trims the name and sets the icon")
        self.check(bellows.group("test bays") == bays and bays in bellows.groups(), "groups are found in any letter case")
        self.check(raises(lambda: bellows.create_group("TEST BAYS"), ValueError), "a name another group has is refused")
        self.check(raises(lambda: bellows.create_group("  "), ValueError) and raises(lambda: bellows.create_group("Odd", "no-icon"), ValueError),
                   "bad names and icons are refused")

        bay = bellows.create_entity("Test Bay")
        arm = bellows.create_entity("Test Bay Arm", bay)
        self.check(bay.group is None and not bay.is_in_group("Test Bays"), "entities start in no group")
        self.check(bays.add_entity(bay) and not bays.add_entity(bay), "add_entity files a top-level entity once")
        self.check(bay.group == bays and arm.group == bays and arm.is_in_group("TEST BAYS") and bays.has_entity(arm), "a child follows its parent's group")
        self.check(bays.entities() == [bay] and bays.all_entities() == [bay, arm], "entities and all_entities")
        self.check(raises(lambda: bays.add_entity(arm), ValueError), "a child can't be filed by itself")

        bays.note = "Where ships dock"
        bays.color = Vec3(2.0, 0.5, -1.0)
        bays.name = "Test Docks"
        self.check(bays.note == "Where ships dock" and close(bays.color, (1.0, 0.5, 0.0)) and bellows.group("Test Docks") == bays,
                   "note, color (kept from 0 to 1) and renaming")
        self.check(raises(lambda: setattr(bays, "icon", "nope"), ValueError) and raises(lambda: setattr(bays, "note", "n" * 201), ValueError),
                   "bad icons and long notes are refused")

        self.check(not bays.hidden_in_editor and not bays.locked_in_editor, "groups start shown and unlocked in the editor")
        bays.hidden_in_editor = True
        bays.locked_in_editor = True
        self.check(bays.hidden_in_editor and bays.locked_in_editor and bay.valid, "hidden_in_editor and locked_in_editor (the game still has the entities)")
        bays.hidden_in_editor = False
        bays.locked_in_editor = False

        spare = bellows.create_group("Test Spare")
        bay.group = spare
        self.check(spare.entities() == [bay] and bays.entities() == [], "setting entity.group moves it between groups")
        self.check(not bays.remove_entity(bay) and spare.remove_entity(bay) and bay.group is None, "remove_entity")

        spare.delete()
        self.check(not spare.valid and raises(lambda: spare.name, RuntimeError), "a deleted group's handle says so")
        bays.add_entity(bay)
        bays.delete()
        self.check(bay.valid and bay.group is None and bellows.group("Test Docks") is None, "deleting a group leaves its entities in none")
        bay.destroy()

    def test_accessibility(self):
        """The player's accessibility settings and controls, put back as they were at the end."""
        bellows.reset_accessibility()
        bellows.reset_controls()
        self.check(close(bellows.text_scale(), 1.0) and bellows.color_blind_mode() == "none" and not bellows.reduce_motion(), "accessibility defaults")
        self.check(not bellows.high_contrast() and bellows.subtitles_on() and close(bellows.subtitle_scale(), 1.0), "subtitle defaults")
        bellows.set_text_scale(1.5)
        bellows.set_color_blind_mode("Deuteranopia", 0.5)
        bellows.set_reduce_motion(True)
        bellows.set_high_contrast(True)
        bellows.set_subtitles_on(False)
        bellows.set_subtitle_scale(2.0)
        bellows.set_subtitle_background(0.25)
        self.check(close(bellows.text_scale(), 1.5) and bellows.color_blind_mode() == "deuteranopia" and close(bellows.color_blind_strength(), 0.5),
                   "set_text_scale and set_color_blind_mode")
        self.check(bellows.reduce_motion() and bellows.high_contrast() and not bellows.subtitles_on(), "reduce motion, High Contrast, subtitles off")
        self.check(close(bellows.subtitle_scale(), 2.0) and close(bellows.subtitle_background(), 0.25), "subtitle size and box")
        self.check(raises(lambda: bellows.set_text_scale(4.0), ValueError) and close(bellows.text_scale(), 1.5), "text scale stays 0.5 to 3")
        self.check(raises(lambda: bellows.set_color_blind_mode("purple"), ValueError), "unknown color-blind modes raise")
        self.check(raises(lambda: bellows.set_color_blind_mode("protanopia", 2.0), ValueError), "color-blind strength stays 0 to 1")
        self.check(raises(lambda: bellows.set_subtitle_background(-0.5), ValueError), "subtitle background stays 0 to 1")
        bellows.reset_accessibility()
        self.check(close(bellows.text_scale(), 1.0) and bellows.color_blind_mode() == "none" and not bellows.high_contrast(), "reset_accessibility")

        bellows.show_subtitle("Hello there", 2.0, "Guide")
        self.check(raises(lambda: bellows.show_subtitle("", 1.0), ValueError), "an empty subtitle raises")
        self.check(raises(lambda: bellows.show_subtitle("Too long", 900.0), ValueError), "subtitles show at most 600 seconds")
        bellows.clear_subtitles()

        self.check(bellows.action_binding("jump") == "Key:Space" and bellows.action_binding("jump", "gamepad") == "Gamepad:A", "action_binding")
        self.check(bellows.binding_label("Key:LeftShift") == "Left Shift" and bellows.binding_label("Gamepad:A") == "Gamepad A", "binding_label")
        self.check(raises(lambda: bellows.binding_label("Key:NoSuchKey"), ValueError), "binding_label rejects unknown inputs")
        taken = bellows.rebind_action("jump", "Mouse:Left")
        self.check(bellows.action_binding("jump") == "Mouse:Left" and taken == "fire" and bellows.action_binding("fire") == "",
                   f"rebind_action takes the input from another action ({taken!r})")
        self.check(raises(lambda: bellows.rebind_action("no_action", "Key:Q"), ValueError), "rebind_action rejects unknown actions")
        self.check(raises(lambda: bellows.action_binding("jump", "joystick"), ValueError), "action_binding rejects unknown sides")
        self.check(bellows.pressed_binding() == "", "pressed_binding is empty with nothing pressed")
        bellows.reset_controls()
        self.check(bellows.action_binding("jump") == "Key:Space" and bellows.action_binding("fire") == "Mouse:Left", "reset_controls")

    def test_components(self):
        entity = bellows.create_entity("Component Test")
        self.check(entity.components == ["Transform"], "new entities only have a Transform")
        try:
            entity.remove_component("Transform")
            self.check(False, "the Transform cannot be removed")
        except ValueError:
            self.check(True, "the Transform cannot be removed")
        try:
            entity.add_component("NotAComponent")
            self.check(False, "unknown components are rejected")
        except ValueError:
            self.check(True, "unknown components are rejected")

        renderer = entity.add_component(bellows.MeshRenderer)
        renderer.mesh = "Builtin/Sphere"
        renderer.cast_shadows = False
        renderer.visible = True
        self.check(renderer.mesh == "Builtin/Sphere" and not renderer.cast_shadows and renderer.visible, "MeshRenderer properties")
        self.check(entity.has_component("MeshRenderer") and entity.get_component(bellows.MeshRenderer) is not None, "has/get component")

        camera = entity.add_component(bellows.Camera)
        camera.fov = 70.0
        camera.near_clip = 0.2
        camera.far_clip = 500.0
        camera.projection = "Orthographic"
        self.check(raises(lambda: setattr(camera, "projection", "orthographic"), ValueError) and camera.projection == "Orthographic",
                   "Camera projection rejects a name it doesn't know")
        camera.orthographic_size = 12.0
        camera.primary = False
        self.check(close(camera.fov, 70.0, 1e-3) and close(camera.near_clip, 0.2) and close(camera.far_clip, 500.0), "Camera clip and fov")
        self.check(camera.projection == "Orthographic" and close(camera.orthographic_size, 12.0) and not camera.primary, "Camera projection")

        sun = entity.add_component(bellows.DirectionalLight)
        sun.color, sun.intensity, sun.cast_shadows = Vec3(1.0, 0.9, 0.8), 2.0, False
        self.check(close(sun.color, (1.0, 0.9, 0.8)) and close(sun.intensity, 2.0) and not sun.cast_shadows, "DirectionalLight properties")
        entity.remove_component(bellows.DirectionalLight)

        point = entity.add_component(bellows.PointLight)
        point.color, point.intensity, point.range = Vec3(0.0, 1.0, 0.0), 20.0, 4.0
        self.check(close(point.color, (0.0, 1.0, 0.0)) and close(point.intensity, 20.0) and close(point.range, 4.0), "PointLight properties")

        spot = entity.add_component(bellows.SpotLight)
        spot.color, spot.intensity, spot.range = Vec3(1.0), 30.0, 8.0
        spot.inner_angle, spot.outer_angle = 15.0, 30.0
        self.check(close(spot.inner_angle, 15.0, 1e-3) and close(spot.outer_angle, 30.0, 1e-3) and close(spot.range, 8.0), "SpotLight properties")

        area = entity.add_component(bellows.AreaLight)
        self.check(area.shape == "Rectangle" and area.cast_shadows and not area.two_sided, "AreaLight defaults")
        area.shape, area.color, area.intensity, area.range = "Tube", Vec3(0.2, 0.6, 1.0), 40.0, 6.0
        area.width, area.height, area.radius, area.length = 2.0, 0.75, 0.05, 1.5
        area.two_sided, area.cast_shadows = True, False
        self.check(area.shape == "Tube" and close(area.color, (0.2, 0.6, 1.0)) and close(area.intensity, 40.0) and close(area.range, 6.0)
                   and close(area.width, 2.0) and close(area.height, 0.75) and close(area.radius, 0.05) and close(area.length, 1.5)
                   and area.two_sided and not area.cast_shadows, "AreaLight properties")
        self.check(raises(lambda: setattr(area, "shape", "tube"), ValueError) and area.shape == "Tube", "an unknown area light shape is refused")
        area.radius = -1.0
        self.check(close(area.radius, 0.001), "an area light's size stays above zero")

        gi = entity.add_component(bellows.GIVolume)
        self.check(close(gi.size, (10.0, 4.0, 10.0)) and close(gi.probe_spacing, 1.5) and gi.bounces == 3 and close(gi.intensity, 1.0)
                   and close(gi.fade, 0.5) and not gi.is_baked, "GIVolume defaults")
        gi.size, gi.probe_spacing, gi.bounces, gi.intensity, gi.fade = Vec3(6.0, 3.0, -8.0), 2.0, 2, 1.5, 1.0
        self.check(close(gi.size, (6.0, 3.0, 8.0)) and close(gi.probe_spacing, 2.0) and gi.bounces == 2 and close(gi.intensity, 1.5)
                   and close(gi.fade, 1.0), "GIVolume properties")
        gi.bounces, gi.probe_spacing = 9, 0.0
        self.check(gi.bounces == 4 and close(gi.probe_spacing, 0.1), "a GI volume's bounces and spacing stay in range")
        self.check(raises(lambda: setattr(gi, "size", Vec3(1.0, float("nan"), 1.0)), ValueError), "a GI volume's size must be numbers")

        probe = entity.add_component(bellows.ReflectionProbe)
        self.check(close(probe.size, (10.0, 4.0, 10.0)) and probe.box_projection and close(probe.intensity, 1.0)
                   and close(probe.fade, 0.5) and not probe.is_baked, "ReflectionProbe defaults")
        probe.size, probe.box_projection, probe.intensity, probe.fade = Vec3(-5.0, 3.0, 6.0), False, 0.5, 2.0
        self.check(close(probe.size, (5.0, 3.0, 6.0)) and not probe.box_projection and close(probe.intensity, 0.5)
                   and close(probe.fade, 2.0), "ReflectionProbe properties")
        probe.intensity, probe.fade = -1.0, 500.0
        self.check(close(probe.intensity, 0.0) and close(probe.fade, 100.0), "a reflection probe's intensity and fade stay in range")
        self.check(raises(lambda: setattr(probe, "size", Vec3(float("inf"), 1.0, 1.0)), ValueError), "a reflection probe's size must be numbers")

        sky_entity = bellows.find_entity("Sky")
        sky = sky_entity.get_component(bellows.SkyLight)
        self.check(sky.environment.endswith(".hdr"), f"SkyLight environment ({sky.environment})")
        old_intensity = sky.intensity
        sky.intensity = old_intensity * 1.1
        sky.rotation = 30.0
        sky.skybox_blur = 0.5
        self.check(close(sky.rotation, 30.0, 1e-3) and close(sky.skybox_blur, 0.5), "SkyLight properties")
        sky.intensity = old_intensity
        sky.rotation = 0.0
        sky.skybox_blur = 0.0

        body = entity.add_component(bellows.RigidBody)
        body.type = "Kinematic"
        self.check(raises(lambda: setattr(body, "type", "static"), ValueError) and body.type == "Kinematic",
                   "RigidBody type rejects a name it doesn't know (it used to become Dynamic)")
        body.mass, body.friction, body.restitution = 3.0, 0.4, 0.2
        body.linear_damping, body.angular_damping, body.gravity_scale = 0.1, 0.2, 0.5
        body.is_trigger = False
        body.continuous = True
        self.check(body.continuous, "RigidBody continuous collision")
        body.lock_rotation_x = body.lock_rotation_y = body.lock_rotation_z = True
        self.check(body.type == "Kinematic" and close(body.mass, 3.0) and close(body.gravity_scale, 0.5), "RigidBody properties")
        self.check(body.lock_rotation_x and body.lock_rotation_y and body.lock_rotation_z and not body.is_trigger, "RigidBody locks")

        box = entity.add_component(bellows.BoxCollider)
        box.half_extents, box.offset = Vec3(0.5, 1.0, 0.5), Vec3(0.0, 1.0, 0.0)
        sphere = entity.add_component(bellows.SphereCollider)
        sphere.radius, sphere.offset = 0.75, Vec3(0.0)
        capsule = entity.add_component(bellows.CapsuleCollider)
        capsule.radius, capsule.half_height, capsule.offset = 0.3, 0.6, Vec3(0.0, 0.5, 0.0)
        mesh_collider = entity.add_component(bellows.MeshCollider)
        mesh_collider.use_mesh_renderer = True
        self.check(close(box.half_extents, (0.5, 1.0, 0.5)) and close(sphere.radius, 0.75), "Box and sphere colliders")
        self.check(close(capsule.half_height, 0.6) and close(capsule.offset, (0.0, 0.5, 0.0)) and mesh_collider.use_mesh_renderer, "Capsule and mesh colliders")

        joint = entity.add_component(bellows.Joint)
        self.check(joint.type == "Hinge" and joint.connected_entity is None and joint.motor == "Off" and not joint.broken, "Joint defaults")
        other = bellows.create_entity("Joint Partner")
        joint.type, joint.connected_entity = "Slider", other
        joint.anchor, joint.axis, joint.connected_anchor = Vec3(0.1, 0.2, 0.3), Vec3(1.0, 0.0, 0.0), Vec3(1.0, 2.0, 3.0)
        joint.collide_connected, joint.use_limits = True, True
        joint.min_angle, joint.max_angle, joint.min_position, joint.max_position = -20.0, 70.0, -0.5, 2.5
        joint.swing_limit, joint.twist_limit = 30.0, 15.0
        joint.auto_length, joint.length, joint.spring_frequency, joint.spring_damping = False, 3.0, 4.0, 0.5
        joint.motor, joint.motor_target, joint.motor_max_force = "Velocity", 1.5, 250.0
        joint.break_force, joint.break_torque = 900.0, 80.0
        self.check(joint.type == "Slider" and joint.connected_entity == other and close(joint.anchor, (0.1, 0.2, 0.3)) and close(joint.axis, (1.0, 0.0, 0.0))
                   and close(joint.connected_anchor, (1.0, 2.0, 3.0)) and joint.collide_connected and joint.use_limits, "Joint type, connection and anchors")
        self.check(close(joint.min_angle, -20.0) and close(joint.max_angle, 70.0) and close(joint.min_position, -0.5) and close(joint.max_position, 2.5)
                   and close(joint.swing_limit, 30.0) and close(joint.twist_limit, 15.0), "Joint limits")
        self.check(not joint.auto_length and close(joint.length, 3.0) and close(joint.spring_frequency, 4.0) and close(joint.spring_damping, 0.5)
                   and joint.motor == "Velocity" and close(joint.motor_target, 1.5) and close(joint.motor_max_force, 250.0)
                   and close(joint.break_force, 900.0) and close(joint.break_torque, 80.0), "Joint length, spring, motor and breaking")
        self.check(raises(lambda: setattr(joint, "type", "hinge"), ValueError) and raises(lambda: setattr(joint, "motor", "Turbo"), ValueError)
                   and raises(lambda: setattr(joint, "max_angle", 270.0), ValueError) and raises(lambda: setattr(joint, "length", 0.0), ValueError)
                   and raises(lambda: setattr(joint, "connected_entity", entity), ValueError) and joint.type == "Slider", "Joint rejects bad values")
        joint.connected_entity = None
        self.check(joint.connected_entity is None and joint.angle == 0.0 and joint.position == 0.0, "a Joint joins the world, and reads 0 outside play")
        other.destroy()

        ragdoll = entity.add_component(bellows.Ragdoll)
        self.check(not ragdoll.active and not ragdoll.is_ragdoll and ragdoll.parts == [] and close(ragdoll.mass, 70.0)
                   and close(ragdoll.blend_time, 0.3) and not ragdoll.bodies_collide, "Ragdoll defaults")
        ragdoll.mass, ragdoll.blend_time, ragdoll.friction = 55.0, 0.5, 0.8
        ragdoll.linear_damping, ragdoll.angular_damping, ragdoll.bodies_collide = 0.1, 0.6, True
        self.check(close(ragdoll.mass, 55.0) and close(ragdoll.blend_time, 0.5) and close(ragdoll.friction, 0.8) and close(ragdoll.linear_damping, 0.1)
                   and close(ragdoll.angular_damping, 0.6) and ragdoll.bodies_collide, "Ragdoll mass, blend, friction, damping and collision")
        self.check(raises(lambda: setattr(ragdoll, "mass", 0.0), ValueError) and raises(lambda: setattr(ragdoll, "blend_time", -1.0), ValueError)
                   and raises(ragdoll.create_from_skeleton, ValueError) and raises(lambda: ragdoll.add_impulse(Vec3(0.0, 1.0, 0.0)), ValueError)
                   and close(ragdoll.mass, 55.0), "Ragdoll rejects bad values, a model with no skeleton, and pushes while it's off")

        walker = bellows.create_entity("Character Controller Test")
        walker.position = Vec3(-60.0, 50.0, -60.0)
        controller = walker.add_component(bellows.CharacterController)
        self.check(close(controller.radius, 0.3) and close(controller.height, 1.8) and close(controller.offset, (0.0, 0.9, 0.0))
                   and close(controller.max_slope, 45.0) and close(controller.step_height, 0.3) and close(controller.gravity_scale, 1.0)
                   and close(controller.mass, 70.0) and close(controller.push_strength, 100.0), "CharacterController defaults")
        controller.radius, controller.height, controller.offset = 0.4, 2.0, Vec3(0.0, 1.0, 0.0)
        controller.max_slope, controller.step_height, controller.gravity_scale = 35.0, 0.25, 2.0
        controller.mass, controller.push_strength = 80.0, 0.0
        self.check(close(controller.radius, 0.4) and close(controller.height, 2.0) and close(controller.offset, (0.0, 1.0, 0.0))
                   and close(controller.max_slope, 35.0) and close(controller.step_height, 0.25) and close(controller.gravity_scale, 2.0)
                   and close(controller.mass, 80.0) and close(controller.push_strength, 0.0), "CharacterController properties")
        controller.radius = 1.5
        self.check(close(controller.height, 3.0), "a CharacterController's height grows to twice its radius")
        self.check(raises(lambda: setattr(controller, "max_slope", 95.0), ValueError) and raises(lambda: setattr(controller, "radius", 0.0), ValueError)
                   and raises(lambda: setattr(controller, "velocity", Vec3(float("nan"), 0.0, 0.0)), ValueError)
                   and raises(lambda: controller.jump(-1.0), ValueError) and close(controller.max_slope, 35.0), "CharacterController rejects bad values")
        walker.destroy()

        source = entity.add_component(bellows.AudioSource)
        source.clip, source.volume, source.pitch = "Audio/Chime.wav", 0.5, 1.2
        source.loop, source.play_on_start, source.spatial = True, False, True
        source.min_distance, source.max_distance = 2.0, 30.0
        self.check(source.clip == "Audio/Chime.wav" and close(source.pitch, 1.2) and source.loop and source.spatial, "AudioSource properties")
        animator = entity.add_component(bellows.Animator)
        self.check(animator.start_clip == "" and animator.play_on_start and animator.loop and close(animator.speed, 1.0), "Animator defaults")
        animator.start_clip, animator.play_on_start, animator.loop, animator.speed = "Run", False, False, -2.0
        self.check(animator.start_clip == "Run" and not animator.play_on_start and not animator.loop and close(animator.speed, -2.0),
                   "Animator properties")
        self.check(raises(lambda: setattr(animator, "speed", 11.0), ValueError) and raises(lambda: setattr(animator, "speed", float("nan")), ValueError),
                   "Animator speed limits")
        self.check(not animator.root_motion and animator.root_bone == "" and not animator.vertical_root_motion, "Animator root motion defaults")
        animator.root_motion, animator.root_bone, animator.vertical_root_motion = True, "Hips", True
        self.check(animator.root_motion and animator.root_bone == "Hips" and animator.vertical_root_motion, "Animator root motion properties")
        self.check(raises(lambda: setattr(animator, "root_bone", "x" * 257), ValueError), "a root bone name is at most 256 characters")
        animator.root_motion, animator.root_bone, animator.vertical_root_motion = False, "", False
        # The test entity's sphere has no skeleton: nothing to play, and no clips or bones.
        self.check(animator.clips == [] and animator.bones == [] and animator.clip == "" and not animator.playing, "an Animator without a skeleton")
        self.check(raises(lambda: animator.play("Run"), ValueError), "an Animator without a skeleton can't play")
        self.check(raises(lambda: animator.events(), ValueError), "an Animator without a skeleton has no clip events")
        self.check(animator.layers == [] and raises(lambda: animator.layer_weight("Upper Body"), ValueError)
                   and raises(lambda: animator.stop_layer("Upper Body"), ValueError), "an Animator without layers")
        self.check(animator.parameters == [] and animator.blend_spaces == [] and raises(lambda: animator.set_parameter("speed", 1.0), ValueError),
                   "an Animator without parameters or blend spaces")
        self.check(animator.clip_sources == [], "Animator clip_sources default")
        animator.clip_sources = ["Models/Animations.glb"]
        self.check(animator.clip_sources == ["Models/Animations.glb"] and animator.clips == [], "Animator clip_sources (no skeleton here, so no clips)")
        self.check(raises(lambda: setattr(animator, "clip_sources", [""]), ValueError)
                   and raises(lambda: setattr(animator, "clip_sources", ["Models/A.glb"] * 17), ValueError), "Animator clip_sources limits")
        animator.clip_sources = []
        self.check(animator.ik_chains == [] and raises(lambda: animator.set_ik_target("Left Hand", bellows.Vec3(0, 1, 0)), ValueError)
                   and raises(lambda: animator.ik_weight("Left Hand"), ValueError) and raises(lambda: animator.ik_grounded("Left Foot"), ValueError)
                   and raises(lambda: animator.ik_bend("Left Foot"), ValueError) and raises(lambda: animator.set_ik_bend("Left Foot", "Forward"), ValueError),
                   "an Animator without IK chains")
        self.check(animator.states == [] and animator.state == "" and raises(lambda: animator.trigger("jump"), ValueError)
                   and raises(lambda: animator.set_flag("grounded", True), ValueError), "an Animator without a state machine")
        timeline = entity.add_component(bellows.Timeline)
        self.check(timeline.timeline == "" and timeline.play_on_start and close(timeline.speed, 1.0) and not timeline.playing
                   and close(timeline.time, 0.0) and close(timeline.length, 0.0) and not timeline.loop, "Timeline defaults")
        timeline.timeline, timeline.play_on_start, timeline.speed = "Timelines/Lift.btimeline", False, 2.5
        self.check(timeline.timeline == "Timelines/Lift.btimeline" and not timeline.play_on_start and close(timeline.speed, 2.5)
                   and close(timeline.length, 2.0) and not timeline.loop, "Timeline properties, and its timeline's length")
        self.check(raises(lambda: setattr(timeline, "timeline", "Models/Lantern.glb"), ValueError) and raises(lambda: setattr(timeline, "speed", -1.0), ValueError)
                   and raises(lambda: setattr(timeline, "speed", 11.0), ValueError) and raises(lambda: setattr(timeline, "time", 3.0), ValueError)
                   and raises(lambda: setattr(timeline, "time", float("nan")), ValueError) and timeline.timeline == "Timelines/Lift.btimeline",
                   "Timeline rejects bad values")
        timeline.time = 1.5
        self.check(close(timeline.time, 1.5) and not timeline.playing, "a Timeline's time jumps")
        timeline.stop()
        self.check(close(timeline.time, 0.0), "stop goes back to the start")
        timeline.timeline = ""
        self.check(raises(timeline.play, ValueError), "a Timeline with nothing to play refuses play")
        agent = entity.add_component(bellows.NavAgent)
        self.check(close(agent.speed, 3.5) and close(agent.acceleration, 8.0) and close(agent.radius, 0.4) and close(agent.height, 1.8)
                   and close(agent.base_offset, 0.0) and close(agent.stopping_distance, 0.1) and close(agent.turn_speed, 720.0) and agent.avoid_others,
                   "NavAgent defaults")
        agent.speed, agent.acceleration, agent.radius, agent.height = 2.0, 20.0, 0.3, 1.2
        agent.base_offset, agent.stopping_distance, agent.turn_speed, agent.avoid_others = 0.6, 0.5, 0.0, False
        self.check(close(agent.speed, 2.0) and close(agent.acceleration, 20.0) and close(agent.radius, 0.3) and close(agent.height, 1.2)
                   and close(agent.base_offset, 0.6) and close(agent.stopping_distance, 0.5) and close(agent.turn_speed, 0.0) and not agent.avoid_others,
                   "NavAgent properties")
        self.check(raises(lambda: setattr(agent, "speed", 101.0), ValueError) and raises(lambda: setattr(agent, "radius", 0.0), ValueError)
                   and raises(lambda: setattr(agent, "base_offset", -21.0), ValueError) and raises(lambda: setattr(agent, "height", float("nan")), ValueError),
                   "NavAgent limits")
        self.check(close(agent.velocity, (0.0, 0.0, 0.0)), "a NavAgent with nowhere to go stands still")
        link = entity.add_component(bellows.NavLink)
        self.check(close(link.end, (0.0, 0.0, -2.0)) and link.two_way and link.kind == "Jump", "NavLink defaults")
        link.end, link.two_way, link.kind = bellows.Vec3(0.5, 3.0, 0.0), False, "Climb"
        self.check(close(link.end, (0.5, 3.0, 0.0)) and not link.two_way and link.kind == "Climb", "NavLink properties")
        self.check(raises(lambda: setattr(link, "end", bellows.Vec3(40.0, 0.0, 0.0)), ValueError)
                   and raises(lambda: setattr(link, "end", bellows.Vec3(float("nan"), 0.0, 0.0)), ValueError)
                   and raises(lambda: setattr(link, "kind", "Fly"), ValueError) and link.kind == "Climb", "NavLink limits")
        attachment = entity.add_component(bellows.BoneAttachment)
        self.check(attachment.bone == "" and attachment.bone_names == [] and not attachment.attached, "BoneAttachment defaults")
        attachment.bone = "RightHand"
        self.check(attachment.bone == "RightHand" and not attachment.attached, "BoneAttachment keeps a bone while its parent has no skinned model")
        listener = entity.add_component(bellows.AudioListener)
        listener.active = False
        self.check(not listener.active, "AudioListener properties")
        emitter = entity.add_component(bellows.ParticleEmitter)
        self.check(emitter.play_on_start and emitter.looping and close(emitter.rate, 20.0) and emitter.burst == 0 and emitter.max_particles == 1000
                   and emitter.shape == "point" and emitter.blend == "additive" and emitter.texture == "" and emitter.world_space,
                   "ParticleEmitter defaults")
        self.check(emitter.is_playing, "a ParticleEmitter that plays on start counts as playing before its first frame")
        emitter.duration, emitter.rate, emitter.burst, emitter.max_particles = 2.0, 50.0, 12, 300
        emitter.lifetime, emitter.lifetime_variation, emitter.speed, emitter.speed_variation = 1.5, 0.1, 4.0, 0.5
        emitter.spread_angle, emitter.shape, emitter.shape_size = 90.0, "box", Vec3(1.0, 0.5, 2.0)
        emitter.gravity_scale, emitter.drag, emitter.start_size, emitter.end_size = -0.5, 0.25, 0.4, 0.1
        emitter.start_color, emitter.end_color = Vec4(0.2, 0.4, 0.6, 1.0), Vec4(0.1, 0.1, 0.1, 0.0)
        emitter.intensity, emitter.blend, emitter.texture, emitter.world_space = 3.0, "alpha", "Textures/GroundTiles.png", False
        emitter.play_on_start, emitter.looping = False, False
        self.check(close(emitter.duration, 2.0) and close(emitter.rate, 50.0) and emitter.burst == 12 and emitter.max_particles == 300
                   and close(emitter.lifetime, 1.5) and close(emitter.lifetime_variation, 0.1) and close(emitter.speed, 4.0)
                   and close(emitter.speed_variation, 0.5) and close(emitter.spread_angle, 90.0) and emitter.shape == "box"
                   and close(emitter.shape_size, (1.0, 0.5, 2.0)) and close(emitter.gravity_scale, -0.5) and close(emitter.drag, 0.25)
                   and close(emitter.start_size, 0.4) and close(emitter.end_size, 0.1) and close(emitter.start_color, (0.2, 0.4, 0.6, 1.0))
                   and close(emitter.end_color, (0.1, 0.1, 0.1, 0.0)) and close(emitter.intensity, 3.0) and emitter.blend == "alpha"
                   and emitter.texture == "Textures/GroundTiles.png" and not emitter.world_space and not emitter.play_on_start and not emitter.looping,
                   "ParticleEmitter properties")
        self.check(raises(lambda: setattr(emitter, "rate", -1.0), ValueError) and raises(lambda: setattr(emitter, "spread_angle", 181.0), ValueError)
                   and raises(lambda: setattr(emitter, "max_particles", 10001), ValueError) and raises(lambda: setattr(emitter, "shape", "donut"), ValueError)
                   and raises(lambda: setattr(emitter, "blend", "glow"), ValueError) and raises(lambda: setattr(emitter, "lifetime", float("nan")), ValueError)
                   and raises(lambda: emitter.emit(-1), ValueError),
                   "ParticleEmitter limits")
        self.check(not emitter.outward and emitter.facing == "camera" and emitter.size_curve == [] and emitter.color_gradient == []
                   and emitter.flipbook_columns == 1 and emitter.flipbook_rows == 1 and close(emitter.flipbook_fps, 0.0)
                   and not emitter.flipbook_random_start and close(emitter.noise_strength, 0.0) and close(emitter.spin_speed, 0.0),
                   "ParticleEmitter effect defaults")
        emitter.shape, emitter.outward, emitter.facing, emitter.stretch_amount = "ring", True, "stretched", 0.3
        emitter.noise_strength, emitter.noise_frequency, emitter.noise_speed = 2.5, 0.75, 1.25
        emitter.start_rotation, emitter.rotation_variation, emitter.spin_speed, emitter.spin_variation = 30.0, 15.0, -120.0, 40.0
        emitter.flipbook_columns, emitter.flipbook_rows, emitter.flipbook_fps, emitter.flipbook_random_start = 4, 2, 12.0, True
        emitter.size_curve = [[0.5, 2.0], [0.0, 0.0], [1.0, 0.0]]
        emitter.color_gradient = [[0.0, 1.0, 1.0, 1.0, 1.0], [1.0, 0.0, 0.5, 1.0]]
        self.check(emitter.shape == "ring" and emitter.outward and emitter.facing == "stretched" and close(emitter.stretch_amount, 0.3)
                   and close(emitter.noise_strength, 2.5) and close(emitter.noise_frequency, 0.75) and close(emitter.noise_speed, 1.25)
                   and close(emitter.start_rotation, 30.0) and close(emitter.rotation_variation, 15.0) and close(emitter.spin_speed, -120.0)
                   and close(emitter.spin_variation, 40.0) and emitter.flipbook_columns == 4 and emitter.flipbook_rows == 2
                   and close(emitter.flipbook_fps, 12.0) and emitter.flipbook_random_start,
                   "ParticleEmitter effect properties")
        self.check([[round(n, 3) for n in key] for key in emitter.size_curve] == [[0.0, 0.0], [0.5, 2.0], [1.0, 0.0]],
                   "a size_curve's keys are put in time order")
        self.check([[round(n, 3) for n in key] for key in emitter.color_gradient] == [[0.0, 1.0, 1.0, 1.0, 1.0], [1.0, 0.0, 0.5, 1.0, 1.0]],
                   "a color_gradient key without alpha gets alpha 1")
        self.check(raises(lambda: setattr(emitter, "facing", "sideways"), ValueError) and raises(lambda: setattr(emitter, "shape", "cube"), ValueError)
                   and raises(lambda: setattr(emitter, "size_curve", [[1.5, 1.0]]), ValueError)
                   and raises(lambda: setattr(emitter, "size_curve", [[0.0, 1.0]] * 9), ValueError)
                   and raises(lambda: setattr(emitter, "size_curve", 3.0), ValueError)
                   and raises(lambda: setattr(emitter, "color_gradient", [[0.0, 2.0, 0.0, 0.0, 1.0]]), ValueError)
                   and raises(lambda: setattr(emitter, "color_gradient", [[0.0, 1.0]]), ValueError)
                   and raises(lambda: setattr(emitter, "flipbook_columns", 0), ValueError) and raises(lambda: setattr(emitter, "flipbook_rows", 17), ValueError)
                   and raises(lambda: setattr(emitter, "rotation_variation", 181.0), ValueError),
                   "ParticleEmitter effect limits")
        emitter.size_curve, emitter.color_gradient = [], []
        self.check(emitter.size_curve == [] and emitter.color_gradient == [], "an empty list turns a curve off")
        self.check(not emitter.is_playing and emitter.particle_count == 0, "a ParticleEmitter that doesn't play on start waits")
        emitter.play()
        self.check(emitter.is_playing, "ParticleEmitter.play")
        emitter.emit(5)
        emitter.stop(clear=True)
        self.check(not emitter.is_playing and emitter.particle_count == 0, "ParticleEmitter.stop")
        self.check(not emitter.simulate_on_gpu and raises(lambda: setattr(emitter, "burst", 10001), ValueError), "ParticleEmitter on the CPU")
        emitter.simulate_on_gpu = True
        emitter.max_particles, emitter.rate, emitter.burst = 500000, 200000.0, 20000
        self.check(emitter.simulate_on_gpu and emitter.max_particles == 500000 and close(emitter.rate, 200000.0) and emitter.burst == 20000
                   and raises(lambda: setattr(emitter, "max_particles", 1000001), ValueError), "ParticleEmitter on the GPU and its limits")
        emitter.simulate_on_gpu = False
        self.check(not emitter.simulate_on_gpu and emitter.max_particles == 10000 and close(emitter.rate, 10000.0) and emitter.burst == 10000,
                   "a ParticleEmitter back on the CPU brings its counts down to the CPU's limits")
        self.check(emitter.look == "sprite" and emitter.meshes == [] and not emitter.mesh_parts and emitter.mesh_material == ""
                   and emitter.collision == "none" and close(emitter.bounce, 0.3) and close(emitter.friction, 0.5)
                   and close(emitter.min_impact_speed, 1.0) and not emitter.dust and close(emitter.dust_size, 0.6)
                   and emitter.landing_sound == "" and close(emitter.landing_volume, 1.0) and close(emitter.landing_pitch_variation, 0.15),
                   "ParticleEmitter debris defaults")
        emitter.simulate_on_gpu = True
        emitter.look = "mesh"
        self.check(emitter.look == "mesh" and not emitter.simulate_on_gpu, "the mesh look moves its particles on the CPU")
        emitter.meshes = ["Builtin/Cube", "Builtin/Sphere"]
        emitter.mesh_parts, emitter.mesh_material = True, "Materials/Brick.bmat"
        emitter.world_space = False
        emitter.collision = "light"
        emitter.bounce, emitter.friction, emitter.min_impact_speed = 0.6, 0.2, 2.5
        emitter.dust, emitter.dust_color, emitter.dust_size = True, Vec4(0.5, 0.4, 0.3, 0.8), 1.2
        emitter.landing_sound, emitter.landing_volume, emitter.landing_pitch_variation = "Audio/Beep.wav", 0.5, 0.25
        self.check(emitter.meshes == ["Builtin/Cube", "Builtin/Sphere"] and emitter.mesh_parts and emitter.mesh_material == "Materials/Brick.bmat"
                   and emitter.collision == "light" and emitter.world_space and close(emitter.bounce, 0.6) and close(emitter.friction, 0.2)
                   and close(emitter.min_impact_speed, 2.5) and emitter.dust and close(emitter.dust_color, (0.5, 0.4, 0.3, 0.8))
                   and close(emitter.dust_size, 1.2) and emitter.landing_sound == "Audio/Beep.wav" and close(emitter.landing_volume, 0.5)
                   and close(emitter.landing_pitch_variation, 0.25),
                   "ParticleEmitter debris properties (colliding chunks stay in world space)")
        emitter.collision = "full"
        self.check(emitter.max_particles == 200, f"full collision holds max_particles to 200 rigid bodies ({emitter.max_particles})")
        self.check(raises(lambda: setattr(emitter, "look", "voxel"), ValueError) and raises(lambda: setattr(emitter, "collision", "sticky"), ValueError)
                   and raises(lambda: setattr(emitter, "simulate_on_gpu", True), ValueError)
                   and raises(lambda: setattr(emitter, "world_space", False), ValueError)
                   and raises(lambda: setattr(emitter, "meshes", ["Builtin/Cube"] * 17), ValueError)
                   and raises(lambda: setattr(emitter, "bounce", 1.5), ValueError) and raises(lambda: setattr(emitter, "friction", -0.1), ValueError)
                   and raises(lambda: setattr(emitter, "dust_size", float("nan")), ValueError)
                   and raises(lambda: setattr(emitter, "landing_pitch_variation", 2.0), ValueError),
                   "ParticleEmitter debris limits")
        emitter.collision, emitter.look = "none", "sprite"
        self.check(emitter.draw_shader == "" and emitter.motion_shader == "" and emitter.draw_shader_parameters == []
                   and emitter.draw_shader_errors == [] and emitter.motion_shader_errors == [], "ParticleEmitter shaders start empty")
        emitter.draw_shader = "Shaders/Particle Tint.bshader"
        emitter.motion_shader = "Shaders/Particle Drift.bshader"
        self.check(emitter.draw_shader == "Shaders/Particle Tint.bshader" and emitter.draw_shader_parameters == ["tint", "grow"]
                   and emitter.motion_shader == "Shaders/Particle Drift.bshader" and emitter.motion_shader_parameters == ["drift"]
                   and close(emitter.get_draw_shader_parameter("tint"), (1.0, 1.0, 1.0)) and close(emitter.get_motion_shader_parameter("drift"), (1.0, 0.0, 0.0)),
                   "ParticleEmitter draw_shader and motion_shader")
        emitter.set_draw_shader_parameter("tint", Vec3(1.0, 0.25, 0.5))
        emitter.set_draw_shader_parameter("grow", 1.5)
        emitter.set_motion_shader_parameter("drift", Vec3(0.0, 2.0, 0.0))
        self.check(close(emitter.get_draw_shader_parameter("tint"), (1.0, 0.25, 0.5)) and close(emitter.get_draw_shader_parameter("grow"), 1.5)
                   and close(emitter.get_motion_shader_parameter("drift"), (0.0, 2.0, 0.0)), "ParticleEmitter shader parameters")
        self.check(raises(lambda: setattr(emitter, "draw_shader", "Shaders/Particle Drift.bshader"), ValueError)
                   and raises(lambda: setattr(emitter, "motion_shader", "Shaders/Particle Tint.bshader"), ValueError)
                   and raises(lambda: setattr(emitter, "draw_shader", "Shaders/Shimmer.bshader"), ValueError)
                   and raises(lambda: emitter.set_draw_shader_parameter("tnt", 1.0), ValueError),
                   "ParticleEmitter shaders take only their own kind")
        emitter.draw_shader, emitter.motion_shader = "", ""
        self.check(emitter.draw_shader == "" and emitter.motion_shader == "" and emitter.draw_shader_parameters == [], "ParticleEmitter shaders cleared")
        trail = entity.add_component(bellows.Trail)
        self.check(trail.emitting and close(trail.lifetime, 0.5) and close(trail.min_distance, 0.05) and trail.max_points == 256
                   and close(trail.start_width, 0.2) and close(trail.end_width, 0.0) and trail.width_curve == [] and trail.color_gradient == []
                   and trail.blend == "additive" and trail.texture == "" and trail.texture_mode == "stretch" and close(trail.tile_length, 1.0)
                   and trail.facing == "camera",
                   "Trail defaults")
        trail.emitting, trail.lifetime, trail.min_distance, trail.max_points = False, 1.5, 0.1, 64
        trail.start_width, trail.end_width, trail.intensity, trail.blend = 0.5, 0.1, 3.0, "alpha"
        trail.start_color, trail.end_color = Vec4(1.0, 0.5, 0.0, 1.0), Vec4(0.0, 0.0, 1.0, 0.0)
        trail.texture, trail.texture_mode, trail.tile_length = "Textures/GroundTiles.png", "tile", 0.5
        trail.width_curve = [[1.0, 0.0], [0.0, 1.0]]
        trail.facing = "ground"
        trail.color_gradient = [[0.0, 1.0, 1.0, 1.0], [1.0, 0.2, 0.4, 1.0, 0.0]]
        self.check(not trail.emitting and close(trail.lifetime, 1.5) and close(trail.min_distance, 0.1) and trail.max_points == 64
                   and close(trail.start_width, 0.5) and close(trail.end_width, 0.1) and close(trail.intensity, 3.0) and trail.blend == "alpha"
                   and close(trail.start_color, (1.0, 0.5, 0.0, 1.0)) and close(trail.end_color, (0.0, 0.0, 1.0, 0.0))
                   and trail.texture == "Textures/GroundTiles.png" and trail.texture_mode == "tile" and close(trail.tile_length, 0.5)
                   and trail.facing == "ground"
                   and [[round(n, 3) for n in key] for key in trail.width_curve] == [[0.0, 1.0], [1.0, 0.0]]
                   and [[round(n, 3) for n in key] for key in trail.color_gradient] == [[0.0, 1.0, 1.0, 1.0, 1.0], [1.0, 0.2, 0.4, 1.0, 0.0]],
                   "Trail properties")
        self.check(raises(lambda: setattr(trail, "lifetime", 0.0), ValueError) and raises(lambda: setattr(trail, "max_points", 1), ValueError)
                   and raises(lambda: setattr(trail, "texture_mode", "wrap"), ValueError)
                   and raises(lambda: setattr(trail, "facing", "sideways"), ValueError) and raises(lambda: setattr(trail, "blend", "glow"), ValueError)
                   and raises(lambda: setattr(trail, "start_width", float("nan")), ValueError)
                   and raises(lambda: setattr(trail, "width_curve", [[0.5, 2000.0]]), ValueError),
                   "Trail limits")
        trail.clear()
        self.check(trail.point_count == 0, "Trail.clear and point_count")
        self.check(trail.shader == "" and trail.shader_parameters == [], "Trail shader starts empty")
        trail.shader = "Shaders/Particle Tint.bshader"
        trail.set_shader_parameter("tint", Vec3(0.0, 1.0, 0.0))
        self.check(trail.shader == "Shaders/Particle Tint.bshader" and close(trail.get_shader_parameter("tint"), (0.0, 1.0, 0.0))
                   and close(trail.get_shader_parameter("grow"), 1.0) and isinstance(trail.shader_errors, list), "Trail shader")
        self.check(raises(lambda: setattr(trail, "shader", "Shaders/Particle Drift.bshader"), ValueError), "a Trail takes particle_draw shaders")
        beam = entity.add_component(bellows.Beam)
        self.check(beam.active and beam.end_mode == "point" and close(beam.end_point, (0.0, 0.0, -5.0)) and beam.target is None
                   and close(beam.length, 20.0) and close(beam.start_width, 0.15) and beam.blend == "additive" and beam.segments == 24
                   and close(beam.noise_amplitude, 0.0) and close(beam.scroll_speed, 0.0), "Beam defaults")
        other = bellows.create_entity("Beam Target")
        beam.end_mode, beam.target, beam.end_point, beam.length = "entity", other, Vec3(1.0, 2.0, 3.0), 12.5
        beam.start_width, beam.end_width, beam.intensity, beam.blend = 0.3, 0.1, 5.0, "alpha"
        beam.start_color, beam.end_color = Vec4(1.0, 0.0, 0.0, 1.0), Vec4(0.0, 0.0, 1.0, 0.5)
        beam.texture, beam.tile_length, beam.scroll_speed = "Textures/GroundTiles.png", 0.5, -2.0
        beam.segments, beam.noise_amplitude, beam.noise_frequency, beam.noise_speed = 40, 0.2, 3.0, 9.0
        self.check(beam.end_mode == "entity" and beam.target == other and close(beam.end_point, (1.0, 2.0, 3.0)) and close(beam.length, 12.5)
                   and close(beam.start_width, 0.3) and close(beam.end_width, 0.1) and close(beam.intensity, 5.0) and beam.blend == "alpha"
                   and close(beam.start_color, (1.0, 0.0, 0.0, 1.0)) and close(beam.end_color, (0.0, 0.0, 1.0, 0.5))
                   and beam.texture == "Textures/GroundTiles.png" and close(beam.tile_length, 0.5) and close(beam.scroll_speed, -2.0)
                   and beam.segments == 40 and close(beam.noise_amplitude, 0.2) and close(beam.noise_frequency, 3.0) and close(beam.noise_speed, 9.0),
                   "Beam properties")
        self.check(raises(lambda: setattr(beam, "end_mode", "laser"), ValueError) and raises(lambda: setattr(beam, "segments", 0), ValueError)
                   and raises(lambda: setattr(beam, "length", -1.0), ValueError) and raises(lambda: setattr(beam, "tile_length", 0.0), ValueError)
                   and raises(lambda: setattr(beam, "noise_amplitude", float("nan")), ValueError),
                   "Beam limits")
        beam.target = None
        self.check(beam.target is None and not beam.is_hitting and beam.hit_entity is None, "Beam target cleared, no hit")
        beam.shader = "Shaders/Particle Tint.bshader"
        beam.set_shader_parameter("grow", 0.5)
        self.check(beam.shader == "Shaders/Particle Tint.bshader" and close(beam.get_shader_parameter("grow"), 0.5)
                   and beam.shader_parameters == ["tint", "grow"], "Beam shader")
        beam.shader = ""
        self.check(beam.shader == "" and beam.shader_parameters == [], "Beam shader cleared")
        other.destroy()
        effect = entity.add_component(bellows.Effect)
        self.check(effect.effect == "" and effect.play_on_start and not effect.looping and not effect.playing and close(effect.length, 0.0),
                   "Effect defaults")
        effect.play_on_start, effect.looping = False, True
        effect.effect = "Effects/Spark.beffect"
        self.check(effect.effect == "Effects/Spark.beffect" and not effect.play_on_start and effect.looping, "Effect properties")
        self.check(raises(lambda: setattr(effect, "effect", "Prefabs/Crate.bprefab"), ValueError), "an Effect plays only .beffect files")
        entity.remove_component(bellows.Effect)
        layer = entity.add_component(bellows.EffectLayer)
        self.check(close(layer.start, 0.0) and close(layer.duration, 0.0) and layer.fade == [] and close(layer.shake_strength, 0.0)
                   and close(layer.shake_length, 0.4) and close(layer.shake_radius, 0.0), "EffectLayer defaults")
        layer.start, layer.duration, layer.shake_strength, layer.shake_length, layer.shake_radius = 0.25, 1.5, 2.0, 0.6, 30.0
        layer.fade = [[0.0, 1.0], [1.0, 0.0]]
        self.check(close(layer.start, 0.25) and close(layer.duration, 1.5) and close(layer.shake_strength, 2.0) and close(layer.shake_length, 0.6)
                   and close(layer.shake_radius, 30.0) and layer.fade == [[0.0, 1.0], [1.0, 0.0]], "EffectLayer properties")
        self.check(raises(lambda: setattr(layer, "start", -1.0), ValueError) and raises(lambda: setattr(layer, "duration", 601.0), ValueError)
                   and raises(lambda: setattr(layer, "shake_strength", 11.0), ValueError)
                   and raises(lambda: setattr(layer, "shake_length", float("nan")), ValueError)
                   and raises(lambda: setattr(layer, "fade", [[2.0, 1.0]]), ValueError), "EffectLayer limits")
        entity.remove_component(bellows.EffectLayer)
        shape = entity.add_component(bellows.EffectShape)
        self.check(shape.shape == "ring" and close(shape.radius, 1.0) and close(shape.inner_radius, 0.8) and close(shape.arc, 360.0)
                   and shape.segments == 48 and shape.playing and shape.loop and close(shape.duration, 1.0) and shape.size_curve == []
                   and shape.blend == "additive" and close(shape.edge_fade, 0.25) and close(shape.rim, 0.0) and close(shape.dissolve, 0.0)
                   and not shape.finished, "EffectShape defaults")
        shape.shape, shape.radius, shape.inner_radius, shape.top_radius, shape.height = "cylinder", 0.6, 0.0, 0.9, 4.0
        shape.arc, shape.segments, shape.loop, shape.duration, shape.spin_speed = 180.0, 64, False, 1.5, -30.0
        shape.size_curve = [[0.0, 0.5], [1.0, 1.5]]
        shape.color_gradient = [[0.0, 1.0, 1.0, 1.0, 1.0], [1.0, 1.0, 1.0, 1.0, 0.0]]
        shape.dissolve_curve = [[0.2, 0.0], [1.0, 1.0]]
        shape.color, shape.intensity, shape.blend = Vec4(1.0, 0.9, 0.5, 0.8), 4.0, "alpha"
        shape.texture, shape.tiling, shape.scroll = "Textures/GroundTiles.png", Vec2(4.0, 2.0), Vec2(0.0, 0.5)
        shape.edge_fade, shape.rim, shape.dissolve, shape.dissolve_edge_width = 0.4, 2.5, 0.3, 0.1
        shape.dissolve_edge_color, shape.dissolve_scale = Vec4(0.2, 1.0, 0.4, 1.0), 6.0
        shape.distortion, shape.distortion_scale, shape.distortion_speed = 0.35, 5.0, -2.0
        self.check(shape.shape == "cylinder" and close(shape.radius, 0.6) and close(shape.inner_radius, 0.0) and close(shape.top_radius, 0.9)
                   and close(shape.height, 4.0) and close(shape.arc, 180.0) and shape.segments == 64 and not shape.loop
                   and close(shape.duration, 1.5) and close(shape.spin_speed, -30.0) and len(shape.size_curve) == 2
                   and len(shape.color_gradient) == 2 and len(shape.dissolve_curve) == 2 and close(shape.color, (1.0, 0.9, 0.5, 0.8))
                   and close(shape.intensity, 4.0) and shape.blend == "alpha" and shape.texture == "Textures/GroundTiles.png"
                   and close(shape.tiling, (4.0, 2.0)) and close(shape.scroll, (0.0, 0.5)) and close(shape.edge_fade, 0.4)
                   and close(shape.rim, 2.5) and close(shape.dissolve, 0.3) and close(shape.dissolve_edge_width, 0.1)
                   and close(shape.dissolve_edge_color, (0.2, 1.0, 0.4, 1.0)) and close(shape.dissolve_scale, 6.0)
                   and close(shape.distortion, 0.35) and close(shape.distortion_scale, 5.0) and close(shape.distortion_speed, -2.0),
                   "EffectShape properties")
        self.check(raises(lambda: setattr(shape, "shape", "pyramid"), ValueError) and raises(lambda: setattr(shape, "segments", 2), ValueError)
                   and raises(lambda: setattr(shape, "arc", 0.0), ValueError) and raises(lambda: setattr(shape, "edge_fade", 0.6), ValueError)
                   and raises(lambda: setattr(shape, "dissolve_curve", [[0.5, 2.0]]), ValueError)
                   and raises(lambda: setattr(shape, "tiling", Vec2(-1.0, 1.0)), ValueError)
                   and raises(lambda: setattr(shape, "radius", float("nan")), ValueError)
                   and raises(lambda: setattr(shape, "distortion", 1.5), ValueError),
                   "EffectShape limits")
        shape.stop()
        stopped = shape.finished
        shape.play()
        self.check(stopped and not shape.finished and close(shape.time, 0.0) and shape.playing, "EffectShape stop and play")
        decal = entity.add_component(bellows.Decal)
        self.check(decal.texture == "" and close(decal.color, (1.0, 1.0, 1.0, 1.0)) and close(decal.size, (1.0, 1.0, 1.0))
                   and close(decal.max_angle, 60.0) and decal.sort_order == 0, "Decal defaults")
        decal.texture, decal.color, decal.size = "Textures/TargetMark.png", Vec4(1.0, 0.5, 0.25, 0.5), Vec3(2.0, 0.5, 1.0)
        decal.max_angle, decal.sort_order = 45.0, -3
        self.check(decal.texture == "Textures/TargetMark.png" and close(decal.color, (1.0, 0.5, 0.25, 0.5)) and close(decal.size, (2.0, 0.5, 1.0))
                   and close(decal.max_angle, 45.0) and decal.sort_order == -3, "Decal properties")
        self.check(raises(lambda: setattr(decal, "size", Vec3(0.0, 1.0, 1.0)), ValueError) and raises(lambda: setattr(decal, "max_angle", 90.0), ValueError)
                   and raises(lambda: setattr(decal, "sort_order", 5000), ValueError) and raises(lambda: setattr(decal, "color", Vec4(float("nan"), 0.0, 0.0, 1.0)), ValueError),
                   "Decal limits")

        sprite = entity.add_component(bellows.SpriteRenderer)
        self.check(sprite.texture == "" and close(sprite.color, (1.0, 1.0, 1.0, 1.0)) and close(sprite.region, (0.0, 0.0, 0.0, 0.0))
                   and close(sprite.pivot, (0.5, 0.5, 0.0)) and close(sprite.pixels_per_unit, 100.0) and not sprite.flip_x and not sprite.flip_y
                   and sprite.filter == "Linear" and sprite.sorting_layer == 0 and sprite.order_in_layer == 0 and sprite.draw_mode == "Simple"
                   and close(sprite.size, (1.0, 1.0, 0.0)) and close(sprite.border, (0.0, 0.0, 0.0, 0.0)) and sprite.visible, "SpriteRenderer defaults")
        sprite.texture, sprite.color, sprite.region = "Textures/TargetMark.png", Vec4(1.0, 0.5, 0.25, 0.5), [16, 0, 16, 32]
        sprite.pivot, sprite.pixels_per_unit, sprite.flip_x, sprite.filter = Vec3(0.5, 0.0, 0.0), 16.0, True, "Nearest"
        sprite.sorting_layer, sprite.order_in_layer, sprite.draw_mode = 2, -3, "Sliced"
        sprite.size, sprite.border, sprite.visible = Vec3(3.0, 2.0, 0.0), [4, 3, 2, 1], False
        self.check(sprite.texture == "Textures/TargetMark.png" and close(sprite.color, (1.0, 0.5, 0.25, 0.5)) and close(sprite.region, (16.0, 0.0, 16.0, 32.0))
                   and close(sprite.pivot, (0.5, 0.0, 0.0)) and close(sprite.pixels_per_unit, 16.0) and sprite.flip_x and sprite.filter == "Nearest"
                   and sprite.sorting_layer == 2 and sprite.order_in_layer == -3 and sprite.draw_mode == "Sliced"
                   and close(sprite.size, (3.0, 2.0, 0.0)) and close(sprite.border, (4.0, 3.0, 2.0, 1.0)) and not sprite.visible, "SpriteRenderer properties")
        self.check(raises(lambda: setattr(sprite, "draw_mode", "Tiled"), ValueError) and raises(lambda: setattr(sprite, "filter", "Blurry"), ValueError)
                   and raises(lambda: setattr(sprite, "region", [1, 2, 3]), ValueError) and raises(lambda: setattr(sprite, "pixels_per_unit", 0.0), ValueError)
                   and raises(lambda: setattr(sprite, "sorting_layer", 5000), ValueError) and raises(lambda: setattr(sprite, "pivot", Vec3(float("nan"), 0.0, 0.0)), ValueError),
                   "SpriteRenderer limits")
        # A sprite shader's settings: read from its file, so they work in a game that only loads it compiled.
        self.check(sprite.shader == "" and sprite.shader_parameters == [] and sprite.shader_errors == [], "a sprite has no shader by default")
        sprite.shader = "Shaders/Sprite Glint.bshader"
        self.check(sprite.shader == "Shaders/Sprite Glint.bshader" and sprite.shader_parameters == ["speed", "glint_color", "streaks"],
                   "SpriteRenderer shader and its parameters")
        sprite.set_shader_parameter("speed", 2.0)
        sprite.set_shader_parameter("streaks", "Textures/GroundTiles.png")
        self.check(close(sprite.get_shader_parameter("speed"), 2.0) and close(sprite.get_shader_parameter("glint_color"), (1.0, 1.0, 0.8, 1.0))
                   and sprite.get_shader_parameter("streaks") == "Textures/GroundTiles.png", "a sprite's set_shader_parameter and get_shader_parameter")
        self.check(raises(lambda: setattr(sprite, "shader", "Shaders/Shimmer.bshader"), ValueError)
                   and raises(lambda: sprite.set_shader_parameter("sped", 1.0), ValueError), "a sprite refuses surface shaders and unknown settings")
        sprite.shader = ""
        self.check(sprite.shader == "" and sprite.shader_parameters == [], "a sprite's shader is cleared with \"\"")

        sprite_animator = entity.add_component(bellows.SpriteAnimator)
        self.check(sprite_animator.frames == "" and sprite_animator.start_clip == "" and sprite_animator.start_frame == 0 and sprite_animator.play_on_start
                   and close(sprite_animator.speed, 1.0) and sprite_animator.clip == "" and sprite_animator.frame == 0 and sprite_animator.frame_count == 0
                   and not sprite_animator.playing and sprite_animator.clips == [], "SpriteAnimator defaults")
        sprite_animator.frames, sprite_animator.start_clip, sprite_animator.start_frame = "Sprites/Coin.bspriteframes", "Flash", 2
        sprite_animator.play_on_start, sprite_animator.speed = False, -2.5
        self.check(sprite_animator.frames == "Sprites/Coin.bspriteframes" and sprite_animator.start_clip == "Flash" and sprite_animator.start_frame == 2
                   and not sprite_animator.play_on_start and close(sprite_animator.speed, -2.5) and sprite_animator.clips == ["Spin", "Flash"],
                   "SpriteAnimator properties")
        self.check(raises(lambda: setattr(sprite_animator, "frames", "Textures/Coin.png"), ValueError)
                   and raises(lambda: setattr(sprite_animator, "speed", 11.0), ValueError) and raises(lambda: setattr(sprite_animator, "speed", float("nan")), ValueError)
                   and raises(lambda: setattr(sprite_animator, "start_frame", -1), ValueError), "SpriteAnimator limits")
        self.check(sprite_animator.events() == [] and raises(lambda: sprite_animator.events("Run"), ValueError),
                   "SpriteAnimator events: none shown, and an unknown clip is refused")
        entity.remove_component("SpriteAnimator")
        animated = bellows.create_entity("Animated Only")
        animated.add_component(bellows.SpriteAnimator)
        self.check(animated.has_component("SpriteRenderer"), "adding a SpriteAnimator adds the SpriteRenderer it plays on")
        animated.destroy()

        tile_map = entity.add_component(bellows.TileMap)
        self.check(tile_map.tileset == "" and close(tile_map.cell_size, (1.0, 1.0, 0.0)) and close(tile_map.color, (1.0, 1.0, 1.0, 1.0))
                   and tile_map.sorting_layer == 0 and tile_map.order_in_layer == 0 and tile_map.visible and tile_map.collision
                   and tile_map.cell_count == 0 and tile_map.used_cells == [], "TileMap defaults")
        tile_map.tileset, tile_map.cell_size, tile_map.color = "Tiles/FeatureTest.btileset", Vec3(0.5, 0.25, 0.0), Vec4(1.0, 1.0, 1.0, 0.5)
        tile_map.sorting_layer, tile_map.order_in_layer, tile_map.visible, tile_map.collision = -1, 7, False, False
        self.check(tile_map.tileset == "Tiles/FeatureTest.btileset" and close(tile_map.cell_size, (0.5, 0.25, 0.0))
                   and close(tile_map.color, (1.0, 1.0, 1.0, 0.5)) and tile_map.sorting_layer == -1 and tile_map.order_in_layer == 7
                   and not tile_map.visible and not tile_map.collision, "TileMap properties")
        self.check(raises(lambda: setattr(tile_map, "tileset", "Textures/Tiles.png"), ValueError)
                   and raises(lambda: setattr(tile_map, "cell_size", Vec3(0.0, 1.0, 0.0)), ValueError)
                   and raises(lambda: setattr(tile_map, "sorting_layer", 5000), ValueError), "TileMap limits")

        camera_2d = entity.add_component(bellows.Camera2D)
        self.check(close(camera_2d.zoom, 1.0) and not camera_2d.pixel_perfect and close(camera_2d.pixels_per_unit, 100.0) and camera_2d.follow is None
                   and close(camera_2d.follow_offset, (0.0, 0.0, 0.0)) and close(camera_2d.follow_smoothing, 0.0) and not camera_2d.use_limits
                   and close(camera_2d.limit_min, (-10.0, -10.0, 0.0)) and close(camera_2d.limit_max, (10.0, 10.0, 0.0)), "Camera2D defaults")
        leader = bellows.create_entity("Camera Leader")
        camera_2d.zoom, camera_2d.pixel_perfect, camera_2d.pixels_per_unit, camera_2d.follow = 2.0, True, 16.0, leader
        camera_2d.follow_offset, camera_2d.follow_smoothing = Vec3(1.0, 2.0, 0.0), 0.25
        camera_2d.use_limits, camera_2d.limit_min, camera_2d.limit_max = True, Vec3(-5.0, -6.0, 0.0), Vec3(7.0, 8.0, 0.0)
        self.check(close(camera_2d.zoom, 2.0) and camera_2d.pixel_perfect and close(camera_2d.pixels_per_unit, 16.0) and camera_2d.follow == leader
                   and close(camera_2d.follow_offset, (1.0, 2.0, 0.0)) and close(camera_2d.follow_smoothing, 0.25) and camera_2d.use_limits
                   and close(camera_2d.limit_min, (-5.0, -6.0, 0.0)) and close(camera_2d.limit_max, (7.0, 8.0, 0.0)), "Camera2D properties")
        self.check(raises(lambda: setattr(camera_2d, "zoom", 0.0), ValueError) and raises(lambda: setattr(camera_2d, "follow", entity), ValueError)
                   and raises(lambda: setattr(camera_2d, "follow_smoothing", -1.0), ValueError), "Camera2D limits")
        camera_2d.follow = None
        leader.destroy()
        self.check(camera_2d.follow is None, "a Camera2D follows nothing")

        effects = entity.add_component(bellows.ScreenEffects)
        self.check(effects.effect_count == 0, "ScreenEffects starts empty")
        tint = effects.add_effect("Shaders/Screen Tint.bshader")
        blank = effects.add_effect()
        self.check(tint == 0 and blank == 1 and effects.effect_count == 2, "add_effect gives each effect's number")
        self.check(effects.get_effect_shader(tint) == "Shaders/Screen Tint.bshader" and effects.get_effect_shader(blank) == ""
                   and effects.is_effect_enabled(tint), "ScreenEffects effects start switched on")
        # A game without the editor only loads shaders compiled; the settings come from the file either way.
        self.check(isinstance(effects.effect_errors(tint), list), "ScreenEffects effect_errors")
        self.check(close(effects.get_effect_parameter(tint, "amount"), 1.0) and close(effects.get_effect_parameter(tint, "tint"), (1.0, 1.0, 1.0))
                   and effects.get_effect_parameter(tint, "overlay") == "", "screen effect parameters start at the shader's defaults")
        effects.set_effect_parameter(tint, "tint", Vec3(1.0, 0.5, 0.25))
        effects.set_effect_parameter(tint, "amount", 0.5)
        effects.set_effect_parameter(tint, "overlay", "Textures/GroundTiles.png")
        effects.set_effect_enabled(tint, False)
        self.check(close(effects.get_effect_parameter(tint, "tint"), (1.0, 0.5, 0.25)) and close(effects.get_effect_parameter(tint, "amount"), 0.5)
                   and effects.get_effect_parameter(tint, "overlay") == "Textures/GroundTiles.png" and not effects.is_effect_enabled(tint),
                   "set_effect_parameter and set_effect_enabled")
        effects.move_effect(tint, 1)
        self.check(effects.get_effect_shader(1) == "Shaders/Screen Tint.bshader" and effects.get_effect_shader(0) == ""
                   and close(effects.get_effect_parameter(1, "amount"), 0.5), "move_effect keeps an effect's settings")
        effects.set_effect_shader(0, "Shaders/Screen Tint.bshader")
        self.check(effects.get_effect_shader(0) == "Shaders/Screen Tint.bshader" and close(effects.get_effect_parameter(0, "amount"), 1.0),
                   "set_effect_shader")
        self.check(raises(lambda: effects.set_effect_shader(0, "Shaders/Shimmer.bshader"), ValueError)
                   and raises(lambda: effects.set_effect_shader(0, "Textures/GroundTiles.png"), ValueError)
                   and raises(lambda: effects.set_effect_parameter(0, "amont", 1.0), ValueError)
                   and raises(lambda: effects.is_effect_enabled(2), ValueError)
                   and raises(lambda: effects.remove_effect(-1), ValueError), "ScreenEffects refuses surface shaders, unknown settings and numbers")
        effects.remove_effect(0)
        self.check(effects.effect_count == 1 and effects.get_effect_shader(0) == "Shaders/Screen Tint.bshader", "remove_effect")
        while effects.effect_count < 16:
            effects.add_effect()
        self.check(raises(lambda: effects.add_effect(), ValueError), "a camera holds 16 screen effects")

        text = entity.add_component(bellows.Text)
        self.check(text.text == "Text" and text.font == "" and text.alignment == "center", "Text defaults")
        text.text, text.size, text.color = "Score: 10\nLives: 3", 0.25, (1.0, 0.8, 0.2, 1.0)
        text.alignment, text.vertical_alignment, text.overflow = "right", "bottom", "ellipsis"
        text.box_size, text.wrap, text.line_spacing = Vec3(2.0, 1.0, 0.0), False, 1.5
        text.outline_width, text.outline_color, text.face_camera = 0.5, (0.0, 0.0, 0.0, 1.0), True
        self.check(text.text == "Score: 10\nLives: 3" and close(text.size, 0.25) and close(text.color, (1.0, 0.8, 0.2, 1.0)), "Text properties")
        self.check(text.alignment == "right" and text.vertical_alignment == "bottom" and text.overflow == "ellipsis", "Text alignment and overflow")
        self.check(close(text.box_size, (2.0, 1.0, 0.0)) and not text.wrap and close(text.line_spacing, 1.5), "Text box")
        self.check(close(text.outline_width, 0.1) and text.face_camera and text.visible, "Text outline (clamped to 0.1) and facing")
        self.check(not text.theme_color, "Text.theme_color is off by default")
        text.theme_color = True
        self.check(text.theme_color, "Text.theme_color")
        self.check(text.style == "", "Text.style is none by default")
        text.style = "Heading"
        self.check(text.style == "heading", "Text.style takes a text style's name in any case")
        self.check(raises(lambda: setattr(text, "style", "bold"), ValueError) and text.style == "heading", "Text.style rejects unknown styles")
        text.style = ""
        text.theme_color = False
        measured = text.measured_size
        self.check(measured.x > 0.5 and close(measured.y, text.size * 1.5 * 2.0, 0.2), f"Text.measured_size ({measured})")
        self.check(raises(lambda: setattr(text, "alignment", "justify"), ValueError), "Text rejects unknown alignments")
        self.check(raises(lambda: setattr(text, "overflow", "scroll"), ValueError), "Text rejects unknown overflow")
        self.check(not text.rich and text.visible_characters == -1 and close(text.typing_speed, 0.0), "Text rich text defaults")
        self.check(text.bold_font == "" and text.italic_font == "" and text.bold_italic_font == "", "Text font faces default to none")
        plain_width = text.measured_size.x
        text.text = "[b]Gold[/b] [color=gold]coins[/color] [lb]x[rb]"
        self.check(text.character_count == len(text.text) and text.plain_text == text.text, "Text without rich shows its tags")
        text.rich = True
        self.check(text.rich and text.plain_text == "Gold coins [x]" and text.character_count == 14, f"Text.plain_text and character_count ({text.plain_text!r})")
        text.text = "[img=8x8]Textures/Missing.png[/img] [url=shop]Shop[/url]"
        self.check(text.character_count == 6 and text.plain_text == " Shop", "an image counts as one character")
        text.bold_font, text.italic_font, text.bold_italic_font = "Fonts/A-Bold.ttf", "Fonts/A-Italic.ttf", "Fonts/A-BoldItalic.ttf"
        self.check(text.bold_font == "Fonts/A-Bold.ttf" and text.italic_font == "Fonts/A-Italic.ttf" and text.bold_italic_font == "Fonts/A-BoldItalic.ttf", "Text font faces")
        text.bold_font = text.italic_font = text.bold_italic_font = ""
        text.visible_characters, text.typing_speed = 3, 40.0
        self.check(text.visible_characters == 3 and close(text.typing_speed, 40.0), "Text typewriter")
        self.check(raises(lambda: setattr(text, "typing_speed", 20000.0), ValueError) and close(text.typing_speed, 40.0), "Text rejects typing speeds over 10000")
        self.check(raises(lambda: setattr(text, "visible_characters", -2), ValueError) and text.visible_characters == 3, "Text rejects visible_characters below -1")
        text.visible_characters, text.typing_speed, text.rich = -1, 0.0, False
        self.check(plain_width > 0.0, "Text measured before rich text")

        canvas = entity.add_component(bellows.UICanvas)
        self.check(close(canvas.reference_size, (1920.0, 1080.0, 0.0)) and canvas.scale_mode == "expand" and not canvas.modal, "UICanvas defaults")
        canvas.reference_size, canvas.scale_mode, canvas.sort_order = Vec3(1280.0, 720.0, 0.0), "constant_pixels", 4
        self.check(close(canvas.reference_size, (1280.0, 720.0, 0.0)) and canvas.sort_order == 4 and canvas.visible, "UICanvas properties")
        self.check(close(canvas.scale, 1.0), f"UICanvas.scale with constant pixels ({canvas.scale})")
        canvas.scale_mode = "fit_height"
        self.check(canvas.scale > 0.0, f"UICanvas.scale fitting the height ({canvas.scale})")
        self.check(raises(lambda: setattr(canvas, "scale_mode", "stretch"), ValueError), "UICanvas rejects unknown scale modes")

        rect = entity.add_component(bellows.UIRect)
        self.check(close(rect.anchor_min, (0.5, 0.5, 0.0)) and close(rect.size, (200.0, 50.0, 0.0)) and rect.interactable and not rect.focusable, "UIRect defaults")
        rect.anchor_min, rect.anchor_max, rect.pivot = Vec3(0.0, 1.0, 0.0), Vec3(2.0, 1.0, 0.0), Vec3(0.0, 1.0, 0.0)
        self.check(close(rect.anchor_max, (1.0, 1.0, 0.0)), "UIRect anchors are clamped to 0-1")
        rect.offset_min, rect.offset_max = Vec3(10.0, -60.0, 0.0), Vec3(-10.0, -10.0, 0.0)
        self.check(close(rect.position, (10.0, -10.0, 0.0)) and close(rect.size, (-20.0, 50.0, 0.0)), "UIRect position and size from offsets")
        rect.size = Vec3(0.0, 80.0, 0.0)
        self.check(close(rect.offset_min, (10.0, -90.0, 0.0)) and close(rect.offset_max, (10.0, -10.0, 0.0)), "UIRect.size keeps the pivot in place")
        rect.position = Vec3(20.0, -20.0, 0.0)
        self.check(close(rect.offset_min, (20.0, -100.0, 0.0)) and close(rect.offset_max, (20.0, -20.0, 0.0)), "UIRect.position moves both offsets")
        rect.visible, rect.interactable = False, False
        self.check(not rect.visible and not rect.interactable, "UIRect visibility")
        self.check(canvas.theme == "" and rect.style_class == "", "UICanvas.theme and UIRect.style_class default to the plain built-in look")
        canvas.theme, rect.style_class = "Builtin/MageCap.btheme", "primary"
        self.check(canvas.theme == "Builtin/MageCap.btheme" and rect.style_class == "primary", "UICanvas.theme and UIRect.style_class")
        canvas.theme, rect.style_class = "", ""
        self.check(rect.tooltip == "" and not rect.tooltip_shown, "UIRect.tooltip is empty by default")
        rect.tooltip = "Opens the map"
        self.check(rect.tooltip == "Opens the map", "UIRect.tooltip")
        rect.tooltip = ""
        self.check(rect.accessible_name == "", "UIRect.accessible_name is empty by default")
        rect.accessible_name = "Map"
        self.check(rect.accessible_name == "Map", "UIRect.accessible_name")
        rect.accessible_name = ""
        self.test_accessibility()
        self.check(bellows.ui_theme() == "", "ui_theme() starts as the project's (the built-in one here)")
        bellows.set_ui_theme("Builtin/MageCap.btheme", 0.25)
        self.check(bellows.ui_theme() == "Builtin/MageCap.btheme", "set_ui_theme switches the game's theme")
        bellows.set_ui_theme("Builtin/Dark.btheme")
        bellows.set_ui_theme("Builtin/Light.btheme")
        self.check(bellows.ui_theme() == "Builtin/Light.btheme", "set_ui_theme takes the built-in Light and Dark themes")
        self.check(raises(lambda: bellows.set_ui_theme("Themes/Missing.btheme"), ValueError), "set_ui_theme rejects a theme that doesn't exist")
        self.check(raises(lambda: bellows.set_ui_theme("", -1.0), ValueError), "set_ui_theme rejects a negative fade")
        bellows.set_ui_theme("")
        self.check(bellows.ui_theme() == "", "set_ui_theme(\"\") goes back to the built-in theme")

        image = entity.add_component(bellows.UIImage)
        image.texture, image.color, image.corner_radius = "Textures/GroundTiles.png", (0.1, 0.2, 0.3, 0.5), -4.0
        image.border_width, image.border_color = 3.0, (1.0, 0.5, 0.0, 1.0)
        self.check(image.texture == "Textures/GroundTiles.png" and close(image.color, (0.1, 0.2, 0.3, 0.5)), "UIImage properties")
        self.check(not image.theme_style, "UIImage.theme_style is off by default")
        image.theme_style = True
        self.check(image.theme_style, "UIImage.theme_style")
        image.theme_style = False
        self.check(close(image.corner_radius, 0.0) and close(image.border_width, 3.0) and close(image.border_color, (1.0, 0.5, 0.0, 1.0)),
                   "UIImage corners (no negative radius) and border")
        self.check(image.slice_border == [0.0, 0.0, 0.0, 0.0], "UIImage slice_border default")
        image.slice_border = [4, 6, 4, -2]
        self.check(close(image.slice_border, (4.0, 6.0, 4.0, 0.0)), "UIImage slice_border (no negative edges)")
        self.check(raises(lambda: setattr(image, "slice_border", [1, 2, 3]), ValueError), "slice_border needs 4 numbers")
        self.check(rect.width_sizing == "fixed" and rect.height_sizing == "fixed", "UIRect sizing defaults")
        rect.width_sizing = "fill"
        self.check(rect.width_sizing == "fill", "UIRect.width_sizing")
        self.check(raises(lambda: setattr(rect, "height_sizing", "stretch"), ValueError), "UIRect rejects unknown sizings")

        layout = entity.add_component(bellows.UILayout)
        self.check(layout.direction == "vertical" and close(layout.spacing, 8.0) and layout.columns == 2, "UILayout defaults")
        layout.direction, layout.spacing, layout.padding = "grid", 12.0, [10, 20, 10, 20]
        layout.main_alignment, layout.cross_alignment, layout.columns = "center", "end", 0
        self.check(layout.direction == "grid" and close(layout.padding, (10.0, 20.0, 10.0, 20.0)), "UILayout properties")
        self.check(layout.main_alignment == "center" and layout.cross_alignment == "end" and layout.columns == 1,
                   "UILayout alignments and columns (at least 1)")
        self.check(raises(lambda: setattr(layout, "direction", "diagonal"), ValueError), "UILayout rejects unknown directions")
        self.check(raises(lambda: setattr(layout, "main_alignment", "middle"), ValueError), "UILayout rejects unknown alignments")

        scroll = entity.add_component(bellows.UIScroll)
        self.check(scroll.vertical and not scroll.horizontal and scroll.show_scrollbars and close(scroll.wheel_speed, 60.0), "UIScroll defaults")
        scroll.horizontal, scroll.scroll_position, scroll.wheel_speed = True, Vec3(-5.0, 40.0, 0.0), 30.0
        self.check(scroll.horizontal and close(scroll.scroll_position, (0.0, 40.0, 0.0)) and close(scroll.wheel_speed, 30.0), "UIScroll properties")
        self.check(isinstance(scroll.content_size, Vec3) and isinstance(scroll.viewport_size, Vec3), "UIScroll content and viewport sizes")

        button = entity.add_component(bellows.UIButton)
        self.check(isinstance(button.normal_color, Vec4) and button.disabled_color.w < 1.0, "UIButton defaults come from the theme")
        themed_hover = button.hover_color
        button.hover_color = Vec4(1.0, 0.0, 0.0, 1.0)
        self.check(close(button.hover_color, (1.0, 0.0, 0.0, 1.0)), "UIButton properties")
        button.clear_colors()
        self.check(close(button.hover_color, (themed_hover.x, themed_hover.y, themed_hover.z, themed_hover.w)), "UIButton.clear_colors goes back to the theme")

        toggle = entity.add_component(bellows.UIToggle)
        self.check(not toggle.on, "UIToggle defaults")
        toggle.on = True
        self.check(toggle.on and entity.value is True, "UIToggle properties and Entity.value")

        slider = entity.add_component(bellows.UISlider)
        self.check(close(slider.min, 0.0) and close(slider.max, 1.0) and close(slider.step, 0.0) and close(slider.value, 0.0), "UISlider defaults")
        slider.max, slider.step, slider.value = 10.0, 2.0, 5.2
        self.check(close(slider.value, 6.0), f"UISlider snaps to its step ({slider.value})")
        slider.value = 50.0
        self.check(close(slider.value, 10.0), "UISlider keeps between min and max")
        slider.step = -1.0
        self.check(close(slider.step, 0.0), "UISlider steps are never negative")

        dropdown = entity.add_component(bellows.UIDropdown)
        self.check(dropdown.options == [] and dropdown.selected == 0 and dropdown.selected_text == "", "UIDropdown defaults")
        dropdown.options = ["Low", "Medium", "High"]
        dropdown.selected = 2
        self.check(dropdown.selected_text == "High", "UIDropdown properties")
        self.check(raises(lambda: setattr(dropdown, "selected", 3), ValueError), "UIDropdown rejects an index past its options")
        dropdown.options = ["Only"]
        self.check(dropdown.selected == 0, "UIDropdown keeps its selection inside new options")

        text_input = entity.add_component(bellows.UITextInput)
        self.check(text_input.placeholder == "" and not text_input.multi_line and not text_input.password
                   and text_input.max_length == 0, "UITextInput defaults")
        text_input.placeholder, text_input.multi_line, text_input.password, text_input.max_length = "Name", True, True, 8
        self.check(text_input.placeholder == "Name" and text_input.multi_line and text_input.password
                   and text_input.max_length == 8, "UITextInput properties")
        self.check(raises(lambda: setattr(text_input, "max_length", -1), ValueError), "UITextInput rejects a negative max_length")

        binding = entity.add_component(bellows.UIBinding)
        self.check(binding.action == "" and binding.kind == "keyboard" and not binding.listening, "UIBinding defaults")
        binding.action, binding.kind = "jump", "Gamepad"
        self.check(binding.action == "jump" and binding.kind == "gamepad", "UIBinding properties (kind in any case)")
        self.check(raises(lambda: setattr(binding, "kind", "joystick"), ValueError) and binding.kind == "gamepad", "UIBinding rejects unknown kinds")
        binding.kind = "reset"
        self.check(not binding.listen(), "a reset UIBinding doesn't listen")

        script = entity.add_component(bellows.ScriptComponent)
        script.path, script.class_name = "Scripts/Spinner.py", "Spinner"
        self.check(not script.run_while_paused, "scripts hold while the game is paused unless marked")
        script.run_while_paused = True
        self.check(script.path == "Scripts/Spinner.py" and script.class_name == "Spinner" and script.run_while_paused, "ScriptComponent properties")

        expected = ["Transform", "MeshRenderer", "Camera", "Camera2D", "ScreenEffects", "SpriteRenderer", "TileMap", "PointLight", "SpotLight", "AreaLight", "GIVolume", "ReflectionProbe", "RigidBody", "BoxCollider", "SphereCollider",
                    "CapsuleCollider", "MeshCollider", "Joint", "Ragdoll", "Script", "AudioSource", "Animator", "Timeline", "NavAgent", "NavLink", "BoneAttachment", "AudioListener", "Text", "ParticleEmitter", "Trail", "Beam", "EffectShape", "Decal", "UICanvas", "UIRect", "UIImage",
                    "UILayout", "UIScroll", "UIButton", "UIToggle", "UISlider", "UIDropdown", "UITextInput", "UIBinding"]
        self.check(entity.components == expected, f"components list ({entity.components})")
        for name in expected[1:]:
            entity.remove_component(name)
        self.check(entity.components == ["Transform"], "remove_component")
        entity.destroy()

    def test_textures(self):
        texture = bellows.Texture("FeatureTest Python", 8, 4, (0.0, 0.0, 0.0, 1.0))
        self.check(texture.name == "FeatureTest Python" and texture.path == "Runtime/Textures/FeatureTest Python.png", "Texture name and path")
        self.check(texture.width == 8 and texture.height == 4 and "FeatureTest Python" in repr(texture), "Texture size")
        texture.set_pixel(7, 3, (1.0, 0.5, 0.0, 1.0))
        self.check(close(texture.get_pixel(7, 3), (1.0, 128 / 255, 0.0, 1.0)), "Texture set_pixel and get_pixel (8 bits a channel)")
        texture.fill_rect(-1, -1, 3, 3, (0.0, 0.0, 1.0, 1.0))
        self.check(close(texture.get_pixel(1, 1), (0.0, 0.0, 1.0, 1.0)) and close(texture.get_pixel(2, 2), (0.0, 0.0, 0.0, 1.0)),
                   "Texture fill_rect keeps to the texture")
        texture.fill((1.0, 1.0, 1.0, 1.0))
        self.check(close(texture.get_pixel(0, 3), (1.0, 1.0, 1.0, 1.0)), "Texture fill")
        self.check(raises(lambda: texture.set_pixel(8, 0, (1.0, 0.0, 0.0, 1.0)), ValueError)
                   and raises(lambda: texture.get_pixel(0, 4), ValueError), "pixels outside a Texture are refused")
        self.check(raises(lambda: bellows.Texture("FeatureTest Python", 9, 4), ValueError), "a Texture name in use at another size is refused")
        self.check(bellows.Texture.find("FeatureTest Python") == texture and bellows.Texture.find(texture.path) == texture
                   and bellows.Texture.find("Nothing") is None, "Texture.find")
        self.check(raises(lambda: texture.save("Textures/Painted.jpg"), ValueError), "a Texture saves as .png only")
        self.check(all(raises(lambda path=path: texture.save(path), ValueError)
                       for path in ("../Painted.png", "/tmp/Painted.png", "Textures/../../Painted.png", "C:/Painted.png", "..\\Painted.png")),
                   "a Texture saves only inside the project's assets")

        material = bellows.Material("Texture Test")
        material.albedo_map = texture.path
        self.check(material.albedo_map == texture.path, "a material shows a script Texture")
        screen = bellows.create_entity("Texture Screen")
        sprite = screen.add_component(bellows.SpriteRenderer)
        sprite.texture = texture.path
        self.check(sprite.texture == texture.path, "a Sprite shows a script Texture")
        camera_entity = bellows.create_entity("Texture Camera")
        camera = camera_entity.add_component(bellows.Camera)
        camera.primary = False          # Until it's gone at the frame's end, the scene's own camera stays the game's
        self.check(camera.target_texture == "", "a Camera draws into the game's view by default")
        camera.target_texture = texture.path
        self.check(camera.target_texture == texture.path, "Camera target_texture")
        self.check(raises(lambda: setattr(camera, "target_texture", "Textures/a/b.png"), ValueError), "a Camera's target_texture is a Texture's name or path")
        camera.target_texture = ""
        bellows.destroy(camera_entity)
        bellows.destroy(screen)
        texture.remove()
        self.check(bellows.Texture.find("FeatureTest Python") is None, "Texture remove")

    def test_meshes(self):
        mesh = bellows.Mesh("FeatureTest Python")
        self.check(mesh.name == "FeatureTest Python" and mesh.path == "Runtime/Meshes/FeatureTest Python.glb", "Mesh name and path")
        self.check(mesh.point_count == 0 and mesh.triangle_count == 0 and "FeatureTest Python" in repr(mesh), "a new Mesh is empty")
        mesh.build([(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (1.0, 0.0, -1.0), (0.0, 0.0, -1.0)], [0, 1, 2, 0, 2, 3])
        self.check(mesh.point_count == 4 and mesh.triangle_count == 2 and mesh.triangles == [0, 1, 2, 0, 2, 3], "Mesh build")
        self.check(all(close(n, (0.0, 1.0, 0.0)) for n in mesh.normals), "a Mesh works its normals out from its triangles")
        self.check(all(close(uv, (0.0, 0.0, 0.0)) for uv in mesh.uvs), "a Mesh's UVs are 0 when left out")
        mesh.points = [(p.x, p.y + 2.0, p.z) for p in mesh.points]
        self.check(close(mesh.points[2], (1.0, 2.0, -1.0)), "Mesh points move")
        mesh.uvs = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (1.0, 1.0, 0.0), (0.0, 1.0, 0.0)]
        self.check(close(mesh.uvs[2], (1.0, 1.0, 0.0)), "Mesh uvs")
        self.check(mesh.colors == [], "a Mesh has no point colors until given some")
        mesh.colors = [(1.0, 0.0, 0.0, 1.0), (0.0, 1.0, 0.0, 1.0), (0.0, 0.0, 1.0, 1.0), (1.0, 1.0, 1.0, 0.5)]
        self.check(close(mesh.colors[3], (1.0, 1.0, 1.0, 0.5)), "Mesh colors")
        self.check(raises(lambda: setattr(mesh, "colors", [(1.0, 0.0, 0.0, 1.0)]), ValueError), "a Mesh needs one color per point")
        mesh.normals = [(0.0, 0.0, 1.0)] * 4
        self.check(close(mesh.normals[0], (0.0, 0.0, 1.0)), "Mesh normals of its own")
        self.check(raises(lambda: setattr(mesh, "points", [(0.0, 0.0, 0.0)]), ValueError), "moving a Mesh's points keeps how many there are")
        self.check(raises(lambda: mesh.build([(0.0, 0.0, 0.0)], [0, 0, 1]), ValueError), "a triangle's points must exist")
        self.check(raises(lambda: mesh.save("Models/Built.fbx"), ValueError), "a Mesh saves as .glb only")
        self.check(all(raises(lambda path=path: mesh.save(path), ValueError)
                       for path in ("../Built.glb", "/tmp/Built.glb", "Models/../../Built.glb", "C:/Built.glb")),
                   "a Mesh saves only inside the project's assets")
        self.check(bellows.Mesh.find("FeatureTest Python") == mesh and bellows.Mesh.find(mesh.path) == mesh
                   and bellows.Mesh.find("Nothing") is None, "Mesh.find")

        holder = bellows.create_entity("Mesh Holder")
        renderer = holder.add_component(bellows.MeshRenderer)
        renderer.mesh = mesh.path
        self.check(renderer.mesh == mesh.path, "a Mesh Renderer shows a script Mesh")
        bellows.destroy(holder)
        mesh.remove()
        self.check(bellows.Mesh.find("FeatureTest Python") is None, "Mesh remove")

        # Freeing what nothing uses: a count, and nothing more to free right after.
        freed = bellows.free_unused_assets()
        self.check(isinstance(freed, int) and freed >= 0 and bellows.free_unused_assets() == 0, f"free_unused_assets ({freed})")

    def test_materials(self):
        material = bellows.Material("Test Gold", Vec4(1.0, 0.8, 0.3, 1.0), 1.0, 0.25)
        self.check(material.name == "Test Gold" and material.path.startswith("Runtime/"), "runtime materials")
        material.name = "Renamed"
        material.color = (0.5, 0.5, 0.5, 1.0)
        material.metallic = 2.0                  # Clamped
        material.roughness = 0.6
        material.emissive = Vec3(1.0, 0.2, 0.0)
        material.emissive_intensity = 3.0
        material.alpha_mode = "Mask"
        self.check(raises(lambda: setattr(material, "alpha_mode", "Transparent"), ValueError) and material.alpha_mode == "Mask",
                   "Material alpha_mode rejects a name it doesn't know")
        material.double_sided = True
        self.check(material.name == "Renamed" and close(material.color, (0.5, 0.5, 0.5, 1.0)), "Material name and color")
        self.check(close(material.metallic, 1.0) and close(material.roughness, 0.6), "Material metallic and roughness")
        self.check(close(material.emissive, (1.0, 0.2, 0.0)) and close(material.emissive_intensity, 3.0), "Material emission")
        self.check(material.alpha_mode == "Mask" and material.double_sided and "Renamed" in repr(material), "Material alpha mode and sidedness")
        self.check(material.texture_filter == "Linear" and material.wrap_u == "Repeat" and material.wrap_v == "Repeat", "Material sampling defaults")
        material.texture_filter, material.wrap_u, material.wrap_v = "Nearest", "Clamp", "Mirror"
        self.check(material.texture_filter == "Nearest" and material.wrap_u == "Clamp" and material.wrap_v == "Mirror", "Material texture filter and wraps")
        self.check(raises(lambda: setattr(material, "texture_filter", "Bicubic"), ValueError)
                   and raises(lambda: setattr(material, "wrap_u", "Tile"), ValueError), "unknown texture filters and wraps are refused")
        self.check(not material.unlit, "Material is lit by default")
        material.unlit = True
        self.check(material.unlit, "Material unlit")
        material.unlit = False
        material.alpha_cutoff = 0.3
        material.normal_strength = 0.5
        material.uv_tiling = Vec2(4.0, 2.0)
        material.uv_offset = (0.5, 0.0)
        self.check(close(material.alpha_cutoff, 0.3) and close(material.normal_strength, 0.5), "Material cutoff and normal strength")
        self.check(close(material.uv_tiling, (4.0, 2.0)) and close(material.uv_offset, (0.5, 0.0)), "Material UV transform")
        for slot in ("albedo_map", "normal_map", "metallic_roughness_map", "roughness_map", "metallic_map", "occlusion_map", "emissive_map"):
            setattr(material, slot, "Textures/GroundTiles.png")
            self.check(getattr(material, slot) == "Textures/GroundTiles.png", f"Material.{slot}")
            setattr(material, slot, None)
            self.check(getattr(material, slot) == "", f"clearing Material.{slot}")
        uv_slots = ("albedo_uv_map", "normal_uv_map", "metallic_roughness_uv_map", "roughness_uv_map", "metallic_uv_map",
                    "occlusion_uv_map", "emissive_uv_map")
        self.check(all(getattr(material, slot) == 0 for slot in uv_slots), "textures read UV map 0 by default")
        for map_index, slot in enumerate(uv_slots, start=1):
            setattr(material, slot, map_index)
            self.check(getattr(material, slot) == map_index, f"Material.{slot}")
        self.check(raises(lambda: setattr(material, "albedo_uv_map", 8), ValueError)
                   and raises(lambda: setattr(material, "occlusion_uv_map", -1), ValueError), "UV maps past 0 to 7 are refused")
        for slot in uv_slots:
            setattr(material, slot, 0)
        try:
            material.albedo_map = "Textures/Missing.png"
            self.check(False, "missing textures are rejected")
        except ValueError:
            self.check(True, "missing textures are rejected")

        # A custom shader's settings: read from its file, so they work in a game that only loads it compiled.
        shaded = bellows.Material("Shaded")
        self.check(shaded.shader == "" and shaded.shader_parameters == [], "a material has no shader by default")
        shaded.shader = "Shaders/Shimmer.bshader"
        self.check(shaded.shader == "Shaders/Shimmer.bshader"
                   and shaded.shader_parameters == ["speed", "tint", "pulse", "offset", "steps", "glow"], "Material shader and its parameters")
        self.check(close(shaded.get_shader_parameter("speed"), 1.0) and shaded.get_shader_parameter("pulse") is True
                   and shaded.get_shader_parameter("glow") == "", "shader parameters start at the shader's defaults")
        shaded.set_shader_parameter("speed", 2.5)
        shaded.set_shader_parameter("tint", Vec4(1.0, 0.5, 0.0, 1.0))
        shaded.set_shader_parameter("pulse", False)
        shaded.set_shader_parameter("offset", Vec2(0.25, 0.5))
        shaded.set_shader_parameter("steps", 3)
        shaded.set_shader_parameter("glow", "Textures/GroundTiles.png")
        self.check(close(shaded.get_shader_parameter("speed"), 2.5) and close(shaded.get_shader_parameter("tint"), (1.0, 0.5, 0.0, 1.0))
                   and shaded.get_shader_parameter("pulse") is False and close(shaded.get_shader_parameter("offset"), (0.25, 0.5))
                   and shaded.get_shader_parameter("steps") == 3 and shaded.get_shader_parameter("glow") == "Textures/GroundTiles.png",
                   "set_shader_parameter and get_shader_parameter")
        self.check(raises(lambda: shaded.set_shader_parameter("sped", 1.0), ValueError)
                   and raises(lambda: shaded.set_shader_parameter("pulse", 1.0), ValueError)
                   and raises(lambda: shaded.set_shader_parameter("steps", 2.5), ValueError)
                   and raises(lambda: shaded.set_shader_parameter("glow", "Textures/Missing.png"), ValueError),
                   "shader parameters refuse unknown names, wrong kinds and missing textures")
        shaded.set_shader_parameter("glow", "")
        self.check(shaded.get_shader_parameter("glow") == "", "a shader texture is cleared with \"\"")
        self.check(raises(lambda: setattr(shaded, "shader", "Textures/GroundTiles.png"), ValueError), "only .bshader files are shaders")
        self.check(isinstance(shaded.shader_errors, list), "Material shader_errors")
        self.check(close(shaded.cull_margin, 1.0), "a material's cull margin starts at 1 m")
        shaded.cull_margin = 2.5
        self.check(close(shaded.cull_margin, 2.5) and raises(lambda: setattr(shaded, "cull_margin", -1.0), ValueError),
                   "Material cull_margin, and a negative one is refused")
        shaded.shader = ""
        self.check(shaded.shader == "" and shaded.shader_parameters == []
                   and raises(lambda: shaded.get_shader_parameter("speed"), ValueError), "clearing a material's shader")

        entity = bellows.create_entity("Material Test")
        renderer = entity.add_component(bellows.MeshRenderer)
        renderer.mesh = "Builtin/Cube"
        renderer.material = material
        self.check(renderer.material == material.path, "assigning a material")
        renderer.material = "Materials/Gold.bmat"
        self.check(renderer.material == "Materials/Gold.bmat", "assigning a material by path")
        renderer.material = None
        renderer.color = Vec4(0.0, 1.0, 0.0, 1.0)
        self.check(close(renderer.color, (0.0, 1.0, 0.0, 1.0)), "MeshRenderer color colors the mesh on this entity")
        self.check(renderer.material == "", "MeshRenderer color keeps the mesh's own materials (nothing that can't be saved)")
        self.check(close(renderer.material_color("Default"), (0.0, 1.0, 0.0, 1.0)), "MeshRenderer color is the material's color on this entity")
        renderer.material = "Materials/Gold.bmat"
        gold = renderer.color
        renderer.color = Vec4(1.0, 0.0, 0.0, 1.0)
        self.check(close(renderer.color, (1.0, 0.0, 0.0, 1.0)), "MeshRenderer color with a material set is this entity's color for it")
        self.check(close(bellows.Material.load("Materials/Gold.bmat").color, gold), "MeshRenderer color leaves the shared material's color alone")
        renderer.material = None

        # One material's color for one entity: the lantern's post turns red, then back to the model's own.
        lantern = bellows.find_entity("Lantern").get_component(bellows.MeshRenderer)
        self.check(lantern.material_names == ["LanternPost_Mat"], f"material_names lists the mesh's materials ({lantern.material_names})")
        own_color = lantern.material_color("LanternPost_Mat")
        lantern.set_material_color("LanternPost_Mat", Vec4(1.0, 0.0, 0.0, 1.0))
        self.check(close(lantern.material_color("LanternPost_Mat"), (1.0, 0.0, 0.0, 1.0)), "set_material_color colors one material")
        self.check(close(lantern.color, (1.0, 0.0, 0.0, 1.0)), "color reads a one-material mesh's own color (the Inspector's Color row)")
        lantern.set_material_color("LanternPost_Mat", None)
        self.check(close(lantern.material_color("LanternPost_Mat"), own_color), "set_material_color(None) gives back the model's color")
        try:
            lantern.set_material_color("Skin", Vec4(1.0, 1.0, 1.0, 1.0))
            self.check(False, "an unknown material name is refused")
        except ValueError:
            self.check(True, "an unknown material name is refused")

        # One piece of a model hidden on one entity, then shown again.
        parts = lantern.part_names
        self.check(len(parts) >= 1 and all(lantern.is_part_visible(part) for part in parts), f"part_names lists the mesh's pieces ({parts})")
        lantern.hide_part(parts[0])
        self.check(not lantern.is_part_visible(parts[0]) and lantern.visible, "hide_part hides one piece, not the whole mesh")
        lantern.show_part(parts[0])
        self.check(lantern.is_part_visible(parts[0]), "show_part draws it again")
        self.check(raises(lambda: lantern.hide_part("Helmet"), ValueError), "an unknown piece name is refused")

        # Many copies of one mesh from one entity, placed relative to it.
        crates = bellows.create_entity("Crate Stack")
        stack = crates.add_component(bellows.MeshInstances)
        self.check(stack.mesh == "Builtin/Cube" and stack.instance_count == 0 and stack.cast_shadows, "MeshInstances defaults")
        for i in range(5):
            stack.add_instance(Vec3(0.0, i * 1.1, 0.0), Vec3(0.0, i * 15.0, 0.0))
        last = stack.add_instance(Vec3(2.0, 0.0, 0.0), scale=Vec3(0.5, 0.5, 0.5))
        self.check(stack.instance_count == 6 and last == 5, "add_instance returns each copy's index")
        self.check(close(stack.instance_rotation(4), (0.0, 60.0, 0.0)), "instance_rotation is in degrees")
        self.check(close(stack.instance_scale(last), (0.5, 0.5, 0.5)), "instance_scale")
        stack.set_instance(0, Vec3(0.0, -1.0, 0.0))
        self.check(close(stack.instance_position(0), (0.0, -1.0, 0.0)), "set_instance places a copy again")
        stack.remove_instance(0)
        self.check(stack.instance_count == 5 and close(stack.instance_position(0), (0.0, 1.1, 0.0)), "remove_instance moves the later copies down")
        try:
            stack.instance_position(5)
            self.check(False, "a copy past the end is refused")
        except ValueError:
            self.check(True, "a copy past the end is refused")
        stack.clear_instances()
        self.check(stack.instance_count == 0, "clear_instances")
        crates.destroy()

        # Heightmap ground: sculpted, painted and holed from code, in the running game's own copy.
        hills = bellows.create_entity("Hills")
        hills.transform.translation = Vec3(500.0, 0.0, 500.0)
        ground = hills.add_component(bellows.Terrain)
        self.check(ground.terrain == "" and ground.size == 256.0 and ground.layer_count == 1 and ground.collision, "Terrain defaults")
        self.check(raises(lambda: setattr(ground, "terrain", "../../Outside.bterrain"), ValueError)
                   and raises(lambda: setattr(ground, "terrain", "/tmp/Outside.bterrain"), ValueError) and ground.terrain == "",
                   "a Terrain's file must be in the project (save() writes back to it)")
        ground.size = 64.0
        self.check(abs(ground.height_at(Vec3(500.0, 99.0, 500.0))) < 1e-4, "a new terrain is flat")
        ground.sculpt(Vec3(500.0, 0.0, 500.0), 8.0, 5.0)
        self.check(abs(ground.height_at(Vec3(500.0, 0.0, 500.0)) - 5.0) < 1e-3, "sculpt raises the ground")
        ground.flatten(Vec3(520.0, 0.0, 520.0), 4.0, 2.0)
        self.check(abs(ground.height_at(Vec3(520.0, 0.0, 520.0)) - 2.0) < 1e-3, "flatten brings ground to a height")
        ground.smooth(Vec3(500.0, 0.0, 500.0), 4.0)
        self.check(ground.height_at(Vec3(500.0, 0.0, 500.0)) < 5.0, "smooth evens out a peak")
        sand = ground.add_layer("", (0.9, 0.8, 0.5), 2.0)
        ground.paint(sand, Vec3(490.0, 0.0, 490.0), 3.0)
        self.check(sand == 1 and close(ground.layer_tint(sand), (0.9, 0.8, 0.5, 1.0)) and ground.layer_tile_size(sand) == 2.0, "add_layer")
        ground.set_hole(Vec3(510.0, 0.0, 490.0), 2.0)
        ground.set_grid_height(0, 0, 3.0)
        self.check(ground.grid_height(0, 0) == 3.0, "set_grid_height")
        self.check(ground.normal_at(Vec3(504.0, 0.0, 500.0)).x > 0.0, "normal_at leans away from a hill")
        try:
            ground.paint(7, Vec3(500.0, 0.0, 500.0), 2.0)
            self.check(False, "a layer that isn't there is refused")
        except ValueError:
            self.check(True, "a layer that isn't there is refused")
        hills.destroy()

        # Voxel ground: dug, filled and damaged from code, in the running game's own copy.
        quarry = bellows.create_entity("Quarry")
        quarry.transform.translation = Vec3(-500.0, 0.0, 500.0)
        voxels = quarry.add_component(bellows.VoxelTerrain)
        self.check(voxels.voxels == "" and voxels.style == "blocky" and voxels.voxel_size == 1.0 and voxels.material_count == 3
                   and voxels.collision, "VoxelTerrain defaults")
        self.check(raises(lambda: setattr(voxels, "voxels", "../../Outside.bvoxel"), ValueError)
                   and raises(lambda: setattr(voxels, "voxels", "C:/Outside.bvoxel"), ValueError) and voxels.voxels == "",
                   "a VoxelTerrain's file must be in the project (save() writes back to it)")
        self.check(close(voxels.grid_size, (64.0, 32.0, 64.0)) and voxels.solid_count == 64 * 8 * 64, "a new VoxelTerrain has a floor")
        self.check(voxels.get_voxel(Vec3(-500.0, 7.5, 500.0)) == 1 and voxels.get_voxel(Vec3(-500.0, 8.5, 500.0)) == 0, "get_voxel")
        ore = voxels.add_material("Ore", (0.9, 0.7, 0.2), hits=2)
        self.check(ore == 4 and voxels.material_number("Ore") == 4 and voxels.material_name(4) == "Ore", "add_material")
        self.check(voxels.set_voxel(Vec3(-500.0, 8.5, 500.0), ore) and voxels.hits_left(Vec3(-500.0, 8.5, 500.0)) == 2, "set_voxel")
        self.check(not voxels.damage(Vec3(-500.0, 8.5, 500.0)) and voxels.damage(Vec3(-500.0, 8.5, 500.0))
                   and voxels.get_voxel(Vec3(-500.0, 8.5, 500.0)) == 0, "damage breaks a voxel")
        before = voxels.solid_count
        self.check(voxels.dig_sphere(Vec3(-500.0, 8.0, 500.0), 3.0) and voxels.solid_count < before, "dig_sphere")
        self.check(voxels.fill_box(Vec3(-510.0, 8.0, 490.0), Vec3(-508.0, 10.0, 492.0), 3)
                   and voxels.get_voxel(Vec3(-509.5, 9.5, 490.5)) == 3, "fill_box")
        hit = voxels.raycast(Vec3(-480.5, 30.0, 520.5), Vec3(0.0, -1.0, 0.0))
        self.check(hit is not None and abs(hit.point.y - 8.0) < 1e-4 and close(hit.normal, (0.0, 1.0, 0.0)), "VoxelTerrain.raycast")
        voxels.style = "smooth"
        self.check(voxels.fill_sphere(Vec3(-490.0, 8.0, 500.0), 2.5, 2), "fill_sphere on a smooth terrain")
        self.check(raises(lambda: voxels.set_voxel(Vec3(-500.0, 1.0, 500.0), 9), ValueError), "a material that isn't there is refused")
        self.check(raises(lambda: voxels.save(), ValueError), "a VoxelTerrain isn't saved while the game runs")
        self.check(voxels.nav_rebuild and voxels.debris_amount == 0.0 and abs(voxels.debris_size - 0.25) < 1e-6
                   and abs(voxels.debris_lifetime - 4.0) < 1e-6 and voxels.debris_mesh(1) == "", "VoxelTerrain debris and navmesh defaults")
        voxels.debris_amount = 1.5
        voxels.debris_size = 0.2
        voxels.set_debris_mesh(3, "Builtin/Sphere")
        self.check(voxels.debris_amount == 1.5 and voxels.debris_mesh(3) == "Builtin/Sphere", "VoxelTerrain debris settings")
        self.check(voxels.dig_sphere(Vec3(-500.0, 2.0, 500.0), 1.5, debris=2.0), "dig_sphere with debris")
        self.check(any(child.name.startswith("Debris: ") and child.get_component(bellows.ParticleEmitter) is not None
                       for child in quarry.children), "digging in play makes a debris emitter")
        self.check(raises(lambda: voxels.dig_box(Vec3(-500.0, 0.0, 500.0), Vec3(-499.0, 1.0, 501.0), debris=20.0), ValueError)
                   and raises(lambda: setattr(voxels, "debris_amount", -1.0), ValueError), "debris amounts out of range are refused")
        self.check(raises(lambda: voxels.rebuild_navmesh(Vec3(0.0, 0.0, 0.0)), ValueError), "rebuild_navmesh needs both corners or neither")
        voxels.nav_rebuild = False
        self.check(not voxels.nav_rebuild, "VoxelTerrain.nav_rebuild")
        voxels.generate(7, hill_height=10.0, caves=0.0)
        hills = voxels.solid_count
        voxels.generate(7, hill_height=10.0, caves=0.0)
        self.check(voxels.solid_count == hills and 64 * 64 * 8 < hills < 64 * 64 * 18, f"generate makes the same hills from a seed ({hills})")
        self.check(voxels.get_voxel(Vec3(-500.0, 0.5, 500.0)) == 3 and voxels.get_voxel(Vec3(-500.0, 31.5, 500.0)) == 0,
                   "generated land is stone below and air above")
        voxels.generate(7, hill_height=10.0, caves=1.0)
        self.check(voxels.solid_count < hills, "generate's caves hollow the stone")
        self.check(raises(lambda: voxels.generate(1, bumpiness=2.0), ValueError) and raises(lambda: voxels.generate(-1), ValueError),
                   "generate refuses settings out of range")
        quarry.destroy()

        gold = bellows.Material.load("Materials/Gold.bmat")
        self.check(gold.path == "Materials/Gold.bmat" and gold.metallic > 0.9, "Material.load")
        try:
            bellows.Material.load("Materials/Missing.bmat")
            self.check(False, "loading a missing material raises")
        except ValueError:
            self.check(True, "loading a missing material raises")

        # Saving writes into the project, so the file is removed again afterwards.
        asset_directory = pathlib.Path(__file__).resolve().parent.parent
        saved_path = "Materials/_FeatureTestSaved.bmat"
        self.check(all(raises(lambda path=path: material.save(path), ValueError)
                       for path in ("../Saved.bmat", "/tmp/Saved.bmat", "Materials/../../Saved.bmat", "Scripts/Saved.py")),
                   "a Material saves only inside the project's assets")
        material.save(saved_path)
        saved_file = asset_directory / saved_path
        self.check(material.path == saved_path and saved_file.is_file(), "Material.save")
        reloaded = bellows.Material.load(saved_path)
        self.check(close(reloaded.roughness, 0.6) and reloaded.alpha_mode == "Mask", "saved materials load back")
        saved_file.unlink(missing_ok=True)
        entity.destroy()

    def test_scripts(self):
        bottle = bellows.find_entity("Water Bottle")
        script = bottle.get_component(bellows.ScriptComponent)
        self.check(script.path == "Scripts/Spinner.py", "authored ScriptComponent")
        self.check(script.fields.get("speed") == 60.0, f"overridden fields are stored in the scene ({script.fields})")
        spinner = bottle.script
        self.check(spinner is not None and spinner is script.instance, "script instance access")
        self.check(spinner.entity == bottle and spinner.speed == 60.0, "fields are applied to the instance")
        self.check(isinstance(spinner.axis, Vec3), "Vec3 fields")
        script.set_field("speed", 75.0)
        self.check(script.fields["speed"] == 75.0, "set_field")
        try:
            script.set_field("speed", object())
            self.check(False, "invalid field types are rejected")
        except TypeError:
            self.check(True, "invalid field types are rejected")
        self.check(self.entity.script is self, "a script can find itself")

        # An entity field: stored by ID in the scene, read as the Entity (or None) by the instance.
        orb = bellows.find_entity("Orbiting Light 1")
        orbit_center = bellows.find_entity("Orbit Center")
        orbit = orb.get_component(bellows.ScriptComponent)
        self.check(orbit.fields.get("around") == orbit_center, f"entity fields are stored in the scene ({orbit.fields})")
        self.check(orb.script.around == orbit_center, "entity fields are applied to the instance as the Entity")
        self.check(close(orb.position.y, orbit_center.position.y + 1.4, 1e-3), "the orbit follows the entity it holds")
        orbit.set_field("around", None)
        self.check(orbit.fields["around"] is None, "set_field(None) clears an entity field")
        orbit.set_field("around", orbit_center)
        self.check(orbit.fields["around"] == orbit_center, "set_field takes an Entity")

    def test_camera_projection(self):
        size = bellows.viewport_size()
        center = bellows.world_to_screen(Vec3(0.0, 0.5, 0.0))
        self.check(center is not None and 0 <= center.x <= size.x and 0 <= center.y <= size.y, f"world_to_screen ({center})")
        ray = bellows.screen_to_world_ray(Vec2(size.x * 0.5, size.y * 0.5))
        camera = bellows.primary_camera()
        self.check(ray is not None and close(ray[1], camera.forward, 1e-3), "screen_to_world_ray through the center follows the camera")
        behind = bellows.world_to_screen(camera.position - camera.forward * 5.0)
        self.check(behind is None, "points behind the camera are not on screen")

    def test_audio(self):
        self.check(bellows.play_sound("Audio/Chime.wav", 0.2), "play_sound")
        self.check(not bellows.play_sound("Audio/Missing.wav"), "play_sound fails for missing clips")
        old_volume = bellows.get_master_volume()
        bellows.set_master_volume(0.5)
        self.check(close(bellows.get_master_volume(), 0.5), "master volume")
        bellows.set_master_volume(old_volume)

        self.check(bellows.bus_names() == ["Master", "Music", "Effects", "Voice"], "bus_names lists the project's own buses")
        bellows.set_bus_volume("Music", 0.25)
        self.check(close(bellows.get_bus_volume("Music"), 0.25), "set_bus_volume")
        bellows.set_bus_muted("Music")
        self.check(bellows.is_bus_muted("Music") and close(bellows.get_bus_volume("Music"), 0.25), "set_bus_muted keeps the volume")
        bellows.set_bus_muted("Music", False)
        bellows.set_bus_volume("Music", 1.0)
        self.check(bellows.play_sound("Audio/Chime.wav", 0.2, "Music"), "play_sound on a bus")
        self.check(raises(lambda: bellows.set_bus_volume("Voices", 1.0), ValueError), "unknown buses are rejected")

        # Bus effects: the project's (from Project Settings), and ones scripts add while playing.
        self.check(bellows.bus_effects("Voice") == ["high_pass"], "a bus's effects come from the project")
        self.check(close(bellows.get_bus_effect("Voice", 0, "cutoff"), 300.0), "an effect's settings come from the project")
        self.check(bellows.play_sound("Audio/Chime.wav", 0.2, "Voice"), "play_sound on a project's own bus")
        index = bellows.add_bus_effect("Music", "reverb")
        self.check(index == 0 and bellows.bus_effects("Music") == ["reverb"], "add_bus_effect")
        bellows.set_bus_effect("Music", index, "room_size", 0.9)
        self.check(close(bellows.get_bus_effect("Music", index, "room_size"), 0.9), "set_bus_effect")
        bellows.set_bus_effect("Music", index, "wet", 7.0)
        self.check(close(bellows.get_bus_effect("Music", index, "wet"), 1.0), "set_bus_effect keeps a setting in its range")
        self.check(bellows.is_bus_effect_enabled("Music", index), "a new effect is on")
        bellows.set_bus_effect_enabled("Music", index, False)
        self.check(not bellows.is_bus_effect_enabled("Music", index), "set_bus_effect_enabled")
        self.check(raises(lambda: bellows.add_bus_effect("Music", "chorus"), ValueError), "unknown effects are rejected")
        self.check(raises(lambda: bellows.set_bus_effect("Music", index, "cutoff", 1.0), ValueError), "a setting the effect hasn't is rejected")
        try:
            bellows.remove_bus_effect("Music", 3)
            message = ""
        except ValueError as error:
            message = str(error)
        self.check("there's no number 3 (the first is 0)" in message, "an effect number past the chain is rejected, counted from 0")
        bellows.remove_bus_effect("Music", index)
        self.check(bellows.bus_effects("Music") == [], "remove_bus_effect")

        speaker = bellows.find_entity("Speaker")
        source = speaker.get_component(bellows.AudioSource)
        self.check(source.bus == "Effects", "AudioSource.bus defaults to Effects")
        source.bus = "Music"
        self.check(source.bus == "Music", "AudioSource.bus")
        self.check(raises(lambda: setattr(source, "bus", "Voices"), ValueError), "AudioSource.bus rejects unknown buses")
        source.bus = "Effects"
        self.check(source.play() and source.is_playing, "AudioSource.play")
        source.pause()
        self.check(not source.is_playing, "AudioSource.pause")
        source.play()
        source.stop()
        self.check(not source.is_playing, "AudioSource.stop")
        listener = bellows.primary_camera().get_component(bellows.AudioListener)
        self.check(listener is not None and listener.active, "AudioListener on the camera")

    def test_screenshots(self):
        folder = bellows.user_folder()
        self.check(os.path.isabs(folder) and folder.endswith(os.path.join("Games", "Feature Test")), f"user_folder ({folder})")
        self.check(bellows.log_folder() == os.path.join(folder, "Logs"), f"log_folder ({bellows.log_folder()})")
        try:
            importlib.import_module("bellows.editor")  # Only the editor has it
            in_editor = True
        except ImportError:
            in_editor = False
        self.check(bellows.started_from_editor() == in_editor, f"started_from_editor ({bellows.started_from_editor()}, in the editor: {in_editor})")
        path = bellows.save_screenshot("FeatureTest/shot.png", 320)
        self.check(path == os.path.join(folder, "FeatureTest", "shot.png"), f"save_screenshot returns the full path ({path})")
        with open(path, "rb") as file:
            header = file.read(24)
        width, height = struct.unpack(">II", header[16:24])
        self.check(header[:8] == b"\x89PNG\r\n\x1a\n" and width == 320 and 0 < height < width, f"save_screenshot writes a scaled PNG ({width}x{height})")
        jpeg = bellows.save_screenshot("FeatureTest/shot.jpg", 0)
        with open(jpeg, "rb") as file:
            self.check(file.read(2) == b"\xff\xd8", "save_screenshot writes JPEG for .jpg")
        self.check(raises(lambda: bellows.save_screenshot("shot.gif"), ValueError), "save_screenshot rejects other formats")

    def test_saved_data(self):
        data = bellows.load_json("Data/FeatureData.json")
        self.check(data["name"] == "FeatureTest data" and data["hard_mode"] is False and data["secret"] is None, "load_json reads a data file")
        self.check([level["title"] for level in data["levels"]] == ["Meadow", "Caves"] and data["levels"][1]["enemies"] == 7, "load_json's lists and dicts")
        self.check(bellows.load_text("Data\\FeatureData.json").startswith("{"), "load_text, with either slash")
        self.check(raises(lambda: bellows.load_json("../FeatureTest.bproject"), ValueError), "data files can't be read from outside Assets")
        self.check(raises(lambda: bellows.load_json("Data/Missing.json"), ValueError), "a missing data file raises ValueError")
        bellows.delete_data("Feature Test Python")
        self.check(bellows.load_data("Feature Test Python", 7) == 7, "load_data's default")
        progress = {"credits": 12.5, "ships": ["Comet", "Nova"], "spawn": bellows.Vec3(1, 2, 3), "docked": True, "captain": None}
        self.check(bellows.save_data("Feature Test Python", progress) and bellows.has_data("Feature Test Python"), "save_data and has_data")
        path = os.path.join(bellows.user_folder(), "Saves", "Feature Test Python.json")
        self.check(os.path.isfile(path), f"saves go to user_folder()/Saves ({path})")
        loaded = bellows.load_data("Feature Test Python")
        self.check(loaded == progress and isinstance(loaded["spawn"], bellows.Vec3), f"load_data gives back what was saved ({loaded})")
        self.check(raises(lambda: bellows.save_data("Feature Test Python", [self.entity]), ValueError), "entities can't be saved")
        self.check(raises(lambda: bellows.save_data("../escape", 1), ValueError), "save names stay in the Saves folder")
        self.check(raises(lambda: bellows.save_data("x", object()), ValueError), "values Python can't save are refused")
        self.check(bellows.delete_data("Feature Test Python") and not bellows.has_data("Feature Test Python"), "delete_data")
        self.check(abs(bellows.real_time() - time.time()) < 5, "real_time is seconds since 1970")

    def test_events(self):
        bellows.emit("feature test", 1, "two", [3], {"four": 4.0}, self.entity)
        self.check(self.events and self.events[-1] == ("feature test", (1.0, "two", [3.0], {"four": 4.0}, self.entity)),
                   "emit reaches on_event, the sender's own included")
        self.check(raises(lambda: bellows.emit("bad", object()), ValueError), "emit rejects values other scripts can't read")
        bellows.emit("feature test vectors", Vec2(1, 2), Vec4(0.5, 0.25, 0, 1))
        self.check(self.events[-1] == ("feature test vectors", ([1.0, 2.0], [0.5, 0.25, 0.0, 1.0])),
                   "emit sends Vec2 and Vec4 as lists of numbers")

    def test_ui_focus(self):
        # A small menu under this test's own entity: UI events climb through non-UI parents to its script.
        menu = bellows.create_entity("Focus Test Menu", parent=self.entity)
        canvas = menu.add_component(bellows.UICanvas)
        button = bellows.create_entity("Focus Test Button", parent=menu)
        rect = button.add_component(bellows.UIRect)
        self.check(not rect.focus(), "a rect that is not focusable cannot take focus")
        rect.focusable = True
        self.check(rect.focus() and rect.focused and bellows.ui_focused() == button, "UIRect.focus gives it focus")
        self.check(self.events and self.events[-1] == ("focused", (button,)), f"focused reaches the scripts above the button ({self.events[-1:]})")
        self.check(not rect.hovered and not rect.pressed, "UIRect hovered and pressed")
        canvas.modal = True
        self.check(canvas.modal, "UICanvas.modal")
        canvas.visible = False
        self.check(not rect.focus(), "hidden UI cannot take focus")
        bellows.ui_clear_focus()
        self.check(bellows.ui_focused() is None and self.events[-1] == ("unfocused", (button,)), "ui_clear_focus")
        self.check(bellows.ui_hovered() is None, "ui_hovered")

        # The everyday UI properties on Entity, and the error that names an entity lacking the component.
        canvas.visible, canvas.modal = True, False
        self.check(menu.visible, "Entity.visible reads a canvas")
        button.visible = False
        self.check(not rect.visible and not button.visible, "Entity.visible sets the UIRect")
        button.visible, button.interactable = True, False
        self.check(not rect.interactable and not button.interactable, "Entity.interactable")
        self.check(not button.focus(), "Entity.focus refuses UI that isn't interactable")
        button.interactable = True
        self.check(button.focus() and bellows.ui_focused() == button, "Entity.focus")
        button.add_component("Text")
        button.text = "Play"
        self.check(button.text == "Play" and button.get_component("Text").text == "Play", "Entity.text")
        try:
            self.entity.text
            self.check(False, "Entity.text needs a Text component")
        except RuntimeError as error:
            self.check(self.entity.name in str(error) and "Text" in str(error), f"Entity.text names the entity ({error})")
        self.check(raises(lambda: setattr(self.entity, "visible", False), RuntimeError), "Entity.visible needs UI")
        self.check(raises(lambda: self.entity.focus(), RuntimeError), "Entity.focus needs a UIRect")

        # Entity.value reads and sets a widget's value: a toggle's on, a slider's value, a dropdown's index.
        slider = button.add_component("UISlider")
        slider.max, slider.step = 100.0, 10.0
        button.value = 47.0
        self.check(close(button.value, 50.0) and close(slider.value, 50.0), f"Entity.value sets a slider ({button.value})")
        self.check(raises(lambda: setattr(button, "value", "loud"), ValueError), "a slider's value is a number")
        button.remove_component("UISlider")
        button.add_component("UIDropdown").options = ["Easy", "Hard"]
        button.value = 1
        self.check(button.value == 1.0 and button.get_component("UIDropdown").selected_text == "Hard", "Entity.value sets a dropdown")
        self.check(raises(lambda: setattr(button, "value", 1.5), ValueError), "a dropdown's value is a whole index")
        button.remove_component("UIDropdown")
        button.add_component("UIToggle")
        button.value = True
        self.check(button.value is True, "Entity.value sets a toggle")
        self.check(raises(lambda: setattr(button, "value", 1), ValueError), "a toggle's value is true or false")
        button.remove_component("UIToggle")
        field = button.add_component("UITextInput")
        field.max_length = 5
        button.value = "Hello\nWorld"
        self.check(button.value == "Hello" and button.text == "Hello", f"Entity.value sets a text input, kept to what typing would keep ({button.value!r})")
        self.check(raises(lambda: setattr(button, "value", 3), ValueError), "a text input's value is text")
        button.remove_component("UITextInput")
        try:
            self.entity.value
            self.check(False, "Entity.value needs a widget")
        except RuntimeError as error:
            self.check(self.entity.name in str(error) and "UISlider" in str(error), f"Entity.value names the entity ({error})")
        bellows.ui_clear_focus()
        menu.destroy()

    def test_destruction(self):
        temporary = bellows.create_entity("Temporary")
        bellows.destroy(temporary)
        self.check(temporary.valid, "destroy is deferred to the end of the frame during play")
        yield
        self.check(not temporary.valid and not temporary, "destroyed entities become invalid at the end of the frame")
        try:
            temporary.name
            self.check(False, "using a destroyed entity raises")
        except RuntimeError:
            self.check(True, "using a destroyed entity raises")

    def test_prefabs(self):
        anchor = bellows.create_entity("Prefab Anchor")
        anchor.position = Vec3(0.0, 0.0, -30.0)
        ball = bellows.instantiate("Prefabs/Ball.bprefab", Vec3(0.0, 5.0, 0.0), anchor)
        self.check(ball.parent == anchor and ball.has_component("RigidBody") and ball.has_component("SphereCollider"), "instantiate a prefab under a parent")
        self.check(close(ball.local_position, (0.0, 5.0, 0.0)) and close(ball.position, (0.0, 5.0, -30.0)), "prefab position")
        try:
            bellows.instantiate("Prefabs/Missing.bprefab")
            self.check(False, "instantiating a missing prefab raises")
        except ValueError:
            self.check(True, "instantiating a missing prefab raises")
        yield
        anchor.destroy()

    def test_physics(self):
        # A ball dropped onto the ground comes to rest on it.
        ball = bellows.instantiate("Prefabs/Ball.bprefab", Vec3(6.0, 4.0, 6.0))
        ball.name = "Drop Test Ball"
        body = ball.get_component(bellows.RigidBody)
        yield from self.wait_until(lambda: ball.script is not None and "Ground" in ball.script.hits, 4.0)
        self.check("Ground" in ball.script.hits, f"collision callbacks report the ground ({ball.script.hits})")
        yield from self.wait_seconds(1.5)
        radius = ball.get_component(bellows.SphereCollider).radius * ball.scale.x
        self.check(close(ball.position.y, radius, 0.05), f"the ball rests on the ground (y = {ball.position.y:.3f})")

        # Velocity, impulses, forces and torque.
        body.velocity = Vec3(0.0, 5.0, 0.0)
        self.check(close(body.velocity, (0.0, 5.0, 0.0), 1e-3), "RigidBody.velocity")
        # A few physics steps' time: a frame can be shorter than a step.
        yield from self.wait_seconds(0.1)
        self.check(ball.position.y > radius + 0.1, f"velocity moves the body (y = {ball.position.y:.3f})")
        yield from self.wait_seconds(1.5)
        start = ball.position
        body.add_impulse(Vec3(2.0 * body.mass, 0.0, 0.0))
        yield from self.wait_frames(3)
        self.check(ball.position.x > start.x + 0.02, "add_impulse pushes the body")
        body.velocity = Vec3(0.0)
        body.angular_velocity = Vec3(0.0, 4.0, 0.0)
        self.check(close(body.angular_velocity, (0.0, 4.0, 0.0), 1e-3), "RigidBody.angular_velocity")
        body.angular_velocity = Vec3(0.0)
        before = body.angular_velocity.length()
        for _ in range(5):
            body.add_torque(Vec3(0.0, 5.0 * body.mass, 0.0))
            yield
        self.check(body.angular_velocity.length() > before, "add_torque spins the body")
        body.gravity_scale = 0.0
        body.velocity = Vec3(0.0)
        body.teleport(Vec3(6.0, 3.0, 6.0))
        yield
        for _ in range(10):
            body.add_force(Vec3(0.0, 0.0, 30.0 * body.mass))
            yield
        self.check(ball.position.z > 6.02 and close(ball.position.y, 3.0, 0.1), f"add_force and teleport ({ball.position})")

        # Joints: a door on a hinge, turned by its motor to an angle, then to another during play; and a lamp on a rope.
        door = bellows.create_entity("Joint Test Door")
        door.position = Vec3(-6.0, 1.5, 8.0)
        door.scale = Vec3(1.0, 2.0, 0.1)
        door.add_component(bellows.MeshRenderer).mesh = "Builtin/Cube"
        door.add_component(bellows.RigidBody).mass = 20.0
        door.add_component(bellows.BoxCollider)
        hinge = door.add_component(bellows.Joint)
        hinge.anchor, hinge.axis = Vec3(-0.5, 0.0, 0.0), Vec3(0.0, 1.0, 0.0)
        hinge.use_limits, hinge.min_angle, hinge.max_angle = True, -100.0, 100.0
        hinge.motor, hinge.motor_target = "Position", 60.0
        yield from self.wait_until(lambda: close(hinge.angle, 60.0, 1.5), 3.0)
        self.check(close(hinge.angle, 60.0, 1.5), f"a hinge's position motor turns a door to 60 degrees (at {hinge.angle:.1f})")
        hinge.motor_target = -45.0
        yield from self.wait_until(lambda: close(hinge.angle, -45.0, 1.5), 3.0)
        self.check(close(hinge.angle, -45.0, 1.5), f"a motor's target changed during play turns it on (at {hinge.angle:.1f})")
        lamp = bellows.create_entity("Joint Test Lamp")
        lamp.position = Vec3(-6.0, 3.0, 11.0)
        lamp.add_component(bellows.RigidBody)
        lamp.add_component(bellows.SphereCollider).radius = 0.2
        rope = lamp.add_component(bellows.Joint)
        rope.type, rope.auto_length, rope.length = "Rope", False, 1.0
        rope.connected_anchor = Vec3(-6.0, 4.5, 11.0)
        yield from self.wait_seconds(1.5)
        self.check(close(lamp.position.y, 3.5, 0.05) and not rope.broken, f"a rope holds a lamp 1 m under its hook (y = {lamp.position.y:.3f})")
        door.destroy()
        lamp.destroy()

        # A ragdoll: a 2 m two-bone column on its own floor, pushed over, then blended back to its standing rest pose.
        floor = bellows.create_entity("Ragdoll Test Floor")
        floor.position, floor.scale = Vec3(-20.0, -0.5, 20.0), Vec3(6.0, 1.0, 6.0)
        floor.add_component(bellows.RigidBody).type = "Static"
        floor.add_component(bellows.BoxCollider)
        column = bellows.create_entity("Ragdoll Test Column")
        column.position = Vec3(-20.0, 0.0, 20.0)
        column.add_component(bellows.MeshRenderer).mesh = "Models/SkinnedColumn.glb"
        poser = column.add_component(bellows.Animator)
        ragdoll = column.add_component(bellows.Ragdoll)
        ragdoll.blend_time = 0.25
        self.check(ragdoll.create_from_skeleton() == 2 and ragdoll.parts == ["Base", "Top"], f"create_from_skeleton gives the column 2 parts ({ragdoll.parts})")
        self.check(raises(lambda: ragdoll.add_impulse(Vec3(0.0, 0.0, 40.0), "Top"), ValueError), "a push needs the ragdoll on")
        standing = poser.bone_position("Top")
        ragdoll.active = True
        ragdoll.add_impulse(Vec3(0.0, 0.0, 40.0), "Top")
        self.check(raises(lambda: ragdoll.add_impulse(Vec3(1.0, 0.0, 0.0), "Hand"), ValueError), "a push on a bone with no part is refused")
        yield
        self.check(ragdoll.is_ragdoll, "a ragdoll turned on in the game has bodies")
        yield from self.wait_seconds(2.5)
        fallen = poser.bone_position("Top")
        self.check(fallen.y < 0.5 and fallen.z > standing.z + 0.5, f"pushed, the column falls over onto the floor (Top at {fallen})")
        ragdoll.active = False
        yield
        self.check(not ragdoll.is_ragdoll, "turned off, its bodies leave the world")
        yield from self.wait_seconds(0.5)
        self.check(close(poser.bone_position("Top"), standing, 1e-3), f"and it blends back to the animated pose ({poser.bone_position('Top')})")
        column.destroy()
        floor.destroy()

        # Gravity can be changed at runtime.
        bellows.set_gravity(Vec3(0.0, -20.0, 0.0))
        self.check(close(bellows.get_gravity(), (0.0, -20.0, 0.0)), "set_gravity")
        bellows.set_gravity(Vec3(0.0, -9.81, 0.0))
        ball.destroy()

        # Upscaling can be changed at runtime (a game's graphics menu), and stays in range.
        self.check(close(bellows.get_render_scale(), 1.0) and close(bellows.get_sharpness(), 0.25), "render scale and sharpness defaults")
        bellows.set_render_scale(0.67)
        bellows.set_sharpness(0.5)
        self.check(close(bellows.get_render_scale(), 0.67) and close(bellows.get_sharpness(), 0.5), "set_render_scale and set_sharpness")
        bellows.set_render_scale(0.1)
        bellows.set_sharpness(3.0)
        self.check(close(bellows.get_render_scale(), 0.5) and close(bellows.get_sharpness(), 1.0), "render scale and sharpness stay in range")
        self.check(raises(lambda: bellows.set_render_scale(float("nan")), ValueError), "a render scale that isn't a number is refused")
        yield from self.wait_seconds(0.2)
        bellows.set_render_scale(1.0)
        bellows.set_sharpness(0.25)

        # HDR: these runs have no HDR screen (headless, or the editor's), so it stays off.
        self.check(not bellows.is_hdr_supported() and not bellows.is_hdr(), "no HDR screen in the test run")
        self.check(not bellows.set_hdr(True) and not bellows.is_hdr(), "set_hdr(True) can't turn HDR on without an HDR screen")
        peak, ui = bellows.get_hdr_peak_brightness(), bellows.get_hdr_ui_brightness()
        self.check(close(peak, 1000.0) and close(ui, 200.0), "HDR brightness defaults")
        # A game's own window may change them; playing in the editor's viewport may not (the editor follows
        # Project Settings).
        may_change = bellows.set_hdr(False)
        if may_change:
            self.check(bellows.set_hdr_peak_brightness(1500.0) and bellows.set_hdr_ui_brightness(250.0), "HDR brightness can be set")
            self.check(close(bellows.get_hdr_peak_brightness(), 1500.0) and close(bellows.get_hdr_ui_brightness(), 250.0), "HDR brightness is kept")
            bellows.set_hdr_peak_brightness(50.0)
            self.check(close(bellows.get_hdr_peak_brightness(), 400.0) and close(bellows.get_hdr_ui_brightness(), 250.0), "the peak stays in range")
            bellows.set_hdr_ui_brightness(480.0)
            self.check(close(bellows.get_hdr_ui_brightness(), 400.0), "UI white is never brighter than the peak")
            bellows.set_hdr_peak_brightness(peak)
            bellows.set_hdr_ui_brightness(ui)
        else:
            self.check(not bellows.set_hdr_peak_brightness(1500.0) and close(bellows.get_hdr_peak_brightness(), peak),
                       "the editor's HDR brightness follows Project Settings")
        self.check(raises(lambda: bellows.set_hdr_peak_brightness(float("nan")), ValueError), "a peak brightness that isn't a number is refused")
        self.check(raises(lambda: bellows.set_hdr_ui_brightness(float("inf")), ValueError), "a UI brightness that isn't a number is refused")

    def test_physics_2d(self):
        # 2D bodies (Box2D) live in their own world: a ball on a ground strip, away from the 3D scene.
        ground = bellows.create_entity("Ground 2D")
        ground.position = Vec3(100.0, 0.0, 0.0)
        ground_body = ground.add_component(bellows.RigidBody2D)
        ground_body.type = "Static"
        ground.add_component(bellows.BoxCollider2D).half_extents = Vec3(5.0, 0.5, 0.0)
        ball = bellows.create_entity("Ball 2D")
        ball.position = Vec3(100.0, 5.0, 2.0)
        body = ball.add_component(bellows.RigidBody2D)
        ball.add_component(bellows.CircleCollider2D).radius = 0.25
        yield from self.wait_until(lambda: close(ball.position.y, 0.75, 0.03) and close(body.velocity, (0.0, 0.0, 0.0), 0.05), 4.0)
        self.check(close(ball.position.y, 0.75, 0.03) and ball.position.z == 2.0, f"a 2D ball rests on 2D ground ({ball.position})")

        # A one-way plank over it: the ball jumps up through it, lands on it, and drops back through on request.
        plank = bellows.create_entity("Plank 2D")
        plank.position = Vec3(100.0, 2.0, 0.0)
        plank_body = plank.add_component(bellows.RigidBody2D)
        plank_body.type, plank_body.one_way = "Static", True
        plank.add_component(bellows.BoxCollider2D).half_extents = Vec3(1.0, 0.1, 0.0)
        yield
        body.velocity = Vec3(0.0, 8.0, 0.0)
        yield from self.wait_until(lambda: close(ball.position.y, 2.35, 0.03) and close(body.velocity, (0.0, 0.0, 0.0), 0.05), 4.0)
        self.check(close(ball.position.y, 2.35, 0.03), f"a 2D body jumps up through a one-way platform and lands on it ({ball.position})")
        body.drop_through()
        self.check(body.dropping_through, "RigidBody2D.drop_through")
        yield from self.wait_until(lambda: close(ball.position.y, 0.75, 0.03) and not body.dropping_through, 4.0)
        self.check(close(ball.position.y, 0.75, 0.03) and not body.dropping_through, f"drop_through lets it fall through the platform ({ball.position})")
        self.check(raises(lambda: body.drop_through(-1.0), ValueError), "drop_through limits")
        plank.destroy()

        body.velocity = Vec3(0.0, 4.0, 0.0)
        self.check(close(body.velocity, (0.0, 4.0, 0.0), 1e-3), "RigidBody2D.velocity")
        yield from self.wait_seconds(0.1)
        self.check(ball.position.y > 0.9, f"velocity moves a 2D body (y = {ball.position.y:.3f})")
        body.gravity_scale = 0.0
        body.velocity = Vec3(0.0)
        body.teleport(Vec3(100.0, 3.0, 2.0))
        self.check(close(ball.position, (100.0, 3.0, 2.0)), "RigidBody2D.teleport")
        body.add_impulse(Vec3(2.0 * body.mass, 0.0, 0.0))
        self.check(close(body.velocity, (2.0, 0.0, 0.0), 1e-3), "add_impulse sets a 2D body moving")
        body.angular_velocity = 90.0
        self.check(close(body.angular_velocity, 90.0, 0.01), "RigidBody2D.angular_velocity is in degrees per second")
        body.angular_velocity = 0.0
        for _ in range(5):
            body.add_torque(5.0)
            yield
        self.check(body.angular_velocity > 0.0, "add_torque turns a 2D body counterclockwise")
        body.velocity = Vec3(0.0)
        for _ in range(5):
            body.add_force(Vec3(0.0, 30.0 * body.mass, 0.0))
            yield
        self.check(body.velocity.y > 0.0, "add_force pushes a 2D body")
        self.check(raises(lambda: setattr(body, "friction", -1.0), ValueError) and raises(lambda: setattr(body, "type", "Floating"), ValueError),
                   "RigidBody2D limits")

        hit = bellows.raycast_2d(Vec3(97.0, 10.0, 7.0), Vec3(0.0, -1.0, 0.0), 50.0)
        self.check(hit is not None and hit.entity == ground and close(hit.distance, 9.5, 0.01) and close(hit.point, (97.0, 0.5, 7.0), 0.01)
                   and close(hit.normal, (0.0, 1.0, 0.0), 1e-3), f"raycast_2d hits 2D ground ({hit})")
        self.check(bellows.raycast_2d(Vec3(97.0, 10.0, 7.0), Vec3(0.0, -1.0, 0.0), 50.0, ignore=ground) is None, "raycast_2d ignore")

        # Every setting, on a body that isn't playing a part.
        shape = bellows.create_entity("Shapes 2D")
        settings = shape.add_component(bellows.RigidBody2D)
        self.check(settings.type == "Dynamic" and close(settings.mass, 1.0) and close(settings.friction, 0.6) and close(settings.gravity_scale, 1.0)
                   and not settings.is_trigger and not settings.fixed_rotation and not settings.continuous and not settings.one_way
                   and not settings.dropping_through, "RigidBody2D defaults")
        settings.type, settings.mass, settings.friction, settings.restitution = "Kinematic", 3.0, 0.2, 0.5
        settings.linear_damping, settings.angular_damping, settings.gravity_scale = 0.4, 0.3, -1.0
        settings.is_trigger, settings.fixed_rotation, settings.continuous, settings.one_way = True, True, True, True
        self.check(settings.type == "Kinematic" and close(settings.mass, 3.0) and close(settings.friction, 0.2) and close(settings.restitution, 0.5)
                   and close(settings.linear_damping, 0.4) and close(settings.angular_damping, 0.3) and close(settings.gravity_scale, -1.0)
                   and settings.is_trigger and settings.fixed_rotation and settings.continuous and settings.one_way, "RigidBody2D properties")
        box = shape.add_component(bellows.BoxCollider2D)
        box.half_extents, box.offset = Vec3(1.0, 2.0, 0.0), Vec3(0.5, -0.5, 0.0)
        circle = shape.add_component(bellows.CircleCollider2D)
        circle.radius, circle.offset = 0.75, Vec3(0.1, 0.2, 0.0)
        capsule = shape.add_component(bellows.CapsuleCollider2D)
        capsule.radius, capsule.half_height, capsule.offset = 0.3, 0.6, Vec3(-0.1, 0.0, 0.0)
        self.check(close(box.half_extents, (1.0, 2.0, 0.0)) and close(box.offset, (0.5, -0.5, 0.0)) and close(circle.radius, 0.75)
                   and close(circle.offset, (0.1, 0.2, 0.0)) and close(capsule.radius, 0.3) and close(capsule.half_height, 0.6)
                   and close(capsule.offset, (-0.1, 0.0, 0.0)), "2D collider properties")
        self.check(raises(lambda: setattr(box, "half_extents", Vec3(0.0, 1.0, 0.0)), ValueError) and raises(lambda: setattr(circle, "radius", 0.0), ValueError),
                   "2D collider limits")
        self.check(shape.components == ["Transform", "RigidBody2D", "BoxCollider2D", "CircleCollider2D", "CapsuleCollider2D"], f"2D physics components ({shape.components})")
        shape.destroy()
        ball.remove_component("RigidBody2D")
        yield
        self.check(not ball.has_component("RigidBody2D"), "remove_component takes a 2D body out of play")
        ground.destroy()
        ball.destroy()

    def test_tilemaps(self):
        wall = bellows.find_entity("Tile Map")
        tile_map = wall.get_component(bellows.TileMap)
        self.check(tile_map.tileset == "Tiles/FeatureTest.btileset" and tile_map.cell_count == 13 and tile_map.get_cell(0, 0) == 0
                   and tile_map.get_cell(3, 2) == 1 and tile_map.get_cell(1, 3) == 3 and tile_map.get_cell(5, 5) == -1, "the scene's TileMap")
        cells = tile_map.used_cells
        self.check(len(cells) == 13 and close(cells[0], (0.0, 0.0, 0.0)) and close(cells[4], (0.0, 1.0, 0.0)) and close(cells[-1], (1.0, 3.0, 0.0)),
                   "used_cells, row by row from the bottom")
        tiles = bellows.TileSet.load("Tiles/FeatureTest.btileset")
        self.check(tiles.path == "Tiles/FeatureTest.btileset" and tiles.texture == "Textures/Tiles.png" and close(tiles.tile_size, (16.0, 16.0, 0.0))
                   and tiles.filter == "Nearest" and tiles.solid_tiles == [0, 1, 2] and tiles.get_collision(3) == "None", "TileSet.load")
        self.check(tile_map.is_solid(0, 0) and tile_map.is_solid(2, 2) and not tile_map.is_solid(1, 3) and not tile_map.is_solid(9, 9), "TileMap.is_solid")
        self.check(tile_map.get_collision(0, 0) == "Solid" and tile_map.get_collision(1, 3) == "None" and tile_map.get_collision(9, 9) == "None",
                   "TileMap.get_collision")
        # The wall's cells are half a unit wide, from (-8.6, 0, -6).
        self.check(close(tile_map.world_to_cell(Vec3(-8.4, 0.9, -6.0)), (0.0, 1.0, 0.0)) and close(tile_map.world_to_cell(Vec3(-8.7, -0.1, -6.0)), (-1.0, -1.0, 0.0)),
                   "TileMap.world_to_cell")
        self.check(close(tile_map.cell_to_world(1, 3), (-7.85, 1.75, -6.0)), f"TileMap.cell_to_world ({tile_map.cell_to_world(1, 3)})")

        # A 2D ball lands on the grass (the wall's top is at y = 1.5), past the flower, which isn't solid.
        ball = bellows.create_entity("Tile Ball")
        ball.position = Vec3(-7.85, 4.0, -6.0)
        ball.add_component(bellows.RigidBody2D)
        ball.add_component(bellows.CircleCollider2D).radius = 0.2
        yield from self.wait_until(lambda: close(ball.position.y, 1.7, 0.02), 4.0)
        self.check(close(ball.position.y, 1.7, 0.02), f"a 2D body stands on solid tiles ({ball.position})")
        # Digging out the two columns under it lets it fall through.
        self.check(tile_map.fill(1, 0, 2, 2, -1) == 6, "fill with -1 empties a rectangle")
        yield from self.wait_until(lambda: ball.position.y < 0.0, 3.0)
        self.check(ball.position.y < 0.0, f"a 2D body falls through dug-out tiles ({ball.position})")
        ball.destroy()
        tile_map.fill(1, 0, 2, 1, 0)
        tile_map.fill(1, 2, 2, 2, 1)
        self.check(tile_map.cell_count == 13 and tile_map.get_cell(2, 2) == 1, "fill puts tiles back")

        tile_map.set_cell(6, 0, 2)
        self.check(tile_map.get_cell(6, 0) == 2 and tile_map.cell_count == 14, "TileMap.set_cell")
        tile_map.erase_cell(6, 0)
        self.check(tile_map.get_cell(6, 0) == -1 and tile_map.cell_count == 13, "TileMap.erase_cell")
        self.check(raises(lambda: tile_map.set_cell(0, 0, -2), ValueError) and raises(lambda: tile_map.set_cell(2000000, 0, 1), ValueError)
                   and raises(lambda: tile_map.fill(0, 0, 2000, 2000, 1), ValueError), "TileMap cell limits")

        # A tileset made by a script, saved, and used: changes reach the maps that use it at once.
        made = bellows.TileSet("Textures/Tiles.png", Vec3(16.0, 16.0, 0.0))
        self.check(made.path == "" and repr(made) == "TileSet(<not saved>)" and made.solid_tiles == [], "a new TileSet")
        made.margin, made.spacing, made.filter = Vec3(0.0, 0.0, 0.0), Vec3(0.0, 0.0, 0.0), "Linear"
        made.set_collision(3, "Solid")
        asset_directory = pathlib.Path(__file__).resolve().parent.parent
        saved_path = "Tiles/_FeatureTestSaved.btileset"
        made.save(saved_path)
        self.check(made.path == saved_path and (asset_directory / saved_path).is_file() and repr(made) == f"TileSet('{saved_path}')", "TileSet.save")
        scratch = bellows.create_entity("Scratch Tiles")
        scratch_map = scratch.add_component(bellows.TileMap)
        scratch_map.tileset, scratch_map.collision = saved_path, False
        scratch_map.set_cell(0, 0, 3)
        self.check(scratch_map.is_solid(0, 0), "a TileMap uses a saved TileSet")
        made.set_collision(3, "None")
        self.check(not scratch_map.is_solid(0, 0) and bellows.TileSet.load(saved_path).get_collision(3) == "None", "TileSet changes reach its TileMaps at once")
        made.set_collision(3, "Platform")
        self.check(made.get_collision(3) == "Platform" and made.platform_tiles == [3] and made.solid_tiles == []
                   and scratch_map.get_collision(0, 0) == "Platform" and not scratch_map.is_solid(0, 0), "one-way platform tiles")
        made.set_collision(3, "None")

        # Terrains: tiles 4 to 19 are a sides set, tile 4 + the sides it joins (N 1, E 2, S 4, W 8).
        made.add_terrain("Ground", "Sides")
        for joins in range(16):
            made.set_tile_terrain(4 + joins, "Ground", [name for bit, name in ((1, "N"), (2, "E"), (4, "S"), (8, "W")) if joins & bit])
        self.check(made.terrains == ["Ground"] and made.get_tile_terrain(4 + 5) == "Ground" and made.get_tile_joins(4 + 5) == ["N", "S"]
                   and made.get_tile_terrain(3) == "", "TileSet terrains")
        scratch_map.clear()
        self.check(scratch_map.fill_terrain(0, 0, 2, 1, "Ground") == 6 and scratch_map.get_cell(1, 1) == 4 + 2 + 4 + 8
                   and scratch_map.get_cell(0, 0) == 4 + 1 + 2 and scratch_map.get_terrain(2, 0) == "Ground", "fill_terrain picks tiles that join up")
        self.check(scratch_map.paint_terrain(1, 1, "") == 4 and scratch_map.get_cell(1, 1) == -1 and scratch_map.get_cell(1, 0) == 4 + 2 + 8
                   and scratch_map.get_terrain(1, 1) == "", "paint_terrain with \"\" empties a cell and its neighbors join up again")
        self.check(raises(lambda: made.add_terrain("Ground"), ValueError) and raises(lambda: made.add_terrain("Lava", "Wavy"), ValueError)
                   and raises(lambda: scratch_map.paint_terrain(0, 0, "Sky"), ValueError)
                   and raises(lambda: made.set_tile_terrain(1, "Ground", ["Up"]), ValueError), "terrain limits")
        made.remove_terrain("Ground")
        self.check(made.terrains == [] and made.get_tile_terrain(4) == "", "TileSet.remove_terrain")

        # Animated tiles.
        made.set_animation(20, [20, 21, 22], 4.0)
        self.check(made.get_animation(20) == [20, 21, 22] and close(made.get_animation_fps(20), 4.0) and made.get_animation(3) == [], "TileSet animations")
        made.set_animation(20, [])
        self.check(made.get_animation(20) == [] and made.get_animation_fps(20) == 0.0, "an animation with no frames stops")
        self.check(raises(lambda: made.set_animation(20, [20, 21], 0.0), ValueError) and raises(lambda: made.set_animation(20, [-1]), ValueError),
                   "tile animation limits")
        scratch_map.clear()
        self.check(scratch_map.cell_count == 0, "TileMap.clear")
        scratch.destroy()
        self.check(raises(lambda: bellows.TileSet("Audio/Chime.wav"), ValueError) and raises(lambda: setattr(made, "tile_size", Vec3(0.0, 16.0, 0.0)), ValueError)
                   and raises(lambda: setattr(made, "tile_size", Vec3(16.5, 16.0, 0.0)), ValueError) and raises(lambda: made.set_collision(0, "Bouncy"), ValueError)
                   and raises(lambda: made.get_collision(-1), ValueError) and raises(lambda: bellows.TileSet.load("Tiles/Missing.btileset"), ValueError)
                   and raises(lambda: made.save("Tiles/Wrong.png"), ValueError)
                   and raises(lambda: made.save("../Outside.btileset"), ValueError)
                   and raises(lambda: made.save("/tmp/Outside.btileset"), ValueError), "TileSet limits")
        (asset_directory / saved_path).unlink(missing_ok=True)

    def test_collisions_and_triggers(self):
        zone_entity = bellows.find_entity("Trigger Zone")
        zone = zone_entity.script
        visitor = bellows.instantiate("Prefabs/Ball.bprefab", zone_entity.position + Vec3(0.0, 6.0, 0.0))
        visitor.name = "Trigger Visitor"
        yield from self.wait_until(lambda: "Trigger Visitor" in zone.entered, 4.0)
        self.check("Trigger Visitor" in zone.entered, f"on_trigger_enter ({zone.entered})")
        visitor.get_component(bellows.RigidBody).teleport(zone_entity.position + Vec3(10.0, 2.0, 0.0))
        yield from self.wait_until(lambda: "Trigger Visitor" in zone.exited, 2.0)
        self.check("Trigger Visitor" in zone.exited, f"on_trigger_exit ({zone.exited})")
        visitor.destroy()

    def test_raycasts(self):
        yield
        hit = bellows.raycast(Vec3(-6.0, 10.0, 6.0), Vec3(0.0, -1.0, 0.0), 100.0)
        self.check(hit is not None and hit.entity is not None and hit.entity.name == "Ground", f"raycast hits the ground ({hit})")
        if hit is not None:
            self.check(close(hit.distance, 10.0, 0.01) and close(hit.point, (-6.0, 0.0, 6.0), 0.01), "raycast distance and point")
            self.check(close(hit.normal, (0.0, 1.0, 0.0), 1e-3) and "RaycastHit" in repr(hit), "raycast normal")
        self.check(bellows.raycast(Vec3(0.0, 50.0, 0.0), Vec3(0.0, 1.0, 0.0), 10.0) is None, "raycast misses return None")
        if hit is not None and hit.entity is not None:
            through = bellows.raycast(Vec3(-6.0, 10.0, 6.0), Vec3(0.0, -1.0, 0.0), 100.0, ignore=hit.entity)
            self.check(through is None or through.entity is None or through.entity.name != "Ground", f"raycast ignore passes through ({through})")

    def test_gameplay_scripts(self):
        cannon = bellows.find_entity("Cannon").script
        yield from self.wait_until(lambda: cannon.fired >= 2, 5.0)
        self.check(cannon.fired >= 2, f"the cannon fires prefabs ({cannon.fired})")
        orbiters = [e for e in bellows.get_entities(bellows.PointLight) if e.get_component(bellows.ScriptComponent) is not None]
        start = [e.position for e in orbiters]
        yield from self.wait_frames(5)
        self.check(orbiters and all(not close(a, e.position, 1e-4) for a, e in zip(start, orbiters)), "orbiting lights move")
        bottle = bellows.find_entity("Water Bottle")
        rotation = bottle.rotation
        yield from self.wait_frames(3)
        self.check(not close(rotation, bottle.rotation, 1e-4), "the spinner rotates the bottle")

    def test_tweens(self):
        box = bellows.create_entity("Tween Box")
        box.position = Vec3(0, 0, 0)
        move = bellows.tween(box, "position", Vec3(0, 3, 0), 0.5, "linear")
        self.check(isinstance(move, bellows.Tween) and move.property == "position" and move.entity == box, "tween returns a Tween handle")
        self.check(move.running and not move.finished, "a new tween is running")
        yield from self.wait_until(lambda: move.finished, 2.0)
        self.check(move.finished and not move.running and move.progress == 1.0, "a tween finishes")
        self.check(box.position.y == 3.0, "a tween lands exactly on its target")
        self.check(any(name == "tween finished" and values == (box, "position", float(move.id))
                       for name, values in self.events), "'tween finished' reaches on_event with the entity, property and id")

        spin = bellows.tween_by(box, "rotation", Vec3(0, 90, 0), 10.0, "out", 0.25)
        spin.repeat = 2
        spin.yoyo = True
        spin.while_paused = True
        self.check(spin.repeat == 2 and spin.yoyo and spin.while_paused, "a tween's repeat, yoyo and while_paused can be set")
        self.check(spin.pause() and spin.running and spin.resume(), "a tween pauses and resumes")
        self.check(spin.complete() and spin.finished and abs(box.rotation.y - 90.0) < 1e-3, "complete jumps to the end")

        image = bellows.create_entity("Tween Image")
        image.add_component("UIRect")
        image.add_component("UIImage")
        fade = bellows.tween(image, "UIImage.color", Vec4(1, 1, 1, 0), 5.0)
        self.check(fade.running, "colors tween from a Vec4")
        self.check(bellows.stop_tweens(image) == 1 and not fade.running and not fade.finished, "stop_tweens stops an entity's tweens")
        self.check(raises(lambda: bellows.tween(box, "name", 1, 1), ValueError), "only number and vector properties tween")
        self.check(raises(lambda: bellows.tween(box, "scale", Vec3(2), 1, "wobbly"), ValueError), "unknown easing styles are refused")
        self.check(raises(lambda: bellows.tween(box, "scale", Vec3(2), float("inf")), ValueError), "a tween's length must be finite")
        bellows.destroy(image)
        bellows.destroy(box)
        yield

    def test_animation(self):
        """The Dancer plays SkinnedColumn.glb's clips: "Bend" (2 s) turns its Top bone about Z to 90 degrees
        at 1 s and back; "Wave" (1 s) turns its Base about Y; "Walk" (1 s) moves its Base 2 m along +Z."""
        dancer = bellows.find_entity("Dancer")
        self.check(dancer is not None and dancer.has_component("Animator"), "the Dancer is in the scene")
        if dancer is None:
            return
        animator = dancer.get_component(bellows.Animator)
        self.check(animator.clips == ["Bend", "Wave", "Walk"] and animator.bones == ["Base", "Top"], "Animator clips and bones")
        self.check(animator.clip == "Wave" and animator.playing and close(animator.length, 1.0), "the Dancer plays Wave (its start clip; FeatureTest.forge plays it again at its end)")
        self.check(raises(lambda: animator.play("Dance"), ValueError), "an unknown clip is refused")
        try:
            animator.play("Dance")
        except ValueError as error:
            self.check("Bend, Wave" in str(error), "the refusal lists the clips")
        self.check(raises(lambda: animator.bone_position("Hand"), ValueError), "an unknown bone is refused")
        self.check(raises(lambda: animator.play("Bend", -1.0), ValueError), "a negative fade is refused")

        # Bend, cut in, and held at 1 s: the Top bone has turned 90 degrees, and stays at the knee.
        animator.speed = 1.0
        animator.play("Bend", 0.0)
        self.check(animator.clip == "Bend" and close(animator.time, 0.0) and close(animator.length, 2.0), "play switches clip")
        animator.time = 1.0
        animator.pause()
        self.check(not animator.playing, "pause holds the clip")
        knee = dancer.position + bellows.Vec3(0.0, 1.0, 0.0)
        self.check(close(animator.bone_position("Top"), knee, 1e-3), "bone_position follows the pose")
        self.check(close(animator.bone_rotation("Top").z, 90.0, 0.05), "bone_rotation follows the pose")
        before = animator.time
        yield from self.wait_frames(3)
        self.check(close(animator.time, before), "a paused clip doesn't move")
        animator.resume()
        yield from self.wait_frames(3)
        self.check(animator.playing and animator.time > before, "resume lets it go on")

        # Playing the clip that's playing changes nothing; a new clip fades in.
        time_now = animator.time
        animator.play("Bend")
        self.check(close(animator.time, time_now), "playing the current clip changes nothing")
        animator.stop()
        self.check(not animator.playing and animator.clip == "Bend", "stop holds the pose")

        # A clip that doesn't loop ends once and says so.
        self.events.clear()
        animator.loop = False
        animator.play("Wave", 0.0)
        animator.time = 0.9
        yield from self.wait_until(lambda: not animator.playing, 2.0)
        yield from self.wait_frames(1)
        self.check(not animator.playing and close(animator.time, 1.0), "a clip that doesn't loop stops at its end")
        self.check([values for name, values in self.events if name == "animation finished"] == [(dancer, "Wave")],
                   "'animation finished' reaches on_event once, with the entity and the clip")
        animator.loop = True
        animator.play("Wave", 0.5)

    def test_timeline(self):
        """Timelines/Lift.btimeline (2 s, once) raises a Lift's Car 3 m above the lift (its local_position)
        in its first second, easing in and out, and sends 'lift leaving' at its start and 'lift arrived' at 1 s."""
        lift = bellows.create_entity("Timeline Test Lift")
        lift.position = Vec3(30.0, 0.0, 30.0)
        car = bellows.create_entity("Car")
        car.parent = lift
        car.local_position = Vec3(0.0, 0.0, 0.0)
        timeline = lift.add_component(bellows.Timeline)
        timeline.timeline, timeline.play_on_start = "Timelines/Lift.btimeline", False
        self.events.clear()
        yield from self.wait_frames(3)
        self.check(not timeline.playing and close(car.local_position, (0.0, 0.0, 0.0)), "a Timeline that doesn't play on start waits")
        timeline.play()
        self.check(timeline.playing, "play starts it")
        yield from self.wait_seconds(0.5)
        self.check(0.5 < car.local_position.y < 2.5, f"halfway up the lift's track ({car.local_position.y:.2f} m)")
        yield from self.wait_until(lambda: not timeline.playing, 3.0)
        yield from self.wait_frames(1)
        self.check(close(car.local_position, (0.0, 3.0, 0.0)) and close(timeline.time, 2.0), "at its end the car is 3 m up")
        heard = [(name, values) for name, values in self.events if name.startswith("lift") or name == "timeline finished"]
        self.check(heard == [("lift leaving", (lift, "Timelines/Lift.btimeline")), ("lift arrived", (lift, "Timelines/Lift.btimeline")),
                             ("timeline finished", (lift, "Timelines/Lift.btimeline"))],
                   f"its events and 'timeline finished' reach on_event in order ({heard})")
        timeline.time = 0.5
        yield
        self.check(car.local_position.y < 3.0 and not timeline.playing, "setting time shows that moment, still")
        lift.destroy()

    def test_shape_queries(self):
        """Sweeps and overlaps of a sphere, a box and a capsule, on bodies of their own away from the scene."""
        floor = bellows.create_entity("Query Test Floor")
        floor.position = Vec3(-80.0, -0.5, -80.0)
        floor.add_component(bellows.RigidBody).type = "Static"
        floor.add_component(bellows.BoxCollider).half_extents = Vec3(6.0, 0.5, 6.0)
        wall = bellows.create_entity("Query Test Wall")
        wall.position = Vec3(-74.5, 2.0, -80.0)
        wall.add_component(bellows.RigidBody).type = "Static"
        wall.add_component(bellows.BoxCollider).half_extents = Vec3(0.5, 2.0, 5.0)
        zone = bellows.create_entity("Query Test Zone")
        zone.position = Vec3(-77.0, 1.0, -80.0)
        zone_body = zone.add_component(bellows.RigidBody)
        zone_body.type, zone_body.is_trigger = "Static", True
        zone.add_component(bellows.BoxCollider).half_extents = Vec3(0.25, 1.0, 5.0)
        yield from self.wait_frames(2)

        origin = Vec3(-80.0, 1.0, -80.0)
        hit = bellows.sphere_cast(origin, 0.5, Vec3(1.0, 0.0, 0.0), 20.0)
        self.check(hit is not None and hit.entity == wall and close(hit.distance, 4.5, 0.01) and close(hit.point.x, -75.0, 0.01)
                   and close(hit.normal, (-1.0, 0.0, 0.0), 0.01), "sphere_cast stops where the ball meets the wall, passing the trigger")
        hit = bellows.sphere_cast(origin, 0.5, Vec3(1.0, 0.0, 0.0), 20.0, triggers=True)
        self.check(hit is not None and hit.entity == zone, "sphere_cast meets a trigger when asked")
        self.check(bellows.sphere_cast(origin, 0.5, Vec3(1.0, 0.0, 0.0), 4.0) is None, "sphere_cast meets nothing out of reach")
        hit = bellows.box_cast(origin, Vec3(0.5, 0.5, 0.5), Vec3(1.0, 0.0, 0.0), 20.0, rotation=Vec3(0.0, 45.0, 0.0))
        self.check(hit is not None and hit.entity == wall and 4.28 < hit.distance < 4.33, "box_cast turned 45 degrees meets the wall with a corner")
        hit = bellows.capsule_cast(Vec3(-80.0, 3.0, -80.0), 0.4, 2.0, Vec3(0.0, -1.0, 0.0), 10.0)
        self.check(hit is not None and hit.entity == floor and close(hit.distance, 2.0, 0.01), "capsule_cast lands on the floor")
        hit = bellows.sphere_cast(origin, 0.5, Vec3(1.0, 0.0, 0.0), 20.0, ignore=wall)
        self.check(hit is None, "sphere_cast passes through the entity it ignores")

        around = bellows.overlap_sphere(Vec3(-75.5, 1.5, -80.0), 1.0)
        self.check(around == [wall], f"overlap_sphere finds the wall alone, not the trigger ({[e.name for e in around]})")
        self.check(zone in bellows.overlap_sphere(Vec3(-77.0, 1.0, -80.0), 0.5, triggers=True)
                   and bellows.overlap_sphere(Vec3(-77.0, 1.0, -80.0), 0.5) == [], "overlap_sphere counts triggers only when asked")
        self.check(bellows.overlap_box(Vec3(-80.0, -0.2, -80.0), Vec3(1.0, 0.5, 1.0), ignore=floor) == []
                   and bellows.overlap_box(Vec3(-80.0, -0.2, -80.0), Vec3(1.0, 0.5, 1.0)) == [floor], "overlap_box and ignore")
        self.check(bellows.overlap_capsule(Vec3(-80.0, 2.0, -80.0), 0.3, 1.5) == [], "overlap_capsule finds nothing in empty air")
        self.check(raises(lambda: bellows.sphere_cast(origin, 0.0, Vec3(1.0, 0.0, 0.0)), ValueError)
                   and raises(lambda: bellows.capsule_cast(origin, 1.0, 1.0, Vec3(1.0, 0.0, 0.0)), ValueError)
                   and raises(lambda: bellows.overlap_box(origin, Vec3(1.0, -1.0, 1.0)), ValueError), "shape queries reject bad sizes")
        for thing in (zone, wall, floor):
            thing.destroy()

    def test_character_controller(self):
        """A character controller on a floor of its own, away from the rest of the scene: it falls and lands,
        walks at its velocity, is stopped by a wall, jumps only from the ground, and raycasts hit it."""
        floor = bellows.create_entity("Character Test Floor")
        floor.position = Vec3(-60.0, -0.5, -60.0)
        floor.add_component(bellows.RigidBody).type = "Static"
        floor.add_component(bellows.BoxCollider).half_extents = Vec3(6.0, 0.5, 6.0)
        wall = bellows.create_entity("Character Test Wall")
        wall.position = Vec3(-56.5, 1.0, -60.0)
        wall.add_component(bellows.RigidBody).type = "Static"
        wall.add_component(bellows.BoxCollider).half_extents = Vec3(0.5, 1.0, 6.0)
        hero = bellows.create_entity("Character Test Hero")
        hero.position = Vec3(-60.0, 1.0, -60.0)
        controller = hero.add_component(bellows.CharacterController)
        yield from self.wait_until(lambda: controller.grounded, 3.0)
        # Shown between its last two physics steps, it reaches the floor a frame or two after it lands.
        yield from self.wait_seconds(0.1)
        self.check(controller.grounded and close(hero.position.y, 0.0, 0.03) and controller.ground_entity == floor,
                   f"a CharacterController falls and lands on the floor (y = {hero.position.y:.3f})")
        self.check(close(controller.velocity, (0.0, 0.0, 0.0), 1e-4) and close(controller.ground_normal, (0.0, 1.0, 0.0), 1e-3),
                   "standing, it doesn't fall and the ground faces up")

        controller.velocity = Vec3(2.0, 0.0, 0.0)
        yield from self.wait_seconds(2.5)
        self.check(-57.36 < hero.position.x < -57.29, f"a wall stops it, its side at the wall's face (x = {hero.position.x:.3f})")
        self.check(abs(controller.actual_velocity.x) < 0.05 and close(controller.velocity, (2.0, 0.0, 0.0), 1e-4),
                   "against the wall it doesn't move, though its velocity is what the script set")

        controller.velocity = Vec3(0.0)
        self.check(controller.jump(5.0), "jump works from the ground")
        yield from self.wait_seconds(0.3)
        self.check(not controller.grounded and hero.position.y > 0.8 and not controller.jump(5.0), f"it rises, and can't jump in the air (y = {hero.position.y:.2f})")
        yield from self.wait_until(lambda: controller.grounded, 2.0)
        yield from self.wait_seconds(0.1)
        self.check(controller.grounded and close(hero.position.y, 0.0, 0.03), "it lands again")

        hit = bellows.raycast(hero.position + Vec3(0.0, 5.0, 0.0), Vec3(0.0, -1.0, 0.0), 10.0)
        self.check(hit is not None and hit.entity == hero, "a raycast hits a CharacterController")
        hit = bellows.raycast(hero.position + Vec3(0.0, 5.0, 0.0), Vec3(0.0, -1.0, 0.0), 10.0, ignore=hero)
        self.check(hit is not None and hit.entity == floor, "a raycast that ignores it reaches the floor")

        hero.position = Vec3(-62.0, 2.0, -62.0)
        yield from self.wait_frames(2)
        yield from self.wait_until(lambda: controller.grounded, 2.0)
        yield from self.wait_seconds(0.1)
        self.check(close(hero.position.x, -62.0, 1e-3) and close(hero.position.z, -62.0, 1e-3) and close(hero.position.y, 0.0, 0.03),
                   "setting its position moves it there, and it falls from there")
        for thing in (hero, wall, floor):
            thing.destroy()

    def test_sprite_animation(self):
        """The Coin plays Sprites/Coin.bspriteframes: "Spin" (4 frames at 8 fps, looping) and "Flash" (3 frames at
        10 fps, the middle one twice as long: 0.4 s, once)."""
        coin = bellows.find_entity("Coin")
        animator = coin.get_component(bellows.SpriteAnimator)
        self.check(animator.clips == ["Spin", "Flash"] and animator.clip == "Spin" and animator.playing and animator.looping
                   and animator.frame_count == 4 and close(animator.length, 0.5), "the Coin plays its first clip")
        seen = set()
        for _ in range(40):
            seen.add(animator.frame)
            yield from self.wait_frames(1)
        self.check(seen == {0, 1, 2, 3}, f"a looping clip goes through every frame ({sorted(seen)})")
        self.check(raises(lambda: animator.play("Jump"), ValueError), "an unknown clip is refused")
        try:
            animator.play("Jump")
        except ValueError as error:
            self.check("Spin, Flash" in str(error), "the refusal lists the clips")

        # A frame can be shown and held; pause and resume.
        animator.pause()
        animator.frame = 2
        yield from self.wait_frames(3)
        self.check(not animator.playing and animator.frame == 2, "pause holds the frame, and frame jumps to one")
        self.check(raises(lambda: setattr(animator, "frame", 4), ValueError), "frame stays inside the clip")
        animator.resume()
        self.check(animator.playing, "resume lets it go on")
        animator.play("Spin")
        self.check(animator.playing and animator.clip == "Spin", "playing the clip that plays changes nothing")

        # A clip that doesn't loop ends once, on its last frame, and says so.
        self.events.clear()
        animator.play("Flash")
        self.check(animator.clip == "Flash" and animator.frame == 0 and not animator.looping and close(animator.length, 0.4), "play switches clip")
        yield from self.wait_until(lambda: not animator.playing, 2.0)
        yield from self.wait_frames(1)
        self.check(not animator.playing and animator.frame == 2, "a clip that doesn't loop stops on its last frame")
        self.check([values for name, values in self.events if name == "animation finished"] == [(coin, "Flash")],
                   "'animation finished' reaches on_event once, with the entity and the clip")
        animator.play("Flash")
        self.check(animator.playing and animator.frame == 0, "an ended clip starts over")

        # Backward: from the last frame; stop holds the frame, and playing again starts over.
        animator.speed = -1.0
        animator.play("Spin")
        self.check(animator.frame == 3, f"a clip played backward starts on its last frame ({animator.frame})")
        animator.stop()
        held = animator.frame
        yield from self.wait_frames(3)
        self.check(not animator.playing and animator.frame == held, "stop holds the frame")
        animator.speed = 1.0
        animator.play("Spin")
        self.check(animator.playing and animator.frame == 0, "a stopped clip starts over")

    def test_field_changed(self):
        """The Water Bottle's Spinner has the Inspector field speed (60 in the scene)."""
        bottle = bellows.find_entity("Water Bottle")
        spinner = bottle.get_component(bellows.ScriptComponent).instance
        self.events.clear()
        spinner.speed = 75.0
        spinner.speed = 75.0
        spinner.axis = bellows.Vec3(0.0, 1.0, 0.0)
        spinner.not_a_field = 1
        yield from self.wait_frames(1)
        changes = [values for name, values in self.events if name == "field changed" and values[0] == bottle]
        self.check(changes == [(bottle, "speed", 75.0, 60.0)],
                   f"'field changed' once, with the entity, field, new and old values; not for the same value or other attributes ({changes})")
        spinner.speed = 60.0

    def test_nav_agents(self):
        """The Guard, a NavAgent carrying a kinematic capsule, walks the open ground in front of the camera (z = 7)."""
        guard = bellows.find_entity("Guard")
        agent = guard.get_component(bellows.NavAgent)
        # FeatureTest.forge halted it on its way: it comes to rest, and stays.
        yield from self.wait_until(lambda: agent.velocity.length() < 0.01, 2.0)
        self.check(not agent.moving and agent.destination is None and agent.velocity.length() < 0.01, "the Guard stands until it's sent")
        start = guard.position
        self.events.clear()
        self.check(agent.set_destination(bellows.Vec3(3.0, 0.0, 7.0)), "set_destination on open ground")
        self.check(agent.moving and close(agent.destination, bellows.Vec3(3.0, 0.0, 7.0), 0.2), f"destination ({agent.destination})")
        yield from self.wait_frames(20)
        self.check(agent.velocity.length() > 1.0 and agent.velocity.length() <= agent.speed * 1.05, f"it walks at its speed ({agent.velocity})")
        yield from self.wait_until(lambda: not agent.moving, 8.0)
        self.check(not agent.moving and close(guard.position, bellows.Vec3(3.0, 0.9, 7.0), 0.15),
                   f"the Guard walks there, its capsule on the ground ({guard.position})")
        reached = [values for name, values in self.events if name == "destination reached"]
        self.check(reached == [(guard, True)], f"'destination reached' with the entity and True ({reached})")
        self.check(not agent.set_destination(bellows.Vec3(0.0, 0.0, 500.0)) and agent.destination is None,
                   "set_destination refuses a point off the navmesh, and changes nothing")
        self.check(raises(lambda: agent.set_destination(bellows.Vec3(float("nan"), 0.0, 0.0)), ValueError), "set_destination refuses NaN")

        # Sent back, then stopped on the way: it slows to a stop and says nothing.
        self.events.clear()
        agent.set_destination(start)
        yield from self.wait_frames(20)
        agent.stop()
        self.check(not agent.moving and agent.destination is None, "stop")
        yield from self.wait_frames(60)
        self.check(agent.velocity.length() < 0.05 and not any(name == "destination reached" for name, _ in self.events),
                   "stopped, it comes to rest and sends no 'destination reached'")

    def test_effects(self):
        """Effects played by scripts: Spark.beffect is 0.4 s of sparks (0 to 0.2 s) and a light (0.1 to 0.3 s)."""
        self.events.clear()
        spark = bellows.play_effect("Effects/Spark.beffect", Vec3(300.0, 1.0, 0.0))
        player = spark.get_component(bellows.Effect)
        self.check(spark.name == "Spark" and close(spark.position, (300.0, 1.0, 0.0)) and player.playing and close(player.length, 0.4)
                   and not player.play_on_start, "play_effect makes an entity of its own, playing the effect at the place")
        yield from self.wait_until(lambda: any(name == "effect finished" for name, _ in self.events), 3.0)
        finished = [values for name, values in self.events if name == "effect finished"]
        self.check(len(finished) == 1 and finished[0][0] == spark, f"'effect finished' names the effect's entity ({finished})")
        yield from self.wait_frames(2)
        self.check(not spark.valid, "play_effect's entity removes itself when the effect has finished")
        holder = bellows.create_entity("Effect Holder")
        holder.position = Vec3(-300.0, 0.0, 0.0)
        on_holder = bellows.play_effect_on(holder, "Effects/Spark.beffect")
        self.check(on_holder.parent == holder and close(on_holder.position, (-300.0, 0.0, 0.0)),
                   "play_effect_on puts the effect under the entity, following it")
        self.check(raises(lambda: bellows.play_effect("Effects/Missing.beffect", Vec3(0.0, 0.0, 0.0)), ValueError),
                   "play_effect of a missing effect raises ValueError")
        bellows.destroy(holder)

    def test_debris(self):
        """Mesh debris made here, 200 m away from the rest of the scene: chunks land on a floor and say so."""
        floor = bellows.create_entity("Debris Floor")
        floor.position = Vec3(200.0, -0.5, 0.0)
        floor.add_component(bellows.RigidBody).type = "Static"
        floor.add_component(bellows.BoxCollider).half_extents = Vec3(10.0, 0.5, 10.0)
        rubble = bellows.create_entity("Debris Rubble")
        rubble.position = Vec3(200.0, 3.0, 0.0)
        emitter = rubble.add_component(bellows.ParticleEmitter)
        emitter.play_on_start, emitter.looping, emitter.rate, emitter.burst = False, False, 0.0, 4
        emitter.look, emitter.meshes, emitter.collision = "mesh", ["Builtin/Cube"], "light"
        emitter.lifetime, emitter.speed, emitter.spread_angle, emitter.gravity_scale = 20.0, 1.0, 30.0, 1.0
        emitter.start_size, emitter.end_size, emitter.min_impact_speed, emitter.dust = 0.25, 0.25, 1.0, True
        self.events.clear()
        emitter.play()
        yield from self.wait_until(lambda: len([1 for name, _ in self.events if name == "debris landed"]) >= 4, 4.0)
        landed = [values for name, values in self.events if name == "debris landed"]
        self.check(len(landed) == 4, f"each of the 4 chunks sends 'debris landed' once ({len(landed)})")
        self.check(all(values[0] == rubble and close(values[1].y, 0.0, 0.02) and abs(values[1].x - 200.0) < 5.0 and values[2] > 6.0
                       for values in landed),
                   f"'debris landed' gives the emitter, where it hit the floor and how hard ({landed[:1]})")
        yield from self.wait_frames(30)
        self.check(len([1 for name, _ in self.events if name == "debris landed"]) == 4 and emitter.particle_count == 4,
                   "bouncing again isn't another landing, and the chunks stay")
        bellows.destroy(rubble)
        bellows.destroy(floor)

    def test_paths(self):
        """A Path made here, 100 m away from the rest of the scene, and a cart that follows it."""
        track = bellows.create_entity("Test Track")
        track.position = Vec3(100.0, 0.0, 0.0)
        path = track.add_component(bellows.Path)
        self.check(path.point_count == 2 and not path.closed, f"a new Path has two points ({path.point_count})")
        self.check(close(path.point(0), (98.0, 0.0, 0.0)) and close(path.point(1), (102.0, 0.0, 0.0)),
                   f"points are given in world space ({path.point(0)}, {path.point(1)})")
        path.set_point(0, Vec3(100.0, 0.0, 0.0))
        path.set_point(1, Vec3(110.0, 0.0, 0.0))
        self.check(close(path.length, 10.0, 1e-3), f"length of a straight path ({path.length})")
        self.check(path.add_point(Vec3(105.0, 0.0, 0.0), 1) == 1 and path.point_count == 3 and close(path.point(1), (105.0, 0.0, 0.0)),
                   "add_point before an index")
        self.check(path.add_point(Vec3(110.0, 0.0, 10.0)) == 3 and path.point_count == 4, "add_point at the end")
        path.remove_point(3)
        self.check(path.point_count == 3 and close(path.length, 10.0, 1e-3), "remove_point")
        self.check(close(path.point_at(4.0), (104.0, 0.0, 0.0), 1e-3) and close(path.direction_at(4.0), (1.0, 0.0, 0.0), 1e-3),
                   f"point_at and direction_at ({path.point_at(4.0)}, {path.direction_at(4.0)})")
        self.check(close(path.point_at(50.0), (110.0, 0.0, 0.0), 1e-3), "an open path stops at its end")
        self.check(close(path.nearest_distance(Vec3(107.0, 3.0, 0.0)), 7.0, 1e-3), "nearest_distance")
        path.closed = True
        self.check(path.closed and path.length > 19.9, f"closed, it comes back to its first point ({path.length})")
        path.closed = False
        track.scale = Vec3(2.0, 2.0, 2.0)
        self.check(close(path.length, 20.0, 1e-3) and close(path.point(2), (120.0, 0.0, 0.0), 1e-3),
                   f"scaling the entity scales the path in the world ({path.length})")
        track.scale = Vec3(1.0, 1.0, 1.0)
        for bad, description in ((lambda: path.point(3), "point past the last"), (lambda: path.set_point(-1, Vec3(0.0, 0.0, 0.0)), "set_point -1"),
                                 (lambda: path.add_point(Vec3(0.0, 0.0, 0.0), 9), "add_point past the end"),
                                 (lambda: path.remove_point(5), "remove_point past the last"),
                                 (lambda: path.point_at(float("nan")), "point_at NaN"),
                                 (lambda: path.set_point(0, Vec3(float("inf"), 0.0, 0.0)), "set_point infinity")):
            self.check(raises(bad, ValueError), f"{description} raises ValueError")

        cart = bellows.create_entity("Test Cart")
        follower = cart.add_component(bellows.PathFollower)
        self.check(follower.path is None and close(follower.speed, 2.0) and follower.end_mode == "loop"
                   and follower.facing == "forward_3d" and follower.playing and close(follower.start_distance, 0.0),
                   "PathFollower defaults")
        self.check(raises(lambda: setattr(follower, "path", cart), ValueError), "a follower can't follow a path on its own entity")
        self.check(raises(lambda: setattr(follower, "path", bellows.find_entity("Guard")), ValueError), "path must have a Path")
        self.check(raises(lambda: setattr(follower, "end_mode", "bounce"), ValueError), "an unknown end_mode raises ValueError")
        self.check(raises(lambda: setattr(follower, "facing", "up"), ValueError), "an unknown facing raises ValueError")
        self.check(raises(lambda: setattr(follower, "speed", float("nan")), ValueError), "speed refuses NaN")
        follower.path = track
        follower.speed = 5.0
        follower.end_mode = "stop"
        follower.facing = "forward_3d"
        follower.start_distance = 2.0
        self.check(follower.path == track and follower.end_mode == "stop" and close(follower.start_distance, 2.0), "PathFollower properties")

        self.events.clear()
        yield from self.wait_frames(2)
        self.check(cart.position.x > 102.0 and abs(cart.position.y) < 1e-3, f"it moves along the path ({cart.position})")
        self.check(close(cart.forward, (1.0, 0.0, 0.0), 1e-3), f"'forward_3d' turns its forward along the path ({cart.forward})")
        yield from self.wait_until(lambda: not follower.playing, 4.0)
        self.check(not follower.playing and close(cart.position, (110.0, 0.0, 0.0), 1e-3) and close(follower.distance, 10.0, 1e-3),
                   f"'stop' stays at the end and stops playing ({cart.position})")
        ends = [values for name, values in self.events if name == "path ended"]
        self.check(ends == [(cart, track)], f"'path ended' once, with the follower and the path ({ends})")

        follower.distance = 4.0
        self.check(close(cart.position, (104.0, 0.0, 0.0), 1e-3), f"setting distance moves it there at once ({cart.position})")
        follower.end_mode = "ping_pong"
        follower.speed = -20.0
        follower.play()
        self.events.clear()
        yield from self.wait_until(lambda: any(name == "path ended" for name, _ in self.events), 2.0)
        self.check(any(name == "path ended" for name, _ in self.events), "'ping_pong' sends 'path ended' at each turn")
        follower.stop()
        held = cart.position
        yield from self.wait_frames(3)
        self.check(not follower.playing and close(cart.position, held), "stop holds it where it is")

        # A road swept along the track: drawn, and a static collider without a RigidBody.
        road = track.add_component(bellows.PathMesh)
        self.check(road.mode == "extrude" and road.shape == "strip" and close(road.width, 2.0) and road.collider, "PathMesh defaults")
        road.width = 4.0
        road.offset = Vec3(0.0, 0.25, 0.0)
        yield from self.wait_frames(2)
        self.check(road.vertex_count > 0, f"a PathMesh builds its mesh ({road.vertex_count} vertices)")
        hit = bellows.raycast(Vec3(105.0, 10.0, 1.5), Vec3(0.0, -1.0, 0.0), 50.0)
        self.check(hit is not None and hit.entity == track and close(hit.point.y, 0.25, 1e-3), f"a ray lands on the road ({hit})")
        road.collider = False
        yield from self.wait_frames(2)
        self.check(bellows.raycast(Vec3(105.0, 10.0, 1.5), Vec3(0.0, -1.0, 0.0), 50.0) is None, "collider off: the ray falls through")
        flat = road.vertex_count
        road.shape = "tube"
        road.radius = 0.5
        road.sides = 6
        yield from self.wait_frames(2)
        self.check(road.vertex_count > flat, f"a tube has more vertices than a strip ({road.vertex_count})")
        road.shape = "custom"
        road.custom_shape = [Vec3(-1.0, 0.0, 0.0), Vec3(-1.0, 0.2, 0.0), Vec3(1.0, 0.2, 0.0)]
        self.check(close(road.custom_shape[1], (-1.0, 0.2, 0.0)), "custom_shape reads back as points (x, y, 0)")
        for bad, description in ((lambda: setattr(road, "mode", "melt"), "an unknown mode"), (lambda: setattr(road, "shape", "star"), "an unknown shape"),
                                 (lambda: setattr(road, "sides", 2), "2 sides"), (lambda: setattr(road, "width", 0.0), "width 0"),
                                 (lambda: setattr(road, "custom_shape", [Vec3(float("nan"), 0.0, 0.0)]), "a NaN shape point")):
            self.check(raises(bad, ValueError), f"{description} raises ValueError")
        road.mode = "bend"
        road.mesh = ""
        yield from self.wait_frames(2)
        self.check(road.vertex_count == 0, "bend with no model builds nothing")

        # Copies along the track (10 m long): models first, then a prefab's copies as child entities.
        posts = track.add_component(bellows.PathSpawner)
        self.check(posts.item == "model" and close(posts.spacing, 2.0) and posts.side == "center" and posts.face_path, "PathSpawner defaults")
        posts.spacing = 2.5
        posts.side = "both"
        yield from self.wait_frames(2)
        self.check(posts.count == 10 and posts.copies == [], f"models every 2.5 m on both sides ({posts.count})")
        posts.item = "prefab"
        posts.prefab = "Prefabs/Ball.bprefab"
        posts.side = "center"
        posts.spacing = 5.0
        yield from self.wait_frames(2)
        copies = posts.copies
        self.check(posts.count == 3 and len(copies) == 3 and all(c.parent == track for c in copies),
                   f"a prefab's copies are child entities ({posts.count}, {[c.name for c in copies]})")
        # The ball may fall a little in two frames: only where it is along and across the track counts.
        self.check(abs(copies[1].position.x - 105.0) < 0.05 and abs(copies[1].position.z) < 0.05,
                   f"the middle copy is placed 5 m along ({copies[1].position})")
        posts.spacing = 10.0
        yield from self.wait_frames(2)
        self.check(posts.count == 2 and not copies[2].valid, "changed settings replace the copies")
        for bad, description in ((lambda: setattr(posts, "item", "goat"), "an unknown item"), (lambda: setattr(posts, "side", "up"), "an unknown side"),
                                 (lambda: setattr(posts, "spacing", 0.0), "spacing 0"), (lambda: setattr(posts, "scale_jitter", 2.0), "scale_jitter 2"),
                                 (lambda: setattr(posts, "seed", -1), "a negative seed")):
            self.check(raises(bad, ValueError), f"{description} raises ValueError")
        posts.item = "model"
        yield from self.wait_frames(2)
        self.check(posts.copies == [] and posts.count == 2, "back to models, the prefab's copies go")

        track.destroy()
        yield from self.wait_frames(1)
        held = cart.position
        follower.play()
        yield from self.wait_frames(2)
        self.check(follower.path is None and close(cart.position, held), "with its path gone it stays where it is")
        cart.destroy()

    def test_navigation(self):
        """The scene's navmesh is baked from its static colliders; the pedestals (0.6 m, above a 0.4 m step) block the
        straight line from (0, 0, -5) to (0, 0, -1)."""
        start, end = bellows.Vec3(0.0, 0.0, -5.0), bellows.Vec3(0.0, 0.0, -1.0)
        path = bellows.find_path(start, end)
        self.check(len(path) >= 3 and close(path[0], start, 0.2) and close(path[-1], end, 0.2), f"find_path around a pedestal ({path})")
        length = sum((path[i] - path[i - 1]).length() for i in range(1, len(path)))
        self.check(length > 4.1, f"the path bends around the pedestal ({length:.2f} m)")
        self.check(all(bellows.is_navigable(corner) for corner in path), "every corner of the path is navigable")
        self.check(bellows.is_navigable(bellows.Vec3(3.0, 0.0, 3.0)) and not bellows.is_navigable(bellows.Vec3(0.0, 0.0, -3.0)),
                   "is_navigable: open ground, and not inside a pedestal")
        nearest = bellows.nearest_navigable_point(bellows.Vec3(0.0, 0.0, -3.0))
        self.check(nearest is not None and (nearest - bellows.Vec3(0.0, 0.0, -3.0)).length() > 0.8, f"nearest_navigable_point ({nearest})")
        self.check(bellows.nearest_navigable_point(bellows.Vec3(0.0, 0.0, 500.0)) is None, "nearest_navigable_point finds nothing far off the navmesh")
        self.check(raises(lambda: bellows.nearest_navigable_point(start, -1.0), ValueError)
                   and raises(lambda: bellows.nearest_navigable_point(start, float("nan")), ValueError), "nearest_navigable_point's search limits")
        self.check(bellows.find_path(start, bellows.Vec3(0.0, 0.0, 900.0)) == [], "find_path to nowhere gives an empty list")
        bellows.bake_navigation()
        self.check(len(bellows.find_path(start, end)) >= 3, "bake_navigation rebuilds the navmesh while the game runs")
        self.check(raises(lambda: bellows.bake_navigation(start), ValueError), "bake_navigation needs both corners of an area, or neither")
        bellows.bake_navigation(bellows.Vec3(-1.0, 0.0, -6.0), bellows.Vec3(1.0, 0.0, -4.0))
        self.check(bellows.is_navigation_baking(), "an area bakes in the background")
        yield from self.wait_until(lambda: not bellows.is_navigation_baking(), 5.0)
        self.check(not bellows.is_navigation_baking() and len(bellows.find_path(start, end)) >= 3,
                   "the area's new tiles take over, and paths still go round the pedestal")
