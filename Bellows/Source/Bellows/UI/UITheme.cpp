#include "bwpch.h"
#include "Bellows/UI/UITheme.h"

#include "Bellows/Asset/AssetDatabase.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Serialization/JsonUtils.h"
#include "Bellows/UI/UIStyle.h"

#include <sstream>

namespace Bellows {

	namespace {

		constexpr const char* c_StateNames[UIWidgetStateCount] = { "Normal", "Hover", "Pressed", "Focused", "Disabled" };
		constexpr const char* c_WidgetNames[UIThemeWidgetCount] = { "Panel", "Button", "Toggle", "Slider", "Dropdown", "DropdownList", "TextInput",
			"Scrollbar", "Tooltip" };
		constexpr const char* c_TextStyleNames[UITextStyleCount + 1] = { "None", "Title", "Heading", "Body", "Caption" };

		void SetAllStates(UIWidgetStyle& style, const UIStateStyle& state)
		{
			for (UIStateStyle& each : style.States)
				each = state;
		}

		UITheme MakeDefaultTheme()
		{
			using namespace UIColors;
			const glm::vec4 disabled(0.165f, 0.180f, 0.325f, 0.45f);
			const glm::vec4 dimText(glm::vec3(OffWhite), 0.5f);
			// Edges that must be seen on navy (fields, check boxes, dropdowns) are lighter than slate: this one
			// is 4.1:1 on navy and 3:1 on navy-light (WCAG 2.2 asks 3:1 for the edges of controls).
			const glm::vec4 edge(0.439f, 0.463f, 0.682f, 1.0f);	// #7076AE
			UITheme theme;
			theme.TextColor = OffWhite;
			theme.Accent = Accent;
			theme.AccentLight = AccentLight;

			UIWidgetStyle& panel = theme.Get(UIThemeWidget::Panel);
			panel.CornerRadius = 12.0f;
			SetAllStates(panel, { Navy, Slate, 0.0f, OffWhite });

			// Buttons and dropdowns show their state through their background.
			for (UIThemeWidget widget : { UIThemeWidget::Button, UIThemeWidget::Dropdown })
			{
				UIWidgetStyle& style = theme.Get(widget);
				style.CornerRadius = widget == UIThemeWidget::Button ? 12.0f : 10.0f;
				SetAllStates(style, { NavyLight, Slate, 0.0f, OffWhite });
				style.Get(UIWidgetState::Hover).Background = Slate;
				style.Get(UIWidgetState::Pressed).Background = Accent;
				style.Get(UIWidgetState::Disabled).Background = disabled;
				style.Get(UIWidgetState::Disabled).Text = dimText;
			}
			UIWidgetStyle& dropdown = theme.Get(UIThemeWidget::Dropdown);
			for (UIStateStyle& state : dropdown.States)
			{
				state.Border = edge;
				state.BorderWidth = 2.0f;
			}

			UIWidgetStyle& toggle = theme.Get(UIThemeWidget::Toggle);
			toggle.CornerRadius = 5.0f;
			SetAllStates(toggle, { Navy, OffWhite, 2.0f, OffWhite });
			toggle.Get(UIWidgetState::Disabled).Border = Slate;
			toggle.Get(UIWidgetState::Disabled).Text = dimText;

			UIWidgetStyle& slider = theme.Get(UIThemeWidget::Slider);
			SetAllStates(slider, { Slate, Accent, 2.0f, OffWhite });
			slider.Get(UIWidgetState::Pressed).Text = AccentLight;
			slider.Get(UIWidgetState::Disabled).Text = Slate;

			UIWidgetStyle& list = theme.Get(UIThemeWidget::DropdownList);
			list.CornerRadius = 8.0f;
			SetAllStates(list, { Navy, Slate, 1.0f, OffWhite });
			list.Get(UIWidgetState::Hover).Background = Slate;

			UIWidgetStyle& input = theme.Get(UIThemeWidget::TextInput);
			input.CornerRadius = 10.0f;
			SetAllStates(input, { Navy, edge, 2.0f, OffWhite });
			input.Get(UIWidgetState::Focused).Border = Accent;
			input.Get(UIWidgetState::Disabled).Border = Slate;
			input.Get(UIWidgetState::Disabled).Text = dimText;

			// Scroll bars: a faint track and a thumb that brightens while the pointer is over its area.
			UIWidgetStyle& scrollbar = theme.Get(UIThemeWidget::Scrollbar);
			scrollbar.CornerRadius = 3.0f;
			SetAllStates(scrollbar, { glm::vec4(1.0f, 1.0f, 1.0f, 0.12f), glm::vec4(0.0f), 0.0f, glm::vec4(1.0f, 1.0f, 1.0f, 0.55f) });
			scrollbar.Get(UIWidgetState::Hover).Text = glm::vec4(1.0f, 1.0f, 1.0f, 0.8f);
			scrollbar.Get(UIWidgetState::Pressed).Text = glm::vec4(1.0f, 1.0f, 1.0f, 0.8f);

			UIWidgetStyle& tooltip = theme.Get(UIThemeWidget::Tooltip);
			tooltip.CornerRadius = 8.0f;
			SetAllStates(tooltip, { NavyLight, Slate, 1.0f, OffWhite });

			// Text sizes step down from a title to small print; captions are a little dimmer.
			const float sizes[UITextStyleCount] = { 48.0f, 36.0f, 28.0f, 20.0f };
			for (size_t i = 0; i < UITextStyleCount; i++)
				theme.TextStyles[i] = { "", sizes[i], OffWhite };
			theme.TextStyles[3].Color = glm::vec4(glm::vec3(OffWhite), 0.75f);

			// "primary": the accent as background, with navy text (off-white on orange is only 2.2:1).
			UIWidgetStyle primary = theme.Get(UIThemeWidget::Button);
			SetAllStates(primary, { Accent, Accent, 0.0f, Navy });
			primary.Get(UIWidgetState::Hover).Background = AccentLight;
			primary.Get(UIWidgetState::Pressed).Background = glm::vec4(0.851f, 0.439f, 0.165f, 1.0f);	// #D9702A
			primary.Get(UIWidgetState::Disabled) = theme.Get(UIThemeWidget::Button).Get(UIWidgetState::Disabled);
			theme.Classes["primary"][UIThemeWidget::Button] = primary;
			// "danger": a red that off-white text reads on (6:1 and more).
			UIWidgetStyle danger = theme.Get(UIThemeWidget::Button);
			SetAllStates(danger, { glm::vec4(0.659f, 0.196f, 0.196f, 1.0f), Slate, 0.0f, OffWhite });	// #A83232
			danger.Get(UIWidgetState::Hover).Background = glm::vec4(0.749f, 0.239f, 0.239f, 1.0f);		// #BF3D3D
			danger.Get(UIWidgetState::Pressed).Background = glm::vec4(0.549f, 0.157f, 0.157f, 1.0f);	// #8C2828
			danger.Get(UIWidgetState::Disabled) = theme.Get(UIThemeWidget::Button).Get(UIWidgetState::Disabled);
			theme.Classes["danger"][UIThemeWidget::Button] = danger;
			return theme;
		}

		bool ReadColor(const Json& value, glm::vec4& out)
		{
			if (value.is_string())
			{
				if (const std::optional<glm::vec4> color = ParseUIColor(value.get<std::string>()))
				{
					out = *color;
					return true;
				}
				return false;
			}
			if (value.is_array() && (value.size() == 3 || value.size() == 4))
			{
				glm::vec4 color(1.0f);
				for (size_t i = 0; i < value.size(); i++)
				{
					if (!value[i].is_number())
						return false;
					color[static_cast<glm::length_t>(i)] = std::clamp(value[i].get<float>(), 0.0f, 1.0f);
				}
				out = color;
				return true;
			}
			return false;
		}

		// Reads one value of 'object' when it is there; a value of the wrong kind is reported and skipped.
		struct Reader
		{
			std::string Warnings;

			void Warn(const std::string& where, const char* expected)
			{
				Warnings += where + " should be " + expected + "; the default is used.\n";
			}

			void Color(const Json& object, const char* key, glm::vec4& out, const std::string& where)
			{
				if (auto it = object.find(key); it != object.end() && !ReadColor(*it, out))
					Warn(where + "." + key, "a color like \"#F5873A\"");
			}

			void Number(const Json& object, const char* key, float& out, const std::string& where, float min)
			{
				if (auto it = object.find(key); it != object.end())
				{
					if (it->is_number() && it->get<float>() >= min)
						out = it->get<float>();
					else
						Warn(where + "." + key, min > 0.0f ? "a positive number" : "a number, 0 or more");
				}
			}

			// A widget style: CornerRadius, then the states. "Normal" changes every state first, so a
			// file can restyle a widget in one place and pick out the states that differ.
			void Widget(const Json& object, UIWidgetStyle& style, const std::string& where)
			{
				if (!object.is_object())
				{
					Warn(where, "an object");
					return;
				}
				Number(object, "CornerRadius", style.CornerRadius, where, 0.0f);
				const auto readState = [&](const Json& state, UIStateStyle& out, const std::string& at)
				{
					if (!state.is_object())
					{
						Warn(at, "an object");
						return;
					}
					Color(state, "Background", out.Background, at);
					Color(state, "Border", out.Border, at);
					Number(state, "BorderWidth", out.BorderWidth, at, 0.0f);
					Color(state, "Text", out.Text, at);
				};
				if (auto it = object.find("Normal"); it != object.end())
				{
					for (UIStateStyle& state : style.States)
						readState(*it, state, where + ".Normal");
				}
				for (size_t i = 1; i < UIWidgetStateCount; i++)
				{
					if (auto it = object.find(c_StateNames[i]); it != object.end())
						readState(*it, style.States[i], where + "." + c_StateNames[i]);
				}
			}

			void Widgets(const Json& object, UIWidgetStyle (&widgets)[UIThemeWidgetCount], const std::string& where,
				std::map<UIThemeWidget, UIWidgetStyle>* changed)
			{
				for (size_t i = 0; i < UIThemeWidgetCount; i++)
				{
					auto it = object.find(c_WidgetNames[i]);
					if (it == object.end())
						continue;
					UIWidgetStyle style = widgets[i];
					Widget(*it, style, where + c_WidgetNames[i]);
					if (changed)
						(*changed)[static_cast<UIThemeWidget>(i)] = style;
					else
						widgets[i] = style;
				}
			}
		};

		Json WriteState(const UIStateStyle& state)
		{
			return Json { { "Background", UIColorToString(state.Background) }, { "Border", UIColorToString(state.Border) },
				{ "BorderWidth", state.BorderWidth }, { "Text", UIColorToString(state.Text) } };
		}

		Json WriteWidget(const UIWidgetStyle& style)
		{
			Json json { { "CornerRadius", style.CornerRadius } };
			for (size_t i = 0; i < UIWidgetStateCount; i++)
				json[c_StateNames[i]] = WriteState(style.States[i]);
			return json;
		}

	}

	const UIWidgetStyle& UITheme::Get(UIThemeWidget widget, const std::string& styleClass) const
	{
		if (!styleClass.empty())
		{
			if (auto found = Classes.find(styleClass); found != Classes.end())
			{
				if (auto style = found->second.find(widget); style != found->second.end())
					return style->second;
			}
		}
		return Get(widget);
	}

	UITextStyle UITheme::GetTextStyle(UITextStyleKind kind) const
	{
		const size_t index = std::clamp<size_t>(static_cast<size_t>(kind), 1, UITextStyleCount) - 1;
		UITextStyle style = TextStyles[index];
		if (style.Font.empty())
			style.Font = Font;
		return style;
	}

	const char* UITextStyleKindToString(UITextStyleKind kind)
	{
		return c_TextStyleNames[std::min<size_t>(static_cast<size_t>(kind), UITextStyleCount)];
	}

	std::optional<UITextStyleKind> UITextStyleKindFromString(std::string_view text)
	{
		if (text.empty())
			return UITextStyleKind::None;
		for (size_t i = 0; i <= UITextStyleCount; i++)
		{
			const std::string_view name = c_TextStyleNames[i];
			if (name.size() == text.size() && std::equal(name.begin(), name.end(), text.begin(),
				[](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); }))
				return static_cast<UITextStyleKind>(i);
		}
		return std::nullopt;
	}

	namespace {

		UIWidgetStyle BlendWidget(const UIWidgetStyle& a, const UIWidgetStyle& b, float t)
		{
			UIWidgetStyle out = b;
			out.CornerRadius = glm::mix(a.CornerRadius, b.CornerRadius, t);
			for (size_t i = 0; i < UIWidgetStateCount; i++)
			{
				out.States[i].Background = glm::mix(a.States[i].Background, b.States[i].Background, t);
				out.States[i].Border = glm::mix(a.States[i].Border, b.States[i].Border, t);
				out.States[i].BorderWidth = glm::mix(a.States[i].BorderWidth, b.States[i].BorderWidth, t);
				out.States[i].Text = glm::mix(a.States[i].Text, b.States[i].Text, t);
			}
			return out;
		}

	}

	UITheme BlendUIThemes(const UITheme& from, const UITheme& to, float t)
	{
		t = std::isfinite(t) ? std::clamp(t, 0.0f, 1.0f) : 1.0f;
		UITheme out = t < 0.5f ? from : to;
		out.TextSize = glm::mix(from.TextSize, to.TextSize, t);
		out.TextColor = glm::mix(from.TextColor, to.TextColor, t);
		out.Accent = glm::mix(from.Accent, to.Accent, t);
		out.AccentLight = glm::mix(from.AccentLight, to.AccentLight, t);
		out.FocusRingWidth = glm::mix(from.FocusRingWidth, to.FocusRingWidth, t);
		out.FocusRingGap = glm::mix(from.FocusRingGap, to.FocusRingGap, t);
		out.ScrollbarWidth = glm::mix(from.ScrollbarWidth, to.ScrollbarWidth, t);
		for (size_t i = 0; i < UIThemeWidgetCount; i++)
			out.Widgets[i] = BlendWidget(from.Widgets[i], to.Widgets[i], t);
		for (size_t i = 0; i < UITextStyleCount; i++)
		{
			out.TextStyles[i].Size = glm::mix(from.TextStyles[i].Size, to.TextStyles[i].Size, t);
			out.TextStyles[i].Color = glm::mix(from.TextStyles[i].Color, to.TextStyles[i].Color, t);
		}
		out.Classes.clear();
		for (const auto& [name, styles] : to.Classes)
		{
			for (const auto& [widget, style] : styles)
				out.Classes[name][widget] = BlendWidget(from.Get(widget, name), style, t);
		}
		return out;
	}

	const UITheme& GetDefaultUITheme()
	{
		static const UITheme c_Theme = MakeDefaultTheme();
		return c_Theme;
	}

	namespace {

		// The built-in Light and Dark themes, as .btheme text over the default: neutral grays with a blue
		// accent. Their text is 4.5:1 against what it sits on, and the edges of fields, check boxes and
		// dropdowns and the accent 3:1 against the panel (WCAG 2.2), as UIThemeTests checks.
		constexpr const char* c_LightThemeText = R"BTHEME({
	"TextColor": "#1F2328",
	"Accent": "#2563EB",
	"AccentLight": "#3B82F6",
	"Panel": { "CornerRadius": 12, "Normal": { "Background": "#FFFFFF", "Border": "#D5DAE0", "BorderWidth": 1, "Text": "#1F2328" } },
	"Button": { "CornerRadius": 10,
		"Normal": { "Background": "#F2F4F7", "Border": "#C9CFD6", "BorderWidth": 1, "Text": "#1F2328" },
		"Hover": { "Background": "#E6E9EE" }, "Pressed": { "Background": "#2563EB", "Border": "#2563EB", "Text": "#FFFFFF" },
		"Disabled": { "Background": "#F6F7F9", "Text": "#1F232861" } },
	"Toggle": { "CornerRadius": 5,
		"Normal": { "Background": "#FFFFFF", "Border": "#6B7280", "BorderWidth": 2, "Text": "#1F2328" },
		"Disabled": { "Border": "#C9CFD6", "Text": "#1F232861" } },
	"Slider": { "Normal": { "Background": "#D5DAE0", "Border": "#6B7280", "BorderWidth": 2, "Text": "#FFFFFF" },
		"Disabled": { "Border": "#C9CFD6" } },
	"Dropdown": { "CornerRadius": 10,
		"Normal": { "Background": "#FFFFFF", "Border": "#8C949E", "BorderWidth": 1, "Text": "#1F2328" },
		"Hover": { "Background": "#F2F4F7" }, "Pressed": { "Background": "#E6E9EE" }, "Disabled": { "Border": "#C9CFD6", "Text": "#1F232861" } },
	"DropdownList": { "CornerRadius": 8,
		"Normal": { "Background": "#FFFFFF", "Border": "#C9CFD6", "BorderWidth": 1, "Text": "#1F2328" },
		"Hover": { "Background": "#EAF1FE" } },
	"TextInput": { "CornerRadius": 10,
		"Normal": { "Background": "#FFFFFF", "Border": "#8C949E", "BorderWidth": 1, "Text": "#1F2328" },
		"Focused": { "Border": "#2563EB", "BorderWidth": 2 }, "Disabled": { "Background": "#F6F7F9", "Border": "#D5DAE0", "Text": "#1F232861" } },
	"Scrollbar": { "CornerRadius": 3, "Normal": { "Background": "#0000000D", "Text": "#00000040" }, "Hover": { "Text": "#00000070" }, "Pressed": { "Text": "#00000070" } },
	"Tooltip": { "CornerRadius": 8, "Normal": { "Background": "#1F2328", "Border": "#1F2328", "BorderWidth": 1, "Text": "#FFFFFF" } },
	"TextStyles": {
		"Title": { "Size": 48, "Color": "#111418" },
		"Heading": { "Size": 36, "Color": "#111418" },
		"Body": { "Size": 28, "Color": "#2D333A" },
		"Caption": { "Size": 20, "Color": "#5C646E" }
	},
	"Classes": {
		"primary": { "Button": { "Normal": { "Background": "#2563EB", "Border": "#2563EB", "Text": "#FFFFFF" },
			"Hover": { "Background": "#1D55D1", "Border": "#1D55D1" }, "Pressed": { "Background": "#1945B0", "Border": "#1945B0" },
			"Disabled": { "Background": "#F6F7F9", "Border": "#C9CFD6", "Text": "#1F232861" } } },
		"danger": { "Button": { "Normal": { "Background": "#D93A35", "Border": "#D93A35", "Text": "#FFFFFF" },
			"Hover": { "Background": "#C02F2A", "Border": "#C02F2A" }, "Pressed": { "Background": "#A32722", "Border": "#A32722" },
			"Disabled": { "Background": "#F6F7F9", "Border": "#C9CFD6", "Text": "#1F232861" } } }
	}
})BTHEME";

		constexpr const char* c_DarkThemeText = R"BTHEME({
	"TextColor": "#E6E8EB",
	"Accent": "#4C8DFF",
	"AccentLight": "#7EADFF",
	"Panel": { "CornerRadius": 12, "Normal": { "Background": "#1C1D21", "Border": "#2F3238", "BorderWidth": 1, "Text": "#E6E8EB" } },
	"Button": { "CornerRadius": 10,
		"Normal": { "Background": "#2A2C32", "Border": "#3A3D45", "BorderWidth": 1, "Text": "#E6E8EB" },
		"Hover": { "Background": "#34373F" }, "Pressed": { "Background": "#4C8DFF", "Border": "#4C8DFF", "Text": "#FFFFFF" },
		"Disabled": { "Background": "#222428", "Text": "#E6E8EB66" } },
	"Toggle": { "CornerRadius": 5,
		"Normal": { "Background": "#141518", "Border": "#8B909A", "BorderWidth": 2, "Text": "#E6E8EB" },
		"Disabled": { "Border": "#4A4E57", "Text": "#E6E8EB66" } },
	"Slider": { "Normal": { "Background": "#3A3D45", "Border": "#1C1D21", "BorderWidth": 2, "Text": "#F2F3F5" },
		"Pressed": { "Text": "#FFFFFF" }, "Disabled": { "Text": "#6B707A" } },
	"Dropdown": { "CornerRadius": 10,
		"Normal": { "Background": "#2A2C32", "Border": "#6A707B", "BorderWidth": 1, "Text": "#E6E8EB" },
		"Hover": { "Background": "#34373F" }, "Pressed": { "Background": "#34373F" }, "Disabled": { "Text": "#E6E8EB66" } },
	"DropdownList": { "CornerRadius": 8,
		"Normal": { "Background": "#24262B", "Border": "#3A3D45", "BorderWidth": 1, "Text": "#E6E8EB" },
		"Hover": { "Background": "#34373F" } },
	"TextInput": { "CornerRadius": 10,
		"Normal": { "Background": "#141518", "Border": "#6A707B", "BorderWidth": 1, "Text": "#E6E8EB" },
		"Focused": { "Border": "#4C8DFF", "BorderWidth": 2 }, "Disabled": { "Border": "#3A3D45", "Text": "#E6E8EB66" } },
	"Scrollbar": { "CornerRadius": 3, "Normal": { "Background": "#FFFFFF12", "Text": "#FFFFFF52" }, "Hover": { "Text": "#FFFFFF8F" }, "Pressed": { "Text": "#FFFFFF8F" } },
	"Tooltip": { "CornerRadius": 8, "Normal": { "Background": "#0E0F11", "Border": "#3A3D45", "BorderWidth": 1, "Text": "#E6E8EB" } },
	"TextStyles": {
		"Title": { "Size": 48, "Color": "#F4F5F7" },
		"Heading": { "Size": 36, "Color": "#F4F5F7" },
		"Body": { "Size": 28, "Color": "#D4D7DD" },
		"Caption": { "Size": 20, "Color": "#9DA2AC" }
	},
	"Classes": {
		"primary": { "Button": { "Normal": { "Background": "#2D6BD9", "Border": "#2D6BD9", "Text": "#FFFFFF" },
			"Hover": { "Background": "#3D7AE6", "Border": "#3D7AE6" }, "Pressed": { "Background": "#2559B8", "Border": "#2559B8" },
			"Disabled": { "Background": "#2A2C32", "Border": "#3A3D45", "Text": "#E6E8EB66" } } },
		"danger": { "Button": { "Normal": { "Background": "#C9433F", "Border": "#C9433F", "Text": "#FFFFFF" },
			"Hover": { "Background": "#D85C58", "Border": "#D85C58" }, "Pressed": { "Background": "#AE3632", "Border": "#AE3632" },
			"Disabled": { "Background": "#2A2C32", "Border": "#3A3D45", "Text": "#E6E8EB66" } } }
	}
})BTHEME";

		// High Contrast: black panels, white text and edges, a yellow accent. Text is at least 7:1 against what
		// it sits on (WCAG AAA) and every edge and the accent at least 3:1, as UIThemeTests checks.
		constexpr const char* c_HighContrastThemeText = R"BTHEME({
	"TextColor": "#FFFFFF",
	"Accent": "#FFE600",
	"AccentLight": "#FFF27A",
	"FocusRingWidth": 3,
	"ScrollbarWidth": 8,
	"Panel": { "CornerRadius": 8, "Normal": { "Background": "#000000", "Border": "#FFFFFF", "BorderWidth": 2, "Text": "#FFFFFF" } },
	"Button": { "CornerRadius": 8,
		"Normal": { "Background": "#000000", "Border": "#FFFFFF", "BorderWidth": 2, "Text": "#FFFFFF" },
		"Hover": { "Background": "#262626", "Border": "#FFE600" }, "Pressed": { "Background": "#FFE600", "Border": "#FFE600", "Text": "#000000" },
		"Disabled": { "Background": "#000000", "Border": "#8C8C8C", "Text": "#A6A6A6" } },
	"Toggle": { "CornerRadius": 4,
		"Normal": { "Background": "#000000", "Border": "#FFFFFF", "BorderWidth": 2, "Text": "#FFFFFF" },
		"Disabled": { "Border": "#8C8C8C", "Text": "#A6A6A6" } },
	"Slider": { "Normal": { "Background": "#000000", "Border": "#FFFFFF", "BorderWidth": 2, "Text": "#FFFFFF" },
		"Disabled": { "Border": "#8C8C8C", "Text": "#A6A6A6" } },
	"Dropdown": { "CornerRadius": 8,
		"Normal": { "Background": "#000000", "Border": "#FFFFFF", "BorderWidth": 2, "Text": "#FFFFFF" },
		"Hover": { "Background": "#262626", "Border": "#FFE600" }, "Pressed": { "Background": "#262626", "Border": "#FFE600" },
		"Disabled": { "Border": "#8C8C8C", "Text": "#A6A6A6" } },
	"DropdownList": { "CornerRadius": 8,
		"Normal": { "Background": "#000000", "Border": "#FFFFFF", "BorderWidth": 2, "Text": "#FFFFFF" },
		"Hover": { "Background": "#FFE600", "Text": "#000000" } },
	"TextInput": { "CornerRadius": 8,
		"Normal": { "Background": "#000000", "Border": "#FFFFFF", "BorderWidth": 2, "Text": "#FFFFFF" },
		"Focused": { "Border": "#FFE600", "BorderWidth": 3 }, "Disabled": { "Border": "#8C8C8C", "Text": "#A6A6A6" } },
	"Scrollbar": { "CornerRadius": 4, "Normal": { "Background": "#FFFFFF33", "Text": "#FFFFFF" }, "Hover": { "Text": "#FFE600" }, "Pressed": { "Text": "#FFE600" } },
	"Tooltip": { "CornerRadius": 8, "Normal": { "Background": "#000000", "Border": "#FFE600", "BorderWidth": 2, "Text": "#FFFFFF" } },
	"TextStyles": {
		"Title": { "Size": 48, "Color": "#FFFFFF" },
		"Heading": { "Size": 36, "Color": "#FFFFFF" },
		"Body": { "Size": 28, "Color": "#FFFFFF" },
		"Caption": { "Size": 22, "Color": "#FFFFFF" }
	},
	"Classes": {
		"primary": { "Button": { "Normal": { "Background": "#FFE600", "Border": "#FFE600", "Text": "#000000" },
			"Hover": { "Background": "#FFF27A", "Border": "#FFF27A" }, "Pressed": { "Background": "#FFFFFF", "Border": "#FFFFFF" },
			"Disabled": { "Background": "#000000", "Border": "#8C8C8C", "Text": "#A6A6A6" } } },
		"danger": { "Button": { "Normal": { "Background": "#000000", "Border": "#FF6B6B", "Text": "#FF6B6B" },
			"Hover": { "Background": "#262626" }, "Pressed": { "Background": "#FF6B6B", "Border": "#FF6B6B", "Text": "#000000" },
			"Disabled": { "Background": "#000000", "Border": "#8C8C8C", "Text": "#A6A6A6" } } }
	}
})BTHEME";

		UITheme ParseBuiltinTheme(const char* text)
		{
			std::string warnings;
			std::optional<UITheme> theme = ParseUITheme(text, nullptr, &warnings);
			BW_CORE_ASSERT(theme && warnings.empty(), "A built-in theme must read without warnings");
			return theme ? std::move(*theme) : GetDefaultUITheme();
		}

	}

	const UITheme* GetBuiltinUITheme(std::string_view path)
	{
		if (path == c_DefaultUIThemePath)
			return &GetDefaultUITheme();
		if (path == c_LightUIThemePath)
		{
			static const UITheme c_Light = ParseBuiltinTheme(c_LightThemeText);
			return &c_Light;
		}
		if (path == c_DarkUIThemePath)
		{
			static const UITheme c_Dark = ParseBuiltinTheme(c_DarkThemeText);
			return &c_Dark;
		}
		if (path == c_HighContrastUIThemePath)
		{
			static const UITheme c_HighContrast = ParseBuiltinTheme(c_HighContrastThemeText);
			return &c_HighContrast;
		}
		return nullptr;
	}

	const std::vector<std::string>& GetBuiltinUIThemePaths()
	{
		static const std::vector<std::string> c_Paths { c_DefaultUIThemePath, c_LightUIThemePath, c_DarkUIThemePath, c_HighContrastUIThemePath };
		return c_Paths;
	}

	const char* UIWidgetStateToString(UIWidgetState state) { return c_StateNames[static_cast<size_t>(state)]; }
	const char* UIThemeWidgetToString(UIThemeWidget widget) { return c_WidgetNames[static_cast<size_t>(widget)]; }

	std::optional<glm::vec4> ParseUIColor(const std::string& text)
	{
		if (text.size() != 7 && text.size() != 9)
			return std::nullopt;
		if (text[0] != '#' || !std::all_of(text.begin() + 1, text.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }))
			return std::nullopt;
		glm::vec4 color(1.0f);
		for (size_t i = 0; i * 2 + 1 < text.size(); i++)
			color[static_cast<glm::length_t>(i)] = static_cast<float>(std::stoi(text.substr(1 + i * 2, 2), nullptr, 16)) / 255.0f;
		return color;
	}

	std::string UIColorToString(const glm::vec4& color)
	{
		const auto byte = [](float value) { return static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f)); };
		char text[10];
		if (byte(color.a) == 255)
			std::snprintf(text, sizeof(text), "#%02X%02X%02X", byte(color.r), byte(color.g), byte(color.b));
		else
			std::snprintf(text, sizeof(text), "#%02X%02X%02X%02X", byte(color.r), byte(color.g), byte(color.b), byte(color.a));
		return text;
	}

	namespace {

		// The keys a theme file (or its ColorBlind section) sets, over 'theme'.
		void ReadThemeKeys(const Json& json, UITheme& theme, Reader& read)
		{
			if (auto it = json.find("Font"); it != json.end())
			{
				if (it->is_string())
					theme.Font = it->get<std::string>();
				else
					read.Warn("Font", "a font's asset path (\"\" for the built-in font)");
			}
			read.Number(json, "TextSize", theme.TextSize, "", 1.0f);
			read.Color(json, "TextColor", theme.TextColor, "");
			read.Color(json, "Accent", theme.Accent, "");
			read.Color(json, "AccentLight", theme.AccentLight, "");
			read.Number(json, "FocusRingWidth", theme.FocusRingWidth, "", 0.0f);
			read.Number(json, "FocusRingGap", theme.FocusRingGap, "", 0.0f);
			read.Number(json, "ScrollbarWidth", theme.ScrollbarWidth, "", 1.0f);
			read.Number(json, "TooltipDelay", theme.TooltipDelay, "", 0.0f);
			read.Widgets(json, theme.Widgets, "", nullptr);
			if (auto it = json.find("TextStyles"); it != json.end())
			{
				if (!it->is_object())
					read.Warn("TextStyles", "an object of text styles, like { \"Title\": { \"Size\": 56 } }");
				else
				{
					for (const auto& [name, value] : it->items())
					{
						const std::optional<UITextStyleKind> kind = UITextStyleKindFromString(name);
						if (!kind || *kind == UITextStyleKind::None || name != UITextStyleKindToString(*kind))
							read.Warn("TextStyles." + name, "one of Title, Heading, Body or Caption");
					}
					for (size_t i = 0; i < UITextStyleCount; i++)
					{
						auto style = it->find(c_TextStyleNames[i + 1]);
						if (style == it->end())
							continue;
						const std::string where = std::string("TextStyles.") + c_TextStyleNames[i + 1];
						if (!style->is_object())
						{
							read.Warn(where, "an object");
							continue;
						}
						UITextStyle& out = theme.TextStyles[i];
						if (auto font = style->find("Font"); font != style->end())
						{
							if (font->is_string())
								out.Font = font->get<std::string>();
							else
								read.Warn(where + ".Font", "a font's asset path (\"\" for the theme's font)");
						}
						read.Number(*style, "Size", out.Size, where, 1.0f);
						read.Color(*style, "Color", out.Color, where);
					}
				}
			}
			if (auto it = json.find("Sounds"); it != json.end())
			{
				if (!it->is_object())
					read.Warn("Sounds", "an object of sounds, like { \"Click\": \"Audio/Click.wav\" }");
				else
				{
					const std::pair<const char*, std::string*> sounds[] = { { "Click", &theme.Sounds.Click }, { "Toggle", &theme.Sounds.Toggle },
						{ "Hover", &theme.Sounds.Hover }, { "Focus", &theme.Sounds.Focus } };
					for (const auto& [name, path] : sounds)
					{
						if (auto sound = it->find(name); sound != it->end())
						{
							if (sound->is_string())
								*path = sound->get<std::string>();
							else
								read.Warn(std::string("Sounds.") + name, "an audio file's asset path (\"\" for none)");
						}
					}
					read.Number(*it, "Volume", theme.Sounds.Volume, "Sounds", 0.0f);
					theme.Sounds.Volume = std::min(theme.Sounds.Volume, 1.0f);
				}
			}

			if (auto it = json.find("Classes"); it != json.end())
			{
				if (!it->is_object())
					read.Warn("Classes", "an object of named styles");
				else
				{
					for (const auto& [name, styles] : it->items())
					{
						if (styles.is_object())
							read.Widgets(styles, theme.Widgets, "Classes." + name + ".", &theme.Classes[name]);
						else
							read.Warn("Classes." + name, "an object");
					}
				}
			}
		}

	}

	std::optional<UITheme> ParseUITheme(const std::string& text, std::string* outError, std::string* outWarnings)
	{
		Json json = ParseJson(text);
		if (json.is_discarded() || !json.is_object())
		{
			if (outError)
				*outError = "A theme is a JSON object, like { \"Accent\": \"#F5873A\" }";
			return std::nullopt;
		}

		UITheme theme = GetDefaultUITheme();
		Reader read;
		ReadThemeKeys(json, theme, read);
		if (auto it = json.find("ColorBlind"); it != json.end())
		{
			if (!it->is_object())
			{
				read.Warn("ColorBlind", "an object of the colors used while a color-blind filter is on, like { \"Accent\": \"#0072B2\" }");
			}
			else
			{
				// Over the theme as the file makes it, not over the default.
				UITheme colorBlind = theme;
				ReadThemeKeys(*it, colorBlind, read);
				theme.ColorBlindSection = it->dump();
				theme.ColorBlind = std::make_shared<const UITheme>(std::move(colorBlind));
			}
		}

		// Keys' messages read "TextSize should be ..."; drop the leading '.' of top-level keys.
		std::string warnings;
		std::istringstream lines(read.Warnings);
		for (std::string line; std::getline(lines, line); )
			warnings += (line.rfind('.', 0) == 0 ? line.substr(1) : line) + "\n";
		if (outWarnings)
			*outWarnings = warnings;
		return theme;
	}

	std::optional<UITheme> LoadUITheme(const std::filesystem::path& path, std::string* outError)
	{
		std::optional<std::string> read = FileSystem::ReadTextFile(path);
		if (!read)
		{
			if (outError)
				*outError = "The theme file '" + path.string() + "' could not be opened";
			return std::nullopt;
		}
		std::string text = std::move(*read);
		// Assets the theme names that have moved since are found by their IDs.
		Json json = ParseJson(text);
		if (!json.is_discarded() && AssetDatabase::ResolveMovedAssets(json, path.filename().string()) > 0)
			text = json.dump();
		std::string warnings;
		std::optional<UITheme> theme = ParseUITheme(text, outError, &warnings);
		if (theme && !warnings.empty())
			BW_CORE_WARN("Theme '{}':\n{}", path.filename().string(), warnings);
		return theme;
	}

	std::string WriteUITheme(const UITheme& theme)
	{
		Json json;
		json["Font"] = theme.Font;
		json["TextSize"] = theme.TextSize;
		json["TextColor"] = UIColorToString(theme.TextColor);
		json["Accent"] = UIColorToString(theme.Accent);
		json["AccentLight"] = UIColorToString(theme.AccentLight);
		json["FocusRingWidth"] = theme.FocusRingWidth;
		json["FocusRingGap"] = theme.FocusRingGap;
		json["ScrollbarWidth"] = theme.ScrollbarWidth;
		json["TooltipDelay"] = theme.TooltipDelay;
		for (size_t i = 0; i < UIThemeWidgetCount; i++)
			json[c_WidgetNames[i]] = WriteWidget(theme.Widgets[i]);
		Json textStyles = Json::object();
		for (size_t i = 0; i < UITextStyleCount; i++)
		{
			const UITextStyle& style = theme.TextStyles[i];
			textStyles[c_TextStyleNames[i + 1]] = { { "Font", style.Font }, { "Size", style.Size }, { "Color", UIColorToString(style.Color) } };
		}
		json["TextStyles"] = std::move(textStyles);
		Json classes = Json::object();
		for (const auto& [name, styles] : theme.Classes)
		{
			Json entry = Json::object();
			for (const auto& [widget, style] : styles)
				entry[c_WidgetNames[static_cast<size_t>(widget)]] = WriteWidget(style);
			classes[name] = std::move(entry);
		}
		json["Classes"] = std::move(classes);
		json["Sounds"] = { { "Click", theme.Sounds.Click }, { "Toggle", theme.Sounds.Toggle }, { "Hover", theme.Sounds.Hover },
			{ "Focus", theme.Sounds.Focus }, { "Volume", theme.Sounds.Volume } };
		// The ColorBlind section is written back as the file had it.
		if (!theme.ColorBlindSection.empty())
		{
			Json section = ParseJson(theme.ColorBlindSection);
			if (section.is_object())
				json["ColorBlind"] = std::move(section);
		}
		AssetDatabase::AddAssetIDs(json);
		return json.dump(1, '\t') + "\n";
	}

}
