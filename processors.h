#pragma once

#include <vector>

// IDs of processors that share a cache, only one per core
std::vector<unsigned long> find_processors();

// Only run the current thread on these, or on all if there are none
void use_processors(const std::vector<unsigned long>& processors);
