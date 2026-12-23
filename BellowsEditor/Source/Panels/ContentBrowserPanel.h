#pragma once

#include "AssetThumbnails.h"

#include <imgui.h>

#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Bellows {

	class EditorLayer;

	// Browses the project's asset folder: navigation, drag-and-drop into the scene, asset creation and import.
	class ContentBrowserPanel
	{
	public:
		explicit ContentBrowserPanel(EditorLayer& editor)
			: m_Editor(editor) {}

		// The panel is drawn as a closable tab; closing it clears *open (View > Panels shows it again).
		void OnImGuiRender(bool* open);

		void SetCurrentDirectory(const std::filesystem::path& directory);
		const std::filesystem::path& GetCurrentDirectory() const { return m_CurrentDirectory; }

		// Copies external files into the current folder.
		void ImportFiles(const std::vector<std::filesystem::path>& paths);

		// Asset path of the selected item, or empty.
		const std::string& GetSelectedAsset() const { return m_SelectedAsset; }
		void SelectAsset(const std::string& assetPath) { m_SelectedAsset = assetPath; }
	private:
		struct Item
		{
			std::filesystem::path Path;
			std::string Name;
			std::string AssetPath;
			bool IsDirectory = false;
		};

		void Refresh();
		void DrawBreadcrumbs();
		void DrawItem(const Item& item, float size);
		void DrawCreateMenu();
		// A tileset of 'texturePath' (or none), named after 'stem' in the current folder, selected so the
		// Inspector shows it.
		void CreateTileSet(const std::string& texturePath, const std::string& stem);
		// Sprite frames with one clip, named 'stem', of every cell of the image (its frames guessed from its shape).
		void CreateSpriteFrames(const std::string& texturePath, const std::string& stem);
		// False (and nothing drawn) when the set has no frame to show.
		bool DrawSpriteFramesThumbnail(const std::string& assetPath, ImVec2 tileMin, ImVec2 tileMax, bool playing);
		void DrawDialogs();
		void OpenItem(const Item& item);
		void DrawFolderNode(const std::filesystem::path& folder, const std::string& label);
		const std::vector<std::filesystem::path>& GetSubfolders(const std::filesystem::path& folder);
		void MoveAsset(const std::string& assetPath, const std::filesystem::path& folder);
		std::filesystem::path MakeUniquePath(const std::string& stem, const std::string& extension) const;
	private:
		EditorLayer& m_Editor;
		std::filesystem::path m_CurrentDirectory;
		std::vector<Item> m_Items;
		double m_LastRefreshTime = -1.0;
		std::string m_Filter;
		std::string m_SelectedAsset;
		float m_ThumbnailSize = 84.0f;
		std::unordered_set<std::string> m_FailedThumbnails;	// Not retried until the folder is rescanned
		AssetThumbnails m_Previews;							// Models' and materials' rendered previews
		std::unordered_map<std::string, std::vector<std::filesystem::path>> m_Subfolders;	// Folder tree cache, cleared on rescan
		bool m_RevealCurrentFolder = true;

		std::filesystem::path m_RenamePath;
		std::string m_RenameBuffer;
		std::string m_RenameError;		// Why renaming to m_RenameFailedName failed, shown while that name is typed
		std::string m_RenameFailedName;
		bool m_OpenRename = false;
		std::filesystem::path m_DeletePath;
		bool m_OpenDelete = false;
		// What names the asset being deleted or looked up: data files, and scripts that mention it.
		std::vector<std::string> m_Users;
		std::vector<std::string> m_ScriptMentions;
		std::string m_UsesPath;			// The asset Find Uses shows
		bool m_OpenUses = false;
	};

}
