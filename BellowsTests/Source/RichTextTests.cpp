#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Core/Platform.h"
#include "Bellows/Text/Font.h"
#include "Bellows/Text/RichText.h"
#include "Bellows/Text/TextLayout.h"

#include <glm/gtc/epsilon.hpp>

#include <chrono>

#include <map>
#include <string>

using namespace Bellows;

namespace {

	const Ref<Font>& Face(const char* file)
	{
		static std::map<std::string, Ref<Font>> fonts;
		Ref<Font>& font = fonts[file];
		if (!font)
			font = Font::LoadFromFile(Platform::GetExecutableDirectory() / "Resources" / "Fonts" / "Inter" / file);
		REQUIRE(font);
		return font;
	}

	// Inter's four faces as the text's own family; [font=...] families have none.
	const Font* InterFamily(int family, RichFontFace face)
	{
		if (family != -1)
			return nullptr;
		static const char* const c_Files[] = { "Inter-Regular.ttf", "Inter-Bold.ttf", "Inter-Italic.ttf", "Inter-BoldItalic.ttf" };
		return Face(c_Files[static_cast<size_t>(face)]).get();
	}

	TextLayoutSettings Settings(float size = 32.0f, float boxWidth = 0.0f, float boxHeight = 0.0f)
	{
		TextLayoutSettings settings;
		settings.Size = size;
		settings.BoxSize = glm::vec2(boxWidth, boxHeight);
		settings.Alignment = TextAlignment::Left;
		settings.VerticalAlignment = TextVerticalAlignment::Top;
		return settings;
	}

	const RichTextStyle& StyleAt(const RichText& text, size_t character)
	{
		return text.Styles[text.CharacterStyles[character]];
	}

}

TEST_CASE("Rich text tags read into plain text and each character's look")
{
	const RichText text = ParseRichText("Plain [b]bold [i]both[/i][/b] [color=#FF000080]red[/color] [u]under[/u][s]struck[/s]");
	CHECK(text.Plain == "Plain bold both red understruck");
	REQUIRE(text.CharacterCount() == text.Plain.size());
	CHECK_FALSE(StyleAt(text, 0).Bold);
	CHECK(StyleAt(text, 6).Bold);
	CHECK_FALSE(StyleAt(text, 6).Italic);
	CHECK(StyleAt(text, 11).Bold);
	CHECK(StyleAt(text, 11).Italic);
	const RichTextStyle& red = StyleAt(text, 16);
	CHECK(red.HasColor);
	CHECK(glm::all(glm::epsilonEqual(red.Color, glm::vec4(1.0f, 0.0f, 0.0f, 128.0f / 255.0f), 1e-3f)));
	CHECK(StyleAt(text, 20).Underline);
	CHECK(StyleAt(text, 25).Strikethrough);
	CHECK_FALSE(StyleAt(text, 25).Underline);
	// Characters that look the same share one style.
	CHECK(text.CharacterStyles[0] == text.CharacterStyles[5]);
	CHECK(text.CharacterStyles[0] == 0);

	SUBCASE("Brackets that aren't tags, or tags with values that can't be read, show as written")
	{
		CHECK(ParseRichText("[lb]b[rb] and [nope]x[/nope], [size=big]y[/size], [b x=1]z[/b], 3 [ 4").Plain
			== "[b] and [nope]x[/nope], [size=big]y[/size], [b x=1]z[/b], 3 [ 4");
		CHECK(ParseRichText("[color=notacolor]a").Plain == "[color=notacolor]a");
		// A closing tag with nothing open is shown too.
		CHECK(ParseRichText("a[/b]").Plain == "a[/b]");
		CHECK(StripRichText("[b]Hi[/b] [img]Icons/Coin.png[/img]there") == "Hi there");
	}
	SUBCASE("A closing tag ends the latest open tag of its name and everything opened after it")
	{
		const RichText nested = ParseRichText("[b]a[i]b[/b]c");
		CHECK(nested.Plain == "abc");
		CHECK(StyleAt(nested, 1).Italic);
		CHECK_FALSE(StyleAt(nested, 2).Bold);
		CHECK_FALSE(StyleAt(nested, 2).Italic);
	}
	SUBCASE("Sizes, fonts, outlines and shadows")
	{
		const RichText styled = ParseRichText("[size=48]a[/size][size=150%]b[/size][font=Fonts/Lato.ttf]c[/font]"
			"[outline_size=1]d[/outline_size][outline_color=blue]e[/outline_color][shadow color=#00000080 x=2 y=3]f[/shadow]");
		CHECK(styled.Plain == "abcdef");
		CHECK(StyleAt(styled, 0).Size == 48.0f);
		CHECK(StyleAt(styled, 1).Size == 0.0f);
		CHECK(StyleAt(styled, 1).SizeScale == doctest::Approx(1.5f));
		REQUIRE(styled.Fonts.size() == 1);
		CHECK(styled.Fonts[0] == "Fonts/Lato.ttf");
		CHECK(StyleAt(styled, 2).Font == 0);
		CHECK(StyleAt(styled, 3).HasOutline);
		CHECK(StyleAt(styled, 3).OutlineWidth == doctest::Approx(1.0f / 16.0f));
		// Outlines stop at 0.08 em, where the font's distance field still reaches.
		const RichText wide = ParseRichText("[outline_size=9]a");
		CHECK(StyleAt(wide, 0).OutlineWidth == doctest::Approx(0.08f));
		CHECK(StyleAt(styled, 4).OutlineColor == glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
		const RichTextStyle& shadow = StyleAt(styled, 5);
		CHECK(shadow.Shadow);
		CHECK(shadow.ShadowOffset.x == doctest::Approx(2.0f / 16.0f));
		CHECK(shadow.ShadowOffset.y == doctest::Approx(3.0f / 16.0f));
		CHECK(shadow.ShadowColor.a == doctest::Approx(128.0f / 255.0f).epsilon(0.01));
	}
	SUBCASE("Links, with a target or their own words, are underlined")
	{
		const RichText links = ParseRichText("[url=shop]Visit[/url] or [url]https://magecapgames.com[/url]");
		REQUIRE(links.Links.size() == 2);
		CHECK(links.Links[0] == "shop");
		CHECK(links.Links[1] == "https://magecapgames.com");
		CHECK(StyleAt(links, 0).Link == 0);
		CHECK(StyleAt(links, 0).Underline);
		CHECK(StyleAt(links, 6).Link == -1);
		CHECK(StyleAt(links, 9).Link == 1);
	}
	SUBCASE("Images are one character")
	{
		const RichText images = ParseRichText("Gold [img=24x0]Icons/Coin.png[/img] and [img width=10 height=20 color=red]Icons/Gem.png[/img]");
		REQUIRE(images.Images.size() == 2);
		CHECK(images.Images[0].Path == "Icons/Coin.png");
		CHECK(images.Images[0].Size == glm::vec2(24.0f, 0.0f));
		CHECK(images.Images[1].Size == glm::vec2(10.0f, 20.0f));
		CHECK(images.Images[1].Color == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
		CHECK(images.CharacterCount() == 12);
		CHECK(StyleAt(images, 5).Image == 0);
		CHECK(StyleAt(images, 11).Image == 1);
		CHECK(ParseRichText("[img]no end").Plain == "[img]no end");
	}
	SUBCASE("Effects take Godot's settings and defaults")
	{
		const RichText effects = ParseRichText("[wave amp=20]a[/wave][shake]b[/shake][rainbow freq=2 sat=1]c[/rainbow]"
			"[pulse color=#ff000080 freq=3]d[/pulse]xy[fade start=1 length=4]e[/fade][tornado radius=5]f[/tornado]");
		CHECK(effects.Plain == "abcdxyef");
		CHECK(StyleAt(effects, 0).HasEffect(RichTextEffect::Wave));
		CHECK(StyleAt(effects, 0).EffectValues[0] == glm::vec3(20.0f, 5.0f, 0.0f));
		CHECK(StyleAt(effects, 1).EffectValues[1] == glm::vec3(20.0f, 5.0f, 0.0f));
		CHECK(StyleAt(effects, 2).EffectValues[2] == glm::vec3(2.0f, 1.0f, 0.8f));
		CHECK(StyleAt(effects, 3).PulseColor.r == 1.0f);
		// A fade counts from where its tag starts: 'e' is character 6.
		CHECK(StyleAt(effects, 6).EffectValues[4] == glm::vec3(7.0f, 4.0f, 0.0f));
		CHECK(StyleAt(effects, 7).HasEffect(RichTextEffect::Tornado));
		CHECK(ParseRichText("[wave amp=1 speed=2]a[/wave]").Plain == "[wave amp=1 speed=2]a[/wave]");
		CHECK(ParseRichText("[wave=3]a").Plain == "[wave=3]a");
	}
}

TEST_CASE("Rich text colors read names and hex in Godot's forms")
{
	glm::vec4 color(0.0f);
	CHECK(ParseRichTextColor("red", color));
	CHECK(color == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
	CHECK(ParseRichTextColor("Gold", color));
	CHECK(ParseRichTextColor("#0F08", color));
	CHECK(glm::all(glm::epsilonEqual(color, glm::vec4(0.0f, 1.0f, 0.0f, 136.0f / 255.0f), 1e-3f)));
	CHECK(ParseRichTextColor("#336699", color));
	CHECK_FALSE(ParseRichTextColor("#12345", color));
	CHECK_FALSE(ParseRichTextColor("reddish", color));
	CHECK_FALSE(ParseRichTextColor("#GGGGGG", color));
}

TEST_CASE("Rich text lays out in each run's own face and size, like plain text when it has no tags")
{
	const std::string words = "Gold and silver coins";
	const TextLayout plain = LayoutText(*InterFamily(-1, RichFontFace::Regular), words, Settings());
	const RichTextLayout same = LayoutRichText(ParseRichText(words), InterFamily, Settings());
	REQUIRE(same.Glyphs.size() == plain.Quads.size());
	CHECK(same.Size.x == doctest::Approx(plain.Size.x));
	CHECK(same.Size.y == doctest::Approx(plain.Size.y));
	for (size_t i = 0; i < plain.Quads.size(); i++)
	{
		CHECK(same.Glyphs[i].Quad.Min.x == doctest::Approx(plain.Quads[i].Min.x));
		CHECK(same.Glyphs[i].Quad.Min.y == doctest::Approx(plain.Quads[i].Min.y));
	}

	SUBCASE("Bold is drawn from the bold face, and is wider")
	{
		const RichTextLayout bold = LayoutRichText(ParseRichText("[b]" + words + "[/b]"), InterFamily, Settings());
		CHECK(bold.Glyphs[0].Face == RichFontFace::Bold);
		CHECK(bold.Size.x > plain.Size.x);
		const RichTextLayout italic = LayoutRichText(ParseRichText("[i]Gold[/i]"), InterFamily, Settings());
		CHECK(italic.Glyphs[0].Face == RichFontFace::Italic);
		// Italic letters lean: the top of the G reaches further right than in the upright face.
		CHECK(italic.Glyphs[0].Quad.Max.x > same.Glyphs[0].Quad.Max.x);
	}
	SUBCASE("A larger run makes its line taller, and sits on the same baseline")
	{
		const RichTextLayout mixed = LayoutRichText(ParseRichText("ab[size=64]C[/size]d"), InterFamily, Settings(32.0f));
		REQUIRE(mixed.Lines.size() == 1);
		CHECK(mixed.Size.y > plain.Size.y * 1.5f);
		CHECK(mixed.Glyphs[2].Size == 64.0f);
		CHECK(mixed.Glyphs[2].Baseline == mixed.Glyphs[0].Baseline);
		CHECK(mixed.Glyphs[2].Quad.Max.y - mixed.Glyphs[2].Quad.Min.y > (mixed.Glyphs[0].Quad.Max.y - mixed.Glyphs[0].Quad.Min.y) * 1.5f);
		// [size=50%] of the text's own size.
		const RichTextLayout half = LayoutRichText(ParseRichText("[size=50%]a[/size]"), InterFamily, Settings(32.0f));
		CHECK(half.Glyphs[0].Size == doctest::Approx(16.0f));
		// The text's own units grow with a canvas's scale.
		const RichTextLayout scaled = LayoutRichText(ParseRichText("[size=20]a[/size]"), InterFamily, Settings(64.0f), {}, 2.0f);
		CHECK(scaled.Glyphs[0].Size == doctest::Approx(40.0f));
	}
	SUBCASE("Wrapping, alignment and the ellipsis work as for plain text")
	{
		const std::string longer = "The quick brown fox jumps over the lazy dog again";
		const TextLayout plainWrapped = LayoutText(*InterFamily(-1, RichFontFace::Regular), longer, Settings(32.0f, 300.0f));
		const RichTextLayout wrapped = LayoutRichText(ParseRichText("The [b]quick[/b] brown fox jumps over the lazy dog again"), InterFamily,
			Settings(32.0f, 300.0f));
		CHECK(wrapped.Lines.size() >= plainWrapped.Lines.size());
		for (const TextLine& line : wrapped.Lines)
			CHECK(line.Width <= 300.0f + 1e-3f);
		TextLayoutSettings centered = Settings(32.0f, 600.0f);
		centered.Alignment = TextAlignment::Center;
		const RichTextLayout middle = LayoutRichText(ParseRichText("[b]Hi[/b]"), InterFamily, centered);
		CHECK(middle.Lines[0].Left == doctest::Approx((600.0f - middle.Lines[0].Width) * 0.5f));
		TextLayoutSettings cut = Settings(32.0f, 120.0f, 40.0f);
		cut.Overflow = TextOverflow::Ellipsis;
		const RichTextLayout ended = LayoutRichText(ParseRichText(longer), InterFamily, cut);
		CHECK(ended.Truncated);
		REQUIRE(ended.Lines.size() == 1);
		CHECK(ended.Lines[0].Width <= 120.0f + 1e-3f);
	}
	SUBCASE("Underlines, strikethroughs and links become bars and areas along their runs")
	{
		const RichTextLayout bars = LayoutRichText(ParseRichText("a [u]under line[/u] [s]x[/s] [url=go]link[/url] "), InterFamily, Settings());
		// The underline, the strikethrough, and the link's own underline.
		REQUIRE(bars.Bars.size() == 3);
		CHECK(bars.Bars[0].Min.y > bars.Glyphs[0].Baseline);
		CHECK(bars.Bars[1].Max.y < bars.Glyphs[0].Baseline);
		// The underline runs under its words and the space between them, from 'u' to 'e'.
		CHECK(bars.Bars[0].FirstCharacter == 2);
		CHECK(bars.Bars[0].LastCharacter == 11);
		REQUIRE(bars.LinkAreas.size() == 1);
		const RichTextLinkArea& area = bars.LinkAreas[0];
		CHECK(area.Link == 0);
		CHECK(area.Max.x > area.Min.x);
		CHECK(area.Max.y > area.Min.y);
		// Nothing after the link ("link " ends with a space) is in its area.
		CHECK(area.Max.x <= bars.Size.x + 1e-3f);
	}
	SUBCASE("An image takes its picture's shape at the text's height, or its own size")
	{
		const RichTextLayout image = LayoutRichText(ParseRichText("a[img]Coin.png[/img]b[img=10x20]Gem.png[/img]"), InterFamily, Settings(32.0f),
			[](int index) { return index == 0 ? 2.0f : 0.0f; });
		REQUIRE(image.Glyphs.size() == 4);
		const TextGlyphQuad& coin = image.Glyphs[1].Quad;
		CHECK(coin.Max.y - coin.Min.y == doctest::Approx(32.0f));
		CHECK(coin.Max.x - coin.Min.x == doctest::Approx(64.0f));
		CHECK(coin.Max.y == doctest::Approx(image.Glyphs[1].Baseline));
		const TextGlyphQuad& gem = image.Glyphs[3].Quad;
		CHECK(gem.Max.x - gem.Min.x == doctest::Approx(10.0f));
		CHECK(gem.Max.y - gem.Min.y == doctest::Approx(20.0f));
	}
	SUBCASE("A family that isn't loaded falls back to the text's own")
	{
		const RichTextLayout fallback = LayoutRichText(ParseRichText("[font=Missing.ttf][b]a[/b][/font]"), InterFamily, Settings());
		REQUIRE(fallback.Glyphs.size() == 1);
		CHECK(fallback.Glyphs[0].Family == 0);
	}
}

TEST_CASE("Rich text effects and letters appearing one at a time")
{
	const RichText text = ParseRichText("ab[color=red]c[/color][wave]d[/wave][rainbow]e[/rainbow][fade start=0 length=2]fgh[/fade][shake]i[/shake]");
	const RichTextLayout layout = LayoutRichText(text, InterFamily, Settings());
	REQUIRE(layout.Glyphs.size() == 9);
	const glm::vec4 white(1.0f);
	const auto look = [&](size_t glyph, float time, int visible = -1) { return GetRichTextCharacterLook(text, layout.Glyphs[glyph], white, time, visible); };

	CHECK(look(0, 0.0f).Color == white);
	CHECK(look(0, 0.0f).Offset == glm::vec2(0.0f));
	CHECK(look(2, 0.0f).Color == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
	// The wave moves its letter up and down over time.
	CHECK(look(3, 0.0f).Offset.y != doctest::Approx(look(3, 0.3f).Offset.y));
	CHECK(look(3, 0.3f).Offset.x == 0.0f);
	// The rainbow changes color over time and keeps the alpha.
	CHECK(look(4, 0.0f).Color != look(4, 0.4f).Color);
	CHECK(look(4, 0.4f).Color.a == 1.0f);
	// The fade dims letters further into it: from 1 at its start to 0 two letters in.
	CHECK(look(5, 0.0f).Color.a == doctest::Approx(1.0f));
	CHECK(look(6, 0.0f).Color.a == doctest::Approx(0.5f));
	CHECK(look(7, 0.0f).Color.a == doctest::Approx(0.0f));
	// The shake jumps to a new place 20 times a second, and stays put in between.
	CHECK(look(8, 0.0f).Offset == look(8, 0.01f).Offset);
	CHECK(look(8, 0.0f).Offset != look(8, 0.2f).Offset);
	CHECK(glm::length(look(8, 0.2f).Offset) < 32.0f);
	// Visible characters: the first three show.
	CHECK(look(2, 0.0f, 3).Visible);
	CHECK_FALSE(look(3, 0.0f, 3).Visible);
	CHECK_FALSE(look(0, 0.0f, 0).Visible);
}

TEST_CASE("Rich text stays quick and safe with hostile or unusual markup")
{
	SUBCASE("Thousands of brackets that aren't tags are read in one pass and shown as written")
	{
		const std::string brackets = std::string(50000, '[') + "]";
		const auto start = std::chrono::steady_clock::now();
		const RichText text = ParseRichText(brackets);
		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		CHECK(text.Plain == brackets);
		CHECK(seconds < 2.0);
		CHECK(ParseRichText("[[b]x[/b]").Plain == "[x");
		CHECK(ParseRichText("a [ b ] c").Plain == "a [ b ] c");
	}
	SUBCASE("Thousands of unclosed pictures, or tags opened inside each other, are read quickly")
	{
		std::string pictures;
		for (int i = 0; i < 50000; i++)
			pictures += "[img]";
		std::string deep;
		for (int i = 0; i < 100000; i++)
			deep += "[b]";
		for (int i = 0; i < 100000; i++)
			deep += "[/zz]";
		const auto start = std::chrono::steady_clock::now();
		const RichText unclosed = ParseRichText(pictures);
		const RichText nested = ParseRichText(deep);
		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		CHECK(seconds < 5.0);
		CHECK(unclosed.Plain == pictures);
		CHECK(unclosed.Images.empty());
		// Past 512 open tags, more show as written.
		CHECK(StyleAt(nested, 0).Bold);
		CHECK(nested.Plain.substr(0, 3) == "[b]");
	}
	SUBCASE("Thousands of links each get their own target, quickly")
	{
		std::string markup;
		for (int i = 0; i < 20000; i++)
			markup += "[url=t" + std::to_string(i) + "]x[/url]";
		const auto start = std::chrono::steady_clock::now();
		const RichText text = ParseRichText(markup);
		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		CHECK(seconds < 5.0);
		REQUIRE(text.CharacterCount() == 20000);
		CHECK(text.Links[static_cast<size_t>(StyleAt(text, 19999).Link)] == "t19999");
	}
	SUBCASE("Past the style limit, characters take the text's own look, never another run's link or picture")
	{
		std::string markup;
		for (int i = 0; i < 70000; i++)
			markup += "[url=t]x[/url]";
		markup += "[img]A.png[/img]tail";
		const RichText text = ParseRichText(markup);
		CHECK(text.Styles.size() <= 0xFFFF);
		const RichTextStyle& last = StyleAt(text, text.CharacterCount() - 1);
		CHECK(last.Link == -1);
		CHECK(last.Image == -1);
	}
	SUBCASE("The image's closing tag is read in any case, like the others")
	{
		const RichText text = ParseRichText("[IMG]Coin.png[/IMG]!");
		REQUIRE(text.Images.size() == 1);
		CHECK(text.CharacterCount() == 2);
	}
	SUBCASE("Godot 4's connected and speed options are read; huge values are kept in range")
	{
		CHECK(ParseRichText("[wave connected=0]a[/wave][shake connected=1]b[/shake][tornado connected=1]c[/tornado]").Plain == "abc");
		CHECK(ParseRichText("[wave connected=2]a").Plain == "[wave connected=2]a");
		CHECK(ParseRichText("[fade connected=1]a").Plain == "[fade connected=1]a");
		const RichText rainbow = ParseRichText("[rainbow speed=-2]a[/rainbow][shake rate=1e30]b[/shake]");
		CHECK(StyleAt(rainbow, 0).RainbowSpeed == -2.0f);
		CHECK(StyleAt(rainbow, 1).EffectValues[static_cast<size_t>(RichTextEffect::Shake)].x == 10000.0f);
	}
}

TEST_CASE("Rich text bars suit the text's units, and an ellipsis of any size fits its line")
{
	// World text in meters: half a meter tall text gets a bar a few centimeters thick, not a meter.
	const RichTextLayout world = LayoutRichText(ParseRichText("[u]Under[/u]"), InterFamily, Settings(0.5f));
	REQUIRE(world.Bars.size() == 1);
	CHECK(world.Bars[0].Max.y - world.Bars[0].Min.y == doctest::Approx(0.03f));

	// A small run then a large one: whatever is cut, the line with its "..." stays inside the box.
	TextLayoutSettings cut = Settings(16.0f, 160.0f, 0.0f);
	cut.Wrap = false;
	cut.Overflow = TextOverflow::Ellipsis;
	for (const char* markup : { "small words then [size=64]BIG WORDS[/size]", "[size=64]BIG[/size] then small words go on", "abcdefghijklmnopqrstuvwxyz" })
	{
		const RichTextLayout ended = LayoutRichText(ParseRichText(markup), InterFamily, cut);
		INFO(markup);
		REQUIRE(ended.Lines.size() == 1);
		CHECK(ended.Truncated);
		CHECK(ended.Lines[0].Width <= 160.0f + 1e-3f);
		float right = 0.0f;
		for (const RichTextGlyph& glyph : ended.Glyphs)
			right = std::max(right, glyph.Quad.Max.x);
		CHECK(right <= 160.0f + 2.0f);
	}
}

TEST_CASE("A rich text color takes the text's place but fades with it, and so do pictures")
{
	const RichText text = ParseRichText("[color=#FF0000]a[/color][img color=#00FF00]P.png[/img]b");
	const RichTextLayout layout = LayoutRichText(text, InterFamily, Settings());
	REQUIRE(layout.Glyphs.size() == 3);
	const glm::vec4 faded(0.2f, 0.4f, 0.6f, 0.5f);
	CHECK(GetRichTextCharacterLook(text, layout.Glyphs[0], faded, 0.0f, -1).Color == glm::vec4(1.0f, 0.0f, 0.0f, 0.5f));
	CHECK(GetRichTextCharacterLook(text, layout.Glyphs[1], faded, 0.0f, -1).Color == glm::vec4(0.0f, 1.0f, 0.0f, 0.5f));
	CHECK(GetRichTextCharacterLook(text, layout.Glyphs[2], faded, 0.0f, -1).Color == faded);
}
