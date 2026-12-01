"""Plays the FeatureTest (or FeatureTest2D) scene inside the editor and checks that its test passes.

This covers the editor's play-mode path (scene copy, play/stop) with the complete scripting API, and
with the 2D engine. Run by ctest with BELLOWS_FEATURE_TEST=1, so the test script quits (stops play
mode) when done.
"""

from bellows import editor

SCENES = {"Feature Test": ("Scenes/FeatureTest.bscene", "FEATURE TEST PASSED"),
          "Feature Test 2D": ("Scenes/FeatureTest2D.bscene", "FEATURE TEST 2D PASSED")}
assert editor.project_name() in SCENES, "run with --project Projects/FeatureTest or Projects/FeatureTest2D"
scene, passed = SCENES[editor.project_name()]
assert editor.open_scene(scene)
start = editor.latest_log_sequence()

editor.play()
for _ in range(400):
    if editor.state() == "edit":
        break
    editor.run_frames(10)
else:
    editor.stop()
    raise AssertionError("the feature test did not finish in play mode")

messages = [entry["text"] for entry in editor.logs(start)]
if not any(text.startswith(passed) for text in messages):
    failures = [text for text in messages if "FAILED" in text or text.startswith("  - ")]
    raise AssertionError("the feature test failed in the editor:\n" + "\n".join(failures))
assert not editor.is_dirty(), "playing must not modify the edited scene"
print("Feature test passed in editor play mode")
