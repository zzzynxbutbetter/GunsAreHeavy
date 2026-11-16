#include "pch.h"
#include "F4SEMenuFrameworkIntegration.h"
#include "TunableRegistry.h"
#include "TransitionTuning.h"
#include "ClipSpeed.h"
#include "CQBAiming.h"
#include "FovSmoothing.h"
#include "WaterRaise.h"
#include "InstabilityLayer.h"
#include "Fidgets.h"
#include "JumpImpulse.h"
#include "LeanPositioning.h"
#include "LookInertia.h"
#include "Plugin.h"

#include "F4SEMenuFramework.h"
namespace ImGui = ImGuiMCP;

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <unordered_map>

namespace F4SEMenuFrameworkIntegration
{
	namespace
	{
		// Routes every user-facing string through the framework's Translate() with the English text as the key, so a
		// community Languages/<lang>.json works with no code change. See ARCHITECTURE.md#MenuFrameworkIntegration.
		const char* Tr(const char* a_englishText) { return F4SEMenuFramework::Translate(a_englishText); }

		// Fallback VK display names for kKey's rebind button (index 0 = "None", i>0 = VK i-1); ported from MagnaScopes' mainKey[].
		// See ARCHITECTURE.md#CQBAiming for the comparison.
		constexpr const char* kVkKeyNames[] = {
			"None",
			"Unknown", "VK_LBUTTON", "VK_RBUTTON", "VK_CANCEL", "VK_MBUTTON", "VK_XBUTTON1", "VK_XBUTTON2",
			"Unknown", "VK_BACK", "VK_TAB", "Unknown", "Unknown", "VK_CLEAR", "VK_RETURN", "Unknown",
			"Unknown", "VK_SHIFT", "VK_CONTROL", "VK_MENU", "VK_PAUSE", "VK_CAPITAL", "VK_KANA", "Unknown",
			"VK_JUNJA", "VK_FINAL", "VK_KANJI", "Unknown", "VK_ESCAPE", "VK_CONVERT", "VK_NONCONVERT",
			"VK_ACCEPT", "VK_MODECHANGE", "VK_SPACE", "VK_PRIOR", "VK_NEXT", "VK_END", "VK_HOME", "VK_LEFT",
			"VK_UP", "VK_RIGHT", "VK_DOWN", "VK_SELECT", "VK_PRINT", "VK_EXECUTE", "VK_SNAPSHOT",
			"VK_INSERT", "VK_DELETE", "VK_HELP",
			"0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
			"Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown",
			"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
			"N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
			"VK_LWIN", "VK_RWIN", "VK_APPS", "Unknown", "VK_SLEEP",
			"VK_NUMPAD0", "VK_NUMPAD1", "VK_NUMPAD2", "VK_NUMPAD3", "VK_NUMPAD4",
			"VK_NUMPAD5", "VK_NUMPAD6", "VK_NUMPAD7", "VK_NUMPAD8", "VK_NUMPAD9",
			"VK_MULTIPLY", "VK_ADD", "VK_SEPARATOR", "VK_SUBTRACT", "VK_DECIMAL", "VK_DIVIDE",
			"VK_F1", "VK_F2", "VK_F3", "VK_F4", "VK_F5", "VK_F6", "VK_F7", "VK_F8", "VK_F9", "VK_F10",
			"VK_F11", "VK_F12", "VK_F13", "VK_F14", "VK_F15", "VK_F16", "VK_F17", "VK_F18", "VK_F19",
			"VK_F20", "VK_F21", "VK_F22", "VK_F23", "VK_F24",
			"Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown",
			"VK_NUMLOCK", "VK_SCROLL",
			"VK_OEM_NEC_EQUAL", "VK_OEM_FJ_MASSHOU", "VK_OEM_FJ_TOUROKU", "VK_OEM_FJ_LOYA", "VK_OEM_FJ_ROYA",
			"Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown",
			"VK_LSHIFT", "VK_RSHIFT", "VK_LCONTROL", "VK_RCONTROL", "VK_LMENU", "VK_RMENU",
		};

		// Kind::kKey click-to-rebind capture, matching MagnaScopes' vision-hotkey capture. One VkKeyCapture per entry, keyed by
		// its `key`. Render and GetAsyncKeyState share a thread, so no locking.
		struct VkKeyCapture
		{
			bool active = false;
			bool armPending = false;
			bool heldAtStart[256] = {};
		};
		std::unordered_map<std::string, VkKeyCapture> s_keyCaptures;

		// Returns true when a decision landed: *a_outVk = -1 for unbind (Tab) or the pressed VK; Escape cancels. The held-key
		// baseline is taken on the first poll after the click, and a stale heldAtStart clears once released.
		constexpr bool IsModifierVk(int a_vk)
		{
			switch (a_vk) {
			case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
			case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
			case VK_MENU: case VK_LMENU: case VK_RMENU:
				return true;
			default:
				return false;
			}
		}

		// Live Shift/Ctrl/Alt state: VK_SHIFT/VK_CONTROL/VK_MENU already cover either side, unlike CQBAiming::IsModifierHeld,
		// which reads the persisted left-side VK back.
		int CurrentModifier()
		{
			if (GetAsyncKeyState(VK_SHIFT) & 0x8000) return TunableRegistry::kModifierShiftVk;
			if (GetAsyncKeyState(VK_CONTROL) & 0x8000) return TunableRegistry::kModifierCtrlVk;
			if (GetAsyncKeyState(VK_MENU) & 0x8000) return TunableRegistry::kModifierAltVk;
			return TunableRegistry::kModifierNone;
		}

		// Middle/X1/X2 can be bound (kMouseButtonCodeBase + rawIdx); Left/Right stay excluded since they fire and ADS.
		// Captures the whole chord in one step. See ARCHITECTURE.md#CQBAiming.
		bool ProcessVkKeyCapture(VkKeyCapture& a_capture, int* a_outVk, int* a_outModifier)
		{
			if (!a_capture.active) {
				return false;
			}

			if (a_capture.armPending) {
				a_capture.armPending = false;
				for (int vk = 0; vk < 256; ++vk) {
					a_capture.heldAtStart[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
				}
			}

			for (int vk = 0; vk < 256; ++vk) {
				if (a_capture.heldAtStart[vk] && !(GetAsyncKeyState(vk) & 0x8000)) {
					a_capture.heldAtStart[vk] = false;
				}
			}

			const auto freshlyDown = [&a_capture](int vk) {
				return (GetAsyncKeyState(vk) & 0x8000) != 0 && !a_capture.heldAtStart[vk];
			};

			if (freshlyDown(VK_ESCAPE)) {
				a_capture.active = false;
				return false;
			}
			if (freshlyDown(VK_TAB)) {
				a_capture.active = false;
				*a_outVk = -1;
				*a_outModifier = TunableRegistry::kModifierNone;
				return true;
			}

			// Mouse buttons are checked before the keyboard, like MagnaScopes. rawIdx matches ButtonEvent::idCode for the mouse
			// (0=Left, 1=Right, 2=Middle, 3=X1, 4=X2), so CQBAiming can compare it directly.
			struct MouseCapture { int vk; int rawIdx; };
			static constexpr MouseCapture kMouseCaptures[] = {
				{ VK_MBUTTON, 2 }, { VK_XBUTTON1, 3 }, { VK_XBUTTON2, 4 },
			};
			for (const auto& mc : kMouseCaptures) {
				if (freshlyDown(mc.vk)) {
					a_capture.active = false;
					*a_outVk = TunableRegistry::kMouseButtonCodeBase + mc.rawIdx;
					*a_outModifier = CurrentModifier();
					return true;
				}
			}

			for (int vk = 0x08; vk <= 0xFE; ++vk) {
				if (vk == VK_ESCAPE || vk == VK_TAB || IsModifierVk(vk) ||
					(vk >= VK_LBUTTON && vk <= VK_XBUTTON2)) {
					continue;
				}
				if (freshlyDown(vk)) {
					a_capture.active = false;
					*a_outVk = vk;
					*a_outModifier = CurrentModifier();
					return true;
				}
			}
			return false;
		}

		// VK -> display name via the keyboard layout (GetKeyNameTextA), falling back to kVkKeyNames then a hex label,
		// as MagnaScopes does.
		std::string VkKeyDisplayName(int vk)
		{
			if (vk < 0) {
				return "None";
			}
			if (vk >= TunableRegistry::kMouseButtonCodeBase) {
				switch (vk - TunableRegistry::kMouseButtonCodeBase) {
				case 0: return "Mouse Left";
				case 1: return "Mouse Right";
				case 2: return "Mouse Middle";
				case 3: return "Mouse 4";
				case 4: return "Mouse 5";
				default: break;
				}
			}
			bool extended = false;
			switch (vk) {
			case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
			case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
			case VK_INSERT: case VK_DELETE: case VK_RCONTROL: case VK_RMENU:
			case VK_DIVIDE: case VK_NUMLOCK:
				extended = true;
				break;
			default:
				break;
			}
			const UINT scan = MapVirtualKeyA(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
			if (scan != 0U) {
				LONG lparam = static_cast<LONG>((scan & 0xFFU) << 16);
				if (extended) {
					lparam |= (1L << 24);
				}
				char name[64]{};
				if (GetKeyNameTextA(lparam, name, sizeof(name)) > 0) {
					return name;
				}
			}
			if (vk + 1 >= 0 && vk + 1 < static_cast<int>(std::size(kVkKeyNames)) &&
				std::strcmp(kVkKeyNames[vk + 1], "Unknown") != 0) {
				return kVkKeyNames[vk + 1];
			}
			char fallback[16]{};
			std::snprintf(fallback, sizeof(fallback), "Key 0x%02X", vk);
			return fallback;
		}

		// Linear scan for a paired entry by `.key`, which is unique across the registry (it's also the INI key).
		const TunableRegistry::Entry* FindEntryByKey(std::string_view a_key)
		{
			for (const auto& e : TunableRegistry::Registry::Get().All()) {
				if (e.key == a_key) {
					return &e;
				}
			}
			return nullptr;
		}

		// The framework has no per-row feedback API, so this draws a colored text line under the widget.
		// See ARCHITECTURE.md#MenuFrameworkIntegration.
		ImGui::ImVec4 SeverityColor(TunableRegistry::Severity a_severity)
		{
			switch (a_severity) {
			case TunableRegistry::Severity::kSuccess: return { 0.2f, 1.0f, 0.2f, 1.0f };
			case TunableRegistry::Severity::kWarning: return { 1.0f, 0.6f, 0.2f, 1.0f };
			case TunableRegistry::Severity::kError:   return { 1.0f, 0.2f, 0.2f, 1.0f };
			default:                                  return { 0.7f, 0.7f, 0.7f, 1.0f };   // kInfo
			}
		}

		// Fixed size for every arrow grid button — shared by ArrowActionButton's own size and by
		// RenderEntry's gridColumnsToSkip spacing math, so the two can never drift apart.
		constexpr float kArrowButtonSize = 28.0f;

		// Fixed-size vector-drawn arrow button (rotated a_angleDeg clockwise from up), so Flinch's
		// direction grid renders as uniform boxes. See ARCHITECTURE.md#Flinch.
		bool ArrowActionButton(const char* a_id, float a_angleDeg, const ImGui::ImVec2& a_size)
		{
			const bool clicked = ImGui::Button(a_id, a_size); // a_id is "##key" — box only, no visible text

			ImGui::ImVec2 rectMin{}, rectMax{};
			ImGui::GetItemRectMin(&rectMin);
			ImGui::GetItemRectMax(&rectMax);
			const float cx = (rectMin.x + rectMax.x) * 0.5f;
			const float cy = (rectMin.y + rectMax.y) * 0.5f;
			const float r = (std::min)(rectMax.x - rectMin.x, rectMax.y - rectMin.y) * 0.32f;

			const float rad = a_angleDeg * (3.14159265f / 180.0f);
			const float dx = std::sin(rad), dy = -std::cos(rad); // 0 deg = up, clockwise
			const float px = -dy, py = dx; // perpendicular to (dx,dy)

			const ImGui::ImVec2 tip{ cx + dx * r, cy + dy * r };
			const float baseCx = cx - dx * r * 0.6f, baseCy = cy - dy * r * 0.6f;
			const float halfWidth = r * 0.55f;
			const ImGui::ImVec2 baseA{ baseCx + px * halfWidth, baseCy + py * halfWidth };
			const ImGui::ImVec2 baseB{ baseCx - px * halfWidth, baseCy - py * halfWidth };

			ImGui::ImDrawList* dl = ImGui::GetWindowDrawList();
			const ImGui::ImU32 col = ImGui::GetColorU32(ImGui::ImGuiCol_Text);
			F4SEMenuFramework::ImDrawListManager::AddTriangleFilled(dl, tip, baseA, baseB, col);

			return clicked;
		}

		// Wraps long tooltip text; ImGui's SetTooltip never wraps and runs off the screen.
		void ShowWrappedTooltip(const char* a_text)
		{
			if (ImGui::BeginTooltip()) {
				ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
				ImGui::TextUnformatted(a_text);
				ImGui::PopTextWrapPos();
				ImGui::EndTooltip();
			}
		}

		// Entry::step > 0 snaps a slider/typed value to the nearest multiple — ImGui sliders have no
		// native step. Whole-number steps drop the decimals from the display.
		float SnapToStep(float a_v, const TunableRegistry::Entry& a_e)
		{
			if (a_e.step <= 0.0f) {
				return a_v;
			}
			const float snapped = std::round(a_v / a_e.step) * a_e.step;
			// A value inside the slider's range never snaps below its minimum (e.g. min 1, step 100).
			return (snapped < a_e.minValue && a_v >= a_e.minValue) ? a_e.minValue : snapped;
		}

		const char* SliderFormat(const TunableRegistry::Entry& a_e)
		{
			return a_e.step >= 1.0f ? "%.0f" : "%.3f";
		}

		// One row for a pairedFloatKey pair: the label once, then a Left/Right slider pair, each with its own Reset.
		// See ARCHITECTURE.md#LeanPositioning.
		void RenderFloatPairEntry(const TunableRegistry::Entry& a_entry)
		{
			const TunableRegistry::Entry* sibling = FindEntryByKey(a_entry.pairedFloatKey);
			if (!sibling) {
				return; // misconfigured pairing — nothing sane to render
			}

			const bool enabled = !a_entry.isEnabled || a_entry.isEnabled();
			ImGui::BeginDisabled(!enabled);

			ImGui::Text("%s", Tr(a_entry.label.data()));
			const bool labelHovered = ImGui::IsItemHovered();

			ImGui::Columns(2, nullptr, false);

			const auto RenderSide = [](const char* a_sideLabel, const TunableRegistry::Entry& a_e) {
				float v = a_e.getNumeric();
				const std::string widgetLabel = std::string(Tr(a_sideLabel)) + "##" + std::string(a_e.key);
				const auto* style = ImGui::GetStyle();
				ImGui::ImVec2 labelSize{};
				ImGui::CalcTextSize(&labelSize, widgetLabel.c_str(), nullptr, true, -1.0f);
				ImGui::ImVec2 resetTextSize{};
				ImGui::CalcTextSize(&resetTextSize, Tr("Reset"), nullptr, true, -1.0f);
				const float reserved = labelSize.x + style->ItemInnerSpacing.x
					+ resetTextSize.x + style->FramePadding.x * 2.0f + style->ItemSpacing.x;
				ImGui::ImVec2 avail{};
				ImGui::GetContentRegionAvail(&avail);
				ImGui::SetNextItemWidth((std::max)(avail.x - reserved, 40.0f));

				// No AlwaysClamp: a typed value may pass the slider range; hardMin/hardMax is the real clamp.
				// See ARCHITECTURE.md#TunableRegistry.
				if (ImGui::SliderFloat(widgetLabel.c_str(), &v, a_e.minValue, a_e.maxValue, SliderFormat(a_e))) {
					a_e.setNumeric(SnapToStep(v, a_e));
				}
				ImGui::SameLine();
				if (ImGui::SmallButton((std::string(Tr("Reset")) + "##" + std::string(a_e.key)).c_str())) {
					a_e.setNumeric(a_e.defaultNumeric);
				}
			};

			RenderSide("Left", a_entry);
			ImGui::NextColumn();
			RenderSide("Right", *sibling);
			ImGui::Columns(1);

			ImGui::EndDisabled();

			if (labelHovered && !a_entry.description.empty()) {
				ShowWrappedTooltip(Tr(a_entry.description.data()));
			}
		}

		void RenderEntry(const TunableRegistry::Entry& a_entry)
		{
			if (a_entry.kind == TunableRegistry::Kind::kFloat && !a_entry.pairedFloatKey.empty()) {
				RenderFloatPairEntry(a_entry);
				return;
			}

			if (a_entry.inlineWithPrevious) {
				float spacing = -1.0f; // default style spacing
				if (a_entry.gridColumnsToSkip > 0) {
					const auto* style = ImGui::GetStyle();
					// Skipping k columns means k extra button-widths PLUS k+1 gaps (the gap before
					// and after each skipped column) between this entry and the previous one.
					spacing = a_entry.gridColumnsToSkip * (kArrowButtonSize + style->ItemSpacing.x) + style->ItemSpacing.x;
				}
				ImGui::SameLine(0.0f, spacing);
			}

			const bool enabled = !a_entry.isEnabled || a_entry.isEnabled();
			ImGui::BeginDisabled(!enabled);

			// Transient (simulate/debug) entries skip the reset button: there's no meaningful state to revert, and a Scaling row
			// is already crowded. See ARCHITECTURE.md#MenuFrameworkIntegration.
			const bool hasReset = !a_entry.transient;
			// ImGui derives a widget's ID from its label, so identical labels collide (ClipSpeed has ~20 across groups) and the second
			// stops responding. The "##"+key suffix makes the ID unique. See ARCHITECTURE.md#MenuFrameworkIntegration.
			const std::string widgetLabel = std::string(Tr(a_entry.label.data())) + "##" + std::string(a_entry.key);
			const char* label = widgetLabel.c_str();

			// Reserve room for both the reset button and the slider's own label, which ImGui draws after the box. The available width
			// already accounts for a preceding SameLine() widget, so inline rows need no special case.
			if (a_entry.kind == TunableRegistry::Kind::kFloat ||
				a_entry.kind == TunableRegistry::Kind::kInt ||
				a_entry.kind == TunableRegistry::Kind::kModifier) {
				const auto* style = ImGui::GetStyle();

				ImGui::ImVec2 labelSize{};
				ImGui::CalcTextSize(&labelSize, label, nullptr, true, -1.0f);
				float reserved = labelSize.x + style->ItemInnerSpacing.x;

				if (hasReset) {
					ImGui::ImVec2 resetTextSize{};
					ImGui::CalcTextSize(&resetTextSize, Tr("Reset"), nullptr, true, -1.0f);
					reserved += resetTextSize.x + style->FramePadding.x * 2.0f + style->ItemSpacing.x;
				}

				ImGui::ImVec2 avail{};
				ImGui::GetContentRegionAvail(&avail);
				ImGui::SetNextItemWidth((std::max)(avail.x - reserved, 40.0f));
			}

			switch (a_entry.kind) {
			case TunableRegistry::Kind::kBool: {
				bool v = a_entry.getNumeric() != 0.0f;
				if (ImGui::Checkbox(label, &v)) {
					a_entry.setNumeric(v ? 1.0f : 0.0f);
				}
				break;
			}
			case TunableRegistry::Kind::kSwitch: {
				// Two buttons naming the two states directly instead of a checkbox; the active one is highlighted.
				// See ARCHITECTURE.md#LookInertia.
				const bool v = a_entry.getNumeric() != 0.0f;
				const auto DrawSwitchButton = [&](std::string_view a_btnLabel, bool a_isActive, bool a_setValue) {
					const std::string btnLabel = std::string(Tr(a_btnLabel.data())) + "##" +
						std::string(a_entry.key) + (a_setValue ? "_on" : "_off");
					if (a_isActive) {
						ImGui::PushStyleColor(ImGui::ImGuiCol_Button, ImGui::GetColorU32(ImGui::ImGuiCol_ButtonActive));
					}
					if (ImGui::Button(btnLabel.c_str()) && !a_isActive) {
						a_entry.setNumeric(a_setValue ? 1.0f : 0.0f);
					}
					if (a_isActive) {
						ImGui::PopStyleColor(1);
					}
				};
				DrawSwitchButton(a_entry.switchLabelOff, !v, false);
				ImGui::SameLine();
				DrawSwitchButton(a_entry.switchLabelOn, v, true);
				break;
			}
			case TunableRegistry::Kind::kFloat: {
				float v = a_entry.getNumeric();
				// No AlwaysClamp: a typed value may pass the slider range; hardMin/hardMax is the real clamp.
				// See ARCHITECTURE.md#TunableRegistry.
				if (ImGui::SliderFloat(label, &v, a_entry.minValue, a_entry.maxValue, SliderFormat(a_entry))) {
					a_entry.setNumeric(SnapToStep(v, a_entry));
				}
				break;
			}
			case TunableRegistry::Kind::kInt: {
				int v = static_cast<int>(a_entry.getNumeric());
				if (ImGui::SliderInt(label, &v,
						static_cast<int>(a_entry.minValue), static_cast<int>(a_entry.maxValue), "%d")) {
					a_entry.setNumeric(static_cast<float>(v));
				}
				break;
			}
			case TunableRegistry::Kind::kKey: {
				// Click-then-capture the whole chord (optional Shift/Ctrl/Alt with the main key) in one capture, not a separate dropdown.
				// The label is plain text with the button after it. See ARCHITECTURE.md#CQBAiming.
				ImGui::Text("%s:", Tr(a_entry.label.data()));
				ImGui::SameLine();

				VkKeyCapture& capture = s_keyCaptures[std::string(a_entry.key)];
				const int stored = static_cast<int>(a_entry.getNumeric());

				// A kModifier entry named by pairedModifierKey never renders its own row (see
				// RenderPage) — its value is displayed/edited here instead, as part of the chord.
				const TunableRegistry::Entry* modifierEntry = a_entry.pairedModifierKey.empty()
					? nullptr : FindEntryByKey(a_entry.pairedModifierKey);
				const int storedModifier = modifierEntry
					? static_cast<int>(modifierEntry->getNumeric()) : TunableRegistry::kModifierNone;

				int decidedVk = 0;
				int decidedModifier = TunableRegistry::kModifierNone;
				if (ProcessVkKeyCapture(capture, &decidedVk, &decidedModifier)) {
					a_entry.setNumeric(static_cast<float>(decidedVk));
					if (modifierEntry) {
						modifierEntry->setNumeric(static_cast<float>(decidedModifier));
					}
				}

				std::string keyLabel;
				if (capture.active) {
					keyLabel = Tr("Press a key or mouse button... (Esc cancels, Tab unbinds)");
				} else {
					keyLabel = VkKeyDisplayName(stored);
					if (stored != -1 && storedModifier != TunableRegistry::kModifierNone) {
						const char* modName = storedModifier == TunableRegistry::kModifierShiftVk ? "Shift"
							: storedModifier == TunableRegistry::kModifierCtrlVk ? "Ctrl" : "Alt";
						keyLabel = std::string(modName) + "+" + keyLabel;
					}
				}
				const std::string buttonLabel = keyLabel + "##" + std::string(a_entry.key);

				// Fixed width like MagnaScopes' keybind button, so a listening prompt doesn't resize the row;
				// clicking again while capturing cancels.
				if (ImGui::Button(buttonLabel.c_str(), { 260.0f, 0.0f })) {
					capture.active = !capture.active;
					capture.armPending = capture.active;
				}
				break;
			}
			case TunableRegistry::Kind::kModifier: {
				// Normally unreachable: a paired kModifier is folded into its key's button. Kept as a working fallback for a standalone
				// kModifier (None/Shift/Ctrl/Alt combo); either physical side displays as its family.
				static constexpr const char* kModifierNames[] = { "None", "Shift", "Ctrl", "Alt" };
				static constexpr int kModifierVks[] = {
					TunableRegistry::kModifierNone, TunableRegistry::kModifierShiftVk,
					TunableRegistry::kModifierCtrlVk, TunableRegistry::kModifierAltVk,
				};
				const int stored = static_cast<int>(a_entry.getNumeric());
				int index = 0;
				for (int i = 0; i < static_cast<int>(std::size(kModifierVks)); ++i) {
					if (stored == kModifierVks[i] || stored == kModifierVks[i] + 1) {
						index = i;
						break;
					}
				}
				if (ImGui::Combo(label, &index, kModifierNames, static_cast<int>(std::size(kModifierNames)))) {
					a_entry.setNumeric(static_cast<float>(kModifierVks[index]));
				}
				break;
			}
			case TunableRegistry::Kind::kAction: {
				bool pressed = false;
				if (a_entry.arrowAngleDeg >= 0.0f) {
					const std::string arrowId = "##" + std::string(a_entry.key);
					pressed = ArrowActionButton(arrowId.c_str(), a_entry.arrowAngleDeg, { kArrowButtonSize, kArrowButtonSize });
				} else {
					pressed = ImGui::Button(label);
				}
				if (pressed && a_entry.invoke) {
					a_entry.invoke();
				}
				break;
			}
			}

			// Read IsItemHovered() right after the entry's widget, before Reset becomes the last item. Disabled widgets
			// need AllowWhenDisabled to show their alternate tooltip.
			const bool hasDisabledTip = !a_entry.descriptionWhenDisabled.empty();
			const bool widgetHovered = ImGui::IsItemHovered(hasDisabledTip ? ImGui::ImGuiHoveredFlags_AllowWhenDisabled : 0);

			if (hasReset) {
				ImGui::SameLine();
				if (ImGui::SmallButton((std::string(Tr("Reset")) + "##" + std::string(a_entry.key)).c_str())) {
					a_entry.setNumeric(a_entry.defaultNumeric);
				}
			}

			ImGui::EndDisabled();

			const std::string_view tip = (!enabled && hasDisabledTip) ? a_entry.descriptionWhenDisabled : a_entry.description;
			if (widgetHovered && !tip.empty()) {
				ShowWrappedTooltip(Tr(tip.data()));
			}

			if (a_entry.getNotice) {
				if (const auto notice = a_entry.getNotice()) {
					ImGui::TextColored(SeverityColor(notice->severity), "  %s", Tr(notice->text.c_str()));
				}
			}
		}

		// Data-driven: every entry the registry has for a_page renders here, so new tunables need no code. A new page needs a
		// wrapper and AddSectionItem (a plain function pointer). See ARCHITECTURE.md#MenuFrameworkIntegration.
		void RenderPage(std::string_view a_page)
		{
			// Page-level banner (e.g. "AdrenalineRedone.esp not found"), set once from a feature's Install() via SetPageStatus.
			// See ARCHITECTURE.md#TunableRegistry.
			if (const auto status = TunableRegistry::Registry::Get().GetPageStatus(a_page)) {
				ImGui::TextColored(SeverityColor(status->severity), "%s", Tr(status->text.c_str()));
				ImGui::Separator();
			}

			// A kBool with key "Enabled" is the page's master switch: it grays out every other entry, composing with each entry's
			// own isEnabled. See ARCHITECTURE.md#MenuFrameworkIntegration.
			bool haveMaster = false;
			bool masterOn = true;
			for (const auto& entry : TunableRegistry::Registry::Get().All()) {
				if (entry.section == a_page && entry.key == "Enabled" && entry.kind == TunableRegistry::Kind::kBool) {
					haveMaster = true;
					masterOn = entry.getNumeric() != 0.0f;
					break;
				}
			}

			// A kKey's pairedModifierKey names a kModifier captured in the same button, so that entry gets no row.
			std::vector<std::string_view> hiddenKeys;
			for (const auto& entry : TunableRegistry::Registry::Get().All()) {
				if (entry.section == a_page && entry.kind == TunableRegistry::Kind::kKey &&
					!entry.pairedModifierKey.empty()) {
					hiddenKeys.push_back(entry.pairedModifierKey);
				}
				// A pairedFloatKey entry is drawn inside its sibling's row, so it gets no row of its own.
				if (entry.section == a_page && entry.kind == TunableRegistry::Kind::kFloat &&
					!entry.pairedFloatKey.empty()) {
					hiddenKeys.push_back(entry.pairedFloatKey);
				}
			}

			std::string_view lastGroup;
			bool haveGroup = false;
			bool groupOpen = true; // ungrouped entries (empty group) always render, no header to collapse
			for (const auto& entry : TunableRegistry::Registry::Get().All()) {
				if (entry.section != a_page) {
					continue;
				}
				if (std::find(hiddenKeys.begin(), hiddenKeys.end(), entry.key) != hiddenKeys.end()) {
					continue;
				}
				if ((!haveGroup || entry.group != lastGroup) && !entry.group.empty()) {
					// DefaultOpen keeps pages always-visible; collapsed state isn't persisted (the framework tracks it per ImGui ID).
					// See ARCHITECTURE.md#ClipSpeed.
					groupOpen = ImGui::CollapsingHeader(Tr(entry.group.data()), ImGui::ImGuiTreeNodeFlags_DefaultOpen);
					if (groupOpen) {
						if (const auto note = TunableRegistry::Registry::Get().GetGroupNote(a_page, entry.group)) {
							ImGui::TextColored(SeverityColor(note->severity), "%s", Tr(note->text.c_str()));
						}
					}
				}
				lastGroup = entry.group;
				haveGroup = true;
				if (!groupOpen) {
					continue;
				}
				const bool isMasterEntry = haveMaster && entry.key == "Enabled";
				if (haveMaster && !isMasterEntry) {
					ImGui::BeginDisabled(!masterOn);
				}
				RenderEntry(entry);
				if (haveMaster && !isMasterEntry) {
					ImGui::EndDisabled();
				}
			}
		}

		// Popout windows: BlockUserInput stays false while the main panel is open and is armed after it closes, as in
		// MagnaScopes. See ARCHITECTURE.md#MenuFrameworkIntegration.

		// std::atomic: written from the framework's event thread and read by the popout input capture.
		// See ARCHITECTURE.md#MenuFrameworkIntegration.
		std::atomic<bool> s_frameworkMenuOpen{ false };
		// Shared opt-in across every popout (as MagnaScopes: not persisted, default on) to keep a popout click-through
		// instead of taking the mouse once the main panel closes.
		std::atomic<bool> s_captureMouseOutsidePanel{ true };

		// One shared popout window for every page (as MagnaScopes does) to avoid a reentrant freeze.
		// See ARCHITECTURE.md#MenuFrameworkIntegration.
		F4SEMenuFramework::Model::WindowInterface* s_popoutWindow = nullptr;
		// Empty = no page currently shown in the popout. Set to a page's own `.section` string when
		// its "Open in popout window" checkbox is turned on; cleared when the popout is closed.
		std::string s_popoutActiveSection;
		// The current page's release safety net; fires when the popout closes or another page takes over.
		std::function<void()> s_popoutActiveOnClose;

		void ApplyPopoutInputCaptureAll()
		{
			if (!s_popoutWindow) {
				return;
			}
			s_popoutWindow->BlockUserInput = s_popoutWindow->IsOpen &&
				s_captureMouseOutsidePanel.load(std::memory_order_acquire) &&
				!s_frameworkMenuOpen.load(std::memory_order_acquire);
		}

		// Releases a Hold-Aim toggle left on when the UI disappears (popout or main panel closed), so the player isn't stuck
		// ADSed. See ARCHITECTURE.md#ADSTransitions.
		void ReleaseHoldAimIfActive()
		{
			if (TransitionTuning::ADS::kSimHoldAim.value) {
				TransitionTuning::ADS::kSimHoldAim.value = false;
				if (!FovSmoothing::kSimHoldAim.value) {   // FOV Smoothing's Hold Aim shares the synthetic ADS input
					TransitionTuning::ADS::EngageHoldAim(false);
				}
			}
		}

		// Same safety net for Hold Crouch (routed through InputBlockHooks), with the same three call sites.
		// See ARCHITECTURE.md#StanceTransitions.
		void ReleaseHoldCrouchIfActive()
		{
			if (TransitionTuning::Stance::kSimHoldCrouch.value) {
				TransitionTuning::Stance::kSimHoldCrouch.value = false;
				TransitionTuning::Stance::EngageHoldCrouch(false);
			}
		}

		// Safety net for FOV Smoothing's own Hold Aim; leaves synthetic ADS on if ADS Transitions' is on.
		// See ARCHITECTURE.md#FovSmoothing.
		void ReleaseFovSmoothingHoldAimIfActive()
		{
			if (FovSmoothing::kSimHoldAim.value) {
				FovSmoothing::kSimHoldAim.value = false;
				if (!TransitionTuning::ADS::kSimHoldAim.value) {
					TransitionTuning::ADS::EngageHoldAim(false);
				}
			}
		}

		// Water Raise's Simulate toggle keeps the real raise engaged, which blocks ADS/sprint — release
		// it whenever the UI disappears so the player can't be left stuck. See ARCHITECTURE.md#WaterRaise.
		void ReleaseWaterRaiseSimIfActive()
		{
			WaterRaise::kSimWaterRaise.value = false;
		}

		// Direct, synchronous close, like MagnaScopes' checkbox handler.
		// See ARCHITECTURE.md#MenuFrameworkIntegration.
		void RequestCloseMainPanel()
		{
			if (F4SEMenuFramework::CloseMenu()) {
				return;
			}
			// Older framework builds don't export CloseMenu — the popout still opens, just without
			// auto-closing the main panel; the user can close it manually.
			static bool loggedMissingCloseMenu = false;
			if (!loggedMissingCloseMenu) {
				loggedMissingCloseMenu = true;
				F4SE::log::warn("F4SE Menu Framework does not export CloseMenu; "
					"close its main panel manually to use a popout window");
			}
		}

		// Releases the page that owns the popout's safety net, if any, and clears the tracked state.
		void ReleaseActivePopoutPage()
		{
			if (s_popoutActiveOnClose) {
				s_popoutActiveOnClose();
			}
			s_popoutActiveOnClose = nullptr;
			s_popoutActiveSection.clear();
		}

		// Page-top checkbox: this page takes the shared popout and closes the main panel synchronously.
		// Input capture is armed afterwards by kCloseMenu's ApplyPopoutInputCaptureAll().
		void RenderOpenPopoutToggle(std::string_view a_page, std::function<void()> a_onClose = nullptr)
		{
			if (!s_popoutWindow) {
				return;
			}
			bool open = s_popoutWindow->IsOpen && s_popoutActiveSection == a_page;
			if (ImGui::Checkbox(Tr("Open in popout window"), &open)) {
				if (open) {
					// Release the previous owner's safety net before this page takes over the shared window.
					if (!s_popoutActiveSection.empty() && s_popoutActiveSection != a_page) {
						ReleaseActivePopoutPage();
					}
					s_popoutWindow->BlockUserInput = false;
					s_popoutWindow->IsOpen = true;
					s_popoutActiveSection = std::string(a_page);
					s_popoutActiveOnClose = std::move(a_onClose);
					RequestCloseMainPanel();
				} else if (s_popoutActiveSection == a_page) {
					s_popoutWindow->BlockUserInput = false;
					s_popoutWindow->IsOpen = false;
					ReleaseActivePopoutPage();
				}
			}
			if (ImGui::IsItemHovered()) {
				ShowWrappedTooltip(Tr("Moves these controls into a movable window that stays "
					"open after this panel closes."));
			}
			ImGui::Separator();
		}

		// The one shared popout window; mirrors the active page so it stays up with the menu closed.
		// AddWindow's callback draws its own ImGui::Begin/End.
		void __stdcall RenderSharedPopout()
		{
			if (!s_popoutWindow || s_popoutActiveSection.empty()) {
				return;
			}
			const std::string title = std::string(Tr(s_popoutActiveSection.c_str())) + "##GunsAreHeavyPopout";
			if (ImGui::Begin(title.c_str(), nullptr, ImGui::ImGuiWindowFlags_NoCollapse)) {
				if (ImGui::Button(Tr("Close"))) {
					s_popoutWindow->BlockUserInput = false;
					s_popoutWindow->IsOpen = false;
					ReleaseActivePopoutPage();
				}
				ImGui::SameLine();
				// ImGui::Checkbox needs a real bool*, so mirror the atomic into a local, same
				// load-mutate-store shape MagnaScopes' own identical checkbox uses.
				bool captureMouseOutsidePanel = s_captureMouseOutsidePanel.load(std::memory_order_acquire);
				if (ImGui::Checkbox(Tr("Capture mouse when main panel is closed"), &captureMouseOutsidePanel)) {
					s_captureMouseOutsidePanel.store(captureMouseOutsidePanel, std::memory_order_release);
					ApplyPopoutInputCaptureAll();
				}
				ImGui::Separator();
				RenderPage(s_popoutActiveSection);
			}
			ImGui::End();
		}

		void __stdcall RenderAdrenalineJitterPage()
		{
			RenderOpenPopoutToggle("Adrenaline Jitter");
			RenderPage("Adrenaline Jitter");
		}

		void __stdcall RenderADSTransitionsPage()
		{
			RenderOpenPopoutToggle("ADS Transitions", ReleaseHoldAimIfActive);
			RenderPage("ADS Transitions");
		}

		void __stdcall RenderStanceTransitionsPage()
		{
			RenderOpenPopoutToggle("Stance Transitions", ReleaseHoldCrouchIfActive);
			RenderPage("Stance Transitions");
		}

		// No safety net needed: every simulate control is a one-shot button or a plain toggle, not a sustained forced state.
		// See ARCHITECTURE.md#ClipSpeed.
		void __stdcall RenderClipSpeedPage()
		{
			RenderOpenPopoutToggle("Animation Speed Modulation");
			RenderPage("Animation Speed Modulation");
		}

		// No safety net needed: the simulate toggle acts like the real hotkey, and unchecking it never touches ADS.
		// See ARCHITECTURE.md#CQBAiming.
		void __stdcall RenderCQBAimingPage()
		{
			RenderOpenPopoutToggle("CQB Aiming");
			RenderPage("CQB Aiming");
		}

		void __stdcall RenderFlinchPage()
		{
			RenderOpenPopoutToggle("Combat Flinch");
			RenderPage("Combat Flinch");
		}

		void __stdcall RenderAttachmentScalingPage()
		{
			RenderOpenPopoutToggle("Attachment Scaling");
			RenderPage("Attachment Scaling");
		}

		// No safety net needed: the simulate toggle forces the pose factor directly, no synthetic input.
		// See ARCHITECTURE.md#CrouchLower.
		void __stdcall RenderCrouchLowerPage()
		{
			RenderOpenPopoutToggle("Crouch-based Lowering");
			RenderPage("Crouch-based Lowering");
		}

		// No safety net needed: the simulate toggles force apRatio directly, no synthetic input.
		// See ARCHITECTURE.md#FatigueOscillator.
		void __stdcall RenderFatigueOscillatorPage()
		{
			RenderOpenPopoutToggle("Fatigue Sway");
			RenderPage("Fatigue Sway");
		}

		// No safety net needed: Trigger Jump is a one-shot press with no held state.
		void __stdcall RenderFatigueSystemPage()
		{
			RenderOpenPopoutToggle("Fatigue System");
			RenderPage("Fatigue System");
		}

		void __stdcall RenderFovSmoothingPage()
		{
			RenderOpenPopoutToggle("FOV Smoothing", ReleaseFovSmoothingHoldAimIfActive);
			RenderPage("FOV Smoothing");
		}

		// No safety net needed: the buttons start a sequence/blip that resolves itself, no held state.
		// See ARCHITECTURE.md#Fidgets.
		void __stdcall RenderFidgetsPage()
		{
			RenderOpenPopoutToggle("Fidgets");
			RenderPage("Fidgets");
		}

		// No safety net needed: the simulate toggles force the amplitude directly, no synthetic input.
		// See ARCHITECTURE.md#InstabilityLayer.
		void __stdcall RenderInstabilityLayerPage()
		{
			RenderOpenPopoutToggle("Instability Layer");
			RenderPage("Instability Layer");
		}

		// No safety net needed: Trigger Jump is a one-shot press with no held state.
		// See ARCHITECTURE.md#JumpImpulse.
		void __stdcall RenderJumpImpulsePage()
		{
			RenderOpenPopoutToggle("Jump Impulses");
			RenderPage("Jump Impulses");
		}

		// No safety net needed: the simulate toggles force the lean factor directly, no synthetic input.
		// See ARCHITECTURE.md#LeanPositioning.
		void __stdcall RenderLeanPositioningPage()
		{
			RenderOpenPopoutToggle("Lean Repositioning");
			RenderPage("Lean Repositioning");
		}

		// No safety net needed: Mode/BodycamInADS are persisted preferences with no synthetic input.
		// See ARCHITECTURE.md#LookInertia.
		void __stdcall RenderLookInertiaPage()
		{
			RenderOpenPopoutToggle("Look Inertia");
			RenderPage("Look Inertia");
		}

		void __stdcall RenderMiscPage()
		{
			RenderOpenPopoutToggle("Miscellaneous");
			RenderPage("Miscellaneous");
		}

		// No safety net needed: the simulate toggles override the pitch value directly, no synthetic input.
		// See ARCHITECTURE.md#PitchLeveling.
		void __stdcall RenderPitchLevelingPage()
		{
			RenderOpenPopoutToggle("Pitch Leveling");
			RenderPage("Pitch Leveling");
		}

		// No safety net needed: shot buttons are one-shot and the toggles only drive this feature's springs.
		// See ARCHITECTURE.md#ProcRecoil.
		void __stdcall RenderProcRecoilPage()
		{
			RenderOpenPopoutToggle("Procedural Recoil");
			RenderPage("Procedural Recoil");
		}

		// No safety net needed: the simulate toggles only force the brace type this mod reads.
		// See ARCHITECTURE.md#ProximityBrace.
		void __stdcall RenderProximityBracePage()
		{
			RenderOpenPopoutToggle("Proximity Brace");
			RenderPage("Proximity Brace");
		}

		// No safety net needed: the simulate toggles force this feature's lowering factor directly.
		// See ARCHITECTURE.md#ProximityLower.
		void __stdcall RenderProximityLowerPage()
		{
			RenderOpenPopoutToggle("Proximity-based Lowering");
			RenderPage("Proximity-based Lowering");
		}

		// No Hold-style safety net needed here — the Simulate buttons are one-shot timer starts, so
		// nothing real can be left "stuck" by closing the popout/menu. See ARCHITECTURE.md#RaiseSuppression.
		void __stdcall RenderRaiseSuppressionPage()
		{
			RenderOpenPopoutToggle("Raise Suppression");
			RenderPage("Raise Suppression");
		}

		// No safety net needed: plain tuning values, no simulate controls. See ARCHITECTURE.md#SharedTuning.
		void __stdcall RenderSharedSettingsPage()
		{
			RenderOpenPopoutToggle("Shared Settings");
			RenderPage("Shared Settings");
		}

		// No safety net needed: the simulate toggle acts like the hotkey and ends when a gate raises the weapon.
		// See ARCHITECTURE.md#RelaxedLower.
		void __stdcall RenderRelaxedLowerPage()
		{
			RenderOpenPopoutToggle("Button-Toggled Lowering");
			RenderPage("Button-Toggled Lowering");
		}

		// No safety net needed: the simulated reload always ends and restores aim and ammo.
		// See ARCHITECTURE.md#ReloadADSHold.
		void __stdcall RenderReloadADSHoldPage()
		{
			RenderOpenPopoutToggle("ADS Reloading");
			RenderPage("ADS Reloading");
		}

		// No safety net needed: the simulate toggles force this feature's own pose directly.
		// See ARCHITECTURE.md#SpeedLower.
		void __stdcall RenderSpeedLowerPage()
		{
			RenderOpenPopoutToggle("Speed-based Lowering");
			RenderPage("Speed-based Lowering");
		}

		// No safety net needed: the Scaling toggles only isolate ramp-time terms, no synthetic input.
		// See ARCHITECTURE.md#SprintSpeedModulation.
		void __stdcall RenderSprintSpeedModulationPage()
		{
			RenderOpenPopoutToggle("Sprint Speed Modulation");
			RenderPage("Sprint Speed Modulation");
		}

		// No safety net needed: the Scaling simulate toggles only isolate terms of the window calculation
		// (no synthetic input, no character movement). See ARCHITECTURE.md#SprintTransition.
		void __stdcall RenderSprintTransitionPage()
		{
			RenderOpenPopoutToggle("Sprint Transitions");
			RenderPage("Sprint Transitions");
		}

		// No safety net needed: the simulate toggles only drive this feature's own roll target (no
		// synthetic input). See ARCHITECTURE.md#StrafeRoll.
		void __stdcall RenderStrafeRollPage()
		{
			RenderOpenPopoutToggle("Strafe Roll");
			RenderPage("Strafe Roll");
		}

		// No safety net needed: the simulate controls only drive this feature's own timers and
		// factors (no synthetic input). See ARCHITECTURE.md#ViewmodelDoFShader.
		void __stdcall RenderViewmodelDoFPage()
		{
			RenderOpenPopoutToggle("Viewmodel Depth of Field");
			RenderPage("Viewmodel Depth of Field");
		}

		void __stdcall RenderWaterRaisePage()
		{
			RenderOpenPopoutToggle("Water Raise", ReleaseWaterRaiseSimIfActive);
			RenderPage("Water Raise");
		}

		// No safety net needed: the simulate toggles only override this feature's own wave values
		// (no synthetic input). See ARCHITECTURE.md#WeaponDrift.
		void __stdcall RenderWeaponDriftPage()
		{
			RenderOpenPopoutToggle("Weapon Drift");
			RenderPage("Weapon Drift");
		}

		// No safety net needed: the simulate toggles only feed this feature's own build-up/amplitude
		// (no synthetic input). See ARCHITECTURE.md#WetShiver.
		void __stdcall RenderWetShiverPage()
		{
			RenderOpenPopoutToggle("Wet Shiver");
			RenderPage("Wet Shiver");
		}

		void __stdcall OnMenuEvent(F4SEMenuFramework::Events::Type a_type)
		{
			if (a_type == F4SEMenuFramework::Events::kOpenMenu) {
				s_frameworkMenuOpen.store(true, std::memory_order_release);
				ApplyPopoutInputCaptureAll();   // keep every popout nonblocking while the main panel owns input
			} else if (a_type == F4SEMenuFramework::Events::kCloseMenu) {
				s_frameworkMenuOpen.store(false, std::memory_order_release);
				ApplyPopoutInputCaptureAll();   // arm capture on whichever popouts are still open
				// Release holds toggled in-panel, except on the page now shown in the popout (its controls are still visible).
				const auto shownInPopout = [](std::string_view a_page) {
					return s_popoutWindow && s_popoutWindow->IsOpen && s_popoutActiveSection == a_page;
				};
				if (!shownInPopout("ADS Transitions")) ReleaseHoldAimIfActive();
				if (!shownInPopout("Stance Transitions")) ReleaseHoldCrouchIfActive();
				if (!shownInPopout("FOV Smoothing")) ReleaseFovSmoothingHoldAimIfActive();
				if (!shownInPopout("Water Raise")) ReleaseWaterRaiseSimIfActive();
				TunableRegistry::Registry::Get().Save();
			}
		}
	}

	void Install()
	{
		if (!F4SEMenuFramework::IsInstalled()) {
			F4SE::log::info("F4SE Menu Framework not installed - skipping registration");
			return;
		}

		// Deliberately not routed through Translate() — the mod's own brand name stays fixed across
		// languages, same convention as most game/mod UI.
		F4SEMenuFramework::SetSection(Plugin::DisplayName.data());

		// The one shared popout window (see s_popoutWindow). doesWindowPauseGame is false; input capture is managed by
		// ApplyPopoutInputCaptureAll, as in MagnaScopes.
		s_popoutWindow = F4SEMenuFramework::AddWindow(RenderSharedPopout, false);

		F4SEMenuFramework::AddSectionItem(Tr("Adrenaline Jitter"), RenderAdrenalineJitterPage);
		F4SEMenuFramework::AddSectionItem(Tr("ADS Reloading"), RenderReloadADSHoldPage);
		F4SEMenuFramework::AddSectionItem(Tr("ADS Transitions"), RenderADSTransitionsPage);
		F4SEMenuFramework::AddSectionItem(Tr("Animation Speed Modulation"), RenderClipSpeedPage);
		F4SEMenuFramework::AddSectionItem(Tr("Attachment Scaling"), RenderAttachmentScalingPage);
		F4SEMenuFramework::AddSectionItem(Tr("Button-Toggled Lowering"), RenderRelaxedLowerPage);
		F4SEMenuFramework::AddSectionItem(Tr("Combat Flinch"), RenderFlinchPage);
		F4SEMenuFramework::AddSectionItem(Tr("CQB Aiming"), RenderCQBAimingPage);
		F4SEMenuFramework::AddSectionItem(Tr("Crouch-based Lowering"), RenderCrouchLowerPage);
		F4SEMenuFramework::AddSectionItem(Tr("Fatigue Sway"), RenderFatigueOscillatorPage);
		F4SEMenuFramework::AddSectionItem(Tr("Fatigue System"), RenderFatigueSystemPage);
		F4SEMenuFramework::AddSectionItem(Tr("Fidgets"), RenderFidgetsPage);
		F4SEMenuFramework::AddSectionItem(Tr("FOV Smoothing"), RenderFovSmoothingPage);
		F4SEMenuFramework::AddSectionItem(Tr("Instability Layer"), RenderInstabilityLayerPage);
		F4SEMenuFramework::AddSectionItem(Tr("Jump Impulses"), RenderJumpImpulsePage);
		F4SEMenuFramework::AddSectionItem(Tr("Lean Repositioning"), RenderLeanPositioningPage);
		F4SEMenuFramework::AddSectionItem(Tr("Look Inertia"), RenderLookInertiaPage);
		F4SEMenuFramework::AddSectionItem(Tr("Miscellaneous"), RenderMiscPage);
		F4SEMenuFramework::AddSectionItem(Tr("Pitch Leveling"), RenderPitchLevelingPage);
		F4SEMenuFramework::AddSectionItem(Tr("Procedural Recoil"), RenderProcRecoilPage);
		F4SEMenuFramework::AddSectionItem(Tr("Proximity Brace"), RenderProximityBracePage);
		F4SEMenuFramework::AddSectionItem(Tr("Proximity-based Lowering"), RenderProximityLowerPage);
		F4SEMenuFramework::AddSectionItem(Tr("Raise Suppression"), RenderRaiseSuppressionPage);
		F4SEMenuFramework::AddSectionItem(Tr("Shared Settings"), RenderSharedSettingsPage);
		F4SEMenuFramework::AddSectionItem(Tr("Speed-based Lowering"), RenderSpeedLowerPage);
		F4SEMenuFramework::AddSectionItem(Tr("Sprint Speed Modulation"), RenderSprintSpeedModulationPage);
		F4SEMenuFramework::AddSectionItem(Tr("Sprint Transitions"), RenderSprintTransitionPage);
		F4SEMenuFramework::AddSectionItem(Tr("Stance Transitions"), RenderStanceTransitionsPage);
		F4SEMenuFramework::AddSectionItem(Tr("Strafe Roll"), RenderStrafeRollPage);
		F4SEMenuFramework::AddSectionItem(Tr("Viewmodel Depth of Field"), RenderViewmodelDoFPage);
		F4SEMenuFramework::AddSectionItem(Tr("Water Raise"), RenderWaterRaisePage);
		F4SEMenuFramework::AddSectionItem(Tr("Weapon Drift"), RenderWeaponDriftPage);
		F4SEMenuFramework::AddSectionItem(Tr("Wet Shiver"), RenderWetShiverPage);
		F4SEMenuFramework::Events::Register(OnMenuEvent);

		F4SE::log::info("F4SE Menu Framework: registered pages");
	}
}
