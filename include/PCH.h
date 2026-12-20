#pragma once

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/spdlog.h>

#include <nlohmann/json.hpp>

#include <Windows.h>
#undef GetObject  // <Windows.h> macro clashes with CommonLib methods

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <charconv>
#include <fstream>
#include <shared_mutex>
#include <unordered_set>
#include <thread>
#include <filesystem>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace logger = SKSE::log;
using namespace std::literals;
