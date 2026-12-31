#include "PCH.h"
#include "Config.h"

namespace SoulCollector
{
	namespace
	{
		std::filesystem::path IniPath()
		{
			// Next to the DLL, so MO2's virtual folder resolves it.
			wchar_t buf[MAX_PATH]{};
			HMODULE self = nullptr;
			GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCWSTR>(&IniPath), &self);
			GetModuleFileNameW(self, buf, MAX_PATH);
			return std::filesystem::path(buf).parent_path() / L"SoulCollector.ini";
		}

		bool ReadBool(const std::wstring& a_file, const wchar_t* a_sec, const wchar_t* a_key, bool a_def)
		{
			return GetPrivateProfileIntW(a_sec, a_key, a_def ? 1 : 0, a_file.c_str()) != 0;
		}

		float ReadFloat(const std::wstring& a_file, const wchar_t* a_sec, const wchar_t* a_key, float a_def)
		{
			wchar_t buf[64]{};
			GetPrivateProfileStringW(a_sec, a_key, L"", buf, 64, a_file.c_str());
			if (!buf[0]) {
				return a_def;
			}
			try {
				return std::stof(buf);
			} catch (...) {
				return a_def;
			}
		}
	}

	namespace
	{
		void WriteValue(const std::wstring& a_file, const wchar_t* a_sec, const wchar_t* a_key, const std::string& a_value)
		{
			const int    len = MultiByteToWideChar(CP_UTF8, 0, a_value.c_str(), -1, nullptr, 0);
			std::wstring w(static_cast<std::size_t>(std::max(len, 1)), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, a_value.c_str(), -1, w.data(), len);
			WritePrivateProfileStringW(a_sec, a_key, w.c_str(), a_file.c_str());
		}
	}

	void Config::Save() const
	{
		const auto file = IniPath().wstring();
		WriteValue(file, L"Projection", L"iHotkey", std::to_string(projectionKey));
		WriteValue(file, L"Bestiary", L"iBestiaryKey", std::to_string(bestiaryKey));
		WriteValue(file, L"Bestiary", L"iOrderKey", std::to_string(orderKey));
		WriteValue(file, L"Bestiary", L"iDismissKey", std::to_string(dismissKey));
		WriteValue(file, L"Bestiary", L"iMaxExhibits", std::to_string(maxExhibits));
		WriteValue(file, L"Bestiary", L"sLanguage", language);
		WriteValue(file, L"Bestiary", L"sWindow", windowMode);
		WriteValue(file, L"Bestiary", L"fUIScale", std::format("{:g}", uiScale));
		WriteValue(file, L"Bestiary", L"iMaxHall", std::to_string(maxHall));
		WriteValue(file, L"Ally", L"bEnableAlly", enableAlly ? "1" : "0");
		WriteValue(file, L"Ally", L"bDropCalls", dropCalls ? "1" : "0");
		WriteValue(file, L"Ally", L"fDuration", std::format("{:g}", allyDuration));
		WriteValue(file, L"Ally", L"sUpkeep", allyUpkeep);
		WriteValue(file, L"Ally", L"fMagickaPerSecond", std::format("{:g}", allyMagickaPerSecond));
	}

	Config& Config::Get()
	{
		static Config cfg;
		return cfg;
	}

	void Config::Load()
	{
		const auto file = IniPath().wstring();
		captureNPCs = ReadBool(file, L"General", L"bCaptureNPCs", captureNPCs);
		captureCreatures = ReadBool(file, L"General", L"bCaptureCreatures", captureCreatures);
		logRecipes = ReadBool(file, L"General", L"bLogRecipes", logRecipes);
		logMotion = ReadBool(file, L"General", L"bLogMotion", logMotion);
		{
			wchar_t buf[256]{};
			GetPrivateProfileStringW(L"General", L"sGemNameFormat", L"", buf, 256, file.c_str());
			if (buf[0]) {
				const int len = WideCharToMultiByte(CP_UTF8, 0, buf, -1, nullptr, 0, nullptr, nullptr);
				std::string utf8(static_cast<std::size_t>(len > 0 ? len - 1 : 0), '\0');
				WideCharToMultiByte(CP_UTF8, 0, buf, -1, utf8.data(), len, nullptr, nullptr);
				gemNameFormat = utf8;
			}
		}
		projectionKey = static_cast<std::uint32_t>(GetPrivateProfileIntW(L"Projection", L"iHotkey", static_cast<int>(projectionKey), file.c_str()));
		projectionDuration = ReadFloat(file, L"Projection", L"fDuration", projectionDuration);
		projectionDistance = ReadFloat(file, L"Projection", L"fDistance", projectionDistance);
		{
			wchar_t buf[256]{};
			GetPrivateProfileStringW(L"Projection", L"sShader", L"", buf, 256, file.c_str());
			std::wstring w(buf);
			if (auto bar = w.rfind(L'|'); bar != std::wstring::npos) {
				const std::wstring plugin = w.substr(0, bar);
				const int len = WideCharToMultiByte(CP_UTF8, 0, plugin.c_str(), static_cast<int>(plugin.size()), nullptr, 0, nullptr, nullptr);
				projectionShader.plugin.assign(static_cast<std::size_t>(std::max(len, 0)), '\0');
				WideCharToMultiByte(CP_UTF8, 0, plugin.c_str(), static_cast<int>(plugin.size()), projectionShader.plugin.data(), len, nullptr, nullptr);
				projectionShader.localID = static_cast<std::uint32_t>(std::wcstoul(w.c_str() + bar + 1, nullptr, 16));
			}
		}
		enableAlly = ReadBool(file, L"Ally", L"bEnableAlly", enableAlly);
		dropCalls = ReadBool(file, L"Ally", L"bDropCalls", dropCalls);
		statMultiplier = ReadFloat(file, L"Ally", L"fStatMultiplier", statMultiplier);
		maxAllyScale = ReadFloat(file, L"Ally", L"fMaxAllyScale", maxAllyScale);
		allyDuration = std::max(0.0f, ReadFloat(file, L"Ally", L"fDuration", allyDuration));
		bestiaryKey = static_cast<std::uint32_t>(GetPrivateProfileIntW(L"Bestiary", L"iBestiaryKey", static_cast<int>(bestiaryKey), file.c_str()));
		orderKey = static_cast<std::uint32_t>(GetPrivateProfileIntW(L"Bestiary", L"iOrderKey", static_cast<int>(orderKey), file.c_str()));
		dismissKey = static_cast<std::uint32_t>(GetPrivateProfileIntW(L"Bestiary", L"iDismissKey", static_cast<int>(dismissKey), file.c_str()));
		maxExhibits = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Bestiary", L"iMaxExhibits", maxExhibits, file.c_str())), 1, 50);
		maxHall = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Bestiary", L"iMaxHall", maxHall, file.c_str())), 1, 500);
		{
			wchar_t buf[32]{};
			GetPrivateProfileStringW(L"Bestiary", L"sWindow", L"own", buf, 32, file.c_str());
			windowMode = std::wstring_view(buf) == L"framework" ? "framework" : "own";
		}
		{
			wchar_t buf[32]{};
			GetPrivateProfileStringW(L"Ally", L"sUpkeep", L"link", buf, 32, file.c_str());
			allyUpkeep = std::wstring_view(buf) == L"magicka" ? "magicka" : "link";
		}
		allyMagickaPerSecond = std::max(0.0f, ReadFloat(file, L"Ally", L"fMagickaPerSecond", allyMagickaPerSecond));
		exhibitRadius = ReadFloat(file, L"Bestiary", L"fExhibitRadius", exhibitRadius);
		uiScale = std::clamp(ReadFloat(file, L"Bestiary", L"fUIScale", uiScale), 0.5f, 3.0f);
		{
			wchar_t buf[16]{};
			GetPrivateProfileStringW(L"Bestiary", L"sLanguage", L"en", buf, 16, file.c_str());
			language.clear();
			for (const wchar_t* c = buf; *c; ++c) {
				language.push_back(static_cast<char>(*c));
			}
		}
		logger::info("Config: NPCs={} creatures={} logRecipes={} ally={} statMult={} maxAllyScale={} allyDuration={}s cooldown={}s",
			captureNPCs, captureCreatures, logRecipes, enableAlly, statMultiplier, maxAllyScale, allyDuration, allyCooldown);
		logger::info("Config: throwing a gem calls its ally={}", dropCalls);
		logger::info("Config: bestiary key={} order key={} dismiss key={} max exhibits={} language={}", bestiaryKey, orderKey,
			dismissKey, maxExhibits, language);
		logger::info("Config: projection key={} duration={}s distance={} shader={}|{:06X}", projectionKey, projectionDuration,
			projectionDistance, projectionShader.plugin, projectionShader.localID);
	}
}
