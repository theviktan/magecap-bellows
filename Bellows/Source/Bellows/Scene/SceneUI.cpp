#include "bwpch.h"
#include "Bellows/Scene/Scene.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Core/InputMap.h"
#include "Bellows/Core/PlayerControls.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Project/Project.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/UI/Accessibility.h"
#include "Bellows/UI/UIWidgets.h"

// The game UI: layout, drawing and input. Kept apart from Scene.cpp, which runs everything else.

namespace Bellows {

	namespace {

		// Where an entity sits in the hierarchy: its index among the roots, then among each parent's
		// children down to it. Comparing these orders entities as the hierarchy panel lists them.
		std::vector<size_t> GetHierarchyPath(Entity entity, const std::vector<UUID>& roots)
		{
			std::vector<size_t> path;
			for (Entity current = entity; current;)
			{
				const UUID id = current.GetUUID();
				Entity parent = current.GetParent();
				const std::vector<UUID>& siblings = parent ? parent.GetComponent<RelationshipComponent>().Children : roots;
				path.push_back(static_cast<size_t>(std::find(siblings.begin(), siblings.end(), id) - siblings.begin()));
				current = parent;
			}
			std::reverse(path.begin(), path.end());
			return path;
		}

	}

	void Scene::UpdateUILayout(const glm::vec2& screenSize)
	{
		m_UIElements.clear();
		m_UIElementIndex.clear();
		m_UIEntities.clear();
		m_UICanvasThemes.clear();
		m_UIModalCanvas = entt::null;

		// Canvases draw by SortOrder, and in hierarchy order where the sort orders are equal.
		struct CanvasEntry
		{
			entt::entity Handle;
			int SortOrder;
			std::vector<size_t> Path;
		};
		std::vector<CanvasEntry> canvases;
		auto canvasView = m_Registry.view<UICanvasComponent>(entt::exclude<InactiveComponent>);
		for (entt::entity handle : canvasView)
			canvases.push_back({ handle, canvasView.get<UICanvasComponent>(handle).SortOrder, GetHierarchyPath(Entity(handle, this), m_RootEntities) });
		std::sort(canvases.begin(), canvases.end(), [](const CanvasEntry& a, const CanvasEntry& b)
		{
			return a.SortOrder != b.SortOrder ? a.SortOrder < b.SortOrder : a.Path < b.Path;
		});

		const UIRectangle screen { glm::vec2(0.0f), glm::max(screenSize, glm::vec2(0.0f)) };
		struct VisitState
		{
			entt::entity Canvas = entt::null;
			UIRectangle Clip;				// What the element may draw in and be pointed at in
			float Scale = 1.0f;
			bool Visible = true;
			bool Interactable = true;
		};
		std::function<void(entt::entity, const UIRectangle&, const VisitState&)> visitChildren;
		const auto visit = [&](entt::entity handle, const UIRectangle& parentArea, const UIRectangle* placed, VisitState state)
		{
			m_UIEntities.insert(handle);
			UIRectangle rect = parentArea;
			if (auto* ui = m_Registry.try_get<UIRectComponent>(handle))
			{
				rect = placed ? *placed : ResolveUIRect(ui->AnchorMin, ui->AnchorMax, ui->OffsetMin, ui->OffsetMax, parentArea, state.Scale);
				// Placed by its own anchors, it grows right and down with the player's text size (a layout
				// grows the items it places itself), along the axes its size is its own: one that stretches
				// with its parent grows when the parent does.
				if (!placed)
				{
					glm::vec2 growth = GetUIGrowth(handle, rect.GetSize().x / std::max(state.Scale, 1e-4f));
					if (ui->AnchorMin.x != ui->AnchorMax.x)
						growth.x = 0.0f;
					if (ui->AnchorMin.y != ui->AnchorMax.y)
						growth.y = 0.0f;
					rect.Max += growth * state.Scale;
				}
				ui->RuntimeRect = rect;
				state.Visible = state.Visible && ui->Visible;
				state.Interactable = state.Interactable && ui->Interactable;
			}
			// An inactive element (or one under an inactive parent) is neither drawn nor pointed at.
			if (m_Registry.all_of<InactiveComponent>(handle))
				state.Visible = false;
			const size_t index = m_UIElements.size();
			if (state.Visible)
			{
				m_UIElementIndex[handle] = index;
				m_UIElements.push_back({ handle, state.Canvas, rect, state.Clip, state.Scale, state.Interactable });
				m_UIElements.back().ParentArea = parentArea;
				m_UIElements.back().PlacedByLayout = placed != nullptr;
			}
			visitChildren(handle, rect, state);
			if (state.Visible)
				m_UIElements[index].SubtreeEnd = m_UIElements.size();
		};

		// Lays out an entity's children in its rect: placed by its UILayout, or by their own anchors;
		// moved by its UIScroll and clipped to it. A canvas below starts a UI of its own.
		visitChildren = [&](entt::entity handle, const UIRectangle& rect, const VisitState& state)
		{
			std::vector<entt::entity> children;
			for (UUID childID : m_Registry.get<RelationshipComponent>(handle).Children)
			{
				auto it = m_EntityMap.find(childID);
				if (it != m_EntityMap.end() && !m_Registry.all_of<UICanvasComponent>(it->second))
					children.push_back(it->second);
			}
			if (children.empty())
				return;

			VisitState childState = state;
			UIScrollComponent* scroll = m_Registry.try_get<UIScrollComponent>(handle);
			if (scroll)
				childState.Clip = state.Clip.Intersect(rect);

			std::vector<UIRectangle> placed;
			std::vector<int> placedIndex(children.size(), -1);
			glm::vec2 content(0.0f);
			if (const auto* layout = m_Registry.try_get<UILayoutComponent>(handle))
			{
				std::vector<UILayoutItem> items;
				for (size_t i = 0; i < children.size(); i++)
				{
					const UIRectComponent* ui = m_Registry.try_get<UIRectComponent>(children[i]);
					if (!ui || !ui->Visible)
						continue;
					placedIndex[i] = static_cast<int>(items.size());
					// An item grows with the player's text size (its text, or the rows of its own layout).
					const glm::vec2 size = GetUIRectSize(ui->OffsetMin, ui->OffsetMax);
					items.push_back({ size + GetUIGrowth(children[i], size.x), ui->WidthSizing, ui->HeightSizing });
				}
				UILayoutSettings settings;
				settings.Direction = layout->Direction;
				settings.Spacing = layout->Spacing;
				settings.Padding = layout->Padding;
				settings.MainAlignment = layout->MainAlignment;
				settings.CrossAlignment = layout->CrossAlignment;
				settings.Columns = layout->Columns;
				placed = ArrangeUILayout(settings, rect, items, state.Scale, &content);
			}
			else if (scroll)
			{
				// Without a layout, the content reaches as far as the children's rects do.
				for (entt::entity child : children)
				{
					if (const UIRectComponent* ui = m_Registry.try_get<UIRectComponent>(child); ui && ui->Visible)
					{
						const UIRectangle childRect = ResolveUIRect(ui->AnchorMin, ui->AnchorMax, ui->OffsetMin, ui->OffsetMax, rect, state.Scale);
						content = glm::max(content, childRect.Max - rect.Min);
					}
				}
			}

			glm::vec2 offset(0.0f);
			if (scroll)
			{
				const glm::vec2 viewport = rect.GetSize();
				glm::vec2 maxScroll = glm::max(content - viewport, glm::vec2(0.0f)) / state.Scale;
				if (!scroll->Horizontal)
					maxScroll.x = 0.0f;
				if (!scroll->Vertical)
					maxScroll.y = 0.0f;
				scroll->ScrollPosition = glm::clamp(scroll->ScrollPosition, glm::vec2(0.0f), maxScroll);
				scroll->RuntimeContentSize = content / state.Scale;
				scroll->RuntimeViewportSize = viewport / state.Scale;
				offset = -scroll->ScrollPosition * state.Scale;
			}

			const UIRectangle area { rect.Min + offset, rect.Max + offset };
			for (size_t i = 0; i < children.size(); i++)
			{
				if (placedIndex[i] >= 0)
				{
					const UIRectangle& at = placed[static_cast<size_t>(placedIndex[i])];
					const UIRectangle moved { at.Min + offset, at.Max + offset };
					visit(children[i], area, &moved, childState);
				}
				else
				{
					visit(children[i], area, nullptr, childState);
				}
			}
		};

		for (const CanvasEntry& entry : canvases)
		{
			const UICanvasComponent& canvas = m_Registry.get<UICanvasComponent>(entry.Handle);
			VisitState state;
			state.Canvas = entry.Handle;
			state.Clip = screen;
			state.Scale = ComputeUIScale(canvas.ReferenceSize, canvas.ScaleMode, screen.GetSize());
			state.Visible = canvas.Visible;
			m_UIEntities.insert(entry.Handle);
			if (canvas.Visible)
				m_UICanvasThemes[entry.Handle] = ResolveCanvasTheme(canvas.Theme);
			const size_t index = m_UIElements.size();
			if (canvas.Visible)
			{
				m_UIElementIndex[entry.Handle] = index;
				m_UIElements.push_back({ entry.Handle, entry.Handle, screen, screen, state.Scale, true });
				m_UIElements.back().ParentArea = screen;
				if (canvas.Modal)
					m_UIModalCanvas = entry.Handle;	// Canvases are in drawing order, so the last one is on top
			}
			visitChildren(entry.Handle, screen, state);
			if (canvas.Visible)
				m_UIElements[index].SubtreeEnd = m_UIElements.size();
		}

		// Screen text with a style takes its size, font and color from its canvas's theme; text that isn't
		// in a drawn canvas (or has no style) goes back to its own.
		for (auto [handle, text] : m_Registry.view<TextComponent>().each())
			text.RuntimeStyleSize = 0.0f;
		for (const UIElement& element : m_UIElements)
		{
			auto* text = m_Registry.try_get<TextComponent>(element.Handle);
			if (!text || text->Style == UITextStyleKind::None)
				continue;
			const UITextStyle style = GetUITheme(element).GetTextStyle(text->Style);
			text->RuntimeStyleSize = std::max(style.Size, 1.0f);
			text->RuntimeStyleFont = style.Font;
			text->RuntimeStyleColor = style.Color;
		}
	}

	bool Scene::IsUIEntity(Entity entity) const
	{
		return entity && m_UIEntities.contains(static_cast<entt::entity>(entity));
	}

	std::vector<Entity> Scene::GetVisibleUIEntities()
	{
		std::vector<Entity> entities;
		entities.reserve(m_UIElements.size());
		for (const UIElement& element : m_UIElements)
			entities.emplace_back(element.Handle, this);
		return entities;
	}

	bool Scene::IsInsideUICanvas(Entity entity)
	{
		for (Entity current = entity; current; current = current.GetParent())
		{
			if (current.HasComponent<UICanvasComponent>())
				return true;
		}
		return false;
	}

	namespace {

		// A 9-slice image: the texture's borders keep their size (one texture pixel per reference
		// pixel) and only the middle stretches. Borders wider than the rect shrink to fit it.
		void SubmitSlicedImage(SceneRenderer& renderer, const UIRectangle& rect, const Ref<Texture2D>& texture, const glm::vec4& border,
			const glm::vec4& color, float scale, uint32_t entityID, const glm::vec4& clip)
		{
			const glm::vec2 textureSize(static_cast<float>(texture->GetWidth()), static_cast<float>(texture->GetHeight()));
			const glm::vec4 source = glm::clamp(border, glm::vec4(0.0f), glm::vec4(textureSize, textureSize));
			glm::vec4 target = source * scale;
			const glm::vec2 size = rect.GetSize();
			for (int axis = 0; axis < 2; axis++)
			{
				const float total = target[axis] + target[axis + 2];
				if (total > size[axis] && total > 0.0f)
				{
					target[axis] *= size[axis] / total;
					target[axis + 2] *= size[axis] / total;
				}
			}
			const float xs[4] = { rect.Min.x, rect.Min.x + target.x, rect.Max.x - target.z, rect.Max.x };
			const float ys[4] = { rect.Min.y, rect.Min.y + target.y, rect.Max.y - target.w, rect.Max.y };
			// Each piece's texture range stops half a texel short of the seams, so filtering never blends a
			// border texel into the stretched middle (or the middle into a border).
			const auto ranges = [](float texels, float before, float after, float (&starts)[3], float (&ends)[3])
			{
				const float half = 0.5f / texels;
				starts[0] = 0.0f;
				ends[0] = std::max(before / texels - half, 0.0f);
				starts[1] = std::min(before / texels + half, 1.0f - after / texels);
				ends[1] = std::max(1.0f - after / texels - half, starts[1]);
				starts[2] = std::min(1.0f - after / texels + half, 1.0f);
				ends[2] = 1.0f;
			};
			float uStart[3], uEnd[3], vStart[3], vEnd[3];
			ranges(textureSize.x, source.x, source.z, uStart, uEnd);
			ranges(textureSize.y, source.y, source.w, vStart, vEnd);
			UIRectStyle style;
			style.Color = color;
			for (int row = 0; row < 3; row++)
			{
				for (int column = 0; column < 3; column++)
				{
					renderer.SubmitUIRect(glm::vec2(xs[column], ys[row]), glm::vec2(xs[column + 1], ys[row + 1]), style, texture, entityID, &clip,
						glm::vec4(uStart[column], vStart[row], uEnd[column], vEnd[row]));
				}
			}
		}

		// Thin bars along the right and bottom edges showing how much of the content is in view, in the
		// theme's Scrollbar style: the track is its Background, the thumb its Text color (Hover while the
		// pointer is over the scroll area).
		void SubmitScrollbars(SceneRenderer& renderer, const UIRectangle& rect, const UIScrollComponent& scroll, float scale, const glm::vec4& clip,
			const UITheme& theme, const std::string& styleClass, bool hovered)
		{
			const float thickness = std::max(theme.ScrollbarWidth, 1.0f) * scale, inset = 3.0f * scale;
			const UIWidgetStyle& style = theme.Get(UIThemeWidget::Scrollbar, styleClass);
			const UIStateStyle& state = style.Get(hovered ? UIWidgetState::Hover : UIWidgetState::Normal);
			UIRectStyle track, thumb;
			track.Color = state.Background;
			track.BorderWidth = state.BorderWidth * scale;
			track.BorderColor = state.Border;
			thumb.Color = state.Text;
			track.CornerRadius = thumb.CornerRadius = std::min(style.CornerRadius * scale, thickness * 0.5f);
			for (int axis = 0; axis < 2; axis++)
			{
				const bool enabled = axis == 0 ? scroll.Horizontal : scroll.Vertical;
				const float content = scroll.RuntimeContentSize[axis], viewport = scroll.RuntimeViewportSize[axis];
				if (!enabled || content <= viewport + 0.5f || viewport <= 0.0f)
					continue;
				const int across = 1 - axis;
				glm::vec2 trackMin, trackMax;
				trackMin[axis] = rect.Min[axis] + inset;
				trackMax[axis] = rect.Max[axis] - inset;
				trackMax[across] = rect.Max[across] - inset;
				trackMin[across] = trackMax[across] - thickness;
				const float length = trackMax[axis] - trackMin[axis];
				const float thumbLength = std::max(length * viewport / content, thickness * 2.0f);
				const float travel = std::max(content - viewport, 1e-3f);
				glm::vec2 thumbMin = trackMin, thumbMax = trackMax;
				thumbMin[axis] = trackMin[axis] + (length - thumbLength) * std::clamp(scroll.ScrollPosition[axis] / travel, 0.0f, 1.0f);
				thumbMax[axis] = thumbMin[axis] + thumbLength;
				renderer.SubmitUIRect(trackMin, trackMax, track, nullptr, 0, &clip);
				renderer.SubmitUIRect(thumbMin, thumbMax, thumb, nullptr, 0, &clip);
			}
		}

	}

	namespace {

		void SubmitToggleBox(SceneRenderer& renderer, const UIRectangle& rect, bool on, const UIWidgetStyle& style, const UIStateStyle& state,
			const glm::vec4& accent, float scale, uint32_t entityID, const glm::vec4& clip)
		{
			const UIRectangle box = ComputeUIToggleBox(rect, scale);
			UIRectStyle frame;
			frame.Color = state.Background;
			frame.CornerRadius = style.CornerRadius * scale;
			frame.BorderWidth = state.BorderWidth * scale;
			frame.BorderColor = state.Border;
			renderer.SubmitUIRect(box.Min, box.Max, frame, nullptr, entityID, &clip);
			if (on)
			{
				const float inset = std::max(box.GetSize().x * 0.25f, 4.0f * scale);
				UIRectStyle check;
				check.Color = accent;
				check.CornerRadius = std::max(style.CornerRadius - 3.0f, 0.0f) * scale;
				renderer.SubmitUIRect(box.Min + inset, box.Max - inset, check, nullptr, entityID, &clip);
			}
		}

		// The track is the state's background, the fill the accent, the knob the state's text color with its border.
		void SubmitSlider(SceneRenderer& renderer, const UIRectangle& rect, const UISliderComponent& slider, const UIStateStyle& state,
			const glm::vec4& accent, float scale, uint32_t entityID, const glm::vec4& clip)
		{
			const UISliderGeometry geometry = ComputeUISliderGeometry(rect, slider.Value, slider.Min, slider.Max, scale);
			const float halfTrack = geometry.Track.GetSize().y * 0.5f;
			UIRectStyle track;
			track.Color = state.Background;
			track.CornerRadius = halfTrack;
			renderer.SubmitUIRect(geometry.Track.Min, geometry.Track.Max, track, nullptr, entityID, &clip);
			UIRectStyle fill = track;
			fill.Color = accent;
			renderer.SubmitUIRect(geometry.Track.Min, glm::vec2(geometry.Knob.x, geometry.Track.Max.y), fill, nullptr, entityID, &clip);
			UIRectStyle knob;
			knob.Color = state.Text;
			knob.CornerRadius = geometry.KnobRadius;
			knob.BorderWidth = state.BorderWidth * scale;
			knob.BorderColor = state.Border;
			renderer.SubmitUIRect(geometry.Knob - geometry.KnobRadius, geometry.Knob + geometry.KnobRadius, knob, nullptr, entityID, &clip);
		}

		// A downward-pointing arrow at the right of a dropdown, built from shrinking bars.
		void SubmitDropdownArrow(SceneRenderer& renderer, const UIRectangle& rect, bool open, const glm::vec4& color, float scale,
			uint32_t entityID, const glm::vec4& clip)
		{
			const float size = std::min(rect.GetSize().y * 0.3f, 12.0f * scale);
			const glm::vec2 center(rect.Max.x - std::min(rect.GetSize().y, 48.0f * scale) * 0.5f, (rect.Min.y + rect.Max.y) * 0.5f);
			// A triangle twice as wide as tall, one whole pixel row at a time: rows that met between pixels
			// would blend at their seams and show as stripes.
			const int rows = std::max(static_cast<int>(std::round(size)), 1);
			const float top = std::round(center.y - static_cast<float>(rows) * 0.5f);
			UIRectStyle style;
			style.Color = color;
			for (int i = 0; i < rows; i++)
			{
				// Each row as wide as the triangle at its middle.
				const float fromPoint = (static_cast<float>(open ? i : rows - 1 - i) + 0.5f) / static_cast<float>(rows);
				const float halfWidth = size * fromPoint;
				const float y = top + static_cast<float>(i);
				renderer.SubmitUIRect(glm::vec2(center.x - halfWidth, y), glm::vec2(center.x + halfWidth, y + 1.0f), style, nullptr, entityID, &clip);
			}
		}

		void SubmitFocusRing(SceneRenderer& renderer, const UIRectangle& rect, float cornerRadius, const UITheme& theme, float scale, const glm::vec4& clip)
		{
			if (theme.FocusRingWidth <= 0.0f)
				return;
			const float gap = theme.FocusRingGap * scale;
			UIRectStyle ring;
			ring.Color = glm::vec4(0.0f);
			ring.CornerRadius = cornerRadius + gap;
			ring.BorderWidth = theme.FocusRingWidth * scale;
			ring.BorderColor = theme.Accent;
			renderer.SubmitUIRect(rect.Min - gap, rect.Max + gap, ring, nullptr, 0, &clip);
		}

	}

	std::optional<Scene::UIRectPlacement> Scene::GetUIRectPlacement(Entity entity) const
	{
		if (!entity || !entity.HasComponent<UIRectComponent>())
			return std::nullopt;
		auto it = m_UIElementIndex.find(static_cast<entt::entity>(entity));
		if (it == m_UIElementIndex.end())
			return std::nullopt;
		const UIElement& element = m_UIElements[it->second];
		return UIRectPlacement { element.Rect, element.ParentArea, element.Scale, element.PlacedByLayout };
	}

	Entity Scene::FindUIRectAt(const glm::vec2& pixel)
	{
		for (auto it = m_UIElements.rbegin(); it != m_UIElements.rend(); ++it)
		{
			if (it->Handle != it->Canvas && m_Registry.all_of<UIRectComponent>(it->Handle) && it->Rect.Contains(pixel) && it->Clip.Contains(pixel))
				return Entity(it->Handle, this);
		}
		return {};
	}

	Ref<const UITheme> Scene::GetUIThemeFor(Entity entity) const
	{
		for (Entity ancestor = entity; ancestor; ancestor = ancestor.GetParent())
		{
			if (const auto* canvas = ancestor.TryGetComponent<UICanvasComponent>())
				return ResolveCanvasTheme(canvas->Theme);
		}
		return ResolveCanvasTheme("");
	}

	Scene::GameUITheme Scene::s_GameUITheme;

	namespace {

		std::string ProjectUITheme()
		{
			const Ref<Project> project = Project::GetActive();
			return project ? project->GetConfig().UITheme : std::string();
		}

	}

	void Scene::SetGameUITheme(const std::string& path, float fadeSeconds)
	{
		// A player who asked for less motion gets the new theme at once.
		if (Accessibility::Get().ReduceMotion)
			fadeSeconds = 0.0f;
		GameUITheme& game = s_GameUITheme;
		// The fade starts from what canvases show this moment, a fade under way included.
		Ref<const UITheme> now = ResolveCanvasTheme("");
		game.Set = true;
		game.Path = path;
		game.Fade = std::isfinite(fadeSeconds) ? std::max(fadeSeconds, 0.0f) : 0.0f;
		game.Elapsed = 0.0f;
		game.From = game.Fade > 0.0f ? now : nullptr;
		game.Blended = nullptr;
	}

	std::string Scene::GetGameUITheme()
	{
		return s_GameUITheme.Set ? s_GameUITheme.Path : ProjectUITheme();
	}

	void Scene::ResetGameUITheme()
	{
		s_GameUITheme = GameUITheme {};
	}

	Ref<const UITheme> Scene::ResolveCanvasTheme(const std::string& canvasTheme)
	{
		// While a color-blind filter is on, a theme with a ColorBlind section is drawn in those colors.
		const AccessibilitySettings& accessibility = Accessibility::Get();
		const auto adapt = [&accessibility](const Ref<const UITheme>& theme) -> Ref<const UITheme>
		{
			if (theme && theme->ColorBlind && accessibility.ColorBlind != ColorBlindMode::None)
				return theme->ColorBlind;
			return theme;
		};
		// A canvas that names a theme keeps it whatever the game's theme is.
		if (!canvasTheme.empty())
			return adapt(AssetManager::GetUITheme(canvasTheme));
		GameUITheme& game = s_GameUITheme;
		// High Contrast takes the place of the game's theme, not of themes canvases name for themselves.
		Ref<const UITheme> target = adapt(AssetManager::GetUITheme(accessibility.HighContrast ? std::string(c_HighContrastUIThemePath) : GetGameUITheme()));
		if (!game.From || game.Elapsed >= game.Fade)
			return target;
		if (!game.Blended)
			game.Blended = CreateRef<const UITheme>(BlendUIThemes(*game.From, *target, game.Elapsed / game.Fade));
		return game.Blended;
	}

	void Scene::AdvanceGameUITheme(float seconds)
	{
		GameUITheme& game = s_GameUITheme;
		if (!game.From)
			return;
		game.Elapsed += std::isfinite(seconds) ? std::max(seconds, 0.0f) : 0.0f;
		// Turning on reduce motion during a fade finishes it.
		if (Accessibility::Get().ReduceMotion)
			game.Elapsed = game.Fade;
		game.Blended = nullptr;
		if (game.Elapsed >= game.Fade)
			game.From = nullptr;
	}

	const UITheme& Scene::GetUITheme(const UIElement& element) const
	{
		auto it = m_UICanvasThemes.find(element.Canvas);
		return it != m_UICanvasThemes.end() ? *it->second : GetDefaultUITheme();
	}

	glm::vec4 Scene::GetUITextColor(const UIElement& element, const TextComponent& text) const
	{
		const UIWidgetState state = GetUIWidgetState(element);
		const bool widget = IsUIWidget(element.Handle);
		if (!text.ThemeColor)
		{
			// A label of its own color still shows that its widget is off.
			const bool dim = widget && state == UIWidgetState::Disabled;
			return glm::vec4(glm::vec3(text.Color), text.Color.a * (dim ? 0.5f : 1.0f));
		}
		const UITheme& theme = GetUITheme(element);
		const std::string& styleClass = GetUIStyleClass(element);
		static constexpr std::pair<UIThemeWidget, bool (*)(const entt::registry&, entt::entity)> c_Widgets[] = {
			{ UIThemeWidget::Button, [](const entt::registry& r, entt::entity e) { return r.all_of<UIButtonComponent>(e); } },
			{ UIThemeWidget::Toggle, [](const entt::registry& r, entt::entity e) { return r.all_of<UIToggleComponent>(e); } },
			{ UIThemeWidget::Dropdown, [](const entt::registry& r, entt::entity e) { return r.all_of<UIDropdownComponent>(e); } },
			{ UIThemeWidget::TextInput, [](const entt::registry& r, entt::entity e) { return r.all_of<UITextInputComponent>(e); } },
			{ UIThemeWidget::Slider, [](const entt::registry& r, entt::entity e) { return r.all_of<UISliderComponent>(e); } },
		};
		for (const auto& [kind, has] : c_Widgets)
		{
			if (has(m_Registry, element.Handle))
				return theme.Get(kind, styleClass).Get(state).Text;
		}
		return text.RuntimeStyleSize > 0.0f ? text.RuntimeStyleColor : theme.TextColor;
	}

	UIWidgetState Scene::GetUIWidgetState(const UIElement& element) const
	{
		const UUID id = m_Registry.get<IDComponent>(element.Handle).ID;
		if (auto it = m_UIStateOverrides.find(id); it != m_UIStateOverrides.end())
			return it->second;
		if (!element.Interactable)
			return UIWidgetState::Disabled;
		if (m_UIPressed == id || m_UIOpenDropdown == id)
			return UIWidgetState::Pressed;
		if (m_UIHovered == id)
			return UIWidgetState::Hover;
		if (m_UIFocused == id)
			return UIWidgetState::Focused;
		return UIWidgetState::Normal;
	}

	const std::string& Scene::GetUIStyleClass(const UIElement& element) const
	{
		static const std::string c_None;
		const auto* rect = m_Registry.try_get<UIRectComponent>(element.Handle);
		return rect ? rect->StyleClass : c_None;
	}

	void Scene::SubmitUI(SceneRenderer& renderer)
	{
		// Scroll bars go over the scrolled content, so each waits until its scroll area's last descendant.
		std::vector<size_t> pendingScrollbars;
		const auto flushScrollbars = [&](size_t index)
		{
			while (!pendingScrollbars.empty() && m_UIElements[pendingScrollbars.back()].SubtreeEnd <= index)
			{
				const UIElement& owner = m_UIElements[pendingScrollbars.back()];
				const glm::vec4 clip(owner.Clip.Min, owner.Clip.Max);
				const auto forced = m_UIStateOverrides.find(m_Registry.get<IDComponent>(owner.Handle).ID);
				const bool hovered = forced != m_UIStateOverrides.end() ? forced->second == UIWidgetState::Hover
					: owner.Rect.Contains(m_UIPointer) && owner.Clip.Contains(m_UIPointer);
				SubmitScrollbars(renderer, owner.Rect, m_Registry.get<UIScrollComponent>(owner.Handle), owner.Scale, clip,
					GetUITheme(owner), GetUIStyleClass(owner), hovered);
				pendingScrollbars.pop_back();
			}
		};

		for (size_t elementIndex = 0; elementIndex < m_UIElements.size(); elementIndex++)
		{
			flushScrollbars(elementIndex);
			const UIElement& element = m_UIElements[elementIndex];
			Entity entity(element.Handle, this);
			const UUID id = entity.GetUUID();
			const glm::vec4 clip(element.Clip.Min, element.Clip.Max);
			const UITheme& theme = GetUITheme(element);
			const std::string& styleClass = GetUIStyleClass(element);
			const UIWidgetState widgetState = GetUIWidgetState(element);
			const auto* button = m_Registry.try_get<UIButtonComponent>(element.Handle);
			auto* dropdown = m_Registry.try_get<UIDropdownComponent>(element.Handle);
			const UIImageComponent* imageForRing = m_Registry.try_get<UIImageComponent>(element.Handle);
			// The theme style a Theme Style image draws in: its widget's, or a panel's.
			const UIThemeWidget imageWidget = button ? UIThemeWidget::Button : dropdown ? UIThemeWidget::Dropdown
				: m_Registry.all_of<UITextInputComponent>(element.Handle) ? UIThemeWidget::TextInput : UIThemeWidget::Panel;
			if (auto* image = m_Registry.try_get<UIImageComponent>(element.Handle); image && image->Visible)
			{
				// A button (or a dropdown, with the button's colors) shows its state through its image.
				glm::vec4 color = image->Color;
				float cornerRadius = image->CornerRadius, borderWidth = image->BorderWidth;
				glm::vec4 borderColor = image->BorderColor;
				if (button)
				{
					color = button->GetColor(widgetState, theme.Get(UIThemeWidget::Button, styleClass));
				}
				else if (dropdown)
				{
					color = theme.Get(UIThemeWidget::Dropdown, styleClass).Get(widgetState).Background;
				}
				if (image->ThemeStyle)
				{
					// The theme's whole look for its widget (a panel when it has none), its state included.
					const UIWidgetStyle& style = theme.Get(imageWidget, styleClass);
					// A panel looks the same whatever the pointer does, and when it lets clicks through.
					const UIStateStyle& state = style.Get(imageWidget == UIThemeWidget::Panel ? UIWidgetState::Normal : widgetState);
					if (!button)
						color = state.Background;
					cornerRadius = style.CornerRadius;
					borderWidth = state.BorderWidth;
					borderColor = state.Border;
				}
				if (image->LoadedTexturePath != image->TexturePath)
				{
					// UI is drawn into the finished (sRGB) image, so image pixels are used as they are.
					image->RuntimeTexture = image->TexturePath.empty() ? nullptr : AssetManager::GetTexture(image->TexturePath, TextureColorSpace::Linear);
					image->LoadedTexturePath = image->TexturePath;
				}
				const bool sliced = image->RuntimeTexture && glm::any(glm::greaterThan(image->SliceBorder, glm::vec4(0.0f)));
				if (sliced)
				{
					SubmitSlicedImage(renderer, element.Rect, image->RuntimeTexture, image->SliceBorder, color, element.Scale,
						entity.GetRenderID(), clip);
				}
				else
				{
					UIRectStyle style;
					style.Color = color;
					style.CornerRadius = cornerRadius * element.Scale;
					style.BorderWidth = borderWidth * element.Scale;
					style.BorderColor = borderColor;
					renderer.SubmitUIRect(element.Rect.Min, element.Rect.Max, style, image->RuntimeTexture, entity.GetRenderID(), &clip);
				}
			}

			// Widget parts, and the area their label (Text) is laid out in.
			UIRectangle labelArea = element.Rect;
			if (const auto* toggle = m_Registry.try_get<UIToggleComponent>(element.Handle))
			{
				const UIWidgetStyle& style = theme.Get(UIThemeWidget::Toggle, styleClass);
				SubmitToggleBox(renderer, element.Rect, toggle->On, style, style.Get(widgetState), theme.Accent, element.Scale, entity.GetRenderID(), clip);
				labelArea = ComputeUIToggleLabelArea(element.Rect, element.Scale);
			}
			if (const auto* slider = m_Registry.try_get<UISliderComponent>(element.Handle))
				SubmitSlider(renderer, element.Rect, *slider, theme.Get(UIThemeWidget::Slider, styleClass).Get(widgetState), theme.Accent,
					element.Scale, entity.GetRenderID(), clip);
			if (dropdown)
			{
				SubmitDropdownArrow(renderer, element.Rect, m_UIOpenDropdown == id, theme.Get(UIThemeWidget::Dropdown, styleClass).Get(widgetState).Text,
					element.Scale, entity.GetRenderID(), clip);
				labelArea = ComputeUIDropdownLabelArea(element.Rect, element.Scale);
				// The dropdown's Text shows its selected option.
				auto* label = m_Registry.try_get<TextComponent>(element.Handle);
				if (label && dropdown->Selected >= 0 && dropdown->Selected < static_cast<int>(dropdown->Options.size()))
					label->Text = dropdown->Options[static_cast<size_t>(dropdown->Selected)];
			}

			// A binding button's Text shows its action's input, or that it's waiting for one.
			if (const auto* binding = m_Registry.try_get<UIBindingComponent>(element.Handle); binding && binding->Kind != UIBindingKind::ResetAll)
			{
				if (auto* label = m_Registry.try_get<TextComponent>(element.Handle))
				{
					const PlayerControls::Side side = binding->Kind == UIBindingKind::Gamepad ? PlayerControls::Side::Gamepad : PlayerControls::Side::Keyboard;
					const std::optional<InputBinding> current = PlayerControls::GetBinding(binding->Action, side);
					label->Text = binding->RuntimeListening ? (side == PlayerControls::Side::Gamepad ? "Press a button\u2026" : "Press a key\u2026")
						: current ? PlayerControls::GetLabel(*current) : std::string("Not set");
				}
			}
			if (m_Registry.all_of<UITextInputComponent>(element.Handle))
				SubmitUITextInput(renderer, element, clip);
			else if (auto* text = m_Registry.try_get<TextComponent>(element.Handle); text && text->Visible && !text->Text.empty())
			{
				if (const TextLayout* layout = LayoutTextComponent(*text, text->GetDrawnSize() * element.Scale * GetUITextScale(), labelArea.GetSize()))
				{
					const UIRectangle textClip = text->Overflow == TextOverflow::Clip ? element.Clip.Intersect(labelArea) : element.Clip;
					const glm::vec4 clipRect(textClip.Min, textClip.Max);
					if (text->UsesRichLayout())
					{
						SubmitRichTextUI(renderer, *text, labelArea.Min, GetUITextColor(element, *text), entity.GetRenderID(), &clipRect);
					}
					else
					{
						TextStyle style;
						style.Color = GetUITextColor(element, *text);
						style.OutlineColor = text->OutlineColor;
						style.OutlineWidth = text->OutlineWidth;
						renderer.SubmitUIText(text->RuntimeFont, *layout, labelArea.Min, style, entity.GetRenderID(), &clipRect);
					}
				}
			}

			// Keyboard and gamepad focus shows as a ring around the focused UI.
			if (m_UIFocused == id || widgetState == UIWidgetState::Focused)
			{
				float ringCorner = imageForRing ? imageForRing->CornerRadius : 0.0f;
				if (imageForRing && imageForRing->ThemeStyle)
				{
					ringCorner = theme.Get(imageWidget, styleClass).CornerRadius;
				}
				SubmitFocusRing(renderer, element.Rect, ringCorner * element.Scale, theme, element.Scale, clip);
			}

			if (const auto* scroll = m_Registry.try_get<UIScrollComponent>(element.Handle); scroll && scroll->ShowScrollbars)
				pendingScrollbars.push_back(elementIndex);
		}
		flushScrollbars(m_UIElements.size());
		SubmitUIDropdownList(renderer);
		SubmitUITooltip(renderer);
	}

	Scene::TextLink Scene::FindTextLinkAt(const glm::vec2& pointer, const glm::vec2& screen, UUID uiTarget)
	{
		// Screen text first, front to back, until UI that stops the pointer is in front of it.
		const bool modal = m_UIModalCanvas != entt::null;
		for (auto it = m_UIElements.rbegin(); it != m_UIElements.rend(); ++it)
		{
			if ((modal && it->Canvas != m_UIModalCanvas) || !it->Clip.Contains(pointer))
				continue;
			const UUID id = m_Registry.get<IDComponent>(it->Handle).ID;
			auto* text = m_Registry.try_get<TextComponent>(it->Handle);
			if (it->Interactable && text && text->Rich && text->Visible && !text->Text.empty()
				&& !m_Registry.all_of<UITextInputComponent>(it->Handle))
			{
				// Laid out here as SubmitUI draws it (the layout is cached), so a click needs no frame drawn first.
				UIRectangle labelArea = it->Rect;
				if (m_Registry.all_of<UIToggleComponent>(it->Handle))
					labelArea = ComputeUIToggleLabelArea(it->Rect, it->Scale);
				else if (m_Registry.all_of<UIDropdownComponent>(it->Handle))
					labelArea = ComputeUIDropdownLabelArea(it->Rect, it->Scale);
				if (LayoutTextComponent(*text, text->GetDrawnSize() * it->Scale * GetUITextScale(), labelArea.GetSize()) && !text->RuntimeRich.Links.empty())
				{
					const UIRectangle textClip = text->Overflow == TextOverflow::Clip ? it->Clip.Intersect(labelArea) : it->Clip;
					if (textClip.Contains(pointer))
					{
						if (const int link = FindRichTextLink(*text, pointer - labelArea.Min); link >= 0)
							return { id, link };
					}
				}
			}
			if (id == uiTarget)
				return {};
		}
		if (uiTarget || modal)
			return {};

		// Then world text, the nearest link the camera's ray through the pointer meets in a text's plane.
		std::vector<entt::entity> linked;
		for (auto [handle, text] : m_Registry.view<TextComponent>(entt::exclude<InactiveComponent>).each())
		{
			if (text.Rich && text.Visible && !text.Text.empty() && !text.RuntimeRich.Links.empty() && !m_UIEntities.contains(handle))
				linked.push_back(handle);
		}
		RenderCamera view;
		if (linked.empty() || screen.x <= 0.0f || screen.y <= 0.0f || !GetPrimaryCamera(screen.x / screen.y, view))
			return {};
		glm::vec3 origin(0.0f), direction(0.0f);
		Math::ScreenPointToRay(pointer, screen, glm::inverse(view.Projection * view.View), origin, direction);
		TextLink nearest;
		float nearestDistance = std::numeric_limits<float>::max();
		for (entt::entity handle : linked)
		{
			const TextComponent& text = m_Registry.get<TextComponent>(handle);
			const glm::mat4& toWorld = text.RuntimeWorldTransform;
			const glm::vec3 planePoint(toWorld[3]);
			const glm::vec3 normal = glm::cross(glm::vec3(toWorld[0]), glm::vec3(toWorld[1]));
			const float facing = glm::dot(direction, normal);
			if (std::abs(facing) < 1e-6f)
				continue;
			const float distance = glm::dot(planePoint - origin, normal) / facing;
			if (distance <= 0.0f || distance >= nearestDistance)
				continue;
			const glm::vec4 local = glm::inverse(toWorld) * glm::vec4(origin + direction * distance, 1.0f);
			// Text cut off at its box can't be clicked where it isn't drawn.
			const bool clipped = text.Overflow == TextOverflow::Clip && text.BoxSize.x > 0.0f && text.BoxSize.y > 0.0f;
			if (clipped && (local.x < 0.0f || local.y < 0.0f || local.x > text.BoxSize.x || local.y > text.BoxSize.y))
				continue;
			if (const int link = FindRichTextLink(text, glm::vec2(local)); link >= 0)
			{
				nearest = { m_Registry.get<IDComponent>(handle).ID, link };
				nearestDistance = distance;
			}
		}
		return nearest;
	}

	UUID Scene::FindUITooltipOwner(const glm::vec2& pointer) const
	{
		const bool modal = m_UIModalCanvas != entt::null;
		for (auto it = m_UIElements.rbegin(); it != m_UIElements.rend(); ++it)
		{
			if ((modal && it->Canvas != m_UIModalCanvas) || !it->Rect.Contains(pointer) || !it->Clip.Contains(pointer))
				continue;
			const UIRectComponent* rect = m_Registry.try_get<UIRectComponent>(it->Handle);
			// Disabled UI still explains itself (often why it is disabled).
			if (rect && !rect->Tooltip.empty())
				return m_Registry.get<IDComponent>(it->Handle).ID;
			const UIImageComponent* image = m_Registry.try_get<UIImageComponent>(it->Handle);
			if (it->Interactable && ((rect && rect->Focusable) || (image && image->Visible) || m_Registry.all_of<UIScrollComponent>(it->Handle)
				|| IsUIWidget(it->Handle)))
				return 0;
		}
		return 0;
	}

	void Scene::SetUIStateOverride(UUID id, std::optional<UIWidgetState> state)
	{
		if (state)
			m_UIStateOverrides[id] = *state;
		else
			m_UIStateOverrides.erase(id);
	}

	void Scene::PreviewUITooltip(UUID id, const glm::vec2& pointer)
	{
		m_UITooltipOwner = id;
		m_UITooltipDismissed = false;
		m_UITooltipPreview = id != 0;
		m_UIPointer = pointer;
	}

	void Scene::PreviewUIDropdownList(UUID id, int highlight)
	{
		m_UIOpenDropdown = id;
		m_UIDropdownHighlight = id ? highlight : -1;
	}

	UUID Scene::GetShownUITooltip() const
	{
		if (m_UITooltipPreview)
			return FindUIElement(m_UITooltipOwner) ? m_UITooltipOwner : UUID(0);
		if (!m_UITooltipOwner || m_UITooltipDismissed || m_UIOpenDropdown)
			return 0;
		const UIElement* element = FindUIElement(m_UITooltipOwner);
		if (!element)
			return 0;
		const float delay = std::max(GetUITheme(*element).TooltipDelay, 0.0f);
		const float rested = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_UITooltipSince).count();
		return rested >= delay ? m_UITooltipOwner : UUID(0);
	}

	void Scene::SubmitUITooltip(SceneRenderer& renderer)
	{
		const UUID owner = GetShownUITooltip();
		const UIElement* element = owner ? FindUIElement(owner) : nullptr;
		const UIRectComponent* rect = element ? m_Registry.try_get<UIRectComponent>(element->Handle) : nullptr;
		if (!rect || rect->Tooltip.empty())
			return;
		const UITheme& theme = GetUITheme(*element);
		const UITextStyle caption = theme.GetTextStyle(UITextStyleKind::Caption);
		const Ref<Font> font = AssetManager::GetFont(caption.Font);
		if (!font)
			return;

		// A box of Caption-size text below and right of the pointer, wrapped at a comfortable width, kept on
		// the screen (above the pointer when there is no room below).
		const float scale = element->Scale;
		const glm::vec2 screen(static_cast<float>(renderer.GetViewportWidth()), static_cast<float>(renderer.GetViewportHeight()));
		const glm::vec2 padding = glm::vec2(10.0f, 6.0f) * scale;
		TextLayoutSettings settings;
		settings.Size = std::max(caption.Size, 1.0f) * scale;
		settings.BoxSize = glm::vec2(std::min(480.0f * scale, std::max(screen.x - padding.x * 2.0f - 8.0f, 1.0f)), 0.0f);
		const TextLayout measured = LayoutText(*font, rect->Tooltip, settings);
		settings.BoxSize = glm::vec2(std::ceil(measured.Size.x), 0.0f);
		const TextLayout layout = LayoutText(*font, rect->Tooltip, settings);
		const glm::vec2 boxSize = glm::ceil(layout.Size) + padding * 2.0f;
		const float margin = 4.0f * scale;
		glm::vec2 boxMin = m_UIPointer + glm::vec2(12.0f, 20.0f) * scale;
		if (boxMin.y + boxSize.y > screen.y - margin)
			boxMin.y = m_UIPointer.y - 8.0f * scale - boxSize.y;
		boxMin = glm::clamp(boxMin, glm::vec2(margin), glm::max(screen - boxSize - margin, glm::vec2(margin)));
		boxMin = glm::floor(boxMin);

		const UIWidgetStyle& style = theme.Get(UIThemeWidget::Tooltip, GetUIStyleClass(*element));
		const UIStateStyle& normal = style.Get(UIWidgetState::Normal);
		UIRectStyle background;
		background.Color = normal.Background;
		background.CornerRadius = style.CornerRadius * scale;
		background.BorderWidth = normal.BorderWidth * scale;
		background.BorderColor = normal.Border;
		const glm::vec4 clip(glm::vec2(0.0f), screen);
		const uint32_t entityID = Entity(element->Handle, this).GetRenderID();
		renderer.SubmitUIRect(boxMin, boxMin + boxSize, background, nullptr, entityID, &clip);
		TextStyle text;
		text.Color = normal.Text;
		renderer.SubmitUIText(font, layout, boxMin + padding, text, entityID, &clip);
	}

	void Scene::SubmitUIDropdownList(SceneRenderer& renderer)
	{
		const UIElement* element = FindUIElement(m_UIOpenDropdown);
		Entity entity = TryGetEntityByUUID(m_UIOpenDropdown);
		const auto* dropdown = entity ? entity.TryGetComponent<UIDropdownComponent>() : nullptr;
		if (!element || !dropdown || dropdown->Options.empty())
			return;

		// The list draws over everything, as tall as the dropdown per row, in the dropdown's font.
		const glm::vec2 screen(static_cast<float>(renderer.GetViewportWidth()), static_cast<float>(renderer.GetViewportHeight()));
		const size_t count = dropdown->Options.size();
		const UIRectangle list = ComputeUIDropdownList(element->Rect, count, screen);
		const glm::vec4 clip(glm::vec2(0.0f), screen);
		const uint32_t entityID = entity.GetRenderID();
		const UITheme& theme = GetUITheme(*element);
		const UIWidgetStyle& listStyle = theme.Get(UIThemeWidget::DropdownList, GetUIStyleClass(*element));
		const UIStateStyle& normal = listStyle.Get(UIWidgetState::Normal);
		UIRectStyle background;
		background.Color = normal.Background;
		background.CornerRadius = listStyle.CornerRadius * element->Scale;
		background.BorderWidth = normal.BorderWidth * element->Scale;
		background.BorderColor = normal.Border;
		renderer.SubmitUIRect(list.Min, list.Max, background, nullptr, entityID, &clip);

		const TextComponent* label = entity.TryGetComponent<TextComponent>();
		const Ref<Font> font = AssetManager::GetFont(label ? label->GetDrawnFontPath() : std::string());
		const float rowHeight = list.GetSize().y / static_cast<float>(count);
		for (size_t i = 0; i < count; i++)
		{
			const UIRectangle row { glm::vec2(list.Min.x, list.Min.y + rowHeight * static_cast<float>(i)),
				glm::vec2(list.Max.x, list.Min.y + rowHeight * static_cast<float>(i + 1)) };
			if (static_cast<int>(i) == m_UIDropdownHighlight)
			{
				UIRectStyle highlight;
				highlight.Color = listStyle.Get(UIWidgetState::Hover).Background;
				highlight.CornerRadius = std::max(listStyle.CornerRadius - 2.0f, 0.0f) * element->Scale;
				const float inset = 3.0f * element->Scale;
				renderer.SubmitUIRect(row.Min + inset, row.Max - inset, highlight, nullptr, entityID, &clip);
			}
			if (!font)
				continue;
			TextLayoutSettings settings;
			settings.Size = (label ? label->GetDrawnSize() : TextComponent::DefaultScreenSize) * element->Scale * GetUITextScale();
			const UIRectangle area = ComputeUIDropdownLabelArea(row, element->Scale);
			settings.BoxSize = area.GetSize();
			settings.Wrap = false;
			settings.Alignment = label ? label->Alignment : TextAlignment::Left;
			settings.VerticalAlignment = TextVerticalAlignment::Middle;
			settings.Overflow = TextOverflow::Ellipsis;
			const TextLayout layout = LayoutText(*font, dropdown->Options[i], settings);
			TextStyle style;
			style.Color = static_cast<int>(i) == dropdown->Selected ? theme.AccentLight
				: (label && !label->ThemeColor ? label->Color : normal.Text);
			renderer.SubmitUIText(font, layout, area.Min, style, entityID, &clip);
		}
	}

	const Scene::UIElement* Scene::FindUIElement(UUID id) const
	{
		auto entity = m_EntityMap.find(id);
		if (entity == m_EntityMap.end())
			return nullptr;
		auto element = m_UIElementIndex.find(entity->second);
		return element != m_UIElementIndex.end() ? &m_UIElements[element->second] : nullptr;
	}

	bool Scene::CanTakeUIFocus(UUID id) const
	{
		const UIElement* element = FindUIElement(id);
		if (!element || !element->Interactable)
			return false;
		if (m_UIModalCanvas != entt::null && element->Canvas != m_UIModalCanvas)
			return false;
		const UIRectComponent* rect = m_Registry.try_get<UIRectComponent>(element->Handle);
		return rect && (rect->Focusable || IsUIWidget(element->Handle));
	}

	bool Scene::IsUIWidget(entt::entity handle) const
	{
		return m_Registry.any_of<UIButtonComponent, UIToggleComponent, UISliderComponent, UIDropdownComponent, UITextInputComponent>(handle);
	}

	void Scene::ActivateUIWidget(UUID id, std::vector<UIEvent>& events)
	{
		Entity entity = TryGetEntityByUUID(id);
		if (!entity)
			return;
		if (auto* toggle = entity.TryGetComponent<UIToggleComponent>())
		{
			toggle->On = !toggle->On;
			events.push_back({ "changed", id, toggle->On });
		}
		if (auto* dropdown = entity.TryGetComponent<UIDropdownComponent>(); dropdown && !dropdown->Options.empty())
		{
			m_UIOpenDropdown = id;
			m_UIDropdownHighlight = std::clamp(dropdown->Selected, 0, static_cast<int>(dropdown->Options.size()) - 1);
		}
	}

	void Scene::SetUISliderValue(UUID id, float value, std::vector<UIEvent>& events)
	{
		Entity entity = TryGetEntityByUUID(id);
		auto* slider = entity ? entity.TryGetComponent<UISliderComponent>() : nullptr;
		if (!slider)
			return;
		value = SnapUISliderValue(value, slider->Min, slider->Max, slider->Step);
		if (value == slider->Value)
			return;
		slider->Value = value;
		events.push_back({ "changed", id, static_cast<double>(value) });
	}

	void Scene::SelectUIDropdownOption(UUID id, int index, std::vector<UIEvent>& events)
	{
		Entity entity = TryGetEntityByUUID(id);
		auto* dropdown = entity ? entity.TryGetComponent<UIDropdownComponent>() : nullptr;
		if (!dropdown || index < 0 || index >= static_cast<int>(dropdown->Options.size()) || index == dropdown->Selected)
			return;
		dropdown->Selected = index;
		if (auto* text = entity.TryGetComponent<TextComponent>())
			text->Text = dropdown->Options[static_cast<size_t>(index)];
		events.push_back({ "changed", id, static_cast<double>(index) });
	}

	void Scene::UpdateUIDropdownList(const glm::vec2& pointer, const glm::vec2& screen, std::vector<UIEvent>& events)
	{
		const UIElement* element = FindUIElement(m_UIOpenDropdown);
		Entity entity = TryGetEntityByUUID(m_UIOpenDropdown);
		const auto* dropdown = entity ? entity.TryGetComponent<UIDropdownComponent>() : nullptr;
		if (!element || !element->Interactable || !dropdown || dropdown->Options.empty())
		{
			m_UIOpenDropdown = 0;
			return;
		}

		const size_t count = dropdown->Options.size();
		const UIRectangle list = ComputeUIDropdownList(element->Rect, count, screen);
		const int row = UIDropdownRowAt(list, count, pointer);
		if (row >= 0 && Input::GetMouseDelta() != glm::vec2(0.0f))
			m_UIDropdownHighlight = row;

		const auto pressed = [](const char* action) { return InputMap::IsActionPressed(action, InputAccess::Raw); };
		const UUID id = m_UIOpenDropdown;
		if (Input::IsMouseButtonPressed(MouseButton::Left, InputAccess::Raw))
		{
			// A press anywhere closes the list: on a row it picks that option first. The press is the UI's
			// until it is let go, and clicks nothing else.
			if (row >= 0)
				SelectUIDropdownOption(id, row, events);
			m_UIOpenDropdown = 0;
			m_UIPressed = 0;
			m_UIPointerOwner = UIPointerOwner::UI;
			return;
		}
		if (pressed("ui_up"))
			m_UIDropdownHighlight = std::max(m_UIDropdownHighlight - 1, 0);
		if (pressed("ui_down"))
			m_UIDropdownHighlight = std::min(m_UIDropdownHighlight + 1, static_cast<int>(count) - 1);
		if (pressed("ui_accept"))
		{
			SelectUIDropdownOption(id, m_UIDropdownHighlight, events);
			m_UIOpenDropdown = 0;
		}
		else if (pressed("ui_cancel"))
		{
			m_UIOpenDropdown = 0;
		}
	}

	void Scene::ChangeUIFocus(UUID id, std::vector<UIEvent>& events)
	{
		if (id == m_UIFocused)
			return;
		if (m_UIFocused)
			events.push_back({ "unfocused", m_UIFocused });
		m_UIFocused = id;
		if (m_UIFocused)
			events.push_back({ "focused", m_UIFocused });
		// A text field gets the caret at the end of its text (a press then moves it where it lands).
		if (const UIElement* element = FindUIElement(id))
		{
			if (auto* input = m_Registry.try_get<UITextInputComponent>(element->Handle))
			{
				const auto* text = m_Registry.try_get<TextComponent>(element->Handle);
				input->RuntimeSelection.CollapseTo(text ? text->Text.size() : 0);
				m_UICaretMoved = std::chrono::steady_clock::now();
				KeepUITextCaretVisible(*element);
			}
		}
	}

	void Scene::EmitUIEvents(const std::vector<UIEvent>& events)
	{
		// UI events carry the UI entity as their last value (after the new value, for 'changed') and climb
		// through its parents.
		for (const UIEvent& event : events)
		{
			Entity source = TryGetEntityByUUID(event.Source);
			if (!source)
				continue;
			Scripting::ScriptValueList values;
			if (const bool* on = std::get_if<bool>(&event.Value))
				values.emplace_back(*on);
			else if (const double* number = std::get_if<double>(&event.Value))
				values.emplace_back(*number);
			else if (const std::string* text = std::get_if<std::string>(&event.Value))
				values.emplace_back(*text);
			// A dropdown's new value is the option chosen: a list position each language counts its own way.
			const bool option = event.Name == "changed" && source.HasComponent<UIDropdownComponent>();
			values.emplace_back(Scripting::ScriptEntity(source));
			Scripting::EmitScriptEventFrom(Scripting::ScriptEntity(source), event.Name, values,
				option ? std::optional<size_t>(0) : std::nullopt);
		}
	}

	void Scene::PlayUISounds(const std::vector<UIEvent>& events, UUID hovered, bool navigated)
	{
		enum class Sound { Click = 0, Toggle, Hover, Focus, Count };
		// UUID() makes a new random ID, so each starts as 0 (none) by hand.
		std::array<UUID, static_cast<size_t>(Sound::Count)> sources;
		sources.fill(UUID(0));
		const auto want = [&](Sound sound, UUID source)
		{
			if (!sources[static_cast<size_t>(sound)])
				sources[static_cast<size_t>(sound)] = source;
		};
		for (const UIEvent& event : events)
		{
			const UIElement* element = FindUIElement(event.Source);
			if (!element)
				continue;
			const bool toggle = m_Registry.all_of<UIToggleComponent>(element->Handle);
			// A toggle's click is its switch; a dropdown's choice is a click too.
			if (event.Name == "clicked" && !toggle)
				want(Sound::Click, event.Source);
			else if (event.Name == "changed" && toggle)
				want(Sound::Toggle, event.Source);
			else if (event.Name == "changed" && m_Registry.all_of<UIDropdownComponent>(element->Handle))
				want(Sound::Click, event.Source);
			else if (event.Name == "focused" && navigated)
				want(Sound::Focus, event.Source);
		}
		if (hovered)
			want(Sound::Hover, hovered);

		for (size_t sound = 0; sound < sources.size(); sound++)
		{
			const UUID source = sources[sound];
			if (!source)
				continue;
			const UIElement* element = FindUIElement(source);
			if (!element)
				continue;
			const UIThemeSounds& sounds = GetUITheme(*element).Sounds;
			const std::string* path[] = { &sounds.Click, &sounds.Toggle, &sounds.Hover, &sounds.Focus };
			if (!path[sound]->empty() && sounds.Volume > 0.0f)
				AudioEngine::PlayOneShot(*path[sound], sounds.Volume, "Effects");
		}
	}

	void Scene::ResetUIInput()
	{
		m_UIOpenDropdown = 0;
		m_UIDropdownHighlight = -1;
		m_UIHovered = 0;
		m_UIPressed = 0;
		m_UIFocused = 0;
		m_UITooltipOwner = 0;
		m_UITooltipDismissed = false;
		m_UITooltipPreview = false;
		m_LinkHovered = {};
		m_LinkPressed = {};
		StopUIBindingListen();
		m_UIPointer = glm::vec2(-1.0f);
		m_UIPointerOwner = UIPointerOwner::None;
		m_UICapture = InputCapture();
		Input::SetCapture(m_UICapture);
	}

	void Scene::UpdateUIInput()
	{
		const glm::vec2 screen(static_cast<float>(m_ViewportWidth), static_cast<float>(m_ViewportHeight));
		UpdateUILayout(screen);
		std::vector<UIEvent> events;
		const bool modal = m_UIModalCanvas != entt::null;
		const UUID focusedBefore = m_UIFocused;
		const UUID hoveredBefore = m_UIHovered;
		bool navigated = false;

		// A UIBinding waiting for an input takes every key, button and click until it has one.
		if (m_UIListening)
		{
			UpdateUIBindingListen(events);
			m_UICapture = InputCapture { true, true, true };
			Input::SetCapture(m_UICapture);
			EmitUIEvents(events);
			return;
		}

		// Focus on something hidden, disabled or behind a modal canvas is let go.
		if (m_UIFocused && !CanTakeUIFocus(m_UIFocused))
			ChangeUIFocus(0, events);

		// The pointer: the frontmost interactable rect under it that stops it (a panel with an image, a
		// focusable rect or a scroll area). Text and bare rects let it through, and so does UI scrolled
		// out of view. Under a modal canvas only its UI counts.
		glm::vec2 pointer = Input::GetMousePosition();
		const glm::vec2 pointerSpace = Input::GetViewportSize();
		if (pointerSpace.x > 0.0f && pointerSpace.y > 0.0f)
			pointer *= screen / pointerSpace;
		UUID target = 0;
		for (auto it = m_UIElements.rbegin(); it != m_UIElements.rend(); ++it)
		{
			if (!it->Interactable || (modal && it->Canvas != m_UIModalCanvas) || !it->Rect.Contains(pointer) || !it->Clip.Contains(pointer))
				continue;
			const UIRectComponent* rect = m_Registry.try_get<UIRectComponent>(it->Handle);
			const UIImageComponent* image = m_Registry.try_get<UIImageComponent>(it->Handle);
			if ((rect && rect->Focusable) || (image && image->Visible) || m_Registry.all_of<UIScrollComponent>(it->Handle) || IsUIWidget(it->Handle))
			{
				target = m_Registry.get<IDComponent>(it->Handle).ID;
				break;
			}
		}
		m_UIHovered = target;
		m_UIPointer = pointer;
		m_LinkHovered = m_UIOpenDropdown ? TextLink {} : FindTextLinkAt(pointer, screen, target);
		const bool overLink = m_LinkHovered.Link >= 0;

		// A tooltip waits for the pointer to rest on its UI; a press hides it until the pointer goes to other UI.
		if (const UUID tooltip = m_UIOpenDropdown ? UUID(0) : FindUITooltipOwner(pointer); tooltip != m_UITooltipOwner)
		{
			m_UITooltipOwner = tooltip;
			m_UITooltipSince = std::chrono::steady_clock::now();
			m_UITooltipDismissed = false;
		}
		m_UITooltipPreview = false;
		if (m_UITooltipOwner && (Input::IsMouseButtonPressed(MouseButton::Left, InputAccess::Raw)
			|| Input::IsMouseButtonPressed(MouseButton::Right, InputAccess::Raw)))
			m_UITooltipDismissed = true;

		// An open dropdown list sits over everything and takes every input until it closes.
		if (m_UIOpenDropdown)
		{
			m_UIHovered = 0;
			UpdateUIDropdownList(pointer, screen, events);
			if (!Input::IsMouseButtonDown(MouseButton::Left, InputAccess::Raw))
				m_UIPointerOwner = UIPointerOwner::None;
			m_UICapture = InputCapture { true, true, true };
			Input::SetCapture(m_UICapture);
			PlayUISounds(events, 0, false);
			EmitUIEvents(events);
			return;
		}

		// The wheel scrolls the frontmost scroll area under the pointer that has somewhere to go that way.
		if (const glm::vec2 wheel = Input::GetScrollDelta(InputAccess::Raw); wheel != glm::vec2(0.0f))
		{
			for (auto it = m_UIElements.rbegin(); it != m_UIElements.rend(); ++it)
			{
				UIScrollComponent* scroll = m_Registry.try_get<UIScrollComponent>(it->Handle);
				if (!scroll || !it->Interactable || (modal && it->Canvas != m_UIModalCanvas) || !it->Rect.Contains(pointer) || !it->Clip.Contains(pointer))
					continue;
				const glm::vec2 room = glm::max(scroll->RuntimeContentSize - scroll->RuntimeViewportSize, glm::vec2(0.0f));
				// A scroll area that only goes sideways takes the ordinary (vertical) wheel too.
				const glm::vec2 amount = scroll->Vertical ? glm::vec2(wheel.x, wheel.y) : glm::vec2(wheel.x + wheel.y, 0.0f);
				const bool canMove = (scroll->Horizontal && room.x > 0.0f && amount.x != 0.0f) || (scroll->Vertical && room.y > 0.0f && amount.y != 0.0f);
				if (!canMove)
					continue;
				scroll->ScrollPosition = glm::clamp(scroll->ScrollPosition - amount * scroll->WheelSpeed, glm::vec2(0.0f), room);
				break;
			}
		}

		if (Input::IsMouseButtonPressed(MouseButton::Left, InputAccess::Raw))
		{
			// A press belongs to whatever it started on until the button is let go, so a drag that starts
			// in the game and ends over a panel still reaches the game.
			m_UIPointerOwner = target || modal || overLink ? UIPointerOwner::UI : UIPointerOwner::Game;
			m_UIPressed = target;
			m_LinkPressed = m_LinkHovered;
			ChangeUIFocus(target && CanTakeUIFocus(target) ? target : UUID(0), events);
			if (const UIElement* element = FindUIElement(target); element && m_Registry.all_of<UITextInputComponent>(element->Handle))
			{
				const bool shift = Input::IsKeyDown(KeyCode::LeftShift, InputAccess::Raw) || Input::IsKeyDown(KeyCode::RightShift, InputAccess::Raw);
				PlaceUITextCaret(*element, pointer, shift);
			}
		}

		// A slider follows the pointer while the press that started on it is held.
		if (m_UIPressed && Input::IsMouseButtonDown(MouseButton::Left, InputAccess::Raw))
		{
			const UIElement* element = FindUIElement(m_UIPressed);
			if (const auto* slider = element ? m_Registry.try_get<UISliderComponent>(element->Handle) : nullptr)
				SetUISliderValue(m_UIPressed, UISliderValueAt(element->Rect, pointer.x, slider->Min, slider->Max, slider->Step, element->Scale), events);
			// A drag that started in a text field selects text, even past its edges.
			else if (element && element->Interactable && m_Registry.all_of<UITextInputComponent>(element->Handle)
				&& Input::GetMouseDelta() != glm::vec2(0.0f))
				PlaceUITextCaret(*element, pointer, true);
		}

		InputCapture capture;
		capture.Pointer = modal || m_UIPointerOwner == UIPointerOwner::UI || (m_UIPointerOwner == UIPointerOwner::None && (target || overLink));
		capture.Keyboard = modal;
		capture.Gamepad = modal;

		// A focused text field takes the whole keyboard: typing, and the keys that edit and move in it.
		const UIElement* editing = FindUIElement(m_UIFocused);
		if (editing && (!editing->Interactable || !m_Registry.all_of<UITextInputComponent>(editing->Handle)))
			editing = nullptr;
		if (editing)
		{
			capture.Keyboard = true;
			UpdateUITextInput(*editing, events);
		}

		if (Input::IsMouseButtonReleased(MouseButton::Left, InputAccess::Raw))
		{
			if (m_UIPressed && m_UIPressed == target)
			{
				events.push_back({ "clicked", target });
				ActivateUIWidget(target, events);
			}
			// A link is clicked when the press and the release are both on it.
			if (overLink && m_LinkPressed == m_LinkHovered)
			{
				Entity source = TryGetEntityByUUID(m_LinkHovered.Entity);
				const auto* text = source ? source.TryGetComponent<TextComponent>() : nullptr;
				if (text && static_cast<size_t>(m_LinkHovered.Link) < text->RuntimeRich.Links.size())
					events.push_back({ "link clicked", m_LinkHovered.Entity, text->RuntimeRich.Links[static_cast<size_t>(m_LinkHovered.Link)] });
			}
			m_UIPressed = 0;
			m_LinkPressed = {};
			m_UIPointerOwner = UIPointerOwner::None;
		}
		else if (!Input::IsMouseButtonDown(MouseButton::Left, InputAccess::Raw))
		{
			// The press ended without a release this frame (input was reset), so nobody holds it.
			m_UIPressed = 0;
			m_LinkPressed = {};
			m_UIPointerOwner = UIPointerOwner::None;
		}

		// Keyboard and gamepad navigation, while something has focus or a modal canvas is shown (so the
		// arrow keys stay the game's otherwise).
		if (m_UIFocused || modal)
		{
			std::vector<UUID> focusables;
			std::vector<UIRectangle> rects;
			int current = -1;
			for (const UIElement& element : m_UIElements)
			{
				const UUID id = m_Registry.get<IDComponent>(element.Handle).ID;
				if (!CanTakeUIFocus(id))
					continue;
				if (id == m_UIFocused)
					current = static_cast<int>(focusables.size());
				focusables.push_back(id);
				rects.push_back(element.Rect);
			}

			// In a text field the arrows, Enter and (on several lines) up and down edit the text instead.
			const bool multiLineEditing = editing && m_Registry.get<UITextInputComponent>(editing->Handle).MultiLine
				&& !m_Registry.get<UITextInputComponent>(editing->Handle).Password;
			const auto pressed = [&](const char* action)
			{
				const std::string_view name(action);
				if (editing && (name == "ui_left" || name == "ui_right" || name == "ui_accept"
					|| (multiLineEditing && (name == "ui_up" || name == "ui_down"))))
					return false;
				return InputMap::IsActionPressed(action, InputAccess::Raw);
			};
			const bool shift = Input::IsKeyDown(KeyCode::LeftShift, InputAccess::Raw) || Input::IsKeyDown(KeyCode::RightShift, InputAccess::Raw);
			const bool nextPressed = pressed("ui_next");
			const bool previous = pressed("ui_previous") || (nextPressed && shift);
			const bool next = nextPressed && !previous;
			const int count = static_cast<int>(focusables.size());
			if ((next || previous) && count > 0)
			{
				const int index = current < 0 ? (next ? 0 : count - 1) : (current + (next ? 1 : count - 1)) % count;
				ChangeUIFocus(focusables[static_cast<size_t>(index)], events);
				navigated = true;
			}
			else if (const UIElement* focused = FindUIElement(m_UIFocused);
				focused && m_Registry.all_of<UISliderComponent>(focused->Handle) && (pressed("ui_left") || pressed("ui_right")))
			{
				// Left and right move a focused slider instead of focus.
				const auto& slider = m_Registry.get<UISliderComponent>(focused->Handle);
				const float direction = (pressed("ui_right") ? 1.0f : 0.0f) - (pressed("ui_left") ? 1.0f : 0.0f);
				const float sign = slider.Max >= slider.Min ? 1.0f : -1.0f;
				SetUISliderValue(m_UIFocused, slider.Value + direction * sign * UISliderKeyStep(slider.Min, slider.Max, slider.Step), events);
			}
			else if (count > 0)
			{
				static constexpr std::pair<const char*, UINavigationDirection> c_Directions[] = {
					{ "ui_up", UINavigationDirection::Up }, { "ui_down", UINavigationDirection::Down },
					{ "ui_left", UINavigationDirection::Left }, { "ui_right", UINavigationDirection::Right } };
				for (const auto& [action, direction] : c_Directions)
				{
					if (!pressed(action))
						continue;
					// With nothing focused yet (a modal canvas just opened) the first press picks the first one.
					const int index = current < 0 ? 0 : FindUINavigationTarget(rects[static_cast<size_t>(current)], rects, direction, current);
					if (index >= 0)
					{
						ChangeUIFocus(focusables[static_cast<size_t>(index)], events);
						navigated = true;
					}
					break;
				}
			}

			if (pressed("ui_accept") && m_UIFocused)
			{
				events.push_back({ "clicked", m_UIFocused });
				ActivateUIWidget(m_UIFocused, events);
			}
			if (pressed("ui_cancel"))
			{
				if (m_UIFocused)
				{
					events.push_back({ "cancelled", m_UIFocused });
					// Escape leaves a text field (a second press then reaches the canvas or the menu).
					if (editing)
						ChangeUIFocus(0, events);
				}
				else if (modal)
					events.push_back({ "cancelled", m_Registry.get<IDComponent>(m_UIModalCanvas).ID });
			}
		}

		if (m_UIFocused != focusedBefore)
			ScrollUIIntoView(m_UIFocused);
		m_UICapture = capture;
		Input::SetCapture(capture);
		// The pointer moving onto a widget that can be used (not a panel or a disabled widget).
		UUID hoverEntered = 0;
		if (m_UIHovered && m_UIHovered != hoveredBefore)
		{
			const UIElement* hovered = FindUIElement(m_UIHovered);
			if (hovered && hovered->Interactable && IsUIWidget(hovered->Handle))
				hoverEntered = m_UIHovered;
		}
		PlayUISounds(events, hoverEntered, navigated);
		ApplyUIBindingClicks(events);
		EmitUIEvents(events);
	}

	void Scene::ApplyUIBindingClicks(std::vector<UIEvent>& events)
	{
		const size_t clicks = events.size();
		for (size_t i = 0; i < clicks; i++)
		{
			if (events[i].Name != "clicked" || m_UIListening)
				continue;
			Entity source = TryGetEntityByUUID(events[i].Source);
			auto* binding = source ? source.TryGetComponent<UIBindingComponent>() : nullptr;
			if (!binding)
				continue;
			if (binding->Kind == UIBindingKind::ResetAll)
			{
				PlayerControls::Reset();
				events.push_back({ "controls reset", events[i].Source });
			}
			else if (InputMap::HasAction(binding->Action))
			{
				binding->RuntimeListening = true;
				m_UIListening = events[i].Source;
			}
		}
	}

	void Scene::UpdateUIBindingListen(std::vector<UIEvent>& events)
	{
		Entity source = TryGetEntityByUUID(m_UIListening);
		auto* binding = source ? source.TryGetComponent<UIBindingComponent>() : nullptr;
		// Hidden, or gone, it stops waiting.
		if (!binding || !FindUIElement(m_UIListening))
		{
			StopUIBindingListen();
			return;
		}
		// Esc or a gamepad's Back gives up and keeps the binding as it was.
		if (Input::IsKeyPressed(KeyCode::Escape, InputAccess::Raw) || Input::IsGamepadButtonPressed(GamepadButton::Back, InputAccess::Raw))
		{
			StopUIBindingListen();
			events.push_back({ "cancelled", source.GetUUID() });
			return;
		}
		const std::optional<InputBinding> pressed = PlayerControls::GetPressedBinding();
		const PlayerControls::Side side = binding->Kind == UIBindingKind::Gamepad ? PlayerControls::Side::Gamepad : PlayerControls::Side::Keyboard;
		// An input from the other side (a key while waiting for a gamepad button) is passed over.
		if (!pressed || PlayerControls::SideOf(*pressed) != side)
			return;
		PlayerControls::Rebind(binding->Action, *pressed);
		StopUIBindingListen();
		events.push_back({ "rebound", source.GetUUID(), pressed->ToString() });
	}

	void Scene::StopUIBindingListen()
	{
		if (Entity source = TryGetEntityByUUID(m_UIListening))
		{
			if (auto* binding = source.TryGetComponent<UIBindingComponent>())
				binding->RuntimeListening = false;
		}
		m_UIListening = 0;
	}

	bool Scene::StartUIBindingListen(Entity entity)
	{
		auto* binding = entity ? entity.TryGetComponent<UIBindingComponent>() : nullptr;
		if (!binding || binding->Kind == UIBindingKind::ResetAll || !InputMap::HasAction(binding->Action) || !m_IsRunning)
			return false;
		StopUIBindingListen();
		binding->RuntimeListening = true;
		m_UIListening = entity.GetUUID();
		return true;
	}

	void Scene::ScrollUIIntoView(UUID id)
	{
		const UIElement* element = FindUIElement(id);
		if (!element)
			return;
		// Each scroll area above it moves just far enough to show it (its top-left first when it is larger).
		UIRectangle target = element->Rect;
		for (Entity ancestor = TryGetEntityByUUID(id).GetParent(); ancestor; ancestor = ancestor.GetParent())
		{
			auto* scroll = ancestor.TryGetComponent<UIScrollComponent>();
			const UIElement* view = scroll ? FindUIElement(ancestor.GetUUID()) : nullptr;
			if (!view)
				continue;
			// The scroll area's layout padding comes into view too, so the first and last items don't end
			// flush against its edges.
			const auto* layout = ancestor.TryGetComponent<UILayoutComponent>();
			const glm::vec4 margin = layout ? layout->Padding * view->Scale : glm::vec4(0.0f);
			glm::vec2 shift(0.0f);
			for (int axis = 0; axis < 2; axis++)
			{
				if (!(axis == 0 ? scroll->Horizontal : scroll->Vertical))
					continue;
				const float viewMin = view->Rect.Min[axis] + margin[axis], viewMax = view->Rect.Max[axis] - margin[axis + 2];
				if (target.Max[axis] > viewMax)
					shift[axis] = target.Max[axis] - viewMax;
				if (target.Min[axis] - shift[axis] < viewMin)
					shift[axis] = target.Min[axis] - viewMin;
			}
			const glm::vec2 room = glm::max(scroll->RuntimeContentSize - scroll->RuntimeViewportSize, glm::vec2(0.0f));
			const glm::vec2 before = scroll->ScrollPosition;
			scroll->ScrollPosition = glm::clamp(scroll->ScrollPosition + shift / view->Scale, glm::vec2(0.0f), room);
			const glm::vec2 moved = (scroll->ScrollPosition - before) * view->Scale;
			target.Min -= moved;
			target.Max -= moved;
		}
	}

	Entity Scene::GetUIHovered()
	{
		return TryGetEntityByUUID(m_UIHovered);
	}

	Entity Scene::GetUIPressed()
	{
		return TryGetEntityByUUID(m_UIPressed);
	}

	Entity Scene::GetUIFocused()
	{
		return TryGetEntityByUUID(m_UIFocused);
	}

	bool Scene::SetUIFocus(Entity entity)
	{
		// Lay out again first, so UI a script has just made or shown can take focus straight away.
		UpdateUILayout(glm::vec2(static_cast<float>(m_ViewportWidth), static_cast<float>(m_ViewportHeight)));
		const UUID id = entity ? entity.GetUUID() : UUID(0);
		if (id && !CanTakeUIFocus(id))
			return false;
		std::vector<UIEvent> events;
		ChangeUIFocus(id, events);
		if (id)
			ScrollUIIntoView(id);
		EmitUIEvents(events);
		return true;
	}

	glm::vec2 Scene::GetUIGrowth(entt::entity handle, float width, int depth)
	{
		if (GetUITextScale() == 1.0f || depth > 64)
			return glm::vec2(0.0f);
		glm::vec2 growth(0.0f);
		if (auto* text = m_Registry.try_get<TextComponent>(handle); text && text->Visible)
		{
			if (const auto* input = m_Registry.try_get<UITextInputComponent>(handle))
			{
				// A one-line box grows by the bigger line; a multi-line one keeps its size and scrolls.
				if (!(input->MultiLine && !input->Password))
					growth.y = text->GetDrawnSize() * (GetUITextScale() - 1.0f) * 1.2f;
			}
			else
			{
				growth = MeasureUITextGrowth(*text, width);
			}
		}
		// A layout's children add up along it and take the largest across it; a grid's, and those of an entity
		// without a layout (a panel around its content), take the largest of both.
		const auto* layout = m_Registry.try_get<UILayoutComponent>(handle);
		glm::vec2 along(0.0f), across(0.0f);
		for (UUID childID : m_Registry.get<RelationshipComponent>(handle).Children)
		{
			const auto it = m_EntityMap.find(childID);
			if (it == m_EntityMap.end() || m_Registry.all_of<UICanvasComponent>(it->second) || m_Registry.all_of<InactiveComponent>(it->second))
				continue;
			const auto* ui = m_Registry.try_get<UIRectComponent>(it->second);
			if (!ui || !ui->Visible)
				continue;
			// A child that stretches with this one is as wide as its share of it.
			const float childWidth = (ui->AnchorMax.x - ui->AnchorMin.x) * width + (ui->OffsetMax.x - ui->OffsetMin.x);
			const glm::vec2 child = GetUIGrowth(it->second, std::max(childWidth, 0.0f), depth + 1);
			along += child;
			across = glm::max(across, child);
		}
		glm::vec2 children = across;
		if (layout && layout->Direction == UILayoutDirection::Vertical)
			children.y = along.y;
		else if (layout && layout->Direction == UILayoutDirection::Horizontal)
			children.x = along.x;
		return glm::max(growth, children);
	}

}
