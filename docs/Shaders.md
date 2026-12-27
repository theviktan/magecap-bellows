# Custom shaders

A custom shader is a small program, written in GLSL, that changes how a material moves and looks:
grass that sways in the wind, an object that burns away, cartoon shading, moving water. You write it
in a `.bshader` file, choose it in a material's **Shader** field, and every mesh drawn with that
material uses it.

Bellows' shaders are written the way Godot's are: settings are `uniform`s with hints, and two
functions, `vertex()` and `surface()`, change named values such as `VERTEX` and `ALBEDO`. Bellows
does the rest: lights, shadows, fog, reflections and every render pass.

## Your first shader, step by step

1. In the **Content** panel, open the folder you want the shader in (a `Shaders` folder is a good
   home). Right-click an empty spot (or use the **+** button), choose **Create > Shader**, then
   **Wind Sway**. A file `Wind Sway.bshader` appears, and it opens in the **Script** workspace.
2. Make a material for it: **Create > Material**. Click the new material to show it in the
   **Inspector**.
3. In the Inspector, find the **Shader** field at the bottom of the material's settings. Drag
   `Wind Sway.bshader` from the Content panel onto it (or click the field and pick it).
4. The shader's settings (**Strength**, **Speed**, **Height**, **Direction**) appear under the
   field. Change them and watch the viewport.
5. Put the material on a mesh: select an entity with a **Mesh Renderer**, and drag the material onto
   its **Material** field. Try it on a tall, thin mesh such as a cylinder.
6. Back in the Script workspace, change the code (try doubling the `0.7` in `wave`), and save with
   **Ctrl+S**. Within a second Bellows compiles it again and every material using it updates, while
   editing and during Play.

If the code has a mistake, the Console shows it with its line number (`Wind Sway.bshader:21: ...`),
and the Inspector lists it under the Shader field. Until it's fixed the material draws as if it had no
shader, so nothing disappears while you type. A material takes a surface shader (`shader_type surface;`): a shader
of another kind in its Shader field is listed the same way, and the material draws without it.

**Create > Shader > Blank Surface Shader** starts from an empty shader with notes on what each part can
do (**Blank Sprite Shader** does the same for sprites). The starters, listed by what they're for, are
copies: change them as much as you like.

| Starter | What it does |
|---------|--------------|
| **Wind Sway** | Bends a mesh in the wind, more at the top than at the base. |
| **Dissolve** | Burns the surface away in a cloudy pattern with a glowing edge; its shadow burns away too. |
| **Toon** | Cartoon shading: the sun's light in flat bands, with a bright rim. |
| **Scrolling Water** | Two ripple normal maps sliding across each other, and gentle waves. |

## What a `.bshader` holds

```glsl
shader_type surface;           // Always first: a shader for mesh surfaces
render_mode unlit;             // Optional: no lights; the color is ALBEDO plus EMISSION

// Settings: each one shows in the Inspector of every material that uses the shader.
uniform float strength : range(0.0, 2.0) = 1.0;
uniform vec3 glow_color : color = vec3(1.0, 0.5, 0.0);
uniform sampler2D mask : source_color, white;

// Helpers: functions and constants of your own, usable from vertex() and surface().
float pulse(float speed) {
	return 0.5 + 0.5 * sin(TIME * speed);
}

// Optional: runs for each corner (vertex) of the mesh.
void vertex() {
	VERTEX += NORMAL * 0.02 * pulse(3.0);
}

// Runs for each pixel of the surface.
void surface() {
	EMISSION += glow_color * strength * texture(mask, UV).r * pulse(3.0);
}
```

Comments (`//` and `/* */`) can go anywhere. Everything else is ordinary GLSL 4.5: `vec3`,
`mix()`, `smoothstep()`, `texture()`, `if`, `for` and so on.

### Settings (`uniform`)

`uniform <type> <name> : <hints> = <default>;`, where the hints and the default are optional.

| Type | Shown in the Inspector as | Default written as |
|------|---------------------------|--------------------|
| `float` | A number (a slider with `range`) | `= 0.5` |
| `int` | A whole number (held to its `range`) | `= 3` |
| `bool` | A checkbox | `= true` |
| `vec2`, `vec3`, `vec4` | 2 to 4 numbers (a color picker with `color`) | `= vec3(1.0, 0.5, 0.0)`, or `= vec3(0.5)` for all of them |
| `sampler2D` | A texture field | (none: use a hint) |

| Hint | For | What it does |
|------|-----|--------------|
| `color` (or Godot's `source_color`) | `vec3`, `vec4` | A color picker; the default is white. |
| `color` (or `source_color`) | `sampler2D` | The texture's pixels are colors (sRGB), like an albedo map. Without it they're read as data, like a mask. |
| `range(low, high)` (or `hint_range`) | `float`, `int` | A slider from low to high; the default is low. |
| `white`, `black` (or `hint_default_white`, `hint_default_black`) | `sampler2D` | What the shader reads while the material has no texture there (white if not given). |
| `normal` (or `hint_normal`) | `sampler2D` | A normal map: loaded as one, and reads flat while empty. |

Several hints are split by commas: `uniform sampler2D albedo_tex : source_color, black;`.

The Inspector shows a setting's name as words (`edge_color` as **Edge Color**); scripts and the shader use
the name as written, which its tooltip shows.

A material keeps the values you set, saved in its `.bmat` file. A setting you never changed reads the
shader's default, so changing a default in the shader changes it for those materials too.
Right-click a setting in the Inspector and choose **Use the shader's default** to go back to it.

### `vertex()`: moving the mesh

Runs for each corner of the mesh before it's drawn, in the model's own space (before the entity's
position, rotation and scale).

Bellows doesn't draw what's off screen, and it judges that by the mesh's own size. When `vertex()` moves
points further out (a treetop swaying, a wave rising), set the material's **Cull Margin** (it appears under
the Shader field) to how far, in meters, they can go: the mesh gets that much more room, so it isn't cut off
at the screen's edge or lost from shadows. It's 1 m to start; more costs a little drawing time. A mesh whose
shader has `vertex()` is also left out of occlusion culling, so it never hides anything, nor is hidden.
With TAA on, `vertex()` runs a second time with last frame's `TIME`, so movement over time gets its own
motion vectors and doesn't smear.

| Name | Type | |
|------|------|-|
| `VERTEX` | `vec3` | The corner's position. Change it to move the corner. |
| `NORMAL` | `vec3` | The direction the surface faces there. |
| `UV` | `vec2` | The first texture coordinates. |
| `COLOR` | `vec4` | The mesh's vertex color (white if it has none). |
| `TIME` | `float` | Seconds since the editor or game started (read only). |

### `surface()`: coloring each pixel

Runs for each pixel of the surface. The values start as the material makes them (its albedo color and
map, roughness, normal map and so on), so a shader only changes what it needs to.

| Name | Type | |
|------|------|-|
| `ALBEDO` | `vec3` | The base color. |
| `ALPHA` | `float` | How opaque it is (with the material's Alpha Mode set to Mask or Blend). |
| `METALLIC` | `float` | 0 for plastic, wood or stone; 1 for metal. |
| `ROUGHNESS` | `float` | 0 for a mirror, 1 for chalk. |
| `OCCLUSION` | `float` | How much light reaches into creases, 0 to 1. |
| `EMISSION` | `vec3` | Light the surface gives off. |
| `NORMAL` | `vec3` | The direction the surface faces, in world space. |
| `UV`, `UV2` | `vec2` | The first and second texture coordinates (read only). |
| `COLOR` | `vec4` | The vertex color (read only). |
| `TIME` | `float` | Seconds (read only). |
| `WORLD_POSITION` | `vec3` | Where the pixel is in the world (read only). |
| `VIEW_DIR` | `vec3` | The direction from the pixel toward the camera (read only). |
| `FRONT_FACING` | `bool` | False on the back of a double-sided surface (read only). |
| `LIGHT_DIRECTION` | `vec3` | The direction toward the sun; straight up when the scene has none (read only). |
| `LIGHT_COLOR` | `vec3` | The sun's color times its intensity; black without one (read only). |

`discard;` in `surface()` leaves a hole there. Every pass runs `surface()`, so the hole goes through
the mesh's shadow too, whatever the material's Alpha Mode.

## Sprite shaders (`shader_type sprite`)

A sprite shader changes how a **Sprite Renderer** looks and moves: an outline around a pickup, a white
flash when an enemy is hit, grass that sways, a monster that burns away. It runs on the sprite's own
picture, after the scene's lighting, so the image's colors stay exact (pixel art stays sharp).

1. In the **Content** panel, choose **Create > Shader > Sprite Flash** (or another sprite starter below).
2. Select an entity with a **Sprite Renderer**.
3. In the **Inspector**, drag `Sprite Flash.bshader` onto the sprite's **Shader** field (or click the
   field and pick it). Its settings appear under it.
4. Move **Amount** and watch the viewport. From a script, set it with
   `sprite.set_shader_parameter("amount", 1.0)` for the moment of the hit, then back to `0.0`.

| Starter | What it does |
|---------|--------------|
| **Sprite Flash** | Turns the sprite one color, keeping its shape: the flash of a hit. |
| **Sprite Outline** | A colored line around the sprite's shape. Leave a few clear pixels around the drawing in the image: the line goes there. |
| **Sprite Sway** | Sways the sprite's top while its bottom stays put (put the Pivot at the bottom). |
| **Sprite Dissolve** | Burns the sprite away in a cloudy pattern with a glowing edge. |

```glsl
shader_type sprite;

uniform float amount : range(0.0, 1.0) = 0.0;
uniform vec3 flash_color : color = vec3(1.0);

void fragment() {
	COLOR.rgb = mix(COLOR.rgb, flash_color, amount);
}
```

`vertex()` runs for each corner of the sprite and `fragment()` for each of its pixels; a sprite shader has
one of them or both.

| Name | Type | In | |
|------|------|----|-|
| `VERTEX` | `vec2` | both | The corner, in the sprite's own units (its picture's pixels over **Pixels Per Unit**, from its pivot), before the entity's position, rotation and scale. `vertex()` can move it; in `fragment()` it's the point on the sprite (read only). |
| `UV` | `vec2` | both | Where on the image: (0, 0) at the top left of the image, (1, 1) at the bottom right. `vertex()` can change it. |
| `COLOR` | `vec4` | both | In `vertex()`, the sprite's **Color**. In `fragment()`, the image's color times it; what the function leaves is the pixel. Alpha 0 draws nothing there, and below 0.5 the editor can't click it there. |
| `TEXTURE` | `sampler2D` | both | The sprite's image (white without one): `texture(TEXTURE, UV + offset)` reads its other pixels. |
| `TEXTURE_PIXEL_SIZE` | `vec2` | both | One of the image's pixels in `UV` units: 1 divided by its width and height. |
| `TIME` | `float` | both | Seconds (read only). |

A sprite draws only inside its picture's rectangle, plus wherever `vertex()` moves the corners: an outline
or glow needs clear pixels around the drawing. A sprite shader's texture settings are read smoothly
(linear filtering) and repeat past their edges. Its settings are set per sprite in the Inspector, or from
a script (`SpriteRenderer.shader` and `set_shader_parameter` in `docs/ScriptingAPI.md`). Tile maps and
world text don't take shaders yet. A sprite shader on a material, or a surface shader on a sprite, is
listed under its Shader field and left out.

## Screen effects (`shader_type screen`)

A screen shader changes the whole picture a camera sees, one pixel at a time: black and white, a
vignette, big pixels, a haze that thickens with distance. Effects run after the scene is drawn and
tone-mapped and after sprites and world text, and before the game's UI, so menus and health bars stay
as they are. Screenshots show them, as the player sees them.

1. In the **Content** panel, choose **Create > Shader > Vignette** (or another screen starter below).
2. Select the camera the game looks through (the entity with the **Camera** marked **Primary**).
3. In the **Inspector**, click **Add Component** and choose **Rendering > Screen Effects**.
4. Click **Add Effect**, then drag `Vignette.bshader` from the Content panel onto the effect's
   **Shader** field (or click the field and pick it). Its settings appear under it.
5. The viewport shows the effect right away, while you edit. To hide the main camera's effects while you
   work, click the **Screen Effects** button (the aperture icon) at the viewport's top right, or use
   **View > Screen Effects**; through the game camera (Play) they always show, as the player sees them.

A camera holds up to 16 effects, which run in order from the top: each one starts from what the one
above it made. **Up** and **Down** change the order, **Remove** takes one out, and **Enabled** turns one
off while keeping its settings. A Camera drawing into a texture (its **Target Texture**) runs its own
effects into that texture.

| Starter | What it does |
|---------|--------------|
| **Vignette** | Darkens the edges toward a color you choose. |
| **Black and White** | Turns the picture gray, all the way or part of it, with an optional tint. |
| **Pixelate** | Draws the picture in big square pixels. |
| **Depth Haze** | A haze that starts some meters from the camera and thickens with distance. |

```glsl
shader_type screen;

uniform float amount : range(0.0, 1.0) = 1.0;

void fragment() {
	float gray = dot(COLOR.rgb, vec3(0.2126, 0.7152, 0.0722));
	COLOR.rgb = mix(COLOR.rgb, vec3(gray), amount);
}
```

`fragment()` runs for each pixel of the screen. `COLOR` starts as that pixel of the picture so far, and
what the function leaves in it is the new pixel.

| Name | Type | |
|------|------|-|
| `COLOR` | `vec4` | The pixel. Change it to change the picture. Its colors are as the screen shows them, 0 to 1 (higher on an HDR screen). |
| `SCREEN_UV` | `vec2` | Where the pixel is: (0, 0) at the top left, (1, 1) at the bottom right (read only). |
| `SCREEN_PIXEL_SIZE` | `vec2` | One pixel's size in `SCREEN_UV` units: 1 divided by the screen's width and height (read only). |
| `SCREEN_TEXTURE` | `sampler2D` | The picture so far, to read anywhere: `texture(SCREEN_TEXTURE, SCREEN_UV + offset)`. |
| `DEPTH_TEXTURE` | `sampler2D` | The scene's depth, 0 near to 1 at the far plane. Sprites write theirs; text and the sky leave 1. |
| `linear_depth(uv)` | `float` | How far the scene is from the camera at `uv`, in meters along the view; the far plane where nothing was drawn. |
| `CAMERA_NEAR`, `CAMERA_FAR` | `float` | The camera's near and far planes, in meters (read only). |
| `TIME` | `float` | Seconds (read only). |

A screen shader's texture settings are read smoothly (linear filtering) and repeat past their edges.
Its number settings are set per effect in the Inspector, or from a script (`ScreenEffects` in
`docs/ScriptingAPI.md`). A screen shader on a material, or a surface shader on a screen effect, is
listed under its Shader field and left out.

## Particles, trails and beams (`shader_type particle_draw`)

A `particle_draw` shader changes how particles look: a Particle Emitter's particles (on the CPU or the
GPU), a Trail and a Beam all take one. A Particle Emitter whose look is **Mesh** (debris) draws its
chunks with a material instead, so give that material a surface shader (see the start of this guide).

1. In the **Content** panel, choose **Create > Shader > Twinkle** (for particles) or **Energy Ribbon**
   (for trails and beams).
2. Select an entity with a **Particle Emitter**, **Trail** or **Beam**.
3. In the **Inspector**, drag the shader onto the emitter's **Draw Shader** field, or the trail's or
   beam's **Shader** field (each is just under its Texture). Its settings appear under the section.

```glsl
shader_type particle_draw;

uniform float speed = 6.0;

void vertex() {
	SIZE *= 1.0 + 0.3 * sin(TIME * speed + RANDOM * 6.2832);
}

void fragment() {
	COLOR.rgb *= 1.0 + LIFE;
}
```

`fragment()` is required and runs for each pixel. `COLOR` starts as exactly what the built-in look
draws there: the particle's color times its texture, or its soft round dot (a ribbon's soft edges)
when it has no texture. So an empty `void fragment() {}` looks the same as no shader, and what you
leave in `COLOR` is what's drawn. The emitter's **Blend** still decides how it lands: Additive adds
it, Alpha covers what's behind by its alpha.

`vertex()` is optional and runs for each corner, before the corner is placed. A billboard's corners
are `VERTEX` (-0.5, -0.5) to (0.5, 0.5), times `SIZE`, turned by `ROTATION`. A ribbon's two edges are
`VERTEX.x` 0.5 and -0.5 (with `VERTEX.y` 0), times the width.

A few things to know:
- **Hidden particles still reach the shader.** Without a shader, one that's fully transparent or has no
  size isn't drawn. With one, it is, so what you leave in `COLOR` and `SIZE` decides.
- **`ROTATION` starts at 0 on stretched particles** (Stretched facing). Turning one skews its long
  shape, so leave it at 0 there.
- **On ribbons, leave `ROTATION` at 0.** A ribbon corner has no up direction to turn into, so turning
  it only narrows the ribbon.

| Name | Type | In `vertex()` | In `fragment()` |
|------|------|---------------|-----------------|
| `VERTEX` | `vec2` | The corner, in sizes (read and write) | |
| `UV` | `vec2` | Where on the texture the corner is (read and write) | Where on the texture the pixel is |
| `COLOR` | `vec4` | The particle's color and alpha (read and write) | The pixel's color (read and write) |
| `TEXTURE` | `sampler2D` | The particle's texture (white without one) | The same |
| `SIZE` | `float` | Meters across (read and write); a ribbon's width | Read only |
| `ROTATION` | `float` | Radians (read and write); 0 on ribbons | Read only |
| `LIFE` | `float` | 0 when born, 1 when it dies | Read only |
| `AGE` | `float` | Seconds since born | Read only |
| `RANDOM` | `float` | Its own number from 0 to 1, the same all its life | Read only |
| `INDEX` | `uint` | A particle's own number, the same all its life (on a GPU emitter, its slot, which a new particle reuses after it dies); on ribbons, see below | Read only |
| `CUSTOM` | `vec4` | What a `particles` shader keeps in it (below); zero otherwise | Read only |
| `TIME` | `float` | Seconds (read only) | Read only |

On ribbons, the names mean:
- **Trails:** `LIFE` and `AGE` are those of the point the trail laid there, so they grow toward its
  tail. `UV.x` runs along it from the head, and `UV.y` across it.
- **Beams:** `LIFE` is 0 all along, and `AGE` is how long the beam has run.
- **Both:** `INDEX` is the point's number from the head, and `RANDOM` is the trail's or beam's own,
  the same every frame.

A Particle Emitter, Trail or Beam keeps its own settings for the shader, set in the Inspector or from a
script (`draw_shader` and `set_draw_shader_parameter` on a ParticleEmitter, `shader` and
`set_shader_parameter` on a Trail or Beam; see `docs/ScriptingAPI.md`).

## Moving GPU particles (`shader_type particles`)

A `particles` shader moves a Particle Emitter's particles when it has **Simulate on GPU** on. Drag it
onto the emitter's **Motion Shader** field, at the end of its Particles section. On a CPU emitter it
does nothing, and the Inspector says so.

```glsl
shader_type particles;

uniform float turns = 0.75;

void start() {
	CUSTOM.x = RANDOM * 6.2832;
}

void process() {
	CUSTOM.x += turns * 6.2832 * DELTA;
	POSITION.xz = vec2(cos(CUSTOM.x), sin(CUSTOM.x));
}
```

`start()` runs once on each new particle, after the emitter places it. `process()` runs on each live
particle every step, after the emitter has moved it (gravity, drag, noise and spin), so it can change
or replace that motion. A shader needs at least one of the two.

| Name | Type | |
|------|------|-|
| `POSITION` | `vec3` | Where it is (read and write), in the particles' space: the world with **World Space** on, else the emitter's own |
| `VELOCITY` | `vec3` | Meters per second (read and write), in the same space. The emitter moves it by this before `process()` |
| `COLOR` | `vec4` | A tint on the emitter's color over life (read and write); starts white |
| `SIZE` | `float` | A scale on the emitter's size over life (read and write); starts at 1 |
| `ROTATION` | `float` | Radians (read and write) |
| `CUSTOM` | `vec4` | Yours to keep anything in (read and write); starts at zero. A `particle_draw` shader can read it |
| `ACTIVE` | `bool` | Set it to `false` and the particle is gone (turned off in `start()`, it's never drawn) |
| `AGE`, `LIFETIME` | `float` | Seconds since born, and seconds it lives (read only) |
| `LIFE` | `float` | `AGE` over `LIFETIME`, 0 to 1 (read only) |
| `DELTA` | `float` | Seconds this step moves them (0 in `start()`; read only) |
| `INDEX` | `uint` | Its slot among the emitter's particles (read only) |
| `RANDOM` | `float` | Its own number from 0 to 1, the same all its life (read only) |
| `EMITTER_TRANSFORM` | `mat4` | The emitter's place in the world (read only) |
| `TIME` | `float` | Seconds (read only) |

`COLOR`, `SIZE` and `CUSTOM` keep what the shader last wrote, from step to step. When the particle is
drawn, `COLOR` and `SIZE` multiply the emitter's **Color Over Life** and **Size Over Life**, so the
curves still shape it: a shader that never touches them draws exactly as the emitter alone would.
If you remove the shader, or it stops compiling, particles already alive keep their last tint and
scale until they die. New ones start plain.

The starters **Orbit** and **Wind Gust** show both functions. Settings work as in every other kind, set
from the Inspector or a script (`motion_shader` and `set_motion_shader_parameter`).

## Good to know

- **Limits.** A shader has up to 4 texture settings, and its number settings fit in 256 bytes (16
  `vec4`s; a `float`, `int` or `bool` takes 4 bytes, a `vec2` 8, a `vec3` or `vec4` 16). Its textures are
  read with the material's **Texture Filter**, **Wrap U** and **Wrap V**.
- **Screen and particle shaders' textures** are read smoothly (linear filtering) and repeat past their edges.
- **Helpers are shared** by `vertex()` and `surface()`, so they can't use what only pixels have:
  `discard`, `dFdx`, `dFdy` and `fwidth`. Use those inside `surface()` itself.
- **Names.** Settings and helpers can't take the names above, nor names starting with `gl_` or
  `Bellows`. Use lowercase names (`wave_speed`) and they won't meet the engine's own.
- **`#` lines.** Bellows writes `#version` and `#extension` itself and puts your code into its own
  shaders, so a `.bshader` can't have `#version`, `#extension` or `#include` lines: each is an error
  ("Bellows adds #version itself: take this line out"). `#define`, `#if`, `#ifdef` and the like work as in
  any GLSL, in your helpers and functions.
- **TIME** goes back to 0 every hour, so it keeps its precision in long sessions. Something that scrolls
  with `TIME` jumps back once an hour; one that waves with `sin(TIME)` hardly shows it.
- **Shadows** have no camera: there `VIEW_DIR` and `LIGHT_DIRECTION` are the surface's normal and
  `LIGHT_COLOR` is white. Only `ALPHA` (and `discard`) change a shadow.
- **Unlit** (`render_mode unlit`) shows `ALBEDO` plus `EMISSION` as they are, like a material's own
  **Unlit**: no lamps, shade or shadows on it. It still casts shadows.
- **Exported games** can't compile shaders. Bellows compiles each one when you export (or the first
  time the editor loads it) and packs the result with the game. A shader with mistakes is packed
  without it, with a warning in the export log, and its materials draw without it.

## Coming from Godot

Most of a Godot spatial shader carries over. What's different:

| Godot | Bellows |
|-------|---------|
| `shader_type spatial;` | `shader_type surface;` |
| `void fragment()` | `void surface()` |
| `void light()` | None: Bellows lights the surface. For a look of your own, use `render_mode unlit` and `LIGHT_DIRECTION`/`LIGHT_COLOR`. |
| `NORMAL` in `fragment()` is in view space | `NORMAL` in `surface()` is in world space |
| `NORMAL_MAP` | The material's own Normal Map, or set `NORMAL` |
| `MODEL_MATRIX`, `VIEW_MATRIX` and other matrices | Not yet |
| Render modes (`cull_disabled`, `blend_add`...) | The material's settings: **Double Sided**, **Alpha Mode**. `unlit` is the one render mode. |
| `filter_*`, `repeat_*` hints | The material's **Texture Filter**, **Wrap U** and **Wrap V** |
| `varying`, `instance uniform`, `global uniform` | Not yet |
| `shader_type canvas_item;` on a Sprite2D | `shader_type sprite;` on a Sprite Renderer: `vertex()` and `fragment()`, with `VERTEX`, `UV`, `COLOR`, `TEXTURE` and `TEXTURE_PIXEL_SIZE` as in Godot (`VERTEX` in the sprite's own units, not pixels) |
| A full-screen `canvas_item` shader on a ColorRect, with `hint_screen_texture` and `hint_depth_texture` | `shader_type screen;` on a camera's Screen Effects: `SCREEN_TEXTURE`, `DEPTH_TEXTURE` and `linear_depth()` are there without uniforms |
| `shader_type particles;` with `start()` and `process()` | The same, on a GPU emitter's **Motion Shader**. `TRANSFORM` is `POSITION` (and `ROTATION`), and `COLOR` and `SIZE` tint and scale the emitter's own curves |
| A particle's look from its draw pass's spatial material | `shader_type particle_draw;` on an emitter's **Draw Shader**, or a Trail's or Beam's **Shader** |
