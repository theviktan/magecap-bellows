#include "EditorUI.h"

#include "EditorTheme.h"
#include "IconsLucide.h"

#include "Bellows/Core/Log.h"
#include "Bellows/UI/UILayout.h"
#include "Bellows/UI/UITheme.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <portable-file-dialogs.h>

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Bellows::UI {

	namespace {

		float s_LabelWidthRatio = 0.38f;

		// The last property row that refused a number that isn't finite, so it can say why for a moment.
		ImGuiID s_RefusedRow = 0;
		double s_RefusedTime = 0.0;
		constexpr double c_RefusedMessageSeconds = 3.0;
		constexpr const char* c_RefusedMessage = "Only finite numbers can be used here (not NaN or infinity), so the old value was kept.";

		ImGuiID CurrentRowID()
		{
			return ImGui::GetID("##row");
		}

		// Typing "nan" or "inf" into a field (ImGui parses both) would put a value in the scene that
		// saves as JSON null and that physics can't use. Puts the old values back when any is not
		// finite and returns true, so the caller reports no change.
		bool RefuseNonFinite(float* values, const float* before, int count, const char* label)
		{
			bool finite = true;
			for (int i = 0; i < count; i++)
				finite &= std::isfinite(values[i]);
			if (finite)
				return false;
			std::copy(before, before + count, values);
			if (s_RefusedRow != CurrentRowID() || ImGui::GetTime() - s_RefusedTime > c_RefusedMessageSeconds)
				BW_WARN("{}: {}", label, c_RefusedMessage);
			s_RefusedRow = CurrentRowID();
			s_RefusedTime = ImGui::GetTime();
			return true;
		}

		template<typename Widget>
		bool FiniteEdit(float* values, int count, const char* label, Widget&& widget)
		{
			float before[4];
			std::copy(values, values + count, before);
			const bool changed = widget();
			return !RefuseNonFinite(values, before, count, label) && changed;
		}

		const char* s_CurrentLabel = "";

		void BeginRow(const char* label, const char* tooltip)
		{
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::AlignTextToFramePadding();
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::TextMuted));
			ImGui::TextUnformatted(label);
			ImGui::PopStyleColor();
			if (tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
				ImGui::SetTooltip("%s", tooltip);
			ImGui::TableSetColumnIndex(1);
			ImGui::SetNextItemWidth(-FLT_MIN);
			ImGui::PushID(label);
			s_CurrentLabel = label;
		}

		void EndRow()
		{
			if (s_RefusedRow == CurrentRowID() && ImGui::GetTime() - s_RefusedTime <= c_RefusedMessageSeconds)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Warning));
				ImGui::TextWrapped("%s", c_RefusedMessage);
				ImGui::PopStyleColor();
			}
			ImGui::PopID();
		}

		// How a vector's fields are placed: side by side when each value fits in its field, otherwise one
		// under the other at full width, so a number is never shown cut off ("0.5(" for 0.500).
		struct VectorLayout
		{
			float Width = 0.0f;
			bool Stacked = false;
		};

		// The colored X/Y/Z tag at the left of each axis field.
		float AxisTagWidth()
		{
			return std::round(18.0f * Theme::GetScale());
		}

		// The padding either side of an axis field's number.
		float AxisTextPadding()
		{
			return std::round(5.0f * Theme::GetScale());
		}

		VectorLayout GetVectorLayout(const float* values, int count, const char* format)
		{
			const ImGuiStyle& style = ImGui::GetStyle();
			const float available = ImGui::GetContentRegionAvail().x;
			const float sideBySide = (available - style.ItemInnerSpacing.x * static_cast<float>(count - 1)) / static_cast<float>(count);
			char text[64];
			std::snprintf(text, sizeof(text), format, -0.0001f);
			float widest = ImGui::CalcTextSize(text).x;
			for (int i = 0; i < count; i++)
			{
				std::snprintf(text, sizeof(text), format, values[i]);
				widest = std::max(widest, ImGui::CalcTextSize(text).x);
			}
			// The numbers are centered, so a little padding on each side is enough: rows stay side by side
			// until a value really can't fit (a scrollbar's few pixels mustn't stack one row of the Transform).
			const float needed = AxisTagWidth() + widest + AxisTextPadding();
			if (sideBySide >= needed)
				return { sideBySide, false };
			return { available, true };
		}

		void NextAxis(const VectorLayout& layout)
		{
			if (!layout.Stacked)
				ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
		}

		// One axis of a vector field (design F): a rounded field with the axis letter on a colored tag
		// at its left. Clicking the tag resets the axis; the number shows 'format' but keeps its full
		// precision.
		bool AxisDrag(const char* axis, float& value, float resetValue, float speed, ImU32 color, float width, const char* format)
		{
			const ImGuiStyle& style = ImGui::GetStyle();
			const float height = ImGui::GetFrameHeight();
			const float tagWidth = AxisTagWidth();
			const float rounding = style.FrameRounding;
			const ImVec2 start = ImGui::GetCursorScreenPos();
			const ImVec2 end(start.x + width, start.y + height);
			const std::string dragID = std::string("##") + axis;
			const std::string tagID = dragID + "Tag";
			const bool active = ImGui::GetActiveID() == ImGui::GetID(dragID.c_str());
			const bool hovered = !active && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(start, end);

			// The field is drawn here and its widgets on top of it, transparent, so the tag and the number
			// read as one rounded field.
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			drawList->AddRectFilled(start, end, active ? Theme::FieldActive : hovered ? Theme::FieldHovered : Theme::Field, rounding);
			drawList->AddRectFilled(start, ImVec2(start.x + tagWidth, end.y), color, rounding, ImDrawFlags_RoundLeft);
			if (active)
				drawList->AddRect(ImVec2(start.x - 2.0f, start.y - 2.0f), ImVec2(end.x + 2.0f, end.y + 2.0f),
					Theme::WithAlpha(Theme::NeutralBright, 56), rounding + 2.0f, 2.0f);
			drawList->AddRect(start, end, active ? Theme::Neutral : Theme::Border, rounding);
			ImFont* bold = Theme::GetFonts().Bold;
			const float letterSize = ImGui::GetFontSize() * 0.75f;
			const ImVec2 letter = bold->CalcTextSizeA(letterSize, FLT_MAX, 0.0f, axis);
			drawList->AddText(bold, letterSize, ImVec2(start.x + (tagWidth - letter.x) * 0.5f, start.y + (height - letter.y) * 0.5f), Theme::AxisTagText, axis);

			bool changed = false;
			if (ImGui::InvisibleButton(tagID.c_str(), ImVec2(tagWidth, height)))
			{
				value = resetValue;
				changed = true;
			}
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
				ImGui::SetTooltip("Reset %s to %g", axis, resetValue);
			ImGui::SameLine(0.0f, 0.0f);

			ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
			ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
			ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(AxisTextPadding(), style.FramePadding.y));
			ImGui::SetNextItemWidth(std::max(width - tagWidth, 10.0f));
			changed |= FiniteEdit(&value, 1, s_CurrentLabel, [&]
			{
				return ImGui::DragFloat(dragID.c_str(), &value, speed, 0.0f, 0.0f, format, ImGuiSliderFlags_NoRoundToFormat);
			});
			ImGui::PopStyleVar();
			ImGui::PopStyleColor(3);
			return changed;
		}

	}

	bool BeginPropertyGrid(const char* id, float labelWidthRatio)
	{
		s_LabelWidthRatio = labelWidthRatio;
		const ImGuiTableFlags flags = ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX;
		if (!ImGui::BeginTable(id, 2, flags))
			return false;
		ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, s_LabelWidthRatio);
		ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.0f - s_LabelWidthRatio);
		return true;
	}

	void EndPropertyGrid()
	{
		ImGui::EndTable();
	}

	bool Property(const char* label, float& value, float speed, float min, float max, const char* format, const char* tooltip)
	{
		BeginRow(label, tooltip);
		const bool changed = FiniteEdit(&value, 1, label,
			[&] { return ImGui::DragFloat("##value", &value, speed, min, max, format, min < max ? ImGuiSliderFlags_AlwaysClamp : 0); });
		EndRow();
		return changed;
	}

	bool Property(const char* label, int& value, int min, int max, const char* tooltip)
	{
		BeginRow(label, tooltip);
		const bool changed = ImGui::DragInt("##value", &value, 0.2f, min, max, "%d", min < max ? ImGuiSliderFlags_AlwaysClamp : 0);
		EndRow();
		return changed;
	}

	bool Property(const char* label, uint32_t& value, uint32_t min, uint32_t max, const char* tooltip)
	{
		int intValue = static_cast<int>(value);
		const bool changed = Property(label, intValue, static_cast<int>(min), static_cast<int>(max), tooltip);
		if (changed)
			value = static_cast<uint32_t>(std::clamp(intValue, static_cast<int>(min), static_cast<int>(max)));
		return changed;
	}

	bool Property(const char* label, bool& value, const char* tooltip)
	{
		BeginRow(label, tooltip);
		const bool changed = ToggleSwitch("##value", value);
		EndRow();
		return changed;
	}

	bool ToggleSwitch(const char* id, bool& value, const char* tooltip)
	{
		const float scale = Theme::GetScale();
		const float frame = ImGui::GetFrameHeight();
		const float height = std::round(frame * 0.63f);
		const float width = std::round(height * 1.76f);
		const ImVec2 position = ImGui::GetCursorScreenPos();
		const bool pressed = ImGui::InvisibleButton(id, ImVec2(width, frame));
		if (pressed)
			value = !value;
		const bool hovered = ImGui::IsItemHovered();
		ImGui::RenderNavCursor(ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()), ImGui::GetItemID());

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 min(position.x, position.y + std::round((frame - height) * 0.5f));
		const ImVec2 max(min.x + width, min.y + height);
		const ImU32 track = value ? (hovered ? Theme::SwitchOnHovered : Theme::SwitchOn) : (hovered ? Theme::SwitchOffHovered : Theme::SwitchOff);
		drawList->AddRectFilled(min, max, track, height * 0.5f);
		const float inset = std::max(2.0f * scale, 1.0f);
		const float radius = height * 0.5f - inset;
		const float knobX = value ? max.x - inset - radius : min.x + inset + radius;
		drawList->AddCircleFilled(ImVec2(knobX, (min.y + max.y) * 0.5f), radius, IM_COL32(255, 255, 255, 255));
		if (tooltip)
			Tooltip(tooltip);
		return pressed;
	}

	bool Property(const char* label, std::string& value, const char* tooltip)
	{
		BeginRow(label, tooltip);
		const bool changed = ImGui::InputText("##value", &value);
		EndRow();
		return changed;
	}

	bool PropertyMultiline(const char* label, std::string& value, int lines, const char* tooltip)
	{
		BeginRow(label, tooltip);
		const float height = ImGui::GetTextLineHeight() * static_cast<float>(std::max(lines, 1)) + ImGui::GetStyle().FramePadding.y * 2.0f;
		const bool changed = ImGui::InputTextMultiline("##value", &value, ImVec2(-1.0f, height));
		EndRow();
		return changed;
	}

	bool PropertySlider(const char* label, float& value, float min, float max, const char* format, const char* tooltip)
	{
		BeginRow(label, tooltip);
		const bool changed = FiniteEdit(&value, 1, label, [&] { return ImGui::SliderFloat("##value", &value, min, max, format); });
		EndRow();
		return changed;
	}

	bool PropertyAngle(const char* label, float& radians, float minDegrees, float maxDegrees, const char* tooltip)
	{
		float degrees = glm::degrees(radians);
		BeginRow(label, tooltip);
		const bool changed = FiniteEdit(&degrees, 1, label, [&] {
			return ImGui::DragFloat("##value", &degrees, 0.25f, minDegrees, maxDegrees, "%.1f°", minDegrees < maxDegrees ? ImGuiSliderFlags_AlwaysClamp : 0);
		});
		EndRow();
		if (changed)
			radians = glm::radians(degrees);
		return changed;
	}

	bool PropertyVec2(const char* label, glm::vec2& value, float speed, const char* tooltip)
	{
		BeginRow(label, tooltip);
		const VectorLayout layout = GetVectorLayout(glm::value_ptr(value), 2, "%.3f");
		bool changed = AxisDrag("X", value.x, 0.0f, speed, Theme::AxisX, layout.Width, "%.3f");
		NextAxis(layout);
		changed |= AxisDrag("Y", value.y, 0.0f, speed, Theme::AxisY, layout.Width, "%.3f");
		EndRow();
		return changed;
	}

	bool PropertyIntPair(const char* label, glm::ivec2& value, int min, int max, const char* tooltip)
	{
		BeginRow(label, tooltip);
		ImGui::SetNextItemWidth(-FLT_MIN);
		const bool changed = ImGui::DragInt2("##value", glm::value_ptr(value), 0.2f, min, max, "%d", ImGuiSliderFlags_AlwaysClamp);
		EndRow();
		if (changed)
			value = glm::clamp(value, glm::ivec2(min), glm::ivec2(max));
		return changed;
	}

	bool PropertyVec3(const char* label, glm::vec3& value, float resetValue, float speed, const char* tooltip, const char* format)
	{
		BeginRow(label, tooltip);
		const VectorLayout layout = GetVectorLayout(glm::value_ptr(value), 3, format);
		bool changed = AxisDrag("X", value.x, resetValue, speed, Theme::AxisX, layout.Width, format);
		NextAxis(layout);
		changed |= AxisDrag("Y", value.y, resetValue, speed, Theme::AxisY, layout.Width, format);
		NextAxis(layout);
		changed |= AxisDrag("Z", value.z, resetValue, speed, Theme::AxisZ, layout.Width, format);
		EndRow();
		return changed;
	}

	bool PropertyScale(const char* label, glm::vec3& value, bool& uniform, float speed, const char* tooltip)
	{
		BeginRow(label, tooltip);
		const ImGuiStyle& style = ImGui::GetStyle();
		const float lockWidth = ImGui::GetFrameHeight();
		// The fields leave room for the lock at the row's end.
		const float available = ImGui::GetContentRegionAvail().x - lockWidth - style.ItemInnerSpacing.x;
		ImGui::BeginGroup();
		ImGui::PushItemWidth(available);
		const glm::vec3 before = value;
		VectorLayout layout = GetVectorLayout(glm::value_ptr(value), 3, "%.2f");
		if (!layout.Stacked)
			layout.Width = (available - style.ItemInnerSpacing.x * 2.0f) / 3.0f;
		else
			layout.Width = available;
		const bool changedX = AxisDrag("X", value.x, 1.0f, speed, Theme::AxisX, layout.Width, "%.2f");
		NextAxis(layout);
		const bool changedY = AxisDrag("Y", value.y, 1.0f, speed, Theme::AxisY, layout.Width, "%.2f");
		NextAxis(layout);
		const bool changedZ = AxisDrag("Z", value.z, 1.0f, speed, Theme::AxisZ, layout.Width, "%.2f");
		ImGui::PopItemWidth();
		ImGui::EndGroup();
		bool changed = changedX || changedY || changedZ;

		// Scales the other two axes by the edited one's factor.
		if (changed && uniform)
		{
			const int axis = changedX ? 0 : changedY ? 1 : 2;
			const float from = before[axis], to = value[axis];
			for (int other = 0; other < 3; other++)
			{
				if (other == axis)
					continue;
				value[other] = std::abs(from) > 1e-6f ? before[other] * (to / from) : to;
				if (!std::isfinite(value[other]))
					value[other] = before[other];
			}
		}

		ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(uniform ? Theme::Text : Theme::TextDisabled));
		if (IconButton(uniform ? ICON_LOCK : ICON_UNLOCK, uniform ? "Uniform scale is on: changing one axis scales all three. Click to scale each axis on its own"
			: "Click to scale all three axes together", false, ImVec2(lockWidth, lockWidth)))
			uniform = !uniform;
		ImGui::PopStyleColor();
		EndRow();
		return changed;
	}

	bool PropertyVec4(const char* label, glm::vec4& value, float speed, const char* tooltip)
	{
		BeginRow(label, tooltip);
		const bool changed = FiniteEdit(glm::value_ptr(value), 4, label, [&] { return ImGui::DragFloat4("##value", glm::value_ptr(value), speed); });
		EndRow();
		return changed;
	}

	bool PropertyColor(const char* label, glm::vec3& color, bool hdr, const char* tooltip)
	{
		BeginRow(label, tooltip);
		ImGuiColorEditFlags flags = ImGuiColorEditFlags_Float;
		if (hdr)
			flags |= ImGuiColorEditFlags_HDR;
		const bool changed = FiniteEdit(glm::value_ptr(color), 3, label, [&] { return ImGui::ColorEdit3("##value", glm::value_ptr(color), flags); });
		EndRow();
		return changed;
	}

	bool PropertyColor(const char* label, glm::vec4& color, bool hdr, const char* tooltip)
	{
		BeginRow(label, tooltip);
		ImGuiColorEditFlags flags = ImGuiColorEditFlags_Float | ImGuiColorEditFlags_AlphaBar;
		if (hdr)
			flags |= ImGuiColorEditFlags_HDR;
		const bool changed = FiniteEdit(glm::value_ptr(color), 4, label, [&] { return ImGui::ColorEdit4("##value", glm::value_ptr(color), flags); });
		EndRow();
		return changed;
	}

	bool PropertyCombo(const char* label, int& selected, const char* const* items, int itemCount, const char* tooltip)
	{
		BeginRow(label, tooltip);
		bool changed = false;
		const char* preview = selected >= 0 && selected < itemCount ? items[selected] : "";
		if (ImGui::BeginCombo("##value", preview))
		{
			for (int i = 0; i < itemCount; i++)
			{
				const bool isSelected = i == selected;
				if (ImGui::Selectable(items[i], isSelected))
				{
					selected = i;
					changed = true;
				}
				if (isSelected)
					ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		EndRow();
		return changed;
	}

	bool PropertyAsset(const char* label, std::string& path, AssetType type, const char* tooltip, bool allowBuiltins)
	{
		BeginRow(label, tooltip);
		bool changed = false;

		const float buttonWidth = ImGui::GetFrameHeight();
		const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
		const float fieldWidth = ImGui::GetContentRegionAvail().x - (buttonWidth + spacing) * (path.empty() ? 1.0f : 2.0f);

		const std::string display = path.empty() ? std::string("None") : path;
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(path.empty() ? Theme::TextDisabled : Theme::Text));
		ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
		const std::string buttonLabel = std::string(AssetIcon(type)) + "  " + display;
		ImGui::Button(buttonLabel.c_str(), ImVec2(std::max(fieldWidth, 20.0f), 0.0f));
		ImGui::PopStyleVar();
		ImGui::PopStyleColor();
		if (!path.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
			ImGui::SetTooltip("%s", path.c_str());

		if (ImGui::BeginDragDropTarget())
		{
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetPayload))
			{
				const std::string dropped(static_cast<const char*>(payload->Data));
				if (AssetManager::CanUseAs(dropped, type))
				{
					path = dropped;
					changed = true;
				}
			}
			ImGui::EndDragDropTarget();
		}

		ImGui::SameLine(0.0f, spacing);
		if (ImGui::Button(ICON_SEARCH, ImVec2(buttonWidth, 0.0f)))
			ImGui::OpenPopup("##AssetPicker");
		Tooltip("Choose an asset");

		if (!path.empty())
		{
			ImGui::SameLine(0.0f, spacing);
			if (ImGui::Button(ICON_X, ImVec2(buttonWidth, 0.0f)))
			{
				path.clear();
				changed = true;
			}
			Tooltip("Clear");
		}

		ImGui::SetNextWindowSizeConstraints(ImVec2(260.0f * Theme::GetScale(), 0.0f), ImVec2(520.0f * Theme::GetScale(), 360.0f * Theme::GetScale()));
		if (ImGui::BeginPopup("##AssetPicker"))
		{
			static std::string s_Filter;
			if (ImGui::IsWindowAppearing())
			{
				s_Filter.clear();
				ImGui::SetKeyboardFocusHere();
			}
			ImGui::SetNextItemWidth(-FLT_MIN);
			ImGui::InputTextWithHint("##filter", ICON_SEARCH "  Search", &s_Filter);

			auto matches = [](const std::string& candidate)
			{
				if (s_Filter.empty())
					return true;
				std::string a = candidate, b = s_Filter;
				std::transform(a.begin(), a.end(), a.begin(), ::tolower);
				std::transform(b.begin(), b.end(), b.begin(), ::tolower);
				return a.find(b) != std::string::npos;
			};

			if (allowBuiltins && type == AssetType::Mesh)
			{
				for (const std::string& builtin : AssetManager::GetBuiltinMeshPaths())
				{
					if (matches(builtin) && ImGui::Selectable((std::string(ICON_SHAPES "  ") + builtin).c_str(), builtin == path))
					{
						path = builtin;
						changed = true;
					}
				}
				ImGui::Separator();
			}
			if (type == AssetType::Theme)
			{
				for (const std::string& builtin : GetBuiltinUIThemePaths())
				{
					if (matches(builtin) && ImGui::Selectable((std::string(AssetIcon(type)) + "  " + builtin).c_str(), builtin == path))
					{
						path = builtin;
						changed = true;
					}
				}
				ImGui::Separator();
			}

			const std::filesystem::path assets = AssetManager::GetAssetDirectory();
			std::error_code error;
			int shown = 0;
			if (!assets.empty() && std::filesystem::exists(assets, error))
			{
				for (const auto& entry : std::filesystem::recursive_directory_iterator(assets, std::filesystem::directory_options::skip_permission_denied, error))
				{
					if (!entry.is_regular_file(error) || !AssetManager::CanUseAs(entry.path(), type))
						continue;
					const std::string assetPath = AssetManager::GetAssetPath(entry.path());
					if (assetPath.empty() || assetPath.rfind(".bellows", 0) == 0 || !matches(assetPath))
						continue;
					shown++;
					if (ImGui::Selectable((std::string(AssetIcon(type)) + "  " + assetPath).c_str(), assetPath == path))
					{
						path = assetPath;
						changed = true;
					}
				}
			}
			if (shown == 0 && !(allowBuiltins && type == AssetType::Mesh) && type != AssetType::Theme)
				TextMuted("No matching assets in the project");
			ImGui::EndPopup();
		}

		EndRow();
		return changed;
	}

	bool PropertyEntity(const char* label, UUID& id, Scene& scene, Entity self, const char* tooltip)
	{
		BeginRow(label, tooltip);
		bool changed = false;
		ImGui::PushID(label);

		const float buttonWidth = ImGui::GetFrameHeight();
		const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
		Entity current = id != 0 ? scene.TryGetEntityByUUID(id) : Entity();
		const float fieldWidth = ImGui::GetContentRegionAvail().x - (buttonWidth + spacing) * (id != 0 ? 2.0f : 1.0f);
		// An ID with no entity behind it (deleted since) says so rather than showing None.
		const std::string display = current ? current.GetName() : id != 0 ? std::string("Missing entity") : std::string("None");
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(current ? Theme::Text : id != 0 ? Theme::Warning : Theme::TextDisabled));
		ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
		const std::string buttonLabel = std::string(ICON_BOX "  ") + display;
		const bool select = ImGui::Button(buttonLabel.c_str(), ImVec2(std::max(fieldWidth, 20.0f), 0.0f));
		ImGui::PopStyleVar();
		ImGui::PopStyleColor();
		Tooltip("Click to choose an entity, or drop one here from the Hierarchy");
		if (select)
			ImGui::OpenPopup("##EntityPicker");

		if (ImGui::BeginDragDropTarget())
		{
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(EntityPayload))
			{
				Entity dropped = scene.TryGetEntityByUUID(*static_cast<const uint64_t*>(payload->Data));
				if (dropped && dropped != self)
				{
					id = dropped.GetUUID();
					changed = true;
				}
			}
			ImGui::EndDragDropTarget();
		}

		ImGui::SameLine(0.0f, spacing);
		if (ImGui::Button(ICON_SEARCH, ImVec2(buttonWidth, 0.0f)))
			ImGui::OpenPopup("##EntityPicker");
		Tooltip("Choose an entity");
		if (id != 0)
		{
			ImGui::SameLine(0.0f, spacing);
			if (ImGui::Button(ICON_X, ImVec2(buttonWidth, 0.0f)))
			{
				id = 0;
				changed = true;
			}
			Tooltip("Clear");
		}

		ImGui::SetNextWindowSizeConstraints(ImVec2(240.0f * Theme::GetScale(), 0.0f), ImVec2(420.0f * Theme::GetScale(), 360.0f * Theme::GetScale()));
		if (ImGui::BeginPopup("##EntityPicker"))
		{
			static std::string s_Filter;
			if (ImGui::IsWindowAppearing())
			{
				s_Filter.clear();
				ImGui::SetKeyboardFocusHere();
			}
			ImGui::SetNextItemWidth(-FLT_MIN);
			ImGui::InputTextWithHint("##filter", ICON_SEARCH "  Search", &s_Filter);
			std::string filter = s_Filter;
			std::transform(filter.begin(), filter.end(), filter.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			// Every entity but this one, by name.
			std::vector<std::pair<std::string, UUID>> entities;
			for (Entity entity : scene.GetAllEntities())
			{
				if (entity == self)
					continue;
				std::string name = entity.GetName();
				std::string lower = name;
				std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				if (filter.empty() || lower.find(filter) != std::string::npos)
					entities.emplace_back(std::move(name), entity.GetUUID());
			}
			std::sort(entities.begin(), entities.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
			if (ImGui::BeginChild("##entities", ImVec2(0.0f, std::min(240.0f * Theme::GetScale(), (static_cast<float>(entities.size()) + 1.0f) * ImGui::GetFrameHeightWithSpacing()))))
			{
				if (ImGui::Selectable("None", id == 0))
				{
					id = 0;
					changed = true;
					ImGui::CloseCurrentPopup();
				}
				for (const auto& [name, uuid] : entities)
				{
					const uint64_t rowID = static_cast<uint64_t>(uuid);
					ImGui::PushID(reinterpret_cast<const char*>(&rowID), reinterpret_cast<const char*>(&rowID + 1));
					if (ImGui::Selectable((std::string(ICON_BOX "  ") + name).c_str(), uuid == id))
					{
						id = uuid;
						changed = true;
						ImGui::CloseCurrentPopup();
					}
					ImGui::PopID();
				}
			}
			ImGui::EndChild();
			ImGui::EndPopup();
		}
		ImGui::PopID();
		EndRow();
		return changed;
	}

	namespace {

		// A small picture of a preset: the parent's frame, and the anchors as a dot, a bar or a block.
		void DrawAnchorPresetIcon(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, UIAnchorPreset preset, bool highlighted)
		{
			glm::vec2 anchorMin, anchorMax;
			GetUIAnchorPreset(preset, anchorMin, anchorMax);
			const float inset = (max.x - min.x) * 0.2f;
			const ImVec2 frameMin(min.x + inset, min.y + inset), frameMax(max.x - inset, max.y - inset);
			const ImVec2 frameSize(frameMax.x - frameMin.x, frameMax.y - frameMin.y);
			const ImU32 color = highlighted ? Theme::Accent : Theme::Text;
			drawList->AddRect(frameMin, frameMax, Theme::TextMuted, 1.0f);
			const float mark = std::max(frameSize.x * 0.14f, 2.0f);
			ImVec2 markMin(frameMin.x + anchorMin.x * frameSize.x - mark, frameMin.y + anchorMin.y * frameSize.y - mark);
			ImVec2 markMax(frameMin.x + anchorMax.x * frameSize.x + mark, frameMin.y + anchorMax.y * frameSize.y + mark);
			markMin = ImVec2(std::max(markMin.x, frameMin.x), std::max(markMin.y, frameMin.y));
			markMax = ImVec2(std::min(markMax.x, frameMax.x), std::min(markMax.y, frameMax.y));
			drawList->AddRectFilled(markMin, markMax, color, 1.0f);
		}

		int FindAnchorPreset(const glm::vec2& anchorMin, const glm::vec2& anchorMax)
		{
			for (int i = 0; i < UIAnchorPresetCount; i++)
			{
				glm::vec2 presetMin, presetMax;
				GetUIAnchorPreset(static_cast<UIAnchorPreset>(i), presetMin, presetMax);
				if (glm::all(glm::lessThan(glm::abs(presetMin - anchorMin), glm::vec2(1e-4f))) && glm::all(glm::lessThan(glm::abs(presetMax - anchorMax), glm::vec2(1e-4f))))
					return i;
			}
			return -1;
		}

	}

	bool PropertyAnchorPreset(const char* label, const glm::vec2& anchorMin, const glm::vec2& anchorMax, int& outPreset, const char* tooltip)
	{
		// Laid out like the presets' meaning: the nine points, then a stretching row and column.
		static constexpr UIAnchorPreset c_Grid[4][4] = {
			{ UIAnchorPreset::TopLeft, UIAnchorPreset::TopCenter, UIAnchorPreset::TopRight, UIAnchorPreset::TopWide },
			{ UIAnchorPreset::CenterLeft, UIAnchorPreset::Center, UIAnchorPreset::CenterRight, UIAnchorPreset::MiddleWide },
			{ UIAnchorPreset::BottomLeft, UIAnchorPreset::BottomCenter, UIAnchorPreset::BottomRight, UIAnchorPreset::BottomWide },
			{ UIAnchorPreset::LeftTall, UIAnchorPreset::CenterTall, UIAnchorPreset::RightTall, UIAnchorPreset::Full },
		};

		bool picked = false;
		BeginRow(label, tooltip);
		const int current = FindAnchorPreset(anchorMin, anchorMax);
		const std::string text = std::string(current >= 0 ? UIAnchorPresetToString(static_cast<UIAnchorPreset>(current)) : "Custom") + "  " ICON_CHEVRON_DOWN;
		if (ImGui::Button(text.c_str(), ImVec2(-FLT_MIN, 0.0f)))
			ImGui::OpenPopup("AnchorPresets");
		if (ImGui::BeginPopup("AnchorPresets"))
		{
			TextMuted("Click: anchors only, the rect stays put");
			TextMuted("Shift+click: also move it there");
			const float size = ImGui::GetFrameHeight() * 1.6f;
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			for (int row = 0; row < 4; row++)
			{
				for (int column = 0; column < 4; column++)
				{
					const UIAnchorPreset preset = c_Grid[row][column];
					ImGui::PushID(row * 4 + column);
					if (column > 0)
						ImGui::SameLine(0.0f, column == 3 ? ImGui::GetStyle().ItemSpacing.x * 3.0f : -1.0f);
					const ImVec2 position = ImGui::GetCursorScreenPos();
					if (ImGui::InvisibleButton("##preset", ImVec2(size, size)))
					{
						outPreset = static_cast<int>(preset);
						picked = true;
						ImGui::CloseCurrentPopup();
					}
					const bool hovered = ImGui::IsItemHovered();
					if (hovered)
						ImGui::SetTooltip("%s", UIAnchorPresetToString(preset));
					const ImVec2 end(position.x + size, position.y + size);
					drawList->AddRectFilled(position, end, hovered ? Theme::FieldHovered : Theme::Field, 4.0f);
					DrawAnchorPresetIcon(drawList, position, end, preset, hovered || static_cast<int>(preset) == current);
					ImGui::PopID();
				}
				if (row == 2)
					ImGui::Spacing();
			}
			ImGui::EndPopup();
		}
		EndRow();
		return picked;
	}

	void PropertyText(const char* label, const char* value)
	{
		BeginRow(label, nullptr);
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(value);
		EndRow();
	}

	bool ComponentHeader(const char* icon, const char* name, bool canRemove, bool& outRemove, bool& outReset, const char* meta, ImU32 metaColor)
	{
		outRemove = false;
		outReset = false;

		// On its card the header has no fill of its own; it only lightens under the pointer.
		ImGui::PushID(name);
		const float scale = Theme::GetScale();
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f * scale, std::round((34.0f * scale - ImGui::GetFontSize()) * 0.5f)));
		ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
		ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Theme::ToVec4(Theme::WithAlpha(Theme::Hover, 120)));
		ImGui::PushStyleColor(ImGuiCol_HeaderActive, Theme::ToVec4(Theme::Hover));
		ImGui::PushFont(Theme::GetFonts().SemiBold, 0.0f);

		const std::string title = std::string(icon) + "   " + name;
		const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanAvailWidth
			| ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_FramePadding;
		const float rightEdge = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
		// Open or closed is kept per component type, not per entity: the Inspector gives each entity its own
		// widget IDs, and folding Transform still folds it on every entity.
		ImGui::SetNextItemStorageID(ImHashStr(name, 0, ImHashStr("ComponentHeader")));
		const bool open = ImGui::TreeNodeEx("##component", flags, "%s", title.c_str());

		ImGui::PopFont();
		ImGui::PopStyleColor(3);
		const float frameHeight = ImGui::GetFrameHeight();
		ImGui::PopStyleVar();

		if (meta)
		{
			const float dot = metaColor ? std::round(6.0f * Theme::GetScale()) : 0.0f;
			const float dotGap = metaColor ? std::round(5.0f * Theme::GetScale()) : 0.0f;
			const float metaWidth = dot + dotGap + ImGui::CalcTextSize(meta).x;
			ImGui::SameLine(rightEdge - frameHeight - metaWidth - ImGui::GetStyle().ItemSpacing.x);
			ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (frameHeight - ImGui::GetTextLineHeight()) * 0.5f);
			if (metaColor)
			{
				const ImVec2 at = ImGui::GetCursorScreenPos();
				ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(at.x + dot * 0.5f, at.y + ImGui::GetTextLineHeight() * 0.5f), dot * 0.5f, metaColor);
				ImGui::Dummy(ImVec2(dot, ImGui::GetTextLineHeight()));
				ImGui::SameLine(0.0f, dotGap);
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(metaColor));
				ImGui::TextUnformatted(meta);
				ImGui::PopStyleColor();
			}
			else
			{
				TextMuted(meta);
			}
		}
		ImGui::SameLine(rightEdge - frameHeight);
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
		if (ImGui::Button(ICON_ELLIPSIS, ImVec2(frameHeight, frameHeight)))
			ImGui::OpenPopup("##ComponentMenu");
		ImGui::PopStyleColor();

		if (ImGui::BeginPopup("##ComponentMenu"))
		{
			if (ImGui::MenuItem(ICON_REFRESH_CW "  Reset"))
				outReset = true;
			if (ImGui::MenuItem(ICON_TRASH_2 "  Remove component", nullptr, false, canRemove))
				outRemove = true;
			ImGui::EndPopup();
		}

		if (open)
			ImGui::TreePop();
		ImGui::PopID();
		return open;
	}

	namespace {

		// The open component card: its layers, top-left corner, width and inset.
		struct ComponentCardState
		{
			ImDrawListSplitter Layers;
			ImVec2 Start { 0.0f, 0.0f };
			float Width = 0.0f;
			float Inset = 0.0f;
			bool Open = false;
		};

		ComponentCardState& GetCardState()
		{
			static ComponentCardState s_State;
			return s_State;
		}

	}

	void BeginComponentCard()
	{
		ComponentCardState& card = GetCardState();
		IM_ASSERT(!card.Open && "Component cards don't nest");
		ImGuiWindow* window = ImGui::GetCurrentWindow();
		card.Open = true;
		card.Start = ImGui::GetCursorScreenPos();
		card.Width = ImGui::GetContentRegionAvail().x;
		card.Inset = std::round(8.0f * Theme::GetScale());
		// The content goes on the upper layer and the card under it once its height is known.
		card.Layers.Split(window->DrawList, 2);
		card.Layers.SetCurrentChannel(window->DrawList, 1);
		ImGui::Indent(card.Inset);
		window->WorkRect.Max.x -= card.Inset;
		window->ContentRegionRect.Max.x -= card.Inset;
	}

	void EndComponentCard()
	{
		ComponentCardState& card = GetCardState();
		IM_ASSERT(card.Open);
		ImGuiWindow* window = ImGui::GetCurrentWindow();
		window->WorkRect.Max.x += card.Inset;
		window->ContentRegionRect.Max.x += card.Inset;
		ImGui::Unindent(card.Inset);
		const float rounding = 10.0f * Theme::GetScale();
		const ImVec2 min = card.Start;
		const ImVec2 max(card.Start.x + card.Width, ImGui::GetCursorScreenPos().y);
		card.Layers.SetCurrentChannel(window->DrawList, 0);
		window->DrawList->AddRectFilled(min, max, Theme::CardBackground, rounding);
		window->DrawList->AddRect(min, max, Theme::CardBorder, rounding);
		card.Layers.Merge(window->DrawList);
		card.Open = false;
		ImGui::Dummy(ImVec2(0.0f, 2.0f * Theme::GetScale()));
	}

	bool IconButton(const char* icon, const char* tooltip, bool active, ImVec2 size)
	{
		if (size.x <= 0.0f)
			size = ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight());

		// An active toggle is a raised neutral tile with white text; the accent is kept for the selection and Play.
		ImGui::PushStyleColor(ImGuiCol_Button, active ? Theme::ToVec4(Theme::PanelRaised) : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Theme::ToVec4(active ? IM_COL32(44, 50, 80, 255) : Theme::Hover));
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(active ? IM_COL32(255, 255, 255, 255) : Theme::Text));
		const bool pressed = ImGui::Button(icon, size);
		ImGui::PopStyleColor(3);
		if (tooltip)
			Tooltip(tooltip);
		return pressed;
	}

	void PushPrimaryButtonColors()
	{
		ImGui::PushStyleColor(ImGuiCol_Button, Theme::ToVec4(Theme::Primary));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Theme::ToVec4(Theme::PrimaryHovered));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, Theme::ToVec4(Theme::PrimaryActive));
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::PrimaryText));
	}

	void PopPrimaryButtonColors()
	{
		ImGui::PopStyleColor(4);
	}

	void Tooltip(const char* text)
	{
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
			ImGui::SetTooltip("%s", text);
			ImGui::PopStyleVar();
		}
	}

	void PrepareDockedBackground(const char* name)
	{
		// Docked in the editor's dock space, the editor draws the window's rounded card behind it, so
		// the window draws none. (Docked together in a floating window, it keeps its own background.)
		// A window that was docked last frame is docked this frame, unless it's being dragged out.
		const ImGuiWindow* window = ImGui::FindWindowByName(name);
		if (window && window->DockIsActive && window->DockNode)
		{
			const ImGuiDockNode* root = ImGui::DockNodeGetRootNode(window->DockNode);
			if (root && root->IsDockSpace())
				ImGui::SetNextWindowBgAlpha(0.0f);
		}
	}

	bool BeginPanel(const char* name, bool* open, ImGuiWindowFlags flags)
	{
		ImGuiWindowClass windowClass;
		windowClass.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_NoCloseButton;
		ImGui::SetNextWindowClass(&windowClass);
		PrepareDockedBackground(name);
		return ImGui::Begin(name, open, flags);
	}

	void TextMuted(const char* text)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::TextMuted));
		ImGui::TextUnformatted(text);
		ImGui::PopStyleColor();
	}

	void TextMutedWrapped(const char* text)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::TextMuted));
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextUnformatted(text);
		ImGui::PopTextWrapPos();
		ImGui::PopStyleColor();
	}

	void SectionHeader(const char* text)
	{
		ImGui::Spacing();
		ImGui::PushFont(Theme::GetFonts().SemiBold, 0.0f);
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::TextMuted));
		ImGui::SeparatorText(text);
		ImGui::PopStyleColor();
		ImGui::PopFont();
	}

	void HelpMarker(const char* text)
	{
		ImGui::SameLine();
		ImGui::TextDisabled(ICON_INFO);
		Tooltip(text);
	}

	void CenteredText(const char* text, float verticalOffset)
	{
		const ImVec2 available = ImGui::GetContentRegionAvail();
		const ImVec2 size = ImGui::CalcTextSize(text, nullptr, false, available.x * 0.8f);
		ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + (available.x - size.x) * 0.5f,
			ImGui::GetCursorPosY() + (available.y - size.y) * 0.5f + verticalOffset));
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::TextDisabled));
		ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + available.x * 0.8f);
		ImGui::TextUnformatted(text);
		ImGui::PopTextWrapPos();
		ImGui::PopStyleColor();
	}

	const char* AssetIcon(AssetType type)
	{
		switch (type)
		{
			case AssetType::Scene:			return ICON_LAYERS;
			case AssetType::Prefab:			return ICON_PACKAGE;
			case AssetType::Mesh:			return ICON_BOX;
			case AssetType::Material:		return ICON_PALETTE;
			case AssetType::Texture:		return ICON_IMAGE;
			case AssetType::Environment:	return ICON_MOUNTAIN;
			case AssetType::Audio:			return ICON_MUSIC;
			case AssetType::Script:			return ICON_FILE_CODE;
			case AssetType::Font:			return ICON_FILE_TYPE;
			case AssetType::Theme:			return ICON_PALETTE;
			case AssetType::TileSet:		return ICON_BRICK_WALL;
			case AssetType::SpriteFrames:	return ICON_FILM;
			case AssetType::Timeline:		return ICON_CHART_GANTT;
			case AssetType::Terrain:		return ICON_MAP;
			case AssetType::Effect:			return ICON_SPARKLES;
			case AssetType::Voxels:			return ICON_BRICK_WALL;
			case AssetType::Shader:			return ICON_BRACES;
			default:						return ICON_FILE;
		}
	}

	ImU32 AssetColor(AssetType type)
	{
		switch (type)
		{
			case AssetType::Scene:			return Theme::Text;
			case AssetType::Prefab:			return IM_COL32(96, 160, 245, 255);
			case AssetType::Mesh:			return IM_COL32(150, 200, 255, 255);
			case AssetType::Material:		return IM_COL32(230, 120, 200, 255);
			case AssetType::Texture:		return IM_COL32(110, 205, 160, 255);
			case AssetType::Environment:	return IM_COL32(240, 200, 90, 255);
			case AssetType::Audio:			return IM_COL32(170, 140, 245, 255);
			case AssetType::Script:			return IM_COL32(120, 210, 230, 255);
			case AssetType::Font:			return IM_COL32(235, 225, 200, 255);
			case AssetType::Theme:			return IM_COL32(214, 170, 90, 255);
			case AssetType::TileSet:		return IM_COL32(126, 196, 92, 255);
			case AssetType::SpriteFrames:	return IM_COL32(236, 150, 92, 255);
			case AssetType::Timeline:		return IM_COL32(244, 116, 116, 255);
			case AssetType::Terrain:		return IM_COL32(150, 190, 110, 255);
			case AssetType::Effect:			return IM_COL32(255, 176, 84, 255);
			case AssetType::Voxels:			return IM_COL32(170, 140, 100, 255);
			case AssetType::Shader:			return IM_COL32(196, 150, 255, 255);
			default:						return Theme::TextMuted;
		}
	}

	std::string OpenFileDialog(const char* title, const std::vector<std::string>& filters, const std::string& defaultPath)
	{
		if (!pfd::settings::available())
			return {};
		const std::vector<std::string> result = pfd::open_file(title, defaultPath, filters, pfd::opt::none).result();
		return result.empty() ? std::string() : result.front();
	}

	std::string SaveFileDialog(const char* title, const std::vector<std::string>& filters, const std::string& defaultPath)
	{
		if (!pfd::settings::available())
			return {};
		return pfd::save_file(title, defaultPath, filters, pfd::opt::force_overwrite).result();
	}

	std::string SelectFolderDialog(const char* title, const std::string& defaultPath)
	{
		if (!pfd::settings::available())
			return {};
		return pfd::select_folder(title, defaultPath).result();
	}

}
