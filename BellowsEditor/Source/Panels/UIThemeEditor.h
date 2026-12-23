#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Core/UUID.h"
#include "Bellows/UI/UITheme.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace Bellows {

	class Scene;
	class SceneRenderer;

	// The Inspector's editor for a UI theme (.btheme): its colors, text styles, every widget's look in
	// each state, its style classes and sounds, under a preview the engine draws of every widget in
	// every state. Changes are written to the file as they're made (a few times a second while a value
	// is dragged), so canvases using the theme, in the scene and a running game, follow along.
	class UIThemeEditor
	{
	public:
		UIThemeEditor();
		~UIThemeEditor();

		void Draw(const std::string& assetPath);
		// Writes a pending change once no widget is held; call every frame.
		void SaveWhenIdle();
		void Save();
	private:
		bool Load(const std::string& assetPath);
		void DrawPreview();
		void DrawPreviewImage();
		bool DrawGeneral();
		bool DrawTextStyles();
		bool DrawWidgets();
		bool DrawClasses();
		bool DrawSounds();
		void Changed();
		void BuildPreviewScene();
		void UpdatePreviewScene();
	private:
		std::string m_Requested;			// The theme last asked for
		std::string m_Path;					// The theme shown; empty when it couldn't be read
		std::string m_LoadError;
		UITheme m_Theme;
		bool m_Dirty = false;
		std::filesystem::file_time_type m_FileTime;	// The file's time when it was read or last written here
		bool m_Conflict = false;			// The file changed elsewhere while changes here waited
		std::chrono::steady_clock::time_point m_LastWrite;

		int m_Widget = static_cast<int>(UIThemeWidget::Button);
		std::string m_Class;				// The style class being edited; empty for the plain styles
		std::string m_NewClass;
		std::string m_ClassProblem;
		std::string m_RenameFrom;			// The class whose name is being changed
		std::string m_RenameTo;

		// The preview: a scene of its own, drawn into its own image when the theme or the room changes.
		Scope<Scene> m_PreviewScene;
		Scope<SceneRenderer> m_PreviewRenderer;
		std::vector<UUID> m_PreviewRows;	// One widget per state for each row, row by row
		UUID m_PreviewTooltip = 0;
		UUID m_PreviewDropdown = 0;
		UUID m_PreviewScrollHover = 0;
		uint32_t m_PreviewWidth = 0, m_PreviewHeight = 0;
		bool m_PreviewStale = true;
		bool m_PreviewWindow = false;		// Shown in a window of its own
		int m_PreviewFrames = 0;			// Frames left to draw (fonts load on the first)
	};

}
