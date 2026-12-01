#include "bwpch.h"
#include "Bellows/Project/StarterArt.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace Bellows::StarterArt {

	namespace {

		// The 2D starter's player: an original 16 x 16 pixel-art blob (one character per pixel, '.' clear).
		constexpr const char* c_PlayerPixels[16] = {
			"................",
			"................",
			"................",
			"......oooo......",
			"....oohhbboo....",
			"...ohhbbbbbbo...",
			"..ohbbbbbbbbbo..",
			"..obbwkbbwkbbo..",
			".obbbwkbbwkbbbo.",
			".obbbbbbbbbbbbo.",
			".obbbbbsssbbbbo.",
			".osbbbbbbbbbbso.",
			".ossbbbbbbbbsso.",
			"..ossssssssssoo.",
			"...ooooooooooo..",
			"................",
		};

		// The player's idle sheet: four 16 x 16 cells side by side: 0 at rest, 1 squashed (its top a pixel
		// lower), 2 stretched (a pixel higher), 3 blinking. Squash and stretch take a row out of, or add one
		// to, its plain middle (row 9), so its feet never move.
		constexpr int c_PlayerFrames = 4;
		constexpr int c_PlayerPlainRow = 9;

		std::array<std::string, 16> PlayerFrame(int frame)
		{
			std::array<std::string, 16> rows;
			for (size_t row = 0; row < rows.size(); row++)
				rows[row] = c_PlayerPixels[row];
			if (frame == 1)
			{
				rows[c_PlayerPlainRow].clear();
				std::rotate(rows.begin(), rows.begin() + c_PlayerPlainRow, rows.begin() + c_PlayerPlainRow + 1);
				rows[0] = std::string(16, '.');
			}
			else if (frame == 2)
			{
				std::rotate(rows.begin(), rows.begin() + 1, rows.begin() + c_PlayerPlainRow + 1);
				rows[c_PlayerPlainRow] = rows[c_PlayerPlainRow - 1];
			}
			else if (frame == 3)
			{
				// Eyes shut: the whites go, and a dark line is left where the pupils were.
				for (int row : { 7, 8 })
				{
					for (char& pixel : rows[row])
						pixel = pixel == 'w' ? (row == 8 ? 'k' : 'b') : pixel == 'k' && row == 7 ? 'b' : pixel;
				}
			}
			return rows;
		}

		constexpr int c_TileRows = 7;	// Rows of four tiles in MakeTiles' image

		Image BlankImage(int width, int height)
		{
			Image image;
			image.Width = static_cast<uint32_t>(width);
			image.Height = static_cast<uint32_t>(height);
			image.Pixels.resize(static_cast<size_t>(image.Width) * image.Height * 4, 0);
			return image;
		}

		void SetPixel(Image& image, int x, int y, glm::u8vec4 color)
		{
			const size_t index = (static_cast<size_t>(y) * image.Width + static_cast<size_t>(x)) * 4;
			image.Pixels[index + 0] = color.r;
			image.Pixels[index + 1] = color.g;
			image.Pixels[index + 2] = color.b;
			image.Pixels[index + 3] = color.a;
		}

		glm::u8vec4 Opaque(glm::ivec3 color, int lighten = 0)
		{
			return glm::u8vec4(glm::clamp(color + lighten, glm::ivec3(0), glm::ivec3(255)), 255);
		}

	}

	Image MakePlayerSheet()
	{
		Image image = BlankImage(16 * c_PlayerFrames, 16);
		for (int frame = 0; frame < c_PlayerFrames; frame++)
		{
			const std::array<std::string, 16> rows = PlayerFrame(frame);
			for (int y = 0; y < 16; y++)
			{
				for (int x = 0; x < 16; x++)
				{
					glm::u8vec4 color(0);
					switch (rows[y][x])
					{
						case 'o': color = { 52, 30, 26, 255 }; break;	// Outline
						case 'b': color = { 240, 140, 52, 255 }; break;	// Body
						case 'h': color = { 255, 204, 128, 255 }; break;	// Highlight
						case 's': color = { 186, 92, 36, 255 }; break;	// Shade and mouth
						case 'w': color = { 255, 250, 240, 255 }; break;	// Eye
						case 'k': color = { 28, 20, 24, 255 }; break;	// Pupil
						default: break;
					}
					SetPixel(image, frame * 16 + x, y, color);
				}
			}
		}
		return image;
	}

	SpriteFrames MakePlayerFrames(const std::string& sheet, bool moves)
	{
		auto clip = [&sheet](const char* name, float fps, bool loop, std::initializer_list<std::pair<int, float>> cells)
		{
			SpriteClip made;
			made.Name = name;
			made.Texture = sheet;
			made.Grid.CellSize = { 16, 16 };
			made.Fps = fps;
			made.Loop = loop;
			for (const auto& [cell, duration] : cells)
				made.Frames.push_back({ "", cell, duration });
			return made;
		};
		SpriteFrames frames;
		// It rests, breathes (squash, rest, stretch), rests, and blinks; 1.5 s at 8 fps.
		frames.AddClip(clip("Idle", 8.0f, true, { { 0, 4.0f }, { 1, 1.0f }, { 0, 1.0f }, { 2, 1.0f }, { 0, 4.0f }, { 3, 1.0f } }));
		if (moves)
		{
			// A blob has no legs: it runs by bouncing, squashing as it lands and stretching as it lifts.
			frames.AddClip(clip("Run", 12.0f, true, { { 0, 1.0f }, { 1, 1.0f }, { 0, 1.0f }, { 2, 1.0f } }));
			frames.AddClip(clip("Jump", 8.0f, true, { { 2, 1.0f } }));
			frames.AddClip(clip("Fall", 8.0f, true, { { 0, 1.0f } }));
			frames.AddClip(clip("Land", 16.0f, false, { { 1, 2.0f }, { 0, 1.0f } }));
		}
		return frames;
	}

	SpriteFrames MakeClip(const std::string& name, const std::string& sheet, glm::ivec2 cellSize, float fps,
		std::initializer_list<int> cells)
	{
		SpriteClip clip;
		clip.Name = name;
		clip.Texture = sheet;
		clip.Grid.CellSize = cellSize;
		clip.Fps = fps;
		for (int cell : cells)
			clip.Frames.push_back({ "", cell, 1.0f });
		SpriteFrames frames;
		frames.AddClip(std::move(clip));
		return frames;
	}

	Image MakeTiles()
	{
		Image image = BlankImage(64, 16 * c_TileRows);
		// A little fixed noise per pixel (0 to 3), so flat colors look painted rather than filled.
		auto grain = [](int x, int y) { return static_cast<int>(((static_cast<uint32_t>(x) * 73856093u) ^ (static_cast<uint32_t>(y) * 19349663u)) >> 7) & 3; };
		auto shade = [](glm::ivec3 color, int amount) { return glm::u8vec4(glm::clamp(color + amount, glm::ivec3(0), glm::ivec3(255)), 255); };
		const glm::ivec3 dirt(124, 84, 52), grass(86, 172, 70), stone(124, 128, 136), brick(168, 82, 62), wood(170, 118, 66);

		const int width = static_cast<int>(image.Width), height = static_cast<int>(image.Height);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
			{
				const int tile = x / 16 + (y / 16) * 4;
				const int lx = x % 16, ly = y % 16, n = grain(x, y);
				glm::u8vec4 color(0);
				switch (tile)
				{
					case GrassTile:
					{
						// Grass a few pixels deep with blades hanging into the dirt, and a darker edge under it.
						const int depth = 3 + ((lx * 7) % 5 == 0 ? 2 : (lx % 3 == 0 ? 1 : 0));
						if (ly < depth)
							color = shade(grass, (ly == 0 ? 24 : 0) + n * 6);
						else if (ly == depth)
							color = shade(dirt, -34);
						else
							color = shade(dirt, n * 7 - 6);
						break;
					}
					case DirtTile:
						color = shade(dirt, n * 7 - 6 + ((lx * 5 + ly * 3) % 11 == 0 ? -30 : 0));
						break;
					case StoneTile:
					{
						// Blocks of 8 x 8 pixels, every other row shifted by half a block, with dark gaps and
						// each block lit from the top-left. 16 is a whole number of blocks, so tiles join seamlessly.
						const int row = ly / 8, offset = (row % 2) * 4;
						const bool gap = ly % 8 == 7 || (lx + offset) % 8 == 7;
						const bool lit = ly % 8 == 0 || (lx + offset) % 8 == 0;
						color = gap ? shade(stone, -58) : shade(stone, (lit ? 18 : 0) + n * 5);
						break;
					}
					case BrickTile:
					{
						const int row = ly / 4, offset = (row % 2) * 4;
						const bool mortar = ly % 4 == 3 || (lx + offset) % 8 == 7;
						color = mortar ? glm::u8vec4(206, 196, 180, 255) : shade(brick, (ly % 4 == 0 ? 16 : 0) + n * 6 - 6);
						break;
					}
					case PlankTile:
					{
						// Two boards with dark seams and nails at their ends.
						const bool seam = ly == 7 || ly == 15 || ly == 0;
						const bool nail = (lx == 2 || lx == 13) && (ly == 3 || ly == 11);
						color = seam ? shade(wood, -64) : nail ? glm::u8vec4(60, 52, 48, 255) : shade(wood, (ly % 8 == 1 ? 20 : 0) + n * 5 - (lx % 7 == 0 ? 14 : 0));
						break;
					}
					case FlowerTile:
					case FlowerRightTile:
					case FlowerLeftTile:
					{
						// Its head leans a pixel to one side in the sway's frames, the stem bending above the leaf.
						const int lean = tile == FlowerRightTile ? 1 : tile == FlowerLeftTile ? -1 : 0;
						const int dx = lx - 8 - lean, dy = ly - 6;
						const int stemX = ly >= 12 ? 8 : 8 + lean;
						if (dx * dx + dy * dy <= 2)
							color = { 252, 216, 68, 255 };
						else if (dx * dx + dy * dy <= 9)
							color = { 232, 92, 146, 255 };
						else if ((lx == stemX && ly >= 9) || (ly == 12 && (lx == 9 || lx == 10)))
							color = { 62, 146, 60, 255 };
						break;
					}
					case TuftTile:
					{
						// Blades leaning out from the bottom middle.
						for (int blade = -3; blade <= 3; blade++)
						{
							const int bladeHeight = 8 - std::abs(blade);
							const int bladeX = 8 + blade * 2 + (blade * (15 - ly)) / 6;
							if (lx == bladeX && ly >= 16 - bladeHeight * 2 + 2)
								color = shade(grass, (blade % 2 == 0 ? 14 : -10));
						}
						break;
					}
					case RockTile:
					{
						const float dx = (static_cast<float>(lx) - 7.5f) / 6.5f, dy = (static_cast<float>(ly) - 12.0f) / 4.5f;
						if (dx * dx + dy * dy <= 1.0f && ly <= 15)
							color = shade(stone, (dy < -0.3f && dx < 0.2f) ? 26 : (dy > 0.5f ? -30 : n * 5));
						break;
					}
					default:
					{
						if (tile < GroundTerrainTiles || tile >= GroundTerrainTiles + 16)
							break;
						// Ground: the sides it doesn't join are open.
						const int joins = tile - GroundTerrainTiles;
						const bool openN = !(joins & 1), openE = !(joins & 2), openS = !(joins & 4), openW = !(joins & 8);
						const bool corner = (openN && openW && lx == 0 && ly == 0) || (openN && openE && lx == 15 && ly == 0)
							|| (openS && openW && lx == 0 && ly == 15) || (openS && openE && lx == 15 && ly == 15);
						if (corner)
							break;
						const int depth = 3 + ((lx * 7) % 5 == 0 ? 2 : (lx % 3 == 0 ? 1 : 0));
						const bool rim = (openW && lx == 0) || (openE && lx == 15) || (openS && ly == 15);
						const bool nearRim = (openW && lx == 1) || (openE && lx == 14) || (openS && ly == 14);
						const int edge = rim ? -40 : nearRim ? -16 : 0;
						if (openN && ly < depth)
							color = shade(grass, (ly == 0 ? 24 : 0) + n * 6 + edge);
						else if (openN && ly == depth)
							color = shade(dirt, -34 + edge / 2);
						else
							color = shade(dirt, n * 7 - 6 + edge + ((lx * 5 + ly * 3) % 11 == 0 ? -30 : 0));
						break;
					}
				}
				SetPixel(image, x, y, color);
			}
		}
		return image;
	}

	TileSet MakeTileSet(const std::string& texturePath)
	{
		TileSet tiles;
		tiles.SetTexturePath(texturePath);
		for (int tile = 0; tile < SolidTiles; tile++)
			tiles.SetCollision(tile, TileCollision::Solid);
		tiles.SetCollision(PlankTile, TileCollision::Platform);
		TileTerrain groundTerrain;
		groundTerrain.Name = "Ground";
		groundTerrain.Mode = TerrainMode::Sides;
		groundTerrain.Color = { 0.45f, 0.72f, 0.33f };
		tiles.AddTerrain(groundTerrain);
		for (int joins = 0; joins < 16; joins++)
		{
			const uint8_t bits = static_cast<uint8_t>(((joins & 1) ? TerrainBits::N : 0) | ((joins & 2) ? TerrainBits::E : 0)
				| ((joins & 4) ? TerrainBits::S : 0) | ((joins & 8) ? TerrainBits::W : 0));
			tiles.SetTerrainBits(GroundTerrainTiles + joins, { 0, bits });
			tiles.SetCollision(GroundTerrainTiles + joins, TileCollision::Solid);
		}
		tiles.SetAnimation(FlowerTile, { { FlowerTile, FlowerRightTile, FlowerTile, FlowerLeftTile }, 3.0f });
		return tiles;
	}

	Image MakeCoinSheet()
	{
		// An 11-pixel disc seen turning: its width shrinks to an edge and grows back.
		Image image = BlankImage(64, 16);
		const glm::ivec3 gold(246, 190, 48), rim(150, 90, 22);
		constexpr float halfWidths[4] = { 5.5f, 3.6f, 1.0f, 3.6f };
		constexpr float halfHeight = 5.5f;
		for (int cell = 0; cell < 4; cell++)
		{
			const float halfWidth = halfWidths[cell];
			for (int y = 0; y < 16; y++)
			{
				for (int x = 0; x < 16; x++)
				{
					const float dx = static_cast<float>(x) + 0.5f - 8.0f, dy = static_cast<float>(y) + 0.5f - 8.0f;
					if (dx * dx / (halfWidth * halfWidth) + dy * dy / (halfHeight * halfHeight) > 1.0f)
						continue;
					glm::u8vec4 color;
					if (halfWidth < 2.0f)
						color = std::abs(dy) > halfHeight - 1.0f ? Opaque(rim) : Opaque(gold, -36);	// Its edge
					else
					{
						const float innerWidth = halfWidth - 1.0f, innerHeight = halfHeight - 1.0f;
						const float inner = dx * dx / (innerWidth * innerWidth) + dy * dy / (innerHeight * innerHeight);
						const float face = dx * dx / ((innerWidth - 1.5f) * (innerWidth - 1.5f)) + dy * dy / ((innerHeight - 1.5f) * (innerHeight - 1.5f));
						if (inner > 1.0f)
							color = Opaque(rim);
						else if (dx < -halfWidth * 0.2f && dy < -1.0f && face <= 1.0f)
							color = { 255, 242, 160, 255 };	// Shine, lit from the top left
						else if (face > 1.0f && face <= 1.6f)
							color = Opaque(gold, -40);			// The raised ring around its face
						else
							color = Opaque(gold, dx > halfWidth * 0.35f ? -22 : 0);
					}
					SetPixel(image, cell * 16 + x, y, color);
				}
			}
		}
		return image;
	}

	Image MakeFlagSheet()
	{
		// A pole with a gold knob, and a red flag whose cloth ripples: each column moves up or down a
		// pixel, half a wave apart in the two cells.
		Image image = BlankImage(32, 32);
		const glm::ivec3 cloth(214, 58, 58);
		for (int cell = 0; cell < 2; cell++)
		{
			const int left = cell * 16;
			for (int y = 0; y < 32; y++)
			{
				for (int x = 0; x < 16; x++)
				{
					const float kx = static_cast<float>(x) + 0.5f - 4.0f, ky = static_cast<float>(y) + 0.5f - 2.5f;
					if (kx * kx + ky * ky <= 4.0f)
						SetPixel(image, left + x, y, kx < -0.5f && ky < -0.5f ? glm::u8vec4(255, 240, 170, 255) : glm::u8vec4(236, 184, 52, 255));
					else if ((x == 3 || x == 4) && y >= 4)
						SetPixel(image, left + x, y, x == 3 ? glm::u8vec4(206, 210, 220, 255) : glm::u8vec4(128, 132, 146, 255));
				}
			}
			for (int x = 5; x < 16; x++)
			{
				const float wave = std::sin(static_cast<float>(x - 5) * 0.7f + static_cast<float>(cell) * 3.14159f);
				// Fastened at the pole, the cloth only ripples further out.
				const int lift = x < 7 ? 0 : static_cast<int>(std::lround(wave));
				const int top = 5 + lift, bottom = 14 + lift - (x >= 14 ? 1 : 0);
				const int light = static_cast<int>(std::cos(static_cast<float>(x - 5) * 0.7f + static_cast<float>(cell) * 3.14159f) * 18.0f);
				for (int y = top; y <= bottom; y++)
				{
					const bool edge = y == top || y == bottom || x == 15;
					SetPixel(image, left + x, y, edge ? Opaque(cloth, -70) : Opaque(cloth, light + (y < top + 3 ? 22 : 0)));
				}
			}
		}
		return image;
	}

	Image MakeSpikes()
	{
		// Two spikes, each eight pixels wide at its base and nine tall, outlined and lit from the left.
		Image image = BlankImage(16, 16);
		const glm::ivec3 steel(178, 184, 196);
		for (int y = 6; y < 16; y++)
		{
			const float halfWidth = static_cast<float>(y - 5) * 0.4f;
			for (int x = 0; x < 16; x++)
			{
				const float dx = static_cast<float>(x % 8) + 0.5f - 4.0f;
				if (std::abs(dx) > halfWidth)
					continue;
				const bool edge = std::abs(dx) + 1.0f > halfWidth || y == 15;
				SetPixel(image, x, y, edge ? Opaque(steel, -110) : Opaque(steel, dx < 0.0f ? 40 : -24));
			}
		}
		return image;
	}

	Image MakeSlimeSheet()
	{
		// A dome with its base along the bottom of the cell (its feet), tall in the first cell and wide and
		// low in the second, with two eyes looking right.
		Image image = BlankImage(32, 16);
		const glm::ivec3 body(108, 204, 92), outline(30, 84, 46);
		constexpr float halfWidths[2] = { 6.5f, 7.5f }, heights[2] = { 10.0f, 8.0f };
		for (int cell = 0; cell < 2; cell++)
		{
			const float halfWidth = halfWidths[cell], height = heights[cell];
			for (int y = 0; y < 16; y++)
			{
				for (int x = 0; x < 16; x++)
				{
					const float dx = static_cast<float>(x) + 0.5f - 8.0f, dy = 16.0f - (static_cast<float>(y) + 0.5f);
					const float shape = dx * dx / (halfWidth * halfWidth) + dy * dy / (height * height);
					if (shape > 1.0f)
						continue;
					const float inner = dx * dx / ((halfWidth - 1.0f) * (halfWidth - 1.0f)) + dy * dy / ((height - 1.0f) * (height - 1.0f));
					glm::u8vec4 color = Opaque(body, y == 15 ? -30 : 0);
					if (inner > 1.0f)
						color = Opaque(outline);
					else if (dx < -1.5f && dx > -4.5f && dy > height * 0.55f && dy < height * 0.8f)
						color = { 196, 244, 170, 255 };	// Shine
					SetPixel(image, cell * 16 + x, y, color);
				}
			}
			// The eyes: two pixels wide and two tall, each with a pupil at its bottom right.
			const int eyeTop = 16 - static_cast<int>(height * 0.6f) - 1;
			for (int eyeLeft : { 6, 10 })
			{
				for (int y = eyeTop; y < eyeTop + 2; y++)
				{
					for (int x = eyeLeft; x < eyeLeft + 2; x++)
					{
						const bool pupil = x == eyeLeft + 1 && y == eyeTop + 1;
						SetPixel(image, cell * 16 + x, y, pupil ? glm::u8vec4(20, 28, 24, 255) : glm::u8vec4(250, 255, 246, 255));
					}
				}
			}
		}
		return image;
	}

	Image MakeSky()
	{
		Image image = BlankImage(4, 64);
		const glm::vec3 top(88.0f, 146.0f, 226.0f), bottom(200.0f, 228.0f, 248.0f);
		for (int y = 0; y < 64; y++)
		{
			const glm::vec3 color = glm::mix(top, bottom, static_cast<float>(y) / 63.0f);
			for (int x = 0; x < 4; x++)
				SetPixel(image, x, y, glm::u8vec4(glm::u8vec3(glm::round(color)), 255));
		}
		return image;
	}

	namespace {

		// The props' colors, by the character that stands for each in their drawings.
		const std::pair<char, glm::u8vec4> c_PropColors[] = {
			{ 'o', { 40, 30, 60, 255 } },		// Outline
			{ 'W', { 240, 255, 255, 255 } },	// Gem: shine, light, middle, dark
			{ 'w', { 150, 230, 250, 255 } },
			{ 'b', { 70, 170, 230, 255 } },
			{ 'd', { 40, 110, 190, 255 } },
			{ 'g', { 255, 214, 72, 255 } },		// Gold, its shade and its shine
			{ 'G', { 196, 140, 32, 255 } },
			{ 'y', { 255, 244, 170, 255 } },
			{ 'k', { 90, 60, 20, 255 } },		// A keyhole
			{ 'L', { 186, 128, 70, 255 } },		// Wood: light, middle, dark
			{ 'p', { 150, 98, 52, 255 } },
			{ 'P', { 112, 70, 36, 255 } },
			{ 'i', { 70, 72, 84, 255 } },		// Iron and its shine
			{ 'I', { 130, 134, 146, 255 } },
			{ 'r', { 226, 58, 70, 255 } },		// Heart: red, dark, shine
			{ 'R', { 160, 30, 48, 255 } },
			{ 'h', { 255, 170, 170, 255 } },
			{ 'c', { 255, 230, 120, 255 } },	// Coins
		};

		// Paints one cell of character-drawn pixel art in the props' colors ('.' and other characters stay clear).
		void PaintRows(Image& image, int left, int top, const char* const* rows, int height)
		{
			for (int y = 0; y < height; y++)
			{
				for (int x = 0; rows[y][x] != '\0'; x++)
				{
					for (const auto& [key, color] : c_PropColors)
					{
						if (rows[y][x] == key)
							SetPixel(image, left + x, top + y, color);
					}
				}
			}
		}

		constexpr const char* c_Gem[16] = {
			"................",
			"................",
			"................",
			".....oooooo.....",
			"....oWwwbbbo....",
			"...oWwwwbbbdo...",
			"..oooooooooooo..",
			"..owwwwbbbbddo..",
			"...owwwbbbddo...",
			"....owwbbbdo....",
			".....owbbdo.....",
			"......owdo......",
			".......oo.......",
			"................",
			"................",
			"................",
		};

		constexpr const char* c_Key[16] = {
			"................",
			"................",
			"................",
			"................",
			"..oooo..........",
			".ogyygo.........",
			"oggoogooooooooo.",
			"ogo..ogggggggggo",
			"oggoogoGGGoGoGGo",
			".ogGGo.oooGo.oo.",
			"..oooo....oo....",
			"................",
			"................",
			"................",
			"................",
			"................",
		};

		constexpr const char* c_Gate[16] = {
			"oooooooooooooooo",
			"oLpLpLpooLpLpLpo",
			"oLpLpLpooLpLpLpo",
			"oIiIiIiIiIiIiIio",
			"oLpLpLpooLpLpLpo",
			"oLpLpLpooLpLpLpo",
			"oLpLpLoggoLpLpLo",
			"oLpLpLogkgoLpLpo",
			"oLpLpLoggoLpLpLo",
			"oLpLpLpokoLpLpLo",
			"oLpLpLpooLpLpLpo",
			"oIiIiIiIiIiIiIio",
			"oLpLpLpooLpLpLpo",
			"oLpLpLpooLpLpLpo",
			"oPPPPPPooPPPPPPo",
			"oooooooooooooooo",
		};

		constexpr const char* c_ChestClosed[16] = {
			"................",
			"................",
			"................",
			"..oooooooooooo..",
			".oLLLLLLLLLLLLo.",
			".oLppppppppppLo.",
			".oGGGGGGGGGGGGo.",
			".oPPPPPoogPPPPo.",
			".oooooooggooooo.",
			".oLppppokgpppLo.",
			".oLppppoggpppLo.",
			".oLpppppoopppLo.",
			".oGGGGGGGGGGGGo.",
			".oPPPPPPPPPPPPo.",
			"..oooooooooooo..",
			"................",
		};

		constexpr const char* c_ChestOpen[16] = {
			"..oooooooooooo..",
			".oLLLLLLLLLLLLo.",
			".oLppppppppppLo.",
			".oGGGGGGGGGGGGo.",
			".oPPPPPPPPPPPPo.",
			".oooooooooooooo.",
			".oycgcgycgycgco.",
			".ogcygcgygcygco.",
			".oooooooooooooo.",
			".oLppppppppppLo.",
			".oLppppppppppLo.",
			".oLppppppppppLo.",
			".oGGGGGGGGGGGGo.",
			".oPPPPPPPPPPPPo.",
			"..oooooooooooo..",
			"................",
		};

		constexpr const char* c_Heart[16] = {
			"................",
			"................",
			"..oooo....oooo..",
			".orrrro..orrrro.",
			"orhhrrroorrrrrRo",
			"orhrrrrrrrrrrrRo",
			"orrrrrrrrrrrrrRo",
			"orrrrrrrrrrrrRRo",
			".orrrrrrrrrrRRo.",
			"..orrrrrrrrRRo..",
			"...orrrrrrRRo...",
			"....orrrrRRo....",
			".....orrRRo.....",
			"......oRRo......",
			".......oo.......",
			"................",
		};

	}

	Image MakeTopDownTiles()
	{
		Image image = BlankImage(64, 96);
		auto grain = [](int x, int y) { return static_cast<int>(((static_cast<uint32_t>(x) * 73856093u) ^ (static_cast<uint32_t>(y) * 19349663u)) >> 7) & 3; };
		const glm::ivec3 grass(92, 166, 70), path(196, 164, 112), stone(132, 134, 146), water(66, 132, 208), sand(222, 202, 142);
		const glm::ivec3 leaf(46, 120, 58), bush(70, 150, 64), boulder(146, 146, 156);
		// Grass with a little noise and the odd lighter and darker pixel, under everything that stands on it.
		auto grassAt = [&](int x, int y)
		{
			return Opaque(grass, grain(x, y) * 5 - 6 + ((x * 7 + y * 13) % 23 == 0 ? 8 : 0) - ((x * 11 + y * 5) % 29 == 0 ? 10 : 0));
		};
		// Whether a pixel is inside an ellipse centered on (cx, cy) with half-widths (rx, ry).
		auto inside = [](float x, float y, float cx, float cy, float rx, float ry)
		{
			const float dx = (x - cx) / rx, dy = (y - cy) / ry;
			return dx * dx + dy * dy <= 1.0f;
		};
		for (int y = 0; y < 96; y++)
		{
			for (int x = 0; x < 64; x++)
			{
				const int tile = x / 16 + (y / 16) * 4, lx = x % 16, ly = y % 16, n = grain(x, y);
				const float fx = static_cast<float>(lx), fy = static_cast<float>(ly);
				glm::u8vec4 color = grassAt(x, y);
				switch (tile)
				{
					case TuftFloor:
						// Three little tufts, each a raised middle blade between two.
						for (const glm::ivec2 tuft : { glm::ivec2(3, 4), glm::ivec2(11, 9), glm::ivec2(6, 13) })
						{
							if ((ly >= tuft.y && ly <= tuft.y + 1 && (lx == tuft.x || lx == tuft.x + 2)) || (lx == tuft.x + 1 && ly >= tuft.y - 1 && ly <= tuft.y + 1))
								color = Opaque(grass, ly == tuft.y - 1 ? 22 : 12);
						}
						break;
					case FlowerFloor:
					{
						// Three flowers: four petals around a middle.
						const struct { glm::ivec2 At; glm::u8vec4 Petal, Middle; } flowers[] = {
							{ { 4, 4 }, { 250, 240, 250, 255 }, { 250, 200, 60, 255 } },
							{ { 11, 7 }, { 250, 220, 80, 255 }, { 255, 250, 240, 255 } },
							{ { 6, 12 }, { 240, 120, 170, 255 }, { 255, 250, 240, 255 } },
						};
						for (const auto& flower : flowers)
						{
							const int distance = std::abs(lx - flower.At.x) + std::abs(ly - flower.At.y);
							if (distance == 1)
								color = flower.Petal;
							else if (distance == 0)
								color = flower.Middle;
						}
						break;
					}
					case PathFloor:
						color = Opaque(path, n * 5 - 6 + ((lx * 5 + ly * 3) % 13 == 0 ? -26 : 0) + ((lx * 3 + ly * 7) % 17 == 0 ? 14 : 0));
						break;
					case WallTile:
					{
						// Blocks a tile wide and half a tile tall, every other row shifted half a block, lit from the top-left.
						const int offset = (ly / 8 % 2) * 8;
						const bool gap = ly % 8 == 7 || (lx + offset) % 16 == 15;
						const bool lit = ly % 8 == 0 || (lx + offset) % 16 == 0;
						color = gap ? Opaque(stone, -60) : Opaque(stone, (lit ? 18 : 0) + n * 4);
						break;
					}
					case TreeTile:
					{
						// A round canopy with a dark rim, a lit patch at its top-left and its shadow on the grass.
						const bool canopy = inside(fx, fy, 7.5f, 7.0f, 7.2f, 7.2f);
						if (!canopy && inside(fx, fy, 8.5f, 8.5f, 7.2f, 7.2f))
							color = Opaque(grass, -40);
						if (canopy)
						{
							const bool rim = !inside(fx, fy, 7.5f, 7.0f, 6.1f, 6.1f);
							const bool lit = inside(fx, fy, 5.0f, 4.5f, 2.45f, 2.45f);
							const bool clump = (lx / 3 + ly / 3) % 2 == 0 && n > 1;
							color = rim ? Opaque(leaf, -34) : Opaque(leaf, lit ? 30 : (clump ? 10 : 0));
						}
						break;
					}
					case BushTile:
					{
						const bool round = inside(fx, fy, 7.5f, 9.5f, 5.5f, 5.5f);
						if (!round && inside(fx, fy, 7.5f, 10.7f, 5.5f, 5.5f))
							color = Opaque(grass, -35);
						if (round)
						{
							const bool rim = !inside(fx, fy, 7.5f, 9.5f, 4.4f, 4.4f);
							color = rim ? Opaque(bush, -40) : Opaque(bush, fx < 6.5f && fy < 8.5f ? 22 : 0);
							const bool berry = (lx == 6 && ly == 8) || (lx == 9 && ly == 10) || (lx == 5 && ly == 11) || (lx == 10 && ly == 7);
							if (!rim && berry)
								color = { 210, 50, 70, 255 };
						}
						break;
					}
					case BoulderTile:
					{
						const bool round = inside(fx, fy, 7.5f, 10.0f, 6.0f, 4.6f);
						if (!round && inside(fx, fy, 7.5f, 11.0f, 6.0f, 4.6f))
							color = Opaque(grass, -35);
						if (round)
						{
							const float dx = (fx - 7.5f) / 6.0f, dy = (fy - 10.0f) / 4.6f;
							const bool rim = dx * dx + dy * dy > 0.72f;
							color = rim ? Opaque(boulder, -60) : Opaque(boulder, dx < -0.2f && dy < -0.2f ? 30 : (dy > 0.35f ? -14 : n * 4));
						}
						break;
					}
					default:
					{
						if (tile < WaterTerrainTiles || tile >= WaterTerrainTiles + 16)
							break;
						// Water: a shore of sand, then a darker wet band and pale shallows, on the sides that don't
						// join more water, with the outer corners rounded off onto the grass.
						const int joins = tile - WaterTerrainTiles;
						const bool openN = !(joins & 1), openE = !(joins & 2), openS = !(joins & 4), openW = !(joins & 8);
						int edge = 99;
						if (openN) edge = std::min(edge, ly);
						if (openS) edge = std::min(edge, 15 - ly);
						if (openW) edge = std::min(edge, lx);
						if (openE) edge = std::min(edge, 15 - lx);
						const bool corner = (openN && openW && lx + ly < 2) || (openN && openE && 15 - lx + ly < 2)
							|| (openS && openW && lx + 15 - ly < 2) || (openS && openE && 30 - lx - ly < 2);
						if (corner)
							break;
						if (edge == 0)
							color = Opaque(sand, n * 4 - 4);
						else if (edge == 1)
							color = Opaque(sand, -30);
						else if (edge == 2)
							color = Opaque(water, 46);
						else
						{
							const bool wave = ly % 5 == 0 && (lx + (ly / 5) * 5) % 8 <= 2;
							color = Opaque(water, wave ? 28 : n * 3);
						}
						break;
					}
				}
				SetPixel(image, x, y, color);
			}
		}
		return image;
	}

	TileSet MakeTopDownTileSet(const std::string& texturePath)
	{
		TileSet tiles;
		tiles.SetTexturePath(texturePath);
		for (int tile : { WallTile, TreeTile, BushTile, BoulderTile })
			tiles.SetCollision(tile, TileCollision::Solid);
		TileTerrain waterTerrain;
		waterTerrain.Name = "Water";
		waterTerrain.Mode = TerrainMode::Sides;
		waterTerrain.Color = { 0.26f, 0.52f, 0.82f };
		tiles.AddTerrain(waterTerrain);
		for (int joins = 0; joins < 16; joins++)
		{
			const uint8_t bits = static_cast<uint8_t>(((joins & 1) ? TerrainBits::N : 0) | ((joins & 2) ? TerrainBits::E : 0)
				| ((joins & 4) ? TerrainBits::S : 0) | ((joins & 8) ? TerrainBits::W : 0));
			tiles.SetTerrainBits(WaterTerrainTiles + joins, { 0, bits });
			tiles.SetCollision(WaterTerrainTiles + joins, TileCollision::Solid);
		}
		return tiles;
	}

	Image MakeGemSheet()
	{
		Image image = BlankImage(32, 16);
		PaintRows(image, 0, 0, c_Gem, 16);
		PaintRows(image, 16, 0, c_Gem, 16);
		// The glint: a brighter face and a four-pointed sparkle above its top-right.
		for (const glm::ivec2 pixel : { glm::ivec2(22, 4), glm::ivec2(19, 7), glm::ivec2(26, 1), glm::ivec2(25, 2), glm::ivec2(26, 2), glm::ivec2(27, 2), glm::ivec2(26, 3) })
			SetPixel(image, pixel.x, pixel.y, { 240, 255, 255, 255 });
		return image;
	}

	Image MakeKey()
	{
		Image image = BlankImage(16, 16);
		PaintRows(image, 0, 0, c_Key, 16);
		return image;
	}

	Image MakeGate()
	{
		Image image = BlankImage(16, 16);
		PaintRows(image, 0, 0, c_Gate, 16);
		return image;
	}

	Image MakeChestSheet()
	{
		Image image = BlankImage(32, 16);
		PaintRows(image, 0, 0, c_ChestClosed, 16);
		PaintRows(image, 16, 0, c_ChestOpen, 16);
		return image;
	}

	Image MakeHeart()
	{
		Image image = BlankImage(16, 16);
		PaintRows(image, 0, 0, c_Heart, 16);
		return image;
	}

	Image ScaleUp(const Image& image, int factor)
	{
		factor = std::max(factor, 1);
		Image scaled = BlankImage(static_cast<int>(image.Width) * factor, static_cast<int>(image.Height) * factor);
		for (uint32_t y = 0; y < scaled.Height; y++)
		{
			for (uint32_t x = 0; x < scaled.Width; x++)
				SetPixel(scaled, static_cast<int>(x), static_cast<int>(y), image.GetPixel(x / static_cast<uint32_t>(factor), y / static_cast<uint32_t>(factor)));
		}
		return scaled;
	}

	Image MakeBlockTiles()
	{
		Image image = BlankImage(64, 48);
		const glm::ivec3 colors[] = {
			{ 80, 210, 230 }, { 240, 206, 60 }, { 170, 90, 210 }, { 110, 200, 80 }, { 222, 70, 70 }, { 70, 112, 222 }, { 240, 150, 50 },
		};
		const glm::ivec3 well(24, 26, 40), line(34, 37, 56);
		for (int y = 0; y < 48; y++)
		{
			for (int x = 0; x < 64; x++)
			{
				const int tile = x / 16 + (y / 16) * 4, lx = x % 16, ly = y % 16;
				glm::u8vec4 color(0);
				if (tile <= LastBlockTile || tile == WallBlockTile || tile == FlashBlockTile)
				{
					// A bevelled block: lit along its top and left, shaded along its bottom and right, with a glint.
					const glm::ivec3 base = tile <= LastBlockTile ? colors[tile] : tile == WallBlockTile ? glm::ivec3(96, 100, 120) : glm::ivec3(250);
					int light = 0;
					if ((ly <= 1 && lx <= 15 - ly) || (lx <= 1 && ly <= 15 - lx))
						light = lx < 1 || ly < 1 ? 60 : 36;
					else if (ly >= 14 || lx >= 14)
						light = lx > 14 || ly > 14 ? -70 : -44;
					if ((lx == 3 && ly == 3) || (lx == 4 && ly == 3) || (lx == 3 && ly == 4))
						light = 90;
					color = Opaque(base, light);
				}
				else if (tile == GhostBlockTile || tile == EmptyBlockTile)
				{
					// The well's floor, a faint grid; the ghost (where the piece will land) adds an outline.
					color = Opaque(lx > 0 && ly > 0 ? well : line);
					if (tile == GhostBlockTile && (lx == 0 || ly == 0 || lx == 15 || ly == 15))
						color = { 200, 206, 230, 255 };
					else if (tile == GhostBlockTile && (lx == 1 || ly == 1 || lx == 14 || ly == 14))
						color = Opaque(well, 24);
				}
				SetPixel(image, x, y, color);
			}
		}
		return image;
	}

	TileSet MakeBlockTileSet(const std::string& texturePath)
	{
		TileSet tiles;
		tiles.SetTexturePath(texturePath);
		return tiles;
	}

}
