#include "EditorScriptAPI.h"

#include "AssetFiles.h"
#include "EditorLayer.h"
#include "EffectLayers.h"
#include "HierarchyLogic.h"
#include "Panels/SceneHierarchyPanel.h"
#include "UITemplates.h"
#include "UIThemeEditing.h"
#include "View2D.h"

#include "Bellows/Asset/AssetDatabase.h"
#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Core/Platform.h"
#include "Bellows/Core/Profiler.h"
#include "Bellows/Renderer/GpuTimer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/PrefabInstances.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptEngine.h"
#include "Bellows/Scripting/ScriptGlue.h"

#include <pybind11/stl.h>

#include <algorithm>
#include <cmath>

namespace py = pybind11;

namespace Bellows {

	namespace {

		// Commands that write a file into the project take paths inside its assets, as scripts' saves do
		// (audit 51): an absolute path or a ".." part would put it anywhere on the computer. An absolute path
		// inside the assets is taken as its asset path, and a folder may be '' for the top of the assets.
		// Returns the asset path to use.
		std::string AssetPathFor(const std::string& path, const char* what, bool folder = false)
		{
			if (folder && path.empty())
				return path;
			std::string assetPath = path;
			const std::filesystem::path candidate(reinterpret_cast<const char8_t*>(path.c_str()));
			if (candidate.is_absolute())
				assetPath = AssetManager::GetAssetPath(candidate);
			// The Assets folder itself is the top folder, and no file.
			if (assetPath == ".")
				assetPath.clear();
			if (folder && assetPath.empty())
				return assetPath;
			if (assetPath.empty() || !AssetManager::IsInsideAssets(assetPath))
				throw py::value_error(std::string(what) + " must be inside the project's assets, at a path from the Assets folder, not '" + path + "'");
			return assetPath;
		}

		using Scripting::ScriptEntity;

		EditorLayer& Editor()
		{
			if (!EditorLayer::HasInstance())
				throw std::runtime_error("The editor is not running");
			return EditorLayer::Get();
		}

		const char* StateName(SceneState state)
		{
			switch (state)
			{
				case SceneState::Edit: return "edit";
				case SceneState::Play: return "play";
				case SceneState::Pause: return "pause";
			}
			return "edit";
		}

		glm::vec3 ToVec3(const py::handle& value)
		{
			if (py::isinstance<glm::vec3>(value))
				return value.cast<glm::vec3>();
			const auto sequence = value.cast<std::vector<float>>();
			if (sequence.size() != 3)
				throw py::value_error("expected a Vec3 or a sequence of three numbers");
			return { sequence[0], sequence[1], sequence[2] };
		}

		Entity ResolveInActiveScene(const ScriptEntity& handle)
		{
			Entity entity = handle.Resolve();
			if (entity.GetScene() != Editor().GetActiveScene().get())
				throw std::runtime_error("The entity belongs to a scene the editor is not showing");
			return entity;
		}

		// Prefab commands make copies again, and updating copies loads the edited scene again: an entity is
		// found by its ID there, so a handle from before such a command still works.
		Entity ResolveInEditedScene(const ScriptEntity& handle)
		{
			const Ref<Scene>& scene = Editor().GetEditorScene();
			Entity entity = scene ? scene->TryGetEntityByUUID(handle.ID) : Entity();
			if (!entity)
				throw std::runtime_error("The entity isn't in the scene the editor is editing");
			return entity;
		}

		// The copy's root, found again after a command made it again.
		std::optional<ScriptEntity> CopyAfter(UUID copy)
		{
			const Ref<Scene>& scene = Editor().GetEditorScene();
			Entity entity = scene ? scene->TryGetEntityByUUID(copy) : Entity();
			return entity ? std::optional<ScriptEntity>(ScriptEntity(entity)) : std::nullopt;
		}

		void Define(py::module_& m)
		{
			m.doc() = "Editor automation API (only available inside MageCap Bellows Editor)";

			// Project ---------------------------------------------------------------------------
			m.def("project_name", [] { return Editor().GetProject() ? Editor().GetProject()->GetConfig().Name : std::string(); },
				"Name of the open project ('' when none)");
			m.def("project_directory", [] { return Editor().GetProject() ? Editor().GetProject()->GetProjectDirectory().string() : std::string(); },
				"Absolute path of the open project's folder");
			m.def("asset_directory", [] { return AssetManager::GetAssetDirectory().string(); },
				"Absolute path of the open project's asset folder");
			m.def("new_project", [](const std::string& directory, const std::string& name, const std::string& dimension, bool empty,
				const std::string& templateName)
			{
				const std::optional<ProjectDimension> kind = ProjectDimensionFromString(dimension);
				if (!kind)
					throw py::value_error("dimension must be \"3D\" or \"2D\", not '" + dimension + "'");
				const std::optional<ProjectTemplate> chosen = ProjectTemplateFromString(templateName);
				if (!chosen)
					throw py::value_error("template must be \"Starter\", \"Empty\", \"Platformer\", \"TopDown\" or \"Puzzle\", not '" + templateName + "'");
				if (empty && *chosen != ProjectTemplate::Starter && *chosen != ProjectTemplate::Empty)
					throw py::value_error("empty=True starts with an empty scene, so it can't go with the " + std::string(ProjectTemplateToString(*chosen)) + " template");
				if (!ProjectTemplateFits(*chosen, *kind))
					throw py::value_error("the " + std::string(ProjectTemplateToString(*chosen)) + " template makes a 2D game, not a " + dimension + " one");
				return Editor().NewProject(directory, name, empty ? ProjectTemplate::Empty : *chosen, *kind);
			}, py::arg("directory"), py::arg("name"), py::arg("dimension") = "3D", py::arg("empty") = false, py::arg("template") = "Starter",
				"Creates a project in 'directory' from a template and opens it: \"Starter\" (a 3D or 2D starter scene), \"Empty\", or the 2D games \"Platformer\", \"TopDown\" and \"Puzzle\"");
			m.def("project_dimension", [] { return Editor().GetProject() ? std::string(ProjectDimensionToString(Editor().GetProject()->GetConfig().Dimension)) : std::string(); },
				"\"3D\" or \"2D\": the kind of game the open project makes ('' when none)");
			m.def("open_project", [](const std::string& path) { return Editor().OpenProject(path); },
				py::arg("path"), "Opens a .bproject file (or a folder containing one)");

			// Scenes ----------------------------------------------------------------------------
			m.def("new_scene", [](const std::string& name) { Editor().NewScene(name); },
				py::arg("name") = "Untitled", "Replaces the open scene with a new one (camera, sun and sky)");
			m.def("open_scene", [](const std::string& path) { return Editor().OpenScene(AssetPathFor(path, "A scene")); },
				py::arg("path"), "Opens a scene by asset path, e.g. 'Scenes/Main.bscene'");
			m.def("bake_gi", []()
			{
				EditorLayer& editor = Editor();
				std::string error;
				if (!editor.BakeGI(error))
					throw std::runtime_error(error);
				const Ref<LightProbeData>& probes = editor.GetEditorScene()->GetLightProbes();
				size_t total = 0, valid = 0;
				for (const LightProbeGrid& grid : probes->Grids)
				{
					total += grid.GetProbeCount();
					valid += static_cast<size_t>(std::count(grid.Valid.begin(), grid.Valid.end(), uint8_t(1)));
				}
				py::dict result;
				result["volumes"] = probes->Grids.size();
				result["probes"] = total;
				result["valid_probes"] = valid;
				result["reflection_probes"] = probes->ReflectionProbes.size();
				return result;
			}, "Bakes the open scene's GI Volumes and Reflection Probes now and saves them beside the scene (save it first). "
				"Returns {'volumes', 'probes', 'valid_probes', 'reflection_probes'}; raises RuntimeError when it can't bake");
			m.def("bake_navigation", []()
			{
				EditorLayer& editor = Editor();
				std::string error;
				if (!editor.BakeNavigation(error))
					throw std::runtime_error(error);
				const NavMesh& navMesh = *editor.GetEditorScene()->GetNavMesh();
				py::dict result;
				result["tiles"] = navMesh.GetTileCount();
				result["polygons"] = navMesh.GetPolygonCount();
				result["links"] = navMesh.GetLinkCount();
				return result;
			}, "Bakes the edited scene's navmesh from its static colliders, terrains and Nav Links and saves it beside the scene; returns "
				"{'tiles': n, 'polygons': n, 'links': n}. Raises RuntimeError with the reason when nothing can be baked or the scene isn't saved");
			m.def("save_scene", [](const std::optional<std::string>& path)
			{
				EditorLayer& editor = Editor();
				if (path)
					return editor.SaveSceneAs(AssetPathFor(*path, "A scene"));
				if (editor.GetScenePath().empty())
					return editor.SaveSceneAs("Scenes/" + editor.GetEditorScene()->GetName() + ".bscene");
				return editor.SaveScene();
			}, py::arg("path") = py::none(), "Saves the edited scene (to 'path' when given); returns success");
			m.def("scene_path", [] { return Editor().GetScenePath(); }, "Asset path of the open scene ('' if never saved)");
			m.def("is_dirty", [] { return Editor().IsSceneDirty(); }, "True when the scene has unsaved changes");

			// Play mode -------------------------------------------------------------------------
			m.def("play", [] { Editor().Play(); }, "Enters play mode with a copy of the edited scene");
			m.def("stop", [] { Editor().Stop(); }, "Leaves play mode; the edited scene is unchanged");
			m.def("pause", [](bool paused) { Editor().SetPaused(paused); }, py::arg("paused") = true);
			m.def("step", [](uint32_t frames) { Editor().Step(frames); }, py::arg("frames") = 1, "Advances a paused game");
			m.def("state", [] { return std::string(StateName(Editor().GetSceneState())); }, "'edit', 'play' or 'pause'");
			m.def("play_in_window", [](const std::string& scene, bool headless, uint64_t frames)
			{
				if (scene != "open" && scene != "project")
					throw py::value_error("scene must be 'open' (the open scene) or 'project' (the project's start scene)");
				return Editor().PlayInGameWindow(scene == "project", headless, frames);
			}, py::arg("scene") = "open", py::arg("headless") = false, py::arg("frames") = 0,
				"Runs the game in its own window and process (Play in a game window); returns whether it started");
			m.def("is_game_running", [] { return Editor().IsGameWindowRunning(); }, "True while a game window started by the editor runs");
			m.def("stop_game", [] { Editor().StopGameWindow(); }, "Ends the game window");
			m.def("game_exit_code", []() -> py::object
			{
				const std::optional<int> code = Editor().GetGameWindowExitCode();
				return code ? py::object(py::int_(*code)) : py::object(py::none());
			}, "The last game window's exit code once it has ended, else None");
			m.def("run_frames", [](uint32_t frames)
			{
				Editor().RunFrames(frames);
			}, py::arg("frames") = 1,
				"Runs the editor for whole frames (rendering, play-mode updates, UI). Use it to let time pass in automation.");

			// ForgeScript debugger --------------------------------------------------------------
			m.def("set_breakpoints", [](const std::string& script, const std::vector<int>& lines)
			{
				Editor().GetScriptDebugger().SetBreakpoints(script, lines);
			}, py::arg("script"), py::arg("lines"),
				"Sets the breakpoint lines (1-based) of a ForgeScript asset, e.g. 'Scripts/Player.forge'; [] removes them");
			m.def("breakpoints", [](const std::string& script) { return Editor().GetScriptDebugger().GetBreakpoints(script); },
				py::arg("script"), "The breakpoint lines of a ForgeScript asset, sorted");
			m.def("set_breakpoint", [](const std::string& script, int line, const std::string& condition, const std::string& logMessage)
			{
				if (!Editor().GetScriptDebugger().SetBreakpoint(script, line, condition, logMessage))
					throw py::value_error("A breakpoint needs a ForgeScript asset path and a line of 1 or more");
			}, py::arg("script"), py::arg("line"), py::arg("condition") = "", py::arg("log_message") = "",
				"Adds a breakpoint at a line (1-based), or changes the one there. With a condition it stops only when that is "
				"true ('hp < 10'); with a log message it prints that instead of stopping ('hp is {hp}'); with both it prints when the condition is true");
			m.def("breakpoint_details", [](const std::string& script)
			{
				py::list result;
				for (const ForgeScript::Breakpoint& breakpoint : Editor().GetScriptDebugger().GetDetailedBreakpoints(script))
				{
					py::dict entry;
					entry["line"] = breakpoint.Line;
					entry["condition"] = breakpoint.Condition;
					entry["log_message"] = breakpoint.LogMessage;
					result.append(entry);
				}
				return result;
			}, py::arg("script"), "A ForgeScript asset's breakpoints, sorted by line: [{'line', 'condition', 'log_message'}] ('' when not set)");
			m.def("clear_breakpoints", [] { Editor().GetScriptDebugger().ClearBreakpoints(); }, "Removes every breakpoint");
			m.def("debug_state", []
			{
				const ScriptDebugger& debugger = Editor().GetScriptDebugger();
				const auto describe = [](const std::vector<ForgeScript::DebugVariable>& variables)
				{
					py::list result;
					for (const ForgeScript::DebugVariable& variable : variables)
					{
						py::dict entry;
						entry["name"] = variable.Name;
						entry["type"] = variable.Type;
						entry["value"] = variable.Text;
						result.append(entry);
					}
					return result;
				};
				py::dict state;
				const bool stopped = debugger.IsStopped();
				state["stopped"] = stopped;
				py::list stack;
				if (stopped)
				{
					const ForgeScript::DebugStop& stop = debugger.GetStop();
					state["file"] = stop.File;
					state["line"] = stop.Line;
					state["reason"] = stop.Reason == ForgeScript::DebugStopReason::Breakpoint ? "breakpoint"
						: (stop.Reason == ForgeScript::DebugStopReason::Step ? "step" : "pause");
					state["message"] = stop.Message;
					for (const ForgeScript::DebugFrame& frame : debugger.GetCallStack())
					{
						py::dict entry;
						entry["function"] = frame.Function;
						entry["file"] = frame.File;
						entry["line"] = frame.Line;
						stack.append(entry);
					}
				}
				state["stack"] = stack;
				state["variables"] = describe(debugger.GetVariables(0));
				state["script_variables"] = describe(debugger.GetScriptVariables(0));
				return state;
			}, "Where a stopped ForgeScript is: {'stopped', 'file', 'line', 'reason', 'message', 'stack', 'variables', 'script_variables'}. "
				"'message' says why a breakpoint's condition or log message couldn't be worked out ('' otherwise)");
			m.def("debug_evaluate", [](const std::string& expression, size_t frame)
			{
				ForgeScript::DebugVariable value;
				std::string error;
				if (!Editor().GetScriptDebugger().Evaluate(frame, expression, value, error))
					throw py::value_error(error);
				py::dict result;
				result["type"] = value.Type;
				result["value"] = value.Text;
				return result;
			}, py::arg("expression"), py::arg("frame") = 0,
				"Works out one line of ForgeScript in a call of the stopped script (0 = innermost): {'type', 'value'}. It reads variables and "
				"engine values but never calls a function, so it can't change the game. ValueError when nothing is stopped or it can't be worked out");
			m.def("debug_continue", [] { return Editor().ResumeScripts(EditorLayer::DebugAction::Continue); },
				"Lets the stopped script go on (the game runs again); False when nothing is stopped");
			m.def("debug_step_over", [] { return Editor().ResumeScripts(EditorLayer::DebugAction::StepOver); },
				"Runs the stopped script's line, including the functions it calls");
			m.def("debug_step_in", [] { return Editor().ResumeScripts(EditorLayer::DebugAction::StepIn); },
				"Runs the stopped script to its next line, inside a function the line calls");
			m.def("debug_step_out", [] { return Editor().ResumeScripts(EditorLayer::DebugAction::StepOut); },
				"Runs the stopped script to the end of its current function");
			m.def("debug_pause", [] { return Editor().PauseScripts(); }, "Stops at the next ForgeScript line that runs (play mode)");

			// Selection -------------------------------------------------------------------------
			m.def("select", [](const std::optional<ScriptEntity>& entity, bool additive)
			{
				if (!entity)
					Editor().ClearSelection();
				else
					Editor().Select(ResolveInActiveScene(*entity), additive);
			}, py::arg("entity"), py::arg("additive") = false, "Selects an entity (None clears the selection)");
			m.def("selection", []
			{
				std::vector<ScriptEntity> result;
				for (UUID uuid : Editor().GetSelection())
				{
					if (Entity entity = Editor().GetActiveScene()->TryGetEntityByUUID(uuid))
						result.emplace_back(entity);
				}
				return result;
			}, "Selected entities, most recently selected last");
			m.def("clear_selection", [] { Editor().ClearSelection(); });
			m.def("focus", [](const std::optional<ScriptEntity>& entity)
			{
				if (entity)
					Editor().Select(ResolveInActiveScene(*entity));
				Editor().FocusSelection();
			}, py::arg("entity") = py::none(), "Points the editor camera at an entity (default: the selection)");

			// Undo ------------------------------------------------------------------------------
			m.def("commit", [](const std::string& description) { Editor().CommitChange(description); },
				py::arg("description") = "Script", "Records the current scene as one undo step (done automatically after each command)");
			m.def("undo", [] { Editor().Undo(); });
			m.def("redo", [] { Editor().Redo(); });
			m.def("can_undo", [] { return Editor().GetUndoHistory().CanUndo(); });
			m.def("can_redo", [] { return Editor().GetUndoHistory().CanRedo(); });

			// Terrain tools ---------------------------------------------------------------------
			m.def("create_terrain_file", [](const ScriptEntity& entity, uint32_t resolution)
			{
				Entity resolved = ResolveInActiveScene(entity);
				if (!resolved.HasComponent<TerrainComponent>())
					throw py::value_error("create_terrain_file needs an entity with a Terrain");
				if (resolution < TerrainData::c_MinResolution || resolution > TerrainData::c_MaxResolution)
					throw py::value_error("A terrain's resolution is from 16 to 4096 cells");
				return Editor().CreateTerrainFile(resolved, resolution);
			}, py::arg("entity"), py::arg("resolution") = TerrainData::c_DefaultResolution,
				"Makes a flat .bterrain under Assets/Terrains for a Terrain (as the Inspector's Create Terrain File does); True when made");
			m.def("terrain_stroke", [](const ScriptEntity& entity, const std::string& tool, const py::sequence& points, float radius, float strength, uint32_t layer)
			{
				using TerrainSculpting::TerrainTool;
				std::optional<TerrainTool> chosen;
				for (TerrainTool candidate : { TerrainTool::Raise, TerrainTool::Lower, TerrainTool::Smooth, TerrainTool::Flatten, TerrainTool::Paint,
					TerrainTool::Holes, TerrainTool::FillHoles })
				{
					std::string name = TerrainSculpting::TerrainToolName(candidate);
					std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
					std::replace(name.begin(), name.end(), ' ', '_');
					if (name == tool)
						chosen = candidate;
				}
				if (!chosen)
					throw py::value_error("terrain_stroke's tool is raise, lower, smooth, flatten, paint, holes or fill_holes, not '" + tool + "'");
				if (!std::isfinite(radius) || radius <= 0.0f || !std::isfinite(strength))
					throw py::value_error("terrain_stroke needs a radius above 0 and an ordinary strength");
				TerrainSculpting::BrushSettings brush;
				brush.Radius = radius;
				brush.Strength = std::clamp(strength, 0.0f, 1.0f);
				brush.Layer = layer;
				std::vector<glm::vec3> path;
				for (const py::handle& point : points)
					path.push_back(ToVec3(point));
				return Editor().SculptTerrain(ResolveInActiveScene(entity), *chosen, path, brush);
			}, py::arg("entity"), py::arg("tool"), py::arg("points"), py::arg("radius") = 6.0f, py::arg("strength") = 0.5f, py::arg("layer") = 0,
				"One stroke of a terrain tool through world points (a frame of brushing each), as one undo step; True when it changed the ground");
			m.def("unsaved_terrains", [] { return std::vector<std::string>(Editor().GetUnsavedTerrains().begin(), Editor().GetUnsavedTerrains().end()); },
				"The terrain files changed since they were saved; saving the scene saves them");

			// Voxel terrain tools ---------------------------------------------------------------
			m.def("generate_voxel_terrain", [](const ScriptEntity& entity, int seed, float hillHeight, float bumpiness, float caves, int topDepth, int middleDepth)
			{
				Entity resolved = ResolveInActiveScene(entity);
				if (!resolved.HasComponent<VoxelTerrainComponent>())
					throw py::value_error("generate_voxel_terrain needs an entity with a Voxel Terrain");
				if (seed < 0 || !(hillHeight >= 0.0f && hillHeight <= VoxelGenerateSettings::MaxHillHeight) || !(bumpiness >= 0.0f && bumpiness <= 1.0f)
					|| !(caves >= 0.0f && caves <= 1.0f) || topDepth < 0 || topDepth > VoxelGenerateSettings::MaxLayerDepth || middleDepth < 0
					|| middleDepth > VoxelGenerateSettings::MaxLayerDepth)
					throw py::value_error("generate_voxel_terrain takes a seed of 0 or more, a hill height of 0 to 256, bumpiness and caves of 0 to 1, "
						"and layer depths of 0 to 64");
				VoxelGenerateSettings settings;
				settings.Seed = static_cast<uint32_t>(seed);
				settings.HillHeight = hillHeight;
				settings.Bumpiness = bumpiness;
				settings.Caves = caves;
				settings.TopDepth = topDepth;
				settings.MiddleDepth = middleDepth;
				return Editor().GenerateVoxelTerrain(resolved, settings);
			}, py::arg("entity"), py::arg("seed"), py::arg("hill_height") = 8.0f, py::arg("bumpiness") = 0.5f, py::arg("caves") = 0.3f,
				py::arg("top_depth") = 1, py::arg("middle_depth") = 3,
				"Fills a Voxel Terrain with generated land as one undo step, as the Inspector's Generate button does; True when made");
			m.def("voxel_stroke", [](const ScriptEntity& entity, const std::string& tool, const py::sequence& points, const py::object& direction,
				float radius, float strength, int material, bool fill, int height)
			{
				using VoxelSculpting::VoxelTool;
				std::optional<VoxelTool> chosen;
				for (VoxelTool candidate : { VoxelTool::Place, VoxelTool::Remove, VoxelTool::Add, VoxelTool::Dig, VoxelTool::Paint, VoxelTool::Smooth,
					VoxelTool::Flatten, VoxelTool::Box })
				{
					std::string name = VoxelSculpting::VoxelToolName(candidate);
					std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
					if (name == tool)
						chosen = candidate;
				}
				if (!chosen)
					throw py::value_error("voxel_stroke's tool is place, remove, add, dig, paint, smooth, flatten or box, not '" + tool + "'");
				Entity resolved = ResolveInActiveScene(entity);
				const VoxelTerrainComponent* terrain = resolved.TryGetComponent<VoxelTerrainComponent>();
				if (!terrain)
					throw py::value_error("voxel_stroke needs an entity with a Voxel Terrain");
				if (!std::isfinite(radius) || radius < VoxelSculpting::BrushSettings::MinRadius || radius > VoxelSculpting::BrushSettings::MaxRadius
					|| !std::isfinite(strength) || height < 1 || height > VoxelSculpting::BrushSettings::MaxBoxHeight)
					throw py::value_error("voxel_stroke takes a radius of 0.05 to 64 meters, an ordinary strength and a height of 1 to 64 voxels");
				if (material < 1 || material > static_cast<int>(terrain->Materials.size()))
					throw py::value_error("This Voxel Terrain's materials are numbered 1 to " + std::to_string(terrain->Materials.size()) + ", not "
						+ std::to_string(material));
				const glm::vec3 along = ToVec3(direction);
				if (!(glm::length(along) > 0.0f))
					throw py::value_error("voxel_stroke's direction can't be zero");
				VoxelSculpting::BrushSettings brush;
				brush.Radius = radius;
				brush.Strength = std::clamp(strength, 0.0f, 1.0f);
				brush.Material = static_cast<uint8_t>(material);
				brush.BoxFill = fill;
				brush.BoxHeight = height;
				std::vector<std::pair<glm::vec3, glm::vec3>> rays;
				for (const py::handle& point : points)
					rays.emplace_back(ToVec3(point), along);
				return Editor().SculptVoxels(resolved, *chosen, rays, brush);
			}, py::arg("entity"), py::arg("tool"), py::arg("points"), py::arg("direction") = py::make_tuple(0.0f, -1.0f, 0.0f), py::arg("radius") = 2.0f,
				py::arg("strength") = 0.5f, py::arg("material") = 1, py::arg("fill") = true, py::arg("height") = 1,
				"One stroke of a voxel tool, as one undo step: from each point a ray along 'direction' finds the voxel the mouse would be on, "
				"a frame each; True when it changed voxels");
			m.def("set_voxel_tool", [](const std::string& tool)
			{
				using VoxelSculpting::VoxelTool;
				for (VoxelTool candidate : { VoxelTool::Select, VoxelTool::Place, VoxelTool::Remove, VoxelTool::Add, VoxelTool::Dig, VoxelTool::Paint,
					VoxelTool::Smooth, VoxelTool::Flatten, VoxelTool::Box })
				{
					std::string name = VoxelSculpting::VoxelToolName(candidate);
					std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
					if (name == tool)
					{
						Editor().SetVoxelTool(candidate);
						return;
					}
				}
				throw py::value_error("set_voxel_tool's tool is select, place, remove, add, dig, paint, smooth, flatten or box, not '" + tool + "'");
			}, py::arg("tool"), "Chooses the Voxel Terrain tool the viewport's mouse uses, as the Inspector's tool row does");
			m.def("voxel_tool", []
			{
				std::string name = VoxelSculpting::VoxelToolName(Editor().GetVoxelTool());
				std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				return name;
			}, "The Voxel Terrain tool the viewport's mouse uses");
			m.def("unsaved_voxels", [] { return std::vector<std::string>(Editor().GetUnsavedVoxels().begin(), Editor().GetUnsavedVoxels().end()); },
				"The voxel terrain files the editor changed since they were saved; saving the scene saves them");

			// Prefabs and assets ----------------------------------------------------------------
			m.def("save_prefab", [](const ScriptEntity& entity, std::string path)
			{
				path = AssetPathFor(path, "A prefab");
				return Editor().SavePrefab(entity.Resolve(), path);
			},
				py::arg("entity"), py::arg("path"), "Saves an entity and its children as a .bprefab asset, and links the entity to it");
			m.def("prefab_copy", [](const ScriptEntity& handle) -> std::optional<py::dict>
			{
				Entity entity = ResolveInEditedScene(handle);
				Entity copy = PrefabInstances::FindCopy(entity);
				if (!copy && !entity.HasComponent<PrefabComponent>())
					return std::nullopt;
				const Entity root = copy ? copy : entity;
				const PrefabComponent& prefab = root.GetComponent<PrefabComponent>();
				py::dict result;
				result["prefab"] = prefab.PrefabPath;
				result["linked"] = prefab.Linked;
				result["copy"] = ScriptEntity(root);
				result["readable"] = prefab.Unexpanded.empty();
				return result;
			}, py::arg("entity"),
				"The prefab copy an entity is in: {'prefab': its prefab, 'linked': whether it follows the file, 'copy': its root, "
				"'readable': False when the prefab file can't be read}; None when it's in none");
			m.def("prefab_overrides", [](const ScriptEntity& handle)
			{
				Entity copy = PrefabInstances::FindCopy(ResolveInEditedScene(handle));
				py::list result;
				if (!copy)
					return result;
				const Ref<Scene>& scene = Editor().GetEditorScene();
				for (const PrefabInstances::Override& item : PrefabInstances::ListOverrides(copy))
				{
					static const char* const c_Kinds[] = { "changed", "added", "removed", "kept" };
					py::dict entry;
					entry["kind"] = c_Kinds[static_cast<int>(item.Type)];
					entry["entity"] = item.Entity;
					entry["what"] = item.What;
					Entity target = item.Target != 0 ? scene->TryGetEntityByUUID(item.Target) : Entity();
					entry["target"] = target ? py::cast(ScriptEntity(target)) : py::none();
					result.append(entry);
				}
				return result;
			}, py::arg("entity"),
				"What the prefab copy an entity is in changes from its prefab, as the Inspector lists it: dicts with 'kind' "
				"('changed', 'added', 'removed' or 'kept': a change to something the prefab no longer has), 'entity' (a name), "
				"'what' ('PointLight > Intensity', 'added BoxCollider'...) and 'target' (the entity, when it's in the scene)");
			m.def("revert_prefab_override", [](const ScriptEntity& handle, size_t index)
			{
				Entity copy = PrefabInstances::FindCopy(ResolveInEditedScene(handle));
				if (!copy)
					throw std::runtime_error("The entity isn't in a linked prefab copy");
				const std::vector<PrefabInstances::Override> list = PrefabInstances::ListOverrides(copy);
				if (index >= list.size())
					throw std::invalid_argument("The copy has " + std::to_string(list.size()) + " overrides; there's no number " + std::to_string(index));
				const UUID id = copy.GetUUID();
				std::string error;
				if (!Editor().RevertPrefabOverride(copy, list[index], error))
					throw std::runtime_error(error);
				return CopyAfter(id);
			}, py::arg("entity"), py::arg("index"),
				"Reverts one of prefab_overrides(entity) (by its place in that list), as one undo step; returns the copy's root");
			m.def("apply_prefab", [](const ScriptEntity& handle)
			{
				Entity copy = PrefabInstances::FindCopy(ResolveInEditedScene(handle));
				const UUID id = copy ? copy.GetUUID() : UUID(0);
				std::string error;
				if (!Editor().ApplyPrefab(ResolveInEditedScene(handle), error))
					throw std::runtime_error(error);
				return CopyAfter(id);
			}, py::arg("entity"),
				"Writes the prefab copy an entity is in into its prefab file, as one undo step (undo writes the file back); every "
				"copy of the prefab is updated. Returns the copy's root");
			m.def("revert_prefab", [](const ScriptEntity& handle)
			{
				Entity copy = PrefabInstances::FindCopy(ResolveInEditedScene(handle));
				const UUID id = copy ? copy.GetUUID() : UUID(0);
				std::string error;
				if (!Editor().RevertPrefab(ResolveInEditedScene(handle), error))
					throw std::runtime_error(error);
				return CopyAfter(id);
			}, py::arg("entity"),
				"Makes the prefab copy an entity is in the same as its prefab again (its name, position, rotation and group stay); "
				"returns the copy's root");
			m.def("unlink_prefab", [](const ScriptEntity& handle)
			{
				std::string error;
				if (!Editor().UnlinkPrefab(ResolveInEditedScene(handle), error))
					throw std::runtime_error(error);
			}, py::arg("entity"), "Turns the prefab copy an entity is in into ordinary entities that no longer follow the prefab");
			m.def("link_prefab", [](const ScriptEntity& handle)
			{
				Entity entity = ResolveInEditedScene(handle);
				const UUID id = entity.GetUUID();
				std::string error;
				if (!Editor().LinkPrefab(entity, error))
					throw std::runtime_error(error);
				return CopyAfter(id);
			}, py::arg("entity"),
				"Links a plain prefab copy (from a scene made before 0.10) to its prefab: its entities are matched by name, and "
				"what differs becomes overrides. Returns the copy's root");
			m.def("create_prefab_variant", [](std::string base, std::string path)
			{
				base = AssetPathFor(base, "The base prefab");
				path = AssetPathFor(path, "A prefab variant", true);
				std::string error;
				std::optional<std::string> made = Editor().CreatePrefabVariant(base, path, error);
				if (!made)
					throw std::runtime_error(error);
				return *made;
			}, py::arg("base"), py::arg("path") = "",
				"Makes a variant of a prefab (its base, and no changes yet), by default '<base> Variant.bprefab' beside it; "
				"returns its asset path");
			m.def("refresh_prefab_copies", [] { Editor().RefreshPrefabCopies(); },
				"Makes every linked copy in the edited scene again from its prefab file as it is now (the editor also does this "
				"by itself within a second of a prefab file changing)");
			m.def("open_prefab", [](const std::string& path)
			{
				std::string error;
				if (!Editor().OpenPrefab(AssetPathFor(path, "A prefab"), error))
					throw std::runtime_error(error);
			}, py::arg("path"), "Opens a prefab in prefab mode, in place of the scene (which is kept, with its undo steps)");
			m.def("editing_prefab", []() -> std::optional<std::string>
			{
				if (!Editor().IsInPrefabMode())
					return std::nullopt;
				return Editor().GetPrefabModePath();
			}, "The prefab open in prefab mode, or None");
			m.def("save_open_prefab", []
			{
				std::string error;
				if (!Editor().SavePrefabMode(error))
					throw std::runtime_error(error);
			}, "Saves the prefab open in prefab mode (a variant as a variant)");
			m.def("close_prefab", [](bool save)
			{
				std::string error;
				if (!Editor().ClosePrefabMode(save, error))
					throw std::runtime_error(error);
			}, py::arg("save") = true,
				"Leaves prefab mode, back to the scene as it was, its copies updated; saves the prefab first unless save=False");
			m.def("create_effect", [](std::string path, const std::string& starter)
			{
				path = AssetPathFor(path, "An effect");
				std::string error;
				if (!EffectLayers::CreateEffect(Platform::GetExecutableDirectory() / "Resources" / "Effects", starter, path, error))
					throw std::runtime_error(error);
			}, py::arg("path"), py::arg("starter") = "",
				"Writes a new effect (.beffect) at an asset path: blank, or a copy of a starter effect by name ('Explosion', "
				"'Campfire'...), with the models it uses copied to Effects/Models");
			m.def("create_ui_theme", [](std::string path, const std::string& startFrom)
			{
				path = AssetPathFor(path, "A UI theme");
				std::string error;
				if (!UIThemeEditing::CreateTheme(path, startFrom, error))
					throw std::runtime_error(error);
			}, py::arg("path"), py::arg("start_from") = "MageCap",
				"Writes a new UI theme (.btheme) at an asset path, as the Content panel's + > UI Theme does: a copy of a built-in look, "
				"'MageCap' (the default), 'Light' or 'Dark'");
			m.def("select_asset", [](const std::string& path)
			{
				if (!path.empty() && !AssetManager::Exists(path))
					throw std::invalid_argument("There's no asset '" + path + "'");
				Editor().SelectAsset(path);
			}, py::arg("path"),
				"Selects an asset in the Content panel, as a click does, so the Inspector shows it (a theme's editor, say); clears the entity selection. \"\" selects none");
			m.def("selected_asset", [] { return Editor().GetSelectedAsset(); }, "The asset selected in the Content panel, or \"\"");
			m.def("starter_effects", []
			{
				py::dict groups;
				for (const EffectLayers::StarterGroup& group : EffectLayers::LoadStarters(Platform::GetExecutableDirectory() / "Resources" / "Effects"))
					groups[py::str(group.Name)] = group.Effects;
				return groups;
			}, "The starter effects create_effect can copy, by group: {'Combat': ['Explosion', ...], ...}");
			m.def("effect_length", []() -> std::optional<float>
			{
				if (!Editor().IsInEffectMode())
					return std::nullopt;
				return Editor().GetEffectLength();
			}, "The length in seconds of the effect open in the effect tab (open_prefab on a .beffect), or None");
			m.def("set_effect_length", [](float seconds)
			{
				if (!Editor().IsInEffectMode())
					throw std::runtime_error("No effect is open: open one with open_prefab('Effects/Name.beffect').");
				Editor().SetEffectLength(seconds);
			}, py::arg("seconds"), "Sets the open effect's length (held to 0.05 to 600 seconds), as an undo step");
			m.def("add_effect_layer", [](const std::string& kind, float start)
			{
				if (!Editor().IsInEffectMode())
					throw std::runtime_error("No effect is open: open one with open_prefab('Effects/Name.beffect').");
				const std::optional<EffectLayerKind> layerKind = EffectLayers::FromScriptName(kind);
				if (!layerKind)
				{
					std::string kinds;
					for (int i = 0; i < c_EffectLayerKindCount; i++)
						kinds += std::string(i == 0 ? "" : ", ") + EffectLayers::GetScriptName(static_cast<EffectLayerKind>(i));
					throw py::value_error("Unknown effect layer '" + kind + "'. Layers: " + kinds);
				}
				Entity root = Editor().GetEffectRoot();
				if (!root)
					throw std::runtime_error("The effect needs one entity at the top to put layers under.");
				Entity layer = EffectLayers::Add(*root.GetScene(), root, *layerKind, start);
				Editor().CommitChange("Add effect layer");
				return ScriptEntity(layer);
			}, py::arg("kind"), py::arg("start") = 0.0f,
				"Adds a layer to the open effect: 'particles', 'mesh_debris', 'trail', 'beam', 'effect_shape', 'light', 'sound' or "
				"'camera_shake', starting 'start' seconds in, set up as a starting point for its kind; returns its entity");
			m.def("play_effect_preview", [] { Editor().PlayEffectPreview(); },
				"Plays the open effect's preview from the start, looping, as the effect tab's Preview does");
			m.def("stop_effect_preview", [] { Editor().StopEffectPreview(); },
				"Stops the open effect's preview: every layer shows as it's edited");
			m.def("effect_preview_time", []() -> std::optional<float>
			{
				if (!Editor().IsEffectPreviewPlaying())
					return std::nullopt;
				return Editor().GetEffectPreviewTime();
			}, "Seconds into the open effect's preview, or None when it isn't playing");
			m.def("import_asset", [](const std::string& source, std::string folder)
			{
				folder = AssetPathFor(folder, "The folder to import into", true);
				const std::filesystem::path sourcePath(source);
				const std::filesystem::path directory = AssetManager::GetAssetDirectory() / folder;
				FileSystem::CreateDirectories(directory);
				const std::filesystem::path target = directory / sourcePath.filename();
				std::error_code error;
				std::filesystem::copy_file(sourcePath, target, std::filesystem::copy_options::overwrite_existing, error);
				if (error)
					throw std::runtime_error("Could not import '" + source + "': " + error.message());
				const std::string assetPath = AssetManager::GetAssetPath(target);
				AssetManager::Invalidate(assetPath);
				return assetPath;
			}, py::arg("source"), py::arg("folder") = "", "Copies a file into the project's assets; returns its asset path");
			m.def("reload_asset", [](const std::string& path) { AssetManager::Invalidate(path); }, py::arg("path"),
				"Drops a cached asset so it is loaded again from disk");
			m.def("rename_asset", [](std::string path, const std::string& newName)
			{
				path = AssetPathFor(path, "The asset to rename");
				const std::filesystem::path source = AssetManager::GetAbsolutePath(path);
				std::string typedName;
				if (const std::optional<std::string> problem = AssetFiles::MakeNewName(source, newName, typedName))
					throw std::invalid_argument("'" + newName + "' can't be used: " + *problem);
				std::string error;
				AssetManager::Invalidate(path);
				if (!AssetFiles::Rename(source, typedName, error))
					throw std::runtime_error("Could not rename '" + path + "': " + error);
				const std::string renamed = AssetManager::GetAssetPath(source.parent_path() / std::filesystem::path(reinterpret_cast<const char8_t*>(typedName.c_str())));
				Editor().OnAssetMoved(path, renamed);
				return renamed;
			}, py::arg("path"), py::arg("new_name"),
				"Renames an asset (a file or a folder) as the Content panel does: its file type stays, its .bimport goes with it, "
				"and every project file that names it is changed to the new name. Returns its new asset path");
			m.def("move_asset", [](std::string path, std::string folder)
			{
				path = AssetPathFor(path, "The asset to move");
				folder = AssetPathFor(folder, "The folder to move it into", true);
				const std::filesystem::path source = AssetManager::GetAbsolutePath(path);
				const std::filesystem::path target = folder.empty() ? AssetManager::GetAssetDirectory() : AssetManager::GetAbsolutePath(folder);
				std::string error;
				AssetManager::Invalidate(path);
				if (!AssetFiles::Move(source, target, error))
					throw std::runtime_error("Could not move '" + path + "': " + error);
				const std::string moved = AssetManager::GetAssetPath(target / source.filename());
				Editor().OnAssetMoved(path, moved);
				return moved;
			}, py::arg("path"), py::arg("folder"),
				"Moves an asset into another folder of the assets ('' for the top), as the Content panel does, changing every "
				"project file that names it. Returns its new asset path");
			m.def("find_uses", [](const std::string& path)
			{
				py::dict result;
				result["files"] = AssetDatabase::FindUsers(path);
				result["scripts"] = AssetDatabase::FindScriptMentions(path);
				return result;
			}, py::arg("path"),
				"What names an asset (or anything in a folder): {'files': data files such as scenes, prefabs and materials, "
				"'scripts': scripts whose text names it}");
			m.def("texture_compression", [](const std::string& path) { return TextureImport::IsCompressionAllowed(AssetManager::GetAbsolutePath(path)); },
				py::arg("path"), "Whether a texture is compressed where a material or an effect uses it (it is unless turned off)");
			m.def("set_texture_compression", [](std::string path, bool compressed)
			{
				path = AssetPathFor(path, "The texture");
				if (!Editor().SetTextureCompression(path, compressed))
					throw std::runtime_error("Could not change the compression of '" + path + "': it must be a texture in the project");
			}, py::arg("path"), py::arg("compressed"),
				"Turns compression on or off for a texture where materials and effects use it (saved in its .bimport); the "
				"materials, models and effects that use it in the open scenes load it again");
			m.def("asset_id", [](const std::string& path) -> std::optional<std::string>
			{
				const std::optional<UUID> id = AssetDatabase::ReadID(AssetManager::GetAbsolutePath(path));
				if (!id)
					return std::nullopt;
				return std::to_string(static_cast<uint64_t>(*id));
			}, py::arg("path"), "An asset's ID from its .bimport, as text (it never changes, wherever the asset goes), or None");
			m.def("model_front", [](const std::string& path)
			{
				if (AssetManager::GetAssetType(path) != AssetType::Mesh || AssetManager::IsBuiltinPath(path))
					throw py::value_error("'" + path + "' is not a model file (.glb or .gltf)");
				return std::string(ModelFrontToString(AssetManager::GetMeshImportSettings(path).Front));
			}, py::arg("path"), "Which way the model's front faces in its file: \"-Z\" (as made) or \"+Z\" (turned to face forward)");
			m.def("set_model_front", [](std::string path, const std::string& front)
			{
				path = AssetPathFor(path, "The model");
				const std::optional<ModelFront> parsed = ModelFrontFromString(front);
				if (!parsed)
					throw py::value_error("front must be \"-Z\" or \"+Z\", not \"" + front + "\"");
				if (!Editor().SetModelFront(path, *parsed))
					throw py::value_error("'" + path + "' is not a model file in this project, or its settings could not be saved");
			}, py::arg("path"), py::arg("front"),
				"Saves the model's front (\"-Z\" or \"+Z\") in '<model>.bimport' and reloads it where it is placed");
			m.def("clip_events", [](const std::string& path, const std::string& clip)
			{
				if (AssetManager::GetAssetType(path) != AssetType::Mesh || AssetManager::IsBuiltinPath(path))
					throw py::value_error("'" + path + "' is not a model file (.glb or .gltf)");
				py::list events;
				const MeshImportSettings settings = AssetManager::GetMeshImportSettings(path);
				if (const auto found = settings.Clips.find(clip); found != settings.Clips.end())
				{
					for (const AnimationEvent& event : found->second.Events)
						events.append(py::make_tuple(event.Time, event.Name));
				}
				return events;
			}, py::arg("path"), py::arg("clip"), "A clip's events as saved for the model: a list of (time, name) tuples in time order");
			m.def("set_clip_events", [](std::string path, const std::string& clip, const py::iterable& events)
			{
				path = AssetPathFor(path, "The model");
				std::vector<AnimationEvent> parsed;
				for (const py::handle item : events)
				{
					if (!py::isinstance<py::sequence>(item) || py::isinstance<py::str>(item) || py::len(item) != 2)
						throw py::value_error("each event is a (time, name) pair");
					const py::sequence pair = py::reinterpret_borrow<py::sequence>(item);
					const py::object time = pair[0], name = pair[1];
					if (py::isinstance<py::bool_>(time) || !(py::isinstance<py::float_>(time) || py::isinstance<py::int_>(time)))
						throw py::value_error("an event's time is a number of seconds, not " + py::repr(time).cast<std::string>());
					if (!py::isinstance<py::str>(name))
						throw py::value_error("an event's name is text, not " + py::repr(name).cast<std::string>());
					AnimationEvent event;
					event.Time = time.cast<float>();
					event.Name = name.cast<std::string>();
					if (!std::isfinite(event.Time) || event.Time < 0.0f)
						throw py::value_error("an event's time is seconds from 0, not " + py::repr(time).cast<std::string>());
					if (event.Name.find_first_not_of(" \t\r\n") == std::string::npos)
						throw py::value_error("an event needs a name");
					if (event.Name.size() > AnimationEvent::MaxNameLength)
						throw py::value_error("an event's name is at most 64 characters");
					const size_t first = event.Name.find_first_not_of(" \t\r\n");
					if (Scripting::IsEngineEventName(event.Name.substr(first, event.Name.find_last_not_of(" \t\r\n") - first + 1)))
						throw py::value_error("'" + event.Name + "' is one of the engine's own events; choose another name for an animation event");
					parsed.push_back(std::move(event));
				}
				if (parsed.size() > AnimationEvent::MaxEvents)
					throw py::value_error("a clip has at most 256 events");
				if (!Editor().SetClipEvents(path, clip, std::move(parsed)))
					throw py::value_error("'" + path + "' is not a model file in this project, or its settings could not be saved");
			}, py::arg("path"), py::arg("clip"), py::arg("events"),
				"Saves a clip's events, a list of (time, name) pairs, in '<model>.bimport'; the loaded clip uses them at once. "
				"Times past the clip's end are held to it");

			// Viewport --------------------------------------------------------------------------
			m.def("set_camera", [](const py::object& position, const py::object& target)
			{
				Editor().GetCamera().SetPose(ToVec3(position), ToVec3(target));
			}, py::arg("position"), py::arg("target"), "Places the editor camera at 'position' looking at 'target'");
			m.def("camera_position", [] { return Editor().GetCamera().GetPosition(); });
			m.def("set_view_2d", [](bool enabled) { Editor().GetCamera().Set2D(enabled); }, py::arg("enabled") = true,
				"Switches the viewport to the 2D view (flat, looking at the X-Y plane) or back to 3D");
			m.def("view_2d", [] { return Editor().GetCamera().Is2D(); }, "Whether the viewport shows the 2D view");
			m.def("camera_target", [] { return Editor().GetCamera().GetFocusPoint(); });
			m.def("grid_step_2d", [] { return Editor().GetSettings().GridStep2D; },
				"The 2D view's grid step in world units: the grid's spacing, which moving snaps to there");
			m.def("set_grid_step_2d", [](float step)
			{
				if (!std::isfinite(step) || step < View2D::MinGridStep || step > View2D::MaxGridStep)
					throw py::value_error("The 2D grid step is from 1/1024 to 1000 world units");
				Editor().GetSettings().GridStep2D = step;
				Editor().GetSettings().Save();
			}, py::arg("step"), "Sets the 2D view's grid step (world units; 1/16 is one pixel at 16 pixels per unit)");
			m.def("guides", []
			{
				const SceneGuides& guides = Editor().GetEditorScene()->GetGuides();
				py::dict result;
				result["vertical"] = guides.Vertical;
				result["horizontal"] = guides.Horizontal;
				return result;
			}, "The edited scene's 2D guides: {'vertical': [x, ...], 'horizontal': [y, ...]}");
			m.def("set_guides", [](const std::vector<float>& vertical, const std::vector<float>& horizontal)
			{
				EditorLayer& editor = Editor();
				if (editor.GetSceneState() != SceneState::Edit)
					throw std::runtime_error("Guides are set in edit mode; stop playing first");
				for (const std::vector<float>* list : { &vertical, &horizontal })
				{
					if (list->size() > SceneGuides::MaxPerAxis)
						throw py::value_error("A scene has at most " + std::to_string(SceneGuides::MaxPerAxis) + " guides each way");
					for (float value : *list)
					{
						if (!std::isfinite(value) || std::abs(value) > 1.0e9f)
							throw py::value_error("Guides are at finite positions within 1e9 world units");
					}
				}
				editor.GetEditorScene()->GetGuides() = SceneGuides { vertical, horizontal };
				editor.CommitChange("Set guides");
			}, py::arg("vertical") = std::vector<float>(), py::arg("horizontal") = std::vector<float>(),
				"Replaces the edited scene's 2D guides: vertical ones at X positions, horizontal ones at Y (saved with the scene)");
			m.def("screenshot", [](const std::string& path, uint32_t width, uint32_t height)
			{
				EditorLayer& editor = Editor();
				if (width > 0 && height > 0)
					editor.SetViewportSizeOverride(width, height);
				const Image image = editor.CaptureViewport();
				editor.SetViewportSizeOverride(0, 0);
				if (!image.IsValid() || !image.SavePNG(path))
					throw std::runtime_error("Could not save the screenshot to '" + path + "'");
				return path;
			}, py::arg("path"), py::arg("width") = 0, py::arg("height") = 0,
				"Renders the viewport (editor camera in edit mode, game camera in play mode) to a PNG file");
			m.def("create_ui", [](const std::string& kind, const std::optional<ScriptEntity>& parent)
			{
				const std::optional<UITemplate> found = UITemplateFromName(kind);
				if (!found)
				{
					std::string names;
					for (int i = 0; i < UITemplateCount; i++)
						names += (i ? ", " : "") + UITemplateScriptName(static_cast<UITemplate>(i));
					throw py::value_error("Unknown UI template '" + kind + "'. Use one of: " + names);
				}
				EditorLayer& editor = Editor();
				if (editor.GetSceneState() != SceneState::Edit)
					throw std::runtime_error("UI templates are made in edit mode; stop playing first");
				Entity parentEntity = parent ? ResolveInActiveScene(*parent) : Entity();
				Entity created = CreateUITemplate(*editor.GetActiveScene(), parentEntity, *found);
				editor.Select(created);
				return ScriptEntity(created);
			}, py::arg("kind"), py::arg("parent") = py::none(),
				"Makes what Create > UI makes and selects it: a widget ('button', 'text_input', ...) inside the "
				"canvas 'parent' is in (or a new canvas), or a whole screen ('main_menu', 'hud') with its own "
				"canvas. Returns its top entity");
			m.def("ui_templates", []
			{
				std::vector<std::string> names;
				for (int i = 0; i < UITemplateCount; i++)
					names.push_back(UITemplateScriptName(static_cast<UITemplate>(i)));
				return names;
			}, "The names create_ui() takes");
			m.def("set_ui_anchors", [](const ScriptEntity& handle, const std::string& preset, bool move)
			{
				const std::optional<UIAnchorPreset> found = UIAnchorPresetFromName(preset);
				if (!found)
				{
					std::string names;
					for (int i = 0; i < UIAnchorPresetCount; i++)
						names += (i ? ", " : "") + UIAnchorPresetScriptName(static_cast<UIAnchorPreset>(i));
					throw py::value_error("Unknown anchor preset '" + preset + "'. Use one of: " + names);
				}
				if (!ApplyUIAnchorPreset(ResolveInActiveScene(handle), *found, move))
					throw py::value_error("The entity has no UI Rect");
			}, py::arg("entity"), py::arg("preset"), py::arg("move") = false,
				"The Inspector's anchor presets ('top_left', 'center', 'bottom_wide', 'full_rect', ...): the rect "
				"keeps its place on screen, or with move=True goes to the preset");
			m.def("set_ui_view", [](bool enabled, uint32_t width, uint32_t height)
			{
				if ((width == 0) != (height == 0))
					throw py::value_error("Give both the width and the height of the UI view, or neither");
				if (width != 0 && (width < 64 || width > 8192 || height < 64 || height > 8192))
					throw py::value_error("The UI view's width and height go from 64 to 8192 pixels");
				EditorSettings& settings = Editor().GetSettings();
				settings.UIView = enabled;
				if (width != 0)
				{
					settings.UIViewWidth = width;
					settings.UIViewHeight = height;
				}
			}, py::arg("enabled") = true, py::arg("width") = 0, py::arg("height") = 0,
				"Turns the UI view on or off: in edit mode the viewport (and screenshot()) shows the game's screen at "
				"width x height through the game camera, for laying out UI. A size of 0 keeps the current one");
			m.def("ui_view", []
			{
				const EditorSettings& settings = Editor().GetSettings();
				py::dict result;
				result["enabled"] = settings.UIView;
				result["width"] = settings.UIViewWidth;
				result["height"] = settings.UIViewHeight;
				return result;
			}, "The UI view's state: {'enabled': bool, 'width': int, 'height': int}");
			m.def("capture_window", [](const std::string& path)
			{
				EditorLayer& editor = Editor();
				if (!editor.CanRunFrames())
					throw std::runtime_error("capture_window needs to run a frame; call it from automation");
				auto saved = std::make_shared<bool>(false);
				Application::Get().RequestBackBufferCapture([path, saved](const Image& image) { *saved = image.IsValid() && image.SavePNG(path); });
				editor.RunFrames(1);
				if (!*saved)
					throw std::runtime_error("Could not capture the editor window to '" + path + "'");
				return path;
			}, py::arg("path"), "Saves a PNG of the whole editor window (UI included) after rendering one frame");

			// Build -----------------------------------------------------------------------------
			m.def("export_game", [](const std::string& outputDirectory)
			{
				const ExportResult result = Editor().ExportGame(outputDirectory);
				py::dict dict;
				dict["success"] = result.Success;
				dict["executable"] = result.ExecutablePath.string();
				dict["messages"] = result.Messages;
				dict["bytes"] = result.TotalBytes;
				return dict;
			}, py::arg("output_directory"), "Exports a standalone game; returns {success, executable, messages, bytes}");

			// Diagnostics -----------------------------------------------------------------------
			m.def("logs", [](uint64_t since)
			{
				static const char* levels[] = { "trace", "info", "warning", "error", "critical" };
				py::list result;
				for (const LogMessage& message : Log::GetMessagesSince(since))
				{
					py::dict entry;
					entry["sequence"] = message.Sequence;
					entry["level"] = levels[static_cast<int>(message.Level)];
					entry["source"] = message.Source == LogSource::Core ? "engine" : "game";
					entry["text"] = message.Text;
					result.append(entry);
				}
				return result;
			}, py::arg("since") = 0, "Log messages newer than sequence number 'since'");
			m.def("latest_log_sequence", [] { return Log::GetLatestSequence(); });
			m.def("error_count", [] { return Log::GetErrorCount(); }, "Errors logged since startup (engine and game)");
			m.def("script_error_count", [] { return ScriptEngine::GetErrorCount(); }, "Python errors raised by game scripts");
			m.def("frame", [] { return Application::Get().GetFrameCount(); }, "Frames rendered since the editor started");

			// Profiler ----------------------------------------------------------------------------
			m.def("hierarchy_rows", []
			{
				py::list result;
				Scene& scene = *Editor().GetActiveScene();
				for (const SceneHierarchyPanel::Row& row : Editor().GetHierarchyPanel().GetRows())
				{
					py::dict entry;
					const SceneGroup* group = scene.FindGroup(row.Group);
					entry["group"] = group ? py::cast(group->Name) : py::none();
					entry["depth"] = row.Depth;
					switch (row.Kind)
					{
						case SceneHierarchyPanel::RowKind::Entity:
							if (!row.Target)
								continue;
							entry["kind"] = "entity";
							entry["name"] = row.Target.GetName();
							break;
						case SceneHierarchyPanel::RowKind::Group:
							entry["kind"] = "group";
							entry["name"] = group ? group->Name : std::string();
							break;
						case SceneHierarchyPanel::RowKind::Note:
							entry["kind"] = "note";
							entry["name"] = group ? group->Note : std::string();
							break;
						case SceneHierarchyPanel::RowKind::Ungrouped:
							entry["kind"] = "ungrouped";
							entry["name"] = "";
							break;
						case SceneHierarchyPanel::RowKind::Section:
							entry["kind"] = "section";
							entry["name"] = row.Label;
							break;
						case SceneHierarchyPanel::RowKind::Heading:
							entry["kind"] = "heading";
							entry["name"] = row.Label.substr(row.Label.find(':') + 1);
							entry["count"] = row.Count;
							break;
						case SceneHierarchyPanel::RowKind::Stack:
							entry["kind"] = "stack";
							entry["name"] = row.Label;
							entry["count"] = row.Count;
							break;
					}
					result.append(entry);
				}
				return result;
			}, "The Hierarchy panel's rows as it last drew them, top to bottom: {kind, name, depth, group}");
			m.def("search", [](const std::string& query, int limit)
			{
				if (limit < 1)
					throw py::value_error("search's limit is 1 or more");
				const std::vector<EditorLayer::SearchEntry> entries = Editor().CollectSearchEntries();
				std::vector<CommandSearch::Item> items;
				for (const EditorLayer::SearchEntry& entry : entries)
					items.push_back(entry.Item);
				py::list result;
				for (size_t index : CommandSearch::Rank(items, query, static_cast<size_t>(limit)))
				{
					py::dict row;
					row["kind"] = CommandSearch::KindName(items[index].Kind);
					row["name"] = items[index].Name;
					row["detail"] = items[index].Detail;
					row["enabled"] = items[index].Enabled;
					result.append(row);
				}
				return result;
			}, py::arg("query") = "", py::arg("limit") = 20,
				"What the title bar's search (Ctrl+K) lists for 'query', best first: {kind, name, detail, enabled}. "
				"kind is 'command', 'entity', 'scene' or 'script'; an empty query lists the commands");
			m.def("run_command", [](const std::string& name)
			{
				for (const EditorLayer::SearchEntry& entry : Editor().CollectSearchEntries())
				{
					if (entry.Item.Kind != CommandSearch::ResultKind::Command || entry.Item.Name != name)
						continue;
					if (!entry.Item.Enabled)
						throw py::value_error("'" + name + "' can't run right now (the search lists it dimmed)");
					entry.Run();
					return;
				}
				throw py::value_error("No command is called '" + name + "'. editor.search() lists them");
			}, py::arg("name"), "Runs a command from the title bar's search by its exact name, as picking it there would");
			m.def("open_search", [](const std::string& query) { Editor().OpenSearch(query); }, py::arg("query") = "",
				"Opens the title bar's search (as Ctrl+K does), with 'query' typed in it");
			m.def("close_search", [] { Editor().CloseSearch(); }, "Closes the title bar's search");
			m.def("is_search_open", [] { return Editor().IsSearchOpen(); }, "Whether the title bar's search is open");
			m.def("check_for_updates", [](const std::string& url) { return Editor().CheckForUpdates(true, url); }, py::arg("url") = "",
				"Looks for a new version as Help > Check for Updates does, in the background; 'url' replaces the update server "
				"(an https:// or file:// update.json). False while a check or download is under way");
			m.def("update_status", []
			{
				const UpdateChecker& checker = Editor().GetUpdateChecker();
				static constexpr const char* c_States[] = { "idle", "checking", "up_to_date", "available", "failed", "downloading", "downloaded" };
				py::dict status;
				status["state"] = c_States[static_cast<int>(checker.GetState())];
				const std::optional<UpdateManifest> manifest = checker.GetManifest();
				status["version"] = manifest ? manifest->Version : std::string();
				status["notes"] = manifest ? manifest->Notes : std::string();
				status["offered"] = Editor().IsUpdateOffered();
				status["error"] = checker.GetError();
				status["dialog_open"] = Editor().IsUpdateDialogOpen();
				return status;
			}, "Where the update check stands: {state, version, notes, offered, error, dialog_open}");
			m.def("close_update_dialog", [] { Editor().CloseUpdateDialog(); }, "Closes the Updates dialog");
			m.def("set_hierarchy_view", [](const std::string& view)
			{
				using View = SceneHierarchyPanel::View;
				if (view == "groups") Editor().GetHierarchyPanel().SetView(View::Groups);
				else if (view == "type") Editor().GetHierarchyPanel().SetView(View::Type);
				else if (view == "tag") Editor().GetHierarchyPanel().SetView(View::Tag);
				else throw py::value_error("Unknown Hierarchy view '" + view + "'. Views: groups, type, tag");
			}, py::arg("view"), "Shows the Hierarchy by groups and hierarchy (\"groups\"), by kind (\"type\") or by tag (\"tag\")");
			m.def("hierarchy_view", []
			{
				switch (Editor().GetHierarchyPanel().GetView())
				{
					case SceneHierarchyPanel::View::Type:	return std::string("type");
					case SceneHierarchyPanel::View::Tag:	return std::string("tag");
					case SceneHierarchyPanel::View::Groups:	break;
				}
				return std::string("groups");
			});
			m.def("set_hierarchy_search", [](const std::string& text) { Editor().GetHierarchyPanel().SetSearch(text); }, py::arg("text"),
				"Types into the Hierarchy's search box (tag:, has: and group: work as there)");
			m.def("organize_scene", [](bool apply)
			{
				Scene& scene = *Editor().GetActiveScene();
				const std::vector<HierarchyLogic::OrganizeMove> moves = HierarchyLogic::SuggestOrganize(scene);
				py::list result;
				for (const HierarchyLogic::OrganizeMove& move : moves)
				{
					py::dict entry;
					entry["entity"] = ScriptEntity(scene.TryGetEntityByUUID(move.Entity));
					entry["group"] = move.Group;
					entry["new_group"] = move.NewGroup;
					result.append(entry);
				}
				if (apply)
				{
					if (Editor().GetSceneState() != SceneState::Edit)
						throw std::runtime_error("Stop the game to organize the scene");
					if (HierarchyLogic::ApplyOrganize(scene, moves) > 0)
						Editor().CommitChange("Organize scene");
				}
				return result;
			}, py::arg("apply") = false, "The moves the Hierarchy's Organize suggests: [{entity, group, new_group}]; with apply=True, makes them (one undo step)");
			m.def("set_pinned", [](const ScriptEntity& entity, bool pinned) { entity.Resolve().GetComponent<TagComponent>().Pinned = pinned; },
				py::arg("entity"), py::arg("pinned") = true, "Pins an entity to the top of the Hierarchy, or unpins it (saved with the scene)");
			m.def("pinned", [](const ScriptEntity& entity) { return entity.Resolve().GetComponent<TagComponent>().Pinned; }, py::arg("entity"));
			m.def("profiler_frames", [](size_t count)
			{
				py::list result;
				for (const ProfileFrame& frame : Profiler::GetRecentFrames(count))
				{
					py::list scopes;
					for (const ProfileSample& sample : frame.Samples)
					{
						py::dict scope;
						scope["name"] = sample.Name;
						scope["depth"] = sample.Depth;
						scope["start_ms"] = sample.StartMs;
						scope["ms"] = sample.DurationMs;
						scopes.append(scope);
					}
					py::list gpuScopes;
					for (const ProfileSample& sample : frame.GpuSamples)
					{
						py::dict scope;
						scope["name"] = sample.Name;
						scope["depth"] = sample.Depth;
						scope["ms"] = sample.DurationMs;
						gpuScopes.append(scope);
					}
					py::dict entry;
					entry["index"] = frame.Index;
					entry["cpu_ms"] = frame.CpuMs;
					entry["scopes"] = scopes;
					entry["gpu_timed"] = frame.GpuTimed;
					entry["gpu_ms"] = frame.GpuMs;
					entry["gpu_scopes"] = gpuScopes;
					result.append(entry);
				}
				return result;
			}, py::arg("count") = 1,
				"The newest recorded frames (at most 'count', newest last): {index, cpu_ms, scopes: [{name, depth, start_ms, ms}], "
				"gpu_timed, gpu_ms, gpu_scopes: [{name, depth, ms}]}");
			m.def("profiler_summary", [](size_t frames, bool gpu)
			{
				py::list result;
				const std::vector<ProfileFrame> recent = Profiler::GetRecentFrames(frames);
				for (const ProfileSummary& summary : gpu ? Profiler::SummarizeGpu(recent) : Profiler::Summarize(recent))
				{
					py::dict entry;
					entry["name"] = summary.Name;
					entry["depth"] = summary.Depth;
					entry["total_ms"] = summary.AverageMs;
					entry["self_ms"] = summary.AverageSelfMs;
					entry["max_ms"] = summary.MaxMs;
					entry["calls"] = summary.CallsPerFrame;
					result.append(entry);
				}
				return result;
			}, py::arg("frames") = 120, py::arg("gpu") = false,
				"Per-scope averages over the newest frames, of the CPU's scopes or (gpu=True) the GPU's: [{name, depth, total_ms, self_ms, max_ms, calls}]");
			m.def("gpu_timing_supported", [] { return GpuTimer::IsSupported(); }, "Whether the graphics driver can time GPU work");
			m.def("set_profiler_paused", [](bool paused) { Profiler::SetPaused(paused); }, py::arg("paused"),
				"While paused, frames are not added to the profiler's history");
			m.def("profiler_paused", [] { return Profiler::IsPaused(); });
			m.def("clear_profiler", [] { Profiler::Clear(); }, "Forgets every recorded frame");
			m.def("quit", [](int exitCode) { Editor().RequestExit(exitCode); }, py::arg("exit_code") = 0, "Closes the editor");
		}

	}

	void RegisterEditorScriptAPI()
	{
		ScriptEngine::RegisterModuleExtension([](void* modulePointer)
		{
			py::module_ module = py::reinterpret_borrow<py::module_>(static_cast<PyObject*>(modulePointer));
			py::module_ editor = module.def_submodule("editor");
			Define(editor);
			// Make 'import _bellows.editor' work as well as attribute access.
			py::module_::import("sys").attr("modules")["_bellows.editor"] = editor;
		});
	}

}
