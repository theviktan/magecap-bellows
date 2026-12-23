#include "bwpch.h"
#include "Bellows/Text/RichText.h"

#include "Bellows/Text/Font.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <unordered_map>

namespace Bellows {

	namespace {

		constexpr uint32_t c_ObjectReplacement = 0xFFFC;
		constexpr uint32_t c_Ellipsis = 0x2026;
		constexpr int c_TabWidth = 4;
		constexpr size_t c_MaxStyles = 0xFFFF;
		// Effect sizes in Godot's tags are pixels at its usual 16 pixel text; here they scale with the text.
		constexpr float c_GodotTextSize = 16.0f;
		constexpr float c_MaxRichOutline = 0.08f;	// ems
		constexpr size_t c_MaxTagLength = 1024;		// Characters between a tag's brackets (a long [url=...] fits)
		constexpr size_t c_MaxTagDepth = 512;		// Tags open inside each other
		constexpr float c_MaxEffectValue = 10000.0f;	// Effect settings are kept to plus or minus this

		std::string_view Trim(std::string_view text)
		{
			while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
				text.remove_prefix(1);
			while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
				text.remove_suffix(1);
			return text;
		}

		// Where an [img]'s "[/img]" starts, in any case, as tag names are read.
		size_t FindClosingImage(std::string_view markup, size_t from)
		{
			constexpr std::string_view c_Closing = "[/img]";
			for (size_t at = markup.find("[/", from); at != std::string_view::npos; at = markup.find("[/", at + 1))
			{
				if (markup.size() - at < c_Closing.size())
					break;
				const bool same = std::equal(c_Closing.begin(), c_Closing.end(), markup.begin() + static_cast<std::ptrdiff_t>(at),
					[](char a, char b) { return a == static_cast<char>(std::tolower(static_cast<unsigned char>(b))); });
				if (same)
					return at;
			}
			return std::string_view::npos;
		}

		std::optional<float> ParseNumber(std::string_view text)
		{
			text = Trim(text);
			if (text.empty())
				return std::nullopt;
			// from_chars reads '.' whatever the machine's language, which strtof doesn't; it takes no '+'.
			if (text.front() == '+')
				text.remove_prefix(1);
			float value = 0.0f;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
			if (error != std::errc() || end != text.data() + text.size() || !std::isfinite(value))
				return std::nullopt;
			return value;
		}

		std::string Lower(std::string_view text)
		{
			std::string result(text);
			std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return result;
		}

		// A tag's parts: [name=value key=value ...]; a value may be quoted to hold spaces.
		struct Tag
		{
			std::string Name;
			std::optional<std::string> Value;
			std::vector<std::pair<std::string, std::string>> Options;
			bool Closing = false;

			const std::string* Option(std::string_view key) const
			{
				for (const auto& [name, value] : Options)
				{
					if (name == key)
						return &value;
				}
				return nullptr;
			}
		};

		std::optional<Tag> ReadTag(std::string_view body)
		{
			Tag tag;
			// As in Godot, a name follows its bracket at once: "a [ b ] c" is words in brackets, not bold.
			const auto startsWithSpace = [](std::string_view text) { return !text.empty() && (text.front() == ' ' || text.front() == '\t'); };
			if (startsWithSpace(body))
				return std::nullopt;
			body = Trim(body);
			if (!body.empty() && body.front() == '/')
			{
				tag.Closing = true;
				body.remove_prefix(1);
				if (startsWithSpace(body))
					return std::nullopt;
				tag.Name = Lower(Trim(body));
				if (tag.Name.empty())
					return std::nullopt;
				return tag;
			}
			// The name runs to '=' or a space.
			size_t i = 0;
			while (i < body.size() && body[i] != '=' && body[i] != ' ')
				i++;
			tag.Name = Lower(body.substr(0, i));
			if (tag.Name.empty())
				return std::nullopt;
			const auto readValue = [&](size_t& at) -> std::string
			{
				if (at < body.size() && (body[at] == '"' || body[at] == '\''))
				{
					const char quote = body[at++];
					const size_t start = at;
					while (at < body.size() && body[at] != quote)
						at++;
					std::string value(body.substr(start, at - start));
					if (at < body.size())
						at++;
					return value;
				}
				const size_t start = at;
				while (at < body.size() && body[at] != ' ')
					at++;
				return std::string(body.substr(start, at - start));
			};
			if (i < body.size() && body[i] == '=')
			{
				i++;
				tag.Value = readValue(i);
			}
			while (i < body.size())
			{
				while (i < body.size() && body[i] == ' ')
					i++;
				const size_t keyStart = i;
				while (i < body.size() && body[i] != '=' && body[i] != ' ')
					i++;
				std::string key = Lower(body.substr(keyStart, i - keyStart));
				if (key.empty())
					break;
				std::string value;
				if (i < body.size() && body[i] == '=')
				{
					i++;
					value = readValue(i);
				}
				tag.Options.emplace_back(std::move(key), std::move(value));
			}
			return tag;
		}

		struct NamedColor
		{
			const char* Name;
			uint32_t Rgb;
		};

		// Godot's common names.
		constexpr NamedColor c_Colors[] = {
			{ "aqua", 0x00FFFF }, { "black", 0x000000 }, { "blue", 0x0000FF }, { "cyan", 0x00FFFF }, { "fuchsia", 0xFF00FF },
			{ "gold", 0xFFD700 }, { "gray", 0xBEBEBE }, { "grey", 0xBEBEBE }, { "green", 0x00FF00 }, { "lime", 0x00FF00 },
			{ "magenta", 0xFF00FF }, { "maroon", 0xB03060 }, { "navy", 0x000080 }, { "olive", 0x808000 }, { "orange", 0xFFA500 },
			{ "pink", 0xFFC0CB }, { "purple", 0xA020F0 }, { "red", 0xFF0000 }, { "silver", 0xC0C0C0 }, { "teal", 0x008080 },
			{ "white", 0xFFFFFF }, { "yellow", 0xFFFF00 },
		};

		int HexDigit(char c)
		{
			if (c >= '0' && c <= '9')
				return c - '0';
			if (c >= 'a' && c <= 'f')
				return c - 'a' + 10;
			if (c >= 'A' && c <= 'F')
				return c - 'A' + 10;
			return -1;
		}

		// Codepoints of 'text', each with the offset of its first byte.
		struct Decoded
		{
			uint32_t Codepoint = 0;
			size_t Offset = 0;
			size_t Next = 0;
		};

		std::vector<Decoded> Decode(std::string_view text)
		{
			std::vector<Decoded> result;
			size_t offset = 0;
			while (offset < text.size())
			{
				Decoded character;
				character.Offset = offset;
				character.Codepoint = DecodeUtf8(text, offset);
				character.Next = offset;
				result.push_back(character);
			}
			return result;
		}

		bool IsSpace(uint32_t codepoint) { return codepoint == ' ' || codepoint == '\t' || codepoint == 0x00A0; }

		// A 0 to 1 hash of a character and a moment, for shaking.
		float Noise(uint32_t a, uint32_t b)
		{
			uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
			h ^= h >> 15;
			h *= 0x2C1B3C6Du;
			h ^= h >> 12;
			return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0xFFFFFF);
		}

		glm::vec3 HsvToRgb(float h, float s, float v)
		{
			h = h - std::floor(h);
			const float c = v * s;
			const float x = c * (1.0f - std::abs(std::fmod(h * 6.0f, 2.0f) - 1.0f));
			const float m = v - c;
			glm::vec3 rgb;
			switch (static_cast<int>(h * 6.0f) % 6)
			{
				case 0: rgb = { c, x, 0.0f }; break;
				case 1: rgb = { x, c, 0.0f }; break;
				case 2: rgb = { 0.0f, c, x }; break;
				case 3: rgb = { 0.0f, x, c }; break;
				case 4: rgb = { x, 0.0f, c }; break;
				default: rgb = { c, 0.0f, x }; break;
			}
			return rgb + m;
		}

		// Godot's ease(): a curve from 0 to 1 shaped by 'curve' (above 0 eases in, below 0 in and out).
		float Ease(float x, float curve)
		{
			x = std::clamp(x, 0.0f, 1.0f);
			if (curve > 0.0f)
				return curve < 1.0f ? 1.0f - std::pow(1.0f - x, 1.0f / curve) : std::pow(x, curve);
			if (curve < 0.0f)
			{
				if (x < 0.5f)
					return std::pow(x * 2.0f, -curve) * 0.5f;
				return (1.0f - std::pow(1.0f - (x - 0.5f) * 2.0f, -curve)) * 0.5f + 0.5f;
			}
			return 0.0f;
		}

		class Parser
		{
		public:
			explicit Parser(RichText& out) : m_Out(out)
			{
				m_Out.Styles.push_back(RichTextStyle {});
				m_StyleIndices.emplace(HashStyle(m_Out.Styles.front()), 0);
				m_Stack.push_back({ std::string(), RichTextStyle {}, 0, -1 });
			}

			void Run(std::string_view markup)
			{
				size_t i = 0;
				while (i < markup.size())
				{
					if (markup[i] != '[')
					{
						const size_t next = markup.find('[', i);
						AppendText(markup.substr(i, next == std::string_view::npos ? std::string_view::npos : next - i));
						i = next == std::string_view::npos ? markup.size() : next;
						continue;
					}
					// A tag is short; looking no further than c_MaxTagLength for its ']' keeps text full of
					// brackets (a player's chat) from taking time that grows with the square of its length.
					const size_t close = markup.substr(0, std::min(markup.size(), i + 2 + c_MaxTagLength)).find(']', i + 1);
					size_t after = close == std::string_view::npos ? close : close + 1;
					const std::optional<Tag> tag = close == std::string_view::npos ? std::nullopt : ReadTag(markup.substr(i + 1, close - i - 1));
					if (!tag || !Apply(*tag, markup, after))
					{
						// Not a tag Bellows knows: shown as written, up to the next bracket, and what follows is read as usual.
						const size_t next = markup.find('[', i + 1);
						AppendText(markup.substr(i, next == std::string_view::npos ? std::string_view::npos : next - i));
						i = next == std::string_view::npos ? markup.size() : next;
						continue;
					}
					i = after;
				}
			}
		private:
			struct Open
			{
				std::string Name;
				RichTextStyle Style;
				size_t PlainStart = 0;		// Where its text starts in Plain (for [url] without a target)
				int Link = -1;
			};

			uint16_t StyleIndex(const RichTextStyle& style)
			{
				// Looked up by a hash, so text with thousands of links or colors stays quick.
				const size_t hash = HashStyle(style);
				const auto [first, last] = m_StyleIndices.equal_range(hash);
				for (auto it = first; it != last; ++it)
				{
					if (m_Out.Styles[it->second] == style)
						return it->second;
				}
				// Past the limit, characters take the text's own look (style 0: no link, no image), never
				// another run's link or picture.
				if (m_Out.Styles.size() >= c_MaxStyles)
					return 0;
				m_Out.Styles.push_back(style);
				const uint16_t index = static_cast<uint16_t>(m_Out.Styles.size() - 1);
				m_StyleIndices.emplace(hash, index);
				return index;
			}

			static size_t HashStyle(const RichTextStyle& style)
			{
				size_t hash = std::hash<int>()(style.Link) ^ (std::hash<int>()(style.Image) << 1);
				const auto mix = [&hash](size_t value) { hash ^= value + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2); };
				mix(std::hash<int>()(style.Font));
				mix(static_cast<size_t>(style.Bold) | (static_cast<size_t>(style.Italic) << 1) | (static_cast<size_t>(style.Underline) << 2)
					| (static_cast<size_t>(style.Strikethrough) << 3) | (static_cast<size_t>(style.Effects) << 4));
				for (float value : { style.Size, style.SizeScale, style.Color.r, style.Color.g, style.Color.b, style.Color.a, style.OutlineWidth })
					mix(std::hash<float>()(value));
				return hash;
			}

			void AppendText(std::string_view text)
			{
				if (text.empty())
					return;
				const uint16_t style = StyleIndex(m_Stack.back().Style);
				for (const Decoded& character : Decode(text))
				{
					if (character.Codepoint == '\r')
						continue;
					AppendUtf8(m_Out.Plain, character.Codepoint);
					m_Out.CharacterStyles.push_back(style);
				}
			}

			void Push(const std::string& name, const RichTextStyle& style, int link = -1)
			{
				m_Stack.push_back({ name, style, m_Out.Plain.size(), link });
			}

			bool Close(const std::string& name)
			{
				for (size_t i = m_Stack.size(); i-- > 1;)
				{
					if (m_Stack[i].Name != name)
						continue;
					// [url]target[/url]: the target is the words themselves.
					const Open& open = m_Stack[i];
					if (open.Link >= 0 && m_Out.Links[static_cast<size_t>(open.Link)].empty())
						m_Out.Links[static_cast<size_t>(open.Link)] = std::string(Trim(std::string_view(m_Out.Plain).substr(open.PlainStart)));
					m_Stack.resize(i);
					return true;
				}
				return false;
			}

			static bool ReadColorValue(const std::string* text, glm::vec4& color)
			{
				return text && ParseRichTextColor(*text, color);
			}

			static bool ReadOptionalNumber(const Tag& tag, std::string_view key, float& value)
			{
				const std::string* text = tag.Option(key);
				if (!text)
					return true;
				const std::optional<float> number = ParseNumber(*text);
				if (!number)
					return false;
				value = *number;
				return true;
			}

			bool Apply(const Tag& tag, std::string_view markup, size_t& after)
			{
				if (tag.Closing)
					return Close(tag.Name);
				if (tag.Name == "lb" || tag.Name == "rb")
				{
					if (tag.Value || !tag.Options.empty())
						return false;
					AppendText(tag.Name == "lb" ? "[" : "]");
					return true;
				}
				// Tags open inside each other only so deep, so a closing tag never searches far (chat full of [b]).
				if (m_Stack.size() > c_MaxTagDepth && tag.Name != "img")
					return false;

				RichTextStyle style = m_Stack.back().Style;
				const bool bare = !tag.Value && tag.Options.empty();
				if (tag.Name == "b" || tag.Name == "i" || tag.Name == "u" || tag.Name == "s")
				{
					if (!bare)
						return false;
					(tag.Name == "b" ? style.Bold : tag.Name == "i" ? style.Italic : tag.Name == "u" ? style.Underline : style.Strikethrough) = true;
				}
				else if (tag.Name == "color")
				{
					if (!tag.Value || !ParseRichTextColor(*tag.Value, style.Color))
						return false;
					style.HasColor = true;
				}
				else if (tag.Name == "size" || tag.Name == "font_size")
				{
					// [size=24] in the text's own units, or [size=150%] of its own size.
					if (!tag.Value)
						return false;
					std::string_view value = Trim(*tag.Value);
					const bool percent = !value.empty() && value.back() == '%';
					if (percent)
						value.remove_suffix(1);
					const std::optional<float> size = ParseNumber(value);
					if (!size || *size <= 0.0f)
						return false;
					if (percent)
					{
						style.Size = 0.0f;
						style.SizeScale = std::min(*size / 100.0f, 100.0f);
					}
					else
					{
						style.Size = std::min(*size, 4096.0f);
						style.SizeScale = 1.0f;
					}
				}
				else if (tag.Name == "font")
				{
					if (!tag.Value || tag.Value->empty())
						return false;
					const auto it = std::find(m_Out.Fonts.begin(), m_Out.Fonts.end(), *tag.Value);
					style.Font = static_cast<int>(it - m_Out.Fonts.begin());
					if (it == m_Out.Fonts.end())
						m_Out.Fonts.push_back(*tag.Value);
				}
				else if (tag.Name == "outline_size")
				{
					// Pixels at Godot's usual size; here a share of the text's size like the Text's own outline. Wider
					// than 0.08 em, the font's distance field runs out and the outline fills its letters' boxes.
					const std::optional<float> width = tag.Value ? ParseNumber(*tag.Value) : std::nullopt;
					if (!width || *width < 0.0f)
						return false;
					style.HasOutline = true;
					style.OutlineWidth = std::min(*width / c_GodotTextSize, c_MaxRichOutline);
				}
				else if (tag.Name == "outline_color")
				{
					if (!tag.Value || !ParseRichTextColor(*tag.Value, style.OutlineColor))
						return false;
					style.HasOutline = true;
					if (style.OutlineWidth <= 0.0f)
						style.OutlineWidth = 1.0f / c_GodotTextSize;
				}
				else if (tag.Name == "shadow")
				{
					if (tag.Value && !ParseRichTextColor(*tag.Value, style.ShadowColor))
						return false;
					if (const std::string* color = tag.Option("color"); color && !ParseRichTextColor(*color, style.ShadowColor))
						return false;
					glm::vec2 offset = style.ShadowOffset * c_GodotTextSize;
					if (!ReadOptionalNumber(tag, "x", offset.x) || !ReadOptionalNumber(tag, "y", offset.y))
						return false;
					style.ShadowOffset = glm::clamp(offset / c_GodotTextSize, glm::vec2(-1.0f), glm::vec2(1.0f));
					style.Shadow = true;
				}
				else if (tag.Name == "url")
				{
					if (!tag.Options.empty())
						return false;
					m_Out.Links.push_back(tag.Value ? *tag.Value : std::string());
					style.Link = static_cast<int>(m_Out.Links.size() - 1);
					// Links are underlined, as in Godot, so players can see what to click.
					style.Underline = true;
					Push(tag.Name, style, style.Link);
					return true;
				}
				else if (tag.Name == "img")
				{
					// [img]path[/img], [img=WxH]path[/img], [img width=W height=H color=...]path[/img]
					// Once a search for "[/img]" has found none, no later [img] can find one past that point.
					const size_t end = after >= m_NoClosingImageFrom ? std::string_view::npos : FindClosingImage(markup, after);
					if (end == std::string_view::npos)
					{
						m_NoClosingImageFrom = std::min(m_NoClosingImageFrom, after);
						return false;
					}
					RichTextImage image;
					image.Path = std::string(Trim(markup.substr(after, end - after)));
					if (image.Path.empty())
						return false;
					if (tag.Value)
					{
						const size_t x = tag.Value->find('x');
						const std::optional<float> width = ParseNumber(std::string_view(*tag.Value).substr(0, x));
						const std::optional<float> height = x == std::string::npos ? std::optional<float>(0.0f)
							: ParseNumber(std::string_view(*tag.Value).substr(x + 1));
						if (!width || !height)
							return false;
						image.Size = glm::vec2(*width, *height);
					}
					if (!ReadOptionalNumber(tag, "width", image.Size.x) || !ReadOptionalNumber(tag, "height", image.Size.y))
						return false;
					if (const std::string* color = tag.Option("color"); color && !ParseRichTextColor(*color, image.Color))
						return false;
					image.Size = glm::clamp(image.Size, glm::vec2(0.0f), glm::vec2(4096.0f));
					m_Out.Images.push_back(std::move(image));
					style.Image = static_cast<int>(m_Out.Images.size() - 1);
					AppendUtf8(m_Out.Plain, c_ObjectReplacement);
					m_Out.CharacterStyles.push_back(StyleIndex(style));
					after = end + 6;
					return true;
				}
				else if (!ApplyEffect(tag, style))
				{
					return false;
				}
				Push(tag.Name, style);
				return true;
			}

			bool ApplyEffect(const Tag& tag, RichTextStyle& style)
			{
				struct Setting
				{
					const char* Key;
					float Default;
				};
				struct Kind
				{
					const char* Name;
					RichTextEffect Effect;
					Setting Settings[3];
				};
				// Godot's settings and their defaults.
				static constexpr Kind c_Kinds[] = {
					{ "wave", RichTextEffect::Wave, { { "amp", 50.0f }, { "freq", 5.0f }, { nullptr, 0.0f } } },
					{ "shake", RichTextEffect::Shake, { { "rate", 20.0f }, { "level", 5.0f }, { nullptr, 0.0f } } },
					{ "rainbow", RichTextEffect::Rainbow, { { "freq", 1.0f }, { "sat", 0.8f }, { "val", 0.8f } } },
					{ "pulse", RichTextEffect::Pulse, { { "freq", 1.0f }, { "ease", -2.0f }, { nullptr, 0.0f } } },
					{ "fade", RichTextEffect::Fade, { { "start", 4.0f }, { "length", 14.0f }, { nullptr, 0.0f } } },
					{ "tornado", RichTextEffect::Tornado, { { "radius", 10.0f }, { "freq", 1.0f }, { nullptr, 0.0f } } },
				};
				for (const Kind& kind : c_Kinds)
				{
					if (tag.Name != kind.Name)
						continue;
					if (tag.Value)
						return false;
					glm::vec3 values(0.0f);
					for (int i = 0; i < 3; i++)
					{
						if (!kind.Settings[i].Key)
							continue;
						values[i] = kind.Settings[i].Default;
						if (!ReadOptionalNumber(tag, kind.Settings[i].Key, values[i]))
							return false;
					}
					// Every option must be one of the effect's. Godot's 'connected' (whether letters joined into one
					// ligature move together) is read and needs nothing here: Bellows draws every letter on its own.
					const bool movesLetters = kind.Effect == RichTextEffect::Wave || kind.Effect == RichTextEffect::Shake
						|| kind.Effect == RichTextEffect::Tornado;
					for (const auto& [key, value] : tag.Options)
					{
						const bool known = std::any_of(std::begin(kind.Settings), std::end(kind.Settings),
							[&](const Setting& setting) { return setting.Key && key == setting.Key; })
							|| (kind.Effect == RichTextEffect::Pulse && key == "color") || (movesLetters && key == "connected")
							|| (kind.Effect == RichTextEffect::Rainbow && key == "speed");
						if (!known)
							return false;
					}
					if (movesLetters)
					{
						float connected = 1.0f;
						if (!ReadOptionalNumber(tag, "connected", connected) || (connected != 0.0f && connected != 1.0f))
							return false;
					}
					if (kind.Effect == RichTextEffect::Rainbow)
					{
						if (!ReadOptionalNumber(tag, "speed", style.RainbowSpeed))
							return false;
						style.RainbowSpeed = std::clamp(style.RainbowSpeed, -c_MaxEffectValue, c_MaxEffectValue);
					}
					// Huge values would only break the math (a shake's rate past what an integer holds).
					values = glm::clamp(values, glm::vec3(-c_MaxEffectValue), glm::vec3(c_MaxEffectValue));
					if (kind.Effect == RichTextEffect::Pulse)
					{
						if (const std::string* color = tag.Option("color"); color && !ParseRichTextColor(*color, style.PulseColor))
							return false;
					}
					if (kind.Effect == RichTextEffect::Fade)
					{
						// Counted from where the tag starts.
						values.x += static_cast<float>(m_Out.CharacterStyles.size());
						values.y = std::max(values.y, 1.0f);
					}
					style.Effects |= static_cast<uint8_t>(1u << static_cast<uint8_t>(kind.Effect));
					style.EffectValues[static_cast<size_t>(kind.Effect)] = values;
					return true;
				}
				return false;
			}
		private:
			RichText& m_Out;
			std::vector<Open> m_Stack;
			std::unordered_multimap<size_t, uint16_t> m_StyleIndices;
			size_t m_NoClosingImageFrom = std::string_view::npos;
		};

	}

	bool ParseRichTextColor(std::string_view text, glm::vec4& outColor)
	{
		text = Trim(text);
		if (!text.empty() && text.front() == '#')
		{
			text.remove_prefix(1);
			std::vector<int> digits;
			for (char c : text)
			{
				const int digit = HexDigit(c);
				if (digit < 0)
					return false;
				digits.push_back(digit);
			}
			glm::vec4 color(1.0f);
			if (digits.size() == 3 || digits.size() == 4)
			{
				for (size_t i = 0; i < digits.size(); i++)
					color[static_cast<glm::length_t>(i)] = static_cast<float>(digits[i] * 17) / 255.0f;
			}
			else if (digits.size() == 6 || digits.size() == 8)
			{
				for (size_t i = 0; i < digits.size() / 2; i++)
					color[static_cast<glm::length_t>(i)] = static_cast<float>(digits[i * 2] * 16 + digits[i * 2 + 1]) / 255.0f;
			}
			else
			{
				return false;
			}
			outColor = color;
			return true;
		}
		const std::string name = Lower(text);
		for (const NamedColor& named : c_Colors)
		{
			if (name == named.Name)
			{
				outColor = glm::vec4(static_cast<float>((named.Rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((named.Rgb >> 8) & 0xFF) / 255.0f,
					static_cast<float>(named.Rgb & 0xFF) / 255.0f, 1.0f);
				return true;
			}
		}
		return false;
	}

	RichText ParseRichText(std::string_view markup)
	{
		RichText text;
		Parser parser(text);
		parser.Run(markup);
		return text;
	}

	std::string StripRichText(std::string_view markup)
	{
		const RichText text = ParseRichText(markup);
		std::string result;
		for (const Decoded& character : Decode(text.Plain))
		{
			if (character.Codepoint != c_ObjectReplacement)
				AppendUtf8(result, character.Codepoint);
		}
		return result;
	}

	RichTextLayout LayoutRichText(const RichText& text, const RichFontLookup& fonts, const TextLayoutSettings& settings,
		const RichImageAspect& imageAspect, float unitScale)
	{
		RichTextLayout layout;
		const std::vector<Decoded> decoded = Decode(text.Plain);
		const size_t count = std::min(decoded.size(), text.CharacterStyles.size());
		const float baseSize = std::max(settings.Size, 0.0f);

		const auto styleOf = [&](size_t i) -> const RichTextStyle&
		{
			const uint16_t index = text.CharacterStyles[i];
			return text.Styles[index < text.Styles.size() ? index : 0];
		};
		const auto faceOf = [](const RichTextStyle& style)
		{
			return static_cast<RichFontFace>((style.Bold ? 1 : 0) + (style.Italic ? 2 : 0));
		};
		const auto fontOf = [&](const RichTextStyle& style) -> const Font*
		{
			const RichFontFace face = faceOf(style);
			const Font* font = fonts ? fonts(style.Font, face) : nullptr;
			if (!font && fonts && style.Font >= 0)
				font = fonts(-1, face);
			if (!font && fonts)
				font = fonts(-1, RichFontFace::Regular);
			return font;
		};

		// Each character's font, size and how far it moves the pen.
		struct Measured
		{
			uint32_t Codepoint = 0;
			const Font* FontRef = nullptr;
			float Size = 0.0f;
			float Advance = 0.0f;
			float Kerning = 0.0f;		// Before it, from the one before (same font and size only)
			glm::vec2 ImageSize { 0.0f };
		};
		std::vector<Measured> characters(count);
		for (size_t i = 0; i < count; i++)
		{
			Measured& m = characters[i];
			const RichTextStyle& style = styleOf(i);
			m.Codepoint = decoded[i].Codepoint;
			m.FontRef = fontOf(style);
			m.Size = style.Size > 0.0f ? style.Size * unitScale : baseSize * style.SizeScale;
			if (style.Image >= 0 && static_cast<size_t>(style.Image) < text.Images.size())
			{
				const RichTextImage& image = text.Images[static_cast<size_t>(style.Image)];
				float aspect = imageAspect ? imageAspect(style.Image) : 0.0f;
				if (!(aspect > 0.0f) || !std::isfinite(aspect))
					aspect = 1.0f;
				glm::vec2 size = image.Size * unitScale;
				if (size.x <= 0.0f && size.y <= 0.0f)
					size.y = m.Size;
				if (size.x <= 0.0f)
					size.x = size.y * aspect;
				if (size.y <= 0.0f)
					size.y = size.x / aspect;
				m.ImageSize = size;
				m.Advance = size.x;
			}
			else if (m.FontRef)
			{
				m.Advance = (m.Codepoint == '\t' ? m.FontRef->GetGlyph(' ').Advance * c_TabWidth : m.FontRef->GetGlyph(m.Codepoint).Advance) * m.Size;
			}
			if (i > 0 && m.FontRef && characters[i - 1].FontRef == m.FontRef && characters[i - 1].Size == m.Size && m.ImageSize.x == 0.0f)
				m.Kerning = m.FontRef->GetKerning(characters[i - 1].Codepoint, m.Codepoint) * m.Size;
		}

		const auto widthOf = [&](size_t first, size_t length)
		{
			while (length > 0 && IsSpace(characters[first + length - 1].Codepoint))
				length--;
			float width = 0.0f;
			for (size_t i = 0; i < length; i++)
				width += characters[first + i].Advance + (i > 0 ? characters[first + i].Kerning : 0.0f);
			return width;
		};

		// Lines: at '\n', and wrapped at the box's width as plain text is.
		struct Span
		{
			size_t First = 0;
			size_t Count = 0;
		};
		std::vector<Span> lines;
		const float maxWidth = settings.Wrap ? std::max(settings.BoxSize.x, 0.0f) : 0.0f;
		{
			size_t start = 0;
			while (true)
			{
				size_t end = start;
				while (end < count && characters[end].Codepoint != '\n')
					end++;
				size_t lineStart = start;
				while (maxWidth > 0.0f && lineStart < end)
				{
					size_t fits = lineStart, lastBreak = 0;
					float width = 0.0f;
					while (fits < end)
					{
						const Measured& m = characters[fits];
						const float next = width + m.Advance + (fits > lineStart ? m.Kerning : 0.0f);
						if (!IsSpace(m.Codepoint) && next > maxWidth)
							break;
						if (IsSpace(m.Codepoint))
							lastBreak = fits + 1;
						width = next;
						fits++;
					}
					if (fits == end)
						break;
					if (IsSpace(characters[fits].Codepoint))
						lastBreak = fits + 1;
					const size_t lineEnd = lastBreak > lineStart ? lastBreak : std::max(fits, lineStart + 1);
					lines.push_back({ lineStart, lineEnd - lineStart });
					lineStart = lineEnd;
					while (lineStart < end && IsSpace(characters[lineStart].Codepoint))
						lineStart++;
				}
				lines.push_back({ lineStart, end - lineStart });
				if (end >= count)
					break;
				start = end + 1;
			}
		}

		// Each line is as tall as its tallest run; an empty line takes the size of the text around it.
		struct Metrics
		{
			float Ascent = 0.0f;
			float Height = 0.0f;
		};
		const Font* baseFont = fonts ? fonts(-1, RichFontFace::Regular) : nullptr;
		const auto metricsOf = [&](const Span& span)
		{
			Metrics metrics;
			size_t first = span.First, length = span.Count;
			if (length == 0)
			{
				// The newline that ends it, or the character before.
				if (first < count)
					length = 1;
				else if (first > 0)
				{
					first--;
					length = 1;
				}
			}
			for (size_t i = first; i < first + length; i++)
			{
				const Measured& m = characters[i];
				const Font* font = m.FontRef ? m.FontRef : baseFont;
				if (!font)
					continue;
				metrics.Ascent = std::max(metrics.Ascent, std::max(font->GetAscender() * m.Size, m.ImageSize.y));
				metrics.Height = std::max(metrics.Height, std::max(font->GetLineHeight() * m.Size, m.ImageSize.y - font->GetDescender() * m.Size));
			}
			if (metrics.Height == 0.0f && baseFont)
			{
				metrics.Ascent = baseFont->GetAscender() * baseSize;
				metrics.Height = baseFont->GetLineHeight() * baseSize;
			}
			metrics.Height *= settings.LineSpacing;
			return metrics;
		};
		std::vector<Metrics> lineMetrics;
		for (const Span& span : lines)
			lineMetrics.push_back(metricsOf(span));

		// Overflow, as plain text: lines past the box's height go, and lines that are cut end with "…".
		const float boxWidth = std::max(settings.BoxSize.x, 0.0f);
		const float boxHeight = std::max(settings.BoxSize.y, 0.0f);
		std::vector<bool> ellipsis(lines.size(), false);
		if (settings.Overflow == TextOverflow::Ellipsis)
		{
			if (boxHeight > 0.0f)
			{
				float height = 0.0f;
				size_t fitting = 0;
				while (fitting < lines.size() && (fitting == 0 || height + lineMetrics[fitting].Height <= boxHeight + 1e-3f))
					height += lineMetrics[fitting++].Height;
				if (fitting < lines.size())
				{
					lines.resize(fitting);
					lineMetrics.resize(fitting);
					ellipsis.resize(fitting);
					ellipsis.back() = true;
				}
			}
			if (boxWidth > 0.0f)
			{
				for (size_t i = 0; i < lines.size(); i++)
				{
					if (widthOf(lines[i].First, lines[i].Count) > boxWidth)
						ellipsis[i] = true;
				}
			}
		}

		// The pen runs along each line; glyphs, bars and links come off it.
		float top = 0.0f;
		std::vector<float> lineTops;
		for (const Metrics& metrics : lineMetrics)
		{
			lineTops.push_back(top);
			top += metrics.Height;
		}
		layout.Size.y = top;
		float verticalShift = 0.0f;
		if (boxHeight > 0.0f && settings.VerticalAlignment == TextVerticalAlignment::Middle)
			verticalShift = (boxHeight - layout.Size.y) * 0.5f;
		else if (boxHeight > 0.0f && settings.VerticalAlignment == TextVerticalAlignment::Bottom)
			verticalShift = boxHeight - layout.Size.y;

		struct Placed
		{
			size_t Character = 0;	// Index among the characters, or count for the ellipsis
			float X = 0.0f;
		};
		std::vector<std::vector<Placed>> placedLines(lines.size());
		std::vector<uint32_t> ellipsisFor(lines.size(), 0);
		for (size_t l = 0; l < lines.size(); l++)
		{
			Span& span = lines[l];
			float ellipsisWidth = 0.0f;
			if (ellipsis[l])
			{
				// The ellipsis takes the look of the last character it follows, so it's measured again after
				// each cut: a large letter's "..." is wider than a small one's.
				const auto ellipsisWidthAfter = [&](size_t kept)
				{
					if (count == 0)
						return 0.0f;
					const Measured& from = characters[kept > 0 ? span.First + kept - 1 : std::min(span.First, count - 1)];
					if (!from.FontRef)
						return 0.0f;
					return from.FontRef->HasGlyph(c_Ellipsis) ? from.FontRef->GetGlyph(c_Ellipsis).Advance * from.Size
						: from.FontRef->GetGlyph('.').Advance * from.Size * 3.0f;
				};
				ellipsisWidth = ellipsisWidthAfter(span.Count);
				for (int attempt = 0; attempt < 4 && boxWidth > 0.0f; attempt++)
				{
					// The most characters that fit beside the ellipsis, found by halving (widthOf walks the
					// characters, so cutting one at a time would take time that grows with the square of a line).
					size_t low = 0, high = span.Count;
					while (low < high)
					{
						const size_t middle = (low + high + 1) / 2;
						if (widthOf(span.First, middle) + ellipsisWidth <= boxWidth)
							low = middle;
						else
							high = middle - 1;
					}
					span.Count = low;
					while (span.Count > 0 && IsSpace(characters[span.First + span.Count - 1].Codepoint))
						span.Count--;
					const float measured = ellipsisWidthAfter(span.Count);
					const bool fits = measured <= ellipsisWidth;
					ellipsisWidth = measured;
					if (fits)
						break;
				}
				// A line cut by the box's height alone still drops its last spaces before the "...".
				while (span.Count > 0 && IsSpace(characters[span.First + span.Count - 1].Codepoint))
					span.Count--;
				layout.Truncated = true;
				ellipsisFor[l] = static_cast<uint32_t>(span.Count > 0 ? span.First + span.Count - 1 : span.First);
			}
			TextLine line;
			line.Width = widthOf(span.First, span.Count) + ellipsisWidth;
			line.Begin = span.Count > 0 ? decoded[span.First].Offset : (span.First < decoded.size() ? decoded[span.First].Offset : text.Plain.size());
			line.End = span.Count > 0 ? decoded[span.First + span.Count - 1].Next : line.Begin;
			line.Baseline = lineTops[l] + lineMetrics[l].Ascent + verticalShift;
			layout.Lines.push_back(line);
			layout.Size.x = std::max(layout.Size.x, line.Width);
		}

		const float alignWidth = boxWidth > 0.0f ? boxWidth : layout.Size.x;
		for (size_t l = 0; l < lines.size(); l++)
		{
			TextLine& line = layout.Lines[l];
			if (settings.Alignment == TextAlignment::Center)
				line.Left = (alignWidth - line.Width) * 0.5f;
			else if (settings.Alignment == TextAlignment::Right)
				line.Left = alignWidth - line.Width;

			float pen = line.Left;
			const Span& span = lines[l];
			// Runs of underline, strikethrough and links, closed when the next character doesn't carry them on.
			struct Run
			{
				bool Open = false;
				float Start = 0.0f;
				float End = 0.0f;
				uint16_t Style = 0;
				int Link = -1;
				float Size = 0.0f;
				const Font* FontRef = nullptr;
				uint32_t First = 0, Last = 0;
			};
			Run underline, strike, link;
			const auto closeBar = [&](Run& run, bool isUnderline)
			{
				if (!run.Open)
					return;
				run.Open = false;
				// In the text's own units, so it suits world text in meters as well as screen text in pixels
				// (the screen keeps bars at least a pixel tall when it draws them).
				const float thickness = run.Size * 0.06f;
				const float y = isUnderline ? line.Baseline + run.Size * 0.1f : line.Baseline - run.Size * 0.28f;
				layout.Bars.push_back({ glm::vec2(run.Start, y - thickness * 0.5f), glm::vec2(run.End, y + thickness * 0.5f), run.Style, run.First, run.Last });
			};
			const auto closeLink = [&]()
			{
				if (!link.Open)
					return;
				link.Open = false;
				const float ascent = link.FontRef ? link.FontRef->GetAscender() * link.Size : link.Size;
				const float descent = link.FontRef ? -link.FontRef->GetDescender() * link.Size : link.Size * 0.25f;
				layout.LinkAreas.push_back({ glm::vec2(link.Start, line.Baseline - ascent), glm::vec2(link.End, line.Baseline + descent), link.Link,
					link.First });
			};

			const size_t total = span.Count + (ellipsis[l] ? 1 : 0);
			for (size_t c = 0; c < total; c++)
			{
				const bool isEllipsis = c == span.Count;
				const size_t index = isEllipsis ? ellipsisFor[l] : span.First + c;
				if (index >= count)
					break;
				const Measured& m = characters[index];
				const RichTextStyle& style = styleOf(index);
				const uint16_t styleIndex = text.CharacterStyles[index];
				if (c > 0 && !isEllipsis)
					pen += m.Kerning;
				const float start = pen;

				const auto emitGlyph = [&](uint32_t codepoint, float x)
				{
					if (!m.FontRef)
						return;
					const FontGlyph& glyph = m.FontRef->GetGlyph(codepoint == '\t' ? ' ' : codepoint);
					if (!glyph.Visible)
						return;
					RichTextGlyph out;
					out.Quad.Min = glm::vec2(x + glyph.PlaneMin.x * m.Size, line.Baseline - glyph.PlaneMax.y * m.Size);
					out.Quad.Max = glm::vec2(x + glyph.PlaneMax.x * m.Size, line.Baseline - glyph.PlaneMin.y * m.Size);
					out.Quad.UVMin = glyph.UVMin;
					out.Quad.UVMax = glyph.UVMax;
					out.Quad.Line = static_cast<uint32_t>(l);
					out.Family = style.Font;
					out.Face = faceOf(style);
					out.Style = styleIndex;
					out.Character = static_cast<uint32_t>(index);
					out.Size = m.Size;
					out.Baseline = line.Baseline;
					layout.Glyphs.push_back(out);
				};

				if (isEllipsis)
				{
					if (m.FontRef && m.FontRef->HasGlyph(c_Ellipsis))
					{
						emitGlyph(c_Ellipsis, pen);
						pen += m.FontRef->GetGlyph(c_Ellipsis).Advance * m.Size;
					}
					else if (m.FontRef)
					{
						for (int dot = 0; dot < 3; dot++)
						{
							emitGlyph('.', pen);
							pen += m.FontRef->GetGlyph('.').Advance * m.Size;
						}
					}
					break;
				}

				if (m.ImageSize.x > 0.0f)
				{
					RichTextGlyph out;
					out.Quad.Min = glm::vec2(pen, line.Baseline - m.ImageSize.y);
					out.Quad.Max = glm::vec2(pen + m.ImageSize.x, line.Baseline);
					out.Quad.UVMax = glm::vec2(1.0f);
					out.Quad.Line = static_cast<uint32_t>(l);
					out.Family = style.Font;
					out.Style = styleIndex;
					out.Character = static_cast<uint32_t>(index);
					out.Size = m.Size;
					out.Baseline = line.Baseline;
					layout.Glyphs.push_back(out);
				}
				else
				{
					emitGlyph(m.Codepoint, pen);
				}
				pen += m.Advance;

				// A bar reaches over a space only when a character after it carries it on, so spaces at a
				// line's end aren't underlined. A new style (another color or size) starts a new bar.
				const bool space = IsSpace(m.Codepoint);
				const auto extend = [&](Run& run, bool wanted, bool isUnderline)
				{
					if (!wanted || (run.Open && run.Style != styleIndex && !space))
						closeBar(run, isUnderline);
					if (!wanted || space)
						return;
					if (!run.Open)
					{
						run = Run { true, start, pen, styleIndex, -1, m.Size, m.FontRef, static_cast<uint32_t>(index), static_cast<uint32_t>(index) };
						return;
					}
					run.End = pen;
					run.Last = static_cast<uint32_t>(index);
					run.Size = std::max(run.Size, m.Size);
				};
				extend(underline, style.Underline, true);
				extend(strike, style.Strikethrough, false);
				if (style.Link != link.Link || !link.Open)
				{
					closeLink();
					if (style.Link >= 0)
						link = Run { true, start, pen, styleIndex, style.Link, m.Size, m.FontRef, static_cast<uint32_t>(index), static_cast<uint32_t>(index) };
				}
				else
				{
					link.End = pen;
					if (m.Size > link.Size)
					{
						link.Size = m.Size;
						link.FontRef = m.FontRef;
					}
				}
			}
			closeBar(underline, true);
			closeBar(strike, false);
			closeLink();
		}
		return layout;
	}

	RichTextCharacterLook GetRichTextCharacterLook(const RichText& text, const RichTextGlyph& glyph, const glm::vec4& baseColor, float time,
		int visibleCharacters, bool stillMotion)
	{
		RichTextCharacterLook look;
		const RichTextStyle& style = text.Styles[glyph.Style < text.Styles.size() ? glyph.Style : 0];
		look.Visible = visibleCharacters < 0 || glyph.Character < static_cast<uint32_t>(visibleCharacters);
		// A [color] takes the place of the text's color, but the text's alpha still fades it, as it does the rest.
		look.Color = style.HasColor ? glm::vec4(glm::vec3(style.Color), style.Color.a * baseColor.a) : baseColor;
		// An image keeps its own colors, tinted only by its tag's color, and fades with the text.
		if (style.Image >= 0 && static_cast<size_t>(style.Image) < text.Images.size())
		{
			const glm::vec4& tint = text.Images[static_cast<size_t>(style.Image)].Color;
			look.Color = glm::vec4(glm::vec3(tint), tint.a * baseColor.a);
		}
		if (style.Effects == 0)
			return look;

		// Godot's effects, with its pixel sizes scaled to this text's size.
		if (stillMotion)
			time = 0.0f;
		const float pixel = glyph.Size / c_GodotTextSize;
		const float x = glyph.Quad.Min.x / std::max(pixel, 1e-4f);
		const float index = static_cast<float>(glyph.Character);
		if (style.HasEffect(RichTextEffect::Wave) && !stillMotion)
		{
			const glm::vec3& v = style.EffectValues[static_cast<size_t>(RichTextEffect::Wave)];
			look.Offset.y += std::sin(time * v.y + x / 50.0f) * v.x / 10.0f * pixel;
		}
		if (style.HasEffect(RichTextEffect::Tornado) && !stillMotion)
		{
			const glm::vec3& v = style.EffectValues[static_cast<size_t>(RichTextEffect::Tornado)];
			look.Offset.x += std::sin(time * v.y + x / 50.0f) * v.x * pixel;
			look.Offset.y += std::cos(time * v.y + x / 50.0f) * v.x * pixel;
		}
		if (style.HasEffect(RichTextEffect::Shake) && !stillMotion)
		{
			const glm::vec3& v = style.EffectValues[static_cast<size_t>(RichTextEffect::Shake)];
			const uint32_t moment = static_cast<uint32_t>(std::max(std::floor(time * std::max(v.x, 0.0f)), 0.0f));
			const glm::vec2 jitter(Noise(glyph.Character, moment * 2u) * 2.0f - 1.0f, Noise(glyph.Character, moment * 2u + 1u) * 2.0f - 1.0f);
			look.Offset += jitter * v.y / 10.0f * pixel;
		}
		if (style.HasEffect(RichTextEffect::Rainbow))
		{
			const glm::vec3& v = style.EffectValues[static_cast<size_t>(RichTextEffect::Rainbow)];
			// As Godot 4: freq is how many rainbows fit in 50 pixels of text, and speed how fast they move along it.
			const float hue = std::max(v.x, 0.0f) * std::abs(time * style.RainbowSpeed + x / 50.0f);
			look.Color = glm::vec4(HsvToRgb(hue, std::clamp(v.y, 0.0f, 1.0f), std::clamp(v.z, 0.0f, 1.0f)), look.Color.a);
		}
		if (style.HasEffect(RichTextEffect::Pulse))
		{
			const glm::vec3& v = style.EffectValues[static_cast<size_t>(RichTextEffect::Pulse)];
			const float wave = std::sin(time * v.x * 6.2831853f) * 0.5f + 0.5f;
			look.Color *= glm::mix(glm::vec4(1.0f), style.PulseColor, Ease(wave, v.y));
		}
		if (style.HasEffect(RichTextEffect::Fade))
		{
			const glm::vec3& v = style.EffectValues[static_cast<size_t>(RichTextEffect::Fade)];
			look.Color.a *= std::clamp(1.0f - (index - v.x) / std::max(v.y, 1.0f), 0.0f, 1.0f);
		}
		return look;
	}

}
