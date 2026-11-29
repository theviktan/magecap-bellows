#pragma once

#include "ConsoleSelection.h"

#include "Bellows/Core/Log.h"

#include <cstdint>
#include <string>
#include <vector>

struct ImGuiInputTextCallbackData;

namespace Bellows {

	class EditorLayer;

	// Engine and game log with level filters, plus an interactive Python prompt. Lines can be selected
	// (click, Shift+click, Ctrl+click, drag, Ctrl+A) and copied (Ctrl+C or the right-click menu).
	class ConsolePanel
	{
	public:
		explicit ConsolePanel(EditorLayer& editor)
			: m_Editor(editor) {}

		// The panel is drawn as a closable tab; closing it clears *open (View > Panels shows it again).
		void OnImGuiRender(bool* open);
	private:
		void PullMessages();
		void Submit();
		void DrawMessages();
		// Puts the given lines on the clipboard, one per line.
		void CopyLines(const std::vector<uint64_t>& ids) const;
		int OnInputCallback(ImGuiInputTextCallbackData* data);
	private:
		struct Entry
		{
			LogLevel Level = LogLevel::Info;
			LogSource Source = LogSource::Core;
			std::string Text;
			bool IsCommand = false;		// Echo of a Python prompt line
			bool Continues = false;		// A later line of the entry before it (a traceback): not counted again
			uint64_t ID = 0;			// Set by AddEntry: only grows, so a selection outlives filtering
		};
		void AddEntry(Entry entry);

		EditorLayer& m_Editor;
		std::vector<Entry> m_Entries;
		uint64_t m_NextEntryID = 0;
		ConsoleSelection m_Selection;
		bool m_Dragging = false;			// The left button went down on a line and is still down
		uint64_t m_LastSequence = 0;
		std::string m_Filter;
		std::string m_Input;
		std::vector<std::string> m_History;
		int m_HistoryIndex = -1;
		bool m_ShowInfo = true;
		bool m_ShowWarnings = true;
		bool m_ShowErrors = true;
		bool m_AutoScroll = true;
		bool m_ScrollToBottom = false;
		bool m_FocusInput = false;

		static constexpr size_t c_MaxEntries = 5000;
	};

}
