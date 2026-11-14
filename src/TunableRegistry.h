#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// TunableRegistry: self-registering tunable objects, walked by the menu adapter and persisted as one INI.
// See ARCHITECTURE.md#TunableRegistry.

namespace TunableRegistry
{
	enum class Kind { kBool, kFloat, kInt, kKey, kModifier, kAction, kSwitch };

	// kKey values: 0-0xFE are keyboard VK codes, kMouseButtonCodeBase + n (0-4) are mouse buttons, -1 = unbound.
	inline constexpr int kMouseButtonCodeBase = 256;

	// kModifier values: -1 (None) or the left-side VK of a Shift/Ctrl/Alt pair (the right side is one past it).
	inline constexpr int kModifierNone = -1;
	inline constexpr int kModifierShiftVk = 160; // VK_LSHIFT
	inline constexpr int kModifierCtrlVk = 162;  // VK_LCONTROL
	inline constexpr int kModifierAltVk = 164;   // VK_LMENU

	enum class Severity { kInfo, kSuccess, kWarning, kError };

	struct Notice
	{
		Severity severity = Severity::kInfo;
		std::string text;
	};

	struct Entry
	{
		std::string_view section;
		std::string_view group;
		std::string_view key;
		std::string_view label;
		std::string_view description;
		Kind kind;
		float minValue = 0.0f;
		float maxValue = 1.0f;
		float defaultNumeric = 0.0f;
		bool transient = false;        // simulate toggles and actions: never loaded or saved
		bool inlineWithPrevious = false;

		std::function<float()> getNumeric;
		std::function<void(float)> setNumeric;
		std::function<std::optional<Notice>()> getNotice;
		std::function<bool()> isEnabled;
		std::function<void()> invoke;
		std::string_view pairedModifierKey;     // kKey only: sibling kModifier captured in the same button, with no row of its own
		float arrowAngleDeg = -1.0f;            // kAction only: >= 0 draws an arrow button, degrees clockwise from up
		int gridColumnsToSkip = 0;              // inline arrow buttons: empty columns to leave before this one
		std::string_view pairedFloatKey;        // kFloat only: sibling drawn in the same row as a Left/Right pair
		std::string_view switchLabelOff;
		std::string_view switchLabelOn;
		float step = 0.0f;
		std::string_view descriptionWhenDisabled;
	};

	struct PageStatusEntry
	{
		std::string_view section;
		Notice notice;
	};

	struct GroupNoteEntry
	{
		std::string_view section;
		std::string_view group;
		Notice notice;
	};

	class Registry
	{
	public:
		static Registry& Get();

		void Add(Entry entry) { m_entries.push_back(std::move(entry)); }
		const std::vector<Entry>& All() const { return m_entries; }

		void AddGroupNote(std::string_view a_section, std::string_view a_group, Severity a_severity, std::string a_text)
		{
			m_groupNotes.push_back(GroupNoteEntry{ a_section, a_group, Notice{ a_severity, std::move(a_text) } });
		}
		std::optional<Notice> GetGroupNote(std::string_view a_section, std::string_view a_group) const
		{
			for (const auto& n : m_groupNotes) {
				if (n.section == a_section && n.group == a_group) {
					return n.notice;
				}
			}
			return std::nullopt;
		}

		const Entry* Find(std::string_view a_section, std::string_view a_key) const
		{
			for (const auto& e : m_entries) {
				if (e.section == a_section && e.key == a_key) {
					return &e;
				}
			}
			return nullptr;
		}

		// Page-level banner (e.g. "AdrenalineRedone.esp not found"); call from a feature's Install().
		void SetPageStatus(std::string_view a_section, Severity a_severity, std::string a_text);
		std::optional<Notice> GetPageStatus(std::string_view a_section) const;

		void Load();
		void Save() const;

	private:
		std::vector<Entry> m_entries;
		std::vector<PageStatusEntry> m_pageStatus;
		std::vector<GroupNoteEntry> m_groupNotes;
	};

	template <typename T>
	class GAHTunable;

	template <typename T>
	struct TunableSpec
	{
		std::string_view section;
		std::string_view group;
		std::string_view key;
		std::string_view label;
		std::string_view description;
		T defaultValue{};
		// min/max are the slider's display range only; hardMin/hardMax are the real clamp, applied in setNumeric.
		// Set the hard bounds only where an extreme value gives NaN/Inf downstream. See ARCHITECTURE.md#TunableRegistry.
		T min{};
		T max{};
		T hardMin = (std::numeric_limits<T>::lowest)();
		T hardMax = (std::numeric_limits<T>::max)(); // parens guard against Windows.h's max() macro
		bool isKey = false;
		bool isModifier = false;
		std::string_view pairedModifierKey;
		bool isSwitch = false;
		std::string_view switchLabelOff;
		std::string_view switchLabelOn;
		bool transient = false;
		std::function<void(GAHTunable<T>&)> onChanged;
		std::function<bool()> isEnabled;
		bool inlineWithPrevious = false;
		std::string_view pairedFloatKey;
		float step = 0.0f;        // must be written last in a designated initializer
	};

	template <typename T>
	class GAHTunable
	{
	public:
		explicit GAHTunable(TunableSpec<T> a_spec) :
			value(a_spec.defaultValue), m_hardMin(a_spec.hardMin), m_hardMax(a_spec.hardMax),
			m_onChanged(std::move(a_spec.onChanged))
		{
			Registry::Get().Add(Entry{
				a_spec.section, a_spec.group, a_spec.key, a_spec.label, a_spec.description,
				KindOf(a_spec.isKey, a_spec.isModifier, a_spec.isSwitch),
				static_cast<float>(a_spec.min), static_cast<float>(a_spec.max),
				static_cast<float>(a_spec.defaultValue), a_spec.transient, a_spec.inlineWithPrevious,
				[this] { return static_cast<float>(value); },
				[this](float v) {
					if constexpr (!std::is_same_v<T, bool>) {
						// std::clamp passes NaN through, so a typed "nan" would skip the clamp.
						if (std::isnan(v)) {
							v = static_cast<float>(m_hardMin);
						} else {
							v = std::clamp(v, static_cast<float>(m_hardMin), static_cast<float>(m_hardMax));
						}
					}
					value = static_cast<T>(v);
					if (m_onChanged) {
						m_onChanged(*this);
					}
				},
				[this] { return m_notice; },
				std::move(a_spec.isEnabled),
				nullptr,
				a_spec.pairedModifierKey,
				-1.0f, 0,
				a_spec.pairedFloatKey,
				a_spec.switchLabelOff,
				a_spec.switchLabelOn,
					a_spec.step,
			});
		}

		T value;

		operator T() const { return value; }

		void SetNotice(Severity a_severity, std::string a_text) { m_notice = Notice{ a_severity, std::move(a_text) }; }
		void ClearNotice() { m_notice.reset(); }

	private:
		static constexpr Kind KindOf(bool a_isKey, bool a_isModifier, bool a_isSwitch)
		{
			if constexpr (std::is_same_v<T, bool>) return a_isSwitch ? Kind::kSwitch : Kind::kBool;
			if constexpr (std::is_same_v<T, int>) {
				if (a_isKey) return Kind::kKey;
				if (a_isModifier) return Kind::kModifier;
				return Kind::kInt;
			}
			return Kind::kFloat;
		}

		T m_hardMin{};
		T m_hardMax{};
		std::function<void(GAHTunable&)> m_onChanged;
		std::optional<Notice> m_notice;
	};

	// A second menu row for a tunable on another page: one shared value, saved once by the source, which must be
	// registered first (include its header). See ARCHITECTURE.md#TunableRegistry.
	struct MirrorSpec
	{
		std::string_view section;
		std::string_view group;
		std::string_view key;
		std::string_view sourceSection;
		std::string_view sourceKey;
		bool inlineWithPrevious = false;
	};

	class GAHTunableMirror
	{
	public:
		explicit GAHTunableMirror(const MirrorSpec& a_spec)
		{
			const Entry* src = Registry::Get().Find(a_spec.sourceSection, a_spec.sourceKey);
			if (!src) {
				return;
			}
			Entry e = *src;  // copy first: Add() may reallocate
			e.section = a_spec.section;
			e.group = a_spec.group;
			e.key = a_spec.key;
			e.transient = true;
			e.inlineWithPrevious = a_spec.inlineWithPrevious;
			Registry::Get().Add(std::move(e));
		}
	};

	struct GroupNoteSpec
	{
		std::string_view section;
		std::string_view group;
		std::string_view text;
		Severity severity = Severity::kInfo;
	};

	class GAHGroupNote
	{
	public:
		explicit GAHGroupNote(const GroupNoteSpec& a_spec)
		{
			Registry::Get().AddGroupNote(a_spec.section, a_spec.group, a_spec.severity, std::string(a_spec.text));
		}
	};

	struct ActionSpec
	{
		std::string_view section;
		std::string_view group;
		std::string_view key;
		std::string_view label;
		std::string_view description;
		std::function<void()> invoke;
		std::function<bool()> isEnabled;
		bool inlineWithPrevious = false;
		float arrowAngleDeg = -1.0f;
		int gridColumnsToSkip = 0;
		std::string_view descriptionWhenDisabled;  // must be written last in a designated initializer
	};

	class GAHActionButton
	{
	public:
		explicit GAHActionButton(ActionSpec a_spec)
		{
			Registry::Get().Add(Entry{
				a_spec.section, a_spec.group, a_spec.key, a_spec.label, a_spec.description,
				Kind::kAction, 0.0f, 0.0f, 0.0f, /*transient=*/true, a_spec.inlineWithPrevious,
				nullptr, nullptr,
				[this] { return m_notice; },
				std::move(a_spec.isEnabled), std::move(a_spec.invoke),
				std::string_view{},
				a_spec.arrowAngleDeg,
				a_spec.gridColumnsToSkip,
				std::string_view{}, std::string_view{}, std::string_view{}, 0.0f,
				a_spec.descriptionWhenDisabled,
			});
		}

		void SetNotice(Severity a_severity, std::string a_text) { m_notice = Notice{ a_severity, std::move(a_text) }; }
		void ClearNotice() { m_notice.reset(); }

	private:
		std::optional<Notice> m_notice;
	};
}
