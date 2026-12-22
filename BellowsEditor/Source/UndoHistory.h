#pragma once

#include "Bellows/Core/UUID.h"
#include "TerrainSculpting.h"
#include "VoxelSculpting.h"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace Bellows {

	// Snapshot-based undo: each entry is the complete scene document before a change, plus the selection.
	// Scenes are small JSON documents, which makes this simple and always correct (no per-command inverse logic).
	class UndoHistory
	{
	public:
		struct Snapshot
		{
			std::string SceneJson;
			std::vector<UUID> Selection;
			std::string Description;
			// Terrains keep their ground in .bterrain files, not the scene document: a sculpting step keeps
			// the patches of ground it changed, as they were in this state.
			std::vector<TerrainSculpting::TerrainPatch> Terrain;
			// Prefab files a step wrote (Apply to Prefab), each as its text was in this state.
			std::vector<std::pair<std::string, std::string>> PrefabFiles;
			// Voxel terrain files a step changed (Generate), each as its .bvoxel bytes were in this state.
			std::vector<std::pair<std::string, std::vector<uint8_t>>> VoxelFiles;
			// Chunks of voxel terrain files a voxel tool's stroke changed, as they were in this state.
			std::vector<VoxelSculpting::VoxelPatch> VoxelPatches;
		};

		explicit UndoHistory(size_t capacity = 128)
			: m_Capacity(capacity) {}

		// Records the state *before* a change.
		void Push(Snapshot snapshot);
		// Swaps 'current' with the most recent undo/redo state. Returns false when there is nothing to do.
		bool Undo(Snapshot& current);
		bool Redo(Snapshot& current);
		void Clear();
		// Changes every stored state, undo and redo alike (renamed assets' paths, say).
		void ForEachSnapshot(const std::function<void(Snapshot&)>& change);

		// The state Undo (or Redo) would go back to, without going; null when there's none.
		const Snapshot* PeekUndo() const { return m_Undo.empty() ? nullptr : &m_Undo.back(); }
		const Snapshot* PeekRedo() const { return m_Redo.empty() ? nullptr : &m_Redo.back(); }
		bool CanUndo() const { return !m_Undo.empty(); }
		bool CanRedo() const { return !m_Redo.empty(); }
		const std::string& GetUndoDescription() const;
		const std::string& GetRedoDescription() const;
		size_t GetUndoCount() const { return m_Undo.size(); }
	private:
		std::vector<Snapshot> m_Undo;
		std::vector<Snapshot> m_Redo;
		size_t m_Capacity;
	};

}
