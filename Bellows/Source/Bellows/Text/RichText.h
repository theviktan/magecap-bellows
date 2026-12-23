#pragma once

#include "Bellows/Text/TextLayout.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	class Font;

	// Rich text: Godot-style tags in a text ([b]bold[/b], [color=red]...[/color]) parsed into plain text
	// and the look of each of its characters, laid out with mixed fonts and sizes, and the per-frame
	// work of its animated effects and of letters appearing one at a time. Pure: nothing here loads a
	// file or draws.

	enum class RichTextEffect : uint8_t { Wave = 0, Shake, Rainbow, Pulse, Fade, Tornado };
	constexpr size_t RichTextEffectCount = 6;

	// A family's four faces; a character's face is (bold ? 1 : 0) + (italic ? 2 : 0).
	enum class RichFontFace : uint8_t { Regular = 0, Bold = 1, Italic = 2, BoldItalic = 3 };

	// How one run of characters looks. Values with a "Has" flag are the text's own when it's off.
	struct RichTextStyle
	{
		bool Bold = false;
		bool Italic = false;
		bool Underline = false;
		bool Strikethrough = false;
		int Font = -1;							// An index into RichText::Fonts ([font=...]); -1 for the text's own
		float Size = 0.0f;						// The em size in the text's units; 0 for the text's own
		float SizeScale = 1.0f;					// [size=150%]: a share of the text's own size, when Size is 0
		bool HasColor = false;
		glm::vec4 Color { 1.0f };
		bool HasOutline = false;
		float OutlineWidth = 0.0f;				// In ems, as the text's own
		glm::vec4 OutlineColor { 0.0f, 0.0f, 0.0f, 1.0f };
		bool Shadow = false;
		glm::vec4 ShadowColor { 0.0f, 0.0f, 0.0f, 0.6f };
		glm::vec2 ShadowOffset { 0.06f, 0.06f };	// In ems, right and down
		int Link = -1;							// An index into RichText::Links
		int Image = -1;							// An index into RichText::Images (the character is an image)
		uint8_t Effects = 0;					// A bit per RichTextEffect
		// Each effect's settings, as its tag gives them (see the tags' docs): up to three numbers and a color.
		std::array<glm::vec3, RichTextEffectCount> EffectValues {};
		glm::vec4 PulseColor { 1.0f, 1.0f, 1.0f, 0.25f };
		float RainbowSpeed = 1.0f;				// [rainbow speed=...]: rainbows a second (freq is how close together)

		bool HasEffect(RichTextEffect effect) const { return (Effects >> static_cast<uint8_t>(effect)) & 1u; }
		bool operator==(const RichTextStyle&) const = default;
	};

	struct RichTextImage
	{
		std::string Path;			// A texture's asset path
		glm::vec2 Size { 0.0f };	// In the text's units; 0 for the text's size (the other side keeps the image's shape)
		glm::vec4 Color { 1.0f };	// Multiplies the image
	};

	struct RichText
	{
		std::string Plain;						// The text without its tags; an image is U+FFFC
		std::vector<uint16_t> CharacterStyles;	// A style index for each character of Plain, in order
		std::vector<RichTextStyle> Styles;		// Styles[0] is the text's own look
		std::vector<std::string> Fonts;			// [font=...] asset paths
		std::vector<std::string> Links;			// [url] targets
		std::vector<RichTextImage> Images;
		size_t CharacterCount() const { return CharacterStyles.size(); }
	};

	// Reads Godot-style tags: [b] [i] [u] [s] [color=...] [size=...] [font=...] [outline_size=...]
	// [outline_color=...] [shadow ...] [url] [url=...] [img] [wave] [shake] [rainbow] [pulse] [fade]
	// [tornado], and [lb] and [rb] for the brackets themselves. A closing tag ends the latest open tag
	// of its name and everything opened after it. A tag that isn't one of these, or has a value that
	// can't be read, stays in the text as written, as Godot shows it.
	RichText ParseRichText(std::string_view markup);
	// The text without its tags (images left out), for measuring and screen readers.
	std::string StripRichText(std::string_view markup);
	// A color from a name ("red", "white", "orange"...) or "#RGB", "#RRGGBB" or "#RRGGBBAA".
	bool ParseRichTextColor(std::string_view text, glm::vec4& outColor);

	// The fonts a rich text draws with: a family's face, or nullptr to use the text's own family's.
	// The text's own family is family -1; [font=...] families are their RichText::Fonts index.
	using RichFontLookup = std::function<const Font*(int family, RichFontFace face)>;
	// An image's width over its height, by its RichText::Images index, or 0 when it can't be loaded (it's then drawn square).
	using RichImageAspect = std::function<float(int image)>;

	// One laid-out character: a glyph quad, or an image's rectangle.
	struct RichTextGlyph
	{
		TextGlyphQuad Quad;
		int Family = -1;
		RichFontFace Face = RichFontFace::Regular;
		uint16_t Style = 0;
		uint32_t Character = 0;		// Its index among the text's characters
		float Size = 0.0f;			// The em size it was laid out at
		float Baseline = 0.0f;		// Its line's baseline
	};

	// An underline or a strikethrough: a rectangle in the layout's units.
	struct RichTextBar
	{
		glm::vec2 Min { 0.0f }, Max { 0.0f };
		uint16_t Style = 0;
		uint32_t FirstCharacter = 0;	// The characters it runs under (for letters appearing one at a time)
		uint32_t LastCharacter = 0;
	};

	// Where a link is on one line, for the pointer to find.
	struct RichTextLinkArea
	{
		glm::vec2 Min { 0.0f }, Max { 0.0f };
		int Link = -1;
		uint32_t FirstCharacter = 0;	// The area's first character, so a link still to be typed isn't clickable
	};

	struct RichTextLayout
	{
		std::vector<RichTextGlyph> Glyphs;		// Glyphs and images, in reading order
		std::vector<RichTextBar> Bars;
		std::vector<RichTextLinkArea> LinkAreas;
		std::vector<TextLine> Lines;
		glm::vec2 Size { 0.0f };
		bool Truncated = false;
	};

	// Lays a rich text out the way LayoutText lays out plain text ('settings' are the text's own size,
	// box, wrapping, alignment and overflow), with each run in its own font and size. A line is as tall
	// as its tallest run.
	// 'unitScale' turns the text's own units (in [size=...] and [img=...]) into the layout's: a screen
	// text's canvas scale.
	RichTextLayout LayoutRichText(const RichText& text, const RichFontLookup& fonts, const TextLayoutSettings& settings,
		const RichImageAspect& imageAspect = {}, float unitScale = 1.0f);

	// What the animated effects and letters appearing one at a time do to one character this moment.
	struct RichTextCharacterLook
	{
		glm::vec2 Offset { 0.0f };		// In the layout's units
		glm::vec4 Color { 1.0f };		// Its final color (the style's or the text's, changed by effects)
		bool Visible = true;
	};

	// 'time' is in seconds; 'baseColor' the text's own color; 'visibleCharacters' how many characters
	// show from the start (negative for all). With 'stillMotion' (a player who asked for less motion),
	// letters don't move and colors don't change over time: wave, shake and tornado stay in place, and
	// rainbow and pulse keep their look at time 0.
	RichTextCharacterLook GetRichTextCharacterLook(const RichText& text, const RichTextGlyph& glyph, const glm::vec4& baseColor, float time,
		int visibleCharacters, bool stillMotion = false);

}
