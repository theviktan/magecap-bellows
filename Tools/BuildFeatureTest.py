"""Builds Projects/FeatureTest/Scenes/FeatureTest.bscene with the editor automation API.

The FeatureTest scene uses every component type and is the target of the scripting API test
(Assets/Scripts/FeatureTest.py). It is generated rather than hand-edited so it stays reproducible,
and doubles as an example of driving the editor from Python.

Usage (from the repository root, after building):
    <build>/bin/BellowsEditor --project Projects/FeatureTest --run-script Tools/BuildFeatureTest.py --exit [--headless]
"""

import json
import math
import pathlib
import struct
import wave
import zlib

import bellows
from bellows import Vec2, Vec3, Vec4, editor

ASSETS = pathlib.Path(editor.asset_directory())


# -- Generated source assets -------------------------------------------------------------

def write_png(path: pathlib.Path, width: int, height: int, pixel, alpha=False):
    """Writes an 8-bit RGB PNG, or RGBA with alpha; pixel(x, y) returns an (r, g, b) or (r, g, b, a) tuple of ints."""
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            rows.extend(pixel(x, y))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    path.parent.mkdir(parents=True, exist_ok=True)
    header = struct.pack(">IIBBBBB", width, height, 8, 6 if alpha else 2, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


def ground_tiles(x, y):
    """Large stone tiles with dark grout and a little per-tile variation."""
    size = 128
    tx, ty = x // size, y // size
    gx, gy = x % size, y % size
    grout = gx < 3 or gy < 3
    noise = ((tx * 73856093) ^ (ty * 19349663)) & 0xFF
    fine = ((x * 2654435761 + y * 40503) >> 13) & 0x0F
    base = 128 + (noise % 24) - 12 + fine - 8
    if grout:
        base = 70 + fine
    return (max(0, min(255, base)), max(0, min(255, base - 2)), max(0, min(255, base - 6)))


def target_mark(x, y):
    """A painted landing mark: a ring around a cross, soft at its edges, clear elsewhere (for the decal)."""
    size = 256
    cx, cy = x - size / 2 + 0.5, y - size / 2 + 0.5
    radius = math.hypot(cx, cy)
    ring = 1.0 - min(abs(radius - 100.0) / 14.0, 1.0)
    cross = 1.0 - min(min(abs(cx), abs(cy)) / 10.0, 1.0) if radius < 70.0 else 0.0
    coverage = max(ring, cross)
    return (250, 200, 40, int(round(255 * min(coverage * 1.6, 1.0))))


def tile_pixels(x, y):
    """A 2 x 2 pixel-art tileset of 16-pixel tiles: 0 stone bricks, 1 grass on dirt, 2 dirt, 3 a flower (clear around it)."""
    tile, lx, ly = (x // 16) + 2 * (y // 16), x % 16, y % 16
    speckle = ((x * 7919 + y * 104729) >> 3) % 5
    if tile == 0:
        mortar = ly % 8 == 7 or (lx + (ly // 8) * 8) % 16 == 15
        return (68, 68, 76, 255) if mortar else (118 + speckle * 3, 118 + speckle * 3, 128 + speckle * 2, 255)
    if tile == 1:
        if ly < 3 + (lx * 5 % 3 == 0):
            return (78, 168 + speckle * 4, 66, 255)
        return (122 + speckle * 4, 84 + speckle * 2, 50, 255)
    if tile == 2:
        return (114 + speckle * 5, 78 + speckle * 3, 46, 255)
    dx, dy = lx - 7.5, ly - 5.5
    if dx * dx + dy * dy < 2.5:
        return (250, 214, 60, 255)
    if dx * dx + dy * dy < 9.5:
        return (236, 96, 150, 255)
    if 7 <= lx <= 8 and ly >= 9:
        return (60, 150, 60, 255)
    return (0, 0, 0, 0)


def coin_pixels(x, y):
    """A spinning coin in four 16-pixel cells: face on, turning, edge on, turning back (clear around it)."""
    frame, lx, ly = x // 16, x % 16, y % 16
    half_width = (6.5, 4.5, 1.5, 4.5)[frame]
    dx, dy = (lx - 7.5) / half_width, (ly - 7.5) / 6.5
    inside = dx * dx + dy * dy
    if inside > 1.0:
        return (0, 0, 0, 0)
    if frame == 2:
        return (200, 150, 40, 255)
    if inside > 0.62:
        return (176, 120, 20, 255)
    if dx < -0.2 and dy < 0.1:
        return (255, 240, 160, 255)
    return (250, 204, 64, 255)


def write_chime(path: pathlib.Path):
    """A short, soft two-tone chime (generated, so it can ship under any license)."""
    rate, duration = 44100, 0.9
    samples = bytearray()
    for i in range(int(rate * duration)):
        t = i / rate
        envelope = math.exp(-5.0 * t) * min(1.0, t * 200.0)
        value = 0.45 * math.sin(2 * math.pi * 880.0 * t) + 0.25 * math.sin(2 * math.pi * 1320.0 * t) + 0.1 * math.sin(2 * math.pi * 1760.0 * t)
        samples += struct.pack("<h", int(max(-1.0, min(1.0, value * envelope)) * 32000))
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as output:
        output.setnchannels(1)
        output.setsampwidth(2)
        output.setframerate(rate)
        output.writeframes(bytes(samples))


write_png(ASSETS / "Textures" / "GroundTiles.png", 512, 512, ground_tiles)
write_png(ASSETS / "Textures" / "TargetMark.png", 256, 256, target_mark, alpha=True)
write_png(ASSETS / "Textures" / "Tiles.png", 32, 32, tile_pixels, alpha=True)
write_png(ASSETS / "Textures" / "Coin.png", 64, 16, coin_pixels, alpha=True)
write_chime(ASSETS / "Audio" / "Chime.wav")
editor.reload_asset("Textures/GroundTiles.png")


# -- Materials ---------------------------------------------------------------------------

def material(name, color, metallic=0.0, roughness=0.5, **properties):
    result = bellows.Material(name, color, metallic, roughness)
    for key, value in properties.items():
        setattr(result, key, value)
    result.save(f"Materials/{name}.bmat")
    editor.reload_asset(f"Materials/{name}.bmat")
    return result.path


GROUND = material("Ground", Vec4(0.9, 0.9, 0.9, 1.0), 0.0, 0.85, albedo_map="Textures/GroundTiles.png", uv_tiling=Vec2(10.0, 10.0))
STONE = material("Stone", Vec4(0.12, 0.125, 0.135, 1.0), 0.0, 0.75)
CRATE = material("Crate", Vec4(0.55, 0.33, 0.16, 1.0), 0.0, 0.6)
RED = material("RedPlastic", Vec4(0.75, 0.06, 0.04, 1.0), 0.0, 0.3)
TRIGGER = material("TriggerVolume", Vec4(0.2, 0.6, 1.0, 0.35), 0.0, 0.3, alpha_mode="Blend", emissive=Vec3(0.2, 0.6, 1.0), emissive_intensity=0.5)
IRON = material("Iron", Vec4(0.3, 0.3, 0.32, 1.0), 1.0, 0.4)
SHOWCASE = [
    material("Gold", Vec4(1.0, 0.77, 0.34, 1.0), 1.0, 0.18),
    material("Copper", Vec4(0.95, 0.64, 0.54, 1.0), 1.0, 0.35),
    material("Chrome", Vec4(0.55, 0.56, 0.56, 1.0), 1.0, 0.05),
    material("Ceramic", Vec4(0.85, 0.86, 0.88, 1.0), 0.0, 0.12),
    material("Rubber", Vec4(0.05, 0.05, 0.06, 1.0), 0.0, 0.95),
]
GLOWS = [
    material("GlowOrange", Vec4(1.0, 0.45, 0.1, 1.0), 0.0, 0.5, emissive=Vec3(1.0, 0.45, 0.1), emissive_intensity=8.0),
    material("GlowCyan", Vec4(0.1, 0.7, 1.0, 1.0), 0.0, 0.5, emissive=Vec3(0.1, 0.7, 1.0), emissive_intensity=8.0),
    material("GlowMagenta", Vec4(1.0, 0.15, 0.7, 1.0), 0.0, 0.5, emissive=Vec3(1.0, 0.15, 0.7), emissive_intensity=8.0),
]


# -- Scene -------------------------------------------------------------------------------

editor.new_scene("FeatureTest")
for entity in bellows.get_entities():
    entity.destroy()


def create(name, mesh=None, material_path=None, position=(0.0, 0.0, 0.0), rotation=(0.0, 0.0, 0.0), scale=(1.0, 1.0, 1.0), parent=None):
    entity = bellows.create_entity(name, parent)
    entity.local_position = Vec3(position)
    entity.rotation = Vec3(rotation)
    entity.scale = Vec3(scale)
    if mesh:
        renderer = entity.add_component(bellows.MeshRenderer)
        renderer.mesh = mesh
        if material_path:
            renderer.material = material_path
    return entity


def add_body(entity, body_type, collider, **settings):
    body = entity.add_component(bellows.RigidBody)
    body.type = body_type
    for key, value in settings.items():
        setattr(body, key, value)
    return entity.add_component(collider)


def add_script(entity, path, **fields):
    script = entity.add_component(bellows.ScriptComponent)
    script.path = path
    for key, value in fields.items():
        script.set_field(key, value)
    return script


# Camera, sun and sky
camera = create("Main Camera", position=(0.0, 4.5, 13.0))
camera.add_component(bellows.Camera).fov = 55.0
camera.add_component(bellows.AudioListener)
camera.look_at(Vec3(0.0, 1.2, 0.0))
add_script(camera, "Scripts/FlyCamera.py")

sun = create("Sun", position=(0.0, 10.0, 0.0), rotation=(-38.0, 55.0, 0.0))
light = sun.add_component(bellows.DirectionalLight)
light.color, light.intensity = Vec3(1.0, 0.93, 0.84), 3.2

sky = create("Sky")
sky_light = sky.add_component(bellows.SkyLight)
sky_light.environment = "Environments/quarry_01_1k.hdr"
sky_light.intensity = 1.0

# Ground (static box collider under a textured plane)
ground = create("Ground", "Builtin/Plane", GROUND, scale=(40.0, 1.0, 40.0))
collider = add_body(ground, "Static", bellows.BoxCollider, friction=0.8)
collider.half_extents, collider.offset = Vec3(0.5, 0.05, 0.5), Vec3(0.0, -0.05, 0.0)

# PBR showcase: five spheres on stone pedestals
for index, path in enumerate(SHOWCASE):
    x = -5.0 + index * 2.5
    pedestal = create(f"Pedestal {index + 1}", "Builtin/Cylinder", STONE, position=(x, 0.3, -3.0), scale=(1.0, 0.6, 1.0))
    add_body(pedestal, "Static", bellows.MeshCollider)
    create(f"Sphere {index + 1}", "Builtin/Sphere", path, position=(x, 1.2, -3.0), scale=(1.2, 1.2, 1.2))

# Joints: a sign hanging from a gallows on a hinge that swings at most 60 degrees either way, and a chain
# of three links on ball joints that starts out straight to the side and swings down when play starts.
create("Gallows Post", "Builtin/Cube", STONE, position=(7.5, 1.6, -6.0), scale=(0.15, 3.2, 0.15))
gallows_beam = create("Gallows Beam", "Builtin/Cube", STONE, position=(8.0, 3.15, -6.0), scale=(1.2, 0.12, 0.12))
add_body(gallows_beam, "Static", bellows.BoxCollider)
sign = create("Hanging Sign", "Builtin/Cube", CRATE, position=(7.95, 2.85, -6.0), scale=(0.7, 0.45, 0.05))
add_body(sign, "Dynamic", bellows.BoxCollider, mass=3.0)
sign_hinge = sign.add_component(bellows.Joint)
sign_hinge.connected_entity = gallows_beam
sign_hinge.anchor, sign_hinge.axis = Vec3(0.0, 0.5, 0.0), Vec3(1.0, 0.0, 0.0)
sign_hinge.use_limits, sign_hinge.min_angle, sign_hinge.max_angle = True, -60.0, 60.0
previous_link = gallows_beam
for index in range(3):
    link = create(f"Chain Link {index + 1}", "Builtin/Cube", IRON, position=(8.75 + 0.25 * index, 3.0, -6.0), scale=(0.22, 0.06, 0.06))
    add_body(link, "Dynamic", bellows.BoxCollider, mass=0.5)
    link_joint = link.add_component(bellows.Joint)
    link_joint.type, link_joint.connected_entity = "Ball", previous_link
    link_joint.anchor = Vec3(-0.55, 0.0, 0.0)
    previous_link = link

# Beams: a crackling arc of lightning between the tops of the last two spheres
arc_end = create("Arc End", position=(5.0, 1.95, -3.0))
arc = create("Lightning Arc", position=(2.5, 1.95, -3.0))
lightning = arc.add_component(bellows.Beam)
lightning.end_mode, lightning.target = "entity", arc_end
lightning.start_width, lightning.end_width, lightning.intensity = 0.08, 0.08, 4.0
lightning.start_color, lightning.end_color = Vec4(0.7, 0.85, 1.0, 1.0), Vec4(0.75, 0.6, 1.0, 1.0)
lightning.noise_amplitude, lightning.noise_frequency, lightning.noise_speed, lightning.segments = 0.25, 1.5, 14.0, 48

# Effect shapes: a shield with a glowing rim around the first sphere, and a light pillar over the second
shield = create("Shield", position=(-5.0, 1.2, -3.0))
bubble = shield.add_component(bellows.EffectShape)
bubble.shape, bubble.radius, bubble.segments = "sphere", 0.85, 48
bubble.color, bubble.intensity, bubble.rim, bubble.edge_fade = Vec4(0.35, 0.75, 1.0, 1.0), 2.5, 3.0, 0.0
bubble.duration, bubble.size_curve = 2.0, [[0.0, 0.98], [0.5, 1.03], [1.0, 0.98]]
pillar = create("Light Pillar", position=(-2.5, 0.6, -3.0))
beam_of_light = pillar.add_component(bellows.EffectShape)
beam_of_light.shape, beam_of_light.radius, beam_of_light.top_radius, beam_of_light.height = "cylinder", 0.55, 0.75, 2.5
beam_of_light.color, beam_of_light.intensity, beam_of_light.edge_fade, beam_of_light.rim = Vec4(1.0, 0.85, 0.5, 1.0), 2.0, 0.5, 1.0
beam_of_light.duration, beam_of_light.color_gradient = 1.5, [[0.0, 1.0, 1.0, 1.0, 0.6], [0.5, 1.0, 1.0, 1.0, 1.0], [1.0, 1.0, 1.0, 1.0, 0.6]]

# glTF models
plinth = create("Bottle Plinth", "Builtin/Cube", STONE, position=(-3.5, 0.4, 2.0), scale=(1.2, 0.8, 1.2))
add_body(plinth, "Static", bellows.BoxCollider)
bottle = create("Water Bottle", "Models/WaterBottle.glb", position=(-3.5, 1.9, 2.0), scale=(8.0, 8.0, 8.0))
add_script(bottle, "Scripts/Spinner.py", speed=60.0)

# Skeletal animation: a column that waves (Tools/GenerateTestModels.py)
dancer = create("Dancer", "Models/SkinnedColumn.glb", position=(5.5, 0.0, -0.5))
dancer_animator = dancer.add_component(bellows.Animator)
dancer_animator.start_clip = "Wave"
dancer_animator.speed = 0.5

lantern = create("Lantern", "Models/Lantern.glb", position=(3.0, 0.0, 1.0), rotation=(0.0, -30.0, 0.0), scale=(0.15, 0.15, 0.15))
spot_entity = create("Spot Light", position=(3.0, 6.0, 4.0), rotation=(-60.0, 0.0, 0.0))
spot = spot_entity.add_component(bellows.SpotLight)
spot.color, spot.intensity, spot.range = Vec3(1.0, 0.85, 0.6), 60.0, 14.0
spot.inner_angle, spot.outer_angle = 18.0, 30.0

# A warm light panel over the lantern's corner, facing down. Its shadows are left off: the GPU tests
# check area light shadows, and on the software renderer CI uses they'd slow every run of this scene.
panel = create("Light Panel", position=(4.5, 3.2, 0.5), rotation=(-90.0, 0.0, 0.0))
panel_light = panel.add_component(bellows.AreaLight)
panel_light.color, panel_light.intensity, panel_light.range = Vec3(1.0, 0.8, 0.55), 25.0, 9.0
panel_light.width, panel_light.height = 1.6, 0.6
panel_light.cast_shadows = False

# Orbiting colored lights with glowing orbs, circling an empty entity (a script field that holds an entity)
orbit_center = create("Orbit Center", position=(0.0, 0.0, 0.5))
for index, path in enumerate(GLOWS):
    orb = create(f"Orbiting Light {index + 1}", "Builtin/Sphere", path, scale=(0.18, 0.18, 0.18))
    orb.get_component(bellows.MeshRenderer).cast_shadows = False
    point = orb.add_component(bellows.PointLight)
    point.color = Vec3(*[(0.95, 0.45, 0.1), (0.1, 0.7, 1.0), (1.0, 0.15, 0.7)][index])
    point.intensity, point.range = 12.0, 6.0
    add_script(orb, "Scripts/Orbit.py", radius=4.0, speed=0.5, phase=index * 2.0944, height=1.4, around=orbit_center)
    # A glowing trail in the light's color, tapering away behind it
    streak = orb.add_component(bellows.Trail)
    red, green, blue = [(0.95, 0.45, 0.1), (0.1, 0.7, 1.0), (1.0, 0.15, 0.7)][index]
    streak.lifetime, streak.min_distance, streak.start_width, streak.intensity = 0.9, 0.05, 0.16, 2.5
    streak.width_curve = [[0.0, 1.0], [1.0, 0.0]]
    streak.color_gradient = [[0.0, 1.0, 1.0, 1.0, 1.0], [0.2, red, green, blue, 0.9], [1.0, red, green, blue, 0.0]]

# Physics playground: a crate pyramid, a cannon, a ramp, a capsule and a trigger zone
crate_size = 0.8
for row in range(3):
    for column in range(3 - row):
        x = 7.0 + (column - (2 - row) / 2.0) * (crate_size + 0.02)
        crate = create(f"Crate {row}-{column}", "Builtin/Cube", CRATE, position=(x, crate_size * (row + 0.5), -3.0),
                       scale=(crate_size, crate_size, crate_size))
        add_body(crate, "Dynamic", bellows.BoxCollider, mass=2.0, friction=0.7)

cannon = create("Cannon", position=(-1.0, 1.0, -7.5), rotation=(8.0, -38.0, 0.0))
add_script(cannon, "Scripts/Cannon.py", interval=1.6, launch_speed=13.0)
create("Barrel", "Builtin/Cylinder", IRON, rotation=(90.0, 0.0, 0.0), scale=(0.5, 1.6, 0.5), parent=cannon)
create("Cannon Base", "Builtin/Cube", IRON, position=(-1.0, 0.35, -7.5), scale=(1.0, 0.7, 1.4))

ramp = create("Ramp", "Builtin/Cube", STONE, position=(-7.5, 0.5, -1.5), rotation=(0.0, 0.0, -18.0), scale=(4.0, 0.3, 2.0))
add_body(ramp, "Static", bellows.MeshCollider)

buddy = create("Capsule Buddy", "Builtin/Capsule", RED, position=(-4.0, 1.0, -0.5))
capsule = add_body(buddy, "Dynamic", bellows.CapsuleCollider, mass=5.0, lock_rotation_x=True, lock_rotation_z=True)
capsule.radius, capsule.half_height = 0.5, 0.5

# Navigation: a guard that walks the navmesh, carrying its kinematic capsule (the feature tests send it on its way)
guard = create("Guard", "Builtin/Capsule", RED, position=(-3.0, 0.9, 7.0), scale=(0.6, 0.9, 0.6))
guard_capsule = add_body(guard, "Kinematic", bellows.CapsuleCollider)
guard_capsule.radius, guard_capsule.half_height = 0.5, 0.5
guard_agent = guard.add_component(bellows.NavAgent)
guard_agent.radius, guard_agent.base_offset = 0.3, 0.9

zone = create("Trigger Zone", "Builtin/Cube", TRIGGER, position=(6.0, 1.0, 4.0), scale=(3.0, 2.0, 3.0))
zone.get_component(bellows.MeshRenderer).cast_shadows = False
add_body(zone, "Static", bellows.BoxCollider, is_trigger=True)
add_script(zone, "Scripts/TriggerZone.py")

speaker = create("Speaker", "Builtin/Cone", IRON, position=(0.0, 0.35, 4.5), scale=(0.5, 0.7, 0.5))
source = speaker.add_component(bellows.AudioSource)
source.clip, source.spatial, source.volume = "Audio/Chime.wav", True, 0.8

# Particles: a campfire's sparks rising beside the speaker
campfire = create("Campfire", position=(1.5, 0.1, 4.5))
sparks = campfire.add_component(bellows.ParticleEmitter)
sparks.rate, sparks.lifetime, sparks.speed, sparks.spread_angle = 30.0, 1.2, 1.5, 20.0
sparks.shape, sparks.shape_size = "sphere", Vec3(0.2, 0.2, 0.2)
sparks.start_size, sparks.end_size, sparks.intensity = 0.15, 0.02, 3.0

# Effects: a magic ring on the landing mark, its sparks swirling up from a flat glow, white
# flashing to blue as they grow and fade
portal = create("Magic Ring", position=(-1.5, 0.05, 4.0))
shockwave = create("Magic Ring Shockwave", parent=portal, position=(0.0, 0.03, 0.0))
wave = shockwave.add_component(bellows.EffectShape)
wave.radius, wave.inner_radius, wave.duration, wave.edge_fade = 1.6, 1.35, 1.6, 0.5
wave.color, wave.intensity = Vec4(0.55, 0.8, 1.0, 1.0), 2.5
wave.size_curve = [[0.0, 0.1], [0.4, 0.8], [1.0, 1.0]]
wave.color_gradient = [[0.0, 1.0, 1.0, 1.0, 1.0], [1.0, 1.0, 1.0, 1.0, 0.0]]
wave.distortion, wave.distortion_scale, wave.distortion_speed = 0.4, 2.0, 1.0
glow = portal.add_component(bellows.ParticleEmitter)
glow.shape, glow.shape_size, glow.facing = "ring", Vec3(0.6, 0.6, 0.6), "flat"
glow.rate, glow.lifetime, glow.speed, glow.spin_speed, glow.rotation_variation = 12.0, 1.0, 0.0, 90.0, 180.0
glow.start_size, glow.intensity, glow.blend = 0.5, 2.0, "additive"
glow.size_curve = [[0.0, 0.0], [0.3, 1.0], [1.0, 0.6]]
glow.color_gradient = [[0.0, 0.6, 0.85, 1.0, 0.0], [0.3, 0.4, 0.6, 1.0, 0.8], [1.0, 0.3, 0.3, 1.0, 0.0]]
motes = create("Magic Ring Motes", parent=portal)
wisps = motes.add_component(bellows.ParticleEmitter)
wisps.shape, wisps.shape_size, wisps.facing, wisps.stretch_amount = "ring", Vec3(0.6, 0.6, 0.6), "stretched", 0.08
wisps.rate, wisps.lifetime, wisps.speed, wisps.spread_angle = 40.0, 1.4, 1.2, 10.0
wisps.noise_strength, wisps.noise_frequency, wisps.drag = 3.0, 1.5, 0.5
wisps.start_size, wisps.intensity = 0.06, 3.0
wisps.size_curve = [[0.0, 0.0], [0.15, 1.0], [1.0, 0.2]]
wisps.color_gradient = [[0.0, 1.0, 1.0, 1.0, 1.0], [0.4, 0.45, 0.7, 1.0, 1.0], [1.0, 0.35, 0.2, 1.0, 0.0]]

# Decals: a painted landing mark on the ground in front of the speaker
landing = create("Landing Mark", position=(-1.5, 0.0, 4.0))
mark = landing.add_component(bellows.Decal)
mark.texture, mark.size, mark.color = "Textures/TargetMark.png", Vec3(1.6, 0.4, 1.6), Vec4(1.0, 1.0, 1.0, 0.9)

# Sprites: the landing mark again as an upright sign, in its own colors, over a dark backing sprite
sign = create("Sign", position=(-6.0, 1.6, -6.0))
sign_sprite = sign.add_component(bellows.SpriteRenderer)
sign_sprite.texture, sign_sprite.pixels_per_unit, sign_sprite.order_in_layer = "Textures/TargetMark.png", 160.0, 1
backing = create("Sign Backing", parent=sign)
backing_sprite = backing.add_component(bellows.SpriteRenderer)
backing_sprite.color, backing_sprite.draw_mode, backing_sprite.size = Vec4(0.1, 0.12, 0.16, 0.85), "Sliced", Vec3(1.8, 1.8, 0.0)

# Tilemaps: a little stone wall with grass on top and a flower, from a generated 2 x 2 tileset
tiles = bellows.TileSet("Textures/Tiles.png", Vec3(16.0, 16.0, 0.0))
for solid in (0, 1, 2):
    tiles.set_collision(solid, "Solid")
tiles.save("Tiles/FeatureTest.btileset")
wall = create("Tile Map", position=(-8.6, 0.0, -6.0))
wall_tiles = wall.add_component(bellows.TileMap)
wall_tiles.tileset, wall_tiles.cell_size = "Tiles/FeatureTest.btileset", Vec3(0.5, 0.5, 0.0)
wall_tiles.fill(0, 0, 3, 1, 0)
wall_tiles.fill(0, 2, 3, 2, 1)
wall_tiles.set_cell(1, 3, 3)

# Sprite animation: a coin by the wall that spins (Spin loops; Flash plays once)
coin_frames = {"Clips": [
    {"Name": "Spin", "Texture": "Textures/Coin.png", "CellSize": [16, 16], "Margin": [0, 0], "Spacing": [0, 0], "Fps": 8.0, "Loop": True,
     "Frames": [{"Cell": cell, "Duration": 1.0} for cell in (0, 1, 2, 3)]},
    {"Name": "Flash", "Texture": "Textures/Coin.png", "CellSize": [16, 16], "Margin": [0, 0], "Spacing": [0, 0], "Fps": 10.0, "Loop": False,
     "Frames": [{"Cell": 0, "Duration": 1.0}, {"Cell": 2, "Duration": 2.0}, {"Cell": 0, "Duration": 1.0}]},
]}
(ASSETS / "Sprites").mkdir(parents=True, exist_ok=True)
(ASSETS / "Sprites" / "Coin.bspriteframes").write_text(json.dumps(coin_frames, indent="\t"), encoding="utf-8")
coin = create("Coin", position=(-6.1, 1.25, -6.0))
coin_sprite = coin.add_component(bellows.SpriteRenderer)
coin_sprite.texture, coin_sprite.region, coin_sprite.pixels_per_unit, coin_sprite.filter = "Textures/Coin.png", [0.0, 0.0, 16.0, 16.0], 32.0, "Nearest"
coin.add_component(bellows.SpriteAnimator).frames = "Sprites/Coin.bspriteframes"

# Text: a title over the PBR showcase and a camera-facing label over the speaker
title = create("Title", position=(0.0, 3.2, -3.0))
title_text = title.add_component(bellows.Text)
title_text.text, title_text.size = "MageCap Bellows", 0.7
title_text.color, title_text.outline_width = Vec4(1.0, 0.86, 0.55, 1.0), 0.04
speaker_label = create("Speaker Label", position=(0.0, 1.2, 4.5))
label_text = speaker_label.add_component(bellows.Text)
label_text.text, label_text.size, label_text.face_camera = "Speaker", 0.3, True

# Screen UI: a panel in the top-left corner with a title, over the game
hud = create("HUD")
hud.add_component(bellows.UICanvas)
hud_panel = create("HUD Panel", parent=hud)
panel_rect = hud_panel.add_component(bellows.UIRect)
panel_rect.anchor_min = panel_rect.anchor_max = Vec3(0.0, 0.0, 0.0)
panel_rect.offset_min, panel_rect.offset_max = Vec3(24.0, 24.0, 0.0), Vec3(504.0, 100.0, 0.0)
panel_image = hud_panel.add_component(bellows.UIImage)
panel_image.color, panel_image.corner_radius = Vec4(0.09, 0.09, 0.16, 0.85), 14.0
panel_image.border_width, panel_image.border_color = 2.0, Vec4(0.96, 0.53, 0.23, 1.0)
hud_title = create("HUD Title", parent=hud_panel)
title_rect = hud_title.add_component(bellows.UIRect)
title_rect.anchor_min, title_rect.anchor_max = Vec3(0.0, 0.0, 0.0), Vec3(1.0, 1.0, 0.0)
title_rect.offset_min, title_rect.offset_max = Vec3(22.0, 0.0, 0.0), Vec3(-22.0, 0.0, 0.0)
hud_text = hud_title.add_component(bellows.Text)
hud_text.text, hud_text.size, hud_text.alignment = "FeatureTest: every component", 30.0, "left"
hud_text.color = Vec4(0.94, 0.95, 0.98, 1.0)

# The scripting API tests: FeatureTest.forge runs first, then FeatureTest.py checks its result.
runner = create("Test Runner")
add_script(runner, "Scripts/FeatureTest.py")
forge_runner = create("ForgeScript Test Runner")
add_script(forge_runner, "Scripts/FeatureTest.forge", label="authored")

# Ball prefab (fired by the cannon and used by the test), saved from a template entity
ball = create("Ball", "Builtin/Sphere", RED, scale=(0.6, 0.6, 0.6))
add_body(ball, "Dynamic", bellows.SphereCollider, mass=1.0, restitution=0.35, friction=0.5, continuous=True).radius = 0.5
ball_audio = ball.add_component(bellows.AudioSource)
ball_audio.clip, ball_audio.spatial, ball_audio.volume = "Audio/Chime.wav", True, 0.35
add_script(ball, "Scripts/BounceSound.py")
editor.save_prefab(ball, "Prefabs/Ball.bprefab")
ball.destroy()

# Scene settings live with the scene; the project starts here.
editor.commit("Build FeatureTest")
assert editor.save_scene("Scenes/FeatureTest.bscene")
# Navigation: baked from the static colliders (ground, pedestals, plinth), saved beside the scene.
baked = editor.bake_navigation()
print(f"Baked navigation: {baked['tiles']} tiles, {baked['polygons']} polygons")

editor.set_camera((0.0, 6.0, 15.0), (0.0, 1.0, 0.0))
editor.run_frames(3)
print(f"FeatureTest scene built with {len(bellows.get_entities())} entities")
