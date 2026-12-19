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
		statMultiplier = ReadFloat(file, L"Ally", L"fStatMultiplier", statMultiplier);
		maxAllyScale = ReadFloat(file, L"Ally", L"fMaxAllyScale", maxAllyScale);
		allyDuration = ReadFloat(file, L"Ally", L"fDuration", allyDuration);
		allyCooldown = ReadFloat(file, L"Ally", L"fCooldown", allyCooldown);
		logger::info("Config: NPCs={} creatures={} logRecipes={} ally={} statMult={} maxAllyScale={} allyDuration={}s cooldown={}s",
			captureNPCs, captureCreatures, logRecipes, enableAlly, statMultiplier, maxAllyScale, allyDuration, allyCooldown);
		logger::info("Config: projection key={} duration={}s distance={} shader={}|{:06X}", projectionKey, projectionDuration,
			projectionDistance, projectionShader.plugin, projectionShader.localID);
	}
}
