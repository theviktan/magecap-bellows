#include "InspectorPanel.h"

#include "EditorLayer.h"
#include "EditorTheme.h"
#include "EditorUI.h"
#include "IconsLucide.h"
#include "Panels/ContentBrowserPanel.h"
#include "Panels/SceneHierarchyPanel.h"
#include "Panels/ScriptEditorPanel.h"
#include "Panels/TilePalettePanel.h"
#include "PathEditing.h"
#include "ScriptDocument.h"
#include "TerrainSculpting.h"
#include "TileGrid.h"
#include "UITemplates.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/ShaderParameterFiles.h"
#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/InputMap.h"
#include "Bellows/Renderer/GpuParticles.h"
#include "Bellows/Scene/AnimatorSystem.h"
#include "Bellows/Scene/EffectShapeSystem.h"
#include "Bellows/Scene/EffectSystem.h"
#include "Bellows/Scene/EntityTags.h"
#include "Bellows/Scene/ParticleSystem.h"
#include "Bellows/Scene/PathSystem.h"
#include "Bellows/Scene/TileMapSystem.h"
#include "Bellows/Scene/TrailSystem.h"
#include "Bellows/Scripting/ForgeScriptRuntime.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/UI/UILayout.h"
#include "Bellows/UI/UIWidgets.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <cctype>
#include <fstream>
#include <limits>
#include <optional>
#include <random>
#include <vector>

namespace Bellows {

	namespace {

		// A strip showing a curve over a particle's life (left born, right dies) with its keys.
		void DrawCurvePlot(const std::vector<ParticleCurveKey>& keys, float maximum)
		{
			const float scale = Theme::GetScale();
			const ImVec2 size(ImGui::GetContentRegionAvail().x, 56.0f * scale);
			const ImVec2 start = ImGui::GetCursorScreenPos();
			ImGui::Dummy(size);
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			drawList->AddRectFilled(start, ImVec2(start.x + size.x, start.y + size.y), Theme::Field, 6.0f * scale);
			const float top = std::max(maximum, 1e-3f);
			auto point = [&](float t, float value)
			{
				return ImVec2(start.x + 4.0f * scale + t * (size.x - 8.0f * scale),
					start.y + size.y - 4.0f * scale - std::clamp(value / top, 0.0f, 1.0f) * (size.y - 8.0f * scale));
			};
			ImVec2 previous = point(0.0f, ParticleSystem::EvaluateCurve(keys, 0.0f, 1.0f));
			for (int i = 1; i <= 48; i++)
			{
				const float t = static_cast<float>(i) / 48.0f;
				const ImVec2 next = point(t, ParticleSystem::EvaluateCurve(keys, t, 1.0f));
				drawList->AddLine(previous, next, Theme::NeutralBright, 2.0f * scale);
				previous = next;
			}
			for (const ParticleCurveKey& key : keys)
				drawList->AddCircleFilled(point(key.Time, key.Value), 3.5f * scale, Theme::Accent);
		}

		// A strip showing a gradient over a particle's life over a checkerboard (so alpha shows).
		void DrawGradientBar(const std::vector<ParticleColorKey>& keys)
		{
			const float scale = Theme::GetScale();
			const ImVec2 size(ImGui::GetContentRegionAvail().x, 22.0f * scale);
			const ImVec2 start = ImGui::GetCursorScreenPos();
			ImGui::Dummy(size);
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			const float cell = 6.0f * scale;
			for (float x = 0.0f; x < size.x; x += cell)
			{
				for (float y = 0.0f; y < size.y; y += cell)
				{
					const bool dark = (static_cast<int>(x / cell) + static_cast<int>(y / cell)) % 2 == 0;
					drawList->AddRectFilled(ImVec2(start.x + x, start.y + y), ImVec2(start.x + std::min(x + cell, size.x), start.y + std::min(y + cell, size.y)),
						dark ? IM_COL32(70, 70, 80, 255) : IM_COL32(110, 110, 120, 255));
				}
			}
			const int steps = 48;
			for (int i = 0; i < steps; i++)
			{
				const float t0 = static_cast<float>(i) / steps, t1 = static_cast<float>(i + 1) / steps;
				const auto colorAt = [&](float t)
				{
					const glm::vec4 color = ParticleSystem::EvaluateGradient(keys, t, glm::vec4(1.0f));
					return ImGui::ColorConvertFloat4ToU32(ImVec4(color.r, color.g, color.b, color.a));
				};
				const ImU32 a = colorAt(t0), b = colorAt(t1);
				drawList->AddRectFilledMultiColor(ImVec2(start.x + t0 * size.x, start.y), ImVec2(start.x + t1 * size.x, start.y + size.y), a, b, b, a);
			}
			drawList->AddRect(start, ImVec2(start.x + size.x, start.y + size.y), Theme::Border);
		}

		// A row of small preset buttons that wraps to the next line instead of running off the panel.
		// Returns the index of the one clicked, or -1.
		template<typename Preset>
		int PresetButtons(const std::vector<Preset>& presets)
		{
			int clicked = -1;
			const ImGuiStyle& style = ImGui::GetStyle();
			const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
			for (size_t i = 0; i < presets.size(); i++)
			{
				const float width = ImGui::CalcTextSize(presets[i].Name).x + style.FramePadding.x * 2.0f;
				if (i > 0 && ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right)
					ImGui::SameLine();
				if (ImGui::SmallButton(presets[i].Name))
					clicked = static_cast<int>(i);
			}
			return clicked;
		}

		// The time of key 'index' stays between its neighbors, so dragging never reorders the keys.
		template<typename Key>
		void KeyTimeRange(const std::vector<Key>& keys, size_t index, float& minimum, float& maximum)
		{
			minimum = index > 0 ? keys[index - 1].Time : 0.0f;
			maximum = index + 1 < keys.size() ? keys[index + 1].Time : 1.0f;
		}

		// What a curve or gradient editor needs to know about the setting it edits.
		struct CurveEditorText
		{
			const char* Id;				// Unique within the component
			const char* Label;			// "Size Over Life"
			const char* ModeTooltip;
			const char* TimeTooltip;	// What the 0 to 1 of a key's time means here
		};

		struct CurvePreset
		{
			const char* Name;
			std::vector<ParticleCurveKey> Keys;
		};

		struct GradientPreset
		{
			const char* Name;
			std::vector<ParticleColorKey> Keys;
		};

		void DrawCurveKeys(const CurveEditorText& text, std::vector<ParticleCurveKey>& curve, const char* valueTooltip,
			const std::vector<CurvePreset>& presets, float valueMaximum = ParticleEmitterComponent::MaxSize);
		void DrawGradientKeys(const CurveEditorText& text, std::vector<ParticleColorKey>& gradient, const std::vector<GradientPreset>& presets);

		// A size-like curve, multiplying 'start': its mode (a straight line to 'end', or the curve), and
		// the curve's presets, plot and keys. 'endLabel' names the line's end value when there's no curve,
		// shown with 'endFormat' (meters, or a scale).
		void DrawCurveEditor(const CurveEditorText& text, std::vector<ParticleCurveKey>& curve, float start, float& end,
			const char* endLabel, const char* endTooltip, const char* valueTooltip, const std::vector<CurvePreset>& presets,
			const char* endFormat = "%.2f m")
		{
			using Limits = ParticleEmitterComponent;
			int mode = curve.empty() ? 0 : 1;
			static const char* const s_Modes[] = { "Start to End", "Curve" };
			if (UI::BeginPropertyGrid(text.Id))
			{
				if (UI::PropertyCombo(text.Label, mode, s_Modes, 2, text.ModeTooltip))
				{
					if (mode == 1)
						curve = { { 0.0f, 1.0f }, { 1.0f, start > 0.0f ? end / start : 0.0f } };
					else
						curve.clear();
				}
				if (curve.empty())
					UI::Property(endLabel, end, 0.01f, 0.0f, Limits::MaxSize, endFormat, endTooltip);
				UI::EndPropertyGrid();
			}
			if (!curve.empty())
				DrawCurveKeys(text, curve, valueTooltip, presets);
		}

		// A curve that is either steady (no keys: 'steadyValue' throughout) or keyed, from 0 to 'valueMaximum'.
		void DrawOptionalCurveEditor(const CurveEditorText& text, std::vector<ParticleCurveKey>& curve, float steadyValue, const char* valueTooltip,
			const std::vector<CurvePreset>& presets, float valueMaximum = ParticleEmitterComponent::MaxSize)
		{
			int mode = curve.empty() ? 0 : 1;
			static const char* const s_Modes[] = { "Steady", "Curve" };
			if (UI::BeginPropertyGrid(text.Id))
			{
				if (UI::PropertyCombo(text.Label, mode, s_Modes, 2, text.ModeTooltip))
				{
					if (mode == 1)
						curve = { { 0.0f, steadyValue }, { 1.0f, steadyValue } };
					else
						curve.clear();
				}
				UI::EndPropertyGrid();
			}
			if (!curve.empty())
				DrawCurveKeys(text, curve, valueTooltip, presets, valueMaximum);
		}

		// A curve's presets, plot and keys (each value 0 to 'valueMaximum').
		void DrawCurveKeys(const CurveEditorText& text, std::vector<ParticleCurveKey>& curve, const char* valueTooltip,
			const std::vector<CurvePreset>& presets, float valueMaximum)
		{
			using Limits = ParticleEmitterComponent;
			ImGui::PushID(text.Id);
			if (const int preset = PresetButtons(presets); preset >= 0)
				curve = presets[static_cast<size_t>(preset)].Keys;
			float top = 1.0f;
			for (const ParticleCurveKey& key : curve)
				top = std::max(top, key.Value);
			DrawCurvePlot(curve, top);
			size_t remove = curve.size();
			for (size_t i = 0; i < curve.size(); i++)
			{
				ImGui::PushID(static_cast<int>(i));
				float minimum, maximum;
				KeyTimeRange(curve, i, minimum, maximum);
				const ImGuiStyle& style = ImGui::GetStyle();
				const float removeWidth = ImGui::CalcTextSize(ICON_X).x + style.FramePadding.x * 2.0f;
				const float width = (ImGui::GetContentRegionAvail().x - removeWidth - style.ItemSpacing.x * 2.0f) * 0.5f;
				ImGui::SetNextItemWidth(width);
				ImGui::SliderFloat("##Time", &curve[i].Time, minimum, maximum, "at %.2f");
				ImGui::SetItemTooltip("%s", text.TimeTooltip);
				ImGui::SameLine();
				ImGui::SetNextItemWidth(width);
				ImGui::DragFloat("##Value", &curve[i].Value, 0.01f, 0.0f, valueMaximum, "x %.2f");
				ImGui::SetItemTooltip("%s", valueTooltip);
				ImGui::SameLine();
				ImGui::BeginDisabled(curve.size() <= 1);
				if (ImGui::SmallButton(ICON_X))
					remove = i;
				ImGui::EndDisabled();
				ImGui::PopID();
			}
			if (remove < curve.size())
				curve.erase(curve.begin() + static_cast<std::ptrdiff_t>(remove));
			ImGui::BeginDisabled(curve.size() >= Limits::MaxCurveKeys);
			if (ImGui::SmallButton(ICON_PLUS "  Add key"))
			{
				// Halfway along the widest gap, on the curve, so the shape doesn't change.
				size_t widest = 0;
				float gap = curve.front().Time;
				float time = gap * 0.5f;
				for (size_t i = 1; i <= curve.size(); i++)
				{
					const float from = curve[i - 1].Time, to = i < curve.size() ? curve[i].Time : 1.0f;
					if (to - from > gap)
					{
						gap = to - from;
						time = (from + to) * 0.5f;
						widest = i;
					}
				}
				curve.insert(curve.begin() + static_cast<std::ptrdiff_t>(widest), { time, ParticleSystem::EvaluateCurve(curve, time, 1.0f) });
			}
			ImGui::EndDisabled();
			ImGui::PopID();
		}

		// A color gradient: its mode (a straight blend from 'startColor' to 'endColor', or the gradient),
		// and the gradient's presets, bar and keys.
		void DrawGradientEditor(const CurveEditorText& text, std::vector<ParticleColorKey>& gradient, glm::vec4& startColor, glm::vec4& endColor,
			const std::vector<GradientPreset>& presets)
		{
			int mode = gradient.empty() ? 0 : 1;
			static const char* const s_Modes[] = { "Start to End", "Gradient" };
			if (UI::BeginPropertyGrid(text.Id))
			{
				if (UI::PropertyCombo(text.Label, mode, s_Modes, 2, text.ModeTooltip))
				{
					if (mode == 1)
						gradient = { { 0.0f, startColor }, { 1.0f, endColor } };
					else
						gradient.clear();
				}
				if (gradient.empty())
				{
					UI::PropertyColor("Start Color", startColor);
					UI::PropertyColor("End Color", endColor, false, "Set its alpha to 0 to fade out");
				}
				UI::EndPropertyGrid();
			}
			if (!gradient.empty())
				DrawGradientKeys(text, gradient, presets);
		}

		// A gradient that is either off (no keys: white throughout) or keyed.
		void DrawOptionalGradientEditor(const CurveEditorText& text, std::vector<ParticleColorKey>& gradient, const std::vector<GradientPreset>& presets)
		{
			int mode = gradient.empty() ? 0 : 1;
			static const char* const s_Modes[] = { "Steady", "Gradient" };
			if (UI::BeginPropertyGrid(text.Id))
			{
				if (UI::PropertyCombo(text.Label, mode, s_Modes, 2, text.ModeTooltip))
				{
					if (mode == 1)
						gradient = { { 0.0f, glm::vec4(1.0f) }, { 1.0f, glm::vec4(1.0f, 1.0f, 1.0f, 0.0f) } };
					else
						gradient.clear();
				}
				UI::EndPropertyGrid();
			}
			if (!gradient.empty())
				DrawGradientKeys(text, gradient, presets);
		}

		// A gradient's presets, bar and keys.
		void DrawGradientKeys(const CurveEditorText& text, std::vector<ParticleColorKey>& gradient, const std::vector<GradientPreset>& presets)
		{
			using Limits = ParticleEmitterComponent;
			ImGui::PushID(text.Id);
			if (const int preset = PresetButtons(presets); preset >= 0)
				gradient = presets[static_cast<size_t>(preset)].Keys;
			DrawGradientBar(gradient);
			size_t remove = gradient.size();
			for (size_t i = 0; i < gradient.size(); i++)
			{
				ImGui::PushID(static_cast<int>(i));
				float minimum, maximum;
				KeyTimeRange(gradient, i, minimum, maximum);
				ImGui::ColorEdit4("##Color", &gradient[i].Color.r, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf);
				ImGui::SameLine();
				const ImGuiStyle& style = ImGui::GetStyle();
				const float removeWidth = ImGui::CalcTextSize(ICON_X).x + style.FramePadding.x * 2.0f;
				ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - removeWidth - style.ItemSpacing.x);
				ImGui::SliderFloat("##Time", &gradient[i].Time, minimum, maximum, "at %.2f");
				ImGui::SetItemTooltip("%s", text.TimeTooltip);
				ImGui::SameLine();
				ImGui::BeginDisabled(gradient.size() <= 1);
				if (ImGui::SmallButton(ICON_X))
					remove = i;
				ImGui::EndDisabled();
				ImGui::PopID();
			}
			if (remove < gradient.size())
				gradient.erase(gradient.begin() + static_cast<std::ptrdiff_t>(remove));
			ImGui::BeginDisabled(gradient.size() >= Limits::MaxCurveKeys);
			if (ImGui::SmallButton(ICON_PLUS "  Add key"))
			{
				size_t widest = 0;
				float gap = gradient.front().Time;
				float time = gap * 0.5f;
				for (size_t i = 1; i <= gradient.size(); i++)
				{
					const float from = gradient[i - 1].Time, to = i < gradient.size() ? gradient[i].Time : 1.0f;
					if (to - from > gap)
					{
						gap = to - from;
						time = (from + to) * 0.5f;
						widest = i;
					}
				}
				gradient.insert(gradient.begin() + static_cast<std::ptrdiff_t>(widest), { time, ParticleSystem::EvaluateGradient(gradient, time, glm::vec4(1.0f)) });
			}
			ImGui::EndDisabled();
			ImGui::PopID();
		}

		// A mesh emitter's models, inside its Look grid: one slot per model (clearing one removes it) and an
		// empty slot to add another; with Model's Parts, the one model whose parts fly apart.
		void DrawDebrisModels(ParticleEmitterComponent& c)
		{
			UI::Property("Model's Parts", c.MeshParts,
				"The model's parts fly apart, one particle each, from where each part is (break a crate into its boards); "
				"off, each particle is one of the models, picked at random");
			if (c.MeshParts)
			{
				std::string model = c.Meshes.empty() ? std::string() : c.Meshes.front();
				if (UI::PropertyAsset("Model", model, AssetType::Mesh, "The model whose parts fly apart. Set Burst to its number of parts", true))
				{
					if (c.Meshes.empty())
						c.Meshes.push_back(model);
					else
						c.Meshes.front() = model;
				}
			}
			else
			{
				for (size_t i = 0; i < c.Meshes.size(); i++)
				{
					ImGui::PushID(static_cast<int>(i));
					std::string model = c.Meshes[i];
					const std::string label = "Model " + std::to_string(i + 1);
					if (UI::PropertyAsset(label.c_str(), model, AssetType::Mesh, "One of the models a particle may be; clear it to remove it", true))
					{
						if (model.empty())
						{
							c.Meshes.erase(c.Meshes.begin() + static_cast<std::ptrdiff_t>(i));
							ImGui::PopID();
							break;
						}
						c.Meshes[i] = model;
					}
					ImGui::PopID();
				}
				if (c.Meshes.size() < ParticleEmitterComponent::MaxMeshes)
				{
					std::string added;
					if (UI::PropertyAsset("Add Model", added, AssetType::Mesh, "Another model a particle may be (up to 16)", true) && !added.empty())
						c.Meshes.push_back(added);
				}
			}
			UI::PropertyAsset("Material", c.MeshMaterialPath, AssetType::Material, "One material for every model; empty keeps the models' own");
		}

		// A mesh emitter's collisions and landing effects, as their own sections.
		void DrawDebrisCollision(ParticleEmitterComponent& c)
		{
			using Limits = ParticleEmitterComponent;
			UI::SectionHeader("Collision");
			if (UI::BeginPropertyGrid("ParticleEmitterCollision"))
			{
				static const char* const s_Collisions[] = { "None", "Light", "Full" };
				int collision = static_cast<int>(c.Collision);
				if (UI::PropertyCombo("Collision", collision, s_Collisions, 3,
					"While the game plays. None: chunks pass through everything. Light: they bounce off colliders and come to rest, "
					"pushing nothing (hundreds at once). Full: each is a rigid body that piles up and pushes things (up to 200)"))
				{
					c.Collision = static_cast<ParticleCollision>(collision);
					c.Clamp();
				}
				if (c.Collision != ParticleCollision::None)
				{
					UI::PropertySlider("Bounce", c.Bounce, 0.0f, 1.0f, "%.2f", "How much speed a chunk keeps bouncing off something");
					UI::PropertySlider("Friction", c.Friction, 0.0f, 1.0f, "%.2f", "How much a chunk slows sliding along something");
				}
				UI::EndPropertyGrid();
			}
			if (c.Collision == ParticleCollision::None)
				return;
			UI::SectionHeader("Landing");
			if (UI::BeginPropertyGrid("ParticleEmitterLanding"))
			{
				UI::Property("Min Impact Speed", c.MinImpactSpeed, 0.05f, 0.0f, Limits::MaxImpactSpeed, "%.2f m/s",
					"A chunk's first hit at least this hard is its landing: dust, a sound and the \"debris landed\" event for scripts");
				UI::Property("Dust", c.Dust, "A puff of dust where each chunk lands");
				if (c.Dust)
				{
					UI::PropertyColor("Dust Color", c.DustColor, false, "The dust's color; its alpha is how thick the dust is");
					UI::Property("Dust Size", c.DustSize, 0.01f, 0.0f, Limits::MaxSize, "%.2f m", "Meters across a puff grows to");
				}
				UI::PropertyAsset("Landing Sound", c.LandingSound, AssetType::Audio, "Played where each chunk lands, on the Effects bus; empty for none");
				if (!c.LandingSound.empty())
				{
					UI::PropertySlider("Volume", c.LandingVolume, 0.0f, 4.0f, "%.2f", "1 is as recorded");
					UI::PropertySlider("Pitch Variation", c.LandingPitchVariation, 0.0f, 1.0f, "%.2f", "How much each landing's pitch varies either way, so many don't sound alike");
				}
				UI::EndPropertyGrid();
			}
		}

		const std::vector<CurvePreset>& SizePresets()
		{
			static const std::vector<CurvePreset> s_Presets = {
				{ "Grow, shrink", { { 0.0f, 0.0f }, { 0.25f, 1.0f }, { 1.0f, 0.0f } } },
				{ "Pop", { { 0.0f, 0.2f }, { 0.08f, 1.3f }, { 0.2f, 1.0f }, { 1.0f, 0.8f } } },
				{ "Grow", { { 0.0f, 0.1f }, { 1.0f, 1.0f } } },
				{ "Shrink", { { 0.0f, 1.0f }, { 1.0f, 0.0f } } },
				{ "Steady", { { 0.0f, 1.0f }, { 1.0f, 1.0f } } },
			};
			return s_Presets;
		}

		const std::vector<CurvePreset>& FadePresets()
		{
			static const std::vector<CurvePreset> s_Presets = {
				{ "Flash", { { 0.0f, 1.0f }, { 0.15f, 0.4f }, { 1.0f, 0.0f } } },
				{ "Fade out", { { 0.0f, 1.0f }, { 1.0f, 0.0f } } },
				{ "Fade in", { { 0.0f, 0.0f }, { 1.0f, 1.0f } } },
				{ "In and out", { { 0.0f, 0.0f }, { 0.3f, 1.0f }, { 0.7f, 1.0f }, { 1.0f, 0.0f } } },
				{ "Flicker", { { 0.0f, 1.0f }, { 0.15f, 0.7f }, { 0.3f, 1.0f }, { 0.45f, 0.75f }, { 0.6f, 1.0f }, { 0.75f, 0.7f }, { 1.0f, 0.9f } } },
				{ "Steady", {} },
			};
			return s_Presets;
		}

		const std::vector<CurvePreset>& TrailWidthPresets()
		{
			static const std::vector<CurvePreset> s_Presets = {
				{ "Taper", { { 0.0f, 1.0f }, { 1.0f, 0.0f } } },
				{ "Slash", { { 0.0f, 0.2f }, { 0.15f, 1.0f }, { 1.0f, 0.0f } } },
				{ "Comet", { { 0.0f, 1.0f }, { 0.1f, 0.6f }, { 1.0f, 0.0f } } },
				{ "Steady", { { 0.0f, 1.0f }, { 1.0f, 1.0f } } },
			};
			return s_Presets;
		}

		const std::vector<GradientPreset>& ColorPresets()
		{
			static const std::vector<GradientPreset> s_Presets = {
				{ "Fire", { { 0.0f, { 1.0f, 0.95f, 0.7f, 1.0f } }, { 0.25f, { 1.0f, 0.55f, 0.1f, 1.0f } }, { 0.7f, { 0.8f, 0.15f, 0.02f, 0.6f } }, { 1.0f, { 0.2f, 0.05f, 0.02f, 0.0f } } } },
				{ "Magic", { { 0.0f, { 1.0f, 1.0f, 1.0f, 1.0f } }, { 0.2f, { 0.45f, 0.7f, 1.0f, 1.0f } }, { 0.7f, { 0.5f, 0.2f, 1.0f, 0.7f } }, { 1.0f, { 0.3f, 0.1f, 0.8f, 0.0f } } } },
				{ "Poison", { { 0.0f, { 0.8f, 1.0f, 0.5f, 1.0f } }, { 0.5f, { 0.3f, 0.9f, 0.2f, 0.8f } }, { 1.0f, { 0.1f, 0.4f, 0.05f, 0.0f } } } },
				{ "Smoke", { { 0.0f, { 0.6f, 0.6f, 0.6f, 0.0f } }, { 0.15f, { 0.5f, 0.5f, 0.5f, 0.6f } }, { 1.0f, { 0.3f, 0.3f, 0.3f, 0.0f } } } },
				{ "Fade", { { 0.0f, { 1.0f, 1.0f, 1.0f, 1.0f } }, { 1.0f, { 1.0f, 1.0f, 1.0f, 0.0f } } } },
			};
			return s_Presets;
		}

		const std::vector<CurvePreset>& CycleSizePresets()
		{
			static const std::vector<CurvePreset> s_Presets = {
				{ "Expand", { { 0.0f, 0.0f }, { 0.4f, 0.85f }, { 1.0f, 1.0f } } },
				{ "Pulse", { { 0.0f, 0.9f }, { 0.5f, 1.1f }, { 1.0f, 0.9f } } },
				{ "Pop", { { 0.0f, 0.0f }, { 0.15f, 1.2f }, { 0.3f, 1.0f }, { 1.0f, 1.0f } } },
				{ "Shrink", { { 0.0f, 1.0f }, { 1.0f, 0.0f } } },
			};
			return s_Presets;
		}

		const std::vector<GradientPreset>& CycleColorPresets()
		{
			static const std::vector<GradientPreset> s_Presets = {
				{ "Fade out", { { 0.0f, { 1.0f, 1.0f, 1.0f, 1.0f } }, { 1.0f, { 1.0f, 1.0f, 1.0f, 0.0f } } } },
				{ "Fade in and out", { { 0.0f, { 1.0f, 1.0f, 1.0f, 0.0f } }, { 0.2f, { 1.0f, 1.0f, 1.0f, 1.0f } }, { 0.8f, { 1.0f, 1.0f, 1.0f, 1.0f } }, { 1.0f, { 1.0f, 1.0f, 1.0f, 0.0f } } } },
				{ "Flash", { { 0.0f, { 1.0f, 1.0f, 1.0f, 1.0f } }, { 0.1f, { 1.0f, 1.0f, 1.0f, 0.6f } }, { 1.0f, { 1.0f, 1.0f, 1.0f, 0.0f } } } },
				{ "Pulse", { { 0.0f, { 1.0f, 1.0f, 1.0f, 0.5f } }, { 0.5f, { 1.0f, 1.0f, 1.0f, 1.0f } }, { 1.0f, { 1.0f, 1.0f, 1.0f, 0.5f } } } },
			};
			return s_Presets;
		}

		const std::vector<CurvePreset>& DissolvePresets()
		{
			static const std::vector<CurvePreset> s_Presets = {
				{ "Dissolve away", { { 0.0f, 0.0f }, { 0.4f, 0.0f }, { 1.0f, 1.0f } } },
				{ "Appear", { { 0.0f, 1.0f }, { 0.5f, 0.0f }, { 1.0f, 0.0f } } },
				{ "In and out", { { 0.0f, 1.0f }, { 0.3f, 0.0f }, { 0.7f, 0.0f }, { 1.0f, 1.0f } } },
			};
			return s_Presets;
		}

		// Whole looks to start from: each sets the shape, its cycle and its material (not the texture).
		struct EffectShapePreset
		{
			const char* Name;
			void (*Apply)(EffectShapeComponent&);
		};

		const std::vector<EffectShapePreset>& EffectShapePresets()
		{
			static const std::vector<EffectShapePreset> s_Presets = {
				{ "Shockwave", [](EffectShapeComponent& c)
				{
					c.Shape = EffectShapeType::Ring; c.Radius = 3.0f; c.InnerRadius = 2.6f; c.Arc = 360.0f;
					c.Loop = true; c.Duration = 0.8f; c.SpinSpeed = 0.0f;
					c.SizeCurve = { { 0.0f, 0.05f }, { 0.35f, 0.75f }, { 1.0f, 1.0f } };
					c.ColorGradient = { { 0.0f, { 1.0f, 1.0f, 1.0f, 1.0f } }, { 1.0f, { 1.0f, 1.0f, 1.0f, 0.0f } } };
					c.DissolveCurve.clear(); c.Dissolve = 0.0f;
					c.Color = { 0.55f, 0.8f, 1.0f, 1.0f }; c.Intensity = 3.0f; c.Blend = ParticleBlend::Additive;
					c.EdgeFade = 0.5f; c.Rim = 0.0f; c.Scroll = { 0.0f, 0.0f };
					c.Distortion = 0.4f; c.DistortionScale = 2.0f; c.DistortionSpeed = 1.0f;
				} },
				{ "Heat Haze", [](EffectShapeComponent& c)
				{
					c.Shape = EffectShapeType::Cylinder; c.Radius = 0.8f; c.TopRadius = 1.0f; c.Height = 2.5f; c.Arc = 360.0f;
					c.Loop = true; c.Duration = 2.0f; c.SpinSpeed = 0.0f;
					c.SizeCurve.clear(); c.ColorGradient.clear(); c.DissolveCurve.clear(); c.Dissolve = 0.0f;
					c.Color = { 1.0f, 1.0f, 1.0f, 1.0f }; c.Intensity = 0.0f; c.Blend = ParticleBlend::Additive;
					c.EdgeFade = 0.5f; c.Rim = 1.0f; c.Scroll = { 0.0f, 0.0f };
					c.Distortion = 0.3f; c.DistortionScale = 3.0f; c.DistortionSpeed = 0.8f;
				} },
				{ "Magic Circle", [](EffectShapeComponent& c)
				{
					c.Shape = EffectShapeType::Ring; c.Radius = 1.5f; c.InnerRadius = 1.2f; c.Arc = 360.0f;
					c.Loop = true; c.Duration = 2.0f; c.SpinSpeed = 45.0f;
					c.SizeCurve.clear();
					c.ColorGradient = { { 0.0f, { 1.0f, 1.0f, 1.0f, 0.6f } }, { 0.5f, { 1.0f, 1.0f, 1.0f, 1.0f } }, { 1.0f, { 1.0f, 1.0f, 1.0f, 0.6f } } };
					c.DissolveCurve.clear(); c.Dissolve = 0.0f;
					c.Color = { 1.0f, 0.75f, 0.3f, 1.0f }; c.Intensity = 2.5f; c.Blend = ParticleBlend::Additive;
					c.EdgeFade = 0.3f; c.Rim = 0.0f; c.Tiling = { 8.0f, 1.0f }; c.Scroll = { 0.0f, 0.0f };
					c.Distortion = 0.0f;
				} },
				{ "Shield", [](EffectShapeComponent& c)
				{
					c.Shape = EffectShapeType::Sphere; c.Radius = 1.2f; c.Arc = 360.0f;
					c.Loop = true; c.Duration = 2.0f; c.SpinSpeed = 10.0f;
					c.SizeCurve = { { 0.0f, 0.98f }, { 0.5f, 1.02f }, { 1.0f, 0.98f } };
					c.ColorGradient.clear();
					c.DissolveCurve.clear(); c.Dissolve = 0.0f;
					c.Color = { 0.35f, 0.75f, 1.0f, 1.0f }; c.Intensity = 2.0f; c.Blend = ParticleBlend::Additive;
					c.EdgeFade = 0.0f; c.Rim = 3.0f; c.Tiling = { 6.0f, 3.0f }; c.Scroll = { 0.0f, 0.15f };
					c.Distortion = 0.0f;
				} },
				{ "Light Pillar", [](EffectShapeComponent& c)
				{
					c.Shape = EffectShapeType::Cylinder; c.Radius = 0.6f; c.TopRadius = 0.8f; c.Height = 4.0f; c.Arc = 360.0f;
					c.Loop = true; c.Duration = 1.5f; c.SpinSpeed = 0.0f;
					c.SizeCurve.clear();
					c.ColorGradient = { { 0.0f, { 1.0f, 1.0f, 1.0f, 0.7f } }, { 0.5f, { 1.0f, 1.0f, 1.0f, 1.0f } }, { 1.0f, { 1.0f, 1.0f, 1.0f, 0.7f } } };
					c.DissolveCurve.clear(); c.Dissolve = 0.0f;
					c.Color = { 1.0f, 0.9f, 0.55f, 1.0f }; c.Intensity = 3.0f; c.Blend = ParticleBlend::Additive;
					c.EdgeFade = 0.5f; c.Rim = 1.5f; c.Tiling = { 4.0f, 1.0f }; c.Scroll = { 0.0f, 0.5f };
					c.Distortion = 0.0f;
				} },
				{ "Portal", [](EffectShapeComponent& c)
				{
					c.Shape = EffectShapeType::Ring; c.Radius = 1.5f; c.InnerRadius = 0.0f; c.Arc = 360.0f;
					c.Loop = true; c.Duration = 3.0f; c.SpinSpeed = -90.0f;
					c.SizeCurve.clear(); c.ColorGradient.clear();
					c.DissolveCurve.clear(); c.Dissolve = 0.3f; c.DissolveEdgeWidth = 0.08f; c.DissolveEdgeColor = { 1.0f, 0.4f, 1.0f, 1.0f };
					c.DissolveScale = 3.0f;
					c.Color = { 0.4f, 0.2f, 1.0f, 1.0f }; c.Intensity = 2.0f; c.Blend = ParticleBlend::Additive;
					c.EdgeFade = 0.15f; c.Rim = 0.0f; c.Scroll = { 0.0f, -0.3f };
					c.Distortion = 0.15f; c.DistortionScale = 2.0f; c.DistortionSpeed = -0.5f;
				} },
				{ "Burn Away", [](EffectShapeComponent& c)
				{
					c.Loop = false; c.Duration = 1.5f;
					c.DissolveCurve = { { 0.0f, 0.0f }, { 0.2f, 0.0f }, { 1.0f, 1.0f } };
					c.DissolveEdgeWidth = 0.08f; c.DissolveEdgeColor = { 1.0f, 0.55f, 0.15f, 1.0f };
				} },
			};
			return s_Presets;
		}

		// Draws one component section when the entity has it. 'draw' receives the component.
		// Each section is a card (design F, redesign step 5). 'meta' notes something at the header's right,
		// with a dot in 'metaColor' when that isn't 0.
		template<typename T, typename DrawFunction>
		void DrawComponent(EditorLayer& editor, Entity entity, const char* icon, const char* name, DrawFunction draw, bool canRemove = true,
			const char* meta = nullptr, ImU32 metaColor = 0)
		{
			if (!entity.HasComponent<T>())
				return;

			bool remove = false;
			bool reset = false;
			UI::BeginComponentCard();
			const bool open = UI::ComponentHeader(icon, name, canRemove, remove, reset, meta, metaColor);
			if (open)
			{
				ImGui::PushID(name);
				draw(entity.GetComponent<T>());
				ImGui::PopID();
				ImGui::Dummy(ImVec2(0.0f, 2.0f * Theme::GetScale()));
			}
			UI::EndComponentCard();

			if (reset)
			{
				if constexpr (std::is_same_v<T, TransformComponent>)
					entity.GetComponent<T>() = TransformComponent();
				else
					entity.GetComponent<T>() = T();
				editor.CommitChange(std::string("Reset ") + name);
			}
			if (remove)
			{
				entity.RemoveComponent<T>();
				// A 2D camera rides on its Camera, so it goes with it.
				if constexpr (std::is_same_v<T, CameraComponent>)
				{
					if (entity.HasComponent<Camera2DComponent>())
						entity.RemoveComponent<Camera2DComponent>();
				}
				editor.CommitChange(std::string("Remove ") + name);
			}
		}

		// 'entity' is the script's own entity: an entity field picks from its scene, and never picks it.
		bool DrawFieldValue(const char* name, ScriptFieldValue& value, Entity entity)
		{
			return std::visit([name, entity](auto& v) -> bool
			{
				using V = std::decay_t<decltype(v)>;
				if constexpr (std::is_same_v<V, bool>)
					return UI::Property(name, v);
				else if constexpr (std::is_same_v<V, int64_t>)
				{
					int intValue = static_cast<int>(v);
					const bool changed = UI::Property(name, intValue);
					v = intValue;
					return changed;
				}
				else if constexpr (std::is_same_v<V, double>)
				{
					float floatValue = static_cast<float>(v);
					const bool changed = UI::Property(name, floatValue, 0.05f, 0.0f, 0.0f, "%.3f");
					v = floatValue;
					return changed;
				}
				else if constexpr (std::is_same_v<V, std::string>)
					return UI::Property(name, v);
				else if constexpr (std::is_same_v<V, glm::vec2>)
					return UI::PropertyVec2(name, v);
				else if constexpr (std::is_same_v<V, glm::vec3>)
					return UI::PropertyVec3(name, v);
				else if constexpr (std::is_same_v<V, ScriptFieldEntity>)
					return UI::PropertyEntity(name, v.ID, *entity.GetScene(), entity, "The entity the script reads in this setting; None leaves it empty");
				else
					return UI::PropertyColor(name, v);
			}, value);
		}

	}

	const ScriptClassInfo* InspectorPanel::GetScriptInfo(const std::string& scriptPath, const std::string& className)
	{
		const std::string key = scriptPath + "|" + className;
		std::error_code error;
		const auto writeTime = std::filesystem::last_write_time(AssetManager::GetAbsolutePath(scriptPath), error);
		if (error)
			return nullptr;

		CachedScriptInfo& cached = m_ScriptInfoCache[key];
		if (cached.WriteTime != writeTime || (!cached.Valid && cached.Error.empty()))
		{
			cached.WriteTime = writeTime;
			cached.Valid = ScriptEngine::GetClassInfo(scriptPath, className, cached.Info);
			cached.Error = cached.Valid ? std::string() : ScriptEngine::GetLastError();
		}
		return cached.Valid ? &cached.Info : nullptr;
	}

	const std::vector<std::string>& InspectorPanel::GetScriptPreview(const std::string& scriptPath)
	{
		constexpr size_t c_PreviewLines = 5;
		CachedScriptPreview& cached = m_ScriptPreviewCache[scriptPath];
		std::error_code error;
		const std::filesystem::path path = AssetManager::GetAbsolutePath(scriptPath);
		const auto writeTime = std::filesystem::last_write_time(path, error);
		if (error)
		{
			cached = {};
			return cached.Lines;
		}
		if (cached.Read && cached.WriteTime == writeTime)
			return cached.Lines;

		cached.WriteTime = writeTime;
		cached.Read = true;
		cached.Lines.clear();
		std::ifstream file(path);
		std::string line;
		bool started = false;
		while (cached.Lines.size() < c_PreviewLines && std::getline(file, line))
		{
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			// Starts at the first line of code, past the comments at the top; blank lines are left out so
			// the card shows as much code as it can.
			const size_t first = line.find_first_not_of(" \t");
			if (first == std::string::npos || (!started && line[first] == '#'))
				continue;
			started = true;
			std::string shown;
			for (char c : line)
				shown += c == '\t' ? std::string("  ") : std::string(1, c);
			cached.Lines.push_back(std::move(shown));
		}
		return cached.Lines;
	}

	void InspectorPanel::FlushMaterialSave()
	{
		if (m_PendingMaterialSave && !AssetManager::SaveMaterial(m_PendingMaterialSave, m_PendingMaterialPath))
			BW_ERROR("Could not save the material '{}'", m_PendingMaterialPath);
		m_PendingMaterialSave.reset();
		m_PendingMaterialPath.clear();
	}

	void InspectorPanel::OnImGuiRender(bool* open)
	{
		// Material files are saved as soon as the user lets go of the widget, like other asset changes.
		if (m_PendingMaterialSave && !ImGui::IsAnyItemActive())
			FlushMaterialSave();
		if (m_PendingTileSetSave && !ImGui::IsAnyItemActive())
			FlushTileSetSave();
		m_SpriteFramesEditor.SaveWhenIdle();
		m_UIThemeEditor.SaveWhenIdle();

		if (!UI::BeginPanel("Inspector", open))
		{
			ImGui::End();
			return;
		}

		Entity entity = m_Editor.GetPrimarySelection();
		// A copy: the editors below may change the Content panel's selection.
		const std::string asset = m_Editor.m_ContentBrowserPanel->GetSelectedAsset();
		const AssetType assetType = AssetManager::GetAssetType(asset);
		// Every entity and asset gets its own widget IDs. With shared ones, a field still being typed in when
		// the selection changed carried its text over: the next entity got the last one's name or text.
		if (entity)
		{
			const std::string id = std::to_string(static_cast<uint64_t>(entity.GetUUID()));
			ImGui::PushID(id.c_str());
			DrawEntity(entity);
			ImGui::PopID();
		}
		else
		{
			ImGui::PushID(asset.c_str());
			DrawAsset(asset, assetType);
			ImGui::PopID();
		}

		ImGui::End();
	}

	void InspectorPanel::DrawAsset(const std::string& asset, AssetType assetType)
	{
		if (assetType == AssetType::Material)
		{
			ImGui::PushFont(Theme::GetFonts().SemiBold, 0.0f);
			ImGui::Text(ICON_PALETTE "  %s", asset.c_str());
			ImGui::PopFont();
			ImGui::Separator();
			if (Ref<Material> material = AssetManager::GetMaterial(asset))
				DrawMaterialEditor(material, asset);
		}
		else if (assetType == AssetType::TileSet)
		{
			ImGui::PushFont(Theme::GetFonts().SemiBold, 0.0f);
			ImGui::Text(ICON_BRICK_WALL "  %s", asset.c_str());
			ImGui::PopFont();
			ImGui::Separator();
			if (Ref<TileSet> tileSet = AssetManager::GetTileSet(asset))
				DrawTileSetEditor(tileSet, asset);
			else
				UI::TextMuted("This tileset could not be read: see the Console.");
		}
		else if (assetType == AssetType::SpriteFrames)
		{
			ImGui::PushFont(Theme::GetFonts().SemiBold, 0.0f);
			ImGui::Text(ICON_FILM "  %s", asset.c_str());
			ImGui::PopFont();
			ImGui::Separator();
			if (Ref<SpriteFrames> frames = AssetManager::GetSpriteFrames(asset))
				m_SpriteFramesEditor.Draw(frames, asset);
			else
				UI::TextMuted("These sprite frames could not be read: see the Console.");
		}
		else if (assetType == AssetType::Theme)
		{
			ImGui::PushFont(Theme::GetFonts().SemiBold, 0.0f);
			ImGui::Text(ICON_PALETTE "  %s", asset.c_str());
			ImGui::PopFont();
			ImGui::Separator();
			m_UIThemeEditor.Draw(asset);
		}
		else
		{
			UI::CenteredText("Select an entity to see its components.");
		}
	}

	void InspectorPanel::DrawEntity(Entity entity)
	{
		const float scale = Theme::GetScale();

		// Header (design F): the entity's icon on a tile, its name, and what it is.
		{
			const float tile = std::round(38.0f * scale);
			const ImVec2 at = ImGui::GetCursorScreenPos();
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			drawList->AddRectFilled(at, ImVec2(at.x + tile, at.y + tile), Theme::PanelRaised, 10.0f * scale);
			ImFont* iconFont = Theme::GetFonts().Regular;
			const float iconSize = std::round(20.0f * scale);
			const char* icon = EntityIcon(entity);
			const ImVec2 iconExtent = iconFont->CalcTextSizeA(iconSize, FLT_MAX, 0.0f, icon);
			drawList->AddText(iconFont, iconSize, ImVec2(at.x + (tile - iconExtent.x) * 0.5f, at.y + (tile - iconExtent.y) * 0.5f),
				EntityIconColor(entity), icon);
			ImGui::Dummy(ImVec2(tile, tile));
			ImGui::SameLine(0.0f, std::round(10.0f * scale));

			ImGui::BeginGroup();
			// The name, edited in place: large and without a field until it's clicked. The Active switch
			// sits at the end of its line.
			const float switchWidth = std::round(std::round(ImGui::GetFrameHeight() * 0.63f) * 1.76f);	// UI::ToggleSwitch's width
			std::string name = entity.GetName();
			ImGui::PushFont(Theme::GetFonts().Bold, std::round(20.0f * scale));
			ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2.0f * scale, 0.0f));
			ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - switchWidth - 8.0f * scale, 40.0f * scale));
			if (ImGui::InputText("##Name", &name) && !name.empty())
				entity.SetName(name);
			ImGui::SetItemTooltip("The entity's name: click to rename it");
			ImGui::PopStyleVar();
			ImGui::PopStyleColor();
			ImGui::PopFont();
			ImGui::SameLine(0.0f, 8.0f * scale);
			bool active = entity.GetComponent<TagComponent>().Active;
			if (UI::ToggleSwitch("##Active", active,
				"Active: off leaves this entity and everything under it out of the view and the game. Nothing of "
				"theirs draws, collides, sounds or updates, and their scripts wait until it's turned on again."))
				entity.GetScene()->SetActive(entity, active);

			// What it is: its tags and how many components it has.
			size_t components = 0;
			for (const Scripting::ComponentInfo& info : Scripting::GetComponentInfos())
				components += info.Has(entity) ? 1 : 0;
			const auto& tags = entity.GetComponent<TagComponent>().Tags;
			std::string summary;
			for (const std::string& tag : tags)
				summary += (summary.empty() ? "" : ", ") + tag;
			summary += (summary.empty() ? "" : "  ·  ") + std::to_string(components) + (components == 1 ? " component" : " components");
			if (!entity.GetComponent<TagComponent>().Active)
				summary += "  ·  Off";
			else if (!entity.GetScene()->IsActiveInHierarchy(entity))
				summary += "  ·  Off with its parent";
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 2.0f * scale);
			UI::TextMuted(summary.c_str());
			ImGui::EndGroup();
		}
		ImGui::Spacing();

		ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
		ImGui::TextDisabled("ID %llu", static_cast<unsigned long long>(static_cast<uint64_t>(entity.GetUUID())));
		UI::ToggleSwitch("##KeepAcrossScenes", entity.GetComponent<TagComponent>().KeepAcrossScenes,
			"This entity and its children stay when the game changes scene (load_scene), keeping their "
			"scripts, physics and sounds. A scene that has it too doesn't add a second copy.");
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted("Keep Across Scenes");
		DrawTags(entity);
		ImGui::PopFont();
		ImGui::Spacing();

		// One components area for every entity, so its scroll and which sections are folded stay as they were
		// when another entity is picked. Inside it, the entity's own ID keeps each entity's fields apart (see
		// OnImGuiRender), since a child window starts its widget IDs afresh.
		ImGui::BeginChild(ImHashStr("InspectorComponents"));
		const std::string entityID = std::to_string(static_cast<uint64_t>(entity.GetUUID()));
		ImGui::PushID(entityID.c_str());
		if (DrawPrefabSection(entity))
		{
			// The copy was made again (or another scene opened): the entity drawn so far is gone.
			ImGui::PopID();
			ImGui::EndChild();
			return;
		}

		DrawComponent<TransformComponent>(m_Editor, entity, ICON_MOVE, "Transform", [&](TransformComponent& c)
		{
			if (UI::BeginPropertyGrid("Transform", 0.21f))
			{
				UI::PropertyVec3("Position", c.Translation, 0.0f, 0.05f, nullptr, "%.2f");
				glm::vec3 rotation = glm::degrees(c.GetRotationEuler());
				if (UI::PropertyVec3("Rotation", rotation, 0.0f, 0.25f, nullptr, "%.1f°"))
					c.SetRotationEuler(glm::radians(rotation));
				UI::PropertyScale("Scale", c.Scale, m_Editor.GetSettings().UniformScale);
				UI::EndPropertyGrid();
			}
		}, false, [&]
		{
			// A child's transform is relative to its parent.
			const auto* relationship = entity.TryGetComponent<RelationshipComponent>();
			return relationship && relationship->Parent ? "Local" : nullptr;
		}());

		DrawComponent<MeshRendererComponent>(m_Editor, entity, ICON_BOX, "Mesh Renderer", [&](MeshRendererComponent& c) { DrawMeshRenderer(entity, c); });

		DrawComponent<MeshInstancesComponent>(m_Editor, entity, ICON_BOXES, "Mesh Instances", [&](MeshInstancesComponent& c) { DrawMeshInstances(c); });
		DrawComponent<TerrainComponent>(m_Editor, entity, ICON_MAP, "Terrain", [&](TerrainComponent& c) { DrawTerrain(entity, c); });
		DrawComponent<VoxelTerrainComponent>(m_Editor, entity, ICON_BRICK_WALL, "Voxel Terrain", [&](VoxelTerrainComponent& c) { DrawVoxelTerrain(entity, c); });
		DrawComponent<AnimatorComponent>(m_Editor, entity, ICON_PERSON_STANDING, "Animator", [&](AnimatorComponent& c) { DrawAnimator(entity, c); });

		DrawComponent<TimelineComponent>(m_Editor, entity, ICON_CHART_GANTT, "Timeline", [&](TimelineComponent& c)
		{
			const Ref<Timeline> timeline = c.TimelinePath.empty() ? nullptr : AssetManager::GetTimeline(c.TimelinePath);
			if (UI::BeginPropertyGrid("Timeline"))
			{
				UI::PropertyAsset("Timeline", c.TimelinePath, AssetType::Timeline,
					"The keyframed animation (.btimeline) it plays on this entity and the entities under it. Make one with the Content panel's + > Timeline");
				UI::Property("Play On Start", c.PlayOnStart, "Off: it waits at its start until a script plays it");
				UI::Property("Speed", c.Speed, 0.01f, 0.0f, TimelineComponent::MaxSpeed, "%.2fx", "Times as fast, 0 to 10");
				if (timeline)
				{
					const std::string summary = fmt::format("{:.2f} s, {} track{}{}", timeline->GetLength(), timeline->GetTracks().size(),
						timeline->GetTracks().size() == 1 ? "" : "s", timeline->IsLooping() ? ", loops" : "");
					UI::PropertyText("Length", summary.c_str());
				}
				UI::EndPropertyGrid();
			}
			if (timeline && ImGui::Button(ICON_CHART_GANTT "  Edit Timeline", ImVec2(-1.0f, 0.0f)))
				m_Editor.SetWorkspace(Workspace::Animation);
			if (ImGui::IsItemHovered())
				UI::Tooltip("Opens the Animation workspace: its tracks and keys, previewed on the scene");
		});

		DrawComponent<EffectComponent>(m_Editor, entity, ICON_SPARKLES, "Effect", [&](EffectComponent& c)
		{
			if (UI::BeginPropertyGrid("Effect"))
			{
				UI::PropertyAsset("Effect", c.EffectPath, AssetType::Effect,
					"The effect (.beffect) it plays here. Make one with the Content panel's + > Effect, and double-click it to edit its layers");
				UI::Property("Play On Start", c.PlayOnStart, "Off: it waits until a script plays it");
				UI::Property("Looping", c.Looping, "Plays again from the start each time it reaches its end");
				if (c.RuntimeEffect)
				{
					const std::string time = fmt::format("{:.2f} of {:.2f} s{}", c.RuntimeTime, c.RuntimeEffect->GetLength(),
						c.RuntimePlaying ? "" : (c.RuntimeFinishing ? ", last particles" : ", stopped"));
					UI::PropertyText("Time", time.c_str());
				}
				UI::EndPropertyGrid();
			}
			if (!c.RuntimeError.empty())
				UI::TextMuted(c.RuntimeError.c_str());
			// It plays in the editor too; Restart plays it from the start.
			if (ImGui::Button(ICON_REFRESH_CW "  Restart"))
				EffectSystem::Play(entity);
			ImGui::SameLine();
			if (ImGui::Button(ICON_SQUARE "  Stop"))
				EffectSystem::Stop(entity, true);
		});

		DrawComponent<EffectLayerComponent>(m_Editor, entity, ICON_CHART_GANTT, "Effect Layer", [&](EffectLayerComponent& c)
		{
			using Limits = EffectLayerComponent;
			if (UI::BeginPropertyGrid("EffectLayer"))
			{
				UI::Property("Start", c.Start, 0.01f, 0.0f, Limits::MaxTime, "%.2f s", "Seconds into the effect this layer comes on");
				UI::Property("Duration", c.Duration, 0.01f, 0.0f, Limits::MaxTime, "%.2f s",
					"Seconds it lasts. 0 lasts to the effect's end. At its end an emitter stops sending (its particles live on) and the rest goes off");
				UI::EndPropertyGrid();
			}
			// Only a layer with a light (on it or under it) has a fade to set.
			bool hasLight = false;
			std::function<void(Entity)> findLight = [&](Entity at)
			{
				hasLight = hasLight || at.HasComponent<PointLightComponent>() || at.HasComponent<SpotLightComponent>();
				for (Entity child : at.GetChildren())
					findLight(child);
			};
			findLight(entity);
			if (hasLight || !c.Fade.empty())
			{
				UI::SectionHeader("Light Fade");
				UI::TextMuted(c.Fade.empty() ? "The light shines steadily while the layer is on." : "The light's brightness over the layer:");
				DrawCurveKeys({ "EffectFade", "Light Fade", "", "When, from 0 (the layer's start) to 1 (its end)" }, c.Fade,
					"The light's brightness then, times its intensity", FadePresets(), 100.0f);
			}
			UI::SectionHeader("Camera Shake");
			if (UI::BeginPropertyGrid("EffectLayerShake"))
			{
				UI::Property("Strength", c.ShakeStrength, 0.01f, 0.0f, CameraShake::MaxStrength, "%.2f",
					"A shake of the game camera when the layer starts: 1 moves the view up to 0.15 m. 0 for none");
				if (c.ShakeStrength > 0.0f)
				{
					UI::Property("Length", c.ShakeLength, 0.01f, 0.0f, CameraShake::MaxSeconds, "%.2f s", "Seconds the shake lasts, fading out");
					UI::Property("Radius", c.ShakeRadius, 0.1f, 0.0f, 100000.0f, "%.1f m",
						"Meters from the layer where the shake fades to nothing, for the camera that draws the game. 0 is felt everywhere");
				}
				UI::EndPropertyGrid();
			}
			EffectSystem::Clamp(c);
		});

		DrawComponent<NavAgentComponent>(m_Editor, entity, ICON_FOOTPRINTS, "Nav Agent", [&](NavAgentComponent& c)
		{
			if (UI::BeginPropertyGrid("NavAgent"))
			{
				UI::Property("Speed", c.Speed, 0.05f, 0.0f, NavAgentComponent::MaxSpeed, "%.2f", "Top speed, meters per second");
				UI::Property("Acceleration", c.Acceleration, 0.1f, NavAgentComponent::MinAcceleration, NavAgentComponent::MaxAcceleration, "%.2f",
					"How fast it speeds up and slows down, meters per second per second");
				UI::Property("Radius", c.Radius, 0.01f, NavAgentComponent::MinRadius, NavAgentComponent::MaxRadius, "%.2f", "Meters it keeps from other agents");
				UI::Property("Height", c.Height, 0.01f, NavAgentComponent::MinHeight, NavAgentComponent::MaxHeight, "%.2f");
				UI::Property("Base Offset", c.BaseOffset, 0.01f, -NavAgentComponent::MaxBaseOffset, NavAgentComponent::MaxBaseOffset, "%.2f",
					"How far the entity's origin is above the ground (half a capsule's height, say)");
				UI::Property("Stopping Distance", c.StoppingDistance, 0.01f, NavAgentComponent::MinStoppingDistance, NavAgentComponent::MaxStoppingDistance, "%.2f",
					"It arrives this close to its destination, meters");
				UI::Property("Turn Speed", c.TurnSpeed, 1.0f, 0.0f, NavAgentComponent::MaxTurnSpeed, "%.0f",
					"Degrees per second it turns to face where it walks; 0 keeps it facing as it is");
				UI::Property("Avoid Others", c.AvoidOthers, "Steers around other agents");
				c.Clamp();
				UI::EndPropertyGrid();
			}
			const RigidBodyComponent* body = entity.TryGetComponent<RigidBodyComponent>();
			const char* warning = nullptr;
			if (body && body->Type == RigidBodyType::Dynamic)
				warning = "Physics moves a dynamic body, so this agent can't: make the Rigid Body Kinematic, or remove it.";
			else if (!entity.GetScene()->GetNavMesh())
				warning = "This scene has no navmesh yet: bake one in Scene Settings > Navigation.";
			if (warning)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
				ImGui::TextWrapped(ICON_TRIANGLE_ALERT "  %s", warning);
				ImGui::PopStyleColor();
			}
		});

		DrawComponent<NavLinkComponent>(m_Editor, entity, ICON_LINK, "Nav Link", [&](NavLinkComponent& c)
		{
			if (UI::BeginPropertyGrid("NavLink"))
			{
				UI::PropertyVec3("End", c.End, 0.0f, 0.05f, "Where it ends, in the entity's own space; it starts at the entity. Both ends go on the "
					"ground, within half a meter (past the agents' radius) of the navmesh, at most 32 m apart");
				const char* kinds[] = { "Jump", "Climb" };
				int kind = static_cast<int>(c.Kind);
				if (UI::PropertyCombo("Kind", kind, kinds, 2, "Jump: agents cross in an arc through the air. Climb: straight up or down at the "
					"lower end (a ladder), then across"))
					c.Kind = static_cast<NavLinkKind>(kind);
				UI::Property("Two Way", c.TwoWay, "Agents also cross from the end back to the start");
				c.Clamp();
				UI::EndPropertyGrid();
			}
			ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
			ImGui::TextWrapped("Agents use it once the navigation is baked again (Scene Settings > Navigation).");
			ImGui::PopStyleColor();
		});

		DrawComponent<BoneAttachmentComponent>(m_Editor, entity, ICON_PAPERCLIP, "Bone Attachment", [&](BoneAttachmentComponent& c)
		{
			// The parent's bones to pick from, when its Mesh Renderer draws a skinned model.
			std::vector<std::string> bones;
			Entity parent = entity.GetParent();
			if (const MeshRendererComponent* meshRenderer = parent ? parent.TryGetComponent<MeshRendererComponent>() : nullptr;
				meshRenderer && meshRenderer->RuntimeMesh && meshRenderer->RuntimeMesh->GetSkin())
			{
				for (const Joint& joint : meshRenderer->RuntimeMesh->GetSkin()->Rig->GetJoints())
					bones.push_back(joint.Name);
			}
			if (UI::BeginPropertyGrid("BoneAttachment"))
			{
				const char* tooltip = "The bone of the parent's model this entity rides on. Its own Position, Rotation and Scale are its place on the bone";
				if (!bones.empty())
				{
					// The bone kept in the file stays listed, though the model has no such bone now.
					std::vector<const char*> items { "(none)" };
					int selected = 0;
					for (const std::string& bone : bones)
					{
						if (bone == c.Bone)
							selected = static_cast<int>(items.size());
						items.push_back(bone.c_str());
					}
					if (selected == 0 && !c.Bone.empty())
					{
						selected = static_cast<int>(items.size());
						items.push_back(c.Bone.c_str());
					}
					if (UI::PropertyCombo("Bone", selected, items.data(), static_cast<int>(items.size()), tooltip))
						c.Bone = selected == 0 ? std::string() : std::string(items[static_cast<size_t>(selected)]);
				}
				else
					UI::Property("Bone", c.Bone, tooltip);
				UI::EndPropertyGrid();
			}
			if (bones.empty())
				UI::TextMutedWrapped("Make this entity a child of one whose Mesh Renderer draws a skinned model, then pick one of its bones.");
			else if (!c.Bone.empty() && std::find(bones.begin(), bones.end(), c.Bone) == bones.end())
				UI::TextMutedWrapped("The parent's model has no bone by this name, so the entity sits under the parent as usual.");
		});

		DrawComponent<CameraComponent>(m_Editor, entity, ICON_CAMERA, "Camera", [&](CameraComponent& c)
		{
			if (UI::BeginPropertyGrid("Camera"))
			{
				if (entity.HasComponent<Camera2DComponent>())
				{
					// A 2D camera is always orthographic, looking down -Z.
					UI::Property("Size", c.OrthographicSize, 0.1f, 0.01f, 10000.0f, "%.2f", "Visible height in world units at zoom 1");
					UI::Property("Depth", c.FarClip, 1.0f, 1.0f, 100000.0f, "%.1f", "How far it sees, half in front of its Z and half behind");
				}
				else
				{
					const char* projections[] = { "Perspective", "Orthographic" };
					int projection = static_cast<int>(c.Projection);
					if (UI::PropertyCombo("Projection", projection, projections, 2))
						c.Projection = static_cast<ProjectionType>(projection);
					if (c.Projection == ProjectionType::Perspective)
						UI::PropertyAngle("Field of View", c.FieldOfView, 1.0f, 179.0f, "Vertical field of view");
					else
						UI::Property("Size", c.OrthographicSize, 0.1f, 0.01f, 10000.0f, "%.2f", "Visible height in world units");
					UI::Property("Near Clip", c.NearClip, 0.01f, 0.001f, 100.0f);
					UI::Property("Far Clip", c.FarClip, 1.0f, 1.0f, 100000.0f, "%.1f");
				}
				UI::Property("Primary", c.Primary, "The primary camera renders the game");
				UI::Property("Draws Into", c.TargetTexture,
					"The name of a texture a script made (Texture(\"Minimap\", 256, 256)). During play this camera draws its view into it "
					"every frame, for a minimap, a screen or a mirror, and never into the game's view");
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<Camera2DComponent>(m_Editor, entity, ICON_SCAN, "Camera 2D", [&](Camera2DComponent& c)
		{
			if (UI::BeginPropertyGrid("Camera2D"))
			{
				UI::Property("Zoom", c.Zoom, 0.01f, 0.01f, 100.0f, "%.2f", "Above 1 is closer: the view is the Camera's Size / Zoom high");
				UI::Property("Pixel Perfect", c.PixelPerfect,
					"Each sprite pixel covers a whole number of screen pixels and the camera moves in whole pixels, so pixel art stays sharp");
				if (c.PixelPerfect)
					UI::Property("Pixels Per Unit", c.PixelsPerUnit, 1.0f, 1.0f, 10000.0f, "%.0f", "Use the same value as your pixel-art sprites");
				UI::PropertyEntity("Follow", c.Follow, *entity.GetScene(), entity, "During play the camera moves to this entity on X and Y");
				if (c.Follow)
				{
					UI::PropertyVec2("Follow Offset", c.FollowOffset, 0.05f, "Added to the followed entity's position");
					UI::Property("Smoothing", c.FollowSmoothing, 0.01f, 0.0f, 10.0f, "%.2f s",
						"Seconds to close about two thirds of the gap; 0 sticks to the entity");
				}
				UI::Property("Use Limits", c.UseLimits, "Keeps the view inside a rectangle of the world");
				if (c.UseLimits)
				{
					UI::PropertyVec2("Limit Min", c.LimitMin, 0.1f, "The rectangle's bottom-left corner (world X and Y)");
					UI::PropertyVec2("Limit Max", c.LimitMax, 0.1f, "The rectangle's top-right corner (world X and Y)");
				}
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<ScreenEffectsComponent>(m_Editor, entity, ICON_APERTURE, "Screen Effects", [&](ScreenEffectsComponent& c)
		{
			if (!entity.HasComponent<CameraComponent>())
				UI::TextMutedWrapped("Screen effects run over what a camera draws: add a Camera to this entity.");
			std::optional<size_t> remove, moveUp, moveDown;
			for (size_t index = 0; index < c.Effects.size(); index++)
			{
				ScreenEffect& effect = c.Effects[index];
				ImGui::PushID(static_cast<int>(index));
				ImGui::SeparatorText(("Effect " + std::to_string(index + 1)).c_str());
				if (UI::BeginPropertyGrid("ScreenEffect"))
				{
					UI::Property("Enabled", effect.Enabled, "Off: the effect is skipped, keeping its shader and settings");
					if (UI::PropertyAsset("Shader", effect.Parameters.ShaderPath, AssetType::Shader,
						"A screen shader (.bshader with shader_type screen) whose fragment() changes each pixel of what the camera drew; "
						"see docs/Shaders.md. Its settings show below. Create one in the Content panel: Create > Shader"))
					{
						effect.Parameters.SetShader(AssetManager::GetShader(effect.Parameters.ShaderPath));
						m_Editor.CommitChange("Set screen effect shader");
					}
					UI::EndPropertyGrid();
				}
				DrawShaderParameters(effect.Parameters, "every screen effect that uses it");
				const float buttonWidth = (ImGui::GetContentRegionAvail().x - 2.0f * ImGui::GetStyle().ItemSpacing.x) / 3.0f;
				ImGui::BeginDisabled(index == 0);
				if (ImGui::Button(ICON_ARROW_UP "  Up", ImVec2(buttonWidth, 0.0f)))
					moveUp = index;
				ImGui::EndDisabled();
				UI::Tooltip("Run this effect before the one above it");
				ImGui::SameLine();
				ImGui::BeginDisabled(index + 1 == c.Effects.size());
				if (ImGui::Button(ICON_ARROW_DOWN "  Down", ImVec2(buttonWidth, 0.0f)))
					moveDown = index;
				ImGui::EndDisabled();
				UI::Tooltip("Run this effect after the one below it");
				ImGui::SameLine();
				if (ImGui::Button(ICON_TRASH_2 "  Remove", ImVec2(buttonWidth, 0.0f)))
					remove = index;
				ImGui::PopID();
			}
			if (moveUp)
			{
				std::swap(c.Effects[*moveUp], c.Effects[*moveUp - 1]);
				m_Editor.CommitChange("Move screen effect up");
			}
			else if (moveDown)
			{
				std::swap(c.Effects[*moveDown], c.Effects[*moveDown + 1]);
				m_Editor.CommitChange("Move screen effect down");
			}
			else if (remove)
			{
				c.Effects.erase(c.Effects.begin() + static_cast<std::ptrdiff_t>(*remove));
				m_Editor.CommitChange("Remove screen effect");
			}
			ImGui::BeginDisabled(c.Effects.size() >= ScreenEffectsComponent::MaxEffects);
			if (ImGui::Button(ICON_PLUS "  Add Effect", ImVec2(-FLT_MIN, 0.0f)))
			{
				c.Effects.emplace_back();
				m_Editor.CommitChange("Add screen effect");
			}
			ImGui::EndDisabled();
			UI::Tooltip("Effects run from the first to the last, each over what the ones before it made");
		});

		DrawComponent<SpriteRendererComponent>(m_Editor, entity, ICON_IMAGE, "Sprite Renderer", [&](SpriteRendererComponent& c)
		{
			if (UI::BeginPropertyGrid("SpriteRenderer"))
			{
				UI::PropertyAsset("Texture", c.TexturePath, AssetType::Texture, "The image; empty draws a plain square of Color");
				UI::PropertyColor("Color", c.Color, false, "Multiplies the image; alpha is its opacity");
				const char* modes[] = { "Simple", "Sliced" };
				int mode = static_cast<int>(c.DrawMode);
				if (UI::PropertyCombo("Draw Mode", mode, modes, 2, "Sliced: the border keeps its size and the middle stretches (panels, frames)"))
					c.DrawMode = static_cast<SpriteDrawMode>(mode);
				if (c.DrawMode == SpriteDrawMode::Sliced)
				{
					UI::PropertyVec2("Size", c.Size, 0.05f, "Width and height in world units");
					UI::PropertyVec4("Border", c.Border, 1.0f, "Pixels of the image kept at their size: left, top, right, bottom");
				}
				UI::PropertyVec4("Region", c.Region, 1.0f, "Part of the image in pixels from its top-left: x, y, width, height (0 width shows it all)");
				UI::PropertyVec2("Pivot", c.Pivot, 0.01f, "The point at the entity's position: 0,0 bottom-left, 1,1 top-right");
				UI::Property("Pixels Per Unit", c.PixelsPerUnit, 1.0f, 0.01f, 10000.0f, "%.1f", "Image pixels in one world unit");
				UI::Property("Flip X", c.FlipX);
				UI::Property("Flip Y", c.FlipY);
				const char* filters[] = { "Linear", "Nearest" };
				int filter = static_cast<int>(c.Filter);
				if (UI::PropertyCombo("Filter", filter, filters, 2, "Nearest keeps pixel art sharp"))
					c.Filter = static_cast<TextureFilter>(filter);
				UI::Property("Sorting Layer", c.SortingLayer, -1000, 1000, "Higher layers are drawn over lower ones");
				UI::Property("Order In Layer", c.OrderInLayer, -32768, 32767, "In one layer, higher orders are drawn over lower ones");
				UI::Property("Visible", c.Visible);
				if (UI::PropertyAsset("Shader", c.Shader.ShaderPath, AssetType::Shader,
					"A sprite shader (.bshader with shader_type sprite): its vertex() moves the corners and its fragment() changes "
					"each pixel's color; see docs/Shaders.md. Its settings show below. Create one in the Content panel: Create > Shader"))
				{
					c.Shader.SetShader(AssetManager::GetShader(c.Shader.ShaderPath));
					m_Editor.CommitChange("Set sprite shader");
				}
				c.Region = glm::max(c.Region, glm::vec4(0.0f));
				c.Border = glm::max(c.Border, glm::vec4(0.0f));
				c.Size = glm::max(c.Size, glm::vec2(0.0f));
				UI::EndPropertyGrid();
			}
			DrawShaderParameters(c.Shader, "every sprite that uses it");
			// The region (and a sliced sprite's border), picked on the image.
			const char* label = m_ShowSpriteRegion ? ICON_CROP "  Hide Region Picker" : ICON_CROP "  Pick Region";
			if (ImGui::Button(label, ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
				m_ShowSpriteRegion = !m_ShowSpriteRegion;
			ImGui::SetItemTooltip("Choose the part of the image the sprite shows: a cell of a sprite sheet, a block of cells or any "
				"rectangle%s", c.DrawMode == SpriteDrawMode::Sliced ? ", and drag the border that keeps its size" : "");
			if (m_ShowSpriteRegion)
			{
				if (entity.HasComponent<SpriteAnimatorComponent>())
					UI::TextMutedWrapped("While its Sprite Animator has a frame to show, the frame is drawn instead of this region.");
				m_SpriteRegionEditor.Draw(c, entity.GetUUID());
			}
		});

		DrawComponent<SpriteAnimatorComponent>(m_Editor, entity, ICON_FILM, "Sprite Animator", [&](SpriteAnimatorComponent& c)
		{
			DrawSpriteAnimator(entity, c);
		});

		DrawComponent<TileMapComponent>(m_Editor, entity, ICON_BRICK_WALL, "Tile Map", [&](TileMapComponent& c)
		{
			if (UI::BeginPropertyGrid("TileMap"))
			{
				UI::PropertyAsset("Tileset", c.TileSetPath, AssetType::TileSet,
					"The tileset (.btileset) its tiles come from. Make one with the Content panel's + > TileSet, or right-click an image > Create TileSet");
				if (UI::PropertyVec2("Cell Size", c.CellSize, 0.05f, "Width and height of a cell in world units, before the entity's scale"))
					c.CellSize = TileMapSystem::GetCellSize(c);
				UI::PropertyColor("Color", c.Color, false, "Multiplies every tile; alpha is their opacity");
				UI::Property("Sorting Layer", c.SortingLayer, -1000, 1000, "Like a sprite's: higher layers are drawn over lower ones");
				UI::Property("Order In Layer", c.OrderInLayer, -32768, 32767, "In one layer, higher orders are drawn over lower ones");
				UI::Property("Visible", c.Visible);
				UI::Property("Collision", c.Collision,
					"Its tileset's solid tiles collide with 2D bodies: as a static body, or as this entity's Rigid Body 2D when it has one");
				const std::string count = std::to_string(c.Cells.Count());
				UI::PropertyText("Painted Cells", count.c_str());
				UI::EndPropertyGrid();
			}
			const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
			if (ImGui::Button(ICON_PAINTBRUSH "  Paint", ImVec2(half, 0.0f)))
			{
				m_Editor.m_ShowTilePalette = true;
				m_Editor.m_TilePalettePanel->SetTool(TileTool::Paint);
				ImGui::SetWindowFocus(TilePalettePanel::WindowName);
			}
			ImGui::SetItemTooltip("Shows the Tile Palette with the Paint tool: choose a tile, then click or drag in the viewport");
			ImGui::SameLine();
			ImGui::BeginDisabled(c.Cells.IsEmpty() || m_Editor.GetSceneState() != SceneState::Edit);
			if (ImGui::Button(ICON_TRASH_2 "  Clear", ImVec2(-FLT_MIN, 0.0f)))
			{
				c.Cells.Clear();
				m_Editor.CommitChange("Clear tiles");
			}
			ImGui::EndDisabled();
			ImGui::SetItemTooltip("Empties every cell (Undo brings them back)");
			if (Ref<TileSet> tileSet = c.TileSetPath.empty() ? nullptr : AssetManager::GetTileSet(c.TileSetPath))
			{
				if (ImGui::TreeNodeEx("Tileset Settings", ImGuiTreeNodeFlags_SpanAvailWidth))
				{
					DrawTileSetEditor(tileSet, c.TileSetPath);
					ImGui::TreePop();
				}
			}
		});

		DrawComponent<DirectionalLightComponent>(m_Editor, entity, ICON_SUN, "Directional Light", [](DirectionalLightComponent& c)
		{
			if (UI::BeginPropertyGrid("DirectionalLight"))
			{
				UI::PropertyColor("Color", c.Color);
				UI::Property("Intensity", c.Intensity, 0.02f, 0.0f, 100.0f, "%.2f");
				UI::Property("Cast Shadows", c.CastShadows);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<PointLightComponent>(m_Editor, entity, ICON_LIGHTBULB, "Point Light", [](PointLightComponent& c)
		{
			if (UI::BeginPropertyGrid("PointLight"))
			{
				UI::PropertyColor("Color", c.Color);
				UI::Property("Intensity", c.Intensity, 0.1f, 0.0f, 10000.0f, "%.1f");
				UI::Property("Range", c.Range, 0.05f, 0.01f, 1000.0f, "%.2f");
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<SpotLightComponent>(m_Editor, entity, ICON_FLASHLIGHT, "Spot Light", [](SpotLightComponent& c)
		{
			if (UI::BeginPropertyGrid("SpotLight"))
			{
				UI::PropertyColor("Color", c.Color);
				UI::Property("Intensity", c.Intensity, 0.1f, 0.0f, 10000.0f, "%.1f");
				UI::Property("Range", c.Range, 0.05f, 0.01f, 1000.0f, "%.2f");
				UI::PropertyAngle("Inner Angle", c.InnerAngle, 0.0f, 89.0f);
				UI::PropertyAngle("Outer Angle", c.OuterAngle, 0.1f, 89.0f);
				c.InnerAngle = std::min(c.InnerAngle, c.OuterAngle);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<AreaLightComponent>(m_Editor, entity, ICON_LAMP_CEILING, "Area Light", [](AreaLightComponent& c)
		{
			if (UI::BeginPropertyGrid("AreaLight"))
			{
				static const char* const s_Shapes[] = { "Rectangle", "Disk", "Sphere", "Tube" };
				int shape = static_cast<int>(c.Shape);
				if (UI::PropertyCombo("Shape", shape, s_Shapes, 4,
					"Rectangle: a window, a screen, a ceiling panel. Disk: a round ceiling light. Sphere: a bulb with a size. Tube: a neon or fluorescent tube"))
					c.Shape = static_cast<AreaLightShape>(std::clamp(shape, 0, 3));
				UI::PropertyColor("Color", c.Color);
				UI::Property("Intensity", c.Intensity, 0.1f, 0.0f, 10000.0f, "%.1f",
					"From far away, as bright straight in front of it as a point light of this intensity. A bigger light spreads the same light over more of itself");
				UI::Property("Range", c.Range, 0.05f, 0.01f, 1000.0f, "%.2f m", "Its light fades to nothing at this distance from its center");
				switch (c.Shape)
				{
					case AreaLightShape::Rectangle:
						UI::Property("Width", c.Width, 0.01f, 0.001f, 1000.0f, "%.2f m", "Along the entity's X");
						UI::Property("Height", c.Height, 0.01f, 0.001f, 1000.0f, "%.2f m", "Along the entity's Y");
						break;
					case AreaLightShape::Disk:
					case AreaLightShape::Sphere:
						UI::Property("Radius", c.Radius, 0.005f, 0.001f, 1000.0f, "%.3f m");
						break;
					case AreaLightShape::Tube:
						UI::Property("Length", c.Length, 0.01f, 0.0f, 1000.0f, "%.2f m", "Its straight part, along the entity's X; the rounded ends add a radius each");
						UI::Property("Radius", c.Radius, 0.005f, 0.001f, 1000.0f, "%.3f m");
						break;
				}
				if (c.Shape == AreaLightShape::Rectangle || c.Shape == AreaLightShape::Disk)
					UI::Property("Two Sided", c.TwoSided, "Shines from both faces; otherwise only along the entity's forward (-Z)");
				UI::Property("Cast Shadows", c.CastShadows,
					"Soft shadows that grow softer with the light's size. The four area lights nearest the camera with this on cast them. "
					"A lamp model around the light should have its own Cast Shadows off");
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<GIVolumeComponent>(m_Editor, entity, ICON_SUN_DIM, "GI Volume", [this, entity](GIVolumeComponent& c)
		{
			if (UI::BeginPropertyGrid("GIVolume"))
			{
				UI::PropertyVec3("Size", c.Size, 10.0f, 0.1f, "Meters along the entity's axes (times its scale): the area its probes light", "%.2f");
				for (int axis = 0; axis < 3; axis++)
					c.Size[axis] = std::clamp(c.Size[axis], 0.1f, 10000.0f);
				UI::Property("Probe Spacing", c.ProbeSpacing, 0.05f, 0.1f, 100.0f, "%.2f m",
					"Closer probes follow the light more closely and take longer to bake. A big box puts them further apart: 64 along each side at most");
				UI::Property("Bounces", c.Bounces, 1u, GIVolumeComponent::c_MaxBounces,
					"Times light bounces off surfaces. More reach deeper into rooms; each takes as long to bake as the first");
				UI::Property("Intensity", c.Intensity, 0.01f, 0.0f, 100.0f, "%.2f", "How strong its bounced light is: 1 is as baked");
				UI::Property("Fade", c.Fade, 0.05f, 0.0f, 100.0f, "%.2f m", "How far outside the box its light reaches as it blends into the sky's; everything inside gets all of it");
				UI::EndPropertyGrid();
			}

			const Scene& scene = *m_Editor.GetEditorScene();
			const LightProbeGrid* grid = scene.GetLightProbes() ? scene.GetLightProbes()->Find(entity.GetUUID()) : nullptr;
			const glm::vec3 extent = glm::abs(glm::vec3(m_Editor.GetEditorScene()->GetWorldTransform(entity) * glm::vec4(c.Size, 0.0f)));
			const glm::uvec3 counts = LightProbeGrid::CountsFor(extent, c.ProbeSpacing);
			ImGui::PushTextWrapPos(0.0f);
			if (!grid)
				UI::TextMuted("Not baked yet: what's inside is lit by the sky as usual.");
			else
			{
				const size_t valid = static_cast<size_t>(std::count(grid->Valid.begin(), grid->Valid.end(), uint8_t(1)));
				const std::string text = "Baked: " + std::to_string(grid->GetProbeCount()) + " probes, " + std::to_string(valid)
					+ " in the open (the rest are inside walls and left out).";
				UI::TextMuted(text.c_str());
				if (grid->BoxToWorld != GetGIVolumeBox(*m_Editor.GetEditorScene(), entity))
					UI::TextMuted("The box has changed since: bake again to light where it is now.");
			}
			const std::string next = "Next bake: " + std::to_string(counts.x) + " x " + std::to_string(counts.y) + " x " + std::to_string(counts.z)
				+ " probes.";
			UI::TextMuted(next.c_str());
			ImGui::PopTextWrapPos();
			if (ImGui::Button(ICON_SUN_DIM "  Bake GI", ImVec2(-FLT_MIN, 0.0f)))
			{
				std::string error;
				if (!m_Editor.StartGIBake(error))
					m_GIBakeMessage = error;
				else
					m_GIBakeMessage.clear();
			}
			UI::Tooltip("Bakes every GI Volume and Reflection Probe in the scene and saves them beside it");
			if (!m_GIBakeMessage.empty())
			{
				ImGui::PushTextWrapPos(0.0f);
				ImGui::TextUnformatted(m_GIBakeMessage.c_str());
				ImGui::PopTextWrapPos();
			}
		});

		DrawComponent<ReflectionProbeComponent>(m_Editor, entity, ICON_APERTURE, "Reflection Probe", [this, entity](ReflectionProbeComponent& c)
		{
			if (UI::BeginPropertyGrid("ReflectionProbe"))
			{
				UI::PropertyVec3("Size", c.Size, 10.0f, 0.1f, "Meters along the entity's axes (times its scale): the area whose surfaces reflect what it sees", "%.2f");
				for (int axis = 0; axis < 3; axis++)
					c.Size[axis] = std::clamp(c.Size[axis], 0.1f, 10000.0f);
				UI::Property("Box Projection", c.BoxProjection,
					"Reflections line up with the box's walls, for a room whose walls are the box's. Off: drawn as if far away, for open spaces");
				UI::Property("Intensity", c.Intensity, 0.01f, 0.0f, 100.0f, "%.2f", "How bright its reflections are: 1 is as baked");
				UI::Property("Fade", c.Fade, 0.05f, 0.0f, 100.0f, "%.2f m", "How far outside the box its reflections reach as they blend into the ones around; everything inside gets all of them");
				UI::EndPropertyGrid();
			}

			const Scene& scene = *m_Editor.GetEditorScene();
			const ReflectionProbeCapture* capture = scene.GetLightProbes() ? scene.GetLightProbes()->FindReflectionProbe(entity.GetUUID()) : nullptr;
			ImGui::PushTextWrapPos(0.0f);
			if (!capture)
				UI::TextMuted("Not baked yet: what's inside reflects the sky as usual.");
			else
			{
				const std::string text = "Baked: " + std::to_string(capture->Size) + " x " + std::to_string(capture->Size) + " pixels a side.";
				UI::TextMuted(text.c_str());
				if (capture->BoxToWorld != GetReflectionProbeBox(*m_Editor.GetEditorScene(), entity))
					UI::TextMuted("The probe has moved or changed size since: bake again to reflect from where it is now.");
			}
			ImGui::PopTextWrapPos();
			if (ImGui::Button(ICON_SUN_DIM "  Bake GI", ImVec2(-FLT_MIN, 0.0f)))
			{
				std::string error;
				if (!m_Editor.StartGIBake(error))
					m_GIBakeMessage = error;
				else
					m_GIBakeMessage.clear();
			}
			UI::Tooltip("Bakes every GI Volume and Reflection Probe in the scene and saves them beside it");
			if (!m_GIBakeMessage.empty())
			{
				ImGui::PushTextWrapPos(0.0f);
				ImGui::TextUnformatted(m_GIBakeMessage.c_str());
				ImGui::PopTextWrapPos();
			}
		});

		DrawComponent<SkyLightComponent>(m_Editor, entity, ICON_CLOUD, "Sky Light", [](SkyLightComponent& c)
		{
			if (UI::BeginPropertyGrid("SkyLight"))
			{
				UI::PropertyAsset("Environment", c.EnvironmentPath, AssetType::Environment,
					"An equirectangular .hdr image (e.g. from polyhaven.com). Empty uses the procedural sky.");
				UI::Property("Intensity", c.Intensity, 0.01f, 0.0f, 20.0f, "%.2f");
				UI::PropertyAngle("Rotation", c.Rotation, -180.0f, 180.0f);
				UI::PropertySlider("Background Blur", c.SkyboxBlur, 0.0f, 6.0f, "%.1f");
				if (c.EnvironmentPath.empty())
				{
					UI::PropertyColor("Zenith", c.Sky.ZenithColor);
					UI::PropertyColor("Horizon", c.Sky.HorizonColor);
					UI::PropertyColor("Ground", c.Sky.GroundColor);
					UI::Property("Sun Glow", c.Sky.SunIntensity, 0.5f, 0.0f, 500.0f, "%.0f");
				}
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<RigidBodyComponent>(m_Editor, entity, ICON_ATOM, "Rigid Body", [](RigidBodyComponent& c)
		{
			if (UI::BeginPropertyGrid("RigidBody"))
			{
				const char* types[] = { "Static", "Dynamic", "Kinematic" };
				int type = static_cast<int>(c.Type);
				if (UI::PropertyCombo("Type", type, types, 3, "Static never moves, Dynamic is simulated, Kinematic is moved by scripts"))
					c.Type = static_cast<RigidBodyType>(type);
				if (c.Type == RigidBodyType::Dynamic)
				{
					UI::Property("Mass", c.Mass, 0.05f, 0.001f, 100000.0f, "%.2f kg");
					UI::Property("Gravity Scale", c.GravityScale, 0.01f, -10.0f, 10.0f, "%.2f");
					UI::Property("Linear Damping", c.LinearDamping, 0.01f, 0.0f, 10.0f, "%.2f");
					UI::Property("Angular Damping", c.AngularDamping, 0.01f, 0.0f, 10.0f, "%.2f");
				}
				UI::PropertySlider("Friction", c.Friction, 0.0f, 2.0f);
				UI::PropertySlider("Bounciness", c.Restitution, 0.0f, 1.0f);
				UI::Property("Is Trigger", c.IsTrigger, "Reports overlaps (on_trigger_enter) without colliding");
				if (c.Type == RigidBodyType::Dynamic)
				{
					UI::Property("Lock Rotation X", c.LockRotationX);
					UI::Property("Lock Rotation Y", c.LockRotationY);
					UI::Property("Lock Rotation Z", c.LockRotationZ);
					UI::Property("Continuous", c.ContinuousCollision, "Prevents fast objects from tunneling through thin colliders");
				}
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<RigidBody2DComponent>(m_Editor, entity, ICON_ATOM, "Rigid Body 2D", [](RigidBody2DComponent& c)
		{
			if (UI::BeginPropertyGrid("RigidBody2D"))
			{
				const char* types[] = { "Static", "Dynamic", "Kinematic" };
				int type = static_cast<int>(c.Type);
				if (UI::PropertyCombo("Type", type, types, 3, "Static never moves, Dynamic is simulated, Kinematic is moved by scripts and pushes dynamic bodies"))
					c.Type = static_cast<RigidBodyType>(type);
				if (c.Type == RigidBodyType::Dynamic)
				{
					UI::Property("Mass", c.Mass, 0.05f, 0.001f, 100000.0f, "%.2f kg");
					UI::Property("Gravity Scale", c.GravityScale, 0.01f, -10.0f, 10.0f, "%.2f", "1 falls normally, 0 floats, below 0 falls up");
					UI::Property("Linear Damping", c.LinearDamping, 0.01f, 0.0f, 10.0f, "%.2f", "Slows its movement, like air");
					UI::Property("Angular Damping", c.AngularDamping, 0.01f, 0.0f, 10.0f, "%.2f", "Slows its turning");
				}
				UI::PropertySlider("Friction", c.Friction, 0.0f, 2.0f);
				UI::PropertySlider("Bounciness", c.Restitution, 0.0f, 1.0f);
				UI::Property("Is Trigger", c.IsTrigger, "Reports overlaps (trigger enter and exit) without colliding");
				if (!c.IsTrigger)
					UI::Property("One Way", c.OneWay, "A one-way platform: bodies land on its top (its up, +Y) and pass through it "
						"from below and the sides");
				if (c.Type == RigidBodyType::Dynamic)
				{
					UI::Property("Fixed Rotation", c.FixedRotation, "Never turns, like a platformer's character");
					UI::Property("Continuous", c.ContinuousCollision, "Keeps fast, small bodies from passing through thin ones");
				}
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<BoxCollider2DComponent>(m_Editor, entity, ICON_SQUARE, "Box Collider 2D", [](BoxCollider2DComponent& c)
		{
			if (UI::BeginPropertyGrid("BoxCollider2D"))
			{
				UI::PropertyVec2("Half Extents", c.HalfExtents, 0.01f, "Half its width and height, in the entity's own units");
				UI::PropertyVec2("Offset", c.Offset, 0.01f, "From the entity's position");
				c.HalfExtents = glm::max(c.HalfExtents, glm::vec2(0.001f));
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<CircleCollider2DComponent>(m_Editor, entity, ICON_CIRCLE, "Circle Collider 2D", [](CircleCollider2DComponent& c)
		{
			if (UI::BeginPropertyGrid("CircleCollider2D"))
			{
				UI::Property("Radius", c.Radius, 0.01f, 0.001f, 100000.0f, "%.3f");
				UI::PropertyVec2("Offset", c.Offset, 0.01f, "From the entity's position");
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<CapsuleCollider2DComponent>(m_Editor, entity, ICON_CIRCLE, "Capsule Collider 2D", [](CapsuleCollider2DComponent& c)
		{
			if (UI::BeginPropertyGrid("CapsuleCollider2D"))
			{
				UI::Property("Radius", c.Radius, 0.01f, 0.001f, 100000.0f, "%.3f");
				UI::Property("Half Height", c.HalfHeight, 0.01f, 0.0f, 100000.0f, "%.3f", "Half the distance between its round ends' middles");
				UI::PropertyVec2("Offset", c.Offset, 0.01f, "From the entity's position");
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<BoxColliderComponent>(m_Editor, entity, ICON_BOX, "Box Collider", [](BoxColliderComponent& c)
		{
			if (UI::BeginPropertyGrid("BoxCollider"))
			{
				UI::PropertyVec3("Half Extents", c.HalfExtents, 0.5f);
				UI::PropertyVec3("Offset", c.Offset);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<SphereColliderComponent>(m_Editor, entity, ICON_CIRCLE, "Sphere Collider", [](SphereColliderComponent& c)
		{
			if (UI::BeginPropertyGrid("SphereCollider"))
			{
				UI::Property("Radius", c.Radius, 0.01f, 0.001f, 10000.0f);
				UI::PropertyVec3("Offset", c.Offset);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<CapsuleColliderComponent>(m_Editor, entity, ICON_CIRCLE, "Capsule Collider", [](CapsuleColliderComponent& c)
		{
			if (UI::BeginPropertyGrid("CapsuleCollider"))
			{
				UI::Property("Radius", c.Radius, 0.01f, 0.001f, 10000.0f);
				UI::Property("Half Height", c.HalfHeight, 0.01f, 0.001f, 10000.0f, "%.3f", "Half the length of the cylinder part");
				UI::PropertyVec3("Offset", c.Offset);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<MeshColliderComponent>(m_Editor, entity, ICON_SHAPES, "Mesh Collider", [](MeshColliderComponent&)
		{
			UI::TextMuted("Uses the Mesh Renderer's triangles. Static bodies only.");
		});

		DrawComponent<CharacterControllerComponent>(m_Editor, entity, ICON_USER, "Character Controller", [entity](CharacterControllerComponent& c)
		{
			if (UI::BeginPropertyGrid("CharacterController"))
			{
				UI::Property("Radius", c.Radius, 0.01f, 0.01f, 100.0f, "%.2f m");
				UI::Property("Height", c.Height, 0.01f, 0.02f, 1000.0f, "%.2f m", "Of the whole capsule, round ends included");
				c.Height = std::max(c.Height, 2.0f * c.Radius);
				UI::PropertyVec3("Offset", c.Offset, 0.0f, 0.05f, "The capsule's middle from the entity's origin. Half the height up puts its feet at the origin");
				UI::Property("Max Slope", c.MaxSlope, 0.5f, 0.0f, 89.0f, "%.0f\xc2\xb0", "Steeper ground can't be walked up, and it slides down");
				UI::Property("Step Height", c.StepHeight, 0.01f, 0.0f, 10.0f, "%.2f m", "How high a stair or curb it steps up onto, and down from without leaving the ground");
				UI::Property("Gravity Scale", c.GravityScale, 0.05f, -100.0f, 100.0f, "%.2f");
				UI::Property("Mass", c.Mass, 1.0f, 0.1f, 100000.0f, "%.0f kg", "How hard it presses on what it stands on");
				UI::Property("Push Strength", c.PushStrength, 5.0f, 0.0f, 1000000.0f, "%.0f N", "How hard it pushes dynamic bodies it walks into; 0 pushes nothing");
				UI::EndPropertyGrid();
			}
			UI::TextMutedWrapped("Scripts set its velocity to walk, and jump(speed) to jump. It never turns: rotate the entity yourself.");
			if (entity.HasComponent<RigidBodyComponent>())
			{
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
				ImGui::TextWrapped(ICON_TRIANGLE_ALERT "  %s", "The Character Controller moves this entity, so its Rigid Body is ignored: remove it.");
				ImGui::PopStyleColor();
			}
		});

		DrawComponent<RagdollComponent>(m_Editor, entity, ICON_PERSON_STANDING, "Ragdoll", [entity](RagdollComponent& c)
		{
			Entity owner = entity;
			const MeshRendererComponent* renderer = owner.TryGetComponent<MeshRendererComponent>();
			const Ref<Mesh> mesh = renderer ? renderer->RuntimeMesh : nullptr;
			const MeshSkin* skin = mesh ? mesh->GetSkin() : nullptr;
			if (!skin || !entity.HasComponent<AnimatorComponent>())
			{
				UI::TextMuted("Needs a rigged model in the Mesh Renderer and an Animator.");
				return;
			}
			if (UI::BeginPropertyGrid("Ragdoll"))
			{
				UI::Property("Active", c.Active, "In the game, physics moves the skeleton: the model falls from the pose it shows, moving\n"
					"as it was. Turned off, it blends back to its animation. Scripts turn it on with ragdoll.active = True");
				UI::Property("Mass", c.Mass, 0.5f, 0.1f, 100000.0f, "%.1f kg", "The whole body's weight, shared by the parts' Mass Share");
				UI::Property("Blend Time", c.BlendTime, 0.01f, 0.0f, 10.0f, "%.2f s", "How long it takes to blend back to the animation when it's turned off");
				UI::Property("Friction", c.Friction, 0.01f, 0.0f, 10.0f, "%.2f");
				UI::Property("Linear Damping", c.LinearDamping, 0.01f, 0.0f, 100.0f, "%.2f", "How fast the parts' movement dies down");
				UI::Property("Angular Damping", c.AngularDamping, 0.01f, 0.0f, 100.0f, "%.2f", "How fast the parts' turning dies down: more is stiffer, less floppy");
				UI::Property("Bodies Collide", c.BodiesCollide, "Whether the parts collide with this entity's own Rigid Body (a character's capsule)");
				UI::EndPropertyGrid();
			}
			if (ImGui::Button(ICON_PERSON_STANDING "  Create from Skeleton", ImVec2(-FLT_MIN, 0.0f)))
				c.Bones = Ragdoll::CreateFromSkeleton(*skin->Rig, mesh.get());
			ImGui::SetItemTooltip("Sets the parts up for this skeleton: a humanoid's hips, body, head, arms and legs, found by the\n"
				"bones' names (Godot's, Mixamo's, Blender's and Unreal's), or any other skeleton's longest bones.\n"
				"Each part's thickness fits the skin it moves. Replaces the parts it has");

			// A bone list: the skeleton's bones, an unknown name kept and marked.
			const std::vector<Joint>& joints = skin->Rig->GetJoints();
			const auto boneCombo = [&](const char* label, std::string& bone, bool allowNone, const char* tooltip)
			{
				std::vector<std::string> names;
				if (allowNone)
					names.push_back("None");
				for (const Joint& joint : joints)
					names.push_back(joint.Name);
				int selected = -1;
				for (size_t n = allowNone ? 1 : 0; n < names.size(); n++)
				{
					if (names[n] == bone && selected < 0)
						selected = static_cast<int>(n);
				}
				if (selected < 0 && bone.empty() && allowNone)
					selected = 0;
				if (selected < 0)
				{
					selected = static_cast<int>(names.size());
					names.push_back(bone + " (missing)");
				}
				std::vector<const char*> items;
				for (const std::string& name : names)
					items.push_back(name.c_str());
				if (UI::PropertyCombo(label, selected, items.data(), static_cast<int>(items.size()), tooltip)
					&& static_cast<size_t>(selected) < (allowNone ? joints.size() + 1 : joints.size()))
					bone = allowNone && selected == 0 ? std::string() : joints[static_cast<size_t>(selected - (allowNone ? 1 : 0))].Name;
			};

			if (c.Bones.empty())
				UI::TextMuted("No parts yet: Create from Skeleton sets them up.");
			size_t remove = c.Bones.size();
			for (size_t i = 0; i < c.Bones.size(); i++)
			{
				RagdollBone& bone = c.Bones[i];
				ImGui::PushID(static_cast<int>(i));
				const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
				const bool open = ImGui::TreeNodeEx("##Part", ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth, "%s%s",
					bone.Bone.empty() ? "(no bone)" : bone.Bone.c_str(), bone.Joint == RagdollJoint::Ball ? "" : "  (hinge)");
				ImGui::SameLine(std::max(right - ImGui::GetFrameHeight(), 0.0f));
				if (UI::IconButton(ICON_X, "Remove this part"))
					remove = i;
				if (open)
				{
					if (UI::BeginPropertyGrid("Part"))
					{
						boneCombo("Bone", bone.Bone, false, "The bone this body moves");
						boneCombo("End Bone", bone.EndBone, true, "The body is a capsule from Bone to this bone; None: along Bone, Length long");
						if (bone.EndBone.empty())
							UI::Property("Length", bone.Length, 0.01f, 0.0f, 1000.0f, "%.3f", "How far along the bone the body reaches, in the model's units; 0: a sphere");
						UI::Property("Radius", bone.Radius, 0.005f, 0.001f, 1000.0f, "%.3f", "How thick it is, in the model's units");
						UI::Property("Mass Share", bone.MassShare, 0.1f, 0.0f, 100000.0f, "%.1f", "Its share of the Mass, against the other parts'");
						int joint = static_cast<int>(bone.Joint);
						static const char* const s_Joints[] = { "Ball", "Hinge, bends back (a knee)", "Hinge, bends forward (an elbow)" };
						if (UI::PropertyCombo("Joint", joint, s_Joints, 3, "How it turns against the part above it"))
							bone.Joint = static_cast<RagdollJoint>(joint);
						if (bone.Joint == RagdollJoint::Ball)
						{
							UI::Property("Swing Limit", bone.SwingLimit, 1.0f, 0.0f, 180.0f, "%.0f\xc2\xb0", "How far it may lean from how it sits in the rest pose");
							UI::Property("Twist Limit", bone.TwistLimit, 1.0f, 0.0f, 180.0f, "%.0f\xc2\xb0", "How far it may turn about itself, either way");
						}
						else
						{
							UI::Property("Min Angle", bone.MinAngle, 1.0f, -180.0f, 0.0f, "%.0f\xc2\xb0", "Bent the wrong way, at most (0: straight)");
							UI::Property("Max Angle", bone.MaxAngle, 1.0f, 0.0f, 180.0f, "%.0f\xc2\xb0", "Bent, at most");
						}
						UI::EndPropertyGrid();
					}
					ImGui::TreePop();
				}
				ImGui::PopID();
			}
			if (remove < c.Bones.size())
				c.Bones.erase(c.Bones.begin() + static_cast<std::ptrdiff_t>(remove));
			ImGui::BeginDisabled(c.Bones.size() >= RagdollBone::MaxBones);
			if (ImGui::Button(ICON_PLUS "  Add Part", ImVec2(-FLT_MIN, 0.0f)))
			{
				RagdollBone bone;
				bone.Bone = joints.empty() ? std::string() : joints.front().Name;
				c.Bones.push_back(bone);
			}
			ImGui::EndDisabled();
		});

		DrawComponent<JointComponent>(m_Editor, entity, ICON_LINK, "Joint", [entity](JointComponent& c)
		{
			if (!UI::BeginPropertyGrid("Joint"))
				return;
			int type = static_cast<int>(c.Type);
			static const char* const s_Types[] = { "Fixed", "Hinge", "Ball", "Slider", "Distance", "Spring", "Rope" };
			if (UI::PropertyCombo("Type", type, s_Types, 7, "Fixed: the bodies hold together as they started.\n"
				"Hinge: turns about Axis (a door, a wheel). Ball: turns any way about Anchor (a shoulder, a chain link).\n"
				"Slider: slides along Axis (a drawer, a piston).\n"
				"Distance: Anchor stays Length from Connected Anchor (a rod). Spring: springs back toward Length.\n"
				"Rope: at most Length apart, slack when closer"))
				c.Type = static_cast<JointType>(type);
			UI::PropertyEntity("Connected Body", c.ConnectedEntity, *entity.GetScene(), entity,
				"The entity with the RigidBody this one is joined to; none: the world, which never moves");
			const bool distanceLike = c.Type == JointType::Distance || c.Type == JointType::Spring || c.Type == JointType::Rope;
			UI::PropertyVec3("Anchor", c.Anchor, 0.0f, 0.05f, distanceLike ? "Where the joint holds this body, in its own space"
				: "The point it turns or slides about, in this entity's own space");
			if (c.Type == JointType::Hinge || c.Type == JointType::Slider || c.Type == JointType::Ball)
			{
				UI::PropertyVec3("Axis", c.Axis, 0.0f, 0.05f, c.Type == JointType::Hinge ? "The direction it turns about, in this entity's own space"
					: c.Type == JointType::Slider ? "The direction it slides along, in this entity's own space"
					: "The direction its twist turns about (along an arm or a leg), in this entity's own space");
				if (glm::length(c.Axis) < 1e-6f)
					c.Axis = { 0.0f, 1.0f, 0.0f };
			}
			if (distanceLike)
			{
				UI::PropertyVec3("Connected Anchor", c.ConnectedAnchor, 0.0f, 0.05f, c.ConnectedEntity
					? "Where the joint holds the connected body, in its own space" : "The point in the world it's tied to");
				UI::Property("Auto Length", c.AutoLength, "Length is how far apart the anchors are when play starts");
				if (!c.AutoLength)
					UI::Property("Length", c.Length, 0.01f, 0.001f, 10000.0f, "%.2f m", c.Type == JointType::Rope ? "The most they can be apart" : "How far apart they stay");
				if (c.Type == JointType::Spring)
				{
					UI::Property("Frequency", c.SpringFrequency, 0.05f, 0.1f, 100.0f, "%.2f Hz", "How fast it springs back: higher is stiffer");
					UI::Property("Damping", c.SpringDamping, 0.01f, 0.0f, 10.0f, "%.2f", "0 bounces on and on, 1 settles without bouncing");
				}
			}
			if (c.Type == JointType::Hinge || c.Type == JointType::Slider || c.Type == JointType::Ball)
			{
				UI::Property("Limits", c.UseLimits, c.Type == JointType::Ball ? "Keeps it within a cone and a twist" : "Keeps it between two stops");
				if (c.UseLimits && c.Type == JointType::Hinge)
				{
					UI::Property("Min Angle", c.MinAngle, 1.0f, -180.0f, 0.0f, "%.0f\xc2\xb0", "Degrees from where it starts, turning back");
					UI::Property("Max Angle", c.MaxAngle, 1.0f, 0.0f, 180.0f, "%.0f\xc2\xb0", "Degrees from where it starts, turning forward");
				}
				else if (c.UseLimits && c.Type == JointType::Slider)
				{
					UI::Property("Min Position", c.MinPosition, 0.01f, -10000.0f, 0.0f, "%.2f m", "Meters from where it starts, back along Axis");
					UI::Property("Max Position", c.MaxPosition, 0.01f, 0.0f, 10000.0f, "%.2f m", "Meters from where it starts, along Axis");
				}
				else if (c.UseLimits)
				{
					UI::Property("Swing Limit", c.SwingLimit, 1.0f, 0.0f, 180.0f, "%.0f\xc2\xb0", "How far the axis may lean from where it started");
					UI::Property("Twist Limit", c.TwistLimit, 1.0f, 0.0f, 180.0f, "%.0f\xc2\xb0", "How far it may turn about the axis, either way");
				}
			}
			if (c.Type == JointType::Hinge || c.Type == JointType::Slider)
			{
				int motor = static_cast<int>(c.Motor);
				static const char* const s_Motors[] = { "Off", "Velocity", "Position" };
				if (UI::PropertyCombo("Motor", motor, s_Motors, 3, "Velocity: drives it at a steady speed. Position: drives it to a target and holds it there"))
					c.Motor = static_cast<JointMotor>(motor);
				if (c.Motor != JointMotor::Off)
				{
					const bool hinge = c.Type == JointType::Hinge;
					const char* format = c.Motor == JointMotor::Velocity ? (hinge ? "%.1f\xc2\xb0/s" : "%.2f m/s") : (hinge ? "%.1f\xc2\xb0" : "%.2f m");
					UI::Property("Target", c.MotorTarget, hinge ? 1.0f : 0.01f, -1.0e6f, 1.0e6f, format,
						c.Motor == JointMotor::Velocity ? "The speed it drives at" : "Where it drives to, from where it started");
					UI::Property("Max Force", c.MotorMaxForce, 10.0f, 0.0f, JointComponent::MaxForce, hinge ? "%.0f N\xc2\xb7m" : "%.0f N",
						"The most the motor pushes with: a weak motor can be stopped by a heavy load");
				}
			}
			UI::Property("Break Force", c.BreakForce, 10.0f, 0.0f, JointComponent::MaxForce, "%.0f N", "The pull that breaks the joint; 0: it never breaks");
			if (!distanceLike && c.Type != JointType::Ball)
				UI::Property("Break Torque", c.BreakTorque, 10.0f, 0.0f, JointComponent::MaxForce, "%.0f N\xc2\xb7m", "The twist that breaks the joint; 0: it never breaks");
			UI::Property("Bodies Collide", c.CollideConnected, "Whether the two joined bodies still bump into each other (off: they pass through)");
			UI::EndPropertyGrid();
			if (!entity.HasComponent<RigidBodyComponent>())
				UI::TextMuted("Needs a Rigid Body on this entity.");
			else if (c.RuntimeBroken)
				UI::TextMuted("Broken this play.");
		});

		{
			// The script's state at its header's right, as design F's ForgeScript card shows it.
			const char* status = nullptr;
			ImU32 statusColor = 0;
			if (const auto* script = entity.TryGetComponent<ScriptComponent>(); script && !script->ScriptPath.empty())
			{
				const bool ready = GetScriptInfo(script->ScriptPath, script->ClassName) != nullptr;
				status = ready ? "Ready" : "Has a problem";
				statusColor = ready ? Theme::Success : Theme::Error;
			}
			DrawComponent<ScriptComponent>(m_Editor, entity, ICON_FILE_CODE,
				entity.HasComponent<ScriptComponent>() && Scripting::ForgeScriptRuntime::IsForgeScript(entity.GetComponent<ScriptComponent>().ScriptPath)
					? "ForgeScript" : "Script",
				[&](ScriptComponent& c) { DrawScriptComponent(entity, c); }, true, status, statusColor);
		}

		DrawComponent<ParticleEmitterComponent>(m_Editor, entity, ICON_FLAME, "Particle Emitter", [&](ParticleEmitterComponent& c)
		{
			using Limits = ParticleEmitterComponent;
			if (UI::BeginPropertyGrid("ParticleEmitter"))
			{
				UI::Property("Play On Start", c.PlayOnStart, "Starts by itself when the game starts (and in the editor)");
				UI::Property("Looping", c.Looping, "Starts a new cycle when one ends; otherwise it stops after one");
				UI::Property("Duration", c.Duration, 0.05f, Limits::MinDuration, Limits::MaxDuration, "%.2f s", "Seconds one cycle lasts");
				if (c.Look == ParticleLook::Sprite)
					UI::Property("Simulate on GPU", c.SimulateOnGpu,
						"The GPU moves and draws them: up to a million at once. Scripts can't see the particles themselves");
				UI::Property("Rate", c.Rate, 0.5f, 0.0f, c.GetRateLimit(), "%.1f / s", "Particles per second while playing");
				UI::Property("Burst", c.Burst, 0u, c.SimulateOnGpu ? Limits::MaxGpuParticles : Limits::MaxBurst, "Particles sent at once when each cycle starts");
				UI::Property("Max Particles", c.MaxParticles, 0u, c.GetParticleLimit(),
					c.Collision == ParticleCollision::Full && c.Look == ParticleLook::Mesh ? "The most alive at once: up to 200 rigid bodies" : "The most alive at once");
				UI::EndPropertyGrid();
			}
			UI::SectionHeader("Particles");
			if (UI::BeginPropertyGrid("ParticleEmitterMotion"))
			{
				UI::Property("Lifetime", c.Lifetime, 0.05f, Limits::MinLifetime, Limits::MaxLifetime, "%.2f s");
				UI::PropertySlider("Lifetime Variation", c.LifetimeVariation, 0.0f, 1.0f, "%.2f", "How much lifetimes vary either way (1 = from none to double)");
				UI::Property("Speed", c.Speed, 0.05f, 0.0f, Limits::MaxSpeed, "%.2f m/s");
				UI::PropertySlider("Speed Variation", c.SpeedVariation, 0.0f, 1.0f, "%.2f", "How much speeds vary either way");
				UI::PropertySlider("Spread", c.SpreadAngle, 0.0f, 180.0f, "%.0f deg", "Degrees from the entity's up (+Y) they may leave at: 0 a line, 180 every way");
				UI::Property("Outward", c.Outward, "Leave away from the center instead of up (bursts, rings that expand); Spread tilts them");
				static const char* const s_Shapes[] = { "Point", "Sphere", "Box", "Ring", "Line" };
				int shape = static_cast<int>(c.Shape);
				if (UI::PropertyCombo("Shape", shape, s_Shapes, 5, "Where particles are born: Ring is a circle around the entity's up, Line runs along its X"))
					c.Shape = static_cast<ParticleShape>(shape);
				if (c.Shape == ParticleShape::Sphere || c.Shape == ParticleShape::Ring)
					UI::Property("Radius", c.ShapeSize.x, 0.01f, 0.0f, Limits::MaxShapeSize, "%.2f m");
				else if (c.Shape == ParticleShape::Line)
					UI::Property("Length", c.ShapeSize.x, 0.01f, 0.0f, Limits::MaxShapeSize, "%.2f m", "Along the entity's X, centered on it");
				else if (c.Shape == ParticleShape::Box)
					UI::PropertyVec3("Half Size", c.ShapeSize, 0.5f, 0.01f, "Half the box's size on each axis, meters");
				UI::Property("Gravity Scale", c.GravityScale, 0.01f, -Limits::MaxGravityScale, Limits::MaxGravityScale, "%.2f",
					"How much the scene's gravity pulls them: 0 none, 1 full, below 0 they rise");
				UI::Property("Drag", c.Drag, 0.01f, 0.0f, Limits::MaxDrag, "%.2f", "Air resistance: how quickly they slow down");
				UI::Property("Noise", c.NoiseStrength, 0.05f, 0.0f, Limits::MaxNoise, "%.2f m/s²", "A swirling push: wisps, embers, curling smoke");
				if (c.NoiseStrength > 0.0f)
				{
					UI::Property("Noise Frequency", c.NoiseFrequency, 0.01f, 0.0f, Limits::MaxNoiseFrequency, "%.2f / m", "How tight the swirls are");
					UI::Property("Noise Speed", c.NoiseSpeed, 0.01f, 0.0f, Limits::MaxNoiseSpeed, "%.2f", "How fast the swirls change");
				}
				if (c.Look == ParticleLook::Mesh && c.Collision != ParticleCollision::None)
				{
					bool worldSpace = true;
					ImGui::BeginDisabled();
					UI::Property("World Space", worldSpace, "Colliding chunks always stay where they are when the entity moves");
					ImGui::EndDisabled();
				}
				else
				{
					UI::Property("World Space", c.WorldSpace, "Born particles stay where they are when the entity moves; off, they move with it");
				}
				if (c.Look == ParticleLook::Sprite && UI::PropertyAsset("Motion Shader", c.MotionShader.ShaderPath, AssetType::Shader,
					"A particles shader (.bshader with shader_type particles) whose start() and process() move GPU particles after the "
					"settings above; see docs/Shaders.md. Its settings show below. Create one in the Content panel: Create > Shader"))
				{
					c.MotionShader.SetShader(AssetManager::GetShader(c.MotionShader.ShaderPath));
					m_Editor.CommitChange("Set particle motion shader");
				}
				UI::EndPropertyGrid();
			}
			if (c.Look == ParticleLook::Sprite && c.MotionShader.GetShader())
			{
				if (!c.SimulateOnGpu)
				{
					ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Error));
					ImGui::TextWrapped("%s", "A motion shader moves GPU particles only: turn on Simulate on GPU to use it.");
					ImGui::PopStyleColor();
				}
				ImGui::PushID("MotionShader");
				DrawShaderParameters(c.MotionShader, "every emitter that uses it");
				ImGui::PopID();
			}
			UI::SectionHeader("Rotation");
			if (c.Look == ParticleLook::Mesh && UI::BeginPropertyGrid("ParticleEmitterTumble"))
			{
				UI::Property("Tumble", c.SpinSpeed, 1.0f, -Limits::MaxSpin, Limits::MaxSpin, "%.0f deg/s",
					c.MeshParts ? "Degrees per second each part turns as it flies, about a random axis"
						: "Degrees per second each chunk turns as it flies, about a random axis (each starts turned any way)");
				UI::Property("Tumble Variation", c.SpinVariation, 1.0f, 0.0f, Limits::MaxSpin, "%.0f deg/s", "How much the tumble varies either way");
				UI::EndPropertyGrid();
			}
			if (c.Look == ParticleLook::Sprite && UI::BeginPropertyGrid("ParticleEmitterRotation"))
			{
				static const char* const s_Facings[] = { "Camera", "Stretched", "Flat" };
				int facing = static_cast<int>(c.Facing);
				if (UI::PropertyCombo("Facing", facing, s_Facings, 3,
					"Camera faces the camera; Stretched stretches along the way each moves (streaks, rain); Flat lies across the entity's up (ground rings, shockwaves)"))
					c.Facing = static_cast<ParticleFacing>(facing);
				if (c.Facing == ParticleFacing::Stretched)
				{
					UI::Property("Stretch", c.StretchAmount, 0.005f, 0.0f, Limits::MaxStretch, "%.3f s", "Seconds of motion its length shows: faster ones are longer");
				}
				else
				{
					UI::PropertySlider("Start Rotation", c.StartRotation, -360.0f, 360.0f, "%.0f deg");
					UI::PropertySlider("Rotation Variation", c.RotationVariation, 0.0f, 180.0f, "%.0f deg", "How much the start rotation varies either way (180: any angle)");
					UI::Property("Spin", c.SpinSpeed, 1.0f, -Limits::MaxSpin, Limits::MaxSpin, "%.0f deg/s", "Degrees per second each turns (below 0 the other way)");
					UI::Property("Spin Variation", c.SpinVariation, 1.0f, 0.0f, Limits::MaxSpin, "%.0f deg/s", "How much the spin varies either way");
				}
				UI::EndPropertyGrid();
			}
			UI::SectionHeader("Look");
			const bool meshLook = c.Look == ParticleLook::Mesh;
			if (UI::BeginPropertyGrid("ParticleEmitterLook"))
			{
				static const char* const s_Looks[] = { "Sprite", "Mesh" };
				int look = static_cast<int>(c.Look);
				if (UI::PropertyCombo("Draw As", look, s_Looks, 2,
					"Sprite draws flat pictures (fire, smoke, sparks); Mesh draws 3D models that tumble (rock chunks, splinters, shell casings)"))
				{
					c.Look = static_cast<ParticleLook>(look);
					c.Clamp();
				}
				if (meshLook)
					DrawDebrisModels(c);
				if (meshLook)
					UI::Property("Start Size", c.StartSize, 0.01f, 0.0f, Limits::MaxSize, "%.2f x", "The model's scale when born: 1 is its own size (a size curve multiplies it)");
				else
					UI::Property("Start Size", c.StartSize, 0.01f, 0.0f, Limits::MaxSize, "%.2f m", "Meters across when born (a size curve multiplies it)");
				UI::EndPropertyGrid();
			}
			DrawCurveEditor({ "ParticleSize", "Size Over Life", "A straight line from Start Size to End Size, or a curve of your own",
				"When, from 0 (born) to 1 (dies)" }, c.SizeCurve, c.StartSize, c.EndSize, "End Size", meshLook ? "The model's scale when it dies" : "Meters across when it dies",
				"The size then, times Start Size", SizePresets(), meshLook ? "%.2f x" : "%.2f m");
			if (meshLook)
			{
				DrawDebrisCollision(c);
			}
			else
			{
				DrawGradientEditor({ "ParticleColor", "Color Over Life", "A straight blend from Start Color to End Color, or a gradient of your own",
					"When, from 0 (born) to 1 (dies)" }, c.ColorGradient, c.StartColor, c.EndColor, ColorPresets());
				if (UI::BeginPropertyGrid("ParticleEmitterLookMore"))
				{
					UI::Property("Intensity", c.Intensity, 0.05f, 0.0f, Limits::MaxIntensity, "%.2f", "Brightness; above 1 they glow");
					static const char* const s_Blends[] = { "Additive", "Alpha" };
					int blend = static_cast<int>(c.Blend);
					if (UI::PropertyCombo("Blend", blend, s_Blends, 2, "Additive adds light (fire, sparks); Alpha covers what's behind (smoke, dust)"))
						c.Blend = static_cast<ParticleBlend>(blend);
					UI::PropertyAsset("Texture", c.TexturePath, AssetType::Texture, "The image each particle shows; empty draws a soft round dot");
					if (!c.TexturePath.empty())
					{
						UI::Property("Flipbook Columns", c.FlipbookColumns, 1u, Limits::MaxFlipbookFrames, "An animated sheet's columns of frames (left to right, then top to bottom)");
						UI::Property("Flipbook Rows", c.FlipbookRows, 1u, Limits::MaxFlipbookFrames, "An animated sheet's rows of frames");
						if (c.FlipbookColumns * c.FlipbookRows > 1)
						{
							UI::Property("Flipbook FPS", c.FlipbookFps, 0.5f, 0.0f, Limits::MaxFlipbookFps, "%.1f", "Frames per second; 0 plays the sheet once over each particle's life");
							UI::Property("Random Start Frame", c.FlipbookRandomStart, "Each particle starts on a random frame");
						}
					}
					if (UI::PropertyAsset("Draw Shader", c.DrawShader.ShaderPath, AssetType::Shader, "A particle_draw shader (.bshader with shader_type particle_draw) whose fragment() changes their color, and whose vertex() "
						"can move their corners; see docs/Shaders.md. Its settings show below. Create one in the Content panel: Create > Shader"))
					{
						c.DrawShader.SetShader(AssetManager::GetShader(c.DrawShader.ShaderPath));
						m_Editor.CommitChange("Set particle draw shader");
					}
					UI::EndPropertyGrid();
				}
				ImGui::PushID("DrawShader");
				DrawShaderParameters(c.DrawShader, "every particle effect that uses it");
				ImGui::PopID();
			}
			c.Clamp();
			// The preview runs in the editor too; Restart replays it from the start.
			if (ImGui::Button(ICON_REFRESH_CW "  Restart"))
				ParticleSystem::Reset(c, entity.GetUUID());
			ImGui::SameLine();
			const size_t alive = c.SimulateOnGpu ? (c.RuntimeGpu ? c.RuntimeGpu->GetAliveCount() : 0) : c.RuntimeParticles.size();
			UI::TextMuted((std::to_string(alive) + " alive").c_str());
		});

		DrawComponent<TrailComponent>(m_Editor, entity, ICON_SPLINE, "Trail", [&](TrailComponent& c)
		{
			using Limits = TrailComponent;
			if (UI::BeginPropertyGrid("Trail"))
			{
				UI::Property("Emitting", c.Emitting, "Leaves new points while the entity moves; off, the trail lets go and shrinks away");
				UI::Property("Lifetime", c.Lifetime, 0.01f, Limits::MinLifetime, Limits::MaxLifetime, "%.2f s", "Seconds each point lasts: how long the trail is, in time");
				static const char* const s_Facings[] = { "Camera", "Entity", "Ground" };
				int facing = static_cast<int>(c.Facing);
				if (UI::PropertyCombo("Facing", facing, s_Facings, 3,
					"Camera: turned to the camera all along. Entity: spread along the entity's up (Y) as it was at each point, for a "
					"sword's swipe (put the entity at the middle of the blade, Start Width the blade's length). Ground: flat, facing up, "
					"for tire tracks"))
					c.Facing = static_cast<TrailFacing>(facing);
				UI::Property("Min Distance", c.MinDistance, 0.005f, Limits::MinMinDistance, Limits::MaxMinDistance, "%.3f m",
					"Meters the entity moves before another point is left (smaller is smoother)");
				UI::Property("Max Points", c.MaxPoints, 2u, Limits::MaxMaxPoints, "The most points it keeps; the oldest go first");
				UI::Property("Start Width", c.StartWidth, 0.01f, 0.0f, Limits::MaxWidth, "%.2f m", "Meters across at the entity (a width curve multiplies it)");
				UI::EndPropertyGrid();
			}
			DrawCurveEditor({ "TrailWidth", "Width Along Trail", "A straight line from Start Width to End Width, or a curve of your own",
				"Where, from 0 (at the entity) to 1 (the tail)" }, c.WidthCurve, c.StartWidth, c.EndWidth, "End Width", "Meters across at its tail",
				"The width there, times Start Width", TrailWidthPresets());
			DrawGradientEditor({ "TrailColor", "Color Along Trail", "A straight blend from Start Color to End Color, or a gradient of your own",
				"Where, from 0 (at the entity) to 1 (the tail)" }, c.ColorGradient, c.StartColor, c.EndColor, ColorPresets());
			if (UI::BeginPropertyGrid("TrailLook"))
			{
				UI::Property("Intensity", c.Intensity, 0.05f, 0.0f, ParticleEmitterComponent::MaxIntensity, "%.2f", "Brightness; above 1 it glows");
				static const char* const s_Blends[] = { "Additive", "Alpha" };
				int blend = static_cast<int>(c.Blend);
				if (UI::PropertyCombo("Blend", blend, s_Blends, 2, "Additive adds light (glows, magic); Alpha covers what's behind (smoke, tire marks)"))
					c.Blend = static_cast<ParticleBlend>(blend);
				UI::PropertyAsset("Texture", c.TexturePath, AssetType::Texture, "An image along the trail; empty is soft toward its edges");
				if (!c.TexturePath.empty())
				{
					static const char* const s_Modes[] = { "Stretch", "Tile" };
					int mode = static_cast<int>(c.TextureMode);
					if (UI::PropertyCombo("Texture Mode", mode, s_Modes, 2, "Stretch lays the image once along the whole trail; Tile repeats it every Tile Length"))
						c.TextureMode = static_cast<TrailTextureMode>(mode);
					if (c.TextureMode == TrailTextureMode::Tile)
						UI::Property("Tile Length", c.TileLength, 0.01f, Limits::MinTileLength, Limits::MaxTileLength, "%.2f m", "Meters one copy of the image covers");
				}
				if (UI::PropertyAsset("Shader", c.Shader.ShaderPath, AssetType::Shader, "A particle_draw shader (.bshader with shader_type particle_draw) whose fragment() changes its color, and whose vertex() "
						"can move its edges; see docs/Shaders.md. Its settings show below. Create one in the Content panel: Create > Shader"))
				{
					c.Shader.SetShader(AssetManager::GetShader(c.Shader.ShaderPath));
					m_Editor.CommitChange("Set trail shader");
				}
				c.Clamp();
				UI::EndPropertyGrid();
			}
			DrawShaderParameters(c.Shader, "every particle effect that uses it");
			if (ImGui::Button(ICON_REFRESH_CW "  Clear"))
				TrailSystem::Clear(c);
			ImGui::SameLine();
			// Wrapped, so it fits a narrow Inspector.
			ImGui::PushTextWrapPos(0.0f);
			UI::TextMuted((std::to_string(c.RuntimePoints.size()) + " points. Move the entity to see it.").c_str());
			ImGui::PopTextWrapPos();
		});

		DrawComponent<PathComponent>(m_Editor, entity, ICON_ROUTE, "Path", [&](PathComponent& c)
		{
			const bool editable = m_Editor.GetSceneState() == SceneState::Edit;
			const bool editing = m_Editor.IsEditingPath() && m_Editor.m_PathEditEntity == entity.GetUUID();
			ImGui::BeginDisabled(!editable);
			if (editing)
				ImGui::PushStyleColor(ImGuiCol_Button, Theme::SelectionStrong);
			if (ImGui::Button(editing ? ICON_ROUTE "  Done Editing Points" : ICON_ROUTE "  Edit Points", ImVec2(-FLT_MIN, 0.0f)))
				m_Editor.SetEditingPath(editing ? UUID(0) : entity.GetUUID());
			if (editing)
				ImGui::PopStyleColor();
			ImGui::EndDisabled();
			ImGui::SetItemTooltip("In the viewport: click a point to choose it and move it with the gizmo, Shift+click to add a point at the end, "
				"drag a Bezier point's handles, Delete to remove the chosen point, Escape to stop");

			if (UI::BeginPropertyGrid("Path"))
			{
				UI::Property("Closed", c.Closed, "The last point joins back to the first, making a loop");
				const float length = PathSystem::GetCurve(c).GetLength() * PathSystem::GetWorldScale(entity.GetScene()->GetWorldTransform(entity));
				char lengthText[32];
				std::snprintf(lengthText, sizeof(lengthText), "%.2f m", length);
				UI::PropertyText("Length", lengthText);
				const std::string count = std::to_string(c.Points.size());
				UI::PropertyText("Points", count.c_str());
				UI::EndPropertyGrid();
			}

			// The chosen point (while editing; otherwise the last), with its own settings.
			if (c.Points.empty())
				return;
			size_t& chosen = m_Editor.m_PathPoint;
			if (!editing || chosen >= c.Points.size())
				chosen = std::min(chosen, c.Points.size() - 1);
			UI::SectionHeader("Point");
			if (UI::BeginPropertyGrid("PathPoint"))
			{
				int index = static_cast<int>(chosen) + 1;
				if (UI::Property("Point", index, 1, static_cast<int>(c.Points.size()), "Which point the settings below are for (1 is the first)"))
					chosen = static_cast<size_t>(std::clamp(index, 1, static_cast<int>(c.Points.size())) - 1);
				PathPoint& point = c.Points[chosen];
				UI::PropertyVec3("Position", point.Position, 0.0f, 0.05f, "Where it is, in the entity's own space");
				static const char* const s_Modes[] = { "Smooth", "Bezier" };
				int mode = static_cast<int>(point.Mode);
				if (UI::PropertyCombo("Mode", mode, s_Modes, 2,
					"Smooth: the curve runs smoothly through it, shaped by its neighbors. Bezier: shaped by its own handles, for exact curves and sharp corners"))
					PathEditing::SetPointMode(c, chosen, static_cast<PathPointMode>(mode));
				if (point.Mode == PathPointMode::Bezier)
				{
					UI::PropertyVec3("In Handle", point.InHandle, 0.0f, 0.05f, "Toward the previous point, from this point; at zero the curve comes in straight");
					UI::PropertyVec3("Out Handle", point.OutHandle, 0.0f, 0.05f, "Toward the next point, from this point; at zero the curve leaves straight");
				}
				UI::EndPropertyGrid();
			}
			ImGui::BeginDisabled(!editable);
			const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
			ImGui::BeginDisabled(c.Points.size() >= PathComponent::MaxPoints);
			if (ImGui::Button(ICON_PLUS "  Insert After", ImVec2(half, 0.0f)))
			{
				if (const std::optional<size_t> added = PathEditing::InsertPointAfter(c, chosen))
				{
					chosen = *added;
					m_Editor.CommitChange("Insert path point");
				}
			}
			ImGui::SetItemTooltip("Adds a point after this one: halfway to the next, or past the last");
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(c.Points.size() <= PathEditing::c_MinEditorPoints);
			if (ImGui::Button(ICON_TRASH_2 "  Remove", ImVec2(-FLT_MIN, 0.0f)))
			{
				PathEditing::RemovePoint(c, chosen);
				chosen = std::min(chosen, c.Points.size() - 1);
				m_Editor.CommitChange("Remove path point");
			}
			ImGui::SetItemTooltip("Removes this point; a path keeps at least two");
			ImGui::EndDisabled();
			ImGui::EndDisabled();

			// Every point dropped straight onto the highest terrain under it.
			Scene& scene = *entity.GetScene();
			bool hasTerrain = false;
			for (entt::entity handle : scene.GetAllEntitiesWith<TerrainComponent>())
				hasTerrain = hasTerrain || scene.GetTerrainData(Entity(handle, &scene)) != nullptr;
			ImGui::BeginDisabled(!editable || !hasTerrain);
			if (ImGui::Button(ICON_MAP "  Snap Points to Terrain", ImVec2(-FLT_MIN, 0.0f)))
			{
				const auto groundHeight = [&scene](float x, float z) -> std::optional<float>
				{
					std::optional<float> highest;
					for (entt::entity handle : scene.GetAllEntitiesWith<TerrainComponent>())
					{
						Entity terrainEntity(handle, &scene);
						const TerrainData* data = scene.GetTerrainData(terrainEntity);
						if (!data || !scene.IsActiveInHierarchy(terrainEntity))
							continue;
						const glm::mat4 terrainWorld = scene.GetWorldTransform(terrainEntity);
						const float top = terrainWorld[3].y + 100000.0f;
						const std::optional<glm::vec3> hit = TerrainSculpting::RayToTerrain(*data, terrainEntity.GetComponent<TerrainComponent>().Size,
							terrainWorld, glm::vec3(x, top, z), glm::vec3(0.0f, -1.0f, 0.0f));
						if (hit && (!highest || hit->y > *highest))
							highest = hit->y;
					}
					return highest;
				};
				if (PathEditing::SnapPointsToGround(c, scene.GetWorldTransform(entity), groundHeight) > 0)
					m_Editor.CommitChange("Snap path to terrain");
			}
			ImGui::SetItemTooltip(hasTerrain ? "Drops every point straight onto the terrain under it" : "The scene has no terrain to snap to");
			ImGui::EndDisabled();
		});

		DrawComponent<PathMeshComponent>(m_Editor, entity, ICON_ROUTE, "Path Mesh", [&](PathMeshComponent& c)
		{
			using Limits = PathMeshSettings;
			if (UI::BeginPropertyGrid("PathMesh"))
			{
				static const char* const s_Modes[] = { "Extrude", "Bend" };
				int mode = static_cast<int>(c.Mode);
				if (UI::PropertyCombo("Mode", mode, s_Modes, 2,
					"Extrude: a cross-section swept along the path (roads, rivers, pipes). Bend: a model repeated end to end and bent along it (road pieces, rails, fences)"))
					c.Mode = static_cast<PathMeshMode>(mode);
				if (c.Mode == PathMeshMode::Extrude)
				{
					static const char* const s_Shapes[] = { "Strip", "Tube", "Channel", "Custom" };
					int shape = static_cast<int>(c.Shape);
					if (UI::PropertyCombo("Shape", shape, s_Shapes, 4,
						"Strip: flat, facing up. Tube: a round pipe. Channel: a floor with sides, facing in. Custom: your own points"))
						c.Shape = static_cast<PathMeshShape>(shape);
					if (c.Shape == PathMeshShape::Strip || c.Shape == PathMeshShape::Channel)
						UI::Property("Width", c.Width, 0.05f, Limits::MinSize, Limits::MaxSize, "%.2f m", "Meters across");
					if (c.Shape == PathMeshShape::Channel)
						UI::Property("Depth", c.Depth, 0.05f, 0.0f, Limits::MaxSize, "%.2f m", "Meters its sides rise");
					if (c.Shape == PathMeshShape::Tube)
					{
						UI::Property("Radius", c.Radius, 0.01f, Limits::MinSize, Limits::MaxSize, "%.2f m", "Meters from its middle to its surface");
						int sides = static_cast<int>(c.Sides);
						if (UI::Property("Sides", sides, static_cast<int>(Limits::MinSides), static_cast<int>(Limits::MaxSides), "Flat sides round it; more is rounder"))
							c.Sides = static_cast<uint32_t>(sides);
					}
					UI::Property("Spacing", c.Spacing, 0.01f, Limits::MinSpacing, Limits::MaxSpacing, "%.2f m",
						"The most meters between cross-sections along the path; smaller follows curves more smoothly");
					UI::Property("Tile Length", c.TileLength, 0.05f, Limits::MinTileLength, Limits::MaxTileLength, "%.2f m",
						"Meters along the path one copy of the material's texture covers");
				}
				else
					UI::PropertyAsset("Mesh", c.MeshPath, AssetType::Mesh,
						"The model repeated along the path: its forward (-Z) runs along it, X across and Y up", true);
				UI::PropertyVec2("Offset", c.Offset, 0.01f, "Meters the shape moves across (X) and up (Y) from the path; a little up keeps a road off the ground");
				UI::PropertyAsset("Material", c.MaterialPath, AssetType::Material,
					c.Mode == PathMeshMode::Bend ? "Empty uses the model's own materials" : "Empty uses the default material");
				UI::Property("Cast Shadows", c.CastShadows);
				UI::Property("Visible", c.Visible);
				UI::Property("Collider", c.Collider, "Collides as a static body, without a Rigid Body");
				UI::EndPropertyGrid();
			}

			if (c.Mode == PathMeshMode::Extrude && c.Shape == PathMeshShape::Custom)
			{
				UI::SectionHeader("Custom Shape");
				ImGui::TextWrapped("Points across (X, + to the path's right) and up (Y), joined in order. Going left to right, each piece faces up.");
				if (UI::BeginPropertyGrid("PathMeshCustom"))
				{
					std::optional<size_t> removed;
					for (size_t i = 0; i < c.CustomShape.size(); i++)
					{
						ImGui::PushID(static_cast<int>(i));
						const std::string label = "Point " + std::to_string(i + 1);
						UI::PropertyVec2(label.c_str(), c.CustomShape[i], 0.01f);
						ImGui::SameLine();
						if (ImGui::SmallButton(ICON_X))
							removed = i;
						ImGui::SetItemTooltip("Remove this point");
						ImGui::PopID();
					}
					UI::EndPropertyGrid();
					if (removed)
					{
						c.CustomShape.erase(c.CustomShape.begin() + static_cast<std::ptrdiff_t>(*removed));
						m_Editor.CommitChange("Remove shape point");
					}
				}
				ImGui::BeginDisabled(c.CustomShape.size() >= Limits::MaxCustomPoints);
				if (ImGui::Button(ICON_PLUS "  Add Point", ImVec2(-FLT_MIN, 0.0f)))
				{
					c.CustomShape.push_back(c.CustomShape.empty() ? glm::vec2(0.0f) : c.CustomShape.back() + glm::vec2(0.5f, 0.0f));
					m_Editor.CommitChange("Add shape point");
				}
				ImGui::EndDisabled();
			}
			c.Clamp();

			const char* warning = nullptr;
			if (!entity.HasComponent<PathComponent>())
				warning = "It's made from a Path on this entity: add a Path.";
			else if (!c.RuntimeError.empty())
				warning = c.RuntimeError.c_str();
			if (warning)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
				ImGui::TextWrapped(ICON_TRIANGLE_ALERT "  %s", warning);
				ImGui::PopStyleColor();
			}
			else if (c.RuntimeMesh)
			{
				const size_t vertices = c.RuntimeMesh->GetVertices().size();
				const size_t triangles = c.RuntimeMesh->GetIndices().size() / 3;
				ImGui::TextDisabled("%zu vertices, %zu triangles", vertices, triangles);
			}
		});

		DrawComponent<PathSpawnerComponent>(m_Editor, entity, ICON_BOXES, "Path Spawner", [&](PathSpawnerComponent& c)
		{
			using Limits = PathSpawnerSettings;
			if (UI::BeginPropertyGrid("PathSpawner"))
			{
				static const char* const s_Items[] = { "Model", "Prefab" };
				int item = static_cast<int>(c.Item);
				if (UI::PropertyCombo("Places", item, s_Items, 2,
					"Model: drawn at every place in fast batches, nothing else. Prefab: a copy with its colliders, lights and scripts at every place"))
					c.Item = static_cast<PathSpawnItem>(item);
				if (c.Item == PathSpawnItem::Model)
				{
					UI::PropertyAsset("Mesh", c.MeshPath, AssetType::Mesh, "The model placed along the path", true);
					UI::PropertyAsset("Material", c.MaterialPath, AssetType::Material, "Empty uses the model's own materials");
				}
				else
					UI::PropertyAsset("Prefab", c.PrefabPath, AssetType::Prefab, "The prefab copied along the path");
				UI::Property("Spacing", c.Spacing, 0.05f, Limits::MinSpacing, Limits::MaxSpacing, "%.2f m", "Meters along the path between copies");
				UI::Property("Start Offset", c.StartOffset, 0.05f, 0.0f, Limits::MaxDistance, "%.2f m", "Meters along the path to the first copy");
				static const char* const s_Sides[] = { "Center", "Left", "Right", "Both" };
				int side = static_cast<int>(c.Side);
				if (UI::PropertyCombo("Side", side, s_Sides, 4, "On the path, to one side of it, or a copy on each side"))
					c.Side = static_cast<PathSpawnSide>(side);
				if (c.Side != PathSpawnSide::Center)
					UI::Property("Side Distance", c.SideDistance, 0.05f, -Limits::MaxDistance, Limits::MaxDistance, "%.2f m", "Meters across the path");
				UI::Property("Face Path", c.FacePath, "Each copy's forward (-Z) points along the path; off, they keep this entity's turn");
				if (c.Item == PathSpawnItem::Model)
				{
					UI::Property("Cast Shadows", c.CastShadows);
					UI::Property("Visible", c.Visible);
				}
				UI::EndPropertyGrid();
			}
			UI::SectionHeader("Random");
			if (UI::BeginPropertyGrid("PathSpawnerRandom"))
			{
				UI::Property("Turn", c.RotationJitter, 0.5f, 0.0f, Limits::MaxRotationJitter, "%.0f°", "Degrees each copy may turn either way about its up");
				UI::Property("Scale", c.ScaleJitter, 0.01f, 0.0f, Limits::MaxScaleJitter, "%.2f", "How much bigger or smaller each copy may be: 0.2 is 0.8 to 1.2 times");
				UI::Property("Shift", c.PositionJitter, 0.01f, 0.0f, Limits::MaxDistance, "%.2f m", "Meters each copy may move either way across the path");
				int seed = static_cast<int>(std::min<uint32_t>(c.Seed, static_cast<uint32_t>(std::numeric_limits<int>::max())));
				if (UI::Property("Seed", seed, 0, std::numeric_limits<int>::max(), "The same seed always places the same way; change it for another arrangement"))
					c.Seed = static_cast<uint32_t>(std::max(seed, 0));
				UI::EndPropertyGrid();
			}
			c.Clamp();

			const char* warning = nullptr;
			if (!entity.HasComponent<PathComponent>())
				warning = "It places copies along a Path on this entity: add a Path.";
			else if (!c.RuntimeError.empty())
				warning = c.RuntimeError.c_str();
			if (warning)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
				ImGui::TextWrapped(ICON_TRIANGLE_ALERT "  %s", warning);
				ImGui::PopStyleColor();
			}
			else
			{
				const size_t count = c.Item == PathSpawnItem::Model ? c.RuntimePlacements.size() : c.RuntimeSpawned.size();
				ImGui::TextDisabled("%zu %s", count, count == 1 ? "copy" : "copies");
			}
		});

		DrawComponent<PathFollowerComponent>(m_Editor, entity, ICON_MOVE, "Path Follower", [&](PathFollowerComponent& c)
		{
			using Limits = PathFollowerComponent;
			if (UI::BeginPropertyGrid("PathFollower"))
			{
				UI::PropertyEntity("Path", c.Path, *entity.GetScene(), entity, "The entity with the Path it follows while the game plays");
				UI::Property("Speed", c.Speed, 0.05f, -Limits::MaxSpeed, Limits::MaxSpeed, "%.2f m/s", "Meters a second along the path; below 0 it goes backward");
				static const char* const s_Ends[] = { "Loop", "Ping-Pong", "Stop" };
				int endMode = static_cast<int>(c.EndMode);
				if (UI::PropertyCombo("At the End", endMode, s_Ends, 3,
					"Loop: starts again from the other end. Ping-Pong: turns back. Stop: stays at the end and stops"))
					c.EndMode = static_cast<PathEndMode>(endMode);
				static const char* const s_Facings[] = { "None", "Along Path (3D)", "Along Path (2D)" };
				int facing = static_cast<int>(c.Facing);
				if (UI::PropertyCombo("Facing", facing, s_Facings, 3,
					"None: keeps its own turn. 3D: its forward (-Z) points along the path. 2D: turns around Z so its right (+X) points along the path"))
					c.Facing = static_cast<PathFacing>(facing);
				UI::Property("Start Distance", c.StartDistance, 0.05f, 0.0f, Limits::MaxDistance, "%.2f m", "Meters along the path where it starts (the ring on the path)");
				UI::Property("Playing", c.Playing, "Off, it waits where it starts until a script plays it");
				c.Clamp();
				UI::EndPropertyGrid();
			}
			Entity pathEntity = c.Path != 0 ? entity.GetScene()->TryGetEntityByUUID(c.Path) : Entity();
			const char* warning = nullptr;
			if (c.Path != 0 && (!pathEntity || !pathEntity.HasComponent<PathComponent>()))
				warning = "The chosen entity has no Path, so this stays where it is.";
			else if (pathEntity && (pathEntity == entity || pathEntity.IsDescendantOf(entity)))
				warning = "A path on this entity or under it would move with it, so this stays where it is. Choose a path elsewhere.";
			if (warning)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
				ImGui::TextWrapped(ICON_TRIANGLE_ALERT "  %s", warning);
				ImGui::PopStyleColor();
			}
		});

		DrawComponent<BeamComponent>(m_Editor, entity, ICON_ZAP, "Beam", [&](BeamComponent& c)
		{
			using Limits = BeamComponent;
			if (UI::BeginPropertyGrid("Beam"))
			{
				UI::Property("Active", c.Active, "Off, it isn't drawn and doesn't cast");
				static const char* const s_Modes[] = { "Point", "Entity", "Raycast" };
				int mode = static_cast<int>(c.EndMode);
				if (UI::PropertyCombo("Ends At", mode, s_Modes, 3,
					"Point: a point in the entity's own space. Entity: another entity. Raycast: along the entity's forward (-Z) until it hits something"))
					c.EndMode = static_cast<BeamEndMode>(mode);
				if (c.EndMode == BeamEndMode::Point)
					UI::PropertyVec3("End Point", c.EndPoint, 0.0f, 0.05f, "Where it ends, in the entity's own space: it turns and moves with the entity");
				else if (c.EndMode == BeamEndMode::Entity)
					UI::PropertyEntity("Target", c.Target, *entity.GetScene(), entity, "The entity it reaches");
				else
					UI::Property("Length", c.Length, 0.1f, 0.0f, Limits::MaxLength, "%.1f m",
						"The farthest it reaches. It stops on colliders while the game runs; in the editor it shows its full length");
				UI::EndPropertyGrid();
			}
			UI::SectionHeader("Look");
			if (UI::BeginPropertyGrid("BeamLook"))
			{
				UI::Property("Start Width", c.StartWidth, 0.01f, 0.0f, Limits::MaxWidth, "%.2f m", "Meters across at the entity");
				UI::Property("End Width", c.EndWidth, 0.01f, 0.0f, Limits::MaxWidth, "%.2f m", "Meters across at its end");
				UI::PropertyColor("Start Color", c.StartColor);
				UI::PropertyColor("End Color", c.EndColor);
				UI::Property("Intensity", c.Intensity, 0.05f, 0.0f, ParticleEmitterComponent::MaxIntensity, "%.2f", "Brightness; above 1 it glows");
				static const char* const s_Blends[] = { "Additive", "Alpha" };
				int blend = static_cast<int>(c.Blend);
				if (UI::PropertyCombo("Blend", blend, s_Blends, 2, "Additive adds light; Alpha covers what's behind"))
					c.Blend = static_cast<ParticleBlend>(blend);
				UI::PropertyAsset("Texture", c.TexturePath, AssetType::Texture, "An image repeated along it; empty is soft toward its edges");
				UI::Property("Tile Length", c.TileLength, 0.01f, Limits::MinTileLength, Limits::MaxTileLength, "%.2f m", "Meters one copy of the image covers");
				UI::Property("Scroll Speed", c.ScrollSpeed, 0.05f, -Limits::MaxScrollSpeed, Limits::MaxScrollSpeed, "%.2f / s",
					"Copies of the image per second it scrolls outward from the entity (below 0, inward)");
				if (UI::PropertyAsset("Shader", c.Shader.ShaderPath, AssetType::Shader, "A particle_draw shader (.bshader with shader_type particle_draw) whose fragment() changes its color, and whose vertex() "
						"can move its edges; see docs/Shaders.md. Its settings show below. Create one in the Content panel: Create > Shader"))
				{
					c.Shader.SetShader(AssetManager::GetShader(c.Shader.ShaderPath));
					m_Editor.CommitChange("Set beam shader");
				}
				UI::EndPropertyGrid();
			}
			DrawShaderParameters(c.Shader, "every particle effect that uses it");
			UI::SectionHeader("Wobble");
			if (UI::BeginPropertyGrid("BeamWobble"))
			{
				UI::Property("Amount", c.NoiseAmplitude, 0.01f, 0.0f, Limits::MaxNoiseAmplitude, "%.2f m",
					"Meters it wobbles sideways at its middle (its ends stay put): lightning, crackling energy");
				if (c.NoiseAmplitude > 0.0f)
				{
					UI::Property("Frequency", c.NoiseFrequency, 0.05f, 0.0f, Limits::MaxNoiseFrequency, "%.2f / m", "Wobbles per meter along it");
					UI::Property("Speed", c.NoiseSpeed, 0.1f, 0.0f, Limits::MaxNoiseSpeed, "%.1f", "How fast the wobble changes");
				}
				UI::Property("Segments", c.Segments, Limits::MinSegments, Limits::MaxSegments, "Pieces it's drawn in: more is smoother when it wobbles");
				c.Clamp();
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<EffectShapeComponent>(m_Editor, entity, ICON_CIRCLE_DASHED, "Effect Shape", [&](EffectShapeComponent& c)
		{
			using Limits = EffectShapeComponent;
			{
				ImGui::PushID("EffectShapePresets");
				UI::TextMuted("Start from:");
				if (const int chosen = PresetButtons(EffectShapePresets()); chosen >= 0)
				{
					EffectShapePresets()[static_cast<size_t>(chosen)].Apply(c);
					EffectShapeSystem::Play(c);
				}
				ImGui::PopID();
			}
			if (UI::BeginPropertyGrid("EffectShape"))
			{
				static const char* const s_Shapes[] = { "Ring", "Cylinder", "Cone", "Sphere", "Dome" };
				int shape = static_cast<int>(c.Shape);
				if (UI::PropertyCombo("Shape", shape, s_Shapes, 5,
					"Ring: flat (an inner radius of 0 makes a disc). Cylinder and Cone: up from the entity. Sphere and Dome: around it"))
					c.Shape = static_cast<EffectShapeType>(shape);
				UI::Property("Radius", c.Radius, 0.01f, 0.0f, Limits::MaxSize, "%.2f m",
					c.Shape == EffectShapeType::Cylinder || c.Shape == EffectShapeType::Cone ? "Meters, at the bottom" : "Meters");
				if (c.Shape == EffectShapeType::Ring)
					UI::Property("Inner Radius", c.InnerRadius, 0.01f, 0.0f, Limits::MaxSize, "%.2f m", "The hole's radius; 0 is a disc");
				if (c.Shape == EffectShapeType::Cylinder)
					UI::Property("Top Radius", c.TopRadius, 0.01f, 0.0f, Limits::MaxSize, "%.2f m", "Meters, at the top");
				if (c.Shape == EffectShapeType::Cylinder || c.Shape == EffectShapeType::Cone)
					UI::Property("Height", c.Height, 0.01f, 0.0f, Limits::MaxSize, "%.2f m", "Meters tall, up from the entity");
				UI::PropertySlider("Arc", c.Arc, Limits::MinArc, Limits::MaxArc, "%.0f deg",
					"Degrees drawn around its axis, centered on the entity's forward (-Z); below 360 it's a slice: a slash arc, a fan");
				UI::Property("Segments", c.Segments, Limits::MinSegments, Limits::MaxSegments, "Pieces around a full turn: more is rounder");
				UI::EndPropertyGrid();
			}
			UI::SectionHeader("Cycle");
			if (UI::BeginPropertyGrid("EffectShapeCycle"))
			{
				UI::Property("Playing", c.Playing, "Its cycle, spin and scroll run; off, it holds where it is");
				UI::Property("Loop", c.Loop, "Repeats its cycle; off, it plays once and hides at the end (Restart shows it again)");
				UI::Property("Duration", c.Duration, 0.01f, Limits::MinDuration, Limits::MaxDuration, "%.2f s", "Seconds per cycle");
				UI::Property("Spin Speed", c.SpinSpeed, 1.0f, -Limits::MaxSpinSpeed, Limits::MaxSpinSpeed, "%.0f deg/s", "Degrees per second it turns around its axis");
				UI::EndPropertyGrid();
			}
			DrawOptionalCurveEditor({ "EffectShapeSize", "Size Over Cycle", "Steady at its set size, or a curve over each cycle",
				"When, from 0 (the cycle's start) to 1 (its end)" }, c.SizeCurve, 1.0f, "The size then, times the shape", CycleSizePresets());
			DrawOptionalGradientEditor({ "EffectShapeColor", "Color Over Cycle", "Steady at its color, or a gradient over each cycle that multiplies it",
				"When, from 0 (the cycle's start) to 1 (its end)" }, c.ColorGradient, CycleColorPresets());
			UI::SectionHeader("Look");
			if (UI::BeginPropertyGrid("EffectShapeLook"))
			{
				UI::PropertyColor("Color", c.Color);
				UI::Property("Intensity", c.Intensity, 0.05f, 0.0f, ParticleEmitterComponent::MaxIntensity, "%.2f", "Brightness; above 1 it glows");
				static const char* const s_Blends[] = { "Additive", "Alpha" };
				int blend = static_cast<int>(c.Blend);
				if (UI::PropertyCombo("Blend", blend, s_Blends, 2, "Additive adds light (energy, magic); Alpha covers what's behind (smoke, dark magic)"))
					c.Blend = static_cast<ParticleBlend>(blend);
				UI::PropertyAsset("Texture", c.TexturePath, AssetType::Texture, "An image over the surface; empty is plain color");
				if (!c.TexturePath.empty())
				{
					UI::PropertyVec2("Tiling", c.Tiling, 0.05f, "Copies of the image around (X) and across (Y)");
					UI::PropertyVec2("Scroll", c.Scroll, 0.01f, "Copies of the image per second it scrolls around (X) and across (Y)");
				}
				UI::PropertySlider("Edge Fade", c.EdgeFade, 0.0f, 0.5f, "%.2f", "How much of each edge across it fades out softly (a ring's inside and outside, a pillar's ends)");
				UI::Property("Rim", c.Rim, 0.05f, 0.0f, Limits::MaxRim, "%.2f",
					"Fades the faces turned toward the camera, so a shield glows at its outline; higher is a thinner rim. 0 is off");
				UI::EndPropertyGrid();
			}
			UI::SectionHeader("Dissolve");
			DrawOptionalCurveEditor({ "EffectShapeDissolve", "Over Cycle", "Steady at Amount, or a curve over each cycle (0 whole, 1 gone)",
				"When, from 0 (the cycle's start) to 1 (its end)" }, c.DissolveCurve, c.Dissolve, "How dissolved then: 0 whole, 1 gone", DissolvePresets(), 1.0f);
			if (UI::BeginPropertyGrid("EffectShapeDissolveLook"))
			{
				if (c.DissolveCurve.empty())
					UI::PropertySlider("Amount", c.Dissolve, 0.0f, 1.0f, "%.2f", "0 whole to 1 gone, eaten away in a noisy pattern");
				UI::PropertySlider("Edge Width", c.DissolveEdgeWidth, 0.0f, 0.5f, "%.2f", "How wide the glowing edge of the dissolve is");
				UI::PropertyColor("Edge Color", c.DissolveEdgeColor, false, "The dissolve edge's color (brightened by Intensity)");
				UI::Property("Scale", c.DissolveScale, 0.05f, Limits::MinDissolveScale, Limits::MaxDissolveScale, "%.2f / m", "Dissolve blobs per meter");
				c.Clamp();
				UI::EndPropertyGrid();
			}
			UI::SectionHeader("Distortion");
			if (UI::BeginPropertyGrid("EffectShapeDistortion"))
			{
				UI::PropertySlider("Amount", c.Distortion, 0.0f, 1.0f, "%.2f",
					"How much it bends what's behind it, like heat haze or a shockwave's ripple; 0 is off. With Intensity 0 it's only the distortion");
				if (c.Distortion > 0.0f)
				{
					UI::Property("Scale", c.DistortionScale, 0.05f, Limits::MinDistortionScale, Limits::MaxDistortionScale, "%.2f / m", "Waves per meter");
					UI::Property("Speed", c.DistortionSpeed, 0.05f, -Limits::MaxDistortionSpeed, Limits::MaxDistortionSpeed, "%.2f / s",
						"How fast the waves drift, in cycles per second");
				}
				c.Clamp();
				UI::EndPropertyGrid();
			}
			if (ImGui::Button(ICON_REFRESH_CW "  Restart"))
				EffectShapeSystem::Play(c);
			ImGui::SameLine();
			char status[64];
			std::snprintf(status, sizeof(status), c.RuntimeFinished ? "Finished" : "%.2f / %.2f s", c.RuntimeTime, c.Duration);
			UI::TextMuted(status);
		});

		DrawComponent<DecalComponent>(m_Editor, entity, ICON_STICKER, "Decal", [&](DecalComponent& c)
		{
			if (UI::BeginPropertyGrid("Decal"))
			{
				UI::PropertyAsset("Texture", c.TexturePath, AssetType::Texture, "The image it projects; empty projects a plain rectangle of color");
				UI::PropertyColor("Color", c.Color, false, "Tint; alpha is the decal's opacity");
				UI::PropertyVec3("Size", c.Size, 1.0f, 0.01f, "Meters: X the image's width, Y how deep it reaches (down the entity's -Y), Z the image's height");
				UI::PropertySlider("Max Angle", c.MaxAngle, DecalComponent::MinMaxAngle, DecalComponent::MaxMaxAngle, "%.0f deg",
					"How far a surface may turn from the decal's up before the decal fades out on it (so it doesn't smear down walls)");
				UI::Property("Sort Order", c.SortOrder, -DecalComponent::MaxSortOrder, DecalComponent::MaxSortOrder, "Higher decals are drawn on top of lower ones");
				c.Clamp();
				UI::EndPropertyGrid();
			}
			// Wrapped, so it fits a narrow Inspector.
			ImGui::PushTextWrapPos(0.0f);
			UI::TextMuted("Projects onto opaque surfaces inside the green box, down the entity's -Y.");
			ImGui::PopTextWrapPos();
		});

		DrawComponent<AudioSourceComponent>(m_Editor, entity, ICON_VOLUME_2, "Audio Source", [&](AudioSourceComponent& c)
		{
			if (UI::BeginPropertyGrid("AudioSource"))
			{
				UI::PropertyAsset("Clip", c.ClipPath, AssetType::Audio);
				UI::PropertySlider("Volume", c.Volume, 0.0f, 2.0f);
				UI::PropertySlider("Pitch", c.Pitch, 0.1f, 3.0f);
				UI::Property("Loop", c.Loop);
				UI::Property("Play On Start", c.PlayOnStart);
				std::vector<const char*> buses;
				int bus = 0;
				for (const std::string& name : AudioEngine::GetBusNames())
				{
					if (name == c.Bus || (name == "Effects" && !AudioEngine::IsBus(c.Bus)))
						bus = static_cast<int>(buses.size());
					buses.push_back(name.c_str());
				}
				if (UI::PropertyCombo("Bus", bus, buses.data(), static_cast<int>(buses.size()), "Mixer bus: its volume is set in Project Settings or by scripts"))
					c.Bus = buses[bus];
				UI::Property("3D Sound", c.Spatial, "Volume and panning follow the listener");
				if (c.Spatial)
				{
					UI::Property("Min Distance", c.MinDistance, 0.05f, 0.01f, 1000.0f, "%.2f");
					UI::Property("Max Distance", c.MaxDistance, 0.1f, 0.01f, 10000.0f, "%.1f");
				}
				UI::EndPropertyGrid();
			}
		});

		// Text inside a UI canvas is screen text: sized in reference pixels and boxed by its UI rect.
		const bool screenText = entity.GetScene()->IsInsideUICanvas(entity);
		DrawComponent<TextComponent>(m_Editor, entity, ICON_TYPE, "Text", [screenText](TextComponent& c)
		{
			if (UI::BeginPropertyGrid("Text"))
			{
				UI::PropertyMultiline("Text", c.Text);
				UI::Property("Rich Text", c.Rich,
					"Godot-style tags shape the text: [b]bold[/b], [i], [u], [s], [color=red], [size=24] or [size=150%], [font=...], "
					"[outline_size=1], [outline_color=...], [shadow], [url=...], [img]...[/img], and the effects [wave], [shake], [rainbow], "
					"[pulse], [fade] and [tornado]. [lb] and [rb] are the brackets themselves. Off, brackets show as typed");
				UI::PropertyAsset("Font", c.FontPath, AssetType::Font, "A .ttf or .otf font; empty uses the built-in font (Inter)");
				if (c.Rich)
				{
					UI::PropertyAsset("Bold Font", c.BoldFontPath, AssetType::Font,
						"Rich text's bold face; empty finds one beside Font named like it (Lato-Bold.ttf beside Lato-Regular.ttf), or Inter's");
					UI::PropertyAsset("Italic Font", c.ItalicFontPath, AssetType::Font, "Rich text's italic face; empty finds one like Bold Font");
					UI::PropertyAsset("Bold Italic Font", c.BoldItalicFontPath, AssetType::Font, "Rich text's bold italic face; empty finds one like Bold Font");
				}
				if (screenText)
					UI::Property("Size", c.Size, 0.5f, 0.0f, 1000.0f, "%.1f", "The height of one em, in reference pixels (a line is about 1.2 em)");
				else
					UI::Property("Size", c.Size, 0.01f, 0.0f, 1000.0f, "%.2f", "The height of one em, in meters (a line is about 1.2 em)");
				UI::PropertyColor("Color", c.Color);
				static const char* const c_Alignments[] = { "Left", "Center", "Right" };
				int alignment = static_cast<int>(c.Alignment);
				if (UI::PropertyCombo("Alignment", alignment, c_Alignments, 3))
					c.Alignment = static_cast<TextAlignment>(alignment);
				static const char* const c_VerticalAlignments[] = { "Top", "Middle", "Bottom" };
				int verticalAlignment = static_cast<int>(c.VerticalAlignment);
				if (UI::PropertyCombo("Vertical Alignment", verticalAlignment, c_VerticalAlignments, 3))
					c.VerticalAlignment = static_cast<TextVerticalAlignment>(verticalAlignment);
				if (!screenText && UI::PropertyVec2("Box Size", c.BoxSize, 0.01f, "Width and height of the text's box, in meters; 0 sizes it to the text"))
					c.BoxSize = glm::max(c.BoxSize, glm::vec2(0.0f));
				UI::Property("Wrap", c.Wrap, screenText ? "Wrap lines at the UI rect's width" : "Wrap lines at the box's width");
				static const char* const c_Overflows[] = { "Visible", "Clip", "Ellipsis" };
				int overflow = static_cast<int>(c.Overflow);
				if (UI::PropertyCombo("Overflow", overflow, c_Overflows, 3, "Text past the box: drawn anyway, cut at the box, or ended with \"...\""))
					c.Overflow = static_cast<TextOverflow>(overflow);
				UI::Property("Line Spacing", c.LineSpacing, 0.01f, 0.0f, 10.0f, "%.2f");
				UI::PropertySlider("Outline Width", c.OutlineWidth, 0.0f, 0.1f, "%.3f", "In ems");
				if (c.OutlineWidth > 0.0f)
					UI::PropertyColor("Outline Color", c.OutlineColor);
				if (!screenText)
					UI::Property("Face Camera", c.FaceCamera, "Always turned toward the camera, like a name over a character");
				else
				{
					UI::Property("Theme Color", c.ThemeColor, "Take the color from the canvas's theme (for its widget's state) instead of Color");
					static const char* const c_Styles[] = { "None", "Title", "Heading", "Body", "Caption" };
					int style = static_cast<int>(c.Style);
					if (UI::PropertyCombo("Style", style, c_Styles, 5,
						"A text style of the canvas's theme. It sets the size and font, and the color too when Theme Color is on; "
						"None uses this text's own Size and Font"))
						c.Style = static_cast<UITextStyleKind>(style);
				}
				if (UI::Property("Visible Characters", c.VisibleCharacters, -1, 1000000,
					"How many characters show from the start: a typewriter. -1 shows them all"))
					c.VisibleCharacters = std::max(c.VisibleCharacters, -1);
				if (UI::Property("Typing Speed", c.TypingSpeed, 0.5f, 0.0f, 10000.0f, "%.1f",
					"Characters a second Visible Characters grows by while the game runs, until all show (then it's -1 and scripts hear 'typed'). "
					"Set Visible Characters to 0 to type from the start; 0 for no typing"))
					c.TypingSpeed = std::clamp(c.TypingSpeed, 0.0f, 10000.0f);
				UI::Property("Visible", c.Visible);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<UICanvasComponent>(m_Editor, entity, ICON_MONITOR, "UI Canvas", [](UICanvasComponent& c)
		{
			if (UI::BeginPropertyGrid("UICanvas"))
			{
				if (UI::PropertyVec2("Reference Size", c.ReferenceSize, 1.0f, "The screen size this UI is designed for, in reference pixels"))
					c.ReferenceSize = glm::max(c.ReferenceSize, glm::vec2(1.0f));
				static const char* const c_ScaleModes[] = { "Fit Height", "Fit Width", "Expand", "Constant Pixels" };
				int scaleMode = static_cast<int>(c.ScaleMode);
				if (UI::PropertyCombo("Scale Mode", scaleMode, c_ScaleModes, 4,
					"How the reference size meets the screen: fill its height, fill its width, fit all of it, or one pixel per pixel"))
					c.ScaleMode = static_cast<UIScaleMode>(scaleMode);
				UI::Property("Sort Order", c.SortOrder, 0, 0, "Canvases with a higher sort order draw on top");
				UI::Property("Visible", c.Visible);
				UI::Property("Modal", c.Modal, "While shown, it takes every key, button and click: the game and other UI get nothing (pause menus, dialogs)");
				UI::PropertyAsset("Theme", c.Theme, AssetType::Theme, "A .btheme file its widgets are drawn with; empty uses the game's theme (Project Settings > Game UI)");
				UI::EndPropertyGrid();
			}
		});

		// Inside a layout container the rect's place comes from the layout, and only its sizing matters.
		const Entity parent = entity.GetParent();
		const bool inLayout = parent && parent.HasComponent<UILayoutComponent>();
		DrawComponent<UIRectComponent>(m_Editor, entity, ICON_SCAN, "UI Rect", [this, inLayout, entity](UIRectComponent& c)
		{
			if (UI::BeginPropertyGrid("UIRect"))
			{
				if (inLayout)
				{
					static const char* const c_Sizings[] = { "Fixed", "Fill" };
					int widthSizing = static_cast<int>(c.WidthSizing), heightSizing = static_cast<int>(c.HeightSizing);
					if (UI::PropertyCombo("Width", widthSizing, c_Sizings, 2, "Fixed: its own width (Size). Fill: a share of the space left over"))
						c.WidthSizing = static_cast<UISizing>(widthSizing);
					if (UI::PropertyCombo("Height", heightSizing, c_Sizings, 2, "Fixed: its own height (Size). Fill: a share of the space left over"))
						c.HeightSizing = static_cast<UISizing>(heightSizing);
				}
				glm::vec2 position = GetUIRectPosition(c.Pivot, c.OffsetMin, c.OffsetMax);
				if (UI::PropertyVec2("Position", position, 1.0f, "Where the pivot sits relative to the anchors, in reference pixels"))
					SetUIRectPosition(c.Pivot, c.OffsetMin, c.OffsetMax, position);
				glm::vec2 size = GetUIRectSize(c.OffsetMin, c.OffsetMax);
				if (UI::PropertyVec2("Size", size, 1.0f, "In reference pixels; with stretching anchors, added to the stretched size"))
					SetUIRectSize(c.Pivot, c.OffsetMin, c.OffsetMax, size);
				int preset = 0;
				if (!inLayout && UI::PropertyAnchorPreset("Anchors", c.AnchorMin, c.AnchorMax, preset,
					"Where in its parent the rect is attached: a point it keeps its distance from, or edges it stretches with"))
				{
					const bool moveRect = ImGui::GetIO().KeyShift;
					ApplyUIAnchorPreset(entity, static_cast<UIAnchorPreset>(preset), moveRect);
					m_Editor.CommitChange(moveRect ? "Move UI rect to anchors" : "UI anchor preset");
				}
				if (UI::PropertyVec2("Anchor Min", c.AnchorMin, 0.01f, "The parent's point the top-left corner follows: (0, 0) top-left, (1, 1) bottom-right"))
					c.AnchorMin = glm::clamp(c.AnchorMin, 0.0f, 1.0f);
				if (UI::PropertyVec2("Anchor Max", c.AnchorMax, 0.01f, "The parent's point the bottom-right corner follows; different anchors stretch with the parent"))
					c.AnchorMax = glm::clamp(c.AnchorMax, 0.0f, 1.0f);
				if (UI::PropertyVec2("Pivot", c.Pivot, 0.01f, "The point of the rect that stays put when its size changes: (0, 0) top-left, (1, 1) bottom-right"))
					c.Pivot = glm::clamp(c.Pivot, 0.0f, 1.0f);
				UI::PropertyVec2("Offset Min", c.OffsetMin, 1.0f, "The top-left corner's distance from Anchor Min, in reference pixels");
				UI::PropertyVec2("Offset Max", c.OffsetMax, 1.0f, "The bottom-right corner's distance from Anchor Max, in reference pixels");
				UI::Property("Visible", c.Visible, "Hidden rects hide everything under them too");
				UI::Property("Interactable", c.Interactable, "Whether the pointer and focus can reach it and what is under it");
				UI::Property("Focusable", c.Focusable, "Can take keyboard and gamepad focus (Tab, arrows, d-pad)");
				UI::Property("Style Class", c.StyleClass, "A named style of the canvas's theme, like primary or danger; empty for the plain style");
				UI::PropertyMultiline("Tooltip", c.Tooltip, 2,
					"Shown in a small box by the pointer once it rests here (for the theme's tooltip delay); empty for none");
				UI::Property("Accessible Name", c.AccessibleName,
					"What screen readers call it; empty uses its text (or its first child's, for a button). Name sliders and image buttons here");
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<UIImageComponent>(m_Editor, entity, ICON_IMAGE, "UI Image", [](UIImageComponent& c)
		{
			if (UI::BeginPropertyGrid("UIImage"))
			{
				UI::PropertyAsset("Texture", c.TexturePath, AssetType::Texture, "An image stretched over the rect; empty draws a plain color");
				UI::Property("Theme Style", c.ThemeStyle,
					"Draw in the canvas theme's style: its widget's (Button, Dropdown, Text Input) for its state, or the theme's Panel. "
					"The color, corners and border follow the theme, so a theme switch restyles it");
				if (!c.ThemeStyle)
				{
					UI::PropertyColor("Color", c.Color, false, "Multiplies the texture");
					if (UI::Property("Corner Radius", c.CornerRadius, 0.5f, 0.0f, 10000.0f, "%.1f", "In reference pixels"))
						c.CornerRadius = std::max(c.CornerRadius, 0.0f);
					if (UI::Property("Border Width", c.BorderWidth, 0.25f, 0.0f, 10000.0f, "%.1f", "In reference pixels, drawn inside the rect"))
						c.BorderWidth = std::max(c.BorderWidth, 0.0f);
					if (c.BorderWidth > 0.0f)
						UI::PropertyColor("Border Color", c.BorderColor);
				}
				if (!c.TexturePath.empty() && UI::PropertyVec4("9-Slice Border", c.SliceBorder, 0.25f,
					"Left, top, right and bottom edges of the texture, in texture pixels, that keep their size while the middle stretches"))
					c.SliceBorder = glm::max(c.SliceBorder, glm::vec4(0.0f));
				UI::Property("Visible", c.Visible);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<UIButtonComponent>(m_Editor, entity, ICON_MOUSE_POINTER_CLICK, "UI Button", [entity](UIButtonComponent& c)
		{
			// Each color shows what the button uses: its own, or its theme's until it is changed here.
			Entity owner = entity;
			const auto* rect = owner.TryGetComponent<UIRectComponent>();
			const Ref<const UITheme> theme = owner.GetScene()->GetUIThemeFor(owner);
			const UIWidgetStyle& style = theme->Get(UIThemeWidget::Button, rect ? rect->StyleClass : std::string());
			const auto colorProperty = [&](const char* label, std::optional<glm::vec4>& color, UIWidgetState state, const char* tooltip)
			{
				glm::vec4 value = c.GetColor(state, style);
				const std::string help = std::string(tooltip) + (color ? "" : ". From the theme until you change it");
				if (UI::PropertyColor(label, value, false, help.c_str()))
					color = value;
			};
			if (UI::BeginPropertyGrid("UIButton"))
			{
				colorProperty("Normal Color", c.NormalColor, UIWidgetState::Normal, "Its UI Image's color when nothing is happening");
				colorProperty("Hover Color", c.HoverColor, UIWidgetState::Hover, "Under the pointer");
				colorProperty("Pressed Color", c.PressedColor, UIWidgetState::Pressed, "Held down");
				colorProperty("Disabled Color", c.DisabledColor, UIWidgetState::Disabled, "When its UI Rect is not interactable");
				UI::EndPropertyGrid();
			}
			const bool themed = !c.NormalColor && !c.HoverColor && !c.PressedColor && !c.DisabledColor;
			ImGui::BeginDisabled(themed);
			if (ImGui::Button(ICON_PALETTE "  Use the Theme's Colors", ImVec2(-FLT_MIN, 0.0f)))
				c = UIButtonComponent();
			ImGui::EndDisabled();
		});

		DrawComponent<UIToggleComponent>(m_Editor, entity, ICON_SQUARE_CHECK, "UI Toggle", [](UIToggleComponent& c)
		{
			if (UI::BeginPropertyGrid("UIToggle"))
			{
				UI::Property("On", c.On);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<UISliderComponent>(m_Editor, entity, ICON_SLIDERS_HORIZONTAL, "UI Slider", [](UISliderComponent& c)
		{
			if (UI::BeginPropertyGrid("UISlider"))
			{
				bool changed = UI::Property("Min", c.Min, 0.01f, 0.0f, 0.0f, "%.3f");
				changed |= UI::Property("Max", c.Max, 0.01f, 0.0f, 0.0f, "%.3f");
				changed |= UI::Property("Step", c.Step, 0.01f, 0.0f, 0.0f, "%.3f", "Values snap to steps from Min; 0 for any value");
				changed |= UI::PropertySlider("Value", c.Value, std::min(c.Min, c.Max), std::max(c.Min, c.Max), "%.3f");
				if (changed)
				{
					c.Step = std::max(c.Step, 0.0f);
					c.Value = SnapUISliderValue(c.Value, c.Min, c.Max, c.Step);
				}
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<UIDropdownComponent>(m_Editor, entity, ICON_CHEVRONS_UP_DOWN, "UI Dropdown", [](UIDropdownComponent& c)
		{
			if (UI::BeginPropertyGrid("UIDropdown"))
			{
				std::string lines;
				for (size_t i = 0; i < c.Options.size(); i++)
					lines += (i > 0 ? "\n" : "") + c.Options[i];
				if (UI::PropertyMultiline("Options", lines, 4, "One option per line"))
				{
					c.Options.clear();
					size_t start = 0;
					while (start <= lines.size())
					{
						const size_t end = std::min(lines.find('\n', start), lines.size());
						c.Options.push_back(lines.substr(start, end - start));
						start = end + 1;
					}
					if (c.Options.size() == 1 && c.Options[0].empty())
						c.Options.clear();
				}
				const int last = static_cast<int>(c.Options.size()) - 1;
				if (UI::Property("Selected", c.Selected, -1, std::max(last, -1), "The selected option's index; -1 for none"))
					c.Selected = std::clamp(c.Selected, -1, last);
				c.Selected = std::min(c.Selected, last);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<UITextInputComponent>(m_Editor, entity, ICON_TEXT_CURSOR_INPUT, "UI Text Input", [](UITextInputComponent& c)
		{
			if (UI::BeginPropertyGrid("UITextInput"))
			{
				UI::Property("Placeholder", c.Placeholder, "Shown, dimmed, while the text is empty. The text itself is the Text component's");
				UI::Property("Multi Line", c.MultiLine, "Enter starts a new line; Ctrl+Enter submits");
				UI::Property("Password", c.Password, "Shows a bullet per character, on one line, and can't be copied");
				if (UI::Property("Max Length", c.MaxLength, 0, 100000, "The most characters it takes; 0 for no limit"))
					c.MaxLength = std::max(c.MaxLength, 0);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<UIBindingComponent>(m_Editor, entity, ICON_GAMEPAD_2, "UI Binding", [](UIBindingComponent& c)
		{
			if (UI::BeginPropertyGrid("UIBinding"))
			{
				// The project's actions, plus the one set if the project no longer has it.
				std::vector<std::string> actions;
				for (const auto& [name, bindings] : InputMap::GetActions())
					actions.push_back(name);
				if (!c.Action.empty() && std::find(actions.begin(), actions.end(), c.Action) == actions.end())
					actions.push_back(c.Action);
				std::vector<const char*> names;
				for (const std::string& name : actions)
					names.push_back(name.c_str());
				int selected = static_cast<int>(std::find(actions.begin(), actions.end(), c.Action) - actions.begin());
				if (selected >= static_cast<int>(actions.size()))
					selected = -1;
				if (UI::PropertyCombo("Action", selected, names.data(), static_cast<int>(names.size()),
					"The input action the player rebinds with this button (Project Settings > Input actions)") && selected >= 0)
					c.Action = actions[static_cast<size_t>(selected)];
				static const char* const c_Kinds[] = { "Keyboard and Mouse", "Gamepad", "Reset All" };
				int kind = static_cast<int>(c.Kind);
				if (UI::PropertyCombo("Kind", kind, c_Kinds, 3,
					"Keyboard and Mouse or Gamepad: shows the action's input of that kind, and clicked, waits for the next one pressed. "
					"Reset All: clicked, puts every action back to the project's"))
					c.Kind = static_cast<UIBindingKind>(kind);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<UILayoutComponent>(m_Editor, entity, ICON_LAYOUT_GRID, "UI Layout", [](UILayoutComponent& c)
		{
			if (UI::BeginPropertyGrid("UILayout"))
			{
				static const char* const c_Directions[] = { "Vertical", "Horizontal", "Grid" };
				int direction = static_cast<int>(c.Direction);
				if (UI::PropertyCombo("Direction", direction, c_Directions, 3, "One under another, side by side, or in a grid filling rows left to right"))
					c.Direction = static_cast<UILayoutDirection>(direction);
				if (c.Direction == UILayoutDirection::Grid && UI::Property("Columns", c.Columns, 1, 64))
					c.Columns = std::max(c.Columns, 1);
				if (UI::Property("Spacing", c.Spacing, 0.5f, 0.0f, 10000.0f, "%.1f", "Reference pixels between children"))
					c.Spacing = std::max(c.Spacing, 0.0f);
				if (UI::PropertyVec4("Padding", c.Padding, 0.5f, "Left, top, right and bottom, in reference pixels"))
					c.Padding = glm::max(c.Padding, glm::vec4(0.0f));
				static const char* const c_Alignments[] = { "Start", "Center", "End" };
				int mainAlignment = static_cast<int>(c.MainAlignment), crossAlignment = static_cast<int>(c.CrossAlignment);
				if (UI::PropertyCombo("Main Alignment", mainAlignment, c_Alignments, 3, "Where the children sit along the direction when none fills"))
					c.MainAlignment = static_cast<UIAlignment>(mainAlignment);
				if (UI::PropertyCombo("Cross Alignment", crossAlignment, c_Alignments, 3, "Where a child that doesn't fill sits across the direction"))
					c.CrossAlignment = static_cast<UIAlignment>(crossAlignment);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<UIScrollComponent>(m_Editor, entity, ICON_LAYERS, "UI Scroll", [](UIScrollComponent& c)
		{
			if (UI::BeginPropertyGrid("UIScroll"))
			{
				UI::Property("Horizontal", c.Horizontal);
				UI::Property("Vertical", c.Vertical);
				if (UI::PropertyVec2("Scroll Position", c.ScrollPosition, 1.0f, "In reference pixels; kept in range"))
					c.ScrollPosition = glm::max(c.ScrollPosition, glm::vec2(0.0f));
				if (UI::Property("Wheel Speed", c.WheelSpeed, 1.0f, 0.0f, 10000.0f, "%.0f", "Reference pixels per wheel notch"))
					c.WheelSpeed = std::max(c.WheelSpeed, 0.0f);
				UI::Property("Show Scrollbars", c.ShowScrollbars);
				UI::EndPropertyGrid();
			}
		});

		DrawComponent<AudioListenerComponent>(m_Editor, entity, ICON_MUSIC, "Audio Listener", [](AudioListenerComponent& c)
		{
			if (UI::BeginPropertyGrid("AudioListener"))
			{
				UI::Property("Active", c.Active, "Without an active listener, the primary camera hears the scene");
				UI::EndPropertyGrid();
			}
		});

		// Add component, below the cards (design F).
		ImGui::Spacing();
		{
			const float height = std::round(34.0f * scale);
			const ImVec2 start = ImGui::GetCursorScreenPos();
			const ImVec2 size(ImGui::GetContentRegionAvail().x, height);
			if (ImGui::InvisibleButton("##AddComponentButton", size))
			{
				m_ComponentFilter.clear();
				ImGui::OpenPopup("##AddComponent");
			}
			const bool hovered = ImGui::IsItemHovered();
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			const ImVec2 end(start.x + size.x, start.y + size.y);
			const float rounding = 9.0f * scale;
			if (hovered)
				drawList->AddRectFilled(start, end, Theme::WithAlpha(Theme::Hover, 120), rounding);
			// A dashed outline: short strokes along each edge.
			const float dash = 5.0f * scale, gap = 4.0f * scale;
			const ImU32 border = hovered ? Theme::Neutral : Theme::BorderStrong;
			for (float x = start.x + rounding; x < end.x - rounding; x += dash + gap)
			{
				const float to = std::min(x + dash, end.x - rounding);
				drawList->AddLine(ImVec2(x, start.y + 0.5f), ImVec2(to, start.y + 0.5f), border);
				drawList->AddLine(ImVec2(x, end.y - 0.5f), ImVec2(to, end.y - 0.5f), border);
			}
			for (float y = start.y + rounding; y < end.y - rounding; y += dash + gap)
			{
				const float to = std::min(y + dash, end.y - rounding);
				drawList->AddLine(ImVec2(start.x + 0.5f, y), ImVec2(start.x + 0.5f, to), border);
				drawList->AddLine(ImVec2(end.x - 0.5f, y), ImVec2(end.x - 0.5f, to), border);
			}
			const float corner = rounding - 0.5f;
			constexpr float c_Pi = 3.14159265f;
			drawList->PathArcTo(ImVec2(start.x + rounding, start.y + rounding), corner, c_Pi, c_Pi * 1.5f);
			drawList->PathStroke(border);
			drawList->PathArcTo(ImVec2(end.x - rounding, start.y + rounding), corner, c_Pi * 1.5f, c_Pi * 2.0f);
			drawList->PathStroke(border);
			drawList->PathArcTo(ImVec2(end.x - rounding, end.y - rounding), corner, 0.0f, c_Pi * 0.5f);
			drawList->PathStroke(border);
			drawList->PathArcTo(ImVec2(start.x + rounding, end.y - rounding), corner, c_Pi * 0.5f, c_Pi);
			drawList->PathStroke(border);
			ImGui::PushFont(Theme::GetFonts().SemiBold, 0.0f);
			const char* label = ICON_PLUS "  Add component";
			const ImVec2 labelSize = ImGui::CalcTextSize(label);
			drawList->AddText(ImVec2(start.x + (size.x - labelSize.x) * 0.5f, start.y + (size.y - labelSize.y) * 0.5f),
				hovered ? Theme::Text : Theme::TextMuted, label);
			ImGui::PopFont();
		}
		if (ImGui::BeginPopup("##AddComponent"))
		{
			DrawAddComponentMenu(entity);
			ImGui::EndPopup();
		}

		ImGui::Spacing();
		ImGui::PopID();
		ImGui::EndChild();
	}

	bool InspectorPanel::DrawPrefabSection(Entity entity)
	{
		Entity copy = PrefabInstances::FindCopy(entity);
		const PrefabComponent* plain = copy ? nullptr : entity.TryGetComponent<PrefabComponent>();
		if (!copy && !plain)
			return false;
		const bool editing = m_Editor.GetSceneState() == SceneState::Edit;

		// The buttons only choose; it's done after the section is drawn, since most of them make the
		// copy again and the entities drawn here would be gone.
		enum class Action { None, Link, Open, Apply, RevertAll, Unlink, RevertOne };
		Action action = Action::None;
		PrefabInstances::Override revert;

		UI::BeginComponentCard();
		ImGui::Spacing();
		const std::string prefabPath = plain ? plain->PrefabPath : copy.GetComponent<PrefabComponent>().PrefabPath;
		if (plain)
		{
			// A copy from a scene made before 0.10: saved whole, not following its file.
			ImGui::TextUnformatted(ICON_PACKAGE "  Copy of a prefab, not linked");
			UI::TextMutedWrapped(prefabPath.c_str());
			ImGui::BeginDisabled(!editing);
			if (ImGui::Button(ICON_LINK "  Link to Prefab"))
				action = Action::Link;
			ImGui::EndDisabled();
			UI::Tooltip("Links this copy to its prefab: it follows the file from now on, and what differs here is kept as overrides.");
		}
		else
		{
			const bool expanded = copy.GetComponent<PrefabComponent>().Unexpanded.empty();
			if (copy == entity)
				ImGui::TextUnformatted(ICON_PACKAGE "  Prefab copy");
			else
				ImGui::Text(ICON_PACKAGE "  Part of '%s', a prefab copy", copy.GetName().c_str());
			UI::TextMutedWrapped(prefabPath.c_str());
			if (!expanded)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
				ImGui::TextWrapped(ICON_TRIANGLE_ALERT "  The prefab file can't be read. This copy keeps everything it had and is saved back the same way, so it comes back when the file does.");
				ImGui::PopStyleColor();
			}

			// The buttons go on as few lines as the Inspector's width allows.
			const float lineEnd = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
			bool firstButton = true;
			auto place = [&](const char* label)
			{
				const float width = ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
				if (!firstButton)
				{
					ImGui::SameLine();
					if (ImGui::GetCursorScreenPos().x + width > lineEnd)
						ImGui::NewLine();
				}
				firstButton = false;
				return label;
			};
			ImGui::BeginDisabled(!editing);
			ImGui::BeginDisabled(!expanded);
			if (ImGui::Button(place(ICON_EXTERNAL_LINK "  Open")))
				action = Action::Open;
			UI::Tooltip("Opens the prefab in place of the scene, to change it for every copy.");
			if (ImGui::Button(place(ICON_UPLOAD "  Apply to Prefab")))
				action = Action::Apply;
			UI::Tooltip("Writes this copy, as it is now, into its prefab file. Every copy of the prefab shows it. Undo writes the file back.");
			if (ImGui::Button(place(ICON_UNDO_2 "  Revert All")))
				action = Action::RevertAll;
			UI::Tooltip("Makes this copy the same as its prefab again. Its name, position, rotation and group stay.");
			ImGui::EndDisabled();
			if (ImGui::Button(place(ICON_UNLINK "  Unlink")))
				action = Action::Unlink;
			UI::Tooltip("Turns this copy into ordinary entities that no longer follow the prefab, looking as they do now.");
			ImGui::EndDisabled();

			if (expanded)
			{
				const double now = ImGui::GetTime();
				if (m_PrefabOverrides.Copy != copy.GetUUID() || now - m_PrefabOverrides.Time > 0.25)
				{
					m_PrefabOverrides.Copy = copy.GetUUID();
					m_PrefabOverrides.Time = now;
					m_PrefabOverrides.List = PrefabInstances::ListOverrides(copy);
				}
				const std::vector<PrefabInstances::Override>& list = m_PrefabOverrides.List;
				ImGui::Spacing();
				if (list.empty())
				{
					UI::TextMuted("Same as the prefab.");
				}
				else
				{
					const std::string title = "Overrides (" + std::to_string(list.size()) + ")###PrefabOverrides";
					if (ImGui::TreeNodeEx(title.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen))
					{
						for (size_t i = 0; i < list.size(); i++)
						{
							const PrefabInstances::Override& item = list[i];
							ImGui::PushID(static_cast<int>(i));
							const bool kept = item.Type == PrefabInstances::Override::Kind::Kept;
							std::string line = (item.Entity.empty() ? std::string("(gone)") : item.Entity) + "  " + item.What;
							if (kept)
								line += "  (not in the prefab now)";
							ImGui::AlignTextToFramePadding();
							if (kept)
								UI::TextMuted(line.c_str());
							else
								ImGui::TextUnformatted(line.c_str());
							ImGui::SameLine(std::max(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ImGui::GetFrameHeight(), ImGui::GetCursorPosX()));
							ImGui::BeginDisabled(!editing);
							const char* tip = item.Type == PrefabInstances::Override::Kind::Removed ? "Bring this part back"
								: item.Type == PrefabInstances::Override::Kind::Added ? "Remove this entity, which the prefab doesn't have"
								: "Revert this to the prefab's value";
							if (UI::IconButton(ICON_UNDO_2, tip))
							{
								action = Action::RevertOne;
								revert = item;
							}
							ImGui::EndDisabled();
							ImGui::PopID();
						}
						ImGui::TreePop();
					}
				}
			}
		}
		ImGui::Spacing();
		UI::EndComponentCard();
		ImGui::Spacing();

		if (action == Action::None)
			return false;
		std::string error;
		bool done = false;
		switch (action)
		{
			case Action::Link: done = m_Editor.LinkPrefab(entity, error); break;
			case Action::Open: done = m_Editor.OpenPrefab(prefabPath, error); break;
			case Action::Apply: done = m_Editor.ApplyPrefab(copy, error); break;
			case Action::RevertAll: done = m_Editor.RevertPrefab(copy, error); break;
			case Action::Unlink: done = m_Editor.UnlinkPrefab(copy, error); break;
			case Action::RevertOne: done = m_Editor.RevertPrefabOverride(copy, revert, error); break;
			case Action::None: break;
		}
		if (!done && !error.empty())
			m_Editor.ShowMessage(error);
		m_PrefabOverrides.Time = -1.0;
		return done;
	}

	void InspectorPanel::DrawTags(Entity entity)
	{
		TagComponent& component = entity.GetComponent<TagComponent>();
		if (entity.GetUUID() != m_TagEntity)
		{
			m_TagEntity = entity.GetUUID();
			m_NewTag.clear();
			m_TagProblem.clear();
		}
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("Tags");
		ImGui::SetItemTooltip("Groups this entity belongs to, such as \"enemy\" or \"pickup\". Scripts find them all with "
			"find_tagged(\"enemy\") (ForgeScript: everything tagged \"enemy\"). Click a tag to remove it.");

		// The tags flow along the line like words, then the field to add one. The cursor is at the start
		// of a line here, so the room it has is the line's whole width.
		const float lineEnd = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
		const ImGuiStyle& style = ImGui::GetStyle();
		const auto sameLineIfItFits = [&](float width)
		{
			if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= lineEnd)
				ImGui::SameLine();
		};
		std::string removed;
		for (const std::string& tag : component.Tags)
		{
			const std::string label = tag + "  " ICON_X;
			sameLineIfItFits(ImGui::CalcTextSize(label.c_str()).x + style.FramePadding.x * 2.0f);
			ImGui::PushID(tag.c_str());
			if (ImGui::SmallButton(label.c_str()))
				removed = tag;
			ImGui::SetItemTooltip("Remove the tag \"%s\"", tag.c_str());
			ImGui::PopID();
		}
		if (!removed.empty())
		{
			EntityTags::RemoveTag(component, removed);
			m_Editor.CommitChange("Remove tag");
		}

		if (component.Tags.size() < EntityTags::MaxTagsPerEntity)
		{
			const float fieldWidth = 140.0f * Theme::GetScale();
			sameLineIfItFits(fieldWidth);
			ImGui::SetNextItemWidth(std::min(fieldWidth, ImGui::GetContentRegionAvail().x));
			if (ImGui::InputTextWithHint("##NewTag", "Add a tag", &m_NewTag, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				const std::string tag = EntityTags::Trim(m_NewTag);
				m_TagProblem = EntityTags::CheckTag(tag).value_or("");
				if (m_TagProblem.empty())
				{
					if (EntityTags::AddTag(component, tag))
						m_Editor.CommitChange("Add tag");
					m_NewTag.clear();
				}
				// Enter adds the tag and keeps typing in the field, for the next one.
				ImGui::SetKeyboardFocusHere(-1);
			}
			else if (ImGui::IsItemEdited())
			{
				m_TagProblem.clear();
			}
		}
		if (!m_TagProblem.empty())
		{
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Error));
			ImGui::TextWrapped("%s.", m_TagProblem.c_str());
			ImGui::PopStyleColor();
		}
	}

	void InspectorPanel::DrawSpriteAnimator(Entity entity, SpriteAnimatorComponent& c)
	{
		const Ref<SpriteFrames> frames = c.FramesPath.empty() ? nullptr : AssetManager::GetSpriteFrames(c.FramesPath);
		if (UI::BeginPropertyGrid("SpriteAnimator"))
		{
			UI::PropertyAsset("Frames", c.FramesPath, AssetType::SpriteFrames,
				"The sprite frames (.bspriteframes) its clips come from. Make them with the Content panel's + > Sprite Frames, or right-click an image > Create Sprite Frames");
			if (frames && !frames->GetClips().empty())
			{
				// "First Clip" is an empty Clip; a name the set doesn't have stays listed, marked missing.
				std::vector<std::string> names = { "First Clip" };
				int selected = 0;
				for (const SpriteClip& clip : frames->GetClips())
				{
					if (clip.Name == c.Clip)
						selected = static_cast<int>(names.size());
					names.push_back(clip.Name);
				}
				if (selected == 0 && !c.Clip.empty())
				{
					selected = static_cast<int>(names.size());
					names.push_back(c.Clip + " (missing)");
				}
				std::vector<const char*> items;
				for (const std::string& name : names)
					items.push_back(name.c_str());
				if (UI::PropertyCombo("Clip", selected, items.data(), static_cast<int>(items.size()), "The clip played (or shown) when the game starts"))
				{
					if (selected == 0)
						c.Clip.clear();
					else if (selected <= static_cast<int>(frames->GetClips().size()))
						c.Clip = frames->GetClips()[static_cast<size_t>(selected - 1)].Name;
				}
			}
			else
				UI::Property("Clip", c.Clip, "The clip played (or shown) when the game starts; empty plays the set's first");
			// Shown counted from 1, as the Sprite Frames editor and ForgeScript count frames; saved from 0.
			int startFrame = c.StartFrame + 1;
			if (UI::Property("Start Frame", startFrame, 1, static_cast<int>(SpriteClip::MaxFrames),
				"The frame the clip starts on (the first is 1), and the one shown here while editing"))
				c.StartFrame = startFrame - 1;
			UI::Property("Play On Start", c.PlayOnStart, "Starts the clip when the game starts; otherwise it shows the start frame until a script plays one");
			UI::PropertySlider("Speed", c.Speed, -SpriteAnimatorComponent::MaxSpeed, SpriteAnimatorComponent::MaxSpeed, "%.2f", "Times as fast; negative plays backward");
			// The preview plays here without changing the scene: nothing it does is saved or undone.
			if (frames && m_Editor.GetSceneState() == SceneState::Edit)
				UI::Property("Preview", c.RuntimePreview, "Plays the clip in the viewport while the game isn't running");
			if (m_Editor.GetSceneState() != SceneState::Edit && c.RuntimeFrames && c.RuntimeClip >= 0
				&& static_cast<size_t>(c.RuntimeClip) < c.RuntimeFrames->GetClips().size())
			{
				const SpriteClip& clip = c.RuntimeFrames->GetClips()[c.RuntimeClip];
				char state[320];
				std::snprintf(state, sizeof(state), "%s, frame %d of %zu%s", clip.Name.c_str(), c.RuntimeState.Frame + 1, clip.Frames.size(),
					c.RuntimeState.Playing ? "" : (c.RuntimeState.Ended ? " (ended)" : " (paused)"));
				UI::PropertyText("Now", state);
			}
			UI::EndPropertyGrid();
		}

		if (!entity.HasComponent<SpriteRendererComponent>())
		{
			UI::TextMuted("It plays on a Sprite Renderer: add one to this entity to see it.");
			if (ImGui::Button(ICON_PLUS "  Add Sprite Renderer", ImVec2(-FLT_MIN, 0.0f)))
			{
				entity.AddComponent<SpriteRendererComponent>().Filter = TextureFilter::Nearest;
				m_Editor.CommitChange("Add Sprite Renderer");
			}
		}
		if (c.FramesPath.empty())
			UI::TextMuted("Choose its Frames: a .bspriteframes file of clips.");
		else if (!frames)
			UI::TextMuted("Its frames could not be read: see the Console.");
		else if (frames->GetClips().empty())
			UI::TextMuted("Its frames have no clips yet: add one under Sprite Frames Settings.");
		else if (!c.Clip.empty() && frames->FindClip(c.Clip) < 0)
			UI::TextMuted("Its set has no clip with that name, so the sprite shows its own image.");
		if (frames && ImGui::TreeNodeEx("Sprite Frames Settings", ImGuiTreeNodeFlags_SpanAvailWidth))
		{
			m_SpriteFramesEditor.Draw(frames, c.FramesPath, c.Clip);
			ImGui::TreePop();
		}
	}

	void InspectorPanel::DrawAnimator(Entity entity, AnimatorComponent& c)
	{
		const MeshRendererComponent* meshRenderer = entity.TryGetComponent<MeshRendererComponent>();
		const MeshSkin* skin = meshRenderer && meshRenderer->RuntimeMesh ? meshRenderer->RuntimeMesh->GetSkin() : nullptr;
		// The mesh's clips and those retargeted from other models.
		const std::vector<Ref<AnimationClip>> noClips;
		const std::vector<Ref<AnimationClip>>& clips = skin ? AnimatorSystem::GetClips(c, *skin) : noClips;
		const bool hasClips = !clips.empty();
		if (UI::BeginPropertyGrid("Animator"))
		{
			// With states, the state machine chooses what plays: Clip and Loop are the states' own.
			ImGui::BeginDisabled(!c.States.empty());
			if (hasClips)
			{
				// "First Clip" is an empty Clip; then the clips and the blend spaces. A name that's neither stays
				// listed, marked missing.
				std::vector<std::string> names = { "First Clip" };
				for (const Ref<AnimationClip>& clip : clips)
					names.push_back(clip->GetName());
				for (const BlendSpace& space : c.BlendSpaces)
					names.push_back(space.Name);
				const size_t choices = names.size();
				int selected = 0;
				for (size_t n = 1; n < choices; n++)
				{
					if (names[n] == c.Clip && selected == 0)
						selected = static_cast<int>(n);
				}
				if (selected == 0 && !c.Clip.empty())
				{
					selected = static_cast<int>(names.size());
					names.push_back(c.Clip + " (missing)");
				}
				std::vector<const char*> items;
				for (const std::string& name : names)
					items.push_back(name.c_str());
				if (UI::PropertyCombo("Clip", selected, items.data(), static_cast<int>(items.size()), "The clip or blend space played when the game starts"))
				{
					if (selected == 0)
						c.Clip.clear();
					else if (selected < static_cast<int>(choices))
						c.Clip = names[static_cast<size_t>(selected)];
				}
			}
			else
				UI::Property("Clip", c.Clip, "The clip played when the game starts; empty plays the mesh's first");
			UI::Property("Play On Start", c.PlayOnStart, "Starts the clip when the game starts; otherwise scripts play one");
			UI::Property("Loop", c.Loop);
			ImGui::EndDisabled();
			UI::PropertySlider("Speed", c.Speed, -AnimationPlayer::MaxSpeed, AnimationPlayer::MaxSpeed, "%.2f", "Times as fast; negative plays backward");
			UI::Property("Root Motion", c.RootMotion, "The root bone's movement in the clips moves and turns the entity, so feet don't\n"
				"slide; the model plays in place. A dynamic Rigid Body is moved by its velocity, so it still collides.");
			if (c.RootMotion)
			{
				if (skin && skin->Rig)
				{
					// The skeleton's bones, after "First Root Bone"; a name the model no longer has stays, marked missing.
					const std::vector<Joint>& joints = skin->Rig->GetJoints();
					std::vector<std::string> names = { "First Root Bone" };
					for (const Joint& joint : joints)
						names.push_back(joint.Name);
					int selected = 0;
					for (size_t n = 1; n < names.size(); n++)
					{
						if (names[n] == c.RootBone && selected == 0)
							selected = static_cast<int>(n);
					}
					const size_t choices = names.size();
					if (selected == 0 && !c.RootBone.empty())
					{
						selected = static_cast<int>(names.size());
						names.push_back(c.RootBone + " (missing)");
					}
					std::vector<const char*> items;
					for (const std::string& name : names)
						items.push_back(name.c_str());
					if (UI::PropertyCombo("Root Bone", selected, items.data(), static_cast<int>(items.size()), "The bone whose movement moves the entity: usually the hips or a root bone"))
					{
						if (selected == 0)
							c.RootBone.clear();
						else if (selected < static_cast<int>(choices))
							c.RootBone = names[static_cast<size_t>(selected)];
					}
				}
				else
					UI::Property("Root Bone", c.RootBone, "The bone whose movement moves the entity; empty takes the skeleton's first root bone");
				UI::Property("Vertical Motion", c.RootMotionY, "Up and down too (a jump that rises); otherwise only along the ground,\n"
					"and the model keeps its own up and down");
			}

			// The preview plays the clip here without changing the scene: nothing it does is saved or undone.
			if (hasClips)
			{
				UI::Property("Preview", c.RuntimePreview, "Plays the clip in the viewport while the game isn't running");
				AnimationPlayer& player = c.RuntimePlayer;
				if (c.RuntimePreview && player.HasMotion())
				{
					float time = player.GetTime();
					if (UI::PropertySlider("Time", time, 0.0f, player.GetDuration(), "%.2f s", "Drag to look at any moment of the clip"))
					{
						player.Pause();
						player.SetTime(time);
					}
				}
			}
			UI::EndPropertyGrid();
		}

		if (!skin)
		{
			UI::TextMuted(meshRenderer ? "This entity's mesh has no skeleton, so there is nothing to animate. Use a glTF model with a skin."
				: "Add a Mesh Renderer with a skinned glTF model to animate.");
		}
		else if (!hasClips)
		{
			// A skeleton with no clips of its own can still play another model's.
			UI::TextMutedWrapped("This model has a skeleton but no animations. Add a model below to play its clips here.");
			DrawClipSources(c, *skin);
		}
		else
		{
			if (c.RuntimePreview && c.RuntimePlayer.HasMotion())
			{
				AnimationPlayer& player = c.RuntimePlayer;
				const bool moving = player.IsPlaying();
				if (ImGui::Button(moving ? ICON_PAUSE "  Pause Preview" : ICON_PLAY "  Play Preview", ImVec2(-FLT_MIN, 0.0f)))
				{
					if (moving)
						player.Pause();
					else if (player.IsPaused())
						player.Resume();
					else
						player.Play(player.GetMotion(), 0.0f, c.Speed);
				}
			}
			// The events of the clip on show: the preview's, else the one the game starts with.
			Ref<AnimationClip> clip = c.RuntimePreview ? c.RuntimePlayer.GetClip() : nullptr;
			if (!clip)
				clip = c.Clip.empty() ? clips.front() : AnimatorSystem::FindClip(c, *skin, c.Clip);
			// A clip that loops but doesn't end on the pose it starts with pops once per loop: say which bone.
			if (clip && AnimatorSystem::GetPlayLoop(c))
			{
				if (const std::optional<LoopSeam> seam = AnimatorSystem::FindLoopSeam(c, *clip, *skin->Rig))
				{
					const std::string amount = seam->Degrees >= 0.5f ? std::to_string(std::lround(seam->Degrees)) + " degrees"
						: std::to_string(std::lround(seam->Meters * 100.0f)) + " cm";
					const std::string text = "Loop seam: \"" + seam->Bone + "\" ends " + amount + " away from where it starts, so it pops "
						"once per loop. Make the clip's last frame match its first.";
					ImGui::Spacing();
					ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
					ImGui::TextWrapped(ICON_TRIANGLE_ALERT "  %s", text.c_str());
					ImGui::PopStyleColor();
				}
			}
			// A clip from another model keeps its events in that model's import settings.
			if (clip && skin->FindClip(clip->GetName()) != clip)
			{
				ImGui::Spacing();
				UI::TextMutedWrapped(("\"" + clip->GetName() + "\" comes from another model; its events are edited on that model.").c_str());
			}
			else if (clip && !AssetManager::IsBuiltinPath(meshRenderer->MeshPath))
				DrawClipEvents(meshRenderer->MeshPath, c, clip);
			DrawClipSources(c, *skin);
			DrawAnimatorParameters(c);
			DrawBlendSpaces(c, *skin);
			DrawAnimatorLayers(c, *skin);
			DrawAnimatorIK(entity, c, *skin);

			// The state machine is edited in its own panel; here, a summary and the way there.
			ImGui::Spacing();
			ImGui::TextUnformatted(ICON_WORKFLOW "  State Machine");
			if (c.States.empty())
				UI::TextMutedWrapped("No states: the Animator plays its Clip.");
			else
			{
				const std::string summary = std::to_string(c.States.size()) + (c.States.size() == 1 ? " state, " : " states, ")
					+ std::to_string(c.Transitions.size()) + (c.Transitions.size() == 1 ? " transition" : " transitions")
					+ "; the Animator plays its start state (its Clip, Loop and Speed are the states' own).";
				UI::TextMutedWrapped(summary.c_str());
			}
			if (ImGui::Button(ICON_WORKFLOW "  Open State Machine", ImVec2(-FLT_MIN, 0.0f)))
				m_Editor.ShowStateMachine();
		}
	}

	void InspectorPanel::DrawAnimatorParameters(AnimatorComponent& c)
	{
		ImGui::PushID("AnimatorParameters");
		ImGui::Spacing();
		ImGui::TextUnformatted(ICON_SLIDERS_HORIZONTAL "  Parameters");
		ImGui::SetItemTooltip("Numbers blend spaces read, like speed or direction. Each starts the game at the value here\n"
			"(the Preview uses it too); scripts change them with set_parameter(\"speed\", 3).");
		size_t remove = c.Parameters.size();
		const float removeWidth = ImGui::GetFrameHeight();
		const float valueWidth = std::max(ImGui::GetFontSize() * 4.0f, 52.0f);
		const float typeWidth = std::max(ImGui::GetFontSize() * 5.6f, 72.0f);
		for (size_t i = 0; i < c.Parameters.size(); i++)
		{
			AnimatorParameter& parameter = c.Parameters[i];
			ImGui::PushID(static_cast<int>(i));
			ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - valueWidth - typeWidth - removeWidth - ImGui::GetStyle().ItemSpacing.x * 3.0f, 40.0f));
			std::string name = parameter.Name;
			if (ImGui::InputText("##Name", &name))
			{
				if (name.size() > AnimatorParameter::MaxNameLength)
					name.resize(AnimatorParameter::MaxNameLength);
				// An empty name or another parameter's is kept out. Blend spaces reading the old name follow it.
				if (!name.empty() && c.FindParameter(name) < 0)
				{
					for (BlendSpace& space : c.BlendSpaces)
					{
						if (space.ParameterX == parameter.Name)
							space.ParameterX = name;
						if (space.ParameterY == parameter.Name)
							space.ParameterY = name;
					}
					parameter.Name = name;
				}
			}
			ImGui::SetItemTooltip("What blend spaces, transitions and scripts call it");
			ImGui::SameLine();
			ImGui::SetNextItemWidth(typeWidth);
			int type = static_cast<int>(parameter.Type);
			static const char* const s_Types[] = { "Number", "Flag", "Trigger" };
			if (ImGui::Combo("##Type", &type, s_Types, 3))
			{
				parameter.Type = static_cast<AnimatorParameterType>(type);
				if (parameter.Type != AnimatorParameterType::Number)
					parameter.Value = parameter.Type == AnimatorParameterType::Flag && parameter.Value != 0.0f ? 1.0f : 0.0f;
			}
			ImGui::SetItemTooltip("Number: any value (speed). Flag: on or off (grounded). Trigger: set by a script, used up by the\n"
				"transition that tests it (jump)");
			ImGui::SameLine();
			switch (parameter.Type)
			{
				case AnimatorParameterType::Number:
					ImGui::SetNextItemWidth(valueWidth);
					ImGui::DragFloat("##Value", &parameter.Value, 0.05f, 0.0f, 0.0f, "%.2f");
					ImGui::SetItemTooltip("Its value when the game starts, and in the Preview");
					if (!std::isfinite(parameter.Value))
						parameter.Value = 0.0f;
					break;
				case AnimatorParameterType::Flag:
				{
					bool on = parameter.Value != 0.0f;
					if (ImGui::Checkbox("##Value", &on))
						parameter.Value = on ? 1.0f : 0.0f;
					ImGui::SetItemTooltip("On or off when the game starts, and in the Preview");
					ImGui::SameLine(0.0f, std::max(valueWidth - ImGui::GetFrameHeight(), 0.0f) + ImGui::GetStyle().ItemSpacing.x);
					break;
				}
				case AnimatorParameterType::Trigger:
				{
					// In the Preview, a trigger can be set by hand to try the transitions that use it.
					ImGui::BeginDisabled(!c.RuntimePreview || i >= c.RuntimeParameters.size());
					if (ImGui::Button(ICON_ZAP "##Set", ImVec2(valueWidth, 0.0f)) && i < c.RuntimeParameters.size())
						c.RuntimeParameters[i] = 1.0f;
					ImGui::EndDisabled();
					ImGui::SetItemTooltip("Set the trigger in the Preview (it starts the game unset; scripts set it with trigger)");
					break;
				}
			}
			ImGui::SameLine();
			if (ImGui::Button(ICON_X, ImVec2(removeWidth, 0.0f)))
				remove = i;
			ImGui::SetItemTooltip("Remove this parameter");
			ImGui::PopID();
		}
		if (remove < c.Parameters.size())
		{
			c.Parameters.erase(c.Parameters.begin() + static_cast<std::ptrdiff_t>(remove));
			m_Editor.CommitChange("Remove animation parameter");
		}
		ImGui::BeginDisabled(c.Parameters.size() >= AnimatorParameter::MaxParameters);
		if (ImGui::Button(ICON_PLUS "  Add Parameter", ImVec2(-FLT_MIN, 0.0f)))
		{
			std::string name = c.Parameters.empty() ? "speed" : "parameter";
			for (int n = 2; c.FindParameter(name) >= 0; n++)
				name = "parameter " + std::to_string(n);
			c.Parameters.push_back({ name, 0.0f });
			m_Editor.CommitChange("Add animation parameter");
		}
		ImGui::EndDisabled();
		ImGui::PopID();
	}

	void InspectorPanel::DrawBlendSpaces(AnimatorComponent& c, const MeshSkin& skin)
	{
		ImGui::PushID("BlendSpaces");
		ImGui::Spacing();
		ImGui::TextUnformatted(ICON_CHART_SCATTER "  Blend Spaces");
		ImGui::SetItemTooltip("Clips blended by one or two parameters: walk to run by speed, or strafing by speed and direction.\n"
			"Play one by name, like a clip (it's also in the Clip lists). Its clips keep in step.");

		std::vector<std::string> parameterNames = { "None" };
		for (const AnimatorParameter& parameter : c.Parameters)
			parameterNames.push_back(parameter.Name);
		const auto parameterCombo = [&](const char* label, std::string& value, const char* tooltip)
		{
			int selected = 0;
			std::vector<std::string> shown = parameterNames;
			for (size_t n = 1; n < parameterNames.size(); n++)
			{
				if (parameterNames[n] == value)
					selected = static_cast<int>(n);
			}
			if (selected == 0 && !value.empty())
			{
				selected = static_cast<int>(shown.size());
				shown.push_back(value + " (missing)");
			}
			std::vector<const char*> items;
			for (const std::string& item : shown)
				items.push_back(item.c_str());
			if (UI::PropertyCombo(label, selected, items.data(), static_cast<int>(items.size()), tooltip))
			{
				if (selected == 0)
					value.clear();
				else if (selected < static_cast<int>(parameterNames.size()))
					value = parameterNames[static_cast<size_t>(selected)];
			}
		};

		size_t remove = c.BlendSpaces.size();
		for (size_t i = 0; i < c.BlendSpaces.size(); i++)
		{
			BlendSpace& space = c.BlendSpaces[i];
			ImGui::PushID(static_cast<int>(i));
			const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
			const bool open = ImGui::TreeNodeEx("##Space", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth,
				"%s", space.Name.c_str());
			ImGui::SameLine(std::max(right - ImGui::GetFrameHeight(), 0.0f));
			if (UI::IconButton(ICON_X, "Remove this blend space"))
				remove = i;
			if (open)
			{
				if (UI::BeginPropertyGrid("Space"))
				{
					std::string name = space.Name;
					if (UI::Property("Name", name, "What Clip lists and scripts call it; unique on this Animator"))
					{
						if (name.size() > BlendSpace::MaxNameLength)
							name.resize(BlendSpace::MaxNameLength);
						const bool taken = std::any_of(c.BlendSpaces.begin(), c.BlendSpaces.end(),
							[&](const BlendSpace& other) { return &other != &space && other.Name == name; });
						if (!name.empty() && !taken && !AnimatorSystem::FindClip(c, skin, name))
						{
							for (AnimationLayer& layer : c.Layers)
							{
								if (layer.Clip == space.Name)
									layer.Clip = name;
							}
							if (c.Clip == space.Name)
								c.Clip = name;
							space.Name = name;
						}
					}
					int dimensions = space.TwoD ? 1 : 0;
					static const char* const s_Dimensions[] = { "1D", "2D" };
					if (UI::PropertyCombo("Dimensions", dimensions, s_Dimensions, 2, "1D blends by one parameter; 2D by two (x and y)"))
						space.TwoD = dimensions == 1;
					parameterCombo(space.TwoD ? "Parameter X" : "Parameter", space.ParameterX, "The parameter that places the blend along x");
					if (space.TwoD)
						parameterCombo("Parameter Y", space.ParameterY, "The parameter that places the blend along y");
					UI::EndPropertyGrid();
				}
				DrawBlendSpacePlot(c, space, skin);

				// One row a point: its clip, where it sits, and a button that takes it away.
				size_t removePoint = space.Points.size();
				const float removeWidth = ImGui::GetFrameHeight();
				const float numberWidth = std::max(ImGui::GetFontSize() * 3.5f, 44.0f);
				for (size_t p = 0; p < space.Points.size(); p++)
				{
					BlendSpacePoint& point = space.Points[p];
					ImGui::PushID(static_cast<int>(p));
					const float numbers = (numberWidth + ImGui::GetStyle().ItemSpacing.x) * (space.TwoD ? 2.0f : 1.0f);
					ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - numbers - removeWidth - ImGui::GetStyle().ItemSpacing.x, 60.0f));
					const bool known = static_cast<bool>(AnimatorSystem::FindClip(c, skin, point.Clip));
					const std::string preview = known ? point.Clip : point.Clip + " (missing)";
					if (ImGui::BeginCombo("##Clip", preview.c_str()))
					{
						for (const Ref<AnimationClip>& clip : AnimatorSystem::GetClips(c, skin))
						{
							if (ImGui::Selectable(clip->GetName().c_str(), clip->GetName() == point.Clip))
							{
								point.Clip = clip->GetName();
								m_Editor.CommitChange("Blend space clip");
							}
						}
						ImGui::EndCombo();
					}
					ImGui::SameLine();
					ImGui::SetNextItemWidth(numberWidth);
					ImGui::DragFloat("##X", &point.Position.x, 0.05f, 0.0f, 0.0f, "%.2f");
					ImGui::SetItemTooltip("Where the clip sits along x: the parameter's value where it shows alone");
					if (space.TwoD)
					{
						ImGui::SameLine();
						ImGui::SetNextItemWidth(numberWidth);
						ImGui::DragFloat("##Y", &point.Position.y, 0.05f, 0.0f, 0.0f, "%.2f");
						ImGui::SetItemTooltip("Where the clip sits along y");
					}
					if (!std::isfinite(point.Position.x))
						point.Position.x = 0.0f;
					if (!std::isfinite(point.Position.y))
						point.Position.y = 0.0f;
					ImGui::SameLine();
					if (ImGui::Button(ICON_X, ImVec2(removeWidth, 0.0f)))
						removePoint = p;
					ImGui::SetItemTooltip("Remove this point");
					ImGui::PopID();
				}
				if (removePoint < space.Points.size())
				{
					space.Points.erase(space.Points.begin() + static_cast<std::ptrdiff_t>(removePoint));
					m_Editor.CommitChange("Remove blend space point");
				}
				ImGui::BeginDisabled(space.Points.size() >= BlendSpace::MaxPoints);
				if (ImGui::Button(ICON_PLUS "  Add Point", ImVec2(-FLT_MIN, 0.0f)))
				{
					// The next clip along, one step past the last point.
					BlendSpacePoint point;
					point.Clip = AnimatorSystem::GetClips(c, skin)[space.Points.size() % AnimatorSystem::GetClips(c, skin).size()]->GetName();
					if (!space.Points.empty())
						point.Position = space.Points.back().Position + glm::vec2(1.0f, 0.0f);
					space.Points.push_back(std::move(point));
					m_Editor.CommitChange("Add blend space point");
				}
				ImGui::EndDisabled();
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
		if (remove < c.BlendSpaces.size())
		{
			c.BlendSpaces.erase(c.BlendSpaces.begin() + static_cast<std::ptrdiff_t>(remove));
			m_Editor.CommitChange("Remove blend space");
		}

		ImGui::BeginDisabled(c.BlendSpaces.size() >= BlendSpace::MaxSpaces);
		if (ImGui::Button(ICON_PLUS "  Add Blend Space", ImVec2(-FLT_MIN, 0.0f)))
		{
			BlendSpace space;
			space.Name = "Locomotion";
			for (int n = 2; std::any_of(c.BlendSpaces.begin(), c.BlendSpaces.end(), [&](const BlendSpace& other) { return other.Name == space.Name; })
				|| AnimatorSystem::FindClip(c, skin, space.Name); n++)
				space.Name = "Blend Space " + std::to_string(n);
			space.ParameterX = c.Parameters.empty() ? std::string() : c.Parameters.front().Name;
			c.BlendSpaces.push_back(std::move(space));
			m_Editor.CommitChange("Add blend space");
		}
		ImGui::EndDisabled();
		ImGui::PopID();
	}

	void InspectorPanel::DrawBlendSpacePlot(AnimatorComponent& c, const BlendSpace& space, const MeshSkin& skin)
	{
		if (space.Points.empty())
			return;
		// The points on a graph of the space, the input (the parameters now) as a ring, and each point
		// drawn as large as it shows there.
		glm::vec2 low(std::numeric_limits<float>::max()), high(std::numeric_limits<float>::lowest());
		for (const BlendSpacePoint& point : space.Points)
		{
			low = glm::min(low, point.Position);
			high = glm::max(high, point.Position);
		}
		const glm::vec2 input(AnimatorSystem::GetParameter(c, space.ParameterX), space.TwoD ? AnimatorSystem::GetParameter(c, space.ParameterY) : 0.0f);
		low = glm::min(low, input);
		high = glm::max(high, input);
		const glm::vec2 margin = glm::max((high - low) * 0.1f, glm::vec2(0.5f));
		low -= margin;
		high += margin;

		const float scale = Theme::GetScale();
		const float width = std::max(ImGui::GetContentRegionAvail().x, 1.0f);
		const float height = space.TwoD ? std::min(width, 160.0f * scale) : 34.0f * scale;
		const ImVec2 min = ImGui::GetCursorScreenPos();
		const ImVec2 max(min.x + width, min.y + height);
		ImGui::Dummy(ImVec2(width, height));
		ImDrawList* draw = ImGui::GetWindowDrawList();
		draw->AddRectFilled(min, max, Theme::Field, ImGui::GetStyle().FrameRounding);
		const auto place = [&](glm::vec2 position)
		{
			const glm::vec2 t = (position - low) / (high - low);
			return ImVec2(min.x + t.x * width, space.TwoD ? max.y - t.y * height : (min.y + max.y) * 0.5f);
		};
		if (!space.TwoD)
			draw->AddLine(ImVec2(min.x + 6.0f * scale, (min.y + max.y) * 0.5f), ImVec2(max.x - 6.0f * scale, (min.y + max.y) * 0.5f), Theme::Border, 1.0f * scale);

		// The space with its clips found, as it would play (with or without the Preview).
		std::vector<float> weights;
		const Ref<const BlendSpaceMotion> resolved = BlendSpaceMotion::Create(space, AnimatorSystem::GetClips(c, skin));
		if (resolved)
			resolved->ComputeWeights(input, weights);
		ImFont* font = ImGui::GetFont();
		for (size_t p = 0; p < space.Points.size(); p++)
		{
			const ImVec2 at = place(space.Points[p].Position);
			// The resolved space leaves out points with missing clips, so find this point's weight by place.
			float weight = 0.0f;
			if (resolved)
			{
				for (size_t i = 0; i < resolved->GetCount(); i++)
				{
					if (resolved->GetPosition(i) == (space.TwoD ? space.Points[p].Position : glm::vec2(space.Points[p].Position.x, 0.0f))
						&& resolved->GetClip(i)->GetName() == space.Points[p].Clip)
						weight = std::max(weight, weights[i]);
				}
			}
			draw->AddCircleFilled(at, (3.0f + 5.0f * weight) * scale, Theme::Accent);
			draw->AddText(font, ImGui::GetFontSize() * 0.85f, ImVec2(at.x + 6.0f * scale, at.y - ImGui::GetFontSize() - 1.0f * scale), Theme::TextMuted,
				space.Points[p].Clip.c_str());
		}
		const ImVec2 ring = place(input);
		draw->AddCircle(ring, 6.0f * scale, Theme::Text, 0, 1.5f * scale);
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip(space.TwoD ? "The ring is the parameters' values now (%.2f, %.2f); dots grow with how much their clip shows"
				: "The ring is the parameter's value now (%.2f); dots grow with how much their clip shows", input.x, input.y);
	}

	void InspectorPanel::DrawAnimatorLayers(AnimatorComponent& c, const MeshSkin& skin)
	{
		ImGui::PushID("AnimatorLayers");
		ImGui::Spacing();
		ImGui::TextUnformatted(ICON_LAYERS "  Layers");
		ImGui::SetItemTooltip("Clips that play over the Animator's own, on part of the skeleton or all of it: an upper body\n"
			"that shoots while the legs run, a head that turns. Each layer applies over the ones before it.\n"
			"Scripts play clips on a layer with play(clip, layer=\"Upper Body\").");

		// The clip choices: none (scripts play one), then the model's clips; an unknown name stays listed.
		std::vector<std::string> clipNames = { "None" };
		for (const Ref<AnimationClip>& clip : AnimatorSystem::GetClips(c, skin))
			clipNames.push_back(clip->GetName());
		const std::vector<Joint>& joints = skin.Rig->GetJoints();

		size_t remove = c.Layers.size();
		std::optional<std::pair<size_t, size_t>> move;
		for (size_t i = 0; i < c.Layers.size(); i++)
		{
			AnimationLayer& layer = c.Layers[i];
			ImGui::PushID(static_cast<int>(i));
			const float buttons = (ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x) * 3.0f;
			const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
			const bool open = ImGui::TreeNodeEx("##Layer", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth,
				"%s", layer.Name.c_str());
			ImGui::SameLine(std::max(right - buttons, 0.0f));
			ImGui::BeginDisabled(i == 0);
			if (UI::IconButton(ICON_ARROW_UP, "Apply this layer earlier"))
				move = std::make_pair(i, i - 1);
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(i + 1 >= c.Layers.size());
			if (UI::IconButton(ICON_ARROW_DOWN, "Apply this layer later"))
				move = std::make_pair(i, i + 1);
			ImGui::EndDisabled();
			ImGui::SameLine();
			if (UI::IconButton(ICON_X, "Remove this layer"))
				remove = i;

			if (open)
			{
				if (UI::BeginPropertyGrid("Layer"))
				{
					std::string name = layer.Name;
					if (UI::Property("Name", name, "What scripts call the layer; unique on this Animator"))
					{
						if (name.size() > AnimationLayer::MaxNameLength)
							name.resize(AnimationLayer::MaxNameLength);
						// An empty name or another layer's is kept out; the field shows the name kept.
						const AnimationLayer* other = c.FindLayer(name);
						if (!name.empty() && (!other || other == &layer))
							layer.Name = name;
					}

					int selected = 0;
					for (size_t n = 1; n < clipNames.size(); n++)
					{
						if (clipNames[n] == layer.Clip)
							selected = static_cast<int>(n);
					}
					std::vector<std::string> shown = clipNames;
					if (selected == 0 && !layer.Clip.empty())
					{
						selected = static_cast<int>(shown.size());
						shown.push_back(layer.Clip + " (missing)");
					}
					std::vector<const char*> items;
					for (const std::string& item : shown)
						items.push_back(item.c_str());
					if (UI::PropertyCombo("Clip", selected, items.data(), static_cast<int>(items.size()), "Played on the layer when the game starts; None waits for a script"))
					{
						if (selected == 0)
							layer.Clip.clear();
						else if (selected < static_cast<int>(clipNames.size()))
							layer.Clip = clipNames[static_cast<size_t>(selected)];
					}

					int blend = static_cast<int>(layer.Blend);
					static const char* const s_Blends[] = { "Override", "Additive" };
					if (UI::PropertyCombo("Blend", blend, s_Blends, 2, "Override: its bones take the clip's pose.\n"
						"Additive: the clip's movement from its first frame is added to the pose under it (a breath, a flinch, recoil)."))
						layer.Blend = static_cast<AnimationLayerBlend>(blend);
					UI::PropertySlider("Weight", layer.Weight, 0.0f, 1.0f, "%.2f", "How much of the clip shows: 0.5 is halfway between the pose under it and the clip");
					UI::Property("Loop", layer.Loop);
					UI::PropertySlider("Speed", layer.Speed, -AnimationPlayer::MaxSpeed, AnimationPlayer::MaxSpeed, "%.2f", "Times as fast; negative plays backward");
					UI::EndPropertyGrid();
				}

				// The mask: bones the layer moves, each with everything under it.
				UI::TextMutedWrapped(layer.Mask.empty() ? "Moves the whole skeleton. Add a bone to move only it and the bones under it."
					: "Moves these bones and the bones under them:");
				size_t removeBone = layer.Mask.size();
				for (size_t b = 0; b < layer.Mask.size(); b++)
				{
					ImGui::PushID(static_cast<int>(b));
					const bool known = skin.Rig->FindJoint(layer.Mask[b]) >= 0;
					const float rowRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
					ImGui::Bullet();
					ImGui::SameLine();
					if (known)
						ImGui::TextUnformatted(layer.Mask[b].c_str());
					else
						UI::TextMuted((layer.Mask[b] + " (missing)").c_str());
					ImGui::SameLine(std::max(rowRight - ImGui::GetFrameHeight(), 0.0f));
					if (UI::IconButton(ICON_X, "Take this bone out of the mask"))
						removeBone = b;
					ImGui::PopID();
				}
				if (removeBone < layer.Mask.size())
				{
					layer.Mask.erase(layer.Mask.begin() + static_cast<std::ptrdiff_t>(removeBone));
					m_Editor.CommitChange("Remove mask bone");
				}
				ImGui::BeginDisabled(layer.Mask.size() >= AnimationLayer::MaxMaskBones);
				ImGui::SetNextItemWidth(-FLT_MIN);
				if (ImGui::BeginCombo("##AddBone", ICON_PLUS "  Add Bone", ImGuiComboFlags_HeightLarge))
				{
					// Bones in skeleton order, set in by how deep they are.
					for (size_t j = 0; j < joints.size(); j++)
					{
						int depth = 0;
						for (int32_t parent = joints[j].Parent; parent >= 0; parent = joints[static_cast<size_t>(parent)].Parent)
							depth++;
						const bool inMask = std::find(layer.Mask.begin(), layer.Mask.end(), joints[j].Name) != layer.Mask.end();
						ImGui::PushID(static_cast<int>(j));
						ImGui::Indent(static_cast<float>(depth) * ImGui::GetStyle().IndentSpacing * 0.5f + 0.001f);
						if (ImGui::Selectable(joints[j].Name.c_str(), inMask, inMask ? ImGuiSelectableFlags_Disabled : 0))
						{
							layer.Mask.push_back(joints[j].Name);
							m_Editor.CommitChange("Add mask bone");
						}
						ImGui::Unindent(static_cast<float>(depth) * ImGui::GetStyle().IndentSpacing * 0.5f + 0.001f);
						ImGui::PopID();
					}
					ImGui::EndCombo();
				}
				ImGui::EndDisabled();
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
		if (remove < c.Layers.size())
		{
			c.Layers.erase(c.Layers.begin() + static_cast<std::ptrdiff_t>(remove));
			m_Editor.CommitChange("Remove animation layer");
		}
		else if (move)
		{
			std::swap(c.Layers[move->first], c.Layers[move->second]);
			m_Editor.CommitChange("Move animation layer");
		}

		ImGui::BeginDisabled(c.Layers.size() >= AnimationLayer::MaxLayers);
		if (ImGui::Button(ICON_PLUS "  Add Layer", ImVec2(-FLT_MIN, 0.0f)))
		{
			AnimationLayer layer;
			layer.Name = c.Layers.empty() ? "Upper Body" : "Layer " + std::to_string(c.Layers.size() + 1);
			for (int n = 2; c.FindLayer(layer.Name); n++)
				layer.Name = "Layer " + std::to_string(n);
			c.Layers.push_back(std::move(layer));
			m_Editor.CommitChange("Add animation layer");
		}
		ImGui::EndDisabled();
		ImGui::PopID();
	}

	void InspectorPanel::DrawClipSources(AnimatorComponent& c, const MeshSkin& skin)
	{
		ImGui::PushID("ClipSources");
		ImGui::Spacing();
		ImGui::TextUnformatted(ICON_USERS "  Clips From Other Models");
		ImGui::SetItemTooltip("Play clips made for another character's skeleton on this one (retargeting): an animation pack,\n"
			"or another model's walk. Bones match by name (a prefix like \"mixamorig:\", capitals and underscores\n"
			"don't matter); map the ones that differ below. Both skeletons should share a rest pose (a T-pose, say).");

		size_t remove = c.ClipSources.size();
		for (size_t i = 0; i < c.ClipSources.size(); i++)
		{
			ImGui::PushID(static_cast<int>(i));
			if (UI::BeginPropertyGrid("Source"))
			{
				UI::PropertyAsset("Model", c.ClipSources[i], AssetType::Mesh, "A model whose clips play here");
				UI::EndPropertyGrid();
			}
			const Ref<Mesh> source = c.ClipSources[i].empty() ? nullptr : AssetManager::GetMesh(c.ClipSources[i]);
			const float rowRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
			std::string summary;
			if (c.ClipSources[i].empty())
				summary = "Pick a model.";
			else if (!source || !source->GetSkin())
				summary = "This model has no skeleton to take clips from.";
			else
			{
				const size_t matched = AnimatorSystem::CountMatchedBones(c, skin, *source);
				const size_t clipCount = source->GetSkin()->Clips.size();
				summary = std::to_string(clipCount) + (clipCount == 1 ? " clip, " : " clips, ") + std::to_string(matched) + " of "
					+ std::to_string(skin.Rig->GetJointCount()) + " bones matched.";
			}
			UI::TextMuted(summary.c_str());
			ImGui::SameLine(std::max(rowRight - ImGui::GetFrameHeight(), 0.0f));
			if (UI::IconButton(ICON_X, "Stop taking clips from this model"))
				remove = i;
			ImGui::PopID();
		}
		if (remove < c.ClipSources.size())
		{
			c.ClipSources.erase(c.ClipSources.begin() + static_cast<std::ptrdiff_t>(remove));
			m_Editor.CommitChange("Remove clip source");
		}
		ImGui::BeginDisabled(c.ClipSources.size() >= AnimatorComponent::MaxClipSources);
		if (ImGui::Button(ICON_PLUS "  Add Model", ImVec2(-FLT_MIN, 0.0f)))
		{
			c.ClipSources.emplace_back();
			m_Editor.CommitChange("Add clip source");
		}
		ImGui::EndDisabled();

		// The bone map: only where names don't match on their own.
		if (!c.ClipSources.empty())
		{
			UI::TextMutedWrapped(c.BoneMap.empty() ? "Bones match by name. Map a bone whose name differs:" : "Bones mapped by hand (the rest match by name):");
			const std::vector<Joint>& joints = skin.Rig->GetJoints();
			size_t removeMapping = c.BoneMap.size();
			const float removeWidth = ImGui::GetFrameHeight();
			for (size_t i = 0; i < c.BoneMap.size(); i++)
			{
				BoneMapping& mapping = c.BoneMap[i];
				ImGui::PushID(static_cast<int>(i));
				const float half = std::max((ImGui::GetContentRegionAvail().x - removeWidth - ImGui::GetStyle().ItemSpacing.x * 2.0f) * 0.5f, 40.0f);
				ImGui::SetNextItemWidth(half);
				ImGui::InputTextWithHint("##Source", "Their bone", &mapping.Source);
				ImGui::SetItemTooltip("The bone's name in the other model, as it is there");
				ImGui::SameLine();
				ImGui::SetNextItemWidth(half);
				if (ImGui::BeginCombo("##Target", mapping.Target.empty() ? "This bone" : mapping.Target.c_str()))
				{
					for (const Joint& joint : joints)
					{
						if (ImGui::Selectable(joint.Name.c_str(), joint.Name == mapping.Target))
						{
							mapping.Target = joint.Name;
							m_Editor.CommitChange("Map bone");
						}
					}
					ImGui::EndCombo();
				}
				ImGui::SameLine();
				if (UI::IconButton(ICON_X, "Remove this mapping"))
					removeMapping = i;
				ImGui::PopID();
			}
			if (removeMapping < c.BoneMap.size())
			{
				c.BoneMap.erase(c.BoneMap.begin() + static_cast<std::ptrdiff_t>(removeMapping));
				m_Editor.CommitChange("Remove bone mapping");
			}
			ImGui::BeginDisabled(c.BoneMap.size() >= BoneMapping::MaxMappings);
			if (ImGui::Button(ICON_PLUS "  Map Bone", ImVec2(-FLT_MIN, 0.0f)))
			{
				c.BoneMap.emplace_back();
				m_Editor.CommitChange("Add bone mapping");
			}
			ImGui::EndDisabled();
		}
		ImGui::PopID();
	}

	void InspectorPanel::DrawAnimatorIK(Entity entity, AnimatorComponent& c, const MeshSkin& skin)
	{
		ImGui::PushID("AnimatorIK");
		ImGui::Spacing();
		ImGui::TextUnformatted(ICON_CROSSHAIR "  IK");
		ImGui::SetItemTooltip("Inverse kinematics after the clips and layers: a hand that reaches a target, a head that\n"
			"follows one, feet that stand on uneven ground. Chains apply in order, each on the pose the ones before\n"
			"it left. Scripts move targets with set_ik_target(\"Left Hand\", door) and fade chains with set_ik_weight.");

		// A bone list: the skeleton's bones in order, an unknown name kept and marked.
		const std::vector<Joint>& joints = skin.Rig->GetJoints();
		const auto boneCombo = [&](const char* label, std::string& bone, const char* tooltip)
		{
			std::vector<std::string> names = { "None" };
			for (const Joint& joint : joints)
				names.push_back(joint.Name);
			const size_t choices = names.size();
			int selected = 0;
			for (size_t n = 1; n < choices; n++)
			{
				if (names[n] == bone && selected == 0)
					selected = static_cast<int>(n);
			}
			if (selected == 0 && !bone.empty())
			{
				selected = static_cast<int>(names.size());
				names.push_back(bone + " (missing)");
			}
			std::vector<const char*> items;
			for (const std::string& name : names)
				items.push_back(name.c_str());
			if (UI::PropertyCombo(label, selected, items.data(), static_cast<int>(items.size()), tooltip))
			{
				if (selected == 0)
					bone.clear();
				else if (selected < static_cast<int>(choices))
					bone = names[static_cast<size_t>(selected)];
			}
		};

		size_t remove = c.IK.size();
		std::optional<std::pair<size_t, size_t>> move;
		bool anyGround = false;
		for (size_t i = 0; i < c.IK.size(); i++)
		{
			IKChain& chain = c.IK[i];
			ImGui::PushID(static_cast<int>(i));
			const float buttons = (ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x) * 3.0f;
			const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
			const bool open = ImGui::TreeNodeEx("##Chain", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth,
				"%s", chain.Name.c_str());
			ImGui::SameLine(std::max(right - buttons, 0.0f));
			ImGui::BeginDisabled(i == 0);
			if (UI::IconButton(ICON_ARROW_UP, "Apply this chain earlier"))
				move = std::make_pair(i, i - 1);
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(i + 1 >= c.IK.size());
			if (UI::IconButton(ICON_ARROW_DOWN, "Apply this chain later"))
				move = std::make_pair(i, i + 1);
			ImGui::EndDisabled();
			ImGui::SameLine();
			if (UI::IconButton(ICON_X, "Remove this chain"))
				remove = i;

			if (open)
			{
				if (UI::BeginPropertyGrid("Chain"))
				{
					std::string name = chain.Name;
					if (UI::Property("Name", name, "What scripts call the chain; unique on this Animator"))
					{
						if (name.size() > IKChain::MaxNameLength)
							name.resize(IKChain::MaxNameLength);
						const IKChain* other = c.FindIK(name);
						if (!name.empty() && (!other || other == &chain))
							chain.Name = name;
					}
					UI::Property("Active", chain.Active, "Off, the chain leaves the pose as the clips made it");
					int type = static_cast<int>(chain.Type);
					static const char* const s_Types[] = { "Two Bone", "Look At" };
					if (UI::PropertyCombo("Type", type, s_Types, 2, "Two Bone: a limb reaches; the end bone (a hand, a foot) goes to the target and its parent bends.\n"
						"Look At: one bone (a head, an eye, a turret) turns to point at the target."))
						chain.Type = static_cast<IKType>(type);
					if (chain.Type == IKType::TwoBone)
					{
						boneCombo("End Bone", chain.Bone, "The hand or foot that reaches. Its parent (the elbow, the knee) bends and its grandparent swings");
						UI::Property("Foot Placement", chain.Ground, "In the game, the target is the ground under the foot (a raycast down), so\n"
							"the foot stands on slopes and steps. The foot keeps the height the clip lifts it to");
					}
					else
						boneCombo("Bone", chain.Bone, "The bone that turns to point at the target");
					if (chain.Type == IKType::TwoBone && chain.Ground)
					{
						UI::Property("Auto Range", chain.AutoGroundRange, "Ground Range is a quarter of this leg's length (thigh and shin), so feet\n"
							"never lift or drop further than the leg can bend well, on a character of any size. Taller steps\n"
							"are the character controller's job: it steps the whole body up");
						if (chain.AutoGroundRange)
						{
							const int32_t end = skin.Rig->FindJoint(chain.Bone);
							const float leg = end >= 0 ? InverseKinematics::LimbLength(*skin.Rig, skin.Rig->GetRestPose(), static_cast<uint32_t>(end)) : 0.0f;
							const glm::vec3 scale = entity.GetComponent<TransformComponent>().Scale;
							const float range = IKChain::AutoGroundRangeShare * leg * std::abs(scale.y);
							const std::string text = leg > 0.0f ? fmt::format("{:.1f} cm (Auto)", range * 100.0f) : std::string("No leg (pick an end bone)");
							UI::PropertyText("Ground Range", text.c_str());
							ImGui::SetItemTooltip("A quarter of the leg's length at rest, times the entity's scale");
						}
						else
							UI::Property("Ground Range", chain.GroundRange, 0.01f, 0.0f, IKChain::MaxGroundRange, "%.2f m",
								"How far above and below the foot the ground is looked for; no ground within it, the foot keeps the clip's place.\n"
								"More than a quarter of the leg's length bends the leg further than most rigs are made for");
						UI::Property("Align To Ground", chain.AlignToGround, "The foot tilts to the ground's slope");
						anyGround = true;
					}
					else
					{
						UI::PropertyEntity("Target", chain.Target, *entity.GetScene(), entity, "The entity it reaches or looks at");
						if (!chain.Target)
							UI::PropertyVec3("Target Position", chain.TargetPosition, 0.0f, 0.05f, "With no Target entity: the point in the world it reaches or looks at");
					}
					if (chain.Type == IKType::TwoBone)
					{
						UI::PropertyEntity("Pole", chain.Pole, *entity.GetScene(), entity, "The entity the elbow or knee bends toward; none: as Bend says");
						if (!chain.Pole)
						{
							int bend = static_cast<int>(chain.Bend);
							static const char* const s_Bends[] = { "As Animated", "Forward", "Backward" };
							if (UI::PropertyCombo("Bend", bend, s_Bends, 3, "Which way the knee or elbow bends as the target comes closer.\n"
								"As Animated: the way the clip bends it.\n"
								"Forward: pushed toward the character's front, for knees (a leg the clip holds nearly straight, or bowed, still\n"
								"bends forward onto a step). Backward: pushed toward its back, for elbows. A clear bend in the clip still shows."))
								chain.Bend = static_cast<IKBend>(bend);
						}
					}
					else
					{
						int forward = static_cast<int>(chain.Forward);
						static const char* const s_Axes[] = { "+X", "-X", "+Y", "-Y", "+Z", "-Z" };
						if (UI::PropertyCombo("Forward Axis", forward, s_Axes, 6, "The bone's own axis that points at the target (often +Z, or +Y for bones made along their length)"))
							chain.Forward = static_cast<IKAxis>(forward);
						UI::Property("Max Angle", chain.MaxAngle, 1.0f, 0.0f, 180.0f, "%.0f\xc2\xb0", "How far the bone may turn away from where the clip points it");
					}
					UI::PropertySlider("Weight", chain.Weight, 0.0f, 1.0f, "%.2f", "How much of the solved pose shows: 0 is the clip's pose, 1 the target reached");
					UI::EndPropertyGrid();
				}
				const int32_t joint = chain.Bone.empty() ? -1 : skin.Rig->FindJoint(chain.Bone);
				if (chain.Bone.empty())
					UI::TextMutedWrapped("Pick a bone for the chain to move.");
				else if (chain.Type == IKType::TwoBone && joint >= 0 && (joints[static_cast<size_t>(joint)].Parent < 0
					|| joints[static_cast<size_t>(joints[static_cast<size_t>(joint)].Parent)].Parent < 0))
					UI::TextMutedWrapped("This bone needs a parent and a grandparent to make a limb: pick a hand or a foot.");
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
		if (anyGround)
		{
			if (UI::BeginPropertyGrid("Hips"))
			{
				UI::Property("Lower Hips", c.IKLowerHips, "The hips (the skeleton's first root bone) come down as far as the lowest foot\n"
					"needs, so a foot can reach ground below the one the character stands on");
				UI::EndPropertyGrid();
			}
		}
		if (remove < c.IK.size())
		{
			c.IK.erase(c.IK.begin() + static_cast<std::ptrdiff_t>(remove));
			m_Editor.CommitChange("Remove IK chain");
		}
		else if (move)
		{
			std::swap(c.IK[move->first], c.IK[move->second]);
			m_Editor.CommitChange("Move IK chain");
		}

		ImGui::BeginDisabled(c.IK.size() >= IKChain::MaxChains);
		if (ImGui::Button(ICON_PLUS "  Add IK Chain", ImVec2(-FLT_MIN, 0.0f)))
		{
			IKChain chain;
			chain.Name = "IK " + std::to_string(c.IK.size() + 1);
			for (int n = static_cast<int>(c.IK.size()) + 2; c.FindIK(chain.Name); n++)
				chain.Name = "IK " + std::to_string(n);
			// A new chain starts at the entity, so it reaches somewhere sensible until a target is picked.
			chain.TargetPosition = glm::vec3(entity.GetScene()->GetWorldTransform(entity)[3]);
			c.IK.push_back(std::move(chain));
			m_Editor.CommitChange("Add IK chain");
		}
		ImGui::EndDisabled();
		ImGui::PopID();
	}

	void InspectorPanel::DrawClipEvents(const std::string& meshPath, AnimatorComponent& c, const Ref<AnimationClip>& clip)
	{
		const std::string key = meshPath + "|" + clip->GetName();
		ImGui::PushID("ClipEvents");
		ImGui::PushID(key.c_str());	// Each clip's own widget IDs, so an edit in progress doesn't carry over to another clip
		if (!m_ClipEventsEditing || m_ClipEventsKey != key)
		{
			m_ClipEventsDraft = clip->GetEvents();
			m_ClipEventsKey = key;
		}
		m_ClipEventsEditing = false;
		std::vector<AnimationEvent>& events = m_ClipEventsDraft;
		const float duration = clip->GetDuration();
		const bool previewing = c.RuntimePreview && c.RuntimePlayer.GetClip() == clip;
		bool save = false;

		ImGui::Spacing();
		ImGui::TextUnformatted(ICON_FLAG "  Events");
		ImGui::SameLine();
		UI::TextMuted(clip->GetName().c_str());
		ImGui::SetItemTooltip("Scripts hear each event, by its name, as the clip plays past its time:\n"
			"ForgeScript 'when footstep with who, clip', Python 'on_event(self, name, who, clip)'.\n"
			"Saved with the model (in its .bimport file), so every Animator playing the clip sends them.");

		// The clip as a strip: a tick at each event and, while previewing, the time playing. Clicking it
		// (previewing) moves the preview there.
		const float stripHeight = ImGui::GetFrameHeight() * 0.8f;
		const ImVec2 stripMin = ImGui::GetCursorScreenPos();
		const float stripWidth = std::max(ImGui::GetContentRegionAvail().x, 1.0f);
		const ImVec2 stripMax(stripMin.x + stripWidth, stripMin.y + stripHeight);
		ImGui::InvisibleButton("##Strip", ImVec2(stripWidth, stripHeight));
		const auto timeToX = [&](float time) { return stripMin.x + (duration > 0.0f ? time / duration : 0.0f) * stripWidth; };
		if (previewing && duration > 0.0f && ImGui::IsItemActive())
		{
			c.RuntimePlayer.Pause();
			c.RuntimePlayer.SetTime(std::clamp((ImGui::GetIO().MousePos.x - stripMin.x) / stripWidth, 0.0f, 1.0f) * duration);
		}
		// Events are accent ticks; the time playing is a light line with a notch on top.
		ImDrawList* draw = ImGui::GetWindowDrawList();
		const float scale = Theme::GetScale();
		draw->AddRectFilled(stripMin, stripMax, ImGui::IsItemHovered() ? Theme::FieldHovered : Theme::Field, ImGui::GetStyle().FrameRounding);
		for (const AnimationEvent& event : events)
		{
			const float x = timeToX(std::clamp(event.Time, 0.0f, duration));
			draw->AddLine(ImVec2(x, stripMin.y + 3.0f * scale), ImVec2(x, stripMax.y - 3.0f * scale), Theme::Accent, 3.0f * scale);
		}
		if (previewing)
		{
			const float x = timeToX(c.RuntimePlayer.GetTime());
			const float notch = 4.0f * scale;
			draw->AddLine(ImVec2(x, stripMin.y), ImVec2(x, stripMax.y), Theme::Text, 1.5f * scale);
			draw->AddTriangleFilled(ImVec2(x - notch, stripMin.y), ImVec2(x + notch, stripMin.y), ImVec2(x, stripMin.y + notch), Theme::Text);
		}
		if (ImGui::IsItemHovered() && duration > 0.0f)
		{
			const float hovered = std::clamp((ImGui::GetIO().MousePos.x - stripMin.x) / stripWidth, 0.0f, 1.0f) * duration;
			ImGui::SetTooltip("%.2f s of %.2f s%s", hovered, duration, previewing ? "\nClick or drag to look at this moment" : "");
		}

		// One row an event: its time, its name, and a button that takes it away.
		size_t remove = events.size();
		const float removeWidth = ImGui::GetFrameHeight();
		const float timeWidth = std::max(ImGui::GetFontSize() * 5.0f, 60.0f);
		for (size_t i = 0; i < events.size(); i++)
		{
			ImGui::PushID(static_cast<int>(i));
			ImGui::SetNextItemWidth(timeWidth);
			ImGui::DragFloat("##Time", &events[i].Time, 0.01f, 0.0f, duration, "%.2f s", ImGuiSliderFlags_AlwaysClamp);
			ImGui::SetItemTooltip("Seconds into the clip");
			m_ClipEventsEditing |= ImGui::IsItemActive();
			save |= ImGui::IsItemDeactivatedAfterEdit();
			ImGui::SameLine();
			ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - removeWidth - ImGui::GetStyle().ItemSpacing.x, 40.0f));
			if (ImGui::InputText("##Name", &events[i].Name) && events[i].Name.size() > AnimationEvent::MaxNameLength)
				events[i].Name.resize(AnimationEvent::MaxNameLength);
			ImGui::SetItemTooltip("The event scripts hear, like footstep or hit");
			m_ClipEventsEditing |= ImGui::IsItemActive();
			save |= ImGui::IsItemDeactivatedAfterEdit();
			ImGui::SameLine();
			if (ImGui::Button(ICON_X, ImVec2(removeWidth, 0.0f)))
				remove = i;
			ImGui::SetItemTooltip("Remove this event");
			ImGui::PopID();
		}
		if (remove < events.size())
		{
			events.erase(events.begin() + static_cast<std::ptrdiff_t>(remove));
			save = true;
		}
		ImGui::BeginDisabled(events.size() >= AnimationEvent::MaxEvents);
		if (ImGui::Button(ICON_PLUS "  Add Event", ImVec2(-FLT_MIN, 0.0f)))
		{
			// At the moment the preview shows, else at the start.
			events.push_back({ previewing ? c.RuntimePlayer.GetTime() : 0.0f, "event" });
			save = true;
		}
		ImGui::EndDisabled();
		if (!m_ClipEventProblem.empty())
			UI::TextMutedWrapped(m_ClipEventProblem.c_str());
		if (!previewing)
			UI::TextMutedWrapped("Turn on Preview to scrub the clip and add an event at the moment showing.");

		if (save)
		{
			// A name emptied, or one of the engine's own events, is put back rather than kept; remove an event
			// with its button.
			m_ClipEventProblem.clear();
			for (size_t i = 0; i < events.size(); i++)
			{
				const size_t first = events[i].Name.find_first_not_of(" \t\r\n");
				const bool empty = first == std::string::npos;
				if (empty || Scripting::IsEngineEventName(events[i].Name.substr(first, events[i].Name.find_last_not_of(" \t\r\n") - first + 1)))
				{
					if (!empty)
						m_ClipEventProblem = "'" + events[i].Name + "' is one of the engine's own events; scripts listening for it would get an "
							"animation's values. Choose another name.";
					events[i].Name = i < clip->GetEvents().size() ? clip->GetEvents()[i].Name : "event";
				}
			}
			m_Editor.SetClipEvents(meshPath, clip->GetName(), events);
			m_ClipEventsEditing = false;
		}
		ImGui::PopID();
		ImGui::PopID();
	}

	void InspectorPanel::DrawMeshInstances(MeshInstancesComponent& c)
	{
		if (UI::BeginPropertyGrid("MeshInstances"))
		{
			UI::PropertyAsset("Mesh", c.MeshPath, AssetType::Mesh, "A glTF model or a built-in shape, drawn once per copy", true);
			UI::PropertyAsset("Material", c.MaterialPath, AssetType::Material, "Overrides every copy's material");
			UI::Property("Cast Shadows", c.CastShadows);
			UI::Property("Visible", c.Visible);
			UI::EndPropertyGrid();
		}

		// A city can hold many thousands of copies: the first ones are listed to place by hand, and scripts
		// (add_instance, set_instance) place any number.
		constexpr size_t c_ListedCopies = 50;
		ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
		ImGui::TextDisabled("%zu %s, placed relative to the entity", c.Instances.size(), c.Instances.size() == 1 ? "copy" : "copies");
		ImGui::PopFont();

		std::optional<size_t> removed;
		for (size_t i = 0; i < std::min(c.Instances.size(), c_ListedCopies); i++)
		{
			MeshInstance& instance = c.Instances[i];
			ImGui::PushID(static_cast<int>(i));
			const std::string label = "Copy " + std::to_string(i + 1);
			const bool open = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth);
			if (ImGui::BeginPopupContextItem("CopyMenu"))
			{
				if (ImGui::MenuItem(ICON_TRASH_2 "  Remove Copy"))
					removed = i;
				ImGui::EndPopup();
			}
			if (open)
			{
				if (UI::BeginPropertyGrid("Copy"))
				{
					UI::PropertyVec3("Position", instance.Position);
					glm::vec3 degrees = glm::degrees(instance.Rotation);
					if (UI::PropertyVec3("Rotation", degrees, 0.0f, 0.5f))
						instance.Rotation = glm::radians(degrees);
					UI::PropertyVec3("Scale", instance.Scale, 1.0f);
					UI::EndPropertyGrid();
				}
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
		if (c.Instances.size() > c_ListedCopies)
		{
			ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
			ImGui::TextDisabled("and %zu more (scripts place them all)", c.Instances.size() - c_ListedCopies);
			ImGui::PopFont();
		}
		if (removed)
		{
			c.Instances.erase(c.Instances.begin() + static_cast<std::ptrdiff_t>(*removed));
			m_Editor.CommitChange("Remove copy");
		}

		// A new copy goes a little past the last one, so it can be seen; the first goes on the entity.
		if (c.Instances.size() < MeshInstancesComponent::MaxInstances && ImGui::Button(ICON_PLUS "  Add Copy", ImVec2(-FLT_MIN, 0.0f)))
		{
			MeshInstance instance = c.Instances.empty() ? MeshInstance {} : c.Instances.back();
			if (!c.Instances.empty())
				instance.Position.x += 2.0f;
			c.Instances.push_back(instance);
			m_Editor.CommitChange("Add copy");
		}
	}

	void InspectorPanel::DrawTerrainTools(Entity entity, TerrainComponent& c)
	{
		using TerrainSculpting::TerrainTool;
		if (c.TerrainPath.empty())
		{
			// The tools change a .bterrain file, so the ground keeps its shape with the scene.
			ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
			ImGui::TextDisabled("Make a terrain file to sculpt and paint by hand");
			ImGui::PopFont();
			static constexpr const char* c_Resolutions[] = { "128 x 128 cells", "256 x 256 cells", "512 x 512 cells", "1024 x 1024 cells", "2048 x 2048 cells" };
			static constexpr uint32_t c_ResolutionValues[] = { 128, 256, 512, 1024, 2048 };
			if (UI::BeginPropertyGrid("NewTerrain"))
			{
				UI::PropertyCombo("Resolution", m_NewTerrainResolution, c_Resolutions, IM_ARRAYSIZE(c_Resolutions),
					"Height points along each side. More is finer ground and a bigger file");
				UI::EndPropertyGrid();
			}
			m_NewTerrainResolution = std::clamp(m_NewTerrainResolution, 0, static_cast<int>(IM_ARRAYSIZE(c_Resolutions)) - 1);
			if (ImGui::Button(ICON_PLUS "  Create Terrain File", ImVec2(-FLT_MIN, 0.0f)))
				m_Editor.CreateTerrainFile(entity, c_ResolutionValues[m_NewTerrainResolution]);
			return;
		}

		struct ToolButton
		{
			TerrainTool Tool;
			const char* Icon;
			const char* Tip;
		};
		static constexpr ToolButton c_Tools[] = {
			{ TerrainTool::Select, ICON_MOUSE_POINTER_2, "Select: clicks pick and the gizmo moves" },
			{ TerrainTool::Raise, ICON_ARROW_UP, "Raise the ground under the brush" },
			{ TerrainTool::Lower, ICON_ARROW_DOWN, "Lower the ground under the brush" },
			{ TerrainTool::Smooth, ICON_SPLINE, "Smooth out bumps" },
			{ TerrainTool::Flatten, ICON_MINUS, "Flatten to the height where the stroke starts" },
			{ TerrainTool::Paint, ICON_PAINTBRUSH, "Paint the chosen layer" },
			{ TerrainTool::Holes, ICON_CIRCLE_DASHED, "Cut holes: nothing is drawn there and nothing stands on it" },
			{ TerrainTool::FillHoles, ICON_CIRCLE_DOT, "Fill holes back in" },
		};
		const TerrainTool current = m_Editor.GetTerrainTool();
		const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * (IM_ARRAYSIZE(c_Tools) - 1)) / IM_ARRAYSIZE(c_Tools);
		for (const ToolButton& button : c_Tools)
		{
			ImGui::PushID(static_cast<int>(button.Tool));
			const bool active = button.Tool == current;
			if (active)
				ImGui::PushStyleColor(ImGuiCol_Button, Theme::Accent);
			if (ImGui::Button(button.Icon, ImVec2(std::max(width, 1.0f), 0.0f)))
				m_Editor.SetTerrainTool(button.Tool);
			if (active)
				ImGui::PopStyleColor();
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("%s", button.Tip);
			ImGui::PopID();
			ImGui::SameLine();
		}
		ImGui::NewLine();

		TerrainSculpting::BrushSettings& brush = m_Editor.GetTerrainBrush();
		if (UI::BeginPropertyGrid("TerrainBrush"))
		{
			UI::PropertySlider("Brush Size", brush.Radius, 0.5f, 200.0f, "%.1f m", "The brush's radius");
			UI::PropertySlider("Strength", brush.Strength, 0.0f, 1.0f);
			if (current == TerrainTool::Paint && !c.Layers.empty())
			{
				std::vector<std::string> names;
				for (size_t i = 0; i < c.Layers.size(); i++)
					names.push_back("Layer " + std::to_string(i + 1) + (c.Layers[i].AlbedoPath.empty() ? "" : "  " + std::filesystem::path(c.Layers[i].AlbedoPath).stem().string()));
				std::vector<const char*> items;
				for (const std::string& name : names)
					items.push_back(name.c_str());
				int layer = static_cast<int>(std::min<size_t>(brush.Layer, c.Layers.size() - 1));
				if (UI::PropertyCombo("Layer", layer, items.data(), static_cast<int>(items.size()), "The layer the brush paints"))
					brush.Layer = static_cast<uint32_t>(layer);
			}
			UI::EndPropertyGrid();
		}
		if (m_Editor.GetUnsavedTerrains().contains(c.TerrainPath))
		{
			ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
			ImGui::TextDisabled("Changed: saved with the scene (Ctrl+S)");
			ImGui::PopFont();
		}
	}

	void InspectorPanel::DrawTerrain(Entity entity, TerrainComponent& c)
	{
		DrawTerrainTools(entity, c);

		if (UI::BeginPropertyGrid("Terrain"))
		{
			UI::PropertyAsset("Terrain File", c.TerrainPath, AssetType::Terrain,
				"The .bterrain file with its shape, painted layers and holes. Empty: a flat terrain that lasts while the game runs");
			UI::Property("Size", c.Size, 1.0f, TerrainComponent::MinSize, TerrainComponent::MaxSize, "%.1f m", "Meters along each side, centered on the entity");
			UI::Property("Cast Shadows", c.CastShadows);
			UI::Property("Visible", c.Visible);
			UI::Property("Collision", c.Collision, "Static ground for bodies and characters, without a RigidBody");
			UI::EndPropertyGrid();
		}

		ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
		if (c.RuntimeData)
			ImGui::TextDisabled("%u x %u cells, %.2f m each", c.RuntimeData->GetResolution(), c.RuntimeData->GetResolution(), c.GetCellSize(c.RuntimeData->GetResolution()));
		ImGui::TextDisabled("Layers, painted on with the terrain's weights");
		ImGui::PopFont();

		std::optional<size_t> removed;
		for (size_t i = 0; i < c.Layers.size(); i++)
		{
			TerrainLayer& layer = c.Layers[i];
			ImGui::PushID(static_cast<int>(i));
			const std::string label = "Layer " + std::to_string(i + 1) + (layer.AlbedoPath.empty() ? "" : "  " + std::filesystem::path(layer.AlbedoPath).stem().string());
			const bool open = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth | (i == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0));
			if (ImGui::BeginPopupContextItem("LayerMenu"))
			{
				if (ImGui::MenuItem(ICON_TRASH_2 "  Remove Layer", nullptr, false, c.Layers.size() > 1))
					removed = i;
				ImGui::EndPopup();
			}
			if (open)
			{
				if (UI::BeginPropertyGrid("Layer"))
				{
					UI::PropertyAsset("Albedo", layer.AlbedoPath, AssetType::Texture, "The layer's image; without one it's its tint");
					UI::PropertyAsset("Normal Map", layer.NormalPath, AssetType::Texture);
					UI::PropertyColor("Tint", layer.Tint);
					UI::Property("Tile Size", layer.TileSize, 0.05f, 0.01f, 100000.0f, "%.2f m", "Meters one repeat of the layer's textures covers");
					UI::PropertySlider("Roughness", layer.Roughness, 0.0f, 1.0f);
					UI::PropertySlider("Metallic", layer.Metallic, 0.0f, 1.0f);
					UI::PropertySlider("Normal Strength", layer.NormalStrength, 0.0f, 4.0f);
					UI::EndPropertyGrid();
				}
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
		if (removed)
		{
			c.Layers.erase(c.Layers.begin() + static_cast<std::ptrdiff_t>(*removed));
			m_Editor.CommitChange("Remove terrain layer");
		}
		if (c.Layers.size() < TerrainComponent::MaxLayers && ImGui::Button(ICON_PLUS "  Add Layer", ImVec2(-FLT_MIN, 0.0f)))
		{
			c.Layers.push_back(TerrainLayer {});
			m_Editor.CommitChange("Add terrain layer");
		}
	}

	void InspectorPanel::DrawVoxelTools(VoxelTerrainComponent& c)
	{
		using VoxelSculpting::VoxelTool;
		struct ToolButton
		{
			VoxelTool Tool;
			const char* Icon;
			const char* Tip;
		};
		static constexpr ToolButton c_Tools[] = {
			{ VoxelTool::Select, ICON_MOUSE_POINTER_2, "Select: clicks pick and the gizmo moves" },
			{ VoxelTool::Place, ICON_BOX, "Place a block on the face clicked" },
			{ VoxelTool::Remove, ICON_ERASER, "Remove the block clicked" },
			{ VoxelTool::Add, ICON_DIAMOND_PLUS, "Add a ball of the material where you drag" },
			{ VoxelTool::Dig, ICON_DIAMOND_MINUS, "Dig a ball out where you drag" },
			{ VoxelTool::Paint, ICON_PAINTBRUSH, "Paint the material onto the voxels under the brush" },
			{ VoxelTool::Smooth, ICON_SPLINE, "Smooth out bumps and fill dips" },
			{ VoxelTool::Flatten, ICON_MINUS, "Flatten to the height where the stroke starts" },
			{ VoxelTool::Box, ICON_SQUARE_DASHED, "Drag from corner to corner to fill or empty a box" },
		};
		const VoxelTool current = m_Editor.GetVoxelTool();
		const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * (IM_ARRAYSIZE(c_Tools) - 1)) / IM_ARRAYSIZE(c_Tools);
		for (const ToolButton& button : c_Tools)
		{
			ImGui::PushID(static_cast<int>(button.Tool));
			const bool active = button.Tool == current;
			if (active)
				ImGui::PushStyleColor(ImGuiCol_Button, Theme::Accent);
			if (ImGui::Button(button.Icon, ImVec2(std::max(width, 1.0f), 0.0f)))
				m_Editor.SetVoxelTool(button.Tool);
			if (active)
				ImGui::PopStyleColor();
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("%s", button.Tip);
			ImGui::PopID();
			ImGui::SameLine();
		}
		ImGui::NewLine();
		if (current == VoxelTool::Select)
			return;

		VoxelSculpting::BrushSettings& brush = m_Editor.GetVoxelBrush();
		if (UI::BeginPropertyGrid("VoxelBrush"))
		{
			const bool uses = current != VoxelTool::Remove && current != VoxelTool::Smooth && !(current == VoxelTool::Box && !brush.BoxFill);
			if (uses && !c.Materials.empty())
			{
				std::vector<std::string> names;
				for (size_t i = 0; i < c.Materials.size(); i++)
					names.push_back(std::to_string(i + 1) + "  " + (c.Materials[i].Name.empty() ? std::string("Material") : c.Materials[i].Name));
				std::vector<const char*> items;
				for (const std::string& name : names)
					items.push_back(name.c_str());
				int chosen = std::clamp(static_cast<int>(brush.Material) - 1, 0, static_cast<int>(items.size()) - 1);
				if (UI::PropertyCombo("Material", chosen, items.data(), static_cast<int>(items.size()), "What the tool builds or paints with. Ctrl+click a voxel to pick its material"))
					brush.Material = static_cast<uint8_t>(chosen + 1);
			}
			if (VoxelSculpting::UsesBrush(current))
				UI::PropertySlider("Brush Size", brush.Radius, VoxelSculpting::BrushSettings::MinRadius, VoxelSculpting::BrushSettings::MaxRadius, "%.2f m",
					"The brush's radius");
			if (current == VoxelTool::Smooth)
				UI::PropertySlider("Strength", brush.Strength, 0.0f, 1.0f, "%.2f", "How fast it smooths");
			if (current == VoxelTool::Box)
			{
				static const char* const c_Modes[] = { "Fill", "Empty" };
				int mode = brush.BoxFill ? 0 : 1;
				if (UI::PropertyCombo("Box", mode, c_Modes, 2, "Fill: builds up from the faces clicked. Empty: digs down into the voxels clicked"))
					brush.BoxFill = mode == 0;
				UI::Property("Height", brush.BoxHeight, 1, VoxelSculpting::BrushSettings::MaxBoxHeight, "Voxels up (fill) or down (empty)");
			}
			UI::EndPropertyGrid();
		}
		ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
		if (c.VoxelPath.empty())
			ImGui::TextDisabled("The first stroke makes a .bvoxel file under Voxels");
		else if (m_Editor.GetUnsavedVoxels().contains(c.VoxelPath))
			ImGui::TextDisabled("Changed: saved with the scene (Ctrl+S)");
		ImGui::PopFont();
	}

	void InspectorPanel::DrawVoxelTerrain(Entity entity, VoxelTerrainComponent& c)
	{
		DrawVoxelTools(c);

		if (UI::BeginPropertyGrid("VoxelTerrain"))
		{
			UI::PropertyAsset("Voxel File", c.VoxelPath, AssetType::Voxels,
				"The .bvoxel file with its voxels. Empty: a grid of its own, a floor a quarter of its height deep, that lasts while the game runs");
			if (c.VoxelPath.empty())
			{
				glm::ivec3 size = c.Size;
				bool resized = UI::Property("Width", size.x, 1, VoxelData::c_MaxSize.x, "Voxels along x");
				resized |= UI::Property("Height", size.y, 1, VoxelData::c_MaxSize.y, "Voxels up");
				resized |= UI::Property("Depth", size.z, 1, VoxelData::c_MaxSize.z, "Voxels along z");
				if (resized)
					c.Size = glm::clamp(size, glm::ivec3(1), VoxelData::c_MaxSize);
			}
			UI::Property("Voxel Size", c.VoxelSize, 0.01f, VoxelTerrainComponent::MinVoxelSize, VoxelTerrainComponent::MaxVoxelSize, "%.2f m",
				"Meters along each side of a voxel");
			static const char* const c_Styles[] = { "Blocky", "Smooth" };
			int style = static_cast<int>(c.Style);
			if (UI::PropertyCombo("Style", style, c_Styles, 2, "Blocky: every voxel a cube. Smooth: a rounded surface through the voxels"))
				c.Style = static_cast<VoxelStyle>(style);
			UI::Property("Cast Shadows", c.CastShadows);
			UI::Property("Visible", c.Visible);
			UI::Property("Collision", c.Collision, "Static ground for bodies and characters, without a RigidBody");
			UI::Property("Rebuild Navmesh In Play", c.NavRebuild,
				"While the game runs, the navmesh under voxels that changed bakes again once digging pauses (in a scene with a navmesh)");
			UI::PropertySlider("Debris Amount", c.DebrisAmount, 0.0f, VoxelTerrainComponent::MaxDebrisAmount, "%.2f",
				"Debris chunks for each voxel scripts dig out while the game runs. 0: none");
			if (c.DebrisAmount > 0.0f)
			{
				UI::Property("Debris Size", c.DebrisSize, 0.01f, VoxelTerrainComponent::MinDebrisSize, VoxelTerrainComponent::MaxDebrisSize, "%.2f m",
					"How big each chunk is, meters across");
				UI::Property("Debris Lifetime", c.DebrisLifetime, 0.05f, VoxelTerrainComponent::MinDebrisLifetime, VoxelTerrainComponent::MaxDebrisLifetime,
					"%.1f s", "Seconds a chunk lasts");
			}
			UI::EndPropertyGrid();
		}

		ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
		if (c.RuntimeData)
		{
			const glm::ivec3 size = c.RuntimeData->GetSize();
			ImGui::TextDisabled("%d x %d x %d voxels, %.2f m each", size.x, size.y, size.z, c.VoxelSize);
		}
		ImGui::PopFont();

		if (ImGui::TreeNodeEx("Generate", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen))
		{
			// The layers are materials 1, 2 and 3, named as the terrain names them.
			auto layerName = [&c](size_t number, const char* fallback)
			{
				return number <= c.Materials.size() && !c.Materials[number - 1].Name.empty() ? c.Materials[number - 1].Name : std::string(fallback);
			};
			VoxelGenerateSettings& settings = m_VoxelGenerate;
			if (UI::BeginPropertyGrid("VoxelGenerate"))
			{
				int seed = static_cast<int>(settings.Seed);
				if (UI::Property("Seed", seed, 0, std::numeric_limits<int>::max(), "The same seed makes the same land every time"))
					settings.Seed = static_cast<uint32_t>(std::max(seed, 0));
				UI::Property("Hill Height", settings.HillHeight, 0.1f, 0.0f, VoxelGenerateSettings::MaxHillHeight, "%.1f voxels",
					"Voxels from the lowest valleys to the highest hilltops");
				UI::PropertySlider("Bumpiness", settings.Bumpiness, 0.0f, 1.0f, "%.2f", "0: long, gentle hills. 1: many small, rough ones");
				UI::PropertySlider("Caves", settings.Caves, 0.0f, 1.0f, "%.2f", "How much of the stone is hollowed into tunnels: 0 none");
				const std::string topName = layerName(1, "material 1"), middleName = layerName(2, "material 2"), deepName = layerName(3, "material 3");
				const std::string top = topName + " Depth", middle = middleName + " Depth";
				const std::string topTip = "Voxels of " + topName + " (material 1) at the surface";
				const std::string middleTip = "Voxels of " + middleName + " (material 2) under it, with " + deepName + " (material 3) below";
				UI::Property(top.c_str(), settings.TopDepth, 0, VoxelGenerateSettings::MaxLayerDepth, topTip.c_str());
				UI::Property(middle.c_str(), settings.MiddleDepth, 0, VoxelGenerateSettings::MaxLayerDepth, middleTip.c_str());
				UI::EndPropertyGrid();
			}
			const float spacing = ImGui::GetStyle().ItemSpacing.x;
			const float half = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
			if (ImGui::Button(ICON_DICES "  New Seed", ImVec2(std::max(half, 1.0f), 0.0f)))
			{
				std::random_device device;
				settings.Seed = std::uniform_int_distribution<uint32_t>(1, static_cast<uint32_t>(std::numeric_limits<int>::max()))(device);
			}
			UI::Tooltip("Picks a seed at random, for different land");
			ImGui::SameLine();
			if (ImGui::Button(ICON_MOUNTAIN "  Generate", ImVec2(std::max(half, 1.0f), 0.0f)))
				m_Editor.GenerateVoxelTerrain(entity, settings);
			UI::Tooltip("Replaces every voxel with land from these settings (Ctrl+Z undoes it). A terrain without a file gets one under Voxels, "
				"saved with the scene");
			ImGui::TreePop();
		}

		ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
		ImGui::TextDisabled("Materials, numbered from 1 (0 is air)");
		ImGui::PopFont();
		std::optional<size_t> removed;
		for (size_t i = 0; i < c.Materials.size(); i++)
		{
			VoxelMaterial& material = c.Materials[i];
			ImGui::PushID(static_cast<int>(i));
			const std::string label = std::to_string(i + 1) + "  " + (material.Name.empty() ? std::string("Material") : material.Name);
			const bool open = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth);
			if (ImGui::BeginPopupContextItem("MaterialMenu"))
			{
				if (ImGui::MenuItem(ICON_TRASH_2 "  Remove Material", nullptr, false, c.Materials.size() > 1))
					removed = i;
				ImGui::EndPopup();
			}
			if (open)
			{
				if (UI::BeginPropertyGrid("VoxelMaterial"))
				{
					UI::Property("Name", material.Name);
					UI::PropertyColor("Color", material.Color);
					UI::PropertyAsset("Top", material.TopTexture, AssetType::Texture, "The image on surfaces facing up");
					UI::PropertyAsset("Side", material.SideTexture, AssetType::Texture, "The image on the sides; empty: the top's");
					UI::PropertyAsset("Bottom", material.BottomTexture, AssetType::Texture, "The image underneath; empty: the side's");
					UI::PropertySlider("Roughness", material.Roughness, 0.0f, 1.0f);
					UI::Property("Hits", material.Hits, 1, VoxelMaterial::MaxHits, "How many hits of damage break a voxel of it");
					UI::PropertyAsset("Debris Mesh", material.DebrisMesh, AssetType::Mesh,
						"The model its debris chunks are. Empty: small cubes that look like it");
					UI::EndPropertyGrid();
				}
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
		if (removed)
		{
			c.Materials.erase(c.Materials.begin() + static_cast<std::ptrdiff_t>(*removed));
			m_Editor.CommitChange("Remove voxel material");
		}
		if (c.Materials.size() < VoxelMaterial::MaxMaterials && ImGui::Button(ICON_PLUS "  Add Material", ImVec2(-FLT_MIN, 0.0f)))
		{
			c.Materials.push_back(VoxelMaterial { "Material " + std::to_string(c.Materials.size() + 1) });
			m_Editor.CommitChange("Add voxel material");
		}
	}

	void InspectorPanel::DrawMeshRenderer(Entity entity, MeshRendererComponent& c)
	{
		// Any material path draws instead of the mesh's materials; only a .bmat file can be edited here.
		const bool usesMaterial = !c.MaterialPath.empty();
		const bool hasMaterialOverride = usesMaterial && AssetManager::GetAssetType(c.MaterialPath) == AssetType::Material;

		// The mesh's own materials, each name once, with the color this entity draws it in. A mesh with one
		// material (a cube, a one-material model) gets a plain Color row; a model with several gets a list.
		struct MeshColorRow { std::string Name; glm::vec4 Color; bool Own; };
		std::vector<MeshColorRow> colorRows;
		if (!usesMaterial && c.RuntimeMesh)
		{
			for (const Ref<Material>& material : c.RuntimeMesh->GetUsedMaterials())
			{
				const std::string& name = material->GetName();
				if (std::any_of(colorRows.begin(), colorRows.end(), [&name](const MeshColorRow& row) { return row.Name == name; }))
					continue;
				const glm::vec4* own = c.FindMaterialColor(name);
				colorRows.push_back({ name, own ? *own : material->GetProperties().AlbedoColor, own != nullptr });
			}
		}

		// Edits one row: stores this entity's color for the material, and right-click gives the mesh's back.
		auto drawColorRow = [&](const char* label, const MeshColorRow& row, const char* tooltip)
		{
			glm::vec4 color = row.Color;
			ImGui::PushID(row.Name.c_str());
			if (UI::PropertyColor(label, color, false, tooltip))
			{
				auto it = std::find_if(c.MaterialColors.begin(), c.MaterialColors.end(), [&row](const MeshMaterialColor& entry) { return entry.Material == row.Name; });
				if (it != c.MaterialColors.end())
					it->Color = color;
				else
					c.MaterialColors.push_back({ row.Name, color });
			}
			if (row.Own && ImGui::BeginPopupContextItem("MaterialColorMenu"))
			{
				if (ImGui::MenuItem(ICON_REFRESH_CW "  Use the mesh's color"))
				{
					std::erase_if(c.MaterialColors, [&row](const MeshMaterialColor& entry) { return entry.Material == row.Name; });
					m_Editor.CommitChange("Reset material color");
				}
				ImGui::EndPopup();
			}
			ImGui::PopID();
		};

		if (UI::BeginPropertyGrid("MeshRenderer"))
		{
			UI::PropertyAsset("Mesh", c.MeshPath, AssetType::Mesh, "A glTF model or a built-in shape", true);
			UI::PropertyAsset("Material", c.MaterialPath, AssetType::Material, "Overrides every submesh's material");
			UI::Property("Cast Shadows", c.CastShadows);
			UI::Property("Visible", c.Visible);
			if (colorRows.size() == 1)
				drawColorRow("Color", colorRows.front(), "This entity's color; other entities with the mesh keep theirs. Right-click to use the mesh's color");
			if (usesMaterial)
			{
				// This entity's color for its material: other entities with the material keep theirs.
				const Ref<Material> material = c.RuntimeMaterial ? c.RuntimeMaterial : AssetManager::GetMaterial(c.MaterialPath);
				glm::vec4 color = c.OverrideColor.value_or(material ? material->GetProperties().AlbedoColor : glm::vec4(1.0f));
				if (UI::PropertyColor("Color", color, false, "This entity's color for the material; other entities with it keep theirs. Right-click to use the material's color"))
					c.OverrideColor = color;
				if (c.OverrideColor && ImGui::BeginPopupContextItem("OverrideColorMenu"))
				{
					if (ImGui::MenuItem(ICON_REFRESH_CW "  Use the material's color"))
					{
						c.OverrideColor.reset();
						m_Editor.CommitChange("Reset material color");
					}
					ImGui::EndPopup();
				}
			}
			UI::EndPropertyGrid();
		}

		// A model of several pieces (a body, a sword, a helmet): each can be hidden on this entity.
		if (c.RuntimeMesh)
		{
			const std::vector<std::string> parts = c.RuntimeMesh->GetPartNames();
			if (parts.size() > 1 && ImGui::TreeNodeEx("Pieces", ImGuiTreeNodeFlags_SpanAvailWidth))
			{
				if (UI::BeginPropertyGrid("Pieces"))
				{
					for (const std::string& part : parts)
					{
						bool visible = !c.IsPartHidden(part);
						ImGui::PushID(part.c_str());
						if (UI::Property(part.c_str(), visible, "Draw this piece of the model on this entity; other entities with the mesh keep theirs"))
						{
							if (visible)
								std::erase(c.HiddenParts, part);
							else if (c.HiddenParts.size() < MeshRendererComponent::MaxHiddenParts)
								c.HiddenParts.push_back(part);
						}
						ImGui::PopID();
					}
					UI::EndPropertyGrid();
				}
				ImGui::TreePop();
			}
		}

		if (hasMaterialOverride)
		{
			if (ImGui::TreeNodeEx("Material Properties", ImGuiTreeNodeFlags_SpanAvailWidth))
			{
				if (Ref<Material> material = AssetManager::GetMaterial(c.MaterialPath))
					DrawMaterialEditor(material, c.MaterialPath);
				ImGui::TreePop();
			}
		}
		else if (!usesMaterial && c.RuntimeMesh)
		{
			const auto& materials = c.RuntimeMesh->GetMaterials();
			ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
			ImGui::TextDisabled("%zu submesh(es), %zu material(s) from the mesh", c.RuntimeMesh->GetSubmeshes().size(), colorRows.size());
			ImGui::PopFont();

			// A model with several materials (a goblin's skin and clothes): one color each, for this entity.
			if (colorRows.size() > 1 && ImGui::TreeNodeEx("Material Colors", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (UI::BeginPropertyGrid("MaterialColors"))
				{
					for (const MeshColorRow& row : colorRows)
						drawColorRow(row.Name.c_str(), row, "This entity's color for the material; other entities with the mesh keep theirs. Right-click to use the mesh's color");
					UI::EndPropertyGrid();
				}
				ImGui::TreePop();
			}

			if (ImGui::Button(ICON_PALETTE "  Create Material Override", ImVec2(-FLT_MIN, 0.0f)))
			{
				// Starts from the material the mesh draws with, in this entity's color, so the look stays the same.
				const std::vector<Ref<Material>> used = c.RuntimeMesh->GetUsedMaterials();
				Ref<Material> material = !used.empty() ? used.front()->Clone() : materials.empty() ? CreateRef<Material>("Material") : materials.front()->Clone();
				if (!colorRows.empty() && colorRows.front().Own)
					material->EditProperties().AlbedoColor = colorRows.front().Color;
				material->SetName(entity.GetName());
				std::string path = "Materials/" + entity.GetName() + ".bmat";
				for (int suffix = 1; AssetManager::Exists(path); suffix++)
					path = "Materials/" + entity.GetName() + "_" + std::to_string(suffix) + ".bmat";
				if (AssetManager::SaveMaterial(material, path))
				{
					c.MaterialPath = path;
					m_Editor.CommitChange("Create material");
				}
			}
		}
	}

	void InspectorPanel::FlushTileSetSave()
	{
		if (m_PendingTileSetSave && !AssetManager::SaveTileSet(m_PendingTileSetSave, m_PendingTileSetPath))
			BW_ERROR("Could not save the tileset '{}'", m_PendingTileSetPath);
		m_PendingTileSetSave.reset();
		m_PendingTileSetPath.clear();
	}

	void InspectorPanel::DrawTileSetEditor(const Ref<TileSet>& tileSet, const std::string& assetPath)
	{
		bool changed = false;
		if (UI::BeginPropertyGrid("TileSet"))
		{
			std::string texture = tileSet->GetTexturePath();
			if (UI::PropertyAsset("Image", texture, AssetType::Texture, "The image its tiles are cut from"))
			{
				tileSet->SetTexturePath(texture);
				changed = true;
			}
			glm::ivec2 size = tileSet->GetTileSize(), margin = tileSet->GetMargin(), spacing = tileSet->GetSpacing();
			if (UI::PropertyIntPair("Tile Size", size, 1, TileSet::MaxTileSize, "A tile's width and height in the image, in pixels"))
			{
				tileSet->SetTileSize(size);
				changed = true;
			}
			if (UI::PropertyIntPair("Margin", margin, 0, TileSet::MaxGap, "Pixels left empty around the image's edge: left and right, top and bottom"))
			{
				tileSet->SetMargin(margin);
				changed = true;
			}
			if (UI::PropertyIntPair("Spacing", spacing, 0, TileSet::MaxGap, "Pixels left empty between neighboring tiles"))
			{
				tileSet->SetSpacing(spacing);
				changed = true;
			}
			const char* filters[] = { "Linear", "Nearest" };
			int filter = static_cast<int>(tileSet->GetFilter());
			if (UI::PropertyCombo("Filter", filter, filters, 2, "Nearest keeps pixel art sharp; Linear smooths (give tiles spacing in the image then)"))
			{
				tileSet->SetFilter(static_cast<TextureFilter>(filter));
				changed = true;
			}
			UI::EndPropertyGrid();
		}

		// The tiles: solid or not, terrains, animation.
		changed |= m_TileSetEditor.Draw(*tileSet);

		if (changed)
		{
			if (m_PendingTileSetSave && m_PendingTileSetSave != tileSet)
				FlushTileSetSave();
			m_PendingTileSetSave = tileSet;
			m_PendingTileSetPath = assetPath;
		}
	}

	bool InspectorPanel::DrawMaterialEditor(const Ref<Material>& material, const std::string& assetPath)
	{
		bool changed = false;
		MaterialProperties properties = material->GetProperties();
		if (UI::BeginPropertyGrid("Material"))
		{
			changed |= UI::PropertyColor("Albedo", properties.AlbedoColor);
			changed |= UI::Property("Unlit", properties.Unlit, "Shows the albedo (and emissive) as they are, with no lights, shade or shadows on it: "
				"for flat-shaded art and sprites. Metallic, Roughness and the normal map then do nothing. It still casts shadows.");
			ImGui::BeginDisabled(properties.Unlit);
			changed |= UI::PropertySlider("Metallic", properties.Metallic, 0.0f, 1.0f);
			changed |= UI::PropertySlider("Roughness", properties.Roughness, 0.0f, 1.0f);
			ImGui::EndDisabled();
			changed |= UI::PropertyColor("Emissive", properties.EmissiveColor);
			changed |= UI::Property("Emissive Intensity", properties.EmissiveIntensity, 0.05f, 0.0f, 1000.0f, "%.2f");
			ImGui::BeginDisabled(properties.Unlit);
			changed |= UI::PropertySlider("Normal Strength", properties.NormalStrength, 0.0f, 2.0f);
			ImGui::EndDisabled();
			const char* modes[] = { "Opaque", "Mask", "Blend" };
			int mode = static_cast<int>(properties.Mode);
			if (UI::PropertyCombo("Alpha Mode", mode, modes, 3))
			{
				properties.Mode = static_cast<AlphaMode>(mode);
				changed = true;
			}
			if (properties.Mode == AlphaMode::Mask)
				changed |= UI::PropertySlider("Alpha Cutoff", properties.AlphaCutoff, 0.0f, 1.0f);
			changed |= UI::Property("Double Sided", properties.DoubleSided);
			const char* filters[] = { "Smooth", "Pixelated" };
			int filter = static_cast<int>(properties.Filter);
			if (UI::PropertyCombo("Texture Filter", filter, filters, 2, "Pixelated keeps each texture pixel a sharp square, for pixel art and palette textures"))
			{
				properties.Filter = static_cast<TextureFilter>(filter);
				changed = true;
			}
			const char* wraps[] = { "Repeat", "Clamp", "Mirror" };
			int wrapU = static_cast<int>(properties.WrapU);
			if (UI::PropertyCombo("Wrap U", wrapU, wraps, 3, "What textures do past their left and right edges"))
			{
				properties.WrapU = static_cast<TextureWrap>(wrapU);
				changed = true;
			}
			int wrapV = static_cast<int>(properties.WrapV);
			if (UI::PropertyCombo("Wrap V", wrapV, wraps, 3, "What textures do past their top and bottom edges"))
			{
				properties.WrapV = static_cast<TextureWrap>(wrapV);
				changed = true;
			}
			changed |= UI::PropertyVec2("UV Tiling", properties.UVTiling);
			changed |= UI::PropertyVec2("UV Offset", properties.UVOffset);

			// Each texture, and under one that's set, the mesh UV map it reads (a model's file says which).
			const char* uvMaps[Mesh::MaxUVMaps] = { "UV Map 0", "UV Map 1", "UV Map 2", "UV Map 3", "UV Map 4", "UV Map 5", "UV Map 6", "UV Map 7" };
			auto textureField = [&](const char* label, std::string& path, MaterialTextureUse use, void (Material::*setter)(Ref<Texture2D>),
				MaterialTexture texture)
			{
				if (UI::PropertyAsset(label, path, AssetType::Texture))
				{
					(material.get()->*setter)(AssetManager::GetMaterialTexture(path, use));
					changed = true;
				}
				if (path.empty())
					return;
				ImGui::PushID(label);
				int map = properties.GetUVMap(texture);
				if (UI::PropertyCombo("UV Map", map, uvMaps, static_cast<int>(Mesh::MaxUVMaps),
					"Which of the mesh's UV maps this texture reads. A map the mesh doesn't have reads UV Map 0"))
				{
					properties.UVMaps[static_cast<size_t>(texture)] = static_cast<uint8_t>(map);
					changed = true;
				}
				ImGui::PopID();
			};
			textureField("Albedo Map", material->AlbedoMapPath, MaterialTextureUse::Color, &Material::SetAlbedoMap, MaterialTexture::Albedo);
			textureField("Normal Map", material->NormalMapPath, MaterialTextureUse::Normal, &Material::SetNormalMap, MaterialTexture::Normal);
			textureField("Roughness Map", material->RoughnessMapPath, MaterialTextureUse::Data, &Material::SetRoughnessMap, MaterialTexture::Roughness);
			textureField("Metallic Map", material->MetallicMapPath, MaterialTextureUse::Data, &Material::SetMetallicMap, MaterialTexture::Metallic);
			textureField("Metal/Rough Map", material->MetallicRoughnessMapPath, MaterialTextureUse::Data, &Material::SetMetallicRoughnessMap,
				MaterialTexture::MetallicRoughness);
			textureField("Occlusion Map", material->OcclusionMapPath, MaterialTextureUse::Data, &Material::SetOcclusionMap, MaterialTexture::Occlusion);
			textureField("Emissive Map", material->EmissiveMapPath, MaterialTextureUse::Color, &Material::SetEmissiveMap, MaterialTexture::Emissive);
			ShaderParameters& shaderParameters = material->GetShaderParameters();
			if (UI::PropertyAsset("Shader", shaderParameters.ShaderPath, AssetType::Shader,
				"A custom surface shader (.bshader) that changes how this material moves and looks; see docs/Shaders.md. "
				"Its settings show below. Create one in the Content panel: Create > Shader"))
			{
				material->SetShader(AssetManager::GetShader(shaderParameters.ShaderPath));
				changed = true;
			}
			if (material->GetShader() && material->GetShader()->GetKind() == CustomShaderKind::Surface && material->GetShader()->GetDescription().HasVertex)
				changed |= UI::Property("Cull Margin", properties.CullMargin, 0.05f, 0.0f, Material::MaxCullMargin, "%.2f m",
					"How far its shader's vertex() can move the mesh's points, in meters. Culling gives the mesh this much more room, "
					"so a swaying top isn't cut off at the screen's edge or lost from shadows. Bigger costs a little drawing time");
			UI::EndPropertyGrid();
		}
		changed |= DrawShaderParameters(material->GetShaderParameters(), "every material that uses it");

		if (changed)
		{
			material->SetProperties(properties);
			if (m_PendingMaterialSave && m_PendingMaterialSave != material)
				FlushMaterialSave();
			m_PendingMaterialSave = material;
			m_PendingMaterialPath = assetPath;
		}
		return changed;
	}

	bool InspectorPanel::DrawShaderParameters(ShaderParameters& parameters, const char* users)
	{
		const Ref<CustomShader>& shader = parameters.GetShader();
		if (!shader)
			return false;
		bool changed = false;
		ImGui::PushID("ShaderSettings");
		if (ImGui::Button(ICON_BRACES "  Open Shader", ImVec2(-FLT_MIN, 0.0f)))
			m_Editor.GetScriptEditor().OpenScript(shader->GetPath());
		const std::string openTooltip = std::string("Edit the shader's code in the Script workspace; saving it updates ") + users;
		UI::Tooltip(openTooltip.c_str());

		// What's wrong with it: what holds it draws without it until it's fixed.
		if (!parameters.HasReadyShader())
		{
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Error));
			ImGui::TextWrapped("%s", "The shader isn't used until these are fixed:");
			ImGui::PopStyleColor();
			for (const std::string& error : parameters.GetErrors())
				UI::TextMutedWrapped(error.c_str());
		}

		const ShaderDescription& description = shader->GetDescription();
		if (!description.Settings.empty() && UI::BeginPropertyGrid("ShaderSettingsGrid"))
		{
			for (const ShaderSetting& setting : description.Settings)
			{
				// Shown as the rest of the Inspector reads ("edge_color" as "Edge Color"); the tooltip gives the
				// name scripts use.
				std::string shown;
				bool wordStart = true;
				for (const char c : setting.Name)
				{
					if (c == '_')
					{
						if (!shown.empty() && shown.back() != ' ')
							shown += ' ';
						wordStart = true;
						continue;
					}
					shown += wordStart ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
					wordStart = false;
				}
				if (!shown.empty() && shown.back() == ' ')
					shown.pop_back();
				if (shown.empty())
					shown = setting.Name;
				const std::string tooltipText = "'" + setting.Name + "' in the shader and in scripts. Right-click to set it back to the shader's default";
				const char* label = shown.c_str();
				const char* tooltip = tooltipText.c_str();
				ImGui::PushID(setting.Name.c_str());
				bool edited = false;
				if (setting.Type == ShaderSettingType::Texture)
				{
					const auto& textures = parameters.GetTextures();
					const auto found = textures.find(setting.Name);
					std::string path = found != textures.end() ? found->second.Path : std::string();
					const std::string textureTooltip = "'" + setting.Name + "' in the shader and in scripts; empty reads its default (white, black or a flat normal)";
					if (UI::PropertyAsset(label, path, AssetType::Texture, textureTooltip.c_str()))
					{
						if (path.empty())
							parameters.ClearTexture(setting.Name);
						else
							parameters.SetTexture(setting.Name, path, AssetManager::GetMaterialTexture(path, ShaderParameterFiles::GetTextureUse(parameters, setting.Name)));
						changed = true;
					}
					ImGui::PopID();
					continue;
				}

				glm::vec4 value = parameters.GetValue(setting.Name).value_or(setting.Default);
				switch (setting.Type)
				{
					case ShaderSettingType::Float:
						edited = setting.Hint == ShaderSettingHint::Range ? UI::PropertySlider(label, value.x, setting.Min, setting.Max, "%.3f", tooltip)
							: UI::Property(label, value.x, 0.01f, 0.0f, 0.0f, "%.3f", tooltip);
						break;
					case ShaderSettingType::Int:
					{
						int number = static_cast<int>(value.x);
						const bool ranged = setting.Hint == ShaderSettingHint::Range;
						edited = UI::Property(label, number, ranged ? static_cast<int>(std::ceil(setting.Min)) : 0, ranged ? static_cast<int>(std::floor(setting.Max)) : 0, tooltip);
						value.x = static_cast<float>(number);
						break;
					}
					case ShaderSettingType::Bool:
					{
						bool on = value.x != 0.0f;
						edited = UI::Property(label, on, tooltip);
						value.x = on ? 1.0f : 0.0f;
						break;
					}
					case ShaderSettingType::Vec2:
					{
						glm::vec2 vector(value);
						edited = UI::PropertyVec2(label, vector, 0.01f, tooltip);
						value = glm::vec4(vector, 0.0f, 0.0f);
						break;
					}
					case ShaderSettingType::Vec3:
					{
						glm::vec3 vector(value);
						edited = setting.Hint == ShaderSettingHint::Color ? UI::PropertyColor(label, vector, false, tooltip)
							: UI::PropertyVec3(label, vector, 0.0f, 0.01f, tooltip);
						value = glm::vec4(vector, 0.0f);
						break;
					}
					case ShaderSettingType::Vec4:
						edited = setting.Hint == ShaderSettingHint::Color ? UI::PropertyColor(label, value, false, tooltip)
							: UI::PropertyVec4(label, value, 0.01f, tooltip);
						break;
					case ShaderSettingType::Texture:
						break;
				}
				if (edited)
				{
					parameters.SetValue(setting.Name, value);
					changed = true;
				}
				if (ImGui::BeginPopupContextItem("Reset"))
				{
					if (ImGui::MenuItem("Use the shader's default"))
					{
						parameters.ClearValue(setting.Name);
						changed = true;
					}
					ImGui::EndPopup();
				}
				ImGui::PopID();
			}
			UI::EndPropertyGrid();
		}
		ImGui::PopID();
		return changed;
	}

	void InspectorPanel::DrawScriptComponent(Entity entity, ScriptComponent& c)
	{
		// The script, its class (Python) and Run While Paused.
		const auto drawSettings = [&]
		{
			if (UI::BeginPropertyGrid("Script"))
			{
				UI::PropertyAsset("Script", c.ScriptPath, AssetType::Script);
				// A ForgeScript file is one script, so only Python files have a class to choose.
				if (!Scripting::ForgeScriptRuntime::IsForgeScript(c.ScriptPath))
					UI::Property("Class", c.ClassName, "Leave empty to use the first bellows.Script class in the file");
				UI::Property("Run While Paused", c.RunWhilePaused,
					"Keeps this script updating while the game is paused (set_paused), with real frame times: turn it on for a pause "
					"menu that waits or animates. Scripts without it still get UI events like clicked while paused");
				UI::EndPropertyGrid();
			}
		};

		if (c.ScriptPath.empty())
		{
			drawSettings();
			UI::TextMuted("Choose a script (drag one from the Content panel).");
			return;
		}

		// The card's top (design F): the script's first lines, its file, and buttons to open or debug it.
		// Shown before the script loads, so a script with a mistake can still be opened and fixed.
		const bool forgeScript = Scripting::ForgeScriptRuntime::IsForgeScript(c.ScriptPath);
		if (const std::vector<std::string>& preview = GetScriptPreview(c.ScriptPath); !preview.empty())
			ScriptEditorPanel::DrawPreview(preview, forgeScript);
		{
			const float scale = Theme::GetScale();
			const float buttonHeight = std::round(26.0f * scale);
			const char* openLabel = "Open in Script";
			const float openWidth = ImGui::CalcTextSize(openLabel).x + 20.0f * scale;
			const float debugWidth = forgeScript ? buttonHeight + ImGui::GetStyle().ItemSpacing.x : 0.0f;
			const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
			ImGui::AlignTextToFramePadding();
			ImGui::PushFont(Theme::GetFonts().Mono, std::round(ImGui::GetFontSize() * 0.86f));
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Neutral));
			const std::string file = std::filesystem::path(c.ScriptPath).filename().string();
			ImGui::TextUnformatted(file.c_str());
			ImGui::PopStyleColor();
			ImGui::PopFont();
			ImGui::SetItemTooltip("%s", c.ScriptPath.c_str());
			ImGui::SameLine(std::max(ImGui::GetCursorPosX(), right - openWidth - debugWidth));
			if (ImGui::Button(openLabel, ImVec2(openWidth, buttonHeight)))
				m_Editor.GetScriptEditor().OpenScript(c.ScriptPath);
			if (forgeScript)
			{
				ImGui::SameLine();
				if (ImGui::Button(ICON_BUG "##Debug", ImVec2(buttonHeight, buttonHeight)))
					m_Editor.DebugScript(c.ScriptPath);
				UI::Tooltip("Debug this script: opens it with the Debugger, where breakpoints stop the game on a line");
			}
		}
		ImGui::Spacing();

		drawSettings();

		const ScriptClassInfo* info = GetScriptInfo(c.ScriptPath, c.ClassName);
		if (!info)
		{
			const auto& cached = m_ScriptInfoCache[c.ScriptPath + "|" + c.ClassName];
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Error));
			ImGui::TextWrapped(ICON_TRIANGLE_ALERT "  %s", cached.Error.empty() ? "The script could not be loaded." : cached.Error.c_str());
			ImGui::PopStyleColor();
			return;
		}

		// A pause menu whose buttons wait would freeze under the game's pause.
		if (const std::string warning = c.RunWhilePaused ? std::string() : FormatPauseWaitWarning(info->WaitingUIHandlers); !warning.empty())
		{
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
			ImGui::TextWrapped(ICON_TRIANGLE_ALERT "  %s", warning.c_str());
			ImGui::PopStyleColor();
			if (ImGui::SmallButton("Turn On Run While Paused"))
			{
				c.RunWhilePaused = true;
				m_Editor.CommitChange("Run while paused");
			}
		}

		if (info->Fields.empty())
		{
			ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
			ImGui::TextDisabled("%s has no exposed fields", info->ClassName.c_str());
			ImGui::PopFont();
			return;
		}

		UI::SectionHeader(info->ClassName.c_str());
		if (UI::BeginPropertyGrid("ScriptFields"))
		{
			for (const ScriptFieldInfo& field : info->Fields)
			{
				// Show an override set with another number type (10.0 on a whole-number field) as the field's type.
				auto it = c.Fields.find(field.Name);
				ScriptFieldValue value = field.DefaultValue;
				const bool overridden = it != c.Fields.end() && ConvertScriptFieldValue(it->second, field.DefaultValue, value);
				if (DrawFieldValue(field.Name.c_str(), value, entity))
					c.Fields[field.Name] = value;
				if (overridden && ImGui::BeginPopupContextItem(field.Name.c_str()))
				{
					if (ImGui::MenuItem(ICON_REFRESH_CW "  Reset to default"))
					{
						c.Fields.erase(field.Name);
						m_Editor.CommitChange("Reset field");
					}
					ImGui::EndPopup();
				}
			}
			UI::EndPropertyGrid();
		}

		// Drop overrides for fields the script no longer declares.
		std::erase_if(c.Fields, [info](const auto& entry)
		{
			return std::none_of(info->Fields.begin(), info->Fields.end(), [&](const ScriptFieldInfo& field) { return field.Name == entry.first; });
		});
	}

	void InspectorPanel::DrawAddComponentMenu(Entity entity)
	{
		if (ImGui::IsWindowAppearing())
			ImGui::SetKeyboardFocusHere();
		ImGui::SetNextItemWidth(220.0f * Theme::GetScale());
		ImGui::InputTextWithHint("##filter", ICON_SEARCH "  Search", &m_ComponentFilter);

		auto entry = [&]<typename T>(const char* icon, const char* name, const char* category)
		{
			if (entity.HasComponent<T>())
				return;
			std::string lowerName = name, lowerFilter = m_ComponentFilter;
			std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), ::tolower);
			std::transform(lowerFilter.begin(), lowerFilter.end(), lowerFilter.begin(), ::tolower);
			if (!lowerFilter.empty() && lowerName.find(lowerFilter) == std::string::npos)
				return;
			const std::string label = std::string(icon) + "  " + name;
			if (ImGui::Selectable(label.c_str()))
			{
				T& component = entity.AddComponent<T>();
				if constexpr (std::is_same_v<T, BoxColliderComponent>)
				{
					// Fit the collider to the mesh when there is one.
					if (auto* meshRenderer = entity.TryGetComponent<MeshRendererComponent>(); meshRenderer && meshRenderer->RuntimeMesh)
					{
						const AABB& bounds = meshRenderer->RuntimeMesh->GetBoundingBox();
						component.HalfExtents = glm::max(bounds.GetExtents(), glm::vec3(0.01f));
						component.Offset = bounds.GetCenter();
					}
				}
				if constexpr (std::is_same_v<T, Camera2DComponent>)
				{
					// A 2D camera rides on a Camera.
					if (!entity.HasComponent<CameraComponent>())
						entity.AddComponent<CameraComponent>();
				}
				if constexpr (std::is_same_v<T, SpriteAnimatorComponent>)
				{
					// It plays on a sprite.
					if (!entity.HasComponent<SpriteRendererComponent>())
						entity.AddComponent<SpriteRendererComponent>().Filter = TextureFilter::Nearest;
				}
				if constexpr (std::is_same_v<T, PathSpawnerComponent>)
				{
					// It places copies along a path on the same entity.
					if (!entity.HasComponent<PathComponent>())
						entity.AddComponent<PathComponent>();
				}
				if constexpr (std::is_same_v<T, PathMeshComponent>)
				{
					// It's made from a path on the same entity.
					if (!entity.HasComponent<PathComponent>())
						entity.AddComponent<PathComponent>();
				}
				if constexpr (std::is_same_v<T, PathFollowerComponent>)
				{
					// In the 2D view, it turns like a sprite.
					if (m_Editor.GetCamera().Is2D())
						component.Facing = PathFacing::Forward2D;
				}
				if constexpr (std::is_same_v<T, TextComponent>)
				{
					// Screen text is sized in reference pixels, not meters.
					if (entity.GetScene()->IsInsideUICanvas(entity))
						component.Size = TextComponent::DefaultScreenSize;
				}
				m_Editor.CommitChange(std::string("Add ") + name);
				ImGui::CloseCurrentPopup();
			}
			(void)category;
		};

		if (m_ComponentFilter.empty())
			UI::SectionHeader("Rendering");
		entry.operator()<MeshRendererComponent>(ICON_BOX, "Mesh Renderer", "Rendering");
		entry.operator()<MeshInstancesComponent>(ICON_BOXES, "Mesh Instances", "Rendering");
		entry.operator()<TerrainComponent>(ICON_MAP, "Terrain", "Rendering");
		entry.operator()<VoxelTerrainComponent>(ICON_BRICK_WALL, "Voxel Terrain", "Rendering");
		entry.operator()<AnimatorComponent>(ICON_PERSON_STANDING, "Animator", "Rendering");
		entry.operator()<TimelineComponent>(ICON_CHART_GANTT, "Timeline", "Rendering");
		entry.operator()<CameraComponent>(ICON_CAMERA, "Camera", "Rendering");
		entry.operator()<Camera2DComponent>(ICON_SCAN, "Camera 2D", "Rendering");
		entry.operator()<ScreenEffectsComponent>(ICON_APERTURE, "Screen Effects", "Rendering");
		entry.operator()<SpriteRendererComponent>(ICON_IMAGE, "Sprite Renderer", "Rendering");
		entry.operator()<SpriteAnimatorComponent>(ICON_FILM, "Sprite Animator", "Rendering");
		entry.operator()<TileMapComponent>(ICON_BRICK_WALL, "Tile Map", "Rendering");
		entry.operator()<DirectionalLightComponent>(ICON_SUN, "Directional Light", "Rendering");
		entry.operator()<PointLightComponent>(ICON_LIGHTBULB, "Point Light", "Rendering");
		entry.operator()<SpotLightComponent>(ICON_FLASHLIGHT, "Spot Light", "Rendering");
		entry.operator()<AreaLightComponent>(ICON_LAMP_CEILING, "Area Light", "Rendering");
		entry.operator()<GIVolumeComponent>(ICON_SUN_DIM, "GI Volume", "Rendering");
		entry.operator()<ReflectionProbeComponent>(ICON_APERTURE, "Reflection Probe", "Rendering");
		entry.operator()<SkyLightComponent>(ICON_CLOUD, "Sky Light", "Rendering");
		entry.operator()<TextComponent>(ICON_TYPE, "Text", "Rendering");
		entry.operator()<ParticleEmitterComponent>(ICON_FLAME, "Particle Emitter", "Rendering");
		entry.operator()<TrailComponent>(ICON_SPLINE, "Trail", "Rendering");
		entry.operator()<BeamComponent>(ICON_ZAP, "Beam", "Rendering");
		entry.operator()<EffectShapeComponent>(ICON_CIRCLE_DASHED, "Effect Shape", "Rendering");
		entry.operator()<EffectComponent>(ICON_SPARKLES, "Effect", "Rendering");
		entry.operator()<EffectLayerComponent>(ICON_CHART_GANTT, "Effect Layer", "Rendering");
		entry.operator()<DecalComponent>(ICON_STICKER, "Decal", "Rendering");
		if (m_ComponentFilter.empty())
			UI::SectionHeader("Physics");
		entry.operator()<RigidBodyComponent>(ICON_ATOM, "Rigid Body", "Physics");
		entry.operator()<BoxColliderComponent>(ICON_BOX, "Box Collider", "Physics");
		entry.operator()<SphereColliderComponent>(ICON_CIRCLE, "Sphere Collider", "Physics");
		entry.operator()<CapsuleColliderComponent>(ICON_CIRCLE, "Capsule Collider", "Physics");
		entry.operator()<MeshColliderComponent>(ICON_SHAPES, "Mesh Collider", "Physics");
		entry.operator()<JointComponent>(ICON_LINK, "Joint", "Physics");
		entry.operator()<RagdollComponent>(ICON_PERSON_STANDING, "Ragdoll", "Physics");
		entry.operator()<CharacterControllerComponent>(ICON_USER, "Character Controller", "Physics");
		if (m_ComponentFilter.empty())
			UI::SectionHeader("Physics 2D");
		entry.operator()<RigidBody2DComponent>(ICON_ATOM, "Rigid Body 2D", "Physics 2D");
		entry.operator()<BoxCollider2DComponent>(ICON_SQUARE, "Box Collider 2D", "Physics 2D");
		entry.operator()<CircleCollider2DComponent>(ICON_CIRCLE, "Circle Collider 2D", "Physics 2D");
		entry.operator()<CapsuleCollider2DComponent>(ICON_CIRCLE, "Capsule Collider 2D", "Physics 2D");
		if (m_ComponentFilter.empty())
			UI::SectionHeader("Behavior");
		entry.operator()<ScriptComponent>(ICON_FILE_CODE, "Script", "Behavior");
		entry.operator()<NavAgentComponent>(ICON_FOOTPRINTS, "Nav Agent", "Behavior");
		entry.operator()<NavLinkComponent>(ICON_LINK, "Nav Link", "Behavior");
		entry.operator()<PathComponent>(ICON_ROUTE, "Path", "Behavior");
		entry.operator()<PathFollowerComponent>(ICON_MOVE, "Path Follower", "Behavior");
		entry.operator()<PathMeshComponent>(ICON_ROUTE, "Path Mesh", "Rendering");
		entry.operator()<PathSpawnerComponent>(ICON_BOXES, "Path Spawner", "Rendering");
		entry.operator()<BoneAttachmentComponent>(ICON_PAPERCLIP, "Bone Attachment", "Behavior");
		entry.operator()<AudioSourceComponent>(ICON_VOLUME_2, "Audio Source", "Audio");
		entry.operator()<AudioListenerComponent>(ICON_MUSIC, "Audio Listener", "Audio");
		if (m_ComponentFilter.empty())
			UI::SectionHeader("UI");
		entry.operator()<UICanvasComponent>(ICON_MONITOR, "UI Canvas", "UI");
		entry.operator()<UIRectComponent>(ICON_SCAN, "UI Rect", "UI");
		entry.operator()<UIImageComponent>(ICON_IMAGE, "UI Image", "UI");
		entry.operator()<UILayoutComponent>(ICON_LAYOUT_GRID, "UI Layout", "UI");
		entry.operator()<UIScrollComponent>(ICON_LAYERS, "UI Scroll", "UI");
		entry.operator()<UIButtonComponent>(ICON_MOUSE_POINTER_CLICK, "UI Button", "UI");
		entry.operator()<UIToggleComponent>(ICON_SQUARE_CHECK, "UI Toggle", "UI");
		entry.operator()<UISliderComponent>(ICON_SLIDERS_HORIZONTAL, "UI Slider", "UI");
		entry.operator()<UIDropdownComponent>(ICON_CHEVRONS_UP_DOWN, "UI Dropdown", "UI");
		entry.operator()<UITextInputComponent>(ICON_TEXT_CURSOR_INPUT, "UI Text Input", "UI");
		entry.operator()<UIBindingComponent>(ICON_GAMEPAD_2, "UI Binding", "UI");
	}

}
