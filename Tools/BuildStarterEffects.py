"""Builds the starter effects the editor offers under Content > + > Effect (Resources/Effects/*.beffect and
Starters.json), through the editor's own effect tab. Run it in the editor after Tools/GenerateEffectModels.py:

    BellowsEditor --headless --no-agent-server --run-script Tools/BuildStarterEffects.py --exit

Each effect is made in a scratch project from layers set up as a game would, so what a starter holds is what the
effect tab makes. Models the effects use are under Effects/Models in a project, as the editor copies them there.
"""
import json
import pathlib
import shutil
import tempfile

import bellows
from bellows import Vec3, Vec4, editor

REPOSITORY = pathlib.Path(__file__).resolve().parent.parent
RESOURCES = REPOSITORY / "Resources" / "Effects"

# The menu's groups, in order, and the effects in each.
GROUPS = {
    "Combat": ["Explosion", "Hit Sparks", "Muzzle Flash", "Impact Dust"],
    "Magic": ["Portal", "Healing Aura", "Spell Cast", "Shield Bubble"],
    "Environment": ["Campfire", "Torch", "Smoke Column", "Waterfall Mist"],
    "Destruction": ["Rock Smash", "Crate Break"],
}

ROCKS = ["Effects/Models/Rock1.glb", "Effects/Models/Rock2.glb", "Effects/Models/Rock3.glb"]


def layer(kind, name, start=0.0, duration=0.0):
    entity = editor.add_effect_layer(kind, start)
    entity.name = name
    timing = entity.get_component(bellows.EffectLayer)
    timing.duration = duration
    return entity, timing


def particles(name, start=0.0, duration=0.0, **settings):
    """A particle layer; 'settings' are ParticleEmitter properties."""
    entity, timing = layer("particles", name, start, duration)
    emitter = entity.get_component(bellows.ParticleEmitter)
    # Every starter sets what it needs from these plain values.
    emitter.looping, emitter.rate, emitter.burst = False, 0.0, 0
    emitter.lifetime_variation, emitter.speed_variation = 0.25, 0.25
    for key, value in settings.items():
        setattr(emitter, key, value)
    return entity, emitter


def debris(name, start=0.0, **settings):
    entity, timing = layer("mesh_debris", name, start)
    emitter = entity.get_component(bellows.ParticleEmitter)
    for key, value in settings.items():
        setattr(emitter, key, value)
    return entity, emitter


def light(name, start, duration, color, intensity, light_range, fade):
    entity, timing = layer("light", name, start, duration)
    point = entity.get_component(bellows.PointLight)
    point.color, point.intensity, point.range = color, intensity, light_range
    timing.fade = fade
    return entity


def shake(name, start, strength, length, radius):
    entity, timing = layer("camera_shake", name, start)
    timing.shake_strength, timing.shake_length, timing.shake_radius = strength, length, radius
    return entity


FLASH = [[0.0, 1.0], [0.15, 0.45], [1.0, 0.0]]
FLICKER = [[0.0, 1.0], [0.12, 0.8], [0.25, 1.0], [0.4, 0.85], [0.55, 1.0], [0.7, 0.78], [0.85, 0.95], [1.0, 1.0]]
FIRE = [[0.0, 1.0, 0.92, 0.6, 1.0], [0.25, 1.0, 0.55, 0.12, 0.9], [0.7, 0.7, 0.18, 0.04, 0.5], [1.0, 0.25, 0.06, 0.02, 0.0]]
SMOKE_DARK = [[0.0, 0.16, 0.15, 0.14, 0.0], [0.12, 0.18, 0.17, 0.16, 0.65], [0.6, 0.3, 0.29, 0.28, 0.4], [1.0, 0.42, 0.41, 0.4, 0.0]]
FLAME = [[0.0, 1.0, 0.75, 0.35, 0.0], [0.1, 1.0, 0.62, 0.2, 1.0], [0.5, 1.0, 0.35, 0.06, 0.8], [1.0, 0.5, 0.08, 0.02, 0.0]]
SMOKE_LIGHT = [[0.0, 0.3, 0.29, 0.28, 0.0], [0.15, 0.32, 0.31, 0.3, 0.35], [1.0, 0.45, 0.44, 0.43, 0.0]]
DUST = [[0.0, 0.55, 0.49, 0.41, 0.0], [0.15, 0.55, 0.49, 0.41, 0.55], [1.0, 0.62, 0.57, 0.5, 0.0]]


def explosion():
    editor.set_effect_length(2.5)
    light("Flash", 0.0, 0.6, Vec3(1.0, 0.62, 0.3), 40.0, 14.0, FLASH)
    particles("Fireball", 0.0, 0.1, burst=36, shape="sphere", shape_size=Vec3(0.35, 0.35, 0.35), outward=True, spread_angle=180.0,
              speed=3.2, drag=3.5, lifetime=0.75, start_size=0.7, end_size=1.8, size_curve=[[0.0, 0.4], [0.25, 1.0], [1.0, 1.2]],
              color_gradient=FIRE, intensity=3.0, rotation_variation=180.0, spin_speed=40.0, spin_variation=60.0)
    particles("Sparks", 0.0, 0.1, burst=70, shape="sphere", shape_size=Vec3(0.2, 0.2, 0.2), outward=True, spread_angle=180.0,
              speed=13.0, speed_variation=0.45, drag=1.6, gravity_scale=1.0, lifetime=0.8, lifetime_variation=0.5,
              start_size=0.07, end_size=0.02, start_color=Vec4(1.0, 0.85, 0.5, 1.0), end_color=Vec4(1.0, 0.35, 0.05, 0.0),
              intensity=5.0, facing="stretched", stretch_amount=0.04)
    particles("Smoke", 0.12, 0.15, burst=22, shape="sphere", shape_size=Vec3(0.5, 0.5, 0.5), outward=True, spread_angle=180.0,
              speed=1.6, drag=1.8, gravity_scale=-0.12, lifetime=2.2, lifetime_variation=0.3, start_size=1.1, end_size=3.4,
              color_gradient=SMOKE_DARK, blend="alpha", noise_strength=0.6, rotation_variation=180.0, spin_speed=12.0, spin_variation=20.0)
    debris("Chunks", 0.0, meshes=ROCKS, burst=14, speed=7.5, spread_angle=70.0, start_size=0.17, end_size=0.17, lifetime=4.0,
           bounce=0.3, friction=0.6, dust_size=0.7)
    shake("Shake", 0.0, 1.4, 0.6, 40.0)


def hit_sparks():
    editor.set_effect_length(0.6)
    light("Flash", 0.0, 0.15, Vec3(1.0, 0.8, 0.5), 8.0, 4.0, FLASH)
    particles("Core", 0.0, 0.05, burst=1, speed=0.0, lifetime=0.09, lifetime_variation=0.0, start_size=0.55, end_size=0.15,
              start_color=Vec4(1.0, 0.95, 0.8, 1.0), end_color=Vec4(1.0, 0.6, 0.2, 0.0), intensity=4.0)
    particles("Sparks", 0.0, 0.05, burst=26, spread_angle=55.0, speed=9.0, speed_variation=0.5, drag=2.0, gravity_scale=0.6,
              lifetime=0.32, lifetime_variation=0.5, start_size=0.05, end_size=0.015, start_color=Vec4(1.0, 0.9, 0.6, 1.0),
              end_color=Vec4(1.0, 0.45, 0.1, 0.0), intensity=5.0, facing="stretched", stretch_amount=0.035)


def muzzle_flash():
    editor.set_effect_length(0.6)
    light("Flash", 0.0, 0.08, Vec3(1.0, 0.75, 0.4), 14.0, 5.0, FLASH)
    particles("Flash", 0.0, 0.03, burst=3, spread_angle=8.0, speed=2.5, lifetime=0.09, lifetime_variation=0.2, start_size=0.75,
              end_size=0.3, start_color=Vec4(1.0, 0.9, 0.6, 1.0), end_color=Vec4(1.0, 0.5, 0.1, 0.0), intensity=5.0,
              rotation_variation=180.0)
    particles("Streak", 0.0, 0.03, burst=2, spread_angle=3.0, speed=9.0, lifetime=0.08, lifetime_variation=0.1, start_size=0.3,
              end_size=0.12, start_color=Vec4(1.0, 0.85, 0.5, 1.0), end_color=Vec4(1.0, 0.45, 0.1, 0.0), intensity=5.0,
              facing="stretched", stretch_amount=0.06)
    particles("Sparks", 0.0, 0.03, burst=8, spread_angle=14.0, speed=16.0, drag=2.0, lifetime=0.12, lifetime_variation=0.4,
              start_size=0.03, end_size=0.01, start_color=Vec4(1.0, 0.85, 0.5, 1.0), end_color=Vec4(1.0, 0.4, 0.1, 0.0),
              intensity=5.0, facing="stretched", stretch_amount=0.03)
    particles("Smoke", 0.03, 0.05, burst=5, spread_angle=20.0, speed=1.2, drag=2.5, gravity_scale=-0.05, lifetime=0.55,
              start_size=0.18, end_size=0.6, color_gradient=[[0.0, 0.6, 0.6, 0.6, 0.0], [0.15, 0.6, 0.6, 0.6, 0.35], [1.0, 0.7, 0.7, 0.7, 0.0]],
              blend="alpha", noise_strength=0.8, rotation_variation=180.0)


def impact_dust():
    editor.set_effect_length(1.6)
    particles("Dust Ring", 0.0, 0.05, burst=34, shape="ring", shape_size=Vec3(0.25, 0.25, 0.25), outward=True, spread_angle=80.0,
              speed=3.0, drag=4.0, gravity_scale=-0.05, lifetime=1.2, lifetime_variation=0.3, start_size=0.35, end_size=1.3,
              color_gradient=DUST, blend="alpha", rotation_variation=180.0, spin_speed=15.0, spin_variation=25.0)
    debris("Pebbles", 0.0, meshes=ROCKS, burst=8, speed=3.5, spread_angle=50.0, start_size=0.06, end_size=0.06, lifetime=2.5,
           dust=False)
    shake("Thump", 0.0, 0.35, 0.3, 15.0)


def portal():
    editor.set_effect_length(4.0)
    ring, _ = layer("effect_shape", "Ring")
    shape = ring.get_component(bellows.EffectShape)
    shape.shape, shape.radius, shape.inner_radius, shape.loop, shape.duration = "ring", 1.3, 1.05, True, 4.0
    shape.color, shape.intensity, shape.spin_speed, shape.edge_fade = Vec4(0.55, 0.35, 1.0, 1.0), 1.6, 30.0, 0.45
    ring.transform.rotation = Vec3(90.0, 0.0, 0.0)
    ring.transform.position = Vec3(0.0, 1.4, 0.0)
    glow, _ = layer("effect_shape", "Glow")
    inner = glow.get_component(bellows.EffectShape)
    inner.shape, inner.radius, inner.inner_radius, inner.loop, inner.duration = "ring", 1.05, 0.0, True, 4.0
    inner.color, inner.intensity, inner.edge_fade, inner.distortion = Vec4(0.25, 0.15, 0.6, 0.55), 1.4, 0.5, 0.3
    glow.transform.rotation = Vec3(90.0, 0.0, 0.0)
    glow.transform.position = Vec3(0.0, 1.4, 0.0)
    swirl, emitter = particles("Swirl", looping=True, rate=70.0, shape="ring", shape_size=Vec3(1.2, 1.2, 1.2), speed=0.25,
                               spread_angle=180.0, lifetime=1.1, start_size=0.13, end_size=0.0, start_color=Vec4(0.75, 0.55, 1.0, 1.0),
                               end_color=Vec4(0.35, 0.2, 1.0, 0.0), intensity=4.0, noise_strength=2.0, noise_frequency=1.5)
    swirl.transform.rotation = Vec3(90.0, 0.0, 0.0)
    swirl.transform.position = Vec3(0.0, 1.4, 0.0)
    lamp = light("Light", 0.0, 0.0, Vec3(0.6, 0.4, 1.0), 6.0, 6.0, [[0.0, 0.0], [0.1, 1.0], [0.5, 0.85], [1.0, 1.0]])
    lamp.transform.position = Vec3(0.0, 1.4, 0.4)


def healing_aura():
    editor.set_effect_length(2.0)
    particles("Rising Motes", 0.0, 1.4, looping=True, rate=70.0, shape="ring", shape_size=Vec3(0.75, 0.75, 0.75), spread_angle=6.0,
              speed=1.3, lifetime=1.2, start_size=0.15, end_size=0.0, start_color=Vec4(0.6, 1.0, 0.6, 1.0),
              end_color=Vec4(0.3, 1.0, 0.55, 0.0), intensity=3.5, noise_strength=0.6)
    ground_ring, _ = layer("effect_shape", "Ground Ring", 0.0, 1.8)
    ring = ground_ring.get_component(bellows.EffectShape)
    ring.shape, ring.radius, ring.inner_radius, ring.loop, ring.duration = "ring", 0.95, 0.7, False, 1.8
    ring.color, ring.intensity, ring.edge_fade = Vec4(0.4, 1.0, 0.5, 0.9), 2.0, 0.45
    ring.color_gradient = [[0.0, 1.0, 1.0, 1.0, 0.0], [0.15, 1.0, 1.0, 1.0, 1.0], [0.75, 1.0, 1.0, 1.0, 1.0], [1.0, 1.0, 1.0, 1.0, 0.0]]
    ground_ring.transform.position = Vec3(0.0, 0.02, 0.0)
    particles("Glow", 0.0, 0.1, burst=1, speed=0.0, lifetime=1.6, lifetime_variation=0.0, start_size=2.4, end_size=2.4,
              size_curve=[[0.0, 0.5], [0.3, 1.0], [1.0, 1.1]],
              color_gradient=[[0.0, 0.35, 1.0, 0.45, 0.0], [0.25, 0.35, 1.0, 0.45, 0.5], [1.0, 0.35, 1.0, 0.45, 0.0]],
              intensity=1.5, facing="flat")
    light("Light", 0.0, 2.0, Vec3(0.45, 1.0, 0.55), 8.0, 5.0, [[0.0, 0.0], [0.2, 1.0], [0.7, 1.0], [1.0, 0.0]])


def spell_cast():
    editor.set_effect_length(1.4)
    particles("Gather", 0.0, 0.45, looping=True, rate=90.0, shape="sphere", shape_size=Vec3(0.35, 0.35, 0.35), spread_angle=12.0,
              speed=2.6, lifetime=0.45, start_size=0.14, end_size=0.0, start_color=Vec4(0.5, 0.7, 1.0, 1.0),
              end_color=Vec4(0.25, 0.45, 1.0, 0.0), intensity=4.0, facing="stretched", stretch_amount=0.05)
    particles("Release", 0.45, 0.05, burst=50, shape="ring", shape_size=Vec3(0.3, 0.3, 0.3), outward=True, spread_angle=88.0,
              speed=5.0, drag=3.0, lifetime=0.9, start_size=0.2, end_size=0.0, start_color=Vec4(0.7, 0.85, 1.0, 1.0),
              end_color=Vec4(0.35, 0.6, 1.0, 0.0), intensity=5.0)
    particles("Burst", 0.45, 0.05, burst=1, speed=0.0, lifetime=0.35, lifetime_variation=0.0, start_size=2.2, end_size=0.5,
              start_color=Vec4(0.8, 0.9, 1.0, 1.0), end_color=Vec4(0.4, 0.6, 1.0, 0.0), intensity=3.0)
    light("Light", 0.0, 0.9, Vec3(0.55, 0.7, 1.0), 9.0, 6.0, [[0.0, 0.2], [0.45, 0.6], [0.5, 1.0], [1.0, 0.0]])


def shield_bubble():
    editor.set_effect_length(3.0)
    bubble, _ = layer("effect_shape", "Bubble")
    shape = bubble.get_component(bellows.EffectShape)
    shape.shape, shape.radius, shape.loop, shape.duration = "sphere", 1.25, True, 3.0
    shape.color, shape.intensity, shape.rim, shape.edge_fade = Vec4(0.35, 0.8, 1.0, 0.85), 2.2, 2.5, 0.0
    shape.distortion, shape.distortion_scale = 0.15, 3.0
    bubble.transform.position = Vec3(0.0, 1.0, 0.0)
    sparkle, _ = particles("Sparkle", looping=True, rate=24.0, shape="sphere", shape_size=Vec3(1.2, 1.2, 1.2), speed=0.1,
                           spread_angle=180.0, lifetime=0.8, start_size=0.06, end_size=0.0, start_color=Vec4(0.7, 0.95, 1.0, 1.0),
                           end_color=Vec4(0.4, 0.8, 1.0, 0.0), intensity=4.0)
    sparkle.transform.position = Vec3(0.0, 1.0, 0.0)
    lamp = light("Light", 0.0, 0.0, Vec3(0.4, 0.8, 1.0), 2.5, 4.0, [])
    lamp.transform.position = Vec3(0.0, 1.0, 0.0)


def campfire():
    editor.set_effect_length(4.0)
    particles("Flames", looping=True, rate=60.0, shape="box", shape_size=Vec3(0.25, 0.02, 0.25), spread_angle=6.0, speed=1.6,
              lifetime=0.7, lifetime_variation=0.35, start_size=0.38, end_size=0.08, size_curve=[[0.0, 0.7], [0.15, 1.0], [1.0, 0.15]],
              color_gradient=FLAME, intensity=1.8, noise_strength=1.4, noise_frequency=1.6, facing="stretched", stretch_amount=0.12)
    particles("Embers", looping=True, rate=6.0, shape="box", shape_size=Vec3(0.2, 0.05, 0.2), spread_angle=15.0, speed=1.8,
              gravity_scale=-0.1, lifetime=2.0, lifetime_variation=0.4, start_size=0.035, end_size=0.0,
              start_color=Vec4(1.0, 0.7, 0.3, 1.0), end_color=Vec4(1.0, 0.3, 0.05, 0.0), intensity=5.0, noise_strength=2.5)
    particles("Smoke", 0.0, 0.0, looping=True, rate=5.0, shape="box", shape_size=Vec3(0.15, 0.05, 0.15), spread_angle=6.0,
              speed=1.0, lifetime=3.2, start_size=0.5, end_size=2.0, color_gradient=SMOKE_LIGHT, blend="alpha",
              noise_strength=0.5, rotation_variation=180.0, spin_speed=10.0, spin_variation=15.0)[0].transform.position = Vec3(0.0, 0.8, 0.0)
    lamp = light("Firelight", 0.0, 0.0, Vec3(1.0, 0.6, 0.28), 4.0, 7.0, FLICKER)
    lamp.transform.position = Vec3(0.0, 0.6, 0.0)


def torch():
    editor.set_effect_length(4.0)
    particles("Flame", looping=True, rate=45.0, shape="sphere", shape_size=Vec3(0.07, 0.07, 0.07), spread_angle=5.0, speed=1.1,
              lifetime=0.5, lifetime_variation=0.3, start_size=0.24, end_size=0.05, size_curve=[[0.0, 0.7], [0.15, 1.0], [1.0, 0.15]],
              color_gradient=FLAME, intensity=1.8, noise_strength=1.0, noise_frequency=2.2, facing="stretched", stretch_amount=0.1)
    particles("Embers", looping=True, rate=3.0, shape="sphere", shape_size=Vec3(0.06, 0.06, 0.06), spread_angle=12.0, speed=1.3,
              gravity_scale=-0.05, lifetime=1.4, start_size=0.025, end_size=0.0, start_color=Vec4(1.0, 0.7, 0.3, 1.0),
              end_color=Vec4(1.0, 0.3, 0.05, 0.0), intensity=5.0, noise_strength=2.0)
    lamp = light("Firelight", 0.0, 0.0, Vec3(1.0, 0.62, 0.3), 3.5, 5.0, FLICKER)
    lamp.transform.position = Vec3(0.0, 0.3, 0.0)


def smoke_column():
    editor.set_effect_length(5.0)
    particles("Smoke", looping=True, rate=13.0, shape="sphere", shape_size=Vec3(0.3, 0.3, 0.3), spread_angle=8.0, speed=1.6,
              lifetime=4.2, lifetime_variation=0.2, start_size=0.8, end_size=3.6, color_gradient=SMOKE_DARK, blend="alpha",
              noise_strength=0.7, noise_frequency=0.6, rotation_variation=180.0, spin_speed=8.0, spin_variation=14.0)


def waterfall_mist():
    editor.set_effect_length(4.0)
    particles("Mist", looping=True, rate=34.0, shape="box", shape_size=Vec3(1.6, 0.1, 0.35), outward=True, spread_angle=70.0,
              speed=0.9, drag=1.0, gravity_scale=-0.04, lifetime=2.6, start_size=0.8, end_size=2.6,
              color_gradient=[[0.0, 0.9, 0.95, 1.0, 0.0], [0.2, 0.9, 0.95, 1.0, 0.28], [1.0, 0.95, 0.97, 1.0, 0.0]],
              blend="alpha", noise_strength=0.4, rotation_variation=180.0, spin_speed=10.0, spin_variation=15.0)
    particles("Spray", looping=True, rate=40.0, shape="box", shape_size=Vec3(1.5, 0.05, 0.3), outward=True, spread_angle=60.0,
              speed=2.2, gravity_scale=0.6, lifetime=0.7, start_size=0.05, end_size=0.02, start_color=Vec4(0.9, 0.95, 1.0, 0.7),
              end_color=Vec4(0.9, 0.95, 1.0, 0.0), intensity=1.2, blend="alpha")


def rock_smash():
    editor.set_effect_length(3.0)
    debris("Rocks", 0.0, meshes=ROCKS, burst=18, speed=6.0, spread_angle=75.0, start_size=0.24, end_size=0.24, lifetime=5.0,
           bounce=0.3, friction=0.65, dust_size=0.9, min_impact_speed=1.5)
    debris("Gravel", 0.0, meshes=ROCKS, burst=20, speed=5.0, spread_angle=80.0, start_size=0.08, end_size=0.08, lifetime=4.0,
           dust=False)
    particles("Dust Cloud", 0.0, 0.1, burst=20, shape="sphere", shape_size=Vec3(0.4, 0.2, 0.4), outward=True, spread_angle=75.0,
              speed=2.0, drag=3.0, lifetime=1.6, start_size=0.6, end_size=2.2, color_gradient=DUST, blend="alpha",
              rotation_variation=180.0, spin_speed=12.0, spin_variation=20.0)
    shake("Shake", 0.0, 0.9, 0.45, 25.0)


def crate_break():
    editor.set_effect_length(3.0)
    boards, emitter = debris("Boards", 0.0, meshes=["Effects/Models/Crate.glb"], mesh_parts=True, burst=15, outward=True,
                             spread_angle=60.0, speed=3.2, start_size=1.0, end_size=1.0, lifetime=6.0, spin_speed=200.0,
                             spin_variation=150.0, dust_size=0.5)
    emitter.collision = "full"
    particles("Splinters", 0.0, 0.05, burst=30, shape="box", shape_size=Vec3(0.4, 0.4, 0.4), outward=True, spread_angle=180.0,
              speed=5.0, gravity_scale=1.0, drag=0.5, lifetime=0.9, start_size=0.05, end_size=0.03,
              start_color=Vec4(0.55, 0.38, 0.22, 1.0), end_color=Vec4(0.45, 0.3, 0.18, 0.0), blend="alpha",
              facing="stretched", stretch_amount=0.03)[0].transform.position = Vec3(0.0, 0.5, 0.0)
    particles("Dust", 0.0, 0.1, burst=14, shape="box", shape_size=Vec3(0.5, 0.5, 0.5), outward=True, spread_angle=180.0,
              speed=1.4, drag=3.0, lifetime=1.4, start_size=0.5, end_size=1.6, color_gradient=DUST, blend="alpha",
              rotation_variation=180.0)[0].transform.position = Vec3(0.0, 0.5, 0.0)
    shake("Thump", 0.0, 0.4, 0.3, 15.0)


BUILDERS = {
    "Explosion": explosion, "Hit Sparks": hit_sparks, "Muzzle Flash": muzzle_flash, "Impact Dust": impact_dust,
    "Portal": portal, "Healing Aura": healing_aura, "Spell Cast": spell_cast, "Shield Bubble": shield_bubble,
    "Campfire": campfire, "Torch": torch, "Smoke Column": smoke_column, "Waterfall Mist": waterfall_mist,
    "Rock Smash": rock_smash, "Crate Break": crate_break,
}


def main():
    scratch = pathlib.Path(tempfile.gettempdir()) / "BellowsStarterEffects"
    shutil.rmtree(scratch, ignore_errors=True)
    editor.new_project(str(scratch / "Game"), "Starter Effects")
    editor.run_frames(2)
    assets = pathlib.Path(editor.asset_directory())
    shutil.copytree(RESOURCES / "Models", assets / "Effects" / "Models")
    editor.run_frames(2)

    for name, build in BUILDERS.items():
        path = f"Effects/{name}.beffect"
        (assets / path).write_text('{"Effect": 1, "Length": 2.0, "Entities": []}', encoding="utf-8")
        editor.open_prefab(path)
        build()
        editor.save_open_prefab()
        editor.close_prefab(save=False)
        text = json.loads((assets / path).read_text(encoding="utf-8"))
        # The scratch project's asset IDs mean nothing in another project: the paths are what's kept.
        text.pop("AssetIDs", None)
        (RESOURCES / f"{name}.beffect").write_text(json.dumps(text, indent="\t") + "\n", encoding="utf-8")
        print(f"Wrote starter effect '{name}'")

    starters = {"Groups": [{"Name": group, "Effects": names} for group, names in GROUPS.items()]}
    (RESOURCES / "Starters.json").write_text(json.dumps(starters, indent="\t") + "\n", encoding="utf-8")
    print("Wrote Starters.json")


main()
