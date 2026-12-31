#pragma once

namespace SoulCollector
{
	// Our co-save records are a 32-bit size and that many bytes of JSON. A damaged file may hold any size at all, so it is
	// believed only as far as the record SKSE announced (a_length) goes.
	inline std::optional<nlohmann::json> ReadRecord(SKSE::SerializationInterface* a_intfc, std::uint32_t a_length, const char* a_what)
	{
		std::uint32_t size = 0;
		if (a_length < sizeof(size) || !a_intfc->ReadRecordData(size) || size > a_length - sizeof(size)) {
			logger::error("The {} in the co-save are damaged (record of {} bytes, {} announced), skipped", a_what, a_length, size);
			return std::nullopt;
		}
		std::string text(size, '\0');
		if (a_intfc->ReadRecordData(text.data(), size) != size) {
			logger::error("The {} in the co-save are cut short, skipped", a_what);
			return std::nullopt;
		}
		try {
			return nlohmann::json::parse(text);
		} catch (const std::exception& e) {
			logger::error("The {} in the co-save are damaged, skipped: {}", a_what, e.what());
			return std::nullopt;
		}
	}
}
