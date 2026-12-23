#include "UITemplates.h"

#include "Bellows/Core/InputMap.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/UI/UIStyle.h"
#include "Bellows/UI/UITheme.h"

#include <array>
#include <cctype>

namespace Bellows {

	namespace {

		constexpr glm::vec4 c_PanelColor { 0.09f, 0.09f, 0.16f, 0.9f };

		struct TemplateInfo
		{
			UITemplate Kind;
			const char* Name;
		};

		constexpr std::array<TemplateInfo, UITemplateCount> c_Templates = { {
			{ UITemplate::Canvas, "Canvas" },
			{ UITemplate::Panel, "Panel" },
			{ UITemplate::Text, "Text" },
			{ UITemplate::Button, "Button" },
			{ UITemplate::Toggle, "Toggle" },
			{ UITemplate::Slider, "Slider" },
			{ UITemplate::Dropdown, "Dropdown" },
			{ UITemplate::TextInput, "Text Input" },
			{ UITemplate::VerticalLayout, "Vertical Layout" },
			{ UITemplate::ScrollList, "Scroll List" },
			{ UITemplate::MainMenu, "Main Menu" },
			{ UITemplate::HUD, "HUD" },
			{ UITemplate::ControlsScreen, "Controls Screen" },
		} };

		std::string ScriptName(std::string_view text)
		{
			std::string name;
			for (char c : text)
				name.push_back(c == ' ' || c == '-' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
			return name;
		}

		Entity CreateCanvas(Scene& scene, Entity parent, const std::string& name)
		{
			Entity canvas = scene.CreateChildEntity(parent, name);
			canvas.AddComponent<UICanvasComponent>();
			return canvas;
		}

		// A rect of 'size' reference pixels whose 'pivot' sits on one anchor point in its parent,
		// moved by 'offset' from there.
		UIRectComponent& Place(Entity entity, const glm::vec2& anchor, const glm::vec2& pivot, const glm::vec2& size,
			const glm::vec2& offset = glm::vec2(0.0f))
		{
			UIRectComponent& rect = entity.HasComponent<UIRectComponent>() ? entity.GetComponent<UIRectComponent>() : entity.AddComponent<UIRectComponent>();
			rect.AnchorMin = anchor;
			rect.AnchorMax = anchor;
			rect.Pivot = pivot;
			rect.OffsetMin = offset - pivot * size;
			rect.OffsetMax = rect.OffsetMin + size;
			return rect;
		}

		// A rect that fills its parent, inset by 'inset' reference pixels on every side.
		UIRectComponent& Fill(Entity entity, float inset = 0.0f)
		{
			UIRectComponent& rect = entity.HasComponent<UIRectComponent>() ? entity.GetComponent<UIRectComponent>() : entity.AddComponent<UIRectComponent>();
			rect.AnchorMin = glm::vec2(0.0f);
			rect.AnchorMax = glm::vec2(1.0f);
			rect.OffsetMin = glm::vec2(inset);
			rect.OffsetMax = glm::vec2(-inset);
			return rect;
		}

		Entity CreateUI(Scene& scene, Entity parent, const std::string& name, const glm::vec2& size)
		{
			Entity entity = scene.CreateChildEntity(parent, name);
			UIRectComponent& rect = entity.AddComponent<UIRectComponent>();
			SetUIRectSize(rect.Pivot, rect.OffsetMin, rect.OffsetMax, size);
			return entity;
		}

		TextComponent& AddLabel(Entity entity, const std::string& text, float size, TextAlignment alignment = TextAlignment::Center)
		{
			TextComponent& label = entity.AddComponent<TextComponent>();
			label.Text = text;
			label.Size = size;
			label.Alignment = alignment;
			label.ThemeColor = true;
			return label;
		}

		// A label that sits on the game's own art, not on a themed panel: off-white, whatever the theme.
		TextComponent& OnArt(TextComponent& label)
		{
			label.ThemeColor = false;
			label.Color = UIColors::OffWhite;
			return label;
		}

		// A rounded image with the theme's look for that widget in its normal state.
		void AddThemedImage(Entity widget, UIThemeWidget kind)
		{
			const Ref<const UITheme> theme = widget.GetScene()->GetUIThemeFor(widget);
			const UIWidgetStyle& style = theme->Get(kind);
			const UIStateStyle& normal = style.Get(UIWidgetState::Normal);
			UIImageComponent& image = widget.AddComponent<UIImageComponent>();
			image.Color = normal.Background;
			image.CornerRadius = style.CornerRadius;
			image.BorderWidth = normal.BorderWidth;
			image.BorderColor = normal.Border;
			image.ThemeStyle = true;
		}

		UIImageComponent& AddPanelImage(Entity entity, const glm::vec4& color = c_PanelColor, float cornerRadius = 12.0f)
		{
			UIImageComponent& image = entity.AddComponent<UIImageComponent>();
			image.Color = color;
			image.CornerRadius = cornerRadius;
			return image;
		}

		// One widget inside 'parent', which is in a canvas.
		Entity CreateWidget(Scene& scene, Entity parent, UITemplate kind)
		{
			switch (kind)
			{
				case UITemplate::Panel:
				{
					Entity panel = CreateUI(scene, parent, "Panel", glm::vec2(400.0f, 300.0f));
					AddThemedImage(panel, UIThemeWidget::Panel);
					return panel;
				}
				case UITemplate::Text:
				{
					Entity label = CreateUI(scene, parent, "Label", glm::vec2(300.0f, 60.0f));
					label.AddComponent<TextComponent>().Size = TextComponent::DefaultScreenSize;
					return label;
				}
				case UITemplate::Button:
				{
					Entity button = CreateUI(scene, parent, "Button", glm::vec2(260.0f, 64.0f));
					AddLabel(button, "Button", 28.0f);
					AddThemedImage(button, UIThemeWidget::Button);
					button.AddComponent<UIButtonComponent>();
					return button;
				}
				case UITemplate::Toggle:
				{
					Entity toggle = CreateUI(scene, parent, "Toggle", glm::vec2(320.0f, 48.0f));
					AddLabel(toggle, "Option", 28.0f, TextAlignment::Left);
					toggle.AddComponent<UIToggleComponent>();
					return toggle;
				}
				case UITemplate::Slider:
				{
					Entity slider = CreateUI(scene, parent, "Slider", glm::vec2(320.0f, 40.0f));
					slider.AddComponent<UISliderComponent>().Value = 0.5f;
					return slider;
				}
				case UITemplate::Dropdown:
				{
					Entity dropdown = CreateUI(scene, parent, "Dropdown", glm::vec2(320.0f, 56.0f));
					AddLabel(dropdown, "Option 1", 28.0f, TextAlignment::Left);
					AddThemedImage(dropdown, UIThemeWidget::Dropdown);
					dropdown.AddComponent<UIDropdownComponent>().Options = { "Option 1", "Option 2", "Option 3" };
					return dropdown;
				}
				case UITemplate::TextInput:
				{
					Entity field = CreateUI(scene, parent, "Text Input", glm::vec2(360.0f, 56.0f));
					AddLabel(field, "", 28.0f, TextAlignment::Left);
					AddThemedImage(field, UIThemeWidget::TextInput);
					field.AddComponent<UITextInputComponent>().Placeholder = "Type here";
					return field;
				}
				case UITemplate::VerticalLayout:
				{
					Entity group = CreateUI(scene, parent, "Layout", glm::vec2(400.0f, 300.0f));
					group.AddComponent<UILayoutComponent>();
					return group;
				}
				case UITemplate::ScrollList:
				{
					// A scrolling panel whose children stack and stretch across it.
					Entity list = CreateUI(scene, parent, "Scroll List", glm::vec2(400.0f, 300.0f));
					AddThemedImage(list, UIThemeWidget::Panel);
					list.AddComponent<UILayoutComponent>().Padding = glm::vec4(12.0f);
					list.AddComponent<UIScrollComponent>();
					return list;
				}
				case UITemplate::Canvas:
				case UITemplate::MainMenu:
				case UITemplate::HUD:
				case UITemplate::ControlsScreen:
					break;
			}
			return {};
		}

		// A title, three buttons stacked in the middle, and a version line, over a dark background.
		// The buttons are real Buttons, so a script only needs to answer their 'clicked'.
		Entity CreateMainMenu(Scene& scene, Entity parent)
		{
			Entity canvas = CreateCanvas(scene, parent, "Main Menu");

			Entity background = scene.CreateChildEntity(canvas, "Background");
			Fill(background);
			AddPanelImage(background, glm::vec4(0.05f, 0.06f, 0.1f, 1.0f), 0.0f);

			Entity title = scene.CreateChildEntity(canvas, "Title");
			Place(title, glm::vec2(0.5f, 0.22f), glm::vec2(0.5f), glm::vec2(1000.0f, 140.0f));
			// Words on the screen's own backdrop (or, in the HUD, on the game) keep their own light color with an
			// outline: a theme's text color is chosen for its panels, and a light theme's would vanish here.
			OnArt(AddLabel(title, "My Game", 88.0f)).OutlineWidth = 0.04f;

			constexpr float buttonHeight = 64.0f, spacing = 16.0f;
			const char* buttons[] = { "Play", "Settings", "Quit" };
			Entity column = scene.CreateChildEntity(canvas, "Buttons");
			Place(column, glm::vec2(0.5f, 0.58f), glm::vec2(0.5f), glm::vec2(360.0f, 3.0f * buttonHeight + 2.0f * spacing));
			UILayoutComponent& layout = column.AddComponent<UILayoutComponent>();
			layout.Spacing = spacing;
			for (const char* name : buttons)
			{
				Entity button = CreateWidget(scene, column, UITemplate::Button);
				button.GetComponent<TagComponent>().Tag = name;
				button.GetComponent<TextComponent>().Text = name;
				button.GetComponent<UIRectComponent>().WidthSizing = UISizing::Fill;
			}

			Entity version = scene.CreateChildEntity(canvas, "Version");
			Place(version, glm::vec2(1.0f), glm::vec2(1.0f), glm::vec2(320.0f, 40.0f), glm::vec2(-24.0f));
			OnArt(AddLabel(version, "Version 1.0", 22.0f, TextAlignment::Right));
			return canvas;
		}

		// A health bar at the top left (its Fill's anchor max x is the amount left, 0 to 1), a score at
		// the top right and a message line at the bottom. None of it takes the pointer or focus.
		Entity CreateHUD(Scene& scene, Entity parent)
		{
			Entity canvas = CreateCanvas(scene, parent, "HUD");

			Entity bar = scene.CreateChildEntity(canvas, "Health Bar");
			Place(bar, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(360.0f, 32.0f), glm::vec2(32.0f));
			AddPanelImage(bar, glm::vec4(0.05f, 0.05f, 0.09f, 0.85f), 8.0f);
			Entity fill = scene.CreateChildEntity(bar, "Fill");
			UIRectComponent& fillRect = Fill(fill, 3.0f);
			fillRect.AnchorMax.x = 0.75f;
			AddPanelImage(fill, glm::vec4(0.86f, 0.27f, 0.32f, 1.0f), 6.0f);
			Entity label = scene.CreateChildEntity(bar, "Label");
			Fill(label);
			OnArt(AddLabel(label, "Health", 20.0f));

			Entity score = scene.CreateChildEntity(canvas, "Score");
			Place(score, glm::vec2(1.0f, 0.0f), glm::vec2(1.0f, 0.0f), glm::vec2(360.0f, 48.0f), glm::vec2(-32.0f, 24.0f));
			OnArt(AddLabel(score, "Score: 0", 34.0f, TextAlignment::Right)).OutlineWidth = 0.05f;

			Entity message = scene.CreateChildEntity(canvas, "Message");
			Place(message, glm::vec2(0.5f, 1.0f), glm::vec2(0.5f, 1.0f), glm::vec2(1000.0f, 60.0f), glm::vec2(0.0f, -56.0f));
			OnArt(AddLabel(message, "Press E to interact", 30.0f)).OutlineWidth = 0.05f;

			for (Entity entity : { bar, fill, label, score, message })
				entity.GetComponent<UIRectComponent>().Interactable = false;
			return canvas;
		}

	}

	namespace {

		// "move_left" -> "Move Left": an action's name as players read it.
		std::string ActionTitle(const std::string& action)
		{
			std::string title;
			bool start = true;
			for (char c : action)
			{
				if (c == '_' || c == '-' || c == ' ')
				{
					title += ' ';
					start = true;
					continue;
				}
				title += start ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
				start = false;
			}
			return title;
		}

		// A title, a row for each of the project's input actions (but the UI's own, ui_*) with a button for
		// its keyboard input and one for its gamepad input, and Reset and Back buttons. The binding buttons
		// are UIBindings, so the screen works with no script; a game's script answers Back's 'clicked'.
		Entity CreateControlsScreen(Scene& scene, Entity parent)
		{
			Entity canvas = CreateCanvas(scene, parent, "Controls Screen");
			canvas.GetComponent<UICanvasComponent>().Modal = true;

			Entity backdrop = scene.CreateChildEntity(canvas, "Backdrop");
			Fill(backdrop);
			AddPanelImage(backdrop, glm::vec4(0.0f, 0.0f, 0.0f, 0.6f), 0.0f);

			constexpr float width = 900.0f, rowHeight = 56.0f, columnWidth = 260.0f, spacing = 8.0f;
			Entity panel = CreateWidget(scene, canvas, UITemplate::Panel);
			panel.GetComponent<TagComponent>().Tag = "Controls";
			Place(panel, glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(width, 720.0f));
			UILayoutComponent& column = panel.AddComponent<UILayoutComponent>();
			column.Padding = glm::vec4(32.0f, 28.0f, 32.0f, 28.0f);
			column.Spacing = 16.0f;

			Entity title = scene.CreateChildEntity(panel, "Title");
			Place(title, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(width - 64.0f, 56.0f)).WidthSizing = UISizing::Fill;
			TextComponent& titleText = AddLabel(title, "Controls", 44.0f, TextAlignment::Left);
			titleText.Style = UITextStyleKind::Heading;

			// Column headings over the rows.
			Entity headings = scene.CreateChildEntity(panel, "Headings");
			Place(headings, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(width - 64.0f, 32.0f)).WidthSizing = UISizing::Fill;
			UILayoutComponent& headingRow = headings.AddComponent<UILayoutComponent>();
			headingRow.Direction = UILayoutDirection::Horizontal;
			headingRow.Spacing = spacing;
			for (const auto& [name, label] : { std::pair { "Action Heading", "Action" }, std::pair { "Keyboard Heading", "Keyboard and Mouse" },
				std::pair { "Gamepad Heading", "Gamepad" } })
			{
				Entity heading = scene.CreateChildEntity(headings, name);
				UIRectComponent& rect = Place(heading, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(columnWidth, 32.0f));
				if (std::string_view(label) == "Action")
					rect.WidthSizing = UISizing::Fill;
				AddLabel(heading, label, 22.0f, TextAlignment::Left).Style = UITextStyleKind::Caption;
			}

			Entity list = CreateWidget(scene, panel, UITemplate::ScrollList);
			list.GetComponent<TagComponent>().Tag = "Actions";
			UIRectComponent& listRect = Place(list, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(width - 64.0f, 440.0f));
			listRect.WidthSizing = UISizing::Fill;
			list.GetComponent<UILayoutComponent>().Spacing = spacing;
			for (const auto& [action, bindings] : InputMap::GetActions())
			{
				if (action.rfind("ui_", 0) == 0)
					continue;
				Entity row = scene.CreateChildEntity(list, ActionTitle(action));
				Place(row, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(width - 88.0f, rowHeight)).WidthSizing = UISizing::Fill;
				UILayoutComponent& rowLayout = row.AddComponent<UILayoutComponent>();
				rowLayout.Direction = UILayoutDirection::Horizontal;
				rowLayout.Spacing = spacing;
				rowLayout.CrossAlignment = UIAlignment::Center;
				Entity name = scene.CreateChildEntity(row, "Name");
				Place(name, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(columnWidth, rowHeight)).WidthSizing = UISizing::Fill;
				AddLabel(name, ActionTitle(action), 26.0f, TextAlignment::Left);
				for (UIBindingKind kind : { UIBindingKind::Keyboard, UIBindingKind::Gamepad })
				{
					Entity button = CreateWidget(scene, row, UITemplate::Button);
					button.GetComponent<TagComponent>().Tag = kind == UIBindingKind::Keyboard ? "Keyboard" : "Gamepad";
					Place(button, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(columnWidth, rowHeight - 8.0f));
					button.GetComponent<TextComponent>().Size = 24.0f;
					UIBindingComponent& binding = button.AddComponent<UIBindingComponent>();
					binding.Action = action;
					binding.Kind = kind;
				}
			}

			Entity footer = scene.CreateChildEntity(panel, "Buttons");
			Place(footer, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(width - 64.0f, 60.0f)).WidthSizing = UISizing::Fill;
			UILayoutComponent& footerRow = footer.AddComponent<UILayoutComponent>();
			footerRow.Direction = UILayoutDirection::Horizontal;
			footerRow.Spacing = 16.0f;
			footerRow.MainAlignment = UIAlignment::End;
			Entity reset = CreateWidget(scene, footer, UITemplate::Button);
			reset.GetComponent<TagComponent>().Tag = "Reset Controls";
			reset.GetComponent<TextComponent>().Text = "Reset to Defaults";
			Place(reset, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(260.0f, 60.0f));
			reset.AddComponent<UIBindingComponent>().Kind = UIBindingKind::ResetAll;
			Entity back = CreateWidget(scene, footer, UITemplate::Button);
			back.GetComponent<TagComponent>().Tag = "Back";
			back.GetComponent<TextComponent>().Text = "Back";
			back.GetComponent<UIRectComponent>().StyleClass = "primary";
			Place(back, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(200.0f, 60.0f));
			return canvas;
		}

	}

	const char* UITemplateToString(UITemplate kind)
	{
		for (const TemplateInfo& info : c_Templates)
		{
			if (info.Kind == kind)
				return info.Name;
		}
		return "UI";
	}

	std::optional<UITemplate> UITemplateFromName(std::string_view name)
	{
		const std::string wanted = ScriptName(name);
		for (const TemplateInfo& info : c_Templates)
		{
			if (ScriptName(info.Name) == wanted)
				return info.Kind;
		}
		return std::nullopt;
	}

	std::string UITemplateScriptName(UITemplate kind)
	{
		return ScriptName(UITemplateToString(kind));
	}

	bool IsUIScreenTemplate(UITemplate kind)
	{
		return kind == UITemplate::MainMenu || kind == UITemplate::HUD || kind == UITemplate::ControlsScreen;
	}

	std::optional<UIAnchorPreset> UIAnchorPresetFromName(std::string_view name)
	{
		const std::string wanted = ScriptName(name);
		for (int i = 0; i < UIAnchorPresetCount; i++)
		{
			const auto preset = static_cast<UIAnchorPreset>(i);
			if (ScriptName(UIAnchorPresetToString(preset)) == wanted)
				return preset;
		}
		return std::nullopt;
	}

	std::string UIAnchorPresetScriptName(UIAnchorPreset preset)
	{
		return ScriptName(UIAnchorPresetToString(preset));
	}

	bool ApplyUIAnchorPreset(Entity entity, UIAnchorPreset preset, bool moveRect)
	{
		if (!entity || !entity.HasComponent<UIRectComponent>())
			return false;
		UIRectComponent& rect = entity.GetComponent<UIRectComponent>();
		glm::vec2 anchorMin, anchorMax;
		GetUIAnchorPreset(preset, anchorMin, anchorMax);
		if (const std::optional<Scene::UIRectPlacement> placement = entity.GetScene()->GetUIRectPlacement(entity))
		{
			const UIRectangle target = moveRect
				? GetUIAnchorPresetRect(preset, placement->Rect, placement->ParentArea, rect.Pivot, rect.Pivot)
				: placement->Rect;
			ComputeUIOffsetsFor(target, anchorMin, anchorMax, placement->ParentArea, placement->Scale, rect.OffsetMin, rect.OffsetMax);
		}
		rect.AnchorMin = anchorMin;
		rect.AnchorMax = anchorMax;
		return true;
	}

	Entity CreateUITemplate(Scene& scene, Entity parent, UITemplate kind)
	{
		switch (kind)
		{
			case UITemplate::Canvas:	return CreateCanvas(scene, parent, "Canvas");
			case UITemplate::MainMenu:	return CreateMainMenu(scene, parent);
			case UITemplate::HUD:		return CreateHUD(scene, parent);
			case UITemplate::ControlsScreen:	return CreateControlsScreen(scene, parent);
			default:					break;
		}
		// Widgets live under a canvas: inside the one 'parent' is in, or in a new one.
		Entity uiParent = parent && scene.IsInsideUICanvas(parent) ? parent : CreateCanvas(scene, parent, "Canvas");
		return CreateWidget(scene, uiParent, kind);
	}

}
