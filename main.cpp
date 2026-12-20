#include "manymouse/manymouse.h"

#include "imgui/imgui.h"
#include "imgui/imgui_stdlib.h"
#include "imgui/imgui_internal.h" // for docking
#include "imgui/imgui_impl_sdl3.h"
#include "imgui/imgui_impl_opengl3.h"

#include <SDL3/SDL.h>

#include "GL/glew.h"

#include "circuit.h"
#include "circuit_desc.h"

#include "game_list.h"

#include "chips/input.h"
#include "ui/menu.h"

#include <set>
#include <functional>
#include <utility>

#include "log.h"
#include "headless.h"
#include "schematic.h"

#ifdef _WIN32
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")
#endif

// https://stackoverflow.com/a/43482911
template <typename T>
inline std::string format_number(T number) {
	static_assert(std::is_integral_v<T>);
	auto src = std::to_string(number);
	auto dest = std::string();

	auto count = 3;
	for(auto i = src.crbegin(); i != src.crend(); ++i) {
		if(count == 0) {
			dest.push_back(',');
			count = 3;
		}
		if(count--) {
			dest.push_back(*i);
		}
	}
	std::reverse(dest.begin(), dest.end());
	return dest;
}

uint64_t parse_time(const std::string& str, uint64_t def) {
	uint64_t t{};
	for(const auto c : str) {
		if(c == ' ' || c == ',')
			continue;
		if(c >= '0' && c <= '9') {
			t = t * 10ull + uint64_t(c - '0');
		} else {
			switch(c) {
			default:
			case 'p': return t;
			case 'n': return t * 1e3;
			case 'u': return t * 1e6;
			case 'm': return t * 1e9;
			case 's': return t * 1e12;
			}
		}
	}
	return t;
}

namespace ImGui {
	template <typename... Args>
	IMGUI_API void TextFmt(std::format_string<Args...> fmt, Args&&... args) {
		std::string str = std::format(fmt, std::forward<Args>(args)...);
		ImGui::TextUnformatted(str.data(), str.data() + str.size());
	}

	IMGUI_API bool TableHilightHoverRow(ImGuiTable* table) {
		// hover - https://github.com/ocornut/imgui/issues/6588
		ImGui::TableSetColumnIndex(table->Columns.size() - 1);

		// get the row rect
		ImRect row_rect(table->WorkRect.Min.x, table->RowPosY1, table->WorkRect.Max.x, table->RowPosY2);
		row_rect.ClipWith(table->BgClipRect);

		bool bHover = ImGui::IsMouseHoveringRect(row_rect.Min, row_rect.Max, false);
		if(bHover) {
			// override row bg color
			// see https://github.com/ocornut/imgui/blob/77eba4d0d1682917fee5638e746d5f599c47dc6e/imgui_tables.cpp#L1808
			table->RowBgColor[1] = ImGui::GetColorU32(ImGuiCol_Border); // set to any color of your choice
		}
		return bHover;
	}
}

std::vector<std::function<void()>> run_queue;
std::vector<std::string> log_lines;  // Your global log
std::mutex log_mutex;

#ifdef WIN32
#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "SDL3.lib")
#endif

struct MainWindow {
	SDL_Window* window;
	Settings settings;
	Input* input{};
	Video* video{};
	Circuit* circuit{};

	// Average of the last second, updated more often
	struct FpsSample { uint64_t usecs; uint32_t frames; };
	FpsSample fps_samples[4];
	unsigned num_fps_samples = 0;
	RealTimeClock fps_time; // since the last sample
	int fps = -1; // emulated frames per second, -1 if not known yet

	bool save_settings = true;

	int video_width = 0, video_height = 0; // in pixels, size of the window when the video was initialized

	// see run_until_refresh
	double refresh_rate = 60; // Hz
	int refresh = 0; // number of refreshes since the last frame
	RealTimeClock since_last_frame; // since the start of the refresh where the last frame was completed

	struct Hotkeys { bool menu, pause, throttle, fullscreen; };
	Hotkeys prev_hotkeys{};

	MainWindow(SDL_Window* window) : window(window) {
		// Load config file
		settings.filename = config_directory() / "settings.cfg";
		if(Settings::use_files) settings.load();

		// Initialize SDL, input, etc.
		settings.num_mice = ManyMouse_Init();

		input = new Input();
		video = new Video();
	}

	~MainWindow() {
		if(save_settings) settings.save();
		if(circuit) delete circuit;
		delete video;
		delete input;
	}

	void set_fullscreen(bool fullscreen) {
		settings.fullscreen = fullscreen;
		SDL_SetWindowFullscreen(window, fullscreen); // without changing the resolution
#ifdef _WIN32
		// If an OpenGL window has exactly the size of the screen, the driver bypasses the compositor, but Display relies on it
		SDL_Rect bounds;
		if(fullscreen && SDL_SyncWindow(window) && SDL_GetDisplayBounds(SDL_GetDisplayForWindow(window), &bounds))
			SetWindowPos((HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr),
				nullptr, bounds.x, bounds.y, bounds.w, bounds.h + 1, SWP_NOZORDER | SWP_NOACTIVATE);
#endif
	}

	void set_throttle(bool throttle) {
		settings.throttle = throttle;
		if(throttle && circuit) // it may be far ahead
			circuit->rtc += (int64_t)circuit->rtc.get_usecs() - int64_t(circuit->global_time * 1000000.0 * Circuit::timescale);
	}

	// After the size of the window, the settings or the game have changed
	void update_video(bool keep_picture) {
		int width, height;
		SDL_GetWindowSizeInPixels(window, &width, &height);
		if(width <= 0 || height <= 0) return;
		video->video_init(width, height, settings.video, keep_picture);
		video_width = width;
		video_height = height;
	}

	// The events for this are not reliable, there is none for fullscreen
	bool is_resized() {
		int width, height;
		SDL_GetWindowSizeInPixels(window, &width, &height);
		return width > 0 && height > 0 && (width != video_width || height != video_height);
	}

	// Same place as last time, if it is still on a display
	void restore_window() {
		const auto& w = settings.window;
		if(w.width < 100 || w.height < 100) return;

		int count = 0;
		SDL_DisplayID* displays = SDL_GetDisplays(&count);
		const SDL_Rect title{ w.x, w.y, w.width, 30 };
		for(int i = 0; i < count; i++) {
			SDL_Rect usable, visible;
			if(SDL_GetDisplayUsableBounds(displays[i], &usable) && SDL_GetRectIntersection(&title, &usable, &visible) && visible.w >= 100 && visible.h >= 10) {
				SDL_SetWindowSize(window, w.width, w.height);
				SDL_SetWindowPosition(window, w.x, w.y);
				break;
			}
		}
		SDL_free(displays);
		if(w.maximized) SDL_MaximizeWindow(window);
	}

	void remember_window() {
		const auto flags = SDL_GetWindowFlags(window);
		if(flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) return;
		auto& w = settings.window;
		w.maximized = flags & SDL_WINDOW_MAXIMIZED;
		if(w.maximized) return;
		SDL_GetWindowPosition(window, &w.x, &w.y);
		SDL_GetWindowSize(window, &w.width, &w.height);
	}

	// Returns the keys that were just pressed. None while the UI needs the keyboard
	Hotkeys get_hotkeys(bool blocked) {
		const auto& ui = settings.input.ui;
		input->keyboard_captured = false; // they must be known, otherwise they seem to be pressed later
		const Hotkeys now{
			.menu = input->getKeyPressed(ui.menu) || input->getKeyboardState(SDL_SCANCODE_ESCAPE), // Esc always works, in case there is no other key
			.pause = input->getKeyPressed(ui.pause),
			.throttle = input->getKeyPressed(ui.throttle),
			.fullscreen = input->getKeyPressed(ui.fullscreen)
		};
		const Hotkeys prev = std::exchange(prev_hotkeys, now);
		if(blocked || !(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS)) return {};
		return { now.menu && !prev.menu, now.pause && !prev.pause, now.throttle && !prev.throttle, now.fullscreen && !prev.fullscreen };
	}

	void step(int64_t time) {
		input->poll_input();
		video->activate();
		circuit->run(time);
		video->deactivate();
	}

	// Emulate what should be displayed with the next refresh
	void run_until_refresh() {
		auto emu_time = [&] { return int64_t(circuit->global_time * 1000000.0 * Circuit::timescale); };
		auto& rtc = circuit->rtc;

		// Keep the UI responsive if the emulation is slower than real time. Run until the condition is false, which is
		// expected at the given emulated time. The steps are as long as possible, because the threads of the circuit
		// have to wait for each other after each of them.
		RealTimeClock elapsed;
		auto run_while = [&](uint64_t expected_end, auto condition) {
			while(condition() && elapsed.get_usecs() < 30000) {
				const int64_t remaining = int64_t(expected_end - circuit->global_time);
				step(std::clamp(remaining, int64_t(0.5e-3 / Circuit::timescale), int64_t(4e-3 / Circuit::timescale)));
			}
		};

		if(!settings.throttle) {
			run_while(circuit->global_time + uint64_t(1. / Circuit::timescale), [] { return true; });
			return;
		}

		// If the refresh rate is close to a multiple of the game's frame rate, synchronize with it: otherwise
		// frames are repeated or dropped at irregular intervals. The small change in speed is not noticeable.
		const double refreshes = video->frame_period * Circuit::timescale * refresh_rate; // per frame
		const int num_refreshes = (int)std::round(refreshes);
		if(num_refreshes >= 1 && std::abs(refreshes / num_refreshes - 1.) < 0.015) {
			circuit->audio.set_speed(refreshes / num_refreshes);
			if(refresh + 1 < num_refreshes) {
				// Spread the work of a frame over all of its refreshes
				refresh++;
				const uint64_t end = video->last_frame_time + video->frame_period * refresh / num_refreshes;
				run_while(end, [&] { return circuit->global_time < end; });
			} else if(since_last_frame.get_usecs() > 0.8e6 * num_refreshes / refresh_rate) { // too fast if waiting for the refresh doesn't work
				const uint64_t last_frame = video->last_frame_time;
				run_while(last_frame + video->frame_period, [&] { return video->last_frame_time == last_frame; });
				if(video->last_frame_time != last_frame) {
					refresh = 0;
					since_last_frame = elapsed; // since the start of this refresh
				}
			}
			rtc += (int64_t)rtc.get_usecs() - emu_time();
			return;
		}
		refresh = 0;
		circuit->audio.set_speed(1);

		// If real time is too far ahead (too slow, was paused), don't try to catch up with all of it
		const int64_t behind = (int64_t)rtc.get_usecs() - emu_time();
		if(behind > 100000) rtc += behind - 100000;

		// Real time continues while emulating, don't try to catch up with that
		const int64_t end = rtc.get_usecs();
		run_while(circuit->global_time + uint64_t((end - emu_time()) / (1000000.0 * Circuit::timescale)), [&] { return emu_time() < end; });
	}

	// Call this after anything that isn't normal running, e.g. a pause
	void reset_fps() {
		num_fps_samples = 0;
		fps = -1;
		fps_time = {};
		video->frame_count = 0;
	}

	void update_fps() {
		const auto usecs = fps_time.get_usecs();
		if(usecs < 250'000) return;

		fps_samples[num_fps_samples++ % std::size(fps_samples)] = { usecs, video->frame_count };
		fps_time = {};
		video->frame_count = 0;

		FpsSample sum{};
		for(unsigned i = 0; i < std::min<unsigned>(num_fps_samples, std::size(fps_samples)); i++) {
			sum.usecs += fps_samples[i].usecs;
			sum.frames += fps_samples[i].frames;
		}
		fps = (int)std::round(sum.frames * 1e6 / sum.usecs);
	}

	void run() {
		input->poll_input();
		run_until_refresh();
		update_fps();
	}
};

// Waits for the refreshes of the display. In a window, the compositor decides which frames are displayed.
// Vsync doesn't work well with that: frames are swapped right when the compositor starts, so some
// are displayed twice and others not at all. Instead, we swap immediately after it's done.
struct Display {
	double refresh_rate = 60.; // Hz

	Display() { SDL_GL_SetSwapInterval(is_composited() ? 0 : 1); }

	void present(SDL_Window* window) {
		SDL_GL_SwapWindow(window);
#ifdef _WIN32
		if(composited && FAILED(DwmFlush())) {
			composited = false;
			SDL_GL_SetSwapInterval(1);
		}
#endif
		if(!is_composited())
			if(auto mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window)); mode && mode->refresh_rate > 0)
				refresh_rate = mode->refresh_rate;
	}

private:
	bool composited = true;

	bool is_composited() {
#ifdef _WIN32
		DWM_TIMING_INFO info{ sizeof(info) };
		if(composited && SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &info)) && info.rateRefresh.uiDenominator && info.rateRefresh.uiNumerator) {
			refresh_rate = double(info.rateRefresh.uiNumerator) / info.rateRefresh.uiDenominator;
			return true;
		}
		if(composited) SDL_GL_SetSwapInterval(1);
#endif
		return composited = false;
	}
};

static std::filesystem::path app_path;

const std::filesystem::path& application_path() {
	return app_path;
}

struct wait_cursor {
	wait_cursor() {
		c = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_WAIT);
		SDL_SetCursor(c);
	}
	~wait_cursor() {
		SDL_DestroyCursor(c);
	}
private:
	SDL_Cursor* c;
};

#undef main

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR szCmdLine, int sw)
#define argc __argc
#define argv __argv
#else
int main(int argc, char** argv)
#endif
{
	// Needed before the window is created, which stays hidden in headless mode
	HeadlessOptions headless;
	const char* game_name = argc > 1 && argv[1][0] != '-' ? argv[1] : nullptr;
	const int first_option = game_name ? 2 : 1;
	for(int i = first_option; i < argc; i++)
		headless.parse(argc, argv, i);
	if(headless.enabled()) {
		log_max_lines = SIZE_MAX; // keep everything for -log
		Settings::use_files = !headless.defaults;
		Settings::keep_scores = !headless.scores.empty();
		Settings::scores_file = headless.scores;
		Pipeline::stage_limit = headless.threads;
		Circuit::connection_overrides = headless.connections;
		Circuit::game_traces = !headless.vcd.empty(); // they are slow
	}

	// Setup SDL
	// [If using SDL_MAIN_USE_CALLBACKS: all code below until the main loop starts would likely be your SDL_AppInit() function]
	if(!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
		printf("Error: SDL_Init(): %s\n", SDL_GetError());
		return 1;
	}

#if defined(__APPLE__)
	// GL 2.1 + GLSL 120, because newer versions don't have glBegin etc. on macOS, which Video uses
	const char* glsl_version = "#version 120";
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, 0);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#else
	// GL 3.0 + GLSL 130
	const char* glsl_version = "#version 130";
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif

	// Create window with graphics context
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
	SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
	float main_scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
	SDL_WindowFlags window_flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
	int initial_width = (int)(1280 * main_scale), initial_height = (int)(800 * main_scale);
#ifdef __APPLE__
	// macOS would make it smaller if it doesn't fit, with the same problem as below
	SDL_Rect usable;
	if(!headless.enabled() && SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable)) {
		initial_width = std::min(initial_width, usable.w);
		initial_height = std::min(initial_height, usable.h - 40); // title bar
	}
#endif
	SDL_Window* window = SDL_CreateWindow("DICE", initial_width, initial_height, window_flags);
	if(window == nullptr) {
		printf("Error: SDL_CreateWindow(): %s\n", SDL_GetError());
		return 1;
	}
	SDL_GLContext gl_context = SDL_GL_CreateContext(window);
	if(gl_context == nullptr) {
		printf("Error: SDL_GL_CreateContext(): %s\n", SDL_GetError());
		return 1;
	}

	SDL_GL_MakeCurrent(window, gl_context);
	Display display;
	SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);

	glewInit();

	// Setup Dear ImGui context
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO(); (void)io;
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;     // Enable Keyboard Controls
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // Enable Gamepad Controls
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

// Sort the game list
std::sort(game_list, game_list + game_list_size);

auto main_window = new MainWindow(window);
if(!headless.enabled()) {
#ifdef __APPLE__
	// The size must not change while the window is hidden: OpenGL then keeps the old one (at least the software renderer,
	// see https://github.com/slint-ui/slint/pull/15683), and the picture is garbled
	SDL_ShowWindow(window);
	SDL_SyncWindow(window);
#endif
	main_window->restore_window();
	SDL_ShowWindow(window);
}

// Init main_window path/window for ROM loader
app_path = (const char8_t*)SDL_GetBasePath();

// Seed random number generator
srand(time(NULL));

bool enable_debugger = false;
bool show_debugger = true; // F9
enum {
	paused,
	running,
	stepping
} state = paused;
const GameDesc* gameDesc{};

std::set<DebugNet> extra_traces;
SchematicView schematic;

auto start_game = [&](uint64_t time = 0) {
	wait_cursor w;

	delete main_window->circuit;
	main_window->circuit = nullptr;
	RomDesc::clear_cache();
	main_window->video->reset();

	main_window->video->activate();

	std::vector<CircuitEntry> extra_entries;
	for(const auto& t : extra_traces)
		extra_entries.push_back(CircuitEntry(t.name.c_str(), TRACE_NORMAL, { { t.chip.c_str(), t.pin } }));
	CircuitDesc extra_desc(extra_entries);
	main_window->circuit = new Circuit(main_window->settings, *main_window->input, *main_window->video, gameDesc->desc, &extra_desc, enable_debugger, gameDesc->command_line);
	main_window->video->deactivate();
	main_window->update_video(false); // each game has its own orientation

	schematic.set_circuit(*main_window->circuit);
	if(time) {
		main_window->video->activate();
		main_window->circuit->run(time);
		main_window->video->deactivate();
	}
	main_window->reset_fps();
};

// named after the net, if there is one
auto get_signal = [&](const std::string& chip, uint8_t pin) -> DebugNet {
	const auto& nets = main_window->circuit->debug_nets;
	if(auto it = std::find_if(nets.begin(), nets.end(), [&](const auto& n) { return n.chip == chip && n.pin == pin; }); it != nets.end())
		return { .name = it->name, .chip = it->name, .pin = 0 };
	return { .name = std::format("{},{}", chip, pin), .chip = chip, .pin = pin };
};

// the set of traces is fixed, so this needs a new circuit
auto add_traces = [&](const std::set<DebugNet>& signals) {
	extra_traces.insert(signals.begin(), signals.end());
	run_queue.emplace_back([&] { start_game(main_window->circuit->global_time); });
};

schematic.on_trace = [&](const SchematicView::PinRef& output) {
	for(const auto& trace : main_window->circuit->debug_traces)
		for(const auto& e : trace->events)
			if(e.chip == output.chip && e.pin == output.pin) {
				log_print("{},{} is already traced as {}", output.chip, output.pin, trace->name);
				return;
			}
	add_traces({ get_signal(output.chip, output.pin) });
};

bool done = false;
std::vector<std::function<void()>> pending; // from the menu, for the start of the next frame

// Returns what's wrong with its ROMs
auto new_game = [&](const GameDesc& game) {
	gameDesc = &game;
	state = paused;
	main_window->settings.pause = false;
	auto problems = RomDesc::check(game.desc);
	for(const auto& p : problems) log_print("ERROR: {}", p);
	start_game();
	SDL_SetWindowTitle(window, std::format("{} - DICE", game.name).c_str());
	return problems;
};

Menu menu(main_window->settings, *main_window->input, {
	.start_game = [&](const GameDesc& game) {
		pending.push_back([&] {
			extra_traces.clear(); // of the previous game
			menu.game_started(game, new_game(game));
		});
	},
	.reset_game = [&] { pending.push_back([&] { start_game(); }); },
	.toggle_debugger = [&] {
		pending.push_back([&] {
			enable_debugger = menu.debugger_enabled = !enable_debugger;
			show_debugger = true;
			state = paused;
			start_game();
		});
	},
	.video_changed = [&] { pending.push_back([&] { main_window->update_video(true); }); },
	.set_fullscreen = [&](bool fullscreen) { main_window->set_fullscreen(fullscreen); },
	.set_throttle = [&](bool throttle) { main_window->set_throttle(throttle); },
	.quit = [&] { done = true; }
});

// Parse options
bool start_fullscreen = true; // if a game was given
for(int i = first_option; i < argc; i++) {
	if(strcmp(argv[i], "-window") == 0) start_fullscreen = false;
	if(strcmp(argv[i], "-debug") == 0) enable_debugger = true;
}

if(headless.enabled()) {
	enable_debugger = !headless.vcd.empty() || !headless.probes.empty();
	extra_traces.insert(headless.probes.begin(), headless.probes.end());
	main_window->settings.throttle = false;
	main_window->save_settings = false;
	start_fullscreen = false;
}

menu.debugger_enabled = enable_debugger;

const GameDesc* const games_end = game_list + game_list_size;
const GameDesc* const game = std::find_if(game_list, game_list + game_list_size, [&](const GameDesc& g) { return game_name && strcmp(game_name, g.command_line) == 0; });
if(game != games_end) {
	if(start_fullscreen) main_window->set_fullscreen(true);
	menu.game_started(*game, new_game(*game));
} else
	menu.show_games(game_name ? std::format("There is no game called \"{}\"", game_name) : "");

if(headless.enabled()) {
	if(!main_window->circuit) return 1; // unknown game
	int width, height;
	SDL_GetWindowSizeInPixels(window, &width, &height);
	int result = run_headless(headless, *main_window->circuit, *main_window->video, width, height);
	delete main_window;
	SDL_GL_DestroyContext(gl_context);
	SDL_DestroyWindow(window);
	SDL_Quit();
	return result;
}

	Menu::set_style(main_scale);
	ImGuiStyle& style = ImGui::GetStyle();

	// Setup Platform/Renderer backends
	ImGui_ImplSDL3_InitForOpenGL(window, gl_context);
	ImGui_ImplOpenGL3_Init(glsl_version);

	// Beside the other settings
	const std::string ini_filename = to_utf8(main_window->settings.filename.parent_path() / "imgui.ini");
	io.IniFilename = ini_filename.c_str();

	bool was_active = false;       // the game was running in the last frame
	bool mouse_clicked = false;    // the user wants to play with the mouse
	bool cursor_hidden = false;
	uint64_t active_since = 0;     // ms

	// Main loop
	while(!done) {
		for(auto& f : std::exchange(pending, {})) f();

		// Poll and handle events (inputs, window resize, etc.)
		// You can read the io.WantCaptureMouse, io.WantCaptureKeyboard flags to tell if dear imgui wants to use your inputs.
		// - When io.WantCaptureMouse is true, do not dispatch mouse input data to your main application, or clear/overwrite your copy of the mouse data.
		// - When io.WantCaptureKeyboard is true, do not dispatch keyboard input data to your main application, or clear/overwrite your copy of the keyboard data.
		// Generally you may always pass all inputs to dear imgui, and hide them from your application based on those two flags.
		// [If using SDL_MAIN_USE_CALLBACKS: call ImGui_ImplSDL3_ProcessEvent() from your SDL_AppEvent() function]
		const bool was_assigning = menu.is_assigning();
		SDL_Event event;
		while(SDL_PollEvent(&event)) {
			if(menu.process_event(event)) continue;
			ImGui_ImplSDL3_ProcessEvent(&event);
			main_window->input->handle_event(event);
			if(event.type == SDL_EVENT_QUIT)
				done = true;
			if(event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window))
				done = true;
			if(event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
				mouse_clicked = false;
			if(event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && was_active && !io.WantCaptureMouse)
				mouse_clicked = true;
		}
		if(main_window->is_resized())
			main_window->update_video(true);
		main_window->remember_window();

		const bool blocked = was_assigning || menu.is_assigning() || io.WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
		const auto hotkeys = main_window->get_hotkeys(blocked);
		if(hotkeys.menu)
			menu.toggle();
		if(hotkeys.fullscreen)
			main_window->set_fullscreen(!main_window->settings.fullscreen);
		if(!menu.is_open()) {
			if(hotkeys.throttle)
				main_window->set_throttle(!main_window->settings.throttle);
			if(hotkeys.pause) {
				if(enable_debugger) state = state == running ? paused : running;
				else main_window->settings.pause = !main_window->settings.pause;
			}
		}

		const bool game_paused = menu.is_open() || (enable_debugger ? state != running : main_window->settings.pause);
		const bool active = main_window->circuit && !game_paused;
		if(active && !was_active) {
			main_window->reset_fps();
			active_since = SDL_GetTicks();
		}
		was_active = active;

		// The mouse belongs to the game in fullscreen, or after a click into the picture
		const bool uses_mouse = active && Menu::uses_mouse(*gameDesc, main_window->settings);
		const bool fullscreen_game = active && main_window->settings.fullscreen && !enable_debugger;
		const bool focused = SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS;
		const bool capture_mouse = uses_mouse && focused && (fullscreen_game || mouse_clicked);
		main_window->input->mouse_enabled = capture_mouse;
		if(SDL_GetWindowMouseGrab(window) != capture_mouse)
			SDL_SetWindowMouseGrab(window, capture_mouse); // not the relative mode of SDL, it would take the raw input away from ManyMouse
		if(const bool hide = capture_mouse || fullscreen_game; hide != cursor_hidden) {
			cursor_hidden = hide;
			if(hide) SDL_HideCursor();
			else SDL_ShowCursor();
		}

		// Keys are only for the UI if the game doesn't need them
		auto set_flag = [&](ImGuiConfigFlags flag, bool on) { io.ConfigFlags = on ? io.ConfigFlags | flag : io.ConfigFlags & ~flag; };
		const bool gamepad_used = was_assigning || hotkeys.menu; // ImGui sees the same button in this frame
		set_flag(ImGuiConfigFlags_NavEnableKeyboard, !active && !menu.is_assigning());
		set_flag(ImGuiConfigFlags_NavEnableGamepad, !active && !menu.is_assigning() && !gamepad_used);
		set_flag(ImGuiConfigFlags_NoMouse, capture_mouse);
		set_flag(ImGuiConfigFlags_NoMouseCursorChange, cursor_hidden);

		main_window->refresh_rate = display.refresh_rate;
		main_window->input->keyboard_captured = io.WantTextInput;
		if(active)
			main_window->run();
		else
			main_window->input->poll_input();

		// [If using SDL_MAIN_USE_CALLBACKS: all code below would likely be your SDL_AppIterate() function]
		if(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
			SDL_Delay(10);
			continue;
		}

		// Start the Dear ImGui frame
		ImGui_ImplOpenGL3_NewFrame();
		ImGui_ImplSDL3_NewFrame();

		ImGui::NewFrame();

		ImGuiID dockspace_id = ImGui::GetID("My Dockspace");
		ImGuiViewport* viewport = ImGui::GetMainViewport();

		// Create settings
		if(ImGui::DockBuilderGetNode(dockspace_id) == nullptr) {
			ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
			ImGui::DockBuilderSetNodeSize(dockspace_id, viewport->Size);
			ImGuiID dock_id_bottom = 0, dock_id_top = 0, dock_id_left = 0, dock_id_right = 0;
			ImGui::DockBuilderSplitNode(dockspace_id, ImGuiDir_Down, 0.20f, &dock_id_bottom, &dock_id_top);
			ImGui::DockBuilderSplitNode(dock_id_top, ImGuiDir_Right, 0.50f, &dock_id_right, &dock_id_left);
			ImGui::DockBuilderDockWindow("Debugger", dock_id_left);
			ImGui::DockBuilderDockWindow("Schematic", dock_id_right);
			ImGui::DockBuilderDockWindow("Console", dock_id_bottom);
			ImGui::DockBuilderFinish(dockspace_id);
		}

		// hides all debugger windows to see the screen, doesn't pause or resume
		if(ImGui::IsKeyPressed(ImGuiKey_F9, false))
			show_debugger = !show_debugger;

		// The menu needs the space. The windows keep their places
		const bool debugger_visible = enable_debugger && show_debugger && main_window->circuit && !menu.is_open();

		// Keep the debugger windows below the FPS
		if(debugger_visible) {
			ImGui::BeginViewportSideBar("##fps", viewport, ImGuiDir_Up, ImGui::GetFrameHeight(), ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings);
			ImGui::End();
		}

		// Submit dockspace
		ImGui::DockSpaceOverViewport(dockspace_id, viewport, ImGuiDockNodeFlags_PassthruCentralNode);

		if(debugger_visible) {
			for(auto& f : run_queue)
				f();
			run_queue.clear();

			int32_t currentFrame = 0;
			int32_t startFrame = -10;
			int32_t endFrame = 64;

			ImGui::SetNextWindowBgAlpha(0.0f); // transparency for dock
			ImGui::Begin("Debugger");

			auto run_button_width = ImGui::CalcTextSize("|> Step 20ms").x + 2 * style.FramePadding.x;
			auto time_width = ImGui::CalcTextSize(" 999,999,999,999,999 ps").x + 2 * style.FramePadding.x;

			if(state == paused) {
				if(ImGui::Button("> Run", ImVec2(run_button_width, 0))) {
					state = running;
					main_window->reset_fps();
				}
			} else if(state == running) {
				if(ImGui::Button("|| Break", ImVec2(run_button_width, 0))) {
					state = paused;
				}
			}
			ImGui::SameLine();
			if(ImGui::Button("|> Step 20ms", ImVec2(run_button_width, 0))) {
				state = paused;
				wait_cursor w;
				main_window->step(DELAY_MS(20) / Circuit::timescale);
			}
			ImGui::SameLine();
			ImGui::TextFmt("Circuit @ {:>20} ps", format_number(main_window->circuit->global_time));
			ImGui::SameLine();
			if(ImGui::Button("<< Reset")) {
				start_game(0);
			}
			ImGui::SameLine();
			if(ImGui::Button("Hide (F9)"))
				show_debugger = false;
			ImGui::SameLine();
			ImGui::TextUnformatted("View:");
			ImGui::SameLine();
			static uint64_t t_start{}, t_end{};
			static bool t_end_typed = false; // otherwise t_end is the right edge of the view
			static float zoom_scale = 1.0f;
			double time_scale = 3000. / (DELAY_MS(20) * zoom_scale / Circuit::timescale); // we want 20ms in 3000 px
			//double time_scale = 3000. / (DELAY_US(100) * zoom_scale / Circuit::timescale); // we want 100µs in 3000 px
			static std::string s_start, s_end;
			ImGui::SetNextItemWidth(time_width);
			static ImGuiWindow* traces_window{};
			if(ImGui::InputText("##t_start", &s_start, ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue)) {
				t_start = parse_time(s_start, t_start);
				t_end_typed = false;
				if(traces_window)
					traces_window->Scroll.x = (float)t_start * time_scale;
			}
			if(!ImGui::IsItemActive())
				s_start = std::format("{:>20} ps", format_number(t_start));
			ImGui::SameLine();
			ImGui::TextUnformatted("-");
			ImGui::SameLine();
			ImGui::SetNextItemWidth(time_width);
			if(ImGui::InputText("##t_end", &s_end, ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue)) {
				t_end = parse_time(s_end, t_end);
				t_end_typed = t_end > t_start;
			}
			if(!ImGui::IsItemActive())
				s_end = std::format("{:>20} ps", format_number(t_end));

			if(ImGui::BeginTable("Traces", 3, ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg)) {
				traces_window = ImGui::GetCurrentWindow();
				ImDrawList* draw_list = ImGui::GetWindowDrawList();
				ImGuiTable* table = ImGui::GetCurrentTable();
				ImGui::TableSetupScrollFreeze(1, 1);

				// Setup columns
				ImGui::TableSetupColumn("Signal", ImGuiTableColumnFlags_WidthFixed, 150.0f * main_scale);
				ImGui::TableSetupColumn("Trace", ImGuiTableColumnFlags_WidthFixed, main_window->circuit->global_time * time_scale);

				// Scroll detection INSIDE table window
				static float last_scroll_x = 0.0f;
				float scroll_x = ImGui::GetScrollX();
				static double last_time_scale = 0;
				if(fabsf(scroll_x - last_scroll_x) > 1.0f || time_scale != last_time_scale) {
					t_start = scroll_x / time_scale;
					t_end_typed = false;
				}
				last_scroll_x = scroll_x;
				last_time_scale = time_scale;

				// Manual headers: full control
				{
					ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
					ImGui::TableNextColumn(); ImGui::TableHeader("Signal");
					ImGui::TableNextColumn();
					int column_idx = ImGui::TableGetColumnIndex();
					ImRect header_rect = ImGui::TableGetCellBgRect(table, column_idx);
					for(int ms = 0; ms <= 100; ms++) {
						double t = ms * 1e-3;
						double x1 = header_rect.Min.x + t / Circuit::timescale * time_scale;
						draw_list->AddRectFilled(ImVec2(x1, header_rect.Min.y), ImVec2(x1 + 1, table->WorkRect.Max.y), IM_COL32(100, 100, 100, 128));
						ImGui::SetCursorScreenPos(ImVec2(x1 + 5, header_rect.Min.y + 2));
						ImGui::TextFmt("{}ms", ms);
					}
				}

				// Visible time range in cell
				//t_start = scroll_x / time_scale;
				// the width also changes without scrolling, e.g. when the window is docked or resized after the first frame
				if(!t_end_typed)
					t_end = (scroll_x + std::max(0.0f, table->InnerClipRect.GetWidth() - ImGui::TableGetCellBgRect(table, 0).GetWidth())) / time_scale;

				auto draw_traces = [&](const auto& dt) {
					for(size_t c = 0; c < dt->events.size(); c++) {
						if(dt->events.size() > 1 && c == 0)
							continue;

						const auto& events = dt->events[c].events;

						ImGui::TableNextRow();
						ImGui::TableNextColumn();
						if(dt->events.size() == 1)
							ImGui::TextUnformatted(dt->name.c_str());
						else
							ImGui::TextFmt("{}[{}]", dt->name, dt->events.size() - 1 - c);
						ImGui::TableNextColumn();

						bool row_visible = (table->RowPosY2 <= table->InnerClipRect.Max.y) && (table->RowPosY1 >= table->InnerClipRect.Min.y);
						if(row_visible && !events.empty()) {
							// Get cell bounds for trace drawing
							int column_idx = ImGui::TableGetColumnIndex();
							ImRect cell_rect = ImGui::TableGetCellBgRect(table, column_idx);
							ImVec2 cell_min = cell_rect.Min;
							ImVec2 cell_max = cell_rect.Max;
							float height = cell_max.y - cell_min.y;
							float low_y = cell_min.y + height * 0.8f;
							float high_y = cell_min.y + height * 0.2f;

							ImU32 low_color = IM_COL32(255, 0, 0, 255);  // Red
							ImU32 high_color = IM_COL32(0, 255, 0, 255); // Green

							// Find event range (requires sorted events by time)
							auto it_start = std::lower_bound(events.begin(), events.end(), t_start, [](const DebugEvent& e, uint64_t t) { return e.time < t; });
							auto it_end = std::lower_bound(it_start, events.end(), t_end, [](const DebugEvent& e, uint64_t t) { return e.time < t; });

							// Extend one before/after for transitions
							if(it_start != events.begin()) --it_start;
							if(it_end != events.end()) ++it_end;

							// use pointers instead of iterators for better DEBUG performance
							auto pt_start = &(*it_start);
							auto pt_end = it_end != events.end() ? &(*it_end) : &events.back() + 1;

							if(dt->name == "H[0]")
								int A = 0;

							auto max_rects = (it_end - it_start) * 2;
							draw_list->PrimReserve(6 * max_rects, 4 * max_rects);

							char first_value = 'x';
							if(pt_start->time < t_start)
								first_value = '0' + pt_start->value;

							int rects = 0;
							int events = 0;
							for(auto it = pt_start; it != pt_end; ++it) {
								const auto& e1 = *it;
								const auto& e2 = it + 1 != pt_end ? *(it + 1) : e1;

								double x1 = cell_min.x + ((double)e1.time * time_scale);
								double x2 = it + 1 != pt_end ? cell_min.x + ((double)e2.time * time_scale) : cell_max.x;

								if(x2 < cell_min.x) continue;  // Cull left
								if(x1 > cell_max.x) break;     // Cull right

								bool b1 = e1.value, b2 = e2.value;
								float y1 = b1 ? high_y : low_y;

								ImU32 color = b1 ? high_color : low_color;
								draw_list->PrimRect(ImVec2(x1, y1), ImVec2(x2 + 1, y1 + 1), color);
								rects++;
								if(b2 != b1) {
									float y2 = b2 ? high_y : low_y;
									draw_list->PrimRect(ImVec2(x2, y1), ImVec2(x2 + 1, y2 + 1), color);
									rects++;
								}
								events++;
							}

							draw_list->PrimUnreserve(6 * (max_rects - rects), 4 * (max_rects - rects));

							ImGui::TableSetColumnIndex(0);
							ImGui::TextAligned(1.f, -FLT_MIN, "%c", first_value);
						} // visible && !empty

						ImGui::TableSetColumnIndex(0);  // Signal column

						ImRect signal_cell = ImGui::TableGetCellBgRect(table, 0);
						float btn_size = signal_cell.GetHeight() - 2;  // Tiny button

						// right/top corner positioning
						ImVec2 btn_pos(signal_cell.Max.x - ImGui::CalcTextSize("1").x - btn_size - 8, signal_cell.Min.y + 1);

						ImGui::PushID(&dt->events[c]);
							ImGui::SetCursorScreenPos(btn_pos);
							if(ImGui::SmallButton("+")) {
								log_print("Inspect trace: {} ({},{})", dt->name.c_str(), dt->events[c].chip, dt->events[c].pin);
								ImGui::OpenPopup("popup", 0);
							}

							if(ImGui::BeginPopup("popup", 0)) {
								std::set<DebugNet> items;
								for(const auto& conn : main_window->circuit->debug_connections) {
									if(conn.inChip == dt->events[c].chip) {
										if(conn.outChip == "_VCC" || conn.outChip == "_GND")
											continue;
										items.insert(get_signal(conn.outChip, conn.outPin));
									}
								}
								for(const auto& i : items) {
									if(ImGui::Selectable(i.name.c_str()))
										add_traces({ i });
								}
								if(ImGui::Selectable("Add All"))
									add_traces(items);
								ImGui::EndPopup();
							}
						ImGui::PopID();
						if(ImGui::TableHilightHoverRow(table) && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered())
							schematic.select(dt->events[c].chip, dt->events[c].pin);
					}
				};

				auto format_hex = [](uint32_t value, uint32_t valid_mask, int num_bits) {
					std::string hex;
					static constexpr const char hex_map[]{ "0123456789abcdef" };
					auto ext_bits = (num_bits + 3) & ~3;
					uint32_t total_mask = (1 << num_bits) - 1;
					for(int shift = ext_bits - 4; shift >= 0; shift -= 4) {
						if(((valid_mask >> shift) & 0b1111) != ((total_mask >> shift) & 0b1111))
							hex += 'x';
						else
							hex += hex_map[(value >> shift) & 0b1111];
					}
					return hex;
				};

				for(const auto& dt : main_window->circuit->debug_traces) {
					if(dt->events.size() > 1) {
						ImGui::TableNextRow();
						ImGui::TableNextColumn();
						bool open = ImGui::TreeNodeEx(dt->name.c_str(), ImGuiTreeNodeFlags_SpanFullWidth, "%s[%zd:0]", dt->name.c_str(), dt->events.size() - 1);
						bool row_visible = (table->RowPosY2 <= table->InnerClipRect.Max.y) && (table->RowPosY1 >= table->InnerClipRect.Min.y);
						const auto& events = dt->events[0].events;
						if(row_visible && !events.empty()) {
							// Find event range (requires sorted events by time)
							auto it_start = std::lower_bound(events.begin(), events.end(), t_start, [](const DebugEvent& e, uint64_t t) { return e.time < t; });
							auto it_end = std::lower_bound(it_start, events.end(), t_end, [](const DebugEvent& e, uint64_t t) { return e.time < t; });

							// Extend one before/after for transitions
							if(it_start != events.begin()) --it_start;
							if(it_end != events.end()) ++it_end;

							// use pointers instead of iterators for better DEBUG performance
							auto pt_start = &(*it_start);
							auto pt_end = it_end != events.end() ? &(*it_end) : &events.back() + 1;

							ImGui::SameLine();
							ImGui::TextAligned(1.f, -FLT_MIN, "$%s", format_hex(pt_start->value, pt_start->valid_mask, dt->events.size() - 1).c_str());

							ImGui::TableNextColumn();

							// multi-bit trace
							// Get cell bounds for trace drawing
							int column_idx = ImGui::TableGetColumnIndex();
							ImRect cell_rect = ImGui::TableGetCellBgRect(table, column_idx);
							ImVec2 cell_min = cell_rect.Min;
							ImVec2 cell_max = cell_rect.Max;
							float height = cell_max.y - cell_min.y;
							float low_y = cell_min.y + height * 0.8f;
							float high_y = cell_min.y + height * 0.2f;

							if(dt->name == "H[0]")
								int A = 0;

							auto max_rects = (it_end - it_start) * 2;
							draw_list->PrimReserve(6 * max_rects, 4 * max_rects);

							ImU32 mark_color = IM_COL32(128, 128, 128, 255);

							uint64_t last_draw = 0;
							int rects = 0;
							// marks
							for(auto it = pt_start; it != pt_end; ++it) {
								const auto& e = *it;
								auto x = cell_min.x + ((double)e.time * time_scale);
								draw_list->PrimRect(ImVec2(x, high_y), ImVec2(x + 1, low_y + 1), mark_color);
								rects++;
							}
							draw_list->PrimUnreserve(6 * (max_rects - rects), 4 * (max_rects - rects));

							// text
							for(auto it = pt_start; it != pt_end; ++it) {
								const auto& e = *it;
								if((e.time - last_draw) * time_scale < 30. * main_scale)
									continue;
								auto x = cell_min.x + ((double)e.time * time_scale);
								draw_list->AddText(ImVec2(x, high_y), IM_COL32_WHITE, format_hex(e.value, e.valid_mask, dt->events.size() - 1).c_str());
								last_draw = e.time;
							}

						}
						ImGui::TableHilightHoverRow(table);
						if(open) {
							draw_traces(dt);
							ImGui::TreePop();
						}
					} else {
						draw_traces(dt);
					}

				}
				ImGui::EndTable();
			}

			// Mouse wheel zoom (hover table region)
			if(ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::GetIO().MouseWheel != 0 && ImGui::IsKeyDown(ImGuiMod_Ctrl)) {
				float zoom_factor = powf(1.2f, -ImGui::GetIO().MouseWheel);
				ImVec2 mouse_pos = ImGui::GetMousePos();
				ImVec2 table_pos = ImGui::GetCursorScreenPos();  // Adjust to table location

				float mouse_x_rel = mouse_pos.x - table_pos.x;
				//scroll_x = mouse_x_rel + (scroll_x - mouse_x_rel) / zoom_factor;
				zoom_scale *= zoom_factor;
				zoom_scale = std::clamp(zoom_scale, 0.1f, 20.0f);
			}

			ImGui::End();

			ImGui::SetNextWindowBgAlpha(0.0f); // transparency for dock
			ImGui::Begin("Schematic");

			schematic.draw();
			ImGui::End();


			ImGui::SetNextWindowBgAlpha(0.0f); // transparency for dock
			ImGui::Begin("Console");

			// Header child: fixed height, no scroll
			ImGui::BeginChild("ConsoleHeader", ImVec2(0, ImGui::GetFrameHeightWithSpacing()), false, ImGuiWindowFlags_NoScrollbar);
			static bool auto_scroll = true;
			static int selected_line = -1;
			ImGui::Checkbox("Auto-scroll", &auto_scroll); ImGui::SameLine();
			if(ImGui::Button("Clear")) {
				log_lines.clear();
				selected_line = -1;
			}
			ImGui::EndChild();

			// Scrolling content child
			ImGui::BeginChild("ConsoleContent", ImVec2(0, 0), false, ImGuiWindowFlags_AlwaysVerticalScrollbar | ImGuiWindowFlags_HorizontalScrollbar);
			ImGuiListClipper clipper;
			clipper.Begin(log_lines.size());
			while(clipper.Step()) {
				for(int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
					bool is_selected = (selected_line == i);
					if(ImGui::Selectable(std::format("{}##log_lines[{}]", log_lines[i], i).c_str(), is_selected)) {
						selected_line = i;
						ImGui::SetClipboardText(log_lines[i].c_str());
					}
				}
			}
			// Auto-scroll only on content child (safe now)
			static size_t last_log_size = 0;
			if(auto_scroll && log_lines.size() > last_log_size && ImGui::GetScrollY() + 1.0f >= ImGui::GetScrollMaxY()) {
				ImGui::SetScrollHereY(1.0f);
			}
			last_log_size = log_lines.size();
			ImGui::EndChild();

			ImGui::End();

		}
		menu.draw(main_scale, !gamepad_used);

		// FPS, on top of everything
		if(main_window->circuit && !menu.is_open() && (game_paused || main_window->settings.video.show_fps)) {
			const bool is_paused = game_paused;
			const auto text = is_paused ? std::string("Paused") : main_window->fps < 0 ? std::string("FPS: -") : std::format("FPS: {}", main_window->fps);
			const ImVec2 pos(viewport->Pos.x + style.FramePadding.x, viewport->Pos.y + style.FramePadding.y);
			const ImVec2 text_size = ImGui::CalcTextSize(text.c_str());
			auto fps_draw_list = ImGui::GetForegroundDrawList(viewport);
			fps_draw_list->AddRectFilled(viewport->Pos, ImVec2(pos.x + text_size.x + style.FramePadding.x, pos.y + text_size.y + style.FramePadding.y), IM_COL32(0, 0, 0, 200));
			fps_draw_list->AddText(pos, IM_COL32_WHITE, text.c_str());
		}

		if(uses_mouse && !capture_mouse && !enable_debugger && SDL_GetTicks() - active_since < 5000) {
			const auto text = std::format("Click to play with the mouse, {} releases it", main_window->settings.input.ui.menu.name());
			const ImVec2 text_size = ImGui::CalcTextSize(text.c_str()), padding = style.WindowPadding;
			const ImVec2 pos(viewport->GetCenter().x - text_size.x / 2, viewport->Pos.y + viewport->Size.y - text_size.y - 3 * padding.y);
			auto hint_draw_list = ImGui::GetForegroundDrawList(viewport);
			hint_draw_list->AddRectFilled(ImVec2(pos.x - padding.x, pos.y - padding.y), ImVec2(pos.x + text_size.x + padding.x, pos.y + text_size.y + padding.y), IM_COL32(0, 0, 0, 200), style.WindowRounding);
			hint_draw_list->AddText(pos, IM_COL32_WHITE, text.c_str());
		}

		// Rendering
		ImGui::Render();
		glViewport(0, 0, (int)(io.DisplaySize.x * io.DisplayFramebufferScale.x), (int)(io.DisplaySize.y * io.DisplayFramebufferScale.y)); // pixels, not points as on a Mac
		glClearColor(0.f, 0.f, 0.f, 1.f);
		glClear(GL_COLOR_BUFFER_BIT);

		if(main_window->circuit && main_window->video->get_output()) {
			// Emulator
			glMatrixMode(GL_PROJECTION);
			glLoadIdentity();
			glOrtho(0, 1, 1, 0, -1, 1);
			glMatrixMode(GL_MODELVIEW);
			glLoadIdentity();

			glDisable(GL_DEPTH_TEST);  // No depth for fullscreen quad
			glEnable(GL_TEXTURE_2D);
			glBindTexture(GL_TEXTURE_2D, main_window->video->get_output());  // FBO color attachment

			glColor3f(1.0f, 1.0f, 1.0f);  // White tint

			glBegin(GL_QUADS);
			glTexCoord2f(0.0f, 1.0f); glVertex2i(0, 0);
			glTexCoord2f(1.0f, 1.0f); glVertex2i(1, 0);
			glTexCoord2f(1.0f, 0.0f); glVertex2i(1, 1);
			glTexCoord2f(0.0f, 0.0f); glVertex2i(0, 1);
			glEnd();

			glDisable(GL_TEXTURE_2D);
		}

		ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
		display.present(window);
	}

	delete main_window;

	// Cleanup
	// [If using SDL_MAIN_USE_CALLBACKS: all code below would likely be your SDL_AppQuit() function]
	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplSDL3_Shutdown();
	ImGui::DestroyContext();
	SDL_GL_DestroyContext(gl_context);
	SDL_DestroyWindow(window);
	SDL_Quit();

	return 0;
}

