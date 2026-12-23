#include "bwpch.h"
#include "Bellows/Scene/Scene.h"

#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/UI/Accessibility.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace Bellows {

	namespace {

		// Subtitles are sized for a 1080-pixel-tall view and scale with the view's height.
		constexpr float c_ReferenceHeight = 1080.0f;
		constexpr float c_TextSize = 34.0f;				// Reference pixels, at a subtitle scale of 1
		constexpr float c_BottomMargin = 0.07f;			// Of the view's height, below the box
		constexpr float c_MaxWidth = 0.8f;				// Of the view's width
		constexpr float c_Padding = 0.45f;				// Ems around the text, inside the box

		// A subtitle's words shown as written: brackets in them are never read as rich text tags.
		std::string Escape(const std::string& text)
		{
			std::string out;
			out.reserve(text.size());
			for (char c : text)
			{
				if (c == '[')
					out += "[lb]";
				else if (c == ']')
					out += "[rb]";
				else if (c != '\r')
					out += c;
			}
			return out;
		}

	}

	void Scene::ShowSubtitle(const std::string& text, float seconds, const std::string& speaker)
	{
		if (text.empty() || !(seconds > 0.0f))
			return;
		m_Subtitles.push_back({ text, speaker, std::min(seconds, c_MaxSubtitleSeconds) });
		// The oldest lines make room for the newest.
		if (m_Subtitles.size() > c_MaxSubtitles)
			m_Subtitles.erase(m_Subtitles.begin(), m_Subtitles.end() - static_cast<std::ptrdiff_t>(c_MaxSubtitles));
	}

	void Scene::UpdateSubtitles(float seconds)
	{
		if (m_Subtitles.empty())
			return;
		const float step = std::isfinite(seconds) ? std::max(seconds, 0.0f) : 0.0f;
		for (Subtitle& subtitle : m_Subtitles)
			subtitle.Remaining -= step;
		std::erase_if(m_Subtitles, [](const Subtitle& subtitle) { return subtitle.Remaining <= 0.0f; });
	}

	void Scene::SubmitSubtitles(SceneRenderer& renderer)
	{
		m_SubtitleBounds = {};
		const AccessibilitySettings& accessibility = Accessibility::Get();
		if (m_Subtitles.empty() || !accessibility.Subtitles || m_ViewportWidth == 0 || m_ViewportHeight == 0)
			return;
		const glm::vec2 view(static_cast<float>(m_ViewportWidth), static_cast<float>(m_ViewportHeight));
		const float scale = view.y / c_ReferenceHeight;

		std::string markup;
		for (const Subtitle& subtitle : m_Subtitles)
		{
			if (!markup.empty())
				markup += "\n";
			if (!subtitle.Speaker.empty())
				markup += "[b]" + Escape(subtitle.Speaker) + ":[/b] ";
			markup += Escape(subtitle.Text);
		}

		if (!m_SubtitleText)
			m_SubtitleText = CreateRef<TextComponent>();
		TextComponent& text = *m_SubtitleText;
		text.Rich = true;
		text.Text = markup;
		text.Size = c_TextSize * accessibility.SubtitleScale;
		text.Color = glm::vec4(1.0f);
		text.Wrap = true;
		text.Alignment = TextAlignment::Center;
		text.VerticalAlignment = TextVerticalAlignment::Top;
		text.Overflow = TextOverflow::Visible;
		// A dark edge keeps the words readable with the box turned off.
		text.OutlineWidth = accessibility.SubtitleBackground < 0.5f ? 0.08f : 0.0f;
		text.OutlineColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);

		const float size = text.Size * scale;
		const float maxWidth = view.x * c_MaxWidth;
		const RichTextLayout* layout = LayoutRichTextComponent(text, [&]()
		{
			TextLayoutSettings settings;
			settings.Size = size;
			settings.BoxSize = glm::vec2(maxWidth, 0.0f);
			settings.Wrap = true;
			settings.Alignment = TextAlignment::Center;
			settings.VerticalAlignment = TextVerticalAlignment::Top;
			return settings;
		}());
		if (!layout || layout->Lines.empty())
			return;

		// The box hugs the widest line; the text is laid out centered in the full width.
		float left = maxWidth, right = 0.0f;
		for (const TextLine& line : layout->Lines)
		{
			left = std::min(left, line.Left);
			right = std::max(right, line.Left + line.Width);
		}
		const float padding = size * c_Padding;
		const glm::vec2 origin((view.x - maxWidth) * 0.5f, view.y * (1.0f - c_BottomMargin) - padding - layout->Size.y);
		m_SubtitleBounds = { origin + glm::vec2(left - padding, -padding), origin + glm::vec2(right + padding, layout->Size.y + padding) };
		if (accessibility.SubtitleBackground > 0.0f)
		{
			UIRectStyle box;
			box.Color = glm::vec4(0.0f, 0.0f, 0.0f, accessibility.SubtitleBackground);
			box.CornerRadius = size * 0.3f;
			renderer.SubmitUIRect(origin + glm::vec2(left - padding, -padding), origin + glm::vec2(right + padding, layout->Size.y + padding), box);
		}
		SubmitRichTextUI(renderer, text, origin, text.Color, 0, nullptr);
	}

}
