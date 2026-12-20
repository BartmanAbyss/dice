#include <nall/platform.hpp> // must come before windows.h

#include "headless.h"
#include "log.h"

#include <SDL3/SDL.h>
#include "GL/glew.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

bool HeadlessOptions::parse(int argc, char** argv, int& i) {
	auto value = [&](const char* option) -> const char* {
		if(strcmp(argv[i], option) != 0 || i + 1 >= argc) return nullptr;
		return argv[++i];
	};

	if(auto v = value("-headless")) { run_ms = atof(v); return true; }
	if(auto v = value("-screenshot")) { screenshot = v; return true; }
	if(auto v = value("-interval")) { interval_ms = atof(v); return true; }
	if(auto v = value("-vcd")) { vcd = v; return true; }
	if(auto v = value("-log")) { log = v; return true; }
	if(strcmp(argv[i], "-defaults") == 0) { defaults = true; return true; }
	if(auto v = value("-frames")) { frames = v; return true; }
	if(auto v = value("-wav")) { wav = v; return true; }
	if(auto v = value("-scores")) { scores = v; return true; }
	if(auto v = value("-threads")) { threads = atoi(v); return true; }

	auto parse_signal = [](const std::string& name) -> DebugNet {
		auto comma = name.rfind(',');
		if(comma == std::string::npos)
			return { .name = name, .chip = name, .pin = 0 }; // net
		return { .name = name, .chip = name.substr(0, comma), .pin = (uint8_t)atoi(name.c_str() + comma + 1) };
	};
	if(auto v = value("-probe")) {
		probes.push_back(parse_signal(v));
		return true;
	}
	if(auto v = value("-connect")) {
		const std::string text = v;
		const auto equals = text.find('=');
		const auto input = parse_signal(text.substr(0, equals));
		auto source = parse_signal(equals == std::string::npos ? "" : text.substr(equals + 1));
		if(source.chip == "VCC" || source.chip == "GND") source = { .chip = "_" + source.chip, .pin = 1 };
		if(input.pin == 0 || source.chip.empty())
			log_print("ERROR: can't understand -connect {}, expected e.g. B77.IC14,13=VCC", v);
		else
			connections.push_back({ input.chip, input.pin, source.chip, source.pin });
		return true;
	}
	if(auto v = value("-key")) {
		Key key = {};
		int length = 0;
		if(sscanf(v, "%lf-%lf:%n", &key.from_ms, &key.to_ms, &length) == 2 && length > 0)
			key.scancode = SDL_GetScancodeFromName(v + length);
		if(key.scancode == SDL_SCANCODE_UNKNOWN)
			log_print("ERROR: can't understand -key {}, expected e.g. 7000-7200:5 or \"9000-9500:Left Ctrl\"", v);
		else
			keys.push_back(key);
		return true;
	}
	return false;
}

static bool write_screenshot(const std::string& filename, uint32_t texture, int width, int height) {
	std::vector<uint32_t> pixels(width * height);
	glBindTexture(GL_TEXTURE_2D, texture);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());

	// OpenGL is bottom-up
	for(int y = 0; y < height / 2; y++)
		std::swap_ranges(pixels.begin() + y * width, pixels.begin() + (y + 1) * width, pixels.begin() + (height - 1 - y) * width);

	auto surface = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBX32, pixels.data(), width * 4);
	bool ok = surface && SDL_SaveBMP(surface, filename.c_str());
	SDL_DestroySurface(surface);
	return ok;
}

static bool write_vcd(const std::string& filename, const Circuit& circuit) {
	struct Signal { const std::vector<DebugEvent>* events; std::string id; };
	struct Change { uint64_t time; uint32_t signal; uint32_t value; };
	std::vector<Signal> signals;
	std::vector<Change> changes;

	FILE* file = fopen(filename.c_str(), "w");
	if(!file) return false;

	fprintf(file, "$version dice $end\n$timescale 1ps $end\n$scope module dice $end\n");
	for(const auto& trace : circuit.debug_traces) {
		// for buses, events[0] is the combined value and events[1..] are the bits, MSB first
		const size_t bits = trace->events.size() > 1 ? trace->events.size() - 1 : 1;
		for(size_t b = 0; b < bits; b++) {
			std::string id;
			for(size_t n = signals.size() + 1; n; n /= 94) id += char('!' + n % 94);
			std::string name = trace->name;
			std::replace(name.begin(), name.end(), ' ', '_');
			if(bits > 1) name += std::format("[{}]", bits - 1 - b);
			fprintf(file, "$var wire 1 %s %s $end\n", id.c_str(), name.c_str());

			const auto& events = trace->events[bits > 1 ? b + 1 : 0].events;
			for(const auto& e : events) changes.push_back({ e.time, (uint32_t)signals.size(), e.value });
			signals.push_back({ &events, id });
		}
	}
	fprintf(file, "$upscope $end\n$enddefinitions $end\n$dumpvars\n");
	// A signal's first event is its first change, so it had the opposite value before
	for(const auto& s : signals)
		fprintf(file, "%c%s\n", s.events->empty() ? 'x' : s.events->front().value ? '0' : '1', s.id.c_str());
	fprintf(file, "$end\n");

	std::stable_sort(changes.begin(), changes.end(), [](const Change& a, const Change& b) { return a.time < b.time; });
	uint64_t time = ~0ull;
	for(const auto& c : changes) {
		if(c.time != time) fprintf(file, "#%llu\n", (unsigned long long)(time = c.time));
		fprintf(file, "%u%s\n", c.value, signals[c.signal].id.c_str());
	}
	fclose(file);
	return true;
}

// The current value of each probe, in the order of the options
static std::vector<const std::vector<DebugEvent>*> find_probes(const std::vector<DebugNet>& probes, const Circuit& circuit) {
	std::vector<const std::vector<DebugEvent>*> result;
	for(const auto& probe : probes) {
		const auto& traces = circuit.debug_traces;
		auto it = std::find_if(traces.begin(), traces.end(), [&](const auto& t) { return t->name == probe.name; });
		result.push_back(it != traces.end() ? &(*it)->events[0].events : nullptr);
	}
	return result;
}

int run_headless(const HeadlessOptions& options, Circuit& circuit, Video& video, int width, int height) {
	int result = 0;

	std::vector<int16_t> samples;
	if(!options.wav.empty()) Audio::recording = &samples;

	struct Frame { uint64_t emulated; uint64_t real; std::string probes; };
	std::vector<Frame> frames;
	if(!options.frames.empty()) {
		frames.reserve(size_t(options.run_ms / 10));
		frames.push_back({ circuit.global_time, SDL_GetTicksNS(), {} });
		video.on_frame = [&, probes = find_probes(options.probes, circuit)] {
			// not the time of the circuit, its first stage is already further ahead
			Frame frame{ video.last_frame_time, SDL_GetTicksNS(), {} };
			for(const auto* events : probes) // empty if the signal didn't change yet
				frame.probes += !events || events->empty() ? "," : events->back().value ? ",1" : ",0";
			frames.push_back(std::move(frame));
		};
	}

	const bool intermediate = options.interval_ms > 0 && !options.screenshot.empty();
	const double step_ms = intermediate ? options.interval_ms : options.run_ms;
	for(double t = 0; t < options.run_ms; t += step_ms) {
		const double ms = std::min(step_ms, options.run_ms - t);
		video.activate();
		// stop wherever a key changes
		for(double now = t; now < t + ms;) {
			double next = t + ms;
			circuit.input.held_keys.clear();
			for(const auto& key : options.keys) {
				if(key.from_ms <= now && now < key.to_ms) circuit.input.held_keys.push_back(key.scancode);
				for(double change : { key.from_ms, key.to_ms })
					if(change > now) next = std::min(next, change);
			}
			circuit.run(int64_t((next - now) * 1e-3 / Circuit::timescale));
			now = next;
		}
		video.deactivate();

		if(intermediate) {
			auto dot = options.screenshot.rfind('.');
			auto filename = std::format("{}_{:06}.bmp", options.screenshot.substr(0, dot), int(t + ms));
			if(!write_screenshot(filename, video.get_output(), width, height)) result = 1;
		}
	}
	video.on_frame = nullptr;
	if(!options.wav.empty()) {
		Audio::recording = nullptr;
		const uint32_t rate = (uint32_t)std::lround(1 / circuit.audio.sample_time()), size = uint32_t(samples.size() * 2);
		const uint32_t header[] = { 0x46464952, size + 36, 0x45564157, 0x20746d66, 16, 1 | 1 << 16, rate, rate * 2, 2 | 16 << 16, 0x61746164, size }; // RIFF, 16 bit mono
		FILE* file = fopen(options.wav.c_str(), "wb");
		if(!file || fwrite(header, sizeof(header), 1, file) != 1 || fwrite(samples.data(), 2, samples.size(), file) != samples.size()) {
			log_print("ERROR: can't write {}", options.wav);
			result = 1;
		}
		if(file) fclose(file);
	}
	log_print("Headless: ran {} ms, {} frames", options.run_ms, video.frame_count);

	if(!options.frames.empty()) {
		if(FILE* file = fopen(options.frames.c_str(), "w")) {
			fprintf(file, "emulated_ms,frame_ms");
			for(const auto& probe : options.probes) fprintf(file, ",\"%s\"", probe.name.c_str());
			fprintf(file, "\n");
			for(size_t i = 1; i < frames.size(); i++)
				fprintf(file, "%.3f,%.4f%s\n", frames[i].emulated * Circuit::timescale * 1e3, (frames[i].real - frames[i - 1].real) * 1e-6, frames[i].probes.c_str());
			fclose(file);
		} else {
			log_print("ERROR: can't write {}", options.frames);
			result = 1;
		}
	}

	if(!options.screenshot.empty() && !write_screenshot(options.screenshot, video.get_output(), width, height)) {
		log_print("ERROR: can't write {}", options.screenshot);
		result = 1;
	}
	if(!options.vcd.empty() && !write_vcd(options.vcd, circuit)) {
		log_print("ERROR: can't write {}", options.vcd);
		result = 1;
	}
	if(!options.log.empty()) {
		FILE* file = fopen(options.log.c_str(), "w");
		if(!file) return 1;
		std::lock_guard<std::mutex> lock(log_mutex);
		for(const auto& line : log_lines) fprintf(file, "%s\n", line.c_str());
		fclose(file);
	}
	return result;
}
