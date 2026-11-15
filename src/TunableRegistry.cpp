#include "pch.h"
#include "TunableRegistry.h"
#include "Plugin.h"

#include <SimpleIni.h>

#include <Windows.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace TunableRegistry
{
	namespace
	{
		// Resolves this DLL's own module from the address of a local static, so the INI path is right regardless of
		// load order or the process CWD (MO2 launches elsewhere).
		std::filesystem::path IniPath()
		{
			static int anchor = 0;
			HMODULE mod{};
			::GetModuleHandleExA(
				GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCSTR>(&anchor), &mod);
			char buf[MAX_PATH]{};
			::GetModuleFileNameA(mod, buf, MAX_PATH);
			return std::filesystem::path(buf).replace_filename(
				std::string(Plugin::Name) + ".ini");
		}
	}

	Registry& Registry::Get()
	{
		static Registry instance;
		return instance;
	}

	void Registry::SetPageStatus(std::string_view a_section, Severity a_severity, std::string a_text)
	{
		for (auto& entry : m_pageStatus) {
			if (entry.section == a_section) {
				entry.notice = Notice{ a_severity, std::move(a_text) };
				return;
			}
		}
		m_pageStatus.push_back(PageStatusEntry{ a_section, Notice{ a_severity, std::move(a_text) } });
	}

	std::optional<Notice> Registry::GetPageStatus(std::string_view a_section) const
	{
		for (const auto& entry : m_pageStatus) {
			if (entry.section == a_section) {
				return entry.notice;
			}
		}
		return std::nullopt;
	}

	void Registry::Load()
	{
		CSimpleIniA ini;
		ini.SetUnicode();
		if (ini.LoadFile(IniPath().c_str()) < 0) {
			return;   // no saved file yet — every entry keeps its GAHTunable default
		}

		for (auto& entry : m_entries) {
			if (entry.transient) {
				continue;   // simulate/debug toggle — always stays at its GAHTunable default
			}
			const char* raw = ini.GetValue(
				std::string(entry.section).c_str(), std::string(entry.key).c_str(), nullptr);
			if (!raw) {
				continue;
			}
			switch (entry.kind) {
			case Kind::kBool:
			case Kind::kSwitch:
				entry.setNumeric(std::strcmp(raw, "1") == 0 ? 1.0f : 0.0f);
				break;
			case Kind::kFloat:
				entry.setNumeric(std::strtof(raw, nullptr));
				break;
			case Kind::kInt:
			case Kind::kKey:
			case Kind::kModifier:
				entry.setNumeric(static_cast<float>(std::strtol(raw, nullptr, 10)));
				break;
			}
		}
	}

	void Registry::Save() const
	{
		CSimpleIniA ini;
		ini.SetUnicode();
		ini.LoadFile(IniPath().c_str());   // preserve any sections/keys this session didn't touch

		for (const auto& entry : m_entries) {
			if (entry.transient) {
				continue;   // never written — see Load()
			}
			std::string value;
			switch (entry.kind) {
			case Kind::kBool:
			case Kind::kSwitch:
				value = entry.getNumeric() != 0.0f ? "1" : "0";
				break;
			case Kind::kFloat:
				value = std::to_string(entry.getNumeric());
				break;
			case Kind::kInt:
			case Kind::kKey:
			case Kind::kModifier:
				value = std::to_string(static_cast<int>(entry.getNumeric()));
				break;
			}
			ini.SetValue(std::string(entry.section).c_str(), std::string(entry.key).c_str(), value.c_str());
		}

		ini.SaveFile(IniPath().c_str());
	}
}
