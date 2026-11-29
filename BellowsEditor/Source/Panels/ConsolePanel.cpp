#include "ConsolePanel.h"

#include "EditorLayer.h"
#include "EditorTheme.h"
#include "EditorUI.h"
#include "IconsLucide.h"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <sstream>

namespace Bellows {

	void ConsolePanel::PullMessages()
	{
		for (LogMessage& message : Log::GetMessagesSince(m_LastSequence))
		{
			m_LastSequence = message.Sequence;
			AddEntry({ message.Level, message.Source, std::move(message.Text), false });
			m_ScrollToBottom = m_AutoScroll;
		}
		if (m_Entries.size() > c_MaxEntries)
			m_Entries.erase(m_Entries.begin(), m_Entries.begin() + static_cast<std::ptrdiff_t>(m_Entries.size() - c_MaxEntries));
	}

	void ConsolePanel::AddEntry(Entry entry)
	{
		entry.ID = ++m_NextEntryID;
		m_Entries.push_back(std::move(entry));
	}

	void ConsolePanel::CopyLines(const std::vector<uint64_t>& ids) const
	{
		std::vector<ConsoleCopyLine> lines;
		lines.reserve(ids.size());
		// Both lists are in the order the lines arrived.
		auto entry = m_Entries.begin();
		for (uint64_t id : ids)
		{
			entry = std::find_if(entry, m_Entries.end(), [id](const Entry& e) { return e.ID == id; });
			if (entry == m_Entries.end())
				break;
			lines.push_back({ entry->Text, entry->IsCommand });
		}
		if (!lines.empty())
			ImGui::SetClipboardText(FormatConsoleCopy(lines).c_str());
	}

	void ConsolePanel::Submit()
	{
		if (m_Input.empty())
			return;
		const std::string source = m_Input;
		m_Input.clear();
		if (m_History.empty() || m_History.back() != source)
			m_History.push_back(source);
		m_HistoryIndex = -1;

		PullMessages();
		AddEntry({ LogLevel::Info, LogSource::Client, source, true });

		// Runs between frames so the code may call bellows.editor.run_frames().
		m_Editor.RunAtFrameBoundary([this, source]
		{
			std::string output;
			const bool success = m_Editor.ExecutePython(source, output);
			PullMessages();	// Messages logged by the code come before its result
			// A traceback is one error however many lines it has: only its first line is counted.
			std::istringstream stream(output);
			std::string line;
			bool first = true;
			while (std::getline(stream, line))
			{
				AddEntry({ success ? LogLevel::Info : LogLevel::Error, LogSource::Client, line, false, !first });
				first = false;
			}
			m_ScrollToBottom = true;
		});
	}

	int ConsolePanel::OnInputCallback(ImGuiInputTextCallbackData* data)
	{
		if (data->EventFlag != ImGuiInputTextFlags_CallbackHistory || m_History.empty())
			return 0;

		const int previous = m_HistoryIndex;
		if (data->EventKey == ImGuiKey_UpArrow)
			m_HistoryIndex = m_HistoryIndex < 0 ? static_cast<int>(m_History.size()) - 1 : std::max(0, m_HistoryIndex - 1);
		else if (data->EventKey == ImGuiKey_DownArrow && m_HistoryIndex >= 0)
			m_HistoryIndex = m_HistoryIndex + 1 >= static_cast<int>(m_History.size()) ? -1 : m_HistoryIndex + 1;

		if (previous != m_HistoryIndex)
		{
			data->DeleteChars(0, data->BufTextLen);
			if (m_HistoryIndex >= 0)
				data->InsertChars(0, m_History[static_cast<size_t>(m_HistoryIndex)].c_str());
		}
		return 0;
	}

	void ConsolePanel::DrawMessages()
	{
		const float scale = Theme::GetScale();
		const float inputHeight = ImGui::GetFrameHeightWithSpacing() + 4.0f * scale;
		ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::ToVec4(Theme::Background));
		ImGui::BeginChild("##Messages", ImVec2(0.0f, -inputHeight), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
		ImGui::PopStyleColor();
		ImGui::PushFont(Theme::GetFonts().Mono, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 2.0f * scale));

		std::vector<const Entry*> visible;
		std::vector<uint64_t> shown;
		visible.reserve(m_Entries.size());
		shown.reserve(m_Entries.size());
		for (const Entry& entry : m_Entries)
		{
			bool show = m_ShowInfo || entry.IsCommand;
			if (entry.Level >= LogLevel::Error)
				show = m_ShowErrors;
			else if (entry.Level == LogLevel::Warn)
				show = m_ShowWarnings;
			if (!show)
				continue;
			if (!m_Filter.empty() && entry.Text.find(m_Filter) == std::string::npos)
				continue;
			visible.push_back(&entry);
			shown.push_back(entry.ID);
		}

		const ImGuiIO& io = ImGui::GetIO();
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
			m_Dragging = false;
		// Rows are one line high, so the row under the mouse is found by its height, even when the
		// mouse is past the list while a drag scrolls it.
		const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
		const float listTop = ImGui::GetCursorScreenPos().y;
		const float rowWidth = std::max(ImGui::GetContentRegionAvail().x, ImGui::GetContentRegionAvail().x + ImGui::GetScrollMaxX());
		bool copySelection = false;
		uint64_t menuLine = 0;

		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(visible.size()), rowHeight);
		while (clipper.Step())
		{
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++)
			{
				const Entry& entry = *visible[static_cast<size_t>(i)];
				ImU32 color = Theme::Text;
				const char* icon = "  ";
				if (entry.IsCommand) { color = Theme::NeutralBright; icon = ICON_CHEVRON_RIGHT; }
				else if (entry.Level >= LogLevel::Error) { color = Theme::Error; icon = ICON_CIRCLE_X; }
				else if (entry.Level == LogLevel::Warn) { color = Theme::Warning; icon = ICON_TRIANGLE_ALERT; }
				else if (entry.Level == LogLevel::Trace) color = Theme::TextDisabled;
				else if (entry.Source == LogSource::Core) color = Theme::TextMuted;

				ImGui::PushID(i);
				// The whole row is the line's selectable area; its icon and text are drawn over it.
				const ImVec2 rowStart = ImGui::GetCursorPos();
				const bool selected = m_Selection.IsSelected(entry.ID);
				ImGui::Selectable("##row", selected, ImGuiSelectableFlags_AllowOverlap, ImVec2(rowWidth, ImGui::GetTextLineHeight()));
				if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
				{
					m_Selection.Click(entry.ID, io.KeyCtrl, io.KeyShift, shown);
					m_Dragging = true;
				}
				// Right-clicking a line that isn't selected selects it, so the menu's Copy copies what it shows.
				if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !selected)
					m_Selection.Click(entry.ID, false, false, shown);
				if (ImGui::BeginPopupContextItem("##line"))
				{
					menuLine = entry.ID;
					if (ImGui::MenuItem(ICON_COPY "  Copy", "Ctrl+C"))
						copySelection = true;
					if (ImGui::MenuItem(ICON_COPY "  Copy All"))
						CopyLines(shown);
					if (ImGui::MenuItem(ICON_SQUARE_CHECK "  Select All", "Ctrl+A"))
						m_Selection.SelectAll(shown);
					ImGui::EndPopup();
				}
				ImGui::SetCursorPos(rowStart);
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(color));
				ImGui::TextUnformatted(icon);
				ImGui::SameLine();
				ImGui::TextUnformatted(entry.Text.c_str());
				ImGui::PopStyleColor();
				ImGui::PopID();
			}
		}

		// Dragging selects through the row under the mouse, and scrolls when the mouse is past the list.
		if (m_Dragging && !shown.empty() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f))
		{
			const float mouseY = io.MousePos.y;
			const int row = std::clamp(static_cast<int>(std::floor((mouseY - listTop) / rowHeight)), 0, static_cast<int>(shown.size()) - 1);
			m_Selection.DragTo(shown[static_cast<size_t>(row)], shown);
			const ImVec2 windowMin = ImGui::GetWindowPos();
			const float windowBottom = windowMin.y + ImGui::GetWindowHeight();
			if (mouseY < windowMin.y)
				ImGui::SetScrollY(ImGui::GetScrollY() - rowHeight);
			else if (mouseY > windowBottom)
				ImGui::SetScrollY(ImGui::GetScrollY() + rowHeight);
		}

		// Keys while the Console has the keyboard and no text box does: copy, select all, deselect. The
		// whole panel counts, as Escape moves ImGui's keyboard focus from the list up to the panel.
		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !io.WantTextInput)
		{
			if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false))
				copySelection = true;
			if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false))
				m_Selection.SelectAll(shown);
			if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
				m_Selection.Clear();
		}
		if (copySelection)
		{
			std::vector<uint64_t> selected = m_Selection.GetSelectedShown(shown);
			if (selected.empty() && menuLine != 0)
				selected = { menuLine };
			CopyLines(selected);
		}

		ImGui::PopStyleVar();
		ImGui::PopFont();
		// New lines scroll to the bottom, but not under a drag that's selecting lines.
		if (m_ScrollToBottom && !m_Dragging)
		{
			ImGui::SetScrollHereY(1.0f);
			m_ScrollToBottom = false;
		}
		ImGui::EndChild();
	}

	void ConsolePanel::OnImGuiRender(bool* open)
	{
		PullMessages();

		if (!UI::BeginPanel("Console", open))
		{
			ImGui::End();
			return;
		}
		const float scale = Theme::GetScale();

		uint32_t warnings = 0, errors = 0;
		for (const Entry& entry : m_Entries)
		{
			warnings += entry.Level == LogLevel::Warn;
			errors += entry.Level >= LogLevel::Error && !entry.Continues;
		}

		// Toolbar
		if (UI::IconButton(ICON_TRASH_2, "Clear"))
		{
			m_Entries.clear();
			m_Selection.Clear();
		}
		ImGui::SameLine();
		auto toggle = [](const char* label, bool& value, ImU32 color)
		{
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(value ? color : Theme::TextDisabled));
			ImGui::PushStyleColor(ImGuiCol_Button, Theme::ToVec4(value ? Theme::Field : IM_COL32(0, 0, 0, 0)));
			if (ImGui::Button(label))
				value = !value;
			ImGui::PopStyleColor(2);
		};
		toggle(ICON_INFO " Info", m_ShowInfo, Theme::TextMuted);
		ImGui::SameLine();
		const std::string warningLabel = fmt::format(ICON_TRIANGLE_ALERT " {}", warnings);
		toggle(warningLabel.c_str(), m_ShowWarnings, Theme::Warning);
		ImGui::SameLine();
		const std::string errorLabel = fmt::format(ICON_CIRCLE_X " {}", errors);
		toggle(errorLabel.c_str(), m_ShowErrors, Theme::Error);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(std::max(120.0f * scale, ImGui::GetContentRegionAvail().x - 110.0f * scale));
		ImGui::InputTextWithHint("##filter", ICON_SEARCH "  Filter messages", &m_Filter);
		ImGui::SameLine();
		ImGui::Checkbox("Auto-scroll", &m_AutoScroll);

		DrawMessages();

		// Python prompt
		ImGui::PushFont(Theme::GetFonts().Mono, 0.0f);
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::NeutralBright));
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(">>>");
		ImGui::PopStyleColor();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (m_FocusInput)
		{
			ImGui::SetKeyboardFocusHere();
			m_FocusInput = false;
		}
		const ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory;
		if (ImGui::InputTextWithHint("##python", "Python, e.g.  bellows.find_entity(\"Player\").transform.position", &m_Input, flags,
			[](ImGuiInputTextCallbackData* data) { return static_cast<ConsolePanel*>(data->UserData)->OnInputCallback(data); }, this))
		{
			Submit();
			m_FocusInput = true;
		}
		ImGui::PopFont();

		ImGui::End();
	}

}
