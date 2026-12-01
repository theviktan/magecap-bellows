"""Builds Projects/FeatureTest2D/Assets/Scenes/FeatureTest2D.bscene with the editor automation API.

FeatureTest2D is the 2D counterpart of FeatureTest: a 2D project whose scene puts the 2D engine to
work (a camera following a character, sprites and their animation, a tilemap with solid, one-way,
terrain and animated tiles, every kind of 2D body and collider, triggers and a kinematic lift), and
whose scripts check how it all behaves: Assets/Scripts/FeatureTest2D.forge (ForgeScript, the bulk of
it) and FeatureTest2D.py (Python, which also reports the result). The scene and its images are
generated rather than hand-edited, so they stay reproducible.

Usage (from the repository root, after building):
    <build>/bin/BellowsEditor --project Projects/FeatureTest2D --run-script Tools/BuildFeatureTest2D.py --exit [--headless]
"""

import json
import pathlib
import struct
import zlib

import bellows
from bellows import Vec3, Vec4, editor

ASSETS = pathlib.Path(editor.asset_directory())


# -- Generated pixel art -----------------------------------------------------------------

def write_png(path: pathlib.Path, width: int, height: int, pixel):
    """Writes an 8-bit RGBA PNG; pixel(x, y) returns an (r, g, b, a) tuple of ints."""
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            rows.extend(pixel(x, y))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    path.parent.mkdir(parents=True, exist_ok=True)
    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


def shade(color, amount):
    return tuple(max(0, min(255, channel + amount)) for channel in color) + (255,)


CLEAR = (0, 0, 0, 0)


def tile_pixel(x, y):
    """The tileset, 4 tiles across and 6 down, 16 pixels each: 0 earth, 1 stone, 2 a wooden plank (one-way),
    3 a flower, 4 to 7 the frames of a rippling water tile, 8 to 23 the Grass terrain (tile 8 plus the sides it
    joins: N 1, E 2, S 4, W 8), with grass along its open top and a darker rim on its other open sides."""
    tile, lx, ly = x // 16 + (y // 16) * 4, x % 16, y % 16
    grain = ((x * 73856093) ^ (y * 19349663)) >> 7 & 3
    earth, stone, wood, water, grass = (124, 84, 52), (124, 128, 136), (170, 118, 66), (64, 128, 200), (86, 172, 70)
    if tile == 0:
        return shade(earth, grain * 6 - 6)
    if tile == 1:
        gap = ly % 8 == 7 or (lx + (ly // 8 % 2) * 4) % 8 == 7
        return shade(stone, -58 if gap else grain * 5)
    if tile == 2:
        return shade(wood, -64) if ly in (0, 7, 15) else shade(wood, grain * 5)
    if tile == 3:
        dx, dy = lx - 8, ly - 6
        if dx * dx + dy * dy <= 2:
            return (252, 216, 68, 255)
        if dx * dx + dy * dy <= 9:
            return (232, 92, 146, 255)
        return (62, 146, 60, 255) if lx == 8 and ly >= 9 else CLEAR
    if 4 <= tile <= 7:
        wave = (lx + ly * 2 + (tile - 4) * 4) % 16 < 3
        return shade(water, 40 if wave else grain * 4)
    joins = tile - 8
    open_n, open_e, open_s, open_w = not joins & 1, not joins & 2, not joins & 4, not joins & 8
    rim = (open_w and lx == 0) or (open_e and lx == 15) or (open_s and ly == 15)
    if open_n and ly < 4:
        return shade(grass, 20 if ly == 0 else grain * 6)
    return shade(earth, (-40 if rim else 0) + grain * 6 - 6)


def hero_pixel(x, y):
    """A square hero, 4 cells of 16: 0 and 1 standing (1 with its eyes shut), 2 and 3 waving an arm."""
    cell, lx, ly = x // 16, x % 16, y % 16
    body = (70, 130, 220)
    if 3 <= lx <= 12 and 4 <= ly <= 15:
        edge = lx in (3, 12) or ly in (4, 15)
        if not edge and ly in (7, 8) and lx in (5, 6, 9, 10):
            return (20, 24, 40, 255) if cell == 1 and ly == 8 else (250, 250, 255, 255) if cell != 1 else shade(body, 0)
        return shade(body, -60 if edge else 0)
    if cell >= 2 and lx == 13 + (cell - 2) and 2 + (cell - 2) * 2 <= ly <= 8:
        return shade(body, -30)
    return CLEAR


def ball_pixel(x, y):
    dx, dy = x - 7.5, y - 7.5
    if dx * dx + dy * dy > 56:
        return CLEAR
    return (250, 230, 230, 255) if dx < -2 and dy < -2 else (220, 60, 60, 255)


def crate_pixel(x, y):
    edge = x in (0, 15) or y in (0, 15)
    cross = x == y or x == 15 - y
    return shade((170, 118, 66), -70 if edge else -30 if cross else 0)


write_png(ASSETS / "Textures" / "Tiles.png", 64, 96, tile_pixel)
write_png(ASSETS / "Textures" / "Hero.png", 64, 16, hero_pixel)
write_png(ASSETS / "Textures" / "Ball.png", 16, 16, ball_pixel)
write_png(ASSETS / "Textures" / "Crate.png", 16, 16, crate_pixel)

hero_frames = {"Clips": [
    {"Name": "Idle", "Texture": "Textures/Hero.png", "CellSize": [16, 16], "Margin": [0, 0], "Spacing": [0, 0], "Fps": 4.0, "Loop": True,
     "Frames": [{"Cell": 0, "Duration": 3.0}, {"Cell": 1, "Duration": 1.0}]},
    {"Name": "Wave", "Texture": "Textures/Hero.png", "CellSize": [16, 16], "Margin": [0, 0], "Spacing": [0, 0], "Fps": 10.0, "Loop": False,
     "Frames": [{"Cell": 2, "Duration": 1.0}, {"Cell": 3, "Duration": 1.0}, {"Cell": 2, "Duration": 1.0}]},
]}
(ASSETS / "Sprites").mkdir(parents=True, exist_ok=True)
(ASSETS / "Sprites" / "Hero.bspriteframes").write_text(json.dumps(hero_frames, indent="\t"), encoding="utf-8")

tiles = bellows.TileSet("Textures/Tiles.png", Vec3(16.0, 16.0, 0.0))
tiles.set_collision(0, "Solid")
tiles.set_collision(1, "Solid")
tiles.set_collision(2, "Platform")
tiles.set_animation(4, [4, 5, 6, 7], fps=6)
tiles.add_terrain("Grass", mode="Sides")
SIDES = ("N", "E", "S", "W")
for joins in range(16):
    tiles.set_tile_terrain(8 + joins, "Grass", [side for bit, side in enumerate(SIDES) if joins & (1 << bit)])
    tiles.set_collision(8 + joins, "Solid")
tiles.save("Tiles/FeatureTest2D.btileset")


# -- Scene -------------------------------------------------------------------------------
#
# Along the X axis, each test has its own stretch of the level, so none disturbs another:
#   0 to 8    the hero, which the camera follows
#   10 to 16  bodies: a bouncing ball, a crate, a capsule and a floating box
#   18 to 24  a kinematic lift with a crate riding it
#   26 to 32  one-way platforms: a One Way body and a row of plank tiles, and a box to jump through them
#   34 to 40  a trigger zone, and a ball dropped through it
#   42 to 48  tiles taken away from under a crate during play
#   50 to 58  a fast bullet and a thin wall, for continuous collision
# The ground is earth tiles along y = 0 (its top at y = 1), with a lower floor at y = -6 under 40 to 50.

editor.new_scene("FeatureTest2D")
for entity in bellows.get_entities():
    entity.destroy()


def create(name, position, parent=None):
    entity = bellows.create_entity(name, parent)
    entity.local_position = Vec3(position)
    return entity


def add_sprite(entity, texture, region=None, pivot=(0.5, 0.5), order=0):
    sprite = entity.add_component(bellows.SpriteRenderer)
    sprite.texture, sprite.pixels_per_unit, sprite.filter, sprite.order_in_layer = texture, 16.0, "Nearest", order
    sprite.pivot = Vec3(pivot[0], pivot[1], 0.0)
    if region:
        sprite.region = region
    return sprite


def add_body(entity, body_type, collider, **settings):
    body = entity.add_component(bellows.RigidBody2D)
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


level = create("Level", (0.0, 0.0, 0.0))
level_tiles = level.add_component(bellows.TileMap)
level_tiles.tileset = "Tiles/FeatureTest2D.btileset"
level_tiles.fill(-2, 0, 58, 0, 0)
level_tiles.fill(40, -6, 50, -6, 1)
level_tiles.fill(26, 6, 32, 6, 2)
level_tiles.fill_terrain(4, 1, 7, 1, "Grass")
level_tiles.set_cell(9, 1, 3)
level_tiles.set_cell(1, 1, 4)
# Walls at both ends, two tiles high, and over the far end so the bullet's wall has something behind it.
level_tiles.fill(-2, 1, -2, 10, 1)
level_tiles.fill(58, 1, 58, 10, 1)

hero = create("Hero", (2.5, 1.0, 0.0))
add_sprite(hero, "Textures/Hero.png", [0.0, 0.0, 16.0, 16.0], pivot=(0.5, 0.0), order=5)
hero.add_component(bellows.SpriteAnimator).frames = "Sprites/Hero.bspriteframes"
hero_shape = add_body(hero, "Dynamic", bellows.BoxCollider2D, fixed_rotation=True, friction=0.0)
hero_shape.half_extents, hero_shape.offset = Vec3(5.0 / 16.0, 6.0 / 16.0, 0.0), Vec3(0.0, 6.0 / 16.0, 0.0)
hero.add_tag("hero")

camera = create("Main Camera", (2.5, 4.0, 0.0))
camera.add_component(bellows.Camera).orthographic_size = 12.0
view = camera.add_component(bellows.Camera2D)
view.pixel_perfect, view.pixels_per_unit, view.follow, view.follow_offset = True, 16.0, hero, Vec3(0.0, 3.0, 0.0)
view.use_limits, view.limit_min, view.limit_max = True, Vec3(-2.0, -7.0, 0.0), Vec3(59.0, 14.0, 0.0)

ball = create("Ball", (11.5, 6.0, 0.0))
add_sprite(ball, "Textures/Ball.png", order=2)
add_body(ball, "Dynamic", bellows.CircleCollider2D, restitution=0.8).radius = 0.45
crate = create("Crate", (13.5, 1.5, 0.0))
add_sprite(crate, "Textures/Crate.png", order=2)
add_body(crate, "Dynamic", bellows.BoxCollider2D, friction=0.8).half_extents = Vec3(0.5, 0.5, 0.0)
capsule = create("Capsule", (15.5, 4.0, 0.0))
capsule_sprite = add_sprite(capsule, "", order=2)
capsule_sprite.color, capsule_sprite.draw_mode, capsule_sprite.size = Vec4(0.5, 0.8, 0.4, 1.0), "Sliced", Vec3(0.6, 1.4, 0.0)
capsule_shape = add_body(capsule, "Dynamic", bellows.CapsuleCollider2D)
capsule_shape.radius, capsule_shape.half_height = 0.3, 0.4
floater = create("Floater", (16.5, 5.0, 0.0))
add_sprite(floater, "Textures/Crate.png", order=2)
add_body(floater, "Dynamic", bellows.BoxCollider2D, gravity_scale=0.0).half_extents = Vec3(0.5, 0.5, 0.0)

lift = create("Lift", (20.0, 1.5, 0.0))
lift_sprite = add_sprite(lift, "", order=1)
lift_sprite.color, lift_sprite.draw_mode, lift_sprite.size = Vec4(0.5, 0.55, 0.65, 1.0), "Sliced", Vec3(3.0, 0.5, 0.0)
add_body(lift, "Kinematic", bellows.BoxCollider2D).half_extents = Vec3(1.5, 0.25, 0.0)
rider = create("Rider", (20.0, 2.25, 0.0))
add_sprite(rider, "Textures/Crate.png", order=2)
add_body(rider, "Dynamic", bellows.BoxCollider2D, friction=1.0).half_extents = Vec3(0.5, 0.5, 0.0)

ledge = create("Ledge", (28.0, 3.0, 0.0))
ledge_sprite = add_sprite(ledge, "", order=1)
ledge_sprite.color, ledge_sprite.draw_mode, ledge_sprite.size = Vec4(0.8, 0.6, 0.3, 1.0), "Sliced", Vec3(4.0, 0.25, 0.0)
add_body(ledge, "Static", bellows.BoxCollider2D, one_way=True).half_extents = Vec3(2.0, 0.125, 0.0)
jumper = create("Jumper", (28.0, 1.5, 0.0))
add_sprite(jumper, "Textures/Crate.png", order=2)
add_body(jumper, "Dynamic", bellows.BoxCollider2D, fixed_rotation=True).half_extents = Vec3(0.5, 0.5, 0.0)

zone = create("Zone", (37.0, 4.0, 0.0))
zone_sprite = add_sprite(zone, "", order=0)
zone_sprite.color, zone_sprite.draw_mode, zone_sprite.size = Vec4(0.3, 0.8, 1.0, 0.3), "Sliced", Vec3(3.0, 3.0, 0.0)
add_body(zone, "Static", bellows.BoxCollider2D, is_trigger=True).half_extents = Vec3(1.5, 1.5, 0.0)
add_script(zone, "Scripts/Zone2D.forge")
dropper = create("Dropper", (37.0, 9.0, 0.0))
add_sprite(dropper, "Textures/Ball.png", order=2)
add_body(dropper, "Dynamic", bellows.CircleCollider2D, gravity_scale=0.0).radius = 0.45

sitter = create("Sitter", (45.0, 1.5, 0.0))
add_sprite(sitter, "Textures/Crate.png", order=2)
add_body(sitter, "Dynamic", bellows.BoxCollider2D).half_extents = Vec3(0.5, 0.5, 0.0)

bullet = create("Bullet", (51.0, 3.0, 0.0))
add_sprite(bullet, "Textures/Ball.png", order=2).color = Vec4(1.0, 1.0, 0.3, 1.0)
add_body(bullet, "Dynamic", bellows.CircleCollider2D, gravity_scale=0.0, continuous=True).radius = 0.1
bullet.scale = Vec3(0.25, 0.25, 1.0)
thin_wall = create("Thin Wall", (55.0, 3.0, 0.0))
thin_sprite = add_sprite(thin_wall, "", order=1)
thin_sprite.color, thin_sprite.draw_mode, thin_sprite.size = Vec4(0.9, 0.9, 0.9, 1.0), "Sliced", Vec3(0.1, 4.0, 0.0)
add_body(thin_wall, "Static", bellows.BoxCollider2D).half_extents = Vec3(0.05, 2.0, 0.0)

# Sprites in front of and behind each other: the sign (order 1) over its backing (order 0), and a flipped hero.
backing = create("Backing", (6.0, 5.0, 0.0))
backing_sprite = add_sprite(backing, "", order=0)
backing_sprite.color, backing_sprite.draw_mode, backing_sprite.size = Vec4(0.1, 0.12, 0.16, 0.9), "Sliced", Vec3(2.0, 1.4, 0.0)
sign = create("Sign", (6.0, 5.0, 0.0))
add_sprite(sign, "Textures/Hero.png", [32.0, 0.0, 16.0, 16.0], order=1).flip_x = True

# The tests: FeatureTest2D.forge runs first, then FeatureTest2D.py checks its result and reports.
runner = create("Test Runner", (0.0, 0.0, 0.0))
add_script(runner, "Scripts/FeatureTest2D.py")
forge_runner = create("ForgeScript Test Runner", (0.0, 0.0, 0.0))
add_script(forge_runner, "Scripts/FeatureTest2D.forge")

assert editor.save_scene("Scenes/FeatureTest2D.bscene")
bellows.log("FeatureTest2D scene built")
