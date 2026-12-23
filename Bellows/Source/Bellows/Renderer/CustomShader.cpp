#include "bwpch.h"
#include "Bellows/Renderer/CustomShader.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/ImportCache.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Serialization/BinaryStream.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <optional>
#include <regex>

namespace Bellows {

	namespace {

		double s_Time = 0.0;
		CustomShaders::CompileFunction s_Compiler = nullptr;
		std::atomic<uint64_t> s_NextID { 1 };

		constexpr uint32_t c_CompiledMagic = 0x48535742;	// "BWSH"
		constexpr size_t c_MaxSpirvWords = 4u * 1024u * 1024u;

		// FNV-1a over every stage's words: a damaged copy is refused rather than handed to the GPU driver,
		// which needn't survive broken SPIR-V.
		uint64_t ChecksumSpirv(const std::array<std::vector<uint32_t>, c_CustomShaderStageCount>& spirv)
		{
			uint64_t hash = 0xCBF29CE484222325ull;
			for (const std::vector<uint32_t>& stage : spirv)
			{
				for (const uint32_t word : stage)
				{
					for (int shift = 0; shift < 32; shift += 8)
					{
						hash ^= (word >> shift) & 0xFFu;
						hash *= 0x100000001B3ull;
					}
				}
				hash ^= stage.size();
				hash *= 0x100000001B3ull;
			}
			return hash;
		}

		// The names a shader's code reads and writes, which a setting can't take.
		constexpr std::string_view c_BuiltinNames[] = {
			"VERTEX", "NORMAL", "UV", "UV2", "COLOR", "TIME", "ALBEDO", "ALPHA", "METALLIC", "ROUGHNESS", "OCCLUSION",
			"EMISSION", "WORLD_POSITION", "VIEW_DIR", "FRONT_FACING", "LIGHT_DIRECTION", "LIGHT_COLOR", "main", "vertex", "surface",
		};

		bool IsIdentifier(std::string_view text)
		{
			if (text.empty() || !(std::isalpha(static_cast<unsigned char>(text[0])) || text[0] == '_'))
				return false;
			return std::all_of(text.begin(), text.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
		}

		bool StartsWith(std::string_view text, std::string_view prefix)
		{
			return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
		}

		std::string_view Trim(std::string_view text)
		{
			while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
				text.remove_prefix(1);
			while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
				text.remove_suffix(1);
			return text;
		}

		std::optional<float> ParseNumber(std::string_view text)
		{
			text = Trim(text);
			if (!text.empty() && text.back() == 'f')
				text.remove_suffix(1);
			if (!text.empty() && text.front() == '+')
				text.remove_prefix(1);
			float value = 0.0f;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
			if (error != std::errc() || end != text.data() + text.size() || !std::isfinite(value))
				return std::nullopt;
			return value;
		}

		// A top-level piece of a .bshader: a declaration, a function, or a preprocessor line.
		struct TopLevelItem
		{
			std::string Text;		// As written, comments and all
			std::string Code;		// Comments taken out and spaces squeezed, for reading what it is
			uint32_t Line = 1;		// Of its first character
			bool Preprocessor = false;
		};

		// Splits a .bshader into its top-level pieces: what ends at a ';' or a closing brace outside
		// braces, and preprocessor lines. Comments go with the piece they're in.
		std::vector<TopLevelItem> SplitTopLevel(std::string_view text, std::vector<ShaderMessage>& errors)
		{
			std::vector<TopLevelItem> items;
			TopLevelItem current;
			bool started = false;
			int depth = 0;
			uint32_t line = 1;
			bool lastWasSpace = true;

			auto finish = [&]()
			{
				if (started && !Trim(current.Code).empty())
				{
					current.Code = std::string(Trim(current.Code));
					items.push_back(std::move(current));
				}
				current = TopLevelItem();
				started = false;
				lastWasSpace = true;
			};
			auto addCode = [&](char c)
			{
				if (std::isspace(static_cast<unsigned char>(c)))
				{
					if (!lastWasSpace)
						current.Code += ' ';
					lastWasSpace = true;
				}
				else
				{
					current.Code += c;
					lastWasSpace = false;
				}
			};

			size_t i = 0;
			bool lineStart = true;
			uint32_t braceLine = 0;
			while (i < text.size())
			{
				const char c = text[i];
				// A preprocessor line at the top level stands on its own.
				if (depth == 0 && lineStart && c == '#')
				{
					finish();
					TopLevelItem directive;
					directive.Line = line;
					directive.Preprocessor = true;
					while (i < text.size() && text[i] != '\n')
					{
						if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == '\n')
						{
							directive.Text += "\\\n";
							i += 2;
							line++;
							continue;
						}
						directive.Text += text[i++];
					}
					directive.Code = std::string(Trim(directive.Text));
					items.push_back(std::move(directive));
					continue;
				}

				if (c == '/' && i + 1 < text.size() && text[i + 1] == '/')
				{
					const size_t end = text.find('\n', i);
					const size_t stop = end == std::string_view::npos ? text.size() : end;
					if (started)
						current.Text.append(text.substr(i, stop - i));
					i = stop;
					continue;
				}
				if (c == '/' && i + 1 < text.size() && text[i + 1] == '*')
				{
					const size_t end = text.find("*/", i + 2);
					const size_t stop = end == std::string_view::npos ? text.size() : end + 2;
					if (end == std::string_view::npos)
						errors.push_back({ line, "A /* comment is never closed with */" });
					const std::string_view comment = text.substr(i, stop - i);
					if (started)
						current.Text.append(comment);
					line += static_cast<uint32_t>(std::count(comment.begin(), comment.end(), '\n'));
					if (started)
						addCode(' ');
					i = stop;
					continue;
				}

				if (c == '\n')
				{
					line++;
					lineStart = true;
				}
				else if (!std::isspace(static_cast<unsigned char>(c)))
				{
					lineStart = false;
				}

				if (!started && !std::isspace(static_cast<unsigned char>(c)))
				{
					started = true;
					current.Line = line;
				}
				if (started)
				{
					current.Text += c;
					addCode(c);
				}

				if (c == '{')
				{
					if (depth == 0)
						braceLine = line;
					depth++;
				}
				else if (c == '}')
				{
					depth--;
					if (depth < 0)
					{
						errors.push_back({ line, "There's a '}' with no '{' before it" });
						depth = 0;
					}
					else if (depth == 0 && !StartsWith(Trim(current.Code), "struct"))
					{
						// A function ends at its closing brace; a struct carries on to its ';'.
						i++;
						finish();
						continue;
					}
				}
				else if (c == ';' && depth == 0)
				{
					i++;
					finish();
					continue;
				}
				i++;
			}
			if (depth > 0)
				errors.push_back({ braceLine, "A '{' here is never closed with '}'" });
			else if (started && !Trim(current.Code).empty())
				errors.push_back({ current.Line, "This line needs a ';' at its end" });
			return items;
		}

		std::string LineMark(uint32_t line, std::string_view fileName)
		{
			return "#line " + std::to_string(line) + " \"" + std::string(fileName) + "\"\n";
		}

		std::optional<ShaderSettingType> SettingTypeFromName(std::string_view name)
		{
			if (name == "float") return ShaderSettingType::Float;
			if (name == "int") return ShaderSettingType::Int;
			if (name == "bool") return ShaderSettingType::Bool;
			if (name == "vec2") return ShaderSettingType::Vec2;
			if (name == "vec3") return ShaderSettingType::Vec3;
			if (name == "vec4") return ShaderSettingType::Vec4;
			if (name == "sampler2D") return ShaderSettingType::Texture;
			return std::nullopt;
		}

		const char* SettingTypeName(ShaderSettingType type)
		{
			switch (type)
			{
				case ShaderSettingType::Float: return "float";
				case ShaderSettingType::Int: return "int";
				case ShaderSettingType::Bool: return "bool";
				case ShaderSettingType::Vec2: return "vec2";
				case ShaderSettingType::Vec3: return "vec3";
				case ShaderSettingType::Vec4: return "vec4";
				case ShaderSettingType::Texture: return "sampler2D";
			}
			return "float";
		}

		// std140: a scalar takes 4 bytes on a 4-byte boundary, a vec2 8 on 8, a vec3 12 on 16, a vec4 16 on 16.
		void SettingSize(ShaderSettingType type, uint32_t& size, uint32_t& alignment)
		{
			switch (type)
			{
				case ShaderSettingType::Vec2: size = 8; alignment = 8; return;
				case ShaderSettingType::Vec3: size = 12; alignment = 16; return;
				case ShaderSettingType::Vec4: size = 16; alignment = 16; return;
				default: size = 4; alignment = 4; return;
			}
		}

		// Splits "source_color, range(0, 1)" at commas outside brackets, trimmed.
		std::vector<std::string> SplitHints(const std::string& text)
		{
			std::vector<std::string> hints;
			std::string current;
			int depth = 0;
			for (const char c : text)
			{
				if (c == '(')
					depth++;
				else if (c == ')')
					depth--;
				if (c == ',' && depth == 0)
				{
					hints.emplace_back(Trim(current));
					current.clear();
				}
				else
					current += c;
			}
			hints.emplace_back(Trim(current));
			return hints;
		}

		// "uniform vec4 tint : color = vec4(1.0, 0.5, 0.0, 1.0)", without its ';'. A setting can have several
		// hints, split by commas. Godot's hint names are taken too (source_color, hint_range,
		// hint_default_white, hint_default_black, hint_normal), to ease porting.
		std::optional<ShaderSetting> ParseSetting(const std::string& code, uint32_t line, std::vector<ShaderMessage>& errors)
		{
			static const std::regex pattern(R"(^uniform\s+(\w+)\s+(\w+)\s*(?::\s*([^=]*?)\s*)?(?:=\s*(.+?))?\s*$)");
			std::smatch match;
			if (!std::regex_match(code, match, pattern))
			{
				errors.push_back({ line, "A setting is written 'uniform <type> <name>', with optional ': <hints>' and '= <default>'" });
				return std::nullopt;
			}

			ShaderSetting setting;
			setting.Line = line;
			setting.Name = match[2].str();
			const std::optional<ShaderSettingType> type = SettingTypeFromName(match[1].str());
			if (!type)
			{
				errors.push_back({ line, "'" + match[1].str() + "' isn't a setting type: use float, int, bool, vec2, vec3, vec4 or sampler2D" });
				return std::nullopt;
			}
			setting.Type = *type;

			// The hints
			const bool isTexture = setting.Type == ShaderSettingType::Texture;
			const bool hasHints = match[3].matched && !Trim(match[3].str()).empty();
			if (match[3].matched && !hasHints)
			{
				errors.push_back({ line, "A ':' is followed by a hint, such as color or range(0, 1)" });
				return std::nullopt;
			}
			bool hasTextureDefault = false;
			for (const std::string& hintText : hasHints ? SplitHints(match[3].str()) : std::vector<std::string>())
			{
				static const std::regex hintPattern(R"(^(\w+)\s*(?:\(([^()]*)\))?$)");
				std::smatch hintMatch;
				if (!std::regex_match(hintText, hintMatch, hintPattern))
				{
					errors.push_back({ line, "'" + hintText + "' isn't a hint: hints are split by commas, such as 'color' or 'range(0, 1)'" });
					return std::nullopt;
				}
				const std::string hint = hintMatch[1].str();
				const std::string hintArguments = hintMatch[2].str();
				const bool isRange = hint == "range" || hint == "hint_range";
				if (!isRange && hintMatch[2].matched)
				{
					errors.push_back({ line, "The hint '" + hint + "' takes nothing in brackets" });
					return std::nullopt;
				}
				if ((hint == "color" || hint == "source_color") && setting.Hint == ShaderSettingHint::None)
				{
					// A color texture's pixels are sRGB, as a color picker's are; other textures are read as data.
					if (setting.Type != ShaderSettingType::Vec3 && setting.Type != ShaderSettingType::Vec4 && !isTexture)
					{
						errors.push_back({ line, "Only a vec3, vec4 or sampler2D setting can be a color" });
						return std::nullopt;
					}
					setting.Hint = ShaderSettingHint::Color;
				}
				else if (isRange && setting.Hint == ShaderSettingHint::None)
				{
					if (setting.Type != ShaderSettingType::Float && setting.Type != ShaderSettingType::Int)
					{
						errors.push_back({ line, "Only a float or int setting can have a range" });
						return std::nullopt;
					}
					const size_t comma = hintArguments.find(',');
					const std::optional<float> low = comma == std::string::npos ? std::nullopt : ParseNumber(std::string_view(hintArguments).substr(0, comma));
					std::string_view rest = comma == std::string::npos ? std::string_view() : std::string_view(hintArguments).substr(comma + 1);
					// Godot's hint_range takes a step as a third number; the editor's slider doesn't need it.
					if (const size_t secondComma = rest.find(','); secondComma != std::string_view::npos)
						rest = rest.substr(0, secondComma);
					const std::optional<float> high = rest.empty() ? std::nullopt : ParseNumber(rest);
					if (!low || !high || *high <= *low)
					{
						errors.push_back({ line, "A range is written 'range(low, high)', with high above low" });
						return std::nullopt;
					}
					setting.Hint = ShaderSettingHint::Range;
					setting.Min = *low;
					setting.Max = *high;
				}
				else if (isTexture && !hasTextureDefault && (hint == "white" || hint == "hint_default_white"))
				{
					setting.TextureDefault = ShaderTextureDefault::White;
					hasTextureDefault = true;
				}
				else if (isTexture && !hasTextureDefault && (hint == "black" || hint == "hint_default_black"))
				{
					setting.TextureDefault = ShaderTextureDefault::Black;
					hasTextureDefault = true;
				}
				else if (isTexture && !hasTextureDefault && (hint == "normal" || hint == "hint_normal"))
				{
					setting.TextureDefault = ShaderTextureDefault::Normal;
					hasTextureDefault = true;
				}
				else if (isTexture && (hint.starts_with("filter_") || hint.starts_with("repeat_")))
				{
					errors.push_back({ line, "'" + hint + "': custom textures are read with the material's Texture Filter, Wrap U and Wrap V, set in the Inspector" });
					return std::nullopt;
				}
				else if (hint == "color" || hint == "source_color" || isRange || hint == "white" || hint == "hint_default_white"
					|| hint == "black" || hint == "hint_default_black" || hint == "normal" || hint == "hint_normal")
				{
					errors.push_back({ line, "The hint '" + hint + "' can't be used here: it's used once a setting, and a texture has one of white, black or normal" });
					return std::nullopt;
				}
				else
				{
					errors.push_back({ line, isTexture
						? "'" + hint + "' isn't a texture hint: use color (its pixels are colors) and one of white, black or normal (what it reads with no texture)"
						: "'" + hint + "' isn't a hint: use color (vec3, vec4) or range(low, high) (float, int)" });
					return std::nullopt;
				}
			}
			if (isTexture && setting.Hint == ShaderSettingHint::Color && setting.TextureDefault == ShaderTextureDefault::Normal)
			{
				errors.push_back({ line, "A normal map's pixels are directions, not colors: use normal without color" });
				return std::nullopt;
			}

			// The default
			const uint32_t components = setting.GetComponentCount();
			if (setting.Hint == ShaderSettingHint::Color)
				setting.Default = glm::vec4(1.0f);
			else if (setting.Hint == ShaderSettingHint::Range)
				setting.Default = glm::vec4(setting.Min);
			const std::string defaultText = std::string(Trim(match[4].str()));
			if (!defaultText.empty())
			{
				if (setting.Type == ShaderSettingType::Texture)
				{
					errors.push_back({ line, "A texture setting has no '= default': give its hint (white, black or normal) instead" });
					return std::nullopt;
				}
				if (setting.Type == ShaderSettingType::Bool)
				{
					if (defaultText != "true" && defaultText != "false")
					{
						errors.push_back({ line, "A bool setting's default is true or false" });
						return std::nullopt;
					}
					setting.Default = glm::vec4(defaultText == "true" ? 1.0f : 0.0f);
				}
				else if (components == 1)
				{
					const std::optional<float> value = ParseNumber(defaultText);
					if (!value || (setting.Type == ShaderSettingType::Int && *value != std::floor(*value)))
					{
						errors.push_back({ line, setting.Type == ShaderSettingType::Int ? "An int setting's default is a whole number"
							: "A float setting's default is a number, like 1.0" });
						return std::nullopt;
					}
					setting.Default = glm::vec4(*value);
				}
				else
				{
					// vecN(a, b, ...) with N numbers, or one for all of them.
					const std::string typeName = SettingTypeName(setting.Type);
					const size_t open = defaultText.find('(');
					const bool shaped = StartsWith(defaultText, typeName) && open == typeName.size() && defaultText.back() == ')';
					std::vector<float> values;
					bool good = shaped;
					if (shaped)
					{
						std::string_view inside = std::string_view(defaultText).substr(open + 1, defaultText.size() - open - 2);
						while (good)
						{
							const size_t comma = inside.find(',');
							const std::optional<float> value = ParseNumber(inside.substr(0, comma));
							if (!value)
								good = false;
							else
								values.push_back(*value);
							if (comma == std::string_view::npos)
								break;
							inside.remove_prefix(comma + 1);
						}
					}
					if (!good || (values.size() != 1 && values.size() != components))
					{
						errors.push_back({ line, "A " + typeName + " setting's default is written " + typeName + "(" + std::to_string(components) + " numbers) or "
							+ typeName + "(one number for all)" });
						return std::nullopt;
					}
					for (uint32_t c = 0; c < components; c++)
						setting.Default[static_cast<int>(c)] = values.size() == 1 ? values[0] : values[c];
				}
			}
			return setting;
		}

		std::string ReadTopLevelFunction(const TopLevelItem& item, std::string_view fileName, uint32_t& bodyLine)
		{
			const size_t open = item.Text.find('{');
			const size_t close = item.Text.rfind('}');
			bodyLine = item.Line + static_cast<uint32_t>(std::count(item.Text.begin(), item.Text.begin() + static_cast<std::ptrdiff_t>(open), '\n'));
			return LineMark(bodyLine, fileName) + item.Text.substr(open + 1, close - open - 1) + "\n";
		}

	}

	const char* GetCustomShaderStageFile(CustomShaderStage stage)
	{
		switch (stage)
		{
			case CustomShaderStage::MeshVertex: return "Mesh.vert";
			case CustomShaderStage::SkinnedVertex: return "MeshSkinned.vert";
			case CustomShaderStage::Prepass: return "DepthNormal.frag";
			case CustomShaderStage::Surface: return "PBR.frag";
			case CustomShaderStage::ShadowVertex: return "Shadow.vert";
			case CustomShaderStage::ShadowSkinnedVertex: return "ShadowSkinned.vert";
			case CustomShaderStage::Shadow: return "Shadow.frag";
			case CustomShaderStage::Count: break;
		}
		return "";
	}

	bool IsCustomShaderVertexStage(CustomShaderStage stage)
	{
		return stage == CustomShaderStage::MeshVertex || stage == CustomShaderStage::SkinnedVertex || stage == CustomShaderStage::ShadowVertex
			|| stage == CustomShaderStage::ShadowSkinnedVertex;
	}

	uint32_t ShaderSetting::GetComponentCount() const
	{
		switch (Type)
		{
			case ShaderSettingType::Vec2: return 2;
			case ShaderSettingType::Vec3: return 3;
			case ShaderSettingType::Vec4: return 4;
			case ShaderSettingType::Texture: return 0;
			default: return 1;
		}
	}

	const ShaderSetting* ShaderDescription::FindSetting(std::string_view name) const
	{
		for (const ShaderSetting& setting : Settings)
		{
			if (setting.Name == name)
				return &setting;
		}
		return nullptr;
	}

	namespace CustomShaders {

		std::string_view GetBlankSource()
		{
			return
				"shader_type surface;\n"
				"\n"
				"// Settings: each one shows in the Inspector of a material that uses this shader.\n"
				"uniform vec4 tint : color = vec4(1.0, 1.0, 1.0, 1.0);\n"
				"\n"
				"// Runs for each corner of the mesh (you can leave it out). It can change VERTEX, NORMAL, UV and COLOR,\n"
				"// in the model's own space, and read TIME (seconds).\n"
				"void vertex() {\n"
				"}\n"
				"\n"
				"// Runs for each pixel of the surface. It starts with the material's look and can change ALBEDO, ALPHA,\n"
				"// METALLIC, ROUGHNESS, OCCLUSION, EMISSION and NORMAL, and read UV, COLOR, TIME, WORLD_POSITION and VIEW_DIR.\n"
				"void surface() {\n"
				"\tALBEDO *= tint.rgb;\n"
				"\tALPHA *= tint.a;\n"
				"}\n";
		}

		ShaderDescription Parse(std::string_view text)
		{
			ShaderDescription description;
			std::vector<ShaderMessage>& errors = description.Errors;
			if (text.size() > c_MaxSourceBytes)
			{
				errors.push_back({ 0, "A custom shader is at most " + std::to_string(c_MaxSourceBytes / 1024) + " KB" });
				return description;
			}

			// Code goes in under a placeholder file name; MakeInclude puts the real one in.
			constexpr std::string_view placeholder = "\x01";
			bool kindSeen = false;
			bool surfaceSeen = false;
			uint32_t settingsBytes = 0;
			for (const TopLevelItem& item : SplitTopLevel(text, errors))
			{
				const std::string& code = item.Code;
				if (item.Preprocessor)
				{
					for (std::string_view refused : { "#version", "#extension", "#include" })
					{
						if (StartsWith(code, refused))
							errors.push_back({ item.Line, "Bellows adds " + std::string(refused) + " itself: take this line out" });
					}
					description.Helpers += LineMark(item.Line, placeholder) + item.Text + "\n";
					continue;
				}

				std::string statement = code;
				if (!statement.empty() && statement.back() == ';')
					statement = std::string(Trim(std::string_view(statement).substr(0, statement.size() - 1)));

				if (StartsWith(statement, "shader_type ") || statement == "shader_type")
				{
					const std::string kind = std::string(Trim(std::string_view(statement).substr(std::string_view("shader_type").size())));
					if (kindSeen)
						errors.push_back({ item.Line, "A shader has one shader_type line" });
					else if (kind == "spatial")
						errors.push_back({ item.Line, "'spatial' is Godot's name: a Bellows shader for meshes starts 'shader_type surface;', and Godot's fragment() is surface() here" });
					else if (kind != "surface")
						errors.push_back({ item.Line, "'" + kind + "' isn't a shader type Bellows has: this one starts 'shader_type surface;'" });
					kindSeen = true;
				}
				else if (StartsWith(statement, "render_mode "))
				{
					std::string_view modes = std::string_view(statement).substr(std::string_view("render_mode ").size());
					while (!modes.empty())
					{
						const size_t comma = modes.find(',');
						const std::string mode = std::string(Trim(modes.substr(0, comma)));
						if (mode == "unlit")
							description.Unlit = true;
						else
							errors.push_back({ item.Line, "'" + mode + "' isn't a render mode: the one Bellows has is unlit" });
						if (comma == std::string_view::npos)
							break;
						modes.remove_prefix(comma + 1);
					}
				}
				else if (StartsWith(statement, "uniform "))
				{
					std::optional<ShaderSetting> setting = ParseSetting(statement, item.Line, errors);
					if (!setting)
						continue;
					const std::string& name = setting->Name;
					const bool builtin = std::find(std::begin(c_BuiltinNames), std::end(c_BuiltinNames), name) != std::end(c_BuiltinNames);
					const bool engineName = StartsWith(name, "gl_") || StartsWith(name, "Bellows") || (name.size() > 2 && name[1] == '_'
						&& (name[0] == 'u' || name[0] == 'v' || name[0] == 'a' || name[0] == 'o' || name[0] == 's'));
					if (!IsIdentifier(name) || builtin || engineName)
					{
						errors.push_back({ item.Line, "'" + name + "' is a name the shader already uses: give the setting another name" });
						continue;
					}
					if (description.FindSetting(name))
					{
						errors.push_back({ item.Line, "There's already a setting named '" + name + "'" });
						continue;
					}
					if (setting->Type == ShaderSettingType::Texture)
					{
						if (description.TextureCount >= c_MaxTextures)
						{
							errors.push_back({ item.Line, "A shader has at most " + std::to_string(c_MaxTextures) + " texture settings" });
							continue;
						}
						setting->TextureSlot = description.TextureCount++;
					}
					else
					{
						uint32_t size = 0;
						uint32_t alignment = 0;
						SettingSize(setting->Type, size, alignment);
						const uint32_t offset = (settingsBytes + alignment - 1) / alignment * alignment;
						if (offset + size > c_MaxSettingsBytes)
						{
							errors.push_back({ item.Line, "A shader's number settings fit in " + std::to_string(c_MaxSettingsBytes)
								+ " bytes (16 vec4s): this one is past it" });
							continue;
						}
						setting->Offset = offset;
						settingsBytes = offset + size;
					}
					description.Settings.push_back(std::move(*setting));
				}
				else if (StartsWith(statement, "layout") || StartsWith(statement, "in ") || StartsWith(statement, "out ") || StartsWith(statement, "varying ")
					|| StartsWith(statement, "attribute ") || StartsWith(statement, "buffer "))
				{
					errors.push_back({ item.Line, "Bellows sets up a shader's inputs and outputs: settings are 'uniform', and vertex() and surface() use "
						"the names VERTEX, NORMAL, UV, ALBEDO and so on" });
				}
				else
				{
					// A function: vertex() and surface() are the shader's own; anything else is a helper.
					static const std::regex functionPattern(R"(^(\w+)\s+(\w+)\s*\(([^)]*)\)\s*\{)");
					std::smatch function;
					const bool isFunction = std::regex_search(code, function, functionPattern) && code.back() == '}';
					const std::string name = isFunction ? function[2].str() : std::string();
					if (name == "vertex" || name == "surface")
					{
						const std::string arguments = std::string(Trim(function[3].str()));
						if (function[1].str() != "void" || !(arguments.empty() || arguments == "void"))
						{
							errors.push_back({ item.Line, "It's written 'void " + name + "()': it takes nothing and gives back nothing" });
							continue;
						}
						uint32_t bodyLine = 0;
						if (name == "vertex")
						{
							if (description.HasVertex)
								errors.push_back({ item.Line, "There's already a vertex() function" });
							description.VertexBody = ReadTopLevelFunction(item, placeholder, bodyLine);
							description.HasVertex = true;
						}
						else
						{
							if (surfaceSeen)
								errors.push_back({ item.Line, "There's already a surface() function" });
							description.SurfaceBody = ReadTopLevelFunction(item, placeholder, bodyLine);
							surfaceSeen = true;
						}
					}
					else if (name == "fragment")
						errors.push_back({ item.Line, "Godot's fragment() is called surface() here: rename it 'void surface()'" });
					else if (name == "light")
						errors.push_back({ item.Line, "Bellows lights the surface itself, so there's no light() function: read LIGHT_DIRECTION and "
							"LIGHT_COLOR in surface() (with render_mode unlit) for a look of your own" });
					else
					{
						description.Helpers += LineMark(item.Line, placeholder) + item.Text + "\n";
					}
				}
			}

			if (!kindSeen)
				errors.insert(errors.begin(), { 1, "A custom shader starts with 'shader_type surface;'" });
			if (!surfaceSeen)
				errors.push_back({ 0, "A surface shader needs a 'void surface()' function" });
			description.BlockSize = (settingsBytes + 15u) / 16u * 16u;
			return description;
		}

		std::string MakeInclude(const ShaderDescription& description, CustomShaderStage stage, std::string_view fileName)
		{
			auto named = [&](const std::string& code)
			{
				// File names are written into #line marks: a quote or backslash would end the mark's string.
				std::string safeName;
				for (char c : fileName)
					safeName += (c == '"' || c == '\\' || static_cast<unsigned char>(c) < 32) ? '_' : c;
				std::string text = code;
				const std::string placeholder = "\"\x01\"";
				for (size_t at = text.find(placeholder); at != std::string::npos; at = text.find(placeholder, at + safeName.size() + 2))
					text.replace(at, placeholder.size(), "\"" + safeName + "\"");
				return text;
			};

			const bool vertexStage = IsCustomShaderVertexStage(stage);
			std::string include;
			include += "// Made by Bellows from " + std::string(fileName) + " for " + GetCustomShaderStageFile(stage) + ": its settings, the names it uses and its code.\n";
			include += "#ifndef BELLOWS_CUSTOM_GLSL\n#define BELLOWS_CUSTOM_GLSL\n\n";
			include += std::string("#define BELLOWS_CUSTOM_UNLIT ") + (description.Unlit ? "true" : "false") + "\n\n";

			include += "layout(set = 1, binding = " + std::to_string(c_SettingsBinding) + ", std140) uniform BellowsCustomSettings\n{\n";
			bool anyNumber = false;
			for (const ShaderSetting& setting : description.Settings)
			{
				if (setting.Type == ShaderSettingType::Texture)
					continue;
				include += std::string("\t") + SettingTypeName(setting.Type) + " " + setting.Name + ";\n";
				anyNumber = true;
			}
			if (!anyNumber)
				include += "\tfloat BellowsCustomUnused;\n";
			include += "};\n";

			if (description.TextureCount > 0)
			{
				// The shadow vertex shaders don't declare the material's sampler; every other stage does.
				if (stage == CustomShaderStage::ShadowVertex || stage == CustomShaderStage::ShadowSkinnedVertex)
					include += "layout(set = 1, binding = 6) uniform sampler s_Material;\n";
				for (const ShaderSetting& setting : description.Settings)
				{
					if (setting.Type != ShaderSettingType::Texture)
						continue;
					const std::string slot = std::to_string(setting.TextureSlot);
					include += "layout(set = 1, binding = " + std::to_string(c_FirstTextureBinding + setting.TextureSlot) + ") uniform texture2D BellowsCustomTexture"
						+ slot + ";\n";
					include += "#define " + setting.Name + " sampler2D(BellowsCustomTexture" + slot + ", s_Material)\n";
				}
			}

			include += "\nvec3 VERTEX;\nvec3 NORMAL;\nvec2 UV;\nvec4 COLOR;\nfloat TIME;\n";
			include += "vec3 ALBEDO;\nfloat ALPHA;\nfloat METALLIC;\nfloat ROUGHNESS;\nfloat OCCLUSION;\nvec3 EMISSION;\n";
			include += "vec2 UV2;\nvec3 WORLD_POSITION;\nvec3 VIEW_DIR;\nbool FRONT_FACING;\nvec3 LIGHT_DIRECTION;\nvec3 LIGHT_COLOR;\n\n";

			include += named(description.Helpers);
			include += "\nvoid BellowsCustomVertex()\n{\n" + named(description.VertexBody) + "}\n";
			if (!vertexStage)
				include += "\nvoid BellowsCustomSurface()\n{\n" + named(description.SurfaceBody) + "}\n";
			include += "\n#endif\n";
			return include;
		}

		void SetCompiler(CompileFunction compile)
		{
			s_Compiler = compile;
		}

		bool HasCompiler()
		{
			return s_Compiler != nullptr;
		}

		float GetTime()
		{
			return static_cast<float>(s_Time);
		}

		void AdvanceTime(double seconds)
		{
			if (std::isfinite(seconds) && seconds > 0.0)
				s_Time = std::fmod(s_Time + seconds, c_TimeRollover);
		}

		std::vector<std::string> FilterCompileErrors(std::string_view errors, std::string_view fileName)
		{
			std::vector<std::string> all;
			std::vector<std::string> ours;
			const std::string marker = std::string(fileName) + ":";
			while (!errors.empty())
			{
				const size_t end = errors.find('\n');
				std::string_view line = Trim(errors.substr(0, end));
				errors = end == std::string_view::npos ? std::string_view() : errors.substr(end + 1);
				if (line.empty() || line.find("compilation errors") != std::string_view::npos || line.find("compilation terminated") != std::string_view::npos)
					continue;
				for (std::string_view prefix : { "ERROR: ", "WARNING: " })
				{
					if (StartsWith(line, prefix))
						line.remove_prefix(prefix.size());
				}
				const std::string text = std::string(Trim(line));
				all.push_back(text);
				if (StartsWith(text, marker))
					ours.push_back(text);
			}
			return ours.empty() ? all : ours;
		}

	}

	Ref<CustomShader> CustomShader::Load(const std::string& assetPath)
	{
		return Load(assetPath, AssetManager::GetAbsolutePath(assetPath));
	}

	Ref<CustomShader> CustomShader::Load(const std::string& assetPath, const std::filesystem::path& file)
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(file);
		if (!text)
		{
			Ref<CustomShader> missing(new CustomShader(assetPath, "shader_type surface; void surface() {}"));
			missing->m_Ready = false;
			missing->m_Errors = { assetPath + " can't be read" };
			return missing;
		}

		Ref<CustomShader> shader(new CustomShader(assetPath, *text));
		if (!shader->m_Description.IsValid())
			return shader;

		const std::filesystem::path cachePath = ImportCache::GetPath(file, "shader", CustomShaders::c_ImportVersion, GetCacheDetails(), ".bshaderc");
		if (!cachePath.empty())
		{
			const Buffer cached = ImportCache::Read(cachePath);
			if (cached && LoadCompiled(std::span<const uint8_t>(cached.Data(), static_cast<size_t>(cached.Size())), shader->m_Spirv))
			{
				shader->m_Ready = true;
				return shader;
			}
		}

		if (!CustomShaders::HasCompiler())
		{
			shader->m_Errors = { assetPath + " hasn't been compiled: open the project in the MageCap Bellows editor once, which compiles its shaders" };
			return shader;
		}
		if (shader->Compile() && !cachePath.empty() && !ImportCache::IsReadOnly(cachePath))
			ImportCache::Write(cachePath, SaveCompiled(shader->m_Spirv), "the compiled shader " + assetPath);
		return shader;
	}

	Ref<CustomShader> CustomShader::FromSource(const std::string& assetPath, std::string_view text)
	{
		Ref<CustomShader> shader(new CustomShader(assetPath, text));
		if (shader->m_Description.IsValid())
		{
			if (CustomShaders::HasCompiler())
				shader->Compile();
			else
				shader->m_Errors = { assetPath + " hasn't been compiled: there's no shader compiler here" };
		}
		return shader;
	}

	CustomShader::CustomShader(std::string path, std::string_view text)
		: m_Path(std::move(path)), m_Description(CustomShaders::Parse(text)), m_ID(s_NextID++)
	{
		const std::string fileName = std::filesystem::path(m_Path).filename().string();
		for (const ShaderMessage& message : m_Description.Errors)
			m_Errors.push_back(message.Line > 0 ? fileName + ":" + std::to_string(message.Line) + ": " + message.Text : fileName + ": " + message.Text);
	}

	bool CustomShader::Compile()
	{
		const std::string fileName = std::filesystem::path(m_Path).filename().string();
		m_Errors.clear();
		for (size_t index = 0; index < c_CustomShaderStageCount; index++)
		{
			const CustomShaderStage stage = static_cast<CustomShaderStage>(index);
			CustomShaders::CompileResult result = s_Compiler(stage, CustomShaders::MakeInclude(m_Description, stage, fileName));
			if (result.Spirv.empty())
			{
				m_Errors = CustomShaders::FilterCompileErrors(result.Errors, fileName);
				if (m_Errors.empty())
					m_Errors.push_back(fileName + ": didn't compile for " + GetCustomShaderStageFile(stage));
				// Helpers go into the vertex stages too, where pixel-only words don't exist: say where they can go.
				if (IsCustomShaderVertexStage(stage))
				{
					for (std::string& error : m_Errors)
					{
						for (const char* word : { "discard", "dFdx", "dFdy", "fwidth" })
						{
							if (error.find(word) != std::string::npos)
							{
								error += std::string(" (") + word + " works only for pixels: use it inside surface() itself, not in vertex() or a helper)";
								break;
							}
						}
					}
				}
				for (std::vector<uint32_t>& spirv : m_Spirv)
					spirv.clear();
				m_Ready = false;
				return false;
			}
			m_Spirv[index] = std::move(result.Spirv);
		}
		m_Ready = true;
		return true;
	}

	void CustomShader::TakeFrom(CustomShader& newer)
	{
		m_Description = std::move(newer.m_Description);
		m_Spirv = std::move(newer.m_Spirv);
		m_Shaders = {};
		m_Errors = std::move(newer.m_Errors);
		m_Ready = newer.m_Ready;
		// A new ID makes the renderer build pipelines for the new code and materials bind its settings again.
		m_ID = newer.m_ID;
		newer.m_Ready = false;
	}

	nvrhi::IShader* CustomShader::GetShader(CustomShaderStage stage)
	{
		if (!m_Ready)
			return nullptr;
		nvrhi::ShaderHandle& shader = m_Shaders[static_cast<size_t>(stage)];
		if (!shader)
		{
			const std::vector<uint32_t>& spirv = m_Spirv[static_cast<size_t>(stage)];
			nvrhi::ShaderDesc desc;
			desc.shaderType = IsCustomShaderVertexStage(stage) ? nvrhi::ShaderType::Vertex : nvrhi::ShaderType::Pixel;
			desc.debugName = m_Path + " (" + GetCustomShaderStageFile(stage) + ")";
			desc.entryName = "main";
			shader = Renderer::GetDevice()->createShader(desc, spirv.data(), spirv.size() * sizeof(uint32_t));
			if (!shader)
			{
				BW_CORE_ERROR("The GPU refused the custom shader '{}' for {}", m_Path, GetCustomShaderStageFile(stage));
				m_Ready = false;
				m_Errors = { m_Path + ": the GPU refused it" };
			}
		}
		return shader;
	}

	std::vector<uint8_t> CustomShader::SaveCompiled(const std::array<std::vector<uint32_t>, c_CustomShaderStageCount>& spirv)
	{
		BinaryWriter writer;
		writer.Write(c_CompiledMagic);
		writer.Write(CustomShaders::c_ImportVersion);
		writer.Write(static_cast<uint32_t>(c_CustomShaderStageCount));
		for (const std::vector<uint32_t>& stage : spirv)
			writer.WriteArray(stage);
		writer.Write(ChecksumSpirv(spirv));
		return writer.TakeBytes();
	}

	bool CustomShader::LoadCompiled(std::span<const uint8_t> bytes, std::array<std::vector<uint32_t>, c_CustomShaderStageCount>& spirv)
	{
		BinaryReader reader(bytes);
		uint32_t magic = 0;
		uint32_t version = 0;
		uint32_t stages = 0;
		if (!reader.Read(magic) || !reader.Read(version) || !reader.Read(stages) || magic != c_CompiledMagic || version != CustomShaders::c_ImportVersion
			|| stages != c_CustomShaderStageCount)
			return false;
		std::array<std::vector<uint32_t>, c_CustomShaderStageCount> loaded;
		for (std::vector<uint32_t>& stage : loaded)
		{
			// SPIR-V starts with its magic number; anything else isn't a shader.
			if (!reader.ReadArray(stage, c_MaxSpirvWords) || stage.size() < 5 || stage[0] != 0x07230203u)
				return false;
		}
		uint64_t checksum = 0;
		if (!reader.Read(checksum) || !reader.IsAtEnd() || checksum != ChecksumSpirv(loaded))
			return false;
		spirv = std::move(loaded);
		return true;
	}

	std::string CustomShader::GetCacheDetails()
	{
		return "engine shaders " + std::string(GetEngineShaderHash());
	}

}
