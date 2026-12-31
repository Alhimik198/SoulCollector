#include "PCH.h"
#include "Bestiary.h"
#include "Lang.h"

namespace SoulCollector
{
	Bestiary& Bestiary::Get()
	{
		static Bestiary b;
		return b;
	}

	void Bestiary::Record(const SoulRecipe& a_recipe)
	{
		if (a_recipe.name.empty()) {
			return;
		}
		bool isNew = false;
		std::vector<NewEntryListener> listeners;
		{
			std::lock_guard lock(mutex_);
			auto [it, inserted] = entries_.try_emplace(a_recipe.name);
			auto& e = it->second;
			if (inserted) {
				e.key = a_recipe.name;
				e.sample = a_recipe;
				e.firstDay = a_recipe.gameDaysPassed;
				e.order = nextOrder_++;
				isNew = true;
				listeners = listeners_;
			}
			++e.count;
			e.lastDay = a_recipe.gameDaysPassed;
		}
		++revision_;
		if (isNew) {
			logger::info("Bestiary: new entry '{}' ({})", a_recipe.name, a_recipe.category);
			const auto key = a_recipe.name;
			SKSE::GetTaskInterface()->AddTask([key, listeners]() {
				RE::SendHUDMessage::ShowHUDMessage(std::format("{}: {}", Lang::T("New bestiary entry"), key).c_str());
				for (const auto& fn : listeners) {
					fn(key);
				}
			});
		}
	}

	std::vector<BestiaryEntry> Bestiary::Snapshot() const
	{
		std::vector<BestiaryEntry> out;
		{
			std::lock_guard lock(mutex_);
			out.reserve(entries_.size());
			for (const auto& [k, e] : entries_) {
				out.push_back(e);
			}
		}
		std::ranges::sort(out, {}, &BestiaryEntry::order);
		return out;
	}

	std::optional<BestiaryEntry> Bestiary::Find(const std::string& a_key) const
	{
		std::lock_guard lock(mutex_);
		auto it = entries_.find(a_key);
		return it != entries_.end() ? std::optional(it->second) : std::nullopt;
	}

	std::size_t Bestiary::Count() const
	{
		std::lock_guard lock(mutex_);
		return entries_.size();
	}

	bool Bestiary::InCollection(const BestiaryEntry& a_entry, std::string_view a_collection)
	{
		if (a_collection == "unique") {
			return a_entry.sample.unique;
		}
		return a_entry.sample.category == a_collection;
	}

	void Bestiary::AddListener(NewEntryListener a_fn)
	{
		std::lock_guard lock(mutex_);
		listeners_.push_back(std::move(a_fn));
	}

	void Bestiary::OnSave(SKSE::SerializationInterface* a_intfc)
	{
		nlohmann::json j = nlohmann::json::array();
		{
			std::lock_guard lock(mutex_);
			for (const auto& [k, e] : entries_) {
				j.push_back({ { "key", e.key }, { "count", e.count }, { "first", e.firstDay }, { "last", e.lastDay },
					{ "order", e.order }, { "sample", e.sample.ToJson() } });
			}
		}
		const auto text = j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
		const auto size = static_cast<std::uint32_t>(text.size());
		if (!a_intfc->OpenRecord(kRecordType, kRecordVersion) || !a_intfc->WriteRecordData(size) ||
			!a_intfc->WriteRecordData(text.data(), size)) {
			logger::error("Failed to write the bestiary to the co-save");
		}
	}

	void Bestiary::OnLoad(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version)
	{
		if (a_version != kRecordVersion) {
			logger::warn("Unknown bestiary record version {}", a_version);
			return;
		}
		std::uint32_t size = 0;
		if (!a_intfc->ReadRecordData(size)) {
			return;
		}
		std::string text(size, '\0');
		if (a_intfc->ReadRecordData(text.data(), size) != size) {
			logger::error("Bestiary record is truncated");
			return;
		}
		nlohmann::json j;
		try {
			j = nlohmann::json::parse(text);
		} catch (const std::exception& e) {
			logger::error("Bestiary record is damaged: {}", e.what());
			return;
		}
		std::lock_guard lock(mutex_);
		entries_.clear();
		nextOrder_ = 0;
		if (!j.is_array()) {
			return;
		}
		for (const auto& item : j) {
			try {
				BestiaryEntry e;
				e.key = item.at("key").get<std::string>();
				e.count = item.value("count", 1u);
				e.firstDay = item.value("first", 0.0f);
				e.lastDay = item.value("last", 0.0f);
				e.order = item.value("order", 0u);
				e.sample = SoulRecipe::FromJson(item.at("sample"));
				nextOrder_ = std::max(nextOrder_, e.order + 1);
				entries_[e.key] = std::move(e);
			} catch (const std::exception& ex) {
				logger::error("Bestiary entry skipped: {}", ex.what());
			}
		}
		++revision_;
		logger::info("Bestiary: {} entries loaded", entries_.size());
	}

	void Bestiary::OnRevert()
	{
		std::lock_guard lock(mutex_);
		entries_.clear();
		nextOrder_ = 0;
		++revision_;
	}
}
