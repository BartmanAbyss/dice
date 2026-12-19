#include "processors.h"

// Separate from pipeline.cpp, because windows.h doesn't get along with the headers of phoenix
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <thread>

// The stages exchange signals all the time. That's only fast between cores with a common cache: with the threads in
// different parts of a Ryzen, or two on the same core, most of the advantage is lost. Windows doesn't care about that.
std::vector<unsigned long> find_processors()
{
	std::vector<unsigned long> result;
#ifdef _WIN32
	ULONG size = 0;
	GetSystemCpuSetInformation(nullptr, 0, &size, GetCurrentProcess(), 0);
	std::vector<uint8_t> buffer(size);
	if(!size || !GetSystemCpuSetInformation((SYSTEM_CPU_SET_INFORMATION*)buffer.data(), size, &size, GetCurrentProcess(), 0))
		return result;

	std::vector<decltype(SYSTEM_CPU_SET_INFORMATION::CpuSet)> processors;
	for(ULONG offset = 0; offset < size;)
	{
		const auto* info = (const SYSTEM_CPU_SET_INFORMATION*)(buffer.data() + offset);
		if(info->Type == CpuSetInformation) processors.push_back(info->CpuSet);
		offset += info->Size;
	}

	// Only the fast cores, if there are different ones
	BYTE fastest = 0;
	for(const auto& p : processors) fastest = std::max(fastest, p.EfficiencyClass);
	std::erase_if(processors, [&](const auto& p) { return p.EfficiencyClass < fastest; });

	// Stay where we are, if that's one of them
	std::map<std::pair<WORD, BYTE>, std::set<BYTE>> caches; // cores of each cache
	for(const auto& p : processors) caches[{ p.Group, p.LastLevelCacheIndex }].insert(p.CoreIndex);
	if(caches.empty()) return result;
	auto best = std::max_element(caches.begin(), caches.end(), [](const auto& a, const auto& b) { return a.second.size() < b.second.size(); })->first;
	PROCESSOR_NUMBER current;
	GetCurrentProcessorNumberEx(&current);
	for(const auto& p : processors)
		if(p.Group == current.Group && p.LogicalProcessorIndex == current.Number && caches[{ p.Group, p.LastLevelCacheIndex }].size() == caches[best].size())
			best = { p.Group, p.LastLevelCacheIndex };

	std::set<BYTE> cores;
	for(const auto& p : processors)
		if(std::pair(p.Group, p.LastLevelCacheIndex) == best && cores.insert(p.CoreIndex).second)
			result.push_back(p.Id);
#else
	result.resize(std::thread::hardware_concurrency());
#endif
	return result;
}

void use_processors(const std::vector<unsigned long>& processors)
{
#ifdef _WIN32
	SetThreadSelectedCpuSets(GetCurrentThread(), processors.data(), (ULONG)processors.size());
#endif
}
