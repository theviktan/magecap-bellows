#include "SettingsPanel.h"

#include "EditorLayer.h"
#include "EditorTheme.h"
#include "EditorUI.h"
#include "IconsLucide.h"

#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/InputNames.h"
#include "Bellows/Core/PlayerControls.h"
#include "Bellows/Navigation/SceneNavigation.h"
#include "Bellows/Renderer/HDROutput.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/UI/Accessibility.h"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <optional>
#include <vector>

namespace Bellows {

	void SettingsPanel::OnImGuiRender(bool* open)
	{
		if (!ImGui::IsAnyItemActive())
		{
			if (m_ProjectDirty && m_Editor.GetProject() && !m_Editor.GetProject()->Save())
				BW_ERROR("Could not save the project settings");
			if (m_SettingsDirty && !m_Editor.GetSettings().Save())
				BW_ERROR("Could not save the editor settings");
			m_ProjectDirty = false;
			m_SettingsDirty = false;
		}

		if (!UI::BeginPanel("Settings", open))
		{
			ImGui::End();
			return;
		}
		// Section headers stay neutral here; the accent color is reserved for selection.
		ImGui::PushStyleColor(ImGuiCol_Header, Theme::ToVec4(Theme::PanelRaised));
		ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Theme::ToVec4(Theme::FieldHovered));
		ImGui::PushStyleColor(ImGuiCol_HeaderActive, Theme::ToVec4(Theme::FieldActive));
		if (ImGui::BeginTabBar("##SettingsTabs"))
		{
			if (ImGui::BeginTabItem(ICON_CLAPPERBOARD " Scene"))
			{
				DrawSceneSettings();
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem(ICON_PACKAGE " Project"))
			{
				DrawProjectSettings();
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem(ICON_SETTINGS " Editor"))
			{
				DrawEditorSettings();
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
		ImGui::PopStyleColor(3);
		ImGui::End();
	}

	void SettingsPanel::DrawSceneSettings()
	{
		const Ref<Scene>& scene = m_Editor.GetActiveScene();
		if (!scene)
		{
			UI::CenteredText("No scene");
			return;
		}
		SceneSettings& settings = scene->GetSettings();
		SceneRendererSettings& rendering = settings.Rendering;

		ImGui::BeginChild("##SceneSettings");
		if (ImGui::CollapsingHeader(ICON_ATOM "  Physics", ImGuiTreeNodeFlags_DefaultOpen) && UI::BeginPropertyGrid("Physics"))
		{
			UI::PropertyVec3("Gravity", settings.Gravity, 0.0f, 0.05f, "Applied at play start");
			float rate = 1.0f / settings.FixedTimestep;
			if (UI::Property("Physics Rate", rate, 1.0f, 10.0f, 480.0f, "%.0f Hz", "Fixed updates per second"))
				settings.FixedTimestep = 1.0f / std::clamp(rate, 10.0f, 480.0f);
			UI::Property("Interpolation", settings.PhysicsInterpolation,
				"Shows moving bodies between their last two physics steps, so they move smoothly when the frame "
				"rate isn't the physics rate. Off, they jump from step to step.");
			UI::EndPropertyGrid();
		}

		if (ImGui::CollapsingHeader(ICON_SUN "  Lighting", ImGuiTreeNodeFlags_DefaultOpen) && UI::BeginPropertyGrid("Lighting"))
		{
			UI::PropertyColor("Ambient", settings.AmbientColor, false, "Extra flat ambient light, added to the sky's light");
			UI::Property("Exposure", rendering.Exposure, 0.01f, 0.01f, 20.0f, "%.2f");
			const char* tonemappers[] = { "ACES", "AgX", "Reinhard", "None" };
			int tonemapper = static_cast<int>(rendering.ToneMapper);
			if (UI::PropertyCombo("Tonemapper", tonemapper, tonemappers, 4))
				rendering.ToneMapper = static_cast<Tonemapper>(tonemapper);
			UI::PropertySlider("Vignette", rendering.Vignette, 0.0f, 1.0f);
			UI::Property("FXAA", rendering.FXAAEnabled, "Fast approximate anti-aliasing: smooths edges within each frame");
			UI::Property("TAA", rendering.TAAEnabled,
				"Temporal anti-aliasing: blends each frame with the last ones for smooth edges that don't shimmer, even on thin "
				"things like fences, wires and leaves. With TAA on, FXAA can usually be off");
			UI::EndPropertyGrid();
		}

		if (ImGui::CollapsingHeader(ICON_SCAN "  Upscaling") && UI::BeginPropertyGrid("Upscaling"))
		{
			// The presets set the render scale; a scale that isn't one of them shows as Custom.
			static const char* const s_Presets[] = { "Native (100%)", "Quality (67%)", "Balanced (58%)", "Performance (50%)", "Custom" };
			static const float s_PresetScales[] = { 1.0f, 0.667f, 0.58f, 0.5f };
			int preset = 4;
			for (int i = 0; i < 4; i++)
				if (std::abs(rendering.RenderScale - s_PresetScales[i]) < 0.001f)
					preset = i;
			if (UI::PropertyCombo("Preset", preset, s_Presets, 5,
				"Draws the scene with fewer pixels and brings it up to full size, so the game runs faster. With TAA on, the detail is rebuilt over the frames"))
			{
				if (preset < 4)
					rendering.RenderScale = s_PresetScales[preset];
			}
			UI::PropertySlider("Render Scale", rendering.RenderScale, 0.5f, 1.0f, "%.2f",
				"How much of the view's width and height the scene is drawn at. Sprites, text and game UI are always drawn at full size");
			UI::PropertySlider("Sharpness", rendering.Sharpness, 0.0f, 1.0f, "%.2f",
				"Sharpens the finished picture when TAA is on or the render scale is below 1, which both soften it a little");
			UI::EndPropertyGrid();
		}

		if (ImGui::CollapsingHeader(ICON_MOON "  Shadows") && UI::BeginPropertyGrid("Shadows"))
		{
			UI::Property("Enabled", rendering.ShadowsEnabled);
			const char* sizes[] = { "1024", "2048", "4096" };
			int size = rendering.ShadowMapSize >= 4096 ? 2 : (rendering.ShadowMapSize >= 2048 ? 1 : 0);
			if (UI::PropertyCombo("Resolution", size, sizes, 3))
				rendering.ShadowMapSize = 1024u << size;
			UI::Property("Cascades", rendering.CascadeCount, 1u, 4u);
			UI::Property("Distance", rendering.ShadowDistance, 0.5f, 5.0f, 1000.0f, "%.0f m");
			UI::PropertySlider("Split Lambda", rendering.CascadeSplitLambda, 0.0f, 1.0f, "%.2f", "0 = even splits, 1 = logarithmic");
			UI::PropertySlider("Softness", rendering.ShadowSoftness, 0.0f, 0.2f, "%.3f", "Light source size; larger values give softer penumbrae");
			UI::Property("Samples", rendering.ShadowPCFSamples, 4u, 64u);
			UI::Property("Depth Bias", rendering.ShadowBias, 0.00001f, 0.0f, 0.01f, "%.5f");
			UI::Property("Normal Bias", rendering.ShadowNormalBias, 0.05f, 0.0f, 10.0f, "%.2f");
			const char* areaSizes[] = { "256", "512", "1024", "2048" };
			int areaSize = rendering.AreaShadowMapSize >= 2048 ? 3 : rendering.AreaShadowMapSize >= 1024 ? 2 : rendering.AreaShadowMapSize >= 512 ? 1 : 0;
			if (UI::PropertyCombo("Area Light Resolution", areaSize, areaSizes, 4,
				"The size of each of the six faces an area light's shadows are drawn on: sharper shadows, more memory and time"))
				rendering.AreaShadowMapSize = 256u << areaSize;
			UI::Property("Contact Shadows", rendering.ContactShadowsEnabled,
				"The sun's small shadows the shadow map is too coarse for: where feet meet the floor, under a cup, along the foot of a wall");
			if (rendering.ContactShadowsEnabled)
			{
				UI::Property("Contact Length", rendering.ContactShadowLength, 0.01f, 0.01f, 10.0f, "%.2f m",
					"How far toward the sun each surface looks; longer catches bigger shadows but can show gaps");
				UI::Property("Contact Thickness", rendering.ContactShadowThickness, 0.01f, 0.001f, 10.0f, "%.2f m",
					"How thick things are taken to be behind what the camera sees; too much puts shadows behind thin things");
				UI::PropertySlider("Contact Strength", rendering.ContactShadowStrength, 0.0f, 1.0f, "%.2f");
				UI::Property("Contact Steps", rendering.ContactShadowSteps, 4u, 64u, "More steps are smoother and cost more");
			}
			UI::EndPropertyGrid();
		}

		if (ImGui::CollapsingHeader(ICON_CIRCLE_DOT "  Ambient Occlusion") && UI::BeginPropertyGrid("SSAO"))
		{
			UI::Property("Enabled", rendering.SSAOEnabled);
			UI::Property("Half Resolution", rendering.SSAOHalfResolution, "Faster, slightly softer");
			UI::Property("Radius", rendering.SSAORadius, 0.01f, 0.05f, 5.0f, "%.2f m");
			UI::PropertySlider("Strength", rendering.SSAOStrength, 0.0f, 2.0f);
			UI::PropertySlider("Power", rendering.SSAOPower, 0.5f, 4.0f);
			UI::Property("Bias", rendering.SSAOBias, 0.001f, 0.0f, 0.2f, "%.3f");
			UI::Property("Samples", rendering.SSAOSamples, 4u, 64u);
			UI::EndPropertyGrid();
		}

		if (ImGui::CollapsingHeader(ICON_DIAMOND "  Reflections") && UI::BeginPropertyGrid("Reflections"))
		{
			UI::Property("Screen Space", rendering.SSREnabled,
				"Smooth surfaces (wet floors, polished metal, water) reflect what's on screen; what's off screen still reflects the sky");
			if (rendering.SSREnabled)
			{
				UI::PropertySlider("Max Roughness", rendering.SSRMaxRoughness, 0.0f, 1.0f, "%.2f",
					"Surfaces rougher than this reflect only the sky; higher shows blurrier reflections but they can look grainy");
				UI::Property("Max Distance", rendering.SSRMaxDistance, 0.5f, 0.1f, 10000.0f, "%.1f m", "How far a reflection looks");
				UI::Property("Thickness", rendering.SSRThickness, 0.01f, 0.001f, 100.0f, "%.2f m",
					"How thick things are taken to be behind what the camera sees; too much stretches reflections behind thin things");
				UI::PropertySlider("Strength", rendering.SSRStrength, 0.0f, 1.0f, "%.2f");
				UI::Property("Steps", rendering.SSRSteps, 8u, 256u, "More steps find thin things and cost more");
			}
			UI::EndPropertyGrid();
		}

		if (ImGui::CollapsingHeader(ICON_CLOUD "  Fog") && UI::BeginPropertyGrid("Fog"))
		{
			UI::Property("Enabled", rendering.FogEnabled);
			if (rendering.FogEnabled)
			{
				UI::PropertyColor("Color", rendering.FogColor, false, "The fog's color; match it to the sky's horizon for a soft blend");
				UI::Property("Density", rendering.FogDensity, 0.0005f, 0.0f, 1.0f, "%.4f",
					"How thick it is per meter: at 0.01, things 100 m away are about two-thirds hidden");
				UI::Property("Start", rendering.FogStart, 0.5f, 0.0f, 100000.0f, "%.1f m", "Meters from the camera before the fog begins");
				UI::Property("Height", rendering.FogHeight, 0.5f, -100000.0f, 100000.0f, "%.1f m", "The world height the fog is thick up to");
				UI::Property("Height Falloff", rendering.FogHeightFalloff, 0.005f, 0.0f, 10.0f, "%.3f",
					"How fast it thins above Height, per meter. 0 keeps it the same at every height; 0.1 to 1 makes ground fog");
				UI::Property("Sun Scatter", rendering.FogSunScatter, 0.01f, 0.0f, 10.0f, "%.2f", "How much brighter it glows looking toward the sun");
				UI::PropertySlider("Max Opacity", rendering.FogMaxOpacity, 0.0f, 1.0f, "%.2f", "The most it hides, even far away");
				UI::PropertySlider("Sky", rendering.FogSky, 0.0f, 1.0f, "%.2f", "How much it covers the sky");
			}
			UI::EndPropertyGrid();
		}

		if (ImGui::CollapsingHeader(ICON_ROUTE "  Navigation"))
			DrawNavigationSettings(*scene);

		if (ImGui::CollapsingHeader(ICON_SPARKLES "  Bloom") && UI::BeginPropertyGrid("Bloom"))
		{
			UI::Property("Enabled", rendering.BloomEnabled);
			UI::PropertySlider("Intensity", rendering.BloomIntensity, 0.0f, 1.0f, "%.3f");
			UI::Property("Threshold", rendering.BloomThreshold, 0.01f, 0.0f, 20.0f, "%.2f");
			UI::PropertySlider("Knee", rendering.BloomKnee, 0.0f, 1.0f);
			UI::PropertySlider("Radius", rendering.BloomRadius, 0.1f, 3.0f);
			UI::EndPropertyGrid();
		}

		if (ImGui::CollapsingHeader(ICON_GAUGE "  Performance") && UI::BeginPropertyGrid("Performance"))
		{
			UI::Property("Occlusion Culling", rendering.OcclusionCulling,
				"Skip drawing what the biggest things in view hide (buildings behind buildings, say). The picture stays the same.");
			UI::EndPropertyGrid();
		}
		ImGui::EndChild();
	}

	void SettingsPanel::DrawNavigationSettings(Scene& scene)
	{
		NavMeshSettings& navigation = scene.GetSettings().Navigation;
		if (UI::BeginPropertyGrid("Navigation"))
		{
			UI::Property("Agent Radius", navigation.AgentRadius, 0.01f, NavMeshSettings::MinRadius, NavMeshSettings::MaxRadius, "%.2f m",
				"How far agents keep from walls");
			UI::Property("Agent Height", navigation.AgentHeight, 0.01f, NavMeshSettings::MinHeight, NavMeshSettings::MaxHeight, "%.2f m",
				"The headroom agents need: lower ceilings aren't walked under");
			UI::Property("Step Height", navigation.MaxClimb, 0.01f, 0.0f, NavMeshSettings::MaxClimbLimit, "%.2f m", "The highest step agents walk up");
			UI::PropertySlider("Max Slope", navigation.MaxSlope, 0.0f, NavMeshSettings::MaxSlopeLimit, "%.0f deg", "The steepest ground agents walk on");
			UI::EndPropertyGrid();
		}

		// Whether the navmesh still matches the scene, worked out at most twice a second (it reads
		// every static collider and terrain).
		const Ref<NavMesh>& navMesh = scene.GetNavMesh();
		const double now = ImGui::GetTime();
		if (navMesh && (now - m_NavigationCheckTime > 0.5 || m_NavigationCheckedMesh != navMesh.get()))
		{
			m_NavigationUpToDate = CollectNavigationGeometry(scene).ComputeHash(navigation) == navMesh->GetSourceHash();
			m_NavigationCheckTime = now;
			m_NavigationCheckedMesh = navMesh.get();
		}
		ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
		if (!navMesh)
			ImGui::TextDisabled("Not baked: agents have nothing to walk on yet.");
		else
		{
			ImGui::TextDisabled("%d tiles, %d polygons, %d links", navMesh->GetTileCount(), navMesh->GetPolygonCount(), navMesh->GetLinkCount());
			if (!m_NavigationUpToDate)
				ImGui::TextColored(Theme::ToVec4(Theme::Warning), ICON_TRIANGLE_ALERT "  Out of date: the static colliders, terrains, links or settings changed.");
		}
		ImGui::PopFont();
		if (ImGui::Button(ICON_ROUTE "  Bake Navigation", ImVec2(-FLT_MIN, 0.0f)))
		{
			std::string error;
			m_NavigationMessage = m_Editor.BakeNavigation(error) ? std::string() : error;
			m_NavigationCheckedMesh = nullptr;
		}
		UI::Tooltip("Builds what agents walk on from the static colliders, terrains and Nav Links, and saves it beside the scene");
		if (!m_NavigationMessage.empty())
			ImGui::TextWrapped("%s", m_NavigationMessage.c_str());
	}

	void SettingsPanel::DrawProjectSettings()
	{
		Ref<Project> project = m_Editor.GetProject();
		if (!project)
			return;
		ProjectConfig& config = project->GetConfig();
		bool changed = false;
		if (UI::BeginPropertyGrid("Project"))
		{
			changed |= UI::Property("Name", config.Name);
			changed |= UI::PropertyAsset("Start Scene", config.StartScene, AssetType::Scene, "The scene exported games open first");
			static const char* const c_Fronts[] = { "-Z (as made)", "+Z (turn to face forward)" };
			int front = config.ModelFrontFaces == ModelFront::PositiveZ ? 1 : 0;
			if (UI::PropertyCombo("Model Front Faces", front, c_Fronts, 2,
				"Which way the front of a model faces in its file, for models with no Front Faces setting of their own "
				"(Content panel, right-click a model). Blender and most glTF models face +Z; Bellows' forward is -Z"))
			{
				config.ModelFrontFaces = front == 1 ? ModelFront::PositiveZ : ModelFront::NegativeZ;
				changed = true;
				project->ApplyImportSettings();
				m_Editor.ReloadPlacedMeshes();
			}
			UI::EndPropertyGrid();
		}
		UI::SectionHeader("Game UI");
		if (UI::BeginPropertyGrid("ProjectUI"))
		{
			changed |= UI::PropertyAsset("UI Theme", config.UITheme, AssetType::Theme,
				"The theme every UI canvas without one of its own is drawn with; empty uses the built-in MageCap theme. "
				"Scripts can switch it while the game runs (set_ui_theme)");
			UI::EndPropertyGrid();
		}
		UI::SectionHeader("Accessibility");
		ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
		ImGui::TextDisabled("What a new player starts with. Players' own choices are saved for them and win.");
		ImGui::PopFont();
		if (UI::BeginPropertyGrid("ProjectAccessibility"))
		{
			AccessibilitySettings& a = config.AccessibilityDefaults;
			bool accessibility = false;
			accessibility |= UI::PropertySlider("Text Scale", a.TextScale, AccessibilitySettings::c_MinTextScale, AccessibilitySettings::c_MaxTextScale,
				"%.2f", "How big game UI text is (1 is normal size); layouts grow with it. Scripts: set_text_scale");
			static const char* const c_ColorBlind[] = { "None", "Protanopia (red-weak)", "Deuteranopia (green-weak)", "Tritanopia (blue-weak)" };
			int mode = static_cast<int>(a.ColorBlind);
			if (UI::PropertyCombo("Color-Blind Filter", mode, c_ColorBlind, 4,
				"Shifts the screen's colors so players with that kind of color blindness can tell them apart. Scripts: set_color_blind_mode"))
			{
				a.ColorBlind = static_cast<ColorBlindMode>(mode);
				accessibility = true;
			}
			accessibility |= UI::PropertySlider("Filter Strength", a.ColorBlindStrength, 0.0f, 1.0f, "%.2f", "How strongly the filter corrects colors");
			accessibility |= UI::Property("Reduce Motion", a.ReduceMotion,
				"Skips UI and theme fades, stills rich text's moving letters and calms camera shake; scripts can read it (reduce_motion)");
			accessibility |= UI::Property("High Contrast", a.HighContrast, "Draws UI that uses the game's theme with the built-in High Contrast theme");
			accessibility |= UI::Property("Subtitles", a.Subtitles, "Whether subtitles show");
			accessibility |= UI::PropertySlider("Subtitle Scale", a.SubtitleScale, AccessibilitySettings::c_MinSubtitleScale,
				AccessibilitySettings::c_MaxSubtitleScale, "%.2f", "How big subtitles are (1 is normal size)");
			accessibility |= UI::PropertySlider("Subtitle Background", a.SubtitleBackground, 0.0f, 1.0f, "%.2f",
				"How solid the box behind subtitles is: 0 for none");
			if (accessibility)
			{
				a.Clamp();
				changed = true;
				// The editor shows the defaults until a game plays.
				if (!Accessibility::IsPlaying())
					Accessibility::EndPlay(a);
			}
			UI::EndPropertyGrid();
		}
		UI::SectionHeader("Exported game window");
		if (UI::BeginPropertyGrid("ProjectWindow"))
		{
			changed |= UI::Property("Width", config.WindowWidth, 320u, 7680u);
			changed |= UI::Property("Height", config.WindowHeight, 240u, 4320u);
			changed |= UI::Property("Fullscreen", config.Fullscreen);
			changed |= UI::Property("Alt+Enter / F11", config.FullscreenShortcut,
				"Alt+Enter and F11 switch the game between a window and fullscreen. Turn it off if your game has its own "
				"fullscreen option; scripts' set_fullscreen works either way");
			changed |= UI::Property("VSync", config.VSync);
			UI::EndPropertyGrid();
		}
		UI::SectionHeader("HDR display");
		if (UI::BeginPropertyGrid("ProjectHDR"))
		{
			bool display = false;
			display |= UI::Property("HDR", config.HDR,
				"Shows the game, and this editor's viewport, in HDR on screens that take it: brighter highlights with the "
				"usual look elsewhere. Players with an SDR screen see the game as before");
			display |= UI::PropertySlider("Peak Brightness", config.HDRPeakBrightness, HDR::c_MinPeakNits, HDR::c_MaxPeakNits, "%.0f nits",
				"How bright the brightest highlights get. Match the screen: many HDR monitors reach 400 to 1000 nits, TVs more");
			display |= UI::PropertySlider("UI Brightness", config.HDRUIBrightness, HDR::c_MinUINits, HDR::c_MaxUINits, "%.0f nits",
				"How bright white is in the UI, sprites and text, which the scene's midtones follow. 200 suits most rooms");
			if (display)
			{
				config.HDRPeakBrightness = HDR::ClampPeakNits(config.HDRPeakBrightness);
				config.HDRUIBrightness = HDR::ClampUINits(config.HDRUIBrightness, config.HDRPeakBrightness);
				changed = true;
				project->ApplyDisplaySettings();
			}
			UI::EndPropertyGrid();
		}
		{
			const RenderDevice& device = Application::Get().GetRenderDevice();
			ImGui::PushTextWrapPos(0.0f);
			if (!config.HDR)
				UI::TextMuted("HDR is off: everyone sees the game in SDR.");
			else if (device.IsHDR())
				UI::TextMuted("This screen is showing HDR now.");
			else
				UI::TextMuted("This screen isn't taking HDR, so the editor shows SDR. On an HDR monitor or TV, turn on "
					"Use HDR in Windows: Settings > System > Display.");
			ImGui::PopTextWrapPos();
		}
		UI::SectionHeader("Audio mixer");
		changed |= DrawAudioMixer(config.Mixer);
		UI::SectionHeader("Input actions");
		if (DrawInputActions(config.InputActions))
		{
			changed = true;
			// Play mode and scripts see the change right away. During play the player's rebinds stay on top,
			// and their file keeps only what differs from the edited actions.
			if (PlayerControls::IsPlaying())
				PlayerControls::BeginPlay(config.InputActions, PlayerControls::GetPlayerFile(Scripting::GetUserFolder()));
			else
				project->ApplyInputSettings();
		}
		m_ProjectDirty |= changed;
		ImGui::Spacing();
		UI::TextMuted(project->GetProjectFilePath().string().c_str());
	}

	bool SettingsPanel::DrawAudioMixer(AudioMixerConfig& mixer)
	{
		UI::TextMutedWrapped("Each bus's sound runs through its effects, top to bottom, into the bus it feeds. "
			"Every play starts from this mixer; scripts can change it while the game plays.");
		ImGui::Spacing();

		// Changes are heard at once: a moved slider goes to the live effect (a reverb keeps ringing), and a
		// change to the chain or the buses builds the mixer again.
		bool changed = false;
		bool rebuild = false;
		std::optional<size_t> removeBus;
		for (size_t busIndex = 0; busIndex < mixer.Buses.size(); busIndex++)
		{
			AudioBusConfig& bus = mixer.Buses[busIndex];
			ImGui::PushID(static_cast<int>(busIndex));
			UI::BeginComponentCard();
			ImGui::Spacing();
			ImGui::AlignTextToFramePadding();
			ImGui::Text(ICON_VOLUME_2 "  %s", bus.Name.c_str());
			if (!AudioMixerConfig::IsBuiltIn(bus.Name))
			{
				ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ImGui::GetFrameHeight()));
				if (UI::IconButton(ICON_TRASH_2, "Remove this bus. Audio Sources and scripts that play on it play on Effects instead."))
					removeBus = busIndex;
			}

			if (UI::BeginPropertyGrid("Bus"))
			{
				if (UI::PropertySlider("Volume", bus.Volume, 0.0f, 1.0f, "%.2f", "This bus's volume when the game starts"))
				{
					changed = true;
					AudioEngine::SetBusVolume(bus.Name, bus.Volume);
				}
				if (bus.Name != "Master")
				{
					// Any bus the sound wouldn't come back round from.
					std::vector<std::string> outputs;
					for (const AudioBusConfig& other : mixer.Buses)
					{
						if (other.Name != bus.Name && !mixer.WouldLoop(bus.Name, other.Name))
							outputs.push_back(other.Name);
					}
					std::vector<const char*> labels;
					int selected = 0;
					for (size_t i = 0; i < outputs.size(); i++)
					{
						labels.push_back(outputs[i].c_str());
						if (outputs[i] == bus.Output)
							selected = static_cast<int>(i);
					}
					if (UI::PropertyCombo("Output", selected, labels.data(), static_cast<int>(labels.size()), "The bus this one's sound goes into"))
					{
						bus.Output = outputs[static_cast<size_t>(selected)];
						changed = rebuild = true;
					}
				}
				UI::EndPropertyGrid();
			}

			std::optional<size_t> removeEffect;
			std::optional<std::pair<size_t, size_t>> swap;
			for (size_t effectIndex = 0; effectIndex < bus.Effects.size(); effectIndex++)
			{
				AudioEffectConfig& effect = bus.Effects[effectIndex];
				ImGui::PushID(static_cast<int>(effectIndex));
				ImGui::Separator();
				if (UI::ToggleSwitch("##On", effect.Enabled, "Turns this effect off and on, keeping its settings"))
				{
					changed = true;
					AudioEngine::SetBusEffectEnabled(bus.Name, effectIndex, effect.Enabled);
				}
				ImGui::SameLine();
				ImGui::AlignTextToFramePadding();
				if (effect.Enabled)
					ImGui::TextUnformatted(AudioEffects::GetLabel(effect.Type));
				else
					UI::TextMuted(AudioEffects::GetLabel(effect.Type));
				const float buttons = ImGui::GetFrameHeight() * 3.0f + ImGui::GetStyle().ItemSpacing.x * 2.0f;
				ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - buttons));
				ImGui::BeginDisabled(effectIndex == 0);
				if (UI::IconButton(ICON_ARROW_UP, "Move up: run before the effect above"))
					swap = std::make_pair(effectIndex - 1, effectIndex);
				ImGui::EndDisabled();
				ImGui::SameLine();
				ImGui::BeginDisabled(effectIndex + 1 == bus.Effects.size());
				if (UI::IconButton(ICON_ARROW_DOWN, "Move down: run after the effect below"))
					swap = std::make_pair(effectIndex, effectIndex + 1);
				ImGui::EndDisabled();
				ImGui::SameLine();
				if (UI::IconButton(ICON_TRASH_2, "Remove this effect"))
					removeEffect = effectIndex;

				if (UI::BeginPropertyGrid("Effect"))
				{
					const std::vector<AudioEffectSetting>& settings = AudioEffects::GetSettings(effect.Type);
					for (size_t i = 0; i < settings.size(); i++)
					{
						const AudioEffectSetting& setting = settings[i];
						const std::string unit = setting.Unit;
						const std::string format = unit == "Hz" || unit == "ms" ? "%.0f " + unit
							: unit == "dB" ? "%.1f dB" : unit == "s" ? "%.2f s" : unit == ":1" ? "%.1f:1" : "%.2f";
						float& value = effect.Values[i];
						if (UI::PropertySlider(setting.Label, value, setting.Min, setting.Max, format.c_str(), setting.Description))
						{
							effect.Set(setting.Name, value);
							changed = true;
							AudioEngine::SetBusEffectValue(bus.Name, effectIndex, setting.Name, value);
						}
					}
					UI::EndPropertyGrid();
				}
				ImGui::PopID();
			}
			if (removeEffect)
			{
				bus.Effects.erase(bus.Effects.begin() + static_cast<std::ptrdiff_t>(*removeEffect));
				changed = rebuild = true;
			}
			if (swap)
			{
				std::swap(bus.Effects[swap->first], bus.Effects[swap->second]);
				changed = rebuild = true;
			}

			ImGui::Spacing();
			const bool full = bus.Effects.size() >= AudioMixerConfig::MaxEffects;
			ImGui::BeginDisabled(full);
			if (ImGui::Button(ICON_PLUS "  Add effect"))
				ImGui::OpenPopup("AddEffect");
			ImGui::EndDisabled();
			if (full)
				UI::Tooltip("A bus holds up to 8 effects.");
			if (ImGui::BeginPopup("AddEffect"))
			{
				for (AudioEffectType type : AudioEffects::GetTypes())
				{
					if (ImGui::MenuItem(AudioEffects::GetLabel(type)))
					{
						bus.Effects.push_back(AudioEffectConfig::Make(type));
						changed = rebuild = true;
					}
				}
				ImGui::EndPopup();
			}
			ImGui::Spacing();
			UI::EndComponentCard();
			ImGui::Spacing();
			ImGui::PopID();
		}
		if (removeBus)
		{
			mixer.Buses.erase(mixer.Buses.begin() + static_cast<std::ptrdiff_t>(*removeBus));
			changed = rebuild = true;
		}

		// A new bus, by name.
		const std::optional<std::string> problem = m_NewBusName.empty() ? std::nullopt : mixer.CheckNewName(m_NewBusName);
		ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(ICON_PLUS "  Add bus").x - ImGui::GetStyle().FramePadding.x * 2.0f
			- ImGui::GetStyle().ItemSpacing.x, 80.0f));
		const bool entered = ImGui::InputTextWithHint("##NewBus", "New bus name (Voice, Ambience...)", &m_NewBusName, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		ImGui::BeginDisabled(m_NewBusName.empty() || problem.has_value());
		if ((ImGui::Button(ICON_PLUS "  Add bus") || entered) && !m_NewBusName.empty() && !problem)
		{
			AudioBusConfig bus;
			bus.Name = m_NewBusName;
			mixer.Buses.push_back(std::move(bus));
			m_NewBusName.clear();
			changed = rebuild = true;
		}
		ImGui::EndDisabled();
		if (problem)
		{
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
			ImGui::TextWrapped("%s", problem->c_str());
			ImGui::PopStyleColor();
		}

		if (rebuild)
		{
			mixer.Normalize();
			AudioEngine::ApplyMixer(mixer);
		}
		return changed;
	}

	bool SettingsPanel::DrawInputActions(InputActionMap& actions)
	{
		bool changed = false;
		ImGui::PushTextWrapPos(0.0f);
		UI::TextMuted("Scripts ask for actions by name, e.g. is_action_down(\"jump\").");
		ImGui::PopTextWrapPos();
		ImGui::Spacing();

		std::string removeAction;
		for (auto& [action, bindings] : actions)
		{
			ImGui::PushID(action.c_str());
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted(action.c_str());
			ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ImGui::GetFrameHeight() * 2.0f - ImGui::GetStyle().ItemSpacing.x);
			if (UI::IconButton(ICON_PLUS, "Add an input to this action"))
			{
				m_NewBindingDevice = 0;
				m_NewBindingIndex = 0;
				ImGui::OpenPopup("AddInput");
			}
			ImGui::SameLine();
			if (UI::IconButton(ICON_TRASH_2, "Delete this action"))
				removeAction = action;

			// Each input is a chip; clicking it removes the input. Chips wrap at the panel's right edge.
			const float rowRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
			int removeBinding = -1;
			for (size_t i = 0; i < bindings.size(); i++)
			{
				ImGui::PushID(static_cast<int>(i));
				const std::string label = bindings[i].ToString() + "  " ICON_X;
				const float width = ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f;
				if (i > 0 && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width < rowRight)
					ImGui::SameLine();
				if (ImGui::SmallButton(label.c_str()))
					removeBinding = static_cast<int>(i);
				UI::Tooltip("Remove this input");
				ImGui::PopID();
			}
			if (bindings.empty())
				UI::TextMuted("No inputs yet: this action is never down.");
			if (removeBinding >= 0)
			{
				bindings.erase(bindings.begin() + removeBinding);
				changed = true;
			}

			if (ImGui::BeginPopup("AddInput"))
			{
				const char* devices[] = { "Key", "Mouse", "Gamepad" };
				std::vector<const char*> names;
				if (m_NewBindingDevice == 0)
					for (const KeyName& entry : GetKeyCodeNames()) names.push_back(entry.Name);
				else if (m_NewBindingDevice == 1)
					for (const MouseButtonName& entry : GetMouseButtonNames()) names.push_back(entry.Name);
				else
					for (const GamepadButtonName& entry : GetGamepadButtonNames()) names.push_back(entry.Name);
				m_NewBindingIndex = std::clamp(m_NewBindingIndex, 0, static_cast<int>(names.size()) - 1);

				ImGui::SetNextItemWidth(120.0f);
				if (ImGui::Combo("##Device", &m_NewBindingDevice, devices, 3))
					m_NewBindingIndex = 0;
				ImGui::SameLine();
				ImGui::SetNextItemWidth(160.0f);
				ImGui::Combo("##Input", &m_NewBindingIndex, names.data(), static_cast<int>(names.size()), 12);
				ImGui::SameLine();
				if (ImGui::Button("Add"))
				{
					const std::string text = std::string(devices[m_NewBindingDevice]) + ":" + names[m_NewBindingIndex];
					std::optional<InputBinding> binding = InputBinding::Parse(text);
					if (binding && std::find(bindings.begin(), bindings.end(), *binding) == bindings.end())
					{
						bindings.push_back(*binding);
						changed = true;
					}
					ImGui::CloseCurrentPopup();
				}
				ImGui::EndPopup();
			}
			ImGui::Spacing();
			ImGui::PopID();
		}
		if (!removeAction.empty())
		{
			actions.erase(removeAction);
			changed = true;
		}

		ImGui::Separator();
		const char* addLabel = ICON_PLUS " Add action";
		const float addWidth = ImGui::CalcTextSize(addLabel).x + ImGui::GetStyle().FramePadding.x * 2.0f;
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - addWidth - ImGui::GetStyle().ItemSpacing.x);
		const bool submitted = ImGui::InputTextWithHint("##NewAction", "new action name", &m_NewActionName, ImGuiInputTextFlags_EnterReturnsTrue);
		const bool canAdd = !m_NewActionName.empty() && actions.find(m_NewActionName) == actions.end();
		ImGui::SameLine();
		ImGui::BeginDisabled(!canAdd);
		if ((ImGui::Button(addLabel) || submitted) && canAdd)
		{
			actions[m_NewActionName];
			m_NewActionName.clear();
			changed = true;
		}
		ImGui::EndDisabled();
		if (ImGui::Button("Add default actions"))
		{
			for (auto& [action, bindings] : InputMap::GetDefaultActions())
				changed |= actions.emplace(action, bindings).second;
		}
		UI::Tooltip("Adds move_left, move_right, move_forward, move_back, jump, interact and pause if they are missing");
		return changed;
	}

	void SettingsPanel::DrawEditorSettings()
	{
		EditorSettings& settings = m_Editor.GetSettings();
		bool changed = false;
		if (UI::BeginPropertyGrid("Editor"))
		{
			float speed = m_Editor.GetCamera().GetFlySpeed();
			if (UI::Property("Camera Speed", speed, 0.1f, 0.1f, 500.0f, "%.1f m/s", "Mouse wheel while flying (right mouse button) also changes it"))
				m_Editor.GetCamera().SetFlySpeed(speed);
			changed |= UI::Property("Show Grid", settings.ShowGrid);
			changed |= UI::Property("Show Game UI", settings.ShowUI, "Draw the game's UI canvases over the 3D view while editing (the game camera always shows them)");
			changed |= UI::Property("Show Screen Effects", settings.ShowScreenEffects,
				"Run the main camera's screen effects over the 3D view while editing (the game camera always shows them)");
			changed |= UI::Property("UI Scale", settings.UIScale, 0.01f, 0.0f, 3.0f, settings.UIScale <= 0.0f ? "Auto" : "%.2f", "Takes effect after a restart. 0 follows the monitor.");
			UI::EndPropertyGrid();
		}

		UI::SectionHeader("Agent automation");
		if (UI::BeginPropertyGrid("Agent"))
		{
			changed |= UI::Property("Agent Server", settings.AgentServerEnabled, "Lets AI agents and the bellows CLI control the editor (localhost only). Takes effect after a restart.");
			int port = settings.AgentServerPort;
			if (UI::Property("Port", port, 1024, 65535))
			{
				settings.AgentServerPort = static_cast<uint16_t>(port);
				changed = true;
			}
			AgentServer& server = m_Editor.GetAgentServer();
			UI::PropertyText("Status", server.IsRunning() ? fmt::format("Listening on 127.0.0.1:{}", server.GetPort()).c_str() : "Stopped");
			UI::PropertyText("Requests", std::to_string(server.GetRequestCount()).c_str());
			UI::EndPropertyGrid();
		}
		m_SettingsDirty |= changed;
	}

}
