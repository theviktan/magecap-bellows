#include "bwpch.h"
#include "Bellows/Scene/Scene.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Renderer/Texture.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Text/Font.h"
#include "Bellows/UI/Accessibility.h"

#include <algorithm>
#include <filesystem>

namespace Bellows {

	namespace {

		constexpr const char* c_FaceNames[3][2] = { { "Bold", nullptr }, { "Italic", "Oblique" }, { "BoldItalic", "BoldOblique" } };

		// A face of a font found beside it by name: Lato-Regular.ttf's Lato-Bold.ttf, Lato.ttf's
		// Lato-Italic.ttf. Empty when there's none.
		std::string FindFaceBeside(const std::string& regular, RichFontFace face)
		{
			const std::filesystem::path path(regular);
			const std::string stem = path.stem().string();
			const std::string extension = path.extension().string();
			const std::string folder = path.has_parent_path() ? path.parent_path().generic_string() + "/" : std::string();
			for (const char* name : c_FaceNames[static_cast<size_t>(face) - 1])
			{
				if (!name)
					continue;
				std::vector<std::string> stems;
				if (const size_t at = stem.find("Regular"); at != std::string::npos)
					stems.push_back(stem.substr(0, at) + name + stem.substr(at + 7));
				for (const char* joint : { "-", "_", "" })
					stems.push_back(stem + joint + name);
				for (const std::string& candidate : stems)
				{
					const std::string candidatePath = folder + candidate + extension;
					if (candidatePath != regular && AssetManager::Exists(candidatePath))
						return candidatePath;
				}
			}
			return {};
		}

		// The font file a face of a family uses: the one named for it, one found beside the regular
		// face, Inter's for the built-in font, or (empty optional) none.
		std::optional<std::string> FacePath(const std::string& regular, RichFontFace face, const std::string& named)
		{
			if (face == RichFontFace::Regular)
				return regular;
			if (!named.empty())
				return named;
			if (regular.empty())
				return AssetManager::GetBuiltinFontFaces()[static_cast<size_t>(face) - 1];
			std::string found = FindFaceBeside(regular, face);
			if (found.empty())
				return std::nullopt;
			return found;
		}

		uint64_t Combine(uint64_t key, uint64_t value)
		{
			return key ^ (value + 0x9E3779B97F4A7C15ull + (key << 6) + (key >> 2));
		}

		// The rich text a Text shows: its tags read when Rich is on, otherwise its words as they are.
		void EnsureRichText(TextComponent& text)
		{
			// Rich on and off go in as 0x20 and 0x10, not 2 and 1: Combine adds the value, so values one apart can come
			// out differing only in the lowest bit, which the final '| 1' (never 0: 0 means 'not built') overwrites.
			const uint64_t key = Combine(std::hash<std::string>()(text.Text), text.Rich ? 0x20u : 0x10u) | 1u;
			if (key == text.RuntimeRichKey)
				return;
			text.RuntimeRichKey = key;
			text.RuntimeRichFontsKey = 0;
			if (text.Rich)
			{
				text.RuntimeRich = ParseRichText(text.Text);
				return;
			}
			RichText plain;
			plain.Styles.push_back(RichTextStyle {});
			size_t offset = 0;
			while (offset < text.Text.size())
			{
				const uint32_t codepoint = DecodeUtf8(text.Text, offset);
				if (codepoint == '\r')
					continue;
				AppendUtf8(plain.Plain, codepoint);
				plain.CharacterStyles.push_back(0);
			}
			text.RuntimeRich = std::move(plain);
		}

		// Loads the fonts a rich text's families use, once per change of its fonts.
		void EnsureRichFonts(TextComponent& text)
		{
			const std::string& regular = text.GetDrawnFontPath();
			uint64_t key = std::hash<std::string>()(regular);
			for (const std::string* path : { &text.BoldFontPath, &text.ItalicFontPath, &text.BoldItalicFontPath })
				key = Combine(key, std::hash<std::string>()(*path));
			for (const std::string& family : text.RuntimeRich.Fonts)
				key = Combine(key, std::hash<std::string>()(family));
			key |= 1u;
			if (key == text.RuntimeRichFontsKey)
				return;
			text.RuntimeRichFontsKey = key;
			text.RuntimeRichFonts.assign((text.RuntimeRich.Fonts.size() + 1) * 4, nullptr);
			for (size_t family = 0; family <= text.RuntimeRich.Fonts.size(); family++)
			{
				const bool own = family == 0;
				const std::string& familyRegular = own ? regular : text.RuntimeRich.Fonts[family - 1];
				const std::string* named[4] = { nullptr, &text.BoldFontPath, &text.ItalicFontPath, &text.BoldItalicFontPath };
				Ref<Font> faces[4];
				for (int face = 0; face < 4; face++)
				{
					const std::string none;
					const std::optional<std::string> path = FacePath(familyRegular, static_cast<RichFontFace>(face),
						own && named[face] ? *named[face] : none);
					if (path)
						faces[face] = AssetManager::GetFont(*path);
				}
				// A family without a face falls back to the nearest one it has: bold italic to bold, then
				// italic, then regular.
				if (!faces[3])
					faces[3] = faces[1] ? faces[1] : faces[2];
				for (int face = 1; face < 4; face++)
				{
					if (!faces[face])
						faces[face] = faces[0];
				}
				for (int face = 0; face < 4; face++)
					text.RuntimeRichFonts[family * 4 + static_cast<size_t>(face)] = faces[face];
			}
		}

		const Font* RichFont(const TextComponent& text, int family, RichFontFace face)
		{
			const size_t index = static_cast<size_t>(family + 1) * 4 + static_cast<size_t>(face);
			return index < text.RuntimeRichFonts.size() ? text.RuntimeRichFonts[index].get() : nullptr;
		}

		const Ref<Font>& RichFontRef(const TextComponent& text, int family, RichFontFace face)
		{
			static const Ref<Font> c_None;
			const size_t index = static_cast<size_t>(family + 1) * 4 + static_cast<size_t>(face);
			return index < text.RuntimeRichFonts.size() ? text.RuntimeRichFonts[index] : c_None;
		}

		// What's drawn this moment: glyph batches by font, their shadows, and filled or pictured rectangles.
		struct RichDrawList
		{
			struct Batch
			{
				int Family = -1;
				RichFontFace Face = RichFontFace::Regular;
				TextLayout Layout;
			};
			struct Rect
			{
				glm::vec2 Min { 0.0f }, Max { 0.0f };
				glm::vec4 Color { 1.0f };
				int Image = -1;			// An index into the text's images; -1 for a plain color
			};
			std::vector<Batch> Shadows;
			std::vector<Rect> Rects;
			std::vector<Batch> Glyphs;
		};

		TextLayout& BatchFor(std::vector<RichDrawList::Batch>& batches, int family, RichFontFace face)
		{
			for (RichDrawList::Batch& batch : batches)
			{
				if (batch.Family == family && batch.Face == face)
					return batch.Layout;
			}
			batches.push_back({ family, face, {} });
			return batches.back().Layout;
		}

		RichDrawList BuildRichDrawList(const TextComponent& text, const glm::vec4& baseColor, float time)
		{
			RichDrawList list;
			const RichText& rich = text.RuntimeRich;
			const RichTextLayout& layout = text.RuntimeRichLayout;
			for (const RichTextGlyph& glyph : layout.Glyphs)
			{
				const RichTextCharacterLook look = GetRichTextCharacterLook(rich, glyph, baseColor, time, text.VisibleCharacters,
					Accessibility::Get().ReduceMotion);
				if (!look.Visible || look.Color.a <= 0.0f)
					continue;
				const RichTextStyle& style = rich.Styles[glyph.Style < rich.Styles.size() ? glyph.Style : 0];
				if (style.Image >= 0 && static_cast<size_t>(style.Image) < rich.Images.size())
				{
					list.Rects.push_back({ glyph.Quad.Min + look.Offset, glyph.Quad.Max + look.Offset, look.Color, style.Image });
					continue;
				}
				TextGlyphQuad quad = glyph.Quad;
				quad.Min += look.Offset;
				quad.Max += look.Offset;
				quad.Color = look.Color;
				if (style.HasOutline)
				{
					quad.OutlineWidth = style.OutlineWidth;
					quad.OutlineColor = style.OutlineColor;
				}
				if (style.Shadow)
				{
					TextGlyphQuad shadow = quad;
					const glm::vec2 offset = style.ShadowOffset * glyph.Size;
					shadow.Min += offset;
					shadow.Max += offset;
					shadow.Color = glm::vec4(glm::vec3(style.ShadowColor), style.ShadowColor.a * look.Color.a);
					shadow.OutlineColor = shadow.Color;
					shadow.OutlineWidth = style.HasOutline ? style.OutlineWidth : std::max(text.OutlineWidth, 0.0f);
					BatchFor(list.Shadows, glyph.Family, glyph.Face).Quads.push_back(shadow);
				}
				BatchFor(list.Glyphs, glyph.Family, glyph.Face).Quads.push_back(quad);
			}

			// Underlines and strikethroughs, cut where letters typed in so far end.
			for (const RichTextBar& bar : layout.Bars)
			{
				if (text.VisibleCharacters >= 0 && bar.FirstCharacter >= static_cast<uint32_t>(text.VisibleCharacters))
					continue;
				glm::vec2 max = bar.Max;
				if (text.VisibleCharacters >= 0 && bar.LastCharacter >= static_cast<uint32_t>(text.VisibleCharacters))
				{
					for (const RichTextGlyph& glyph : layout.Glyphs)
					{
						if (glyph.Character >= static_cast<uint32_t>(text.VisibleCharacters) && glyph.Character <= bar.LastCharacter
							&& glyph.Quad.Min.x > bar.Min.x)
							max.x = std::min(max.x, glyph.Quad.Min.x);
					}
				}
				const RichTextStyle& style = rich.Styles[bar.Style < rich.Styles.size() ? bar.Style : 0];
				// Bars fade with the text, as its colored letters do.
				const glm::vec4 color = style.HasColor ? glm::vec4(glm::vec3(style.Color), style.Color.a * baseColor.a) : baseColor;
				list.Rects.push_back({ bar.Min, max, color, -1 });
			}
			return list;
		}

		// Cuts a rectangle (and the part of its picture) to a clip rectangle; false when nothing is left.
		bool ClipRect(glm::vec2& min, glm::vec2& max, glm::vec4& uv, const glm::vec4* clip)
		{
			if (!clip)
				return min.x < max.x && min.y < max.y;
			const glm::vec2 clippedMin = glm::max(min, glm::vec2(clip->x, clip->y));
			const glm::vec2 clippedMax = glm::min(max, glm::vec2(clip->z, clip->w));
			if (clippedMin.x >= clippedMax.x || clippedMin.y >= clippedMax.y)
				return false;
			const glm::vec2 size = max - min;
			const glm::vec2 uvMin(uv.x, uv.y), uvSize(uv.z - uv.x, uv.w - uv.y);
			const glm::vec2 newMin = uvMin + (clippedMin - min) / size * uvSize;
			const glm::vec2 newMax = uvMin + (clippedMax - min) / size * uvSize;
			uv = glm::vec4(newMin, newMax);
			min = clippedMin;
			max = clippedMax;
			return true;
		}

		// Screen text is laid out at its canvas's scale: the factor from its own units to the layout's.
		float UnitScale(const TextComponent& text, const TextLayoutSettings& settings)
		{
			const float own = text.GetDrawnSize();
			return own > 0.0f ? settings.Size / own : 1.0f;
		}

		// Loads a text's pictures once each time its words change, so a missing file isn't looked for every frame.
		void EnsureRichImages(TextComponent& text)
		{
			if (text.RuntimeRichImagesKey == text.RuntimeRichKey)
				return;
			text.RuntimeRichImagesKey = text.RuntimeRichKey;
			text.RuntimeRichImages.clear();
			for (const RichTextImage& image : text.RuntimeRich.Images)
				text.RuntimeRichImages.push_back(AssetManager::GetTexture(image.Path, TextureColorSpace::Linear));
		}

		Ref<Texture2D> RichImage(const TextComponent& text, int image)
		{
			return image >= 0 && static_cast<size_t>(image) < text.RuntimeRichImages.size() ? text.RuntimeRichImages[static_cast<size_t>(image)] : nullptr;
		}

		RichImageAspect ImageAspectOf(const TextComponent& text)
		{
			return [&text](int image)
			{
				const Ref<Texture2D> texture = RichImage(text, image);
				if (!texture || texture->GetHeight() == 0)
					return 0.0f;
				return static_cast<float>(texture->GetWidth()) / static_cast<float>(texture->GetHeight());
			};
		}

	}

	const RichTextLayout* Scene::LayoutRichTextComponent(TextComponent& text, const TextLayoutSettings& settings)
	{
		EnsureRichText(text);
		EnsureRichFonts(text);
		if (!RichFont(text, -1, RichFontFace::Regular))
			return nullptr;

		EnsureRichImages(text);
		uint64_t key = text.RuntimeRichKey;
		key = Combine(key, text.RuntimeRichFontsKey);
		// The unit scale too: size 20 on a canvas scaled 2 and size 40 unscaled lay out [size=N] differently.
		for (float value : { settings.Size, settings.BoxSize.x, settings.BoxSize.y, settings.LineSpacing, UnitScale(text, settings) })
			key = Combine(key, std::hash<float>()(value));
		key = Combine(key, (static_cast<uint64_t>(settings.Alignment) << 24) | (static_cast<uint64_t>(settings.VerticalAlignment) << 16)
			| (static_cast<uint64_t>(settings.Overflow) << 8) | (settings.Wrap ? 0x10u : 0u));
		key |= 1u;
		if (key != text.RuntimeLayoutKey)
		{
			const RichFontLookup fonts = [&text](int family, RichFontFace face) { return RichFont(text, family, face); };
			text.RuntimeRichLayout = LayoutRichText(text.RuntimeRich, fonts, settings, ImageAspectOf(text), UnitScale(text, settings));
			// The plain layout's place is kept for code that sizes boxes and finds lines.
			text.RuntimeLayout = TextLayout {};
			text.RuntimeLayout.Lines = text.RuntimeRichLayout.Lines;
			text.RuntimeLayout.Size = text.RuntimeRichLayout.Size;
			text.RuntimeLayout.Truncated = text.RuntimeRichLayout.Truncated;
			text.RuntimeLayoutKey = key;
		}
		return &text.RuntimeRichLayout;
	}

	glm::vec2 Scene::MeasureRichTextComponent(TextComponent& text, const TextLayoutSettings& settings)
	{
		EnsureRichText(text);
		EnsureRichFonts(text);
		if (!RichFont(text, -1, RichFontFace::Regular))
			return glm::vec2(0.0f);
		const RichFontLookup fonts = [&text](int family, RichFontFace face) { return RichFont(text, family, face); };
		EnsureRichImages(text);
		return LayoutRichText(text.RuntimeRich, fonts, settings, ImageAspectOf(text), UnitScale(text, settings)).Size;
	}

	size_t Scene::GetTextCharacterCount(TextComponent& text)
	{
		EnsureRichText(text);
		return text.RuntimeRich.CharacterCount();
	}

	void Scene::SubmitRichTextUI(SceneRenderer& renderer, const TextComponent& text, const glm::vec2& origin, const glm::vec4& baseColor,
		uint32_t entityID, const glm::vec4* clip)
	{
		const RichDrawList list = BuildRichDrawList(text, baseColor, static_cast<float>(m_TileClock));
		TextStyle style;
		style.Color = glm::vec4(1.0f);
		style.OutlineColor = text.OutlineColor;
		style.OutlineWidth = text.OutlineWidth;
		for (const RichDrawList::Batch& batch : list.Shadows)
			renderer.SubmitUIText(RichFontRef(text, batch.Family, batch.Face), batch.Layout, origin, style, entityID, clip);
		for (const RichDrawList::Rect& rect : list.Rects)
		{
			UIRectStyle rectStyle;
			rectStyle.Color = rect.Color;
			const Ref<Texture2D> texture = RichImage(text, rect.Image);
			if (rect.Image >= 0 && !texture)
				continue;
			glm::vec2 min = origin + rect.Min, max = origin + rect.Max;
			// Bars are a share of the text's size; on screen they stay at least a pixel tall to stay visible.
			if (rect.Image < 0 && max.y - min.y < 1.0f)
			{
				const float middle = (min.y + max.y) * 0.5f;
				min.y = middle - 0.5f;
				max.y = middle + 0.5f;
			}
			renderer.SubmitUIRect(min, max, rectStyle, texture, entityID, clip);
		}
		for (const RichDrawList::Batch& batch : list.Glyphs)
			renderer.SubmitUIText(RichFontRef(text, batch.Family, batch.Face), batch.Layout, origin, style, entityID, clip);
	}

	void Scene::SubmitRichTextWorld(SceneRenderer& renderer, const TextComponent& text, const glm::mat4& layoutToWorld, uint32_t entityID,
		const glm::vec4* clip)
	{
		const RichDrawList list = BuildRichDrawList(text, text.Color, static_cast<float>(m_TileClock));
		TextStyle style;
		style.Color = glm::vec4(1.0f);
		style.OutlineColor = text.OutlineColor;
		style.OutlineWidth = text.OutlineWidth;
		for (const RichDrawList::Batch& batch : list.Shadows)
			renderer.SubmitText(RichFontRef(text, batch.Family, batch.Face), batch.Layout, layoutToWorld, style, entityID, clip);
		// Pictures and bars are sprites in the text's plane.
		for (const RichDrawList::Rect& rect : list.Rects)
		{
			glm::vec2 min = rect.Min, max = rect.Max;
			glm::vec4 uv(0.0f, 0.0f, 1.0f, 1.0f);
			if (!ClipRect(min, max, uv, clip))
				continue;
			const Ref<Texture2D> texture = RichImage(text, rect.Image);
			if (rect.Image >= 0 && !texture)
				continue;
			const auto corner = [&](float x, float y, float u, float v)
			{
				SpriteVertex vertex;
				vertex.Position = glm::vec3(layoutToWorld * glm::vec4(x, y, 0.0f, 1.0f));
				vertex.TexCoord = glm::vec2(u, v);
				vertex.Color = rect.Color;
				vertex.EntityID = entityID;
				return vertex;
			};
			const SpriteVertex a = corner(min.x, min.y, uv.x, uv.y), b = corner(max.x, min.y, uv.z, uv.y);
			const SpriteVertex c = corner(max.x, max.y, uv.z, uv.w), d = corner(min.x, max.y, uv.x, uv.w);
			const SpriteVertex vertices[6] = { a, b, c, a, c, d };
			renderer.SubmitSprites(vertices, 6, texture, TextureFilter::Linear, 0, 0);
		}
		for (const RichDrawList::Batch& batch : list.Glyphs)
			renderer.SubmitText(RichFontRef(text, batch.Family, batch.Face), batch.Layout, layoutToWorld, style, entityID, clip);
	}

	int Scene::FindRichTextLink(const TextComponent& text, const glm::vec2& point)
	{
		if (!text.Rich)
			return -1;
		for (const RichTextLinkArea& area : text.RuntimeRichLayout.LinkAreas)
		{
			// A link still to be typed out isn't there to click.
			if (text.VisibleCharacters >= 0 && area.FirstCharacter >= static_cast<uint32_t>(text.VisibleCharacters))
				continue;
			if (point.x >= area.Min.x && point.x <= area.Max.x && point.y >= area.Min.y && point.y <= area.Max.y)
				return area.Link;
		}
		return -1;
	}

	void Scene::UpdateTypingTexts(float seconds)
	{
		// A Text with a typing speed shows a character more every 1/speed seconds, from where its
		// VisibleCharacters is, until all show; then VisibleCharacters is -1 and it says 'typed'.
		std::vector<entt::entity> finished;
		for (auto [handle, text] : m_Registry.view<TextComponent>(entt::exclude<InactiveComponent>).each())
		{
			if (text.TypingSpeed <= 0.0f || text.VisibleCharacters < 0)
				continue;
			if (static_cast<int>(std::floor(text.RuntimeTyped)) != text.VisibleCharacters)
				text.RuntimeTyped = static_cast<float>(text.VisibleCharacters);
			const size_t count = GetTextCharacterCount(text);
			text.RuntimeTyped += text.TypingSpeed * std::max(seconds, 0.0f);
			if (text.RuntimeTyped >= static_cast<float>(count))
			{
				text.VisibleCharacters = -1;
				text.RuntimeTyped = 0.0f;
				finished.push_back(handle);
				continue;
			}
			text.VisibleCharacters = static_cast<int>(std::floor(text.RuntimeTyped));
		}
		for (entt::entity handle : finished)
		{
			Entity entity(handle, this);
			Scripting::EmitScriptEventFrom(Scripting::ScriptEntity(entity), "typed", { Scripting::ScriptValue(Scripting::ScriptEntity(entity)) });
		}
	}

}
