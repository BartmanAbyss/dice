#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "circuit.h"

// Run a circuit without UI and dump what it produced, for automated debugging.
//   dice <game> -headless <ms> [-screenshot file.bmp [-interval <ms>]] [-vcd file.vcd] [-log file.txt] [-probe chip,pin]... [-key from-to:name]...
//     [-frames file.csv] [-connect chip,pin=chip,pin]... [-defaults] [-threads n] [-wav file.wav] [-scores file.txt]
struct HeadlessOptions {
	double run_ms = 0;        // emulated time to run; 0 = headless mode disabled
	std::string screenshot;   // last completed frame, as BMP
	double interval_ms = 0;   // also write file_<ms>.bmp every interval
	std::string vcd;          // all debug traces, including probes
	std::string log;          // everything from log_print
	std::string wav;          // sound
	std::string frames;       // CSV file with the emulated time of each frame and how long it took, plus the probes
	std::vector<DebugNet> probes;
	std::vector<ConnectionOverride> connections; // inputs to connect to something else
	int threads = 0;          // use fewer threads than possible
	std::string scores;       // file for the high scores, otherwise they are neither loaded nor saved
	bool defaults = false;    // ignore the configuration files of the user

	struct Key { double from_ms, to_ms; unsigned scancode; };
	std::vector<Key> keys;    // keyboard keys held down for a while, what they do depends on settings.cfg

	bool enabled() const { return run_ms > 0; }

	// Consumes argv[i] (and its value) if it is a headless option
	bool parse(int argc, char** argv, int& i);
};

// expects the GL context to be current, returns process exit code
int run_headless(const HeadlessOptions& options, Circuit& circuit, Video& video, int width, int height);
