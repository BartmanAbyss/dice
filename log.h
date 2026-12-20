#pragma once

#include <format>      // C++20 std::format
#include <string>
#include <vector>
#include <mutex>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h> // OutputDebugStringA
#endif

extern std::vector<std::string> log_lines;  // Your global log
extern std::mutex log_mutex;
inline size_t log_max_lines = 1000; // older lines are dropped

template<typename... Args>
void log_print(std::format_string<Args...> fmt, Args&&... args) {
	std::string msg = std::format(fmt, std::forward<Args>(args)...);
#ifdef _WIN32
	OutputDebugStringA((msg + "\r\n").c_str());
#endif
	std::lock_guard<std::mutex> lock(log_mutex);
	log_lines.push_back(std::move(msg));
	if(log_lines.size() > log_max_lines) {
		log_lines.erase(log_lines.begin());
	}
}