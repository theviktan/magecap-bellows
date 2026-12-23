#include "UIThemeEditor.h"

#include "EditorTheme.h"
#include "EditorUI.h"
#include "IconsLucide.h"
#include "UITemplates.h"
#include "UIThemeEditing.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace Bellows {

	namespace {

		constexpr const char* c_WidgetLabels[UIThemeWidgetCount] = {
			"Panel", "Button", "Toggle", "Slider", "Dropdown", "Dropdown List", "Text Input", "Scroll Bar", "Tooltip"
		};
		// What each widget's colors color, shown under its picker.
		constexpr const char* c_WidgetHelp[UIThemeWidgetCount] = {
			"A UI Image with Theme Style on and no widget: Background fills it, with a Border around it. Only Normal is used.",
			"Background fills the button and Text colors its label.",
			"Background fills the check box, with a Border around it; the check is the Accent.",
			"Background is the track and Text the knob, with the Border around the knob; the filled part is the Accent.",
			"Background fills the closed dropdown; Text colors its option and arrow.",
			"The open list: Normal is the list itself and Hover the row the pointer or keys are on.",
			"Background fills the field, with a Border around it (Focused while typing); Text colors what's typed.",
			"Background is the track and Text the thumb; Hover is while the pointer is over the scroll area.",
			"Background fills the box, with a Border around it; Text colors its words. Only Normal is used.",
		};
		constexpr const char* c_StateLabels[] = { "Normal", "Hover", "Pressed", "Focused", "Disabled" };
		constexpr UIWidgetState c_States[] = {
			UIWidgetState::Normal, UIWidgetState::Hover, UIWidgetState::Pressed, UIWidgetState::Focused, UIWidgetState::Disabled
		};
		constexpr const char* c_TextStyleLabels[UITextStyleCount] = { "Title", "Heading", "Body", "Caption" };

		// The preview's layout, in reference pixels of a canvas that fits its width.
		constexpr float c_PreviewWidth = 720.0f;
		constexpr float c_LabelColumn = 134.0f;
		constexpr float c_StateColumn = 114.0f;
		constexpr float c_RowHeight = 44.0f;
		constexpr float c_RowStep = 56.0f;
		constexpr float c_RowsTop = 130.0f;
		// The rows: a widget kind and its label's text.
		constexpr std::array<std::pair<UITemplate, const char*>, 5> c_PreviewRows { {
			{ UITemplate::Button, "Button" },
			{ UITemplate::Toggle, "On" },
			{ UITemplate::Slider, "" },
			{ UITemplate::Dropdown, "Item" },
			{ UITemplate::TextInput, "" },
		} };
		constexpr const char* c_RowLabels[] = { "Button", "Toggle", "Slider", "Dropdown", "Text Input" };
		constexpr float c_BottomTop = c_RowsTop + c_RowStep * static_cast<float>(c_PreviewRows.size()) + 20.0f;
		constexpr float c_PreviewHeight = c_BottomTop + 196.0f;

		std::filesystem::file_time_type WriteTime(const std::string& assetPath)
		{
			std::error_code error;
			const std::filesystem::file_time_type time = std::filesystem::last_write_time(AssetManager::GetAbsolutePath(assetPath), error);
			return error ? std::filesystem::file_time_type() : time;
		}

		Entity Place(Entity entity, float x, float y, float w, float h)
		{
			UIRectComponent& rect = entity.GetComponent<UIRectComponent>();
			rect.AnchorMin = rect.AnchorMax = rect.Pivot = glm::vec2(0.0f);
			rect.OffsetMin = glm::vec2(x, y);
			rect.OffsetMax = glm::vec2(x + w, y + h);
			return entity;
		}

		Entity Label(Scene& scene, Entity parent, const std::string& text, UITextStyleKind style, float x, float y, float w, float h,
			TextAlignment alignment = TextAlignment::Left)
		{
			Entity entity = Place(CreateUITemplate(scene, parent, UITemplate::Text), x, y, w, h);
			TextComponent& component = entity.GetComponent<TextComponent>();
			component.Text = text;
			component.Style = style;
			component.ThemeColor = true;
			component.Alignment = alignment;
			component.VerticalAlignment = TextVerticalAlignment::Middle;
			component.Wrap = false;
			component.Overflow = TextOverflow::Ellipsis;
			return entity;
		}

	}

	UIThemeEditor::UIThemeEditor() = default;
	UIThemeEditor::~UIThemeEditor() = default;

	bool UIThemeEditor::Load(const std::string& assetPath)
	{
		Save();
		m_Path.clear();
		m_LoadError.clear();
		std::string error;
		std::optional<UITheme> theme = LoadUITheme(AssetManager::GetAbsolutePath(assetPath), &error);
		if (!theme)
		{
			m_LoadError = error.empty() ? std::string("see the Console.") : error;
			return false;
		}
		m_Theme = std::move(*theme);
		m_Path = assetPath;
		m_FileTime = WriteTime(assetPath);
		m_Conflict = false;
		// Reading the same theme again keeps the class being edited while it's still there.
		if (!m_Theme.Classes.contains(m_Class))
			m_Class.clear();
		m_RenameFrom.clear();
		m_ClassProblem.clear();
		m_PreviewStale = true;
		if (m_PreviewScene)
			m_PreviewScene->FindEntityByName("Preview").GetComponent<UICanvasComponent>().Theme = assetPath;
		return true;
	}

	void UIThemeEditor::Changed()
	{
		m_Dirty = true;
		m_PreviewStale = true;
		// While a value is dragged, the file (and so every canvas using it, and the preview) keeps up a
		// few times a second rather than every frame.
		if (std::chrono::steady_clock::now() - m_LastWrite > std::chrono::milliseconds(150))
			Save();
	}

	void UIThemeEditor::SaveWhenIdle()
	{
		if (m_Dirty && !ImGui::IsAnyItemActive())
			Save();
	}

	void UIThemeEditor::Save()
	{
		if (!m_Dirty || m_Path.empty())
			return;
		// The file changed somewhere else (a text editor, a Git checkout) since it was read: never written
		// over without asking.
		if (WriteTime(m_Path) != m_FileTime)
		{
			m_Conflict = true;
			return;
		}
		m_Dirty = false;
		m_LastWrite = std::chrono::steady_clock::now();
		if (!FileSystem::WriteTextFile(AssetManager::GetAbsolutePath(m_Path), WriteUITheme(m_Theme)))
		{
			BW_ERROR("Could not save the theme '{}'", m_Path);
			return;
		}
		m_FileTime = WriteTime(m_Path);
		AssetManager::Invalidate(m_Path);
		m_PreviewStale = true;
	}

	void UIThemeEditor::Draw(const std::string& assetPath)
	{
		if (UIThemeEditing::IsBuiltin(assetPath))
		{
			UI::TextMutedWrapped("Built-in themes can't be changed. Content > + > UI Theme makes a copy of one to change.");
			return;
		}
		// A theme is read when it's picked, and again when its file changes somewhere else while nothing
		// here waits to be saved. One that can't be read says why until another is picked.
		if (assetPath != m_Requested || (!m_Dirty && !m_Path.empty() && WriteTime(m_Path) != m_FileTime))
		{
			m_Requested = assetPath;
			Load(assetPath);
		}
		if (m_Path.empty())
		{
			UI::TextMutedWrapped(("This theme could not be read: " + m_LoadError).c_str());
			return;
		}

		ImGui::PushID(assetPath.c_str());
		if (m_Conflict)
		{
			ImGui::TextColored(Theme::ToVec4(Theme::Warning), ICON_TRIANGLE_ALERT "  This theme's file changed outside the editor.");
			UI::TextMutedWrapped("Your changes here aren't saved yet. Keep them (writing over the file), or reload the file (losing them).");
			if (ImGui::Button("Keep My Changes"))
			{
				m_FileTime = WriteTime(m_Path);
				m_Conflict = false;
				Save();
			}
			ImGui::SameLine();
			if (ImGui::Button("Reload the File"))
			{
				m_Dirty = false;
				Load(m_Path);
			}
			ImGui::Separator();
		}
		DrawPreview();
		bool changed = false;
		changed |= DrawGeneral();
		changed |= DrawTextStyles();
		changed |= DrawWidgets();
		changed |= DrawClasses();
		changed |= DrawSounds();
		if (changed)
			Changed();
		ImGui::PopID();
	}

	void UIThemeEditor::BuildPreviewScene()
	{
		m_PreviewScene = CreateScope<Scene>("Theme preview");
		m_PreviewRenderer = CreateScope<SceneRenderer>();
		SceneRendererSettings& settings = m_PreviewScene->GetSettings().Rendering;
		settings.BloomEnabled = false;
		settings.FXAAEnabled = false;
		settings.ShowGrid = false;
		settings.Vignette = 0.0f;
		settings.ShowSelectionOutline = false;

		Scene& scene = *m_PreviewScene;
		Entity canvas = CreateUITemplate(scene, {}, UITemplate::Canvas);
		canvas.SetName("Preview");
		UICanvasComponent& canvasComponent = canvas.GetComponent<UICanvasComponent>();
		canvasComponent.ReferenceSize = glm::vec2(c_PreviewWidth, c_PreviewHeight);
		canvasComponent.ScaleMode = UIScaleMode::FitWidth;
		canvasComponent.Theme = m_Path;

		Entity panel = CreateUITemplate(scene, canvas, UITemplate::Panel);
		UIRectComponent& panelRect = panel.GetComponent<UIRectComponent>();
		panelRect.AnchorMin = glm::vec2(0.0f);
		panelRect.AnchorMax = glm::vec2(1.0f);
		panelRect.OffsetMin = panelRect.OffsetMax = glm::vec2(0.0f);

		// The four text styles across the top.
		Label(scene, panel, "Title", UITextStyleKind::Title, 24.0f, 14.0f, 160.0f, 60.0f);
		Label(scene, panel, "Heading", UITextStyleKind::Heading, 194.0f, 20.0f, 180.0f, 52.0f);
		Label(scene, panel, "Body text", UITextStyleKind::Body, 384.0f, 24.0f, 170.0f, 44.0f);
		Label(scene, panel, "Caption", UITextStyleKind::Caption, 564.0f, 28.0f, 140.0f, 36.0f);

		// A widget in each state, row by row, under the states' names.
		for (size_t state = 0; state < std::size(c_StateLabels); state++)
			Label(scene, panel, c_StateLabels[state], UITextStyleKind::Caption, c_LabelColumn + c_StateColumn * static_cast<float>(state), 94.0f,
				c_StateColumn - 12.0f, 28.0f);
		m_PreviewRows.clear();
		for (size_t row = 0; row < c_PreviewRows.size(); row++)
		{
			const float y = c_RowsTop + c_RowStep * static_cast<float>(row);
			Label(scene, panel, c_RowLabels[row], UITextStyleKind::Caption, 24.0f, y, c_LabelColumn - 32.0f, c_RowHeight);
			for (size_t state = 0; state < std::size(c_States); state++)
			{
				Entity widget = Place(CreateUITemplate(scene, panel, c_PreviewRows[row].first),
					c_LabelColumn + c_StateColumn * static_cast<float>(state), y + (c_PreviewRows[row].first == UITemplate::Slider ? 6.0f : 0.0f),
					c_StateColumn - 12.0f, c_PreviewRows[row].first == UITemplate::Slider ? 32.0f : c_RowHeight);
				if (auto* text = widget.TryGetComponent<TextComponent>(); text && *c_PreviewRows[row].second)
				{
					text->Text = c_PreviewRows[row].second;
					text->Size = 22.0f;
					text->Wrap = false;
					text->Overflow = TextOverflow::Ellipsis;
				}
				if (auto* toggle = widget.TryGetComponent<UIToggleComponent>())
					toggle->On = true;
				if (auto* slider = widget.TryGetComponent<UISliderComponent>())
					slider->Value = 0.6f;
				if (auto* input = widget.TryGetComponent<UITextInputComponent>())
					input->Placeholder = "Text";
				if (auto* dropdown = widget.TryGetComponent<UIDropdownComponent>())
					dropdown->Options = { "Item", "Second", "Third" };
				m_PreviewRows.push_back(widget.GetUUID());
			}
		}

		// Along the bottom: scroll bars at rest and hovered, a tooltip, and an open dropdown list.
		Label(scene, panel, "Scroll Bar", UITextStyleKind::Caption, 24.0f, c_BottomTop, c_LabelColumn - 32.0f, 28.0f);
		for (int i = 0; i < 2; i++)
		{
			Entity list = Place(CreateUITemplate(scene, panel, UITemplate::ScrollList), c_LabelColumn + 132.0f * static_cast<float>(i),
				c_BottomTop, 120.0f, 150.0f);
			for (int row = 0; row < 6; row++)
			{
				Entity line = Label(scene, list, "Row " + std::to_string(row + 1), UITextStyleKind::Caption, 0.0f, 0.0f, 80.0f, 30.0f);
				line.GetComponent<UIRectComponent>().WidthSizing = UISizing::Fill;
			}
			if (i == 1)
				m_PreviewScrollHover = list.GetUUID();
		}
		// A bare rect to own the tooltip.
		Entity tipOwner = Place(CreateUITemplate(scene, panel, UITemplate::VerticalLayout), 396.0f, c_BottomTop, 10.0f, 10.0f);
		tipOwner.GetComponent<UIRectComponent>().Tooltip = "A tooltip";
		m_PreviewTooltip = tipOwner.GetUUID();
		Entity dropdown = Place(CreateUITemplate(scene, panel, UITemplate::Dropdown), 530.0f, c_BottomTop, 166.0f, 40.0f);
		dropdown.GetComponent<TextComponent>().Text = "Option";
		dropdown.GetComponent<TextComponent>().Size = 22.0f;
		dropdown.GetComponent<UIDropdownComponent>().Options = { "Option", "Second", "Third" };
		m_PreviewDropdown = dropdown.GetUUID();
		m_PreviewStale = true;
	}

	void UIThemeEditor::UpdatePreviewScene()
	{
		// Each column shows its state whatever the pointer does; tooltips and the list are shown open.
		Scene& scene = *m_PreviewScene;
		for (size_t i = 0; i < m_PreviewRows.size(); i++)
			scene.SetUIStateOverride(m_PreviewRows[i], c_States[i % std::size(c_States)]);
		scene.SetUIStateOverride(m_PreviewScrollHover, UIWidgetState::Hover);
		const float scale = static_cast<float>(m_PreviewWidth) / c_PreviewWidth;
		scene.PreviewUITooltip(m_PreviewTooltip, glm::vec2(388.0f, c_BottomTop - 14.0f) * scale);
		scene.PreviewUIDropdownList(m_PreviewDropdown, 1);
	}

	void UIThemeEditor::DrawPreview()
	{
		// The Inspector is narrow: the preview can open in a window of its own, as large as it's made.
		const float scale = Theme::GetScale();
		if (m_PreviewWindow)
		{
			UI::TextMuted(ICON_MAXIMIZE_2 "  The preview is in its own window.");
			if (ImGui::Button("Show It Here"))
				m_PreviewWindow = false;
			ImGui::Spacing();
			ImGui::SetNextWindowSize(ImVec2(760.0f * scale, 0.0f), ImGuiCond_FirstUseEver);
			if (ImGui::Begin("Theme Preview", &m_PreviewWindow))
				DrawPreviewImage();
			ImGui::End();
			return;
		}
		// Its heading, with a button at the right that opens the larger window.
		ImGui::AlignTextToFramePadding();
		UI::TextMuted("Preview");
		ImGui::SameLine();
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight(), 0.0f));
		if (UI::IconButton(ICON_MAXIMIZE_2, "Open the preview in a larger window"))
			m_PreviewWindow = true;
		DrawPreviewImage();
	}

	void UIThemeEditor::DrawPreviewImage()
	{
		const float scale = Theme::GetScale();
		const float width = std::max(std::floor(ImGui::GetContentRegionAvail().x), 64.0f);
		const float height = std::floor(width * c_PreviewHeight / c_PreviewWidth);
		const uint32_t pixelWidth = static_cast<uint32_t>(width), pixelHeight = static_cast<uint32_t>(height);
		if (!m_PreviewScene)
			BuildPreviewScene();
		if (pixelWidth != m_PreviewWidth || pixelHeight != m_PreviewHeight)
		{
			m_PreviewWidth = pixelWidth;
			m_PreviewHeight = pixelHeight;
			m_PreviewRenderer->SetViewportSize(pixelWidth, pixelHeight);
			m_PreviewScene->OnViewportResize(pixelWidth, pixelHeight);
			m_PreviewStale = true;
		}
		// Drawn when something changed: twice, as the first frame loads the fonts.
		if (m_PreviewStale)
		{
			m_PreviewStale = false;
			m_PreviewFrames = 2;
		}
		if (m_PreviewFrames > 0)
		{
			UpdatePreviewScene();
			RenderCamera camera;
			m_PreviewScene->OnRender(*m_PreviewRenderer, camera);
			m_PreviewFrames--;
		}

		const ImVec2 min = ImGui::GetCursorScreenPos();
		const ImVec2 max(min.x + width, min.y + height);
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		if (nvrhi::ITexture* image = m_PreviewRenderer->GetFinalImage())
			drawList->AddImageRounded(ImTextureRef(reinterpret_cast<ImTextureID>(image)), min, max, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
				IM_COL32_WHITE, 8.0f * scale);
		ImGui::Dummy(ImVec2(width, height));
		ImGui::Spacing();
	}

	bool UIThemeEditor::DrawGeneral()
	{
		bool changed = false;
		UI::SectionHeader("General");
		if (UI::BeginPropertyGrid("ThemeGeneral"))
		{
			changed |= UI::PropertyAsset("Font", m_Theme.Font, AssetType::Font,
				"The font of every widget and of text styles without one of their own; empty uses the built-in font (Inter)");
			changed |= UI::PropertyColor("Text Color", m_Theme.TextColor, false, "Screen text with Theme Color on and no style or widget");
			changed |= UI::PropertyColor("Accent", m_Theme.Accent, false, "The focus ring, a toggle's check, a slider's filled part and selected text");
			changed |= UI::PropertyColor("Accent Light", m_Theme.AccentLight, false, "A slider's knob while it's dragged, and a dropdown's selected option");
			if (UI::Property("Focus Ring Width", m_Theme.FocusRingWidth, 0.1f, 0.0f, 16.0f, "%.1f", "In reference pixels; 0 shows no ring"))
			{
				m_Theme.FocusRingWidth = std::clamp(m_Theme.FocusRingWidth, 0.0f, 16.0f);
				changed = true;
			}
			if (UI::Property("Focus Ring Gap", m_Theme.FocusRingGap, 0.1f, 0.0f, 16.0f, "%.1f", "Space between the ring and the UI it surrounds, in reference pixels"))
			{
				m_Theme.FocusRingGap = std::clamp(m_Theme.FocusRingGap, 0.0f, 16.0f);
				changed = true;
			}
			if (UI::Property("Scroll Bar Width", m_Theme.ScrollbarWidth, 0.1f, 1.0f, 40.0f, "%.1f", "In reference pixels"))
			{
				m_Theme.ScrollbarWidth = std::clamp(m_Theme.ScrollbarWidth, 1.0f, 40.0f);
				changed = true;
			}
			if (UI::Property("Tooltip Delay", m_Theme.TooltipDelay, 0.01f, 0.0f, 10.0f, "%.2f s", "How long the pointer rests on UI before its tooltip shows"))
			{
				m_Theme.TooltipDelay = std::clamp(m_Theme.TooltipDelay, 0.0f, 10.0f);
				changed = true;
			}
			UI::EndPropertyGrid();
		}
		return changed;
	}

	bool UIThemeEditor::DrawTextStyles()
	{
		bool changed = false;
		UI::SectionHeader("Text Styles");
		UI::TextMutedWrapped("A Text picks one with its Style. It sets the text's size and font, and its color with Theme Color on.");
		if (ImGui::BeginTabBar("TextStyles"))
		{
			for (int i = 0; i < static_cast<int>(UITextStyleCount); i++)
			{
				if (!ImGui::BeginTabItem(c_TextStyleLabels[i]))
					continue;
				UITextStyle& style = m_Theme.TextStyles[i];
				if (UI::BeginPropertyGrid("TextStyle"))
				{
					changed |= UI::PropertyAsset("Font", style.Font, AssetType::Font,
						"A font of its own (a bold one for a title, say); empty uses the theme's font");
					if (UI::Property("Size", style.Size, 0.25f, 1.0f, 400.0f, "%.1f", "The height of one em, in reference pixels"))
					{
						style.Size = std::clamp(style.Size, 1.0f, 400.0f);
						changed = true;
					}
					changed |= UI::PropertyColor("Color", style.Color);
					UI::EndPropertyGrid();
				}
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
		return changed;
	}

	bool UIThemeEditor::DrawWidgets()
	{
		bool changed = false;
		UI::SectionHeader("Widgets");
		if (UI::BeginPropertyGrid("ThemeWidget"))
		{
			// The style class being edited: "Plain" for the theme's own styles.
			std::vector<std::string> classNames { "Plain" };
			for (const auto& [name, styles] : m_Theme.Classes)
				classNames.push_back(name);
			std::vector<const char*> classItems;
			for (const std::string& name : classNames)
				classItems.push_back(name.c_str());
			int classIndex = 0;
			for (size_t i = 1; i < classNames.size(); i++)
			{
				if (classNames[i] == m_Class)
					classIndex = static_cast<int>(i);
			}
			if (UI::PropertyCombo("Style Class", classIndex, classItems.data(), static_cast<int>(classItems.size()),
				"Plain is the look every widget has; a style class (UI Rect > Style Class) changes it for the UI that names it"))
			{
				m_Class = classIndex == 0 ? std::string() : classNames[static_cast<size_t>(classIndex)];
				m_PreviewStale = true;
			}
			UI::PropertyCombo("Widget", m_Widget, c_WidgetLabels, static_cast<int>(UIThemeWidgetCount));
			UI::EndPropertyGrid();
		}
		m_Widget = std::clamp(m_Widget, 0, static_cast<int>(UIThemeWidgetCount) - 1);
		const UIThemeWidget widget = static_cast<UIThemeWidget>(m_Widget);
		UI::TextMutedWrapped(c_WidgetHelp[m_Widget]);

		UIWidgetStyle* style = UIThemeEditing::FindStyle(m_Theme, m_Class, widget);
		if (!style)
		{
			const std::string note = "The " + m_Class + " class uses the plain " + c_WidgetLabels[m_Widget] + " style.";
			UI::TextMuted(note.c_str());
			if (ImGui::Button(ICON_PLUS "  Give It Its Own Style"))
				changed |= UIThemeEditing::AddClassWidget(m_Theme, m_Class, widget);
			return changed;
		}
		if (!m_Class.empty())
		{
			if (ImGui::Button(ICON_UNDO_2 "  Use the Plain Style"))
			{
				UIThemeEditing::RemoveClassWidget(m_Theme, m_Class, widget);
				return true;
			}
			ImGui::SetItemTooltip("Takes away this class's own look for this widget");
		}

		if (UI::BeginPropertyGrid("ThemeCorner"))
		{
			if (UI::Property("Corner Radius", style->CornerRadius, 0.25f, 0.0f, 200.0f, "%.1f", "In reference pixels"))
			{
				style->CornerRadius = std::clamp(style->CornerRadius, 0.0f, 200.0f);
				changed = true;
			}
			UI::EndPropertyGrid();
		}
		// Panels and tooltips look the same in every state: only Normal is theirs to set.
		const size_t stateCount = widget == UIThemeWidget::Panel || widget == UIThemeWidget::Tooltip ? 1 : std::size(c_States);
		if (ImGui::BeginTabBar("States", ImGuiTabBarFlags_FittingPolicyShrink))
		{
			for (size_t i = 0; i < stateCount; i++)
			{
				if (!ImGui::BeginTabItem(c_StateLabels[i]))
					continue;
				UIStateStyle& state = style->Get(c_States[i]);
				if (UI::BeginPropertyGrid("State"))
				{
					changed |= UI::PropertyColor("Background", state.Background);
					changed |= UI::PropertyColor("Border", state.Border);
					if (UI::Property("Border Width", state.BorderWidth, 0.1f, 0.0f, 40.0f, "%.1f", "In reference pixels, inside the edge; 0 for none"))
					{
						state.BorderWidth = std::clamp(state.BorderWidth, 0.0f, 40.0f);
						changed = true;
					}
					changed |= UI::PropertyColor("Text", state.Text);
					UI::EndPropertyGrid();
				}
				if (c_States[i] == UIWidgetState::Normal && stateCount > 1)
				{
					if (ImGui::Button(ICON_COPY "  Copy Normal to Every State"))
					{
						for (UIStateStyle& other : style->States)
							other = state;
						changed = true;
					}
					ImGui::SetItemTooltip("Every other state looks like Normal; change only the ones that differ after");
				}
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
		return changed;
	}

	bool UIThemeEditor::DrawClasses()
	{
		bool changed = false;
		UI::SectionHeader("Style Classes");
		UI::TextMutedWrapped("A UI Rect's Style Class picks one: \"primary\" and \"danger\" buttons, say. A class starts with a Button style; "
			"give it others under Widgets.");
		std::string remove;
		for (const auto& [name, styles] : m_Theme.Classes)
		{
			ImGui::PushID(name.c_str());
			if (m_RenameFrom == name)
			{
				ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - 80.0f * Theme::GetScale(), 80.0f));
				const bool done = ImGui::InputText("##Rename", &m_RenameTo, ImGuiInputTextFlags_EnterReturnsTrue);
				ImGui::SameLine();
				if (done || ImGui::Button("Rename"))
				{
					m_ClassProblem = UIThemeEditing::CheckClassName(m_Theme, m_RenameTo, name);
					if (m_ClassProblem.empty())
					{
						const std::string from = name, to = m_RenameTo;
						m_RenameFrom.clear();
						ImGui::PopID();
						UIThemeEditing::RenameClass(m_Theme, from, to);
						if (m_Class == from)
							m_Class = to;
						return true;
					}
				}
			}
			else
			{
				ImGui::TextUnformatted(name.c_str());
				ImGui::SameLine(std::max(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - 64.0f * Theme::GetScale(), 0.0f));
				if (UI::IconButton(ICON_PENCIL, "Rename"))
				{
					m_RenameFrom = name;
					m_RenameTo = name;
					m_ClassProblem.clear();
				}
				ImGui::SameLine();
				if (UI::IconButton(ICON_TRASH_2, "Remove this class; UI that names it gets the plain look"))
					remove = name;
			}
			ImGui::PopID();
		}
		if (!remove.empty())
		{
			UIThemeEditing::RemoveClass(m_Theme, remove);
			if (m_Class == remove)
				m_Class.clear();
			changed = true;
		}

		ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - 80.0f * Theme::GetScale(), 80.0f));
		const bool entered = ImGui::InputTextWithHint("##NewClass", "New class name", &m_NewClass, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		if (entered || ImGui::Button(ICON_PLUS "  Add"))
		{
			m_ClassProblem = UIThemeEditing::CheckClassName(m_Theme, m_NewClass);
			if (m_ClassProblem.empty() && UIThemeEditing::AddClass(m_Theme, m_NewClass))
			{
				m_Class = m_NewClass;
				m_Widget = static_cast<int>(UIThemeWidget::Button);
				m_NewClass.clear();
				changed = true;
			}
		}
		if (!m_ClassProblem.empty())
			ImGui::TextColored(Theme::ToVec4(Theme::Warning), "%s", m_ClassProblem.c_str());
		return changed;
	}

	bool UIThemeEditor::DrawSounds()
	{
		bool changed = false;
		UI::SectionHeader("Sounds");
		if (UI::BeginPropertyGrid("ThemeSounds"))
		{
			changed |= UI::PropertyAsset("Click", m_Theme.Sounds.Click, AssetType::Audio, "A button pressed, or a dropdown option chosen");
			changed |= UI::PropertyAsset("Toggle", m_Theme.Sounds.Toggle, AssetType::Audio, "A toggle switched");
			changed |= UI::PropertyAsset("Hover", m_Theme.Sounds.Hover, AssetType::Audio, "The pointer moving onto a widget that can be used");
			changed |= UI::PropertyAsset("Focus", m_Theme.Sounds.Focus, AssetType::Audio, "Keys or a gamepad moving the focus");
			changed |= UI::PropertySlider("Volume", m_Theme.Sounds.Volume, 0.0f, 1.0f);
			UI::EndPropertyGrid();
		}
		return changed;
	}

}
