//#include <phoenix.hpp>
#include <nall/platform.hpp>
#include "manymouse/manymouse.h"

using namespace nall;
//using namespace phoenix;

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
//#include "ui/audio_window.h"
//#include "ui/video_window.h"
//#include "ui/input_window.h"
//#include "ui/dipswitch_window.h"
//#include "ui/game_window.h"
//#include "ui/logo.h"

#include <set>
#include <functional>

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
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "SDL3.lib")
#endif

#define DEBUG
#undef DEBUG

static const char VERSION_STRING[] = "DICE 0.9";

struct MainWindow {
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

	// see run_until_refresh
	double refresh_rate = 60; // Hz
	int refresh = 0; // number of refreshes since the last frame
	RealTimeClock since_last_frame; // since the start of the refresh where the last frame was completed

	struct UserInterfaceState {
		bool pause, throttle, fullscreen, quit;

		static UserInterfaceState getCurrent(MainWindow& main_window) {
			return { main_window.input->getKeyPressed(main_window.settings.input.ui.pause),
					 main_window.input->getKeyPressed(main_window.settings.input.ui.throttle),
					 main_window.input->getKeyPressed(main_window.settings.input.ui.fullscreen),
					 main_window.input->getKeyPressed(main_window.settings.input.ui.quit) };
		}
	};
	UserInterfaceState prev_ui_state{ false, false, false, false };

	MainWindow(SDL_Window* window) {
		// Load config file
		auto config_path = configpath() / "dice";
		std::filesystem::create_directories(config_path);
		settings.filename = (config_path / "settings.cfg").string();
		if(Settings::use_files) settings.load();
		/*
				onClose = &Application::quit;

				// Game menu
				game_menu.setText("Game");

				new_game_item.setText("New Game...");
				new_game_item.onActivate = [&] { game_window.create(geometry().position()); };
				game_window.cancel_button.onActivate = [&] { game_window.setModal(false); game_window.setVisible(false); };

				game_window.start_button.onActivate = [&]
				{
					GameDesc& g = game_list[game_window.game_view.selection()];
					if(circuit) delete circuit;
					circuit = new Circuit(settings, *input, *video, g.desc, g.command_line);
					game_window.setModal(false);
					game_window.setVisible(false);
					onSize();
				};

				game_menu.append(new_game_item);

				end_game_item.setText("End Game");
				end_game_item.onActivate = [&]
				{
					if(circuit)
					{
						delete circuit;
						circuit = nullptr;
					}
					onSize();
				};
				game_menu.append(end_game_item);

				game_menu.append(game_sep[0]);
				pause_item.setText("Pause");
				pause_item.onToggle = [&] { settings.pause = pause_item.checked(); };
				throttle_item.setText("Throttle");
				throttle_item.setChecked(true);
				throttle_item.onToggle = [&]
				{
					settings.throttle = throttle_item.checked();
					if(settings.throttle && circuit) // Adjust rtc
					{
						uint64_t emu_time = circuit->global_time * 1000000.0 * Circuit::timescale;
						circuit->rtc += int64_t(circuit->rtc.get_usecs()) - emu_time;
					}
				};
				game_menu.append(pause_item, throttle_item);

				game_menu.append(game_sep[1]);
				exit_item.setText("Exit");
				exit_item.onActivate = onClose;
				game_menu.append(exit_item);

				append(game_menu);

				// Settings menu
				settings_menu.setText("Settings");

				audio_item.setText("Audio Settings...");
				settings_menu.append(audio_item);
				audio_item.onActivate = [&] { audio_window.create(geometry().position()); };
				audio_window.onClose = audio_window.exit_button.onActivate = [&]
				{
					mute_item.setChecked(settings.audio.mute);
					audio_window.setModal(false);
					audio_window.setVisible(false);
					if(circuit) circuit->audio.toggle_mute();
				};
				mute_item.setText("Mute Audio");
				mute_item.setChecked(settings.audio.mute);
				mute_item.onToggle = [&]
				{
					settings.audio.mute = mute_item.checked();
					if(circuit) circuit->audio.toggle_mute();
				};

				settings_menu.append(mute_item);
				settings_menu.append(settings_sep[0]);

				video_item.setText("Video Settings...");
				video_item.onActivate = [&] { video_window.create(geometry().position()); };
				status_visible_item.setText("Status Bar Visible");
				status_visible_item.setChecked(settings.video.status_visible);
				status_visible_item.onToggle = [&]
				{
					settings.video.status_visible = status_visible_item.checked();
					setStatusVisible(settings.video.status_visible);
				};
				fullscreen_item.setText("Fullscreen");
				fullscreen_item.onToggle = [&] { toggleFullscreen(fullscreen_item.checked()); };
				settings_menu.append(video_item, status_visible_item, fullscreen_item);

				settings_menu.append(settings_sep[1]);
				input_item.setText("Configure Inputs...");
				input_item.onActivate = [&] { input_window.create(geometry().position()); };
				input_window.onClose = [&]
				{
					if(input_window.active_selector) input_window.active_selector->assign(KeyAssignment::None);
					input_window.setModal(false);
					input_window.setVisible(false);
				};
				input_window.exit_button.onActivate = [&]
				{
					if(input_window.active_selector)
						input_window.active_selector->assign(KeyAssignment::None);
					else
					{
						input_window.setModal(false);
						input_window.setVisible(false);
					}
				};

				settings_menu.append(input_item);

				dipswitch_item.setText("Configure DIP Switches...");
				dipswitch_item.onActivate = [&]
				{
					int selection = 0;
					if(circuit) for(int i = 0; i < dipswitch_window.game_configs.size(); i++)
					{
						if(circuit->game_config == dipswitch_window.game_configs[i])
						{
							selection = i;
							break;
						}
					}
					dipswitch_window.create(geometry().position(), selection);
				};
				dipswitch_window.onClose = dipswitch_window.exit_button.onActivate = [&]
				{
					dipswitch_window.game_configs[dipswitch_window.current_config].save();
					dipswitch_window.setModal(false);
					dipswitch_window.setVisible(false);
				};
				settings_menu.append(settings_sep[2]);
				settings_menu.append(dipswitch_item);

				append(settings_menu);

				setStatusVisible(settings.video.status_visible);

				setBackgroundColor({0, 0, 0});
				layout.setMargin(0);
				viewport = new Viewport();
				layout.append(*viewport, {~0, ~0});
				append(layout);
		*/
		// Initialize SDL, input, etc.
		settings.num_mice = ManyMouse_Init();

		input = new Input();
		video = new Video();
		/*
				onSize = [&] {

					if((signed)geometry().height < 0 || (signed)geometry().width < 0)
						return;

					video->video_init(geometry().width, geometry().height, settings.video);

					if(circuit == nullptr)
					{
						drawLogo();
					}

					viewport->setFocused();
				};

				setTitle(VERSION_STRING);
				setFrameGeometry({(Desktop::workspace().width - 640) / 2, (Desktop::workspace().height - 480) / 2, 640, 480});
				setMenuVisible();
				setVisible();

				onSize();
		*/
	}

	~MainWindow() {
		if(save_settings) settings.save();
		if(circuit) delete circuit;
		delete video;
		delete input;
	}

	void toggleFullscreen(bool fullscreen) {
		settings.fullscreen = fullscreen;
		/*
				fullscreen_item.setChecked(fullscreen);
				setStatusVisible(!fullscreen && settings.video.status_visible);
				setMenuVisible(!fullscreen);
				setFullScreen(fullscreen);
		*/
		video->show_cursor(!fullscreen);
		//       onSize();
	}

	void drawLogo() {
		/*        glViewport(0, 0, geometry().width, geometry().height);

				glMatrixMode(GL_PROJECTION);
				glLoadIdentity();
				glOrtho(0.0, geometry().width, geometry().height, 0.0, -1.0, 1.0);
				glMatrixMode(GL_MODELVIEW);
				glLoadIdentity();

				glClearColor(0,0,0,0);
				glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);

				glEnable(GL_TEXTURE_2D);

				glBindTexture(GL_TEXTURE_2D, 0);
				glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

				unsigned logo_width = logo_data[0x12];
				unsigned logo_height = logo_data[0x16];
				int logo_x = (geometry().width - logo_width*4) / 2;
				int logo_y = (geometry().height - logo_height*4) / 2;

				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, logo_width, logo_height, 0, GL_RGB, GL_UNSIGNED_BYTE, &logo_data[0x36]);

				glBindTexture (GL_TEXTURE_2D, 0);
				glBegin(GL_QUADS);
					glColor3f(1.0, 1.0, 1.0);
					glTexCoord2f(0.0, 1.0);
					glVertex3f(logo_x + 0.0, logo_y + 0.0, 0.0);
					glTexCoord2f(1.0, 1.0);
					glVertex3f(logo_x + logo_width*4, logo_y + 0.0, 0.0);
					glTexCoord2f(1.0, 0.0);
					glVertex3f(logo_x + logo_width*4, logo_y + logo_height*4, 0.0);
					glTexCoord2f(0.0, 0.0);
					glVertex3f(logo_x + 0.0, logo_y + logo_height*4, 0.0);
				glEnd();

				video->swap_buffers();*/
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

		if(circuit && !settings.pause) {
			run_until_refresh();

			update_fps();

			//if(emu_time > 1.56e6) onClose();
		} else {
			SDL_Delay(10);
			//          if(settings.pause && statusText() != "Paused") setStatusText("Paused");
			//          else if(!settings.pause && statusText() != VERSION_STRING) setStatusText(VERSION_STRING);
			//          if(circuit == nullptr && (focused() || video_window.focused())) drawLogo();
		}
		/*
				if(input_window.active_selector)
				{
					auto key_state = Keyboard::state();

					for(unsigned i = 0; i < key_state.size(); i++)
						if(key_state[i]) input_window.active_selector->assign({KeyAssignment::KEYBOARD, i});

					//Check Joystick Events
					SDL_Event event;
					while(SDL_PollEvent(&event))
					{
						switch(event.type)
						{
						case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
							input_window.active_selector->assign({KeyAssignment::JOYSTICK_BUTTON, event.jbutton.button, (unsigned)event.jbutton.which});
							break;
						case SDL_EVENT_JOYSTICK_AXIS_MOTION:
							if(!input_window.active_selector->allow_joystick) break;
							if(abs(event.jaxis.value) > 8192)
							{
								unsigned axis = (event.jaxis.axis << 1) | (event.jaxis.value > 0);
								input_window.active_selector->assign({KeyAssignment::JOYSTICK_AXIS, axis, (unsigned)event.jaxis.which});
							}
						default:
							break;
						}
					}
				}
				else // Handle user interface inputs

				{
					UserInterfaceState ui_state = UserInterfaceState::getCurrent(*this);

					// Don't update ui inputs while main window is in the background
					if(focused())
					{
						if(ui_state.quit && !prev_ui_state.quit)
						{
							onClose();
						}
						if(ui_state.pause && !prev_ui_state.pause)
						{
							settings.pause = !settings.pause;
							pause_item.setChecked(settings.pause);
						}
						if(ui_state.fullscreen && !prev_ui_state.fullscreen)
						{
							fullscreen_item.setChecked(!settings.fullscreen);
							fullscreen_item.onToggle();
						}
						if(ui_state.throttle && !prev_ui_state.throttle)
						{
							throttle_item.setChecked(!settings.throttle);
							throttle_item.onToggle();
						}
					}

					prev_ui_state = ui_state;
				}
		*/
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
	for(int i = 2; i < argc; i++)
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
/*
	// Create GPU Device
	SDL_GPUDevice* gpu_device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_METALLIB, false, nullptr);
	if(gpu_device == nullptr) {
		printf("Error: SDL_CreateGPUDevice(): %s\n", SDL_GetError());
		return 1;
	}

	// Create SDL window graphics context
	float main_scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
	SDL_WindowFlags window_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
	SDL_Window* window = SDL_CreateWindow("Dear ImGui SDL3+SDL_GPU example", (int)(1280 * main_scale), (int)(800 * main_scale), window_flags);
	if(window == nullptr) {
		printf("Error: SDL_CreateWindow(): %s\n", SDL_GetError());
		return 1;
	}
	SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	SDL_ShowWindow(window);

	// Claim window for GPU Device
	if(!SDL_ClaimWindowForGPUDevice(gpu_device, window)) {
		printf("Error: SDL_ClaimWindowForGPUDevice(): %s\n", SDL_GetError());
		return 1;
	}
	SDL_SetGPUSwapchainParameters(gpu_device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);
*/

#if defined(__APPLE__)
	// GL 3.2 Core + GLSL 150
	const char* glsl_version = "#version 150";
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG); // Always required on Mac
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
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
	SDL_Window* window = SDL_CreateWindow("Dear ImGui SDL3+OpenGL3 example", (int)(1280 * main_scale), (int)(800 * main_scale), window_flags);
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
	if(!headless.enabled())
		SDL_ShowWindow(window);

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

//auto main_window = new MainWindow(gpu_device);
auto main_window = new MainWindow(window);

// Init main_window path/window for ROM loader
app_path = realpath(argv[0]).parent_path();

// Seed random number generator
srand(time(NULL));

bool enable_debugger = false;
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

	if(main_window->circuit)
		delete main_window->circuit;

	main_window->video->activate();

	std::vector<CircuitEntry> extra_entries;
	for(const auto& t : extra_traces)
		extra_entries.push_back(CircuitEntry(t.name.c_str(), TRACE_NORMAL, { { t.chip.c_str(), t.pin } }));
	CircuitDesc extra_desc(extra_entries);
	main_window->circuit = new Circuit(main_window->settings, *main_window->input, *main_window->video, gameDesc->desc, &extra_desc, enable_debugger, gameDesc->command_line);
	schematic.set_circuit(*main_window->circuit);
	if(time)
		main_window->circuit->run(time);
	main_window->video->deactivate();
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

if(argc > 1) {
	bool start_fullscreen = true;

	// Parse options
	for(int i = 2; i < argc; i++) {
		if(strcmp(argv[i], "-window") == 0) start_fullscreen = false;
		if(strcmp(argv[i], "-debug") == 0) enable_debugger = true;
	}

	if(headless.enabled()) {
		enable_debugger = !headless.vcd.empty() || !headless.probes.empty();
		extra_traces.insert(headless.probes.begin(), headless.probes.end());
		main_window->settings.throttle = false;
		main_window->save_settings = false;
	}

	for(const GameDesc& g : game_list) {
		if(strcmp(argv[1], g.command_line) == 0) {
			gameDesc = &g;
			main_window->toggleFullscreen(start_fullscreen);
			start_game();
		}
	}
}

// after circuit
int width, height;
SDL_GetWindowSizeInPixels(window, &width, &height);
main_window->video->video_init(width, height, main_window->settings.video); // TEST

if(headless.enabled()) {
	if(!main_window->circuit) return 1; // unknown game
	int result = run_headless(headless, *main_window->circuit, *main_window->video, width, height);
	delete main_window;
	SDL_GL_DestroyContext(gl_context);
	SDL_DestroyWindow(window);
	SDL_Quit();
	return result;
}

	// Setup Dear ImGui style
	ImGui::StyleColorsDark();
	//ImGui::StyleColorsLight();

	// Setup scaling
	ImGuiStyle& style = ImGui::GetStyle();
	style.ScaleAllSizes(main_scale);        // Bake a fixed style scale. (until we have a solution for dynamic style scaling, changing this requires resetting Style + calling this again)
	style.FontScaleDpi = main_scale;        // Set initial font scale. (using io.ConfigDpiScaleFonts=true makes this unnecessary. We leave both here for documentation purpose)

	// Setup Platform/Renderer backends
/*	ImGui_ImplSDL3_InitForSDLGPU(window);
	ImGui_ImplSDLGPU3_InitInfo init_info = {};
	init_info.Device = gpu_device;
	init_info.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(gpu_device, window);
	init_info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;                      // Only used in multi-viewports mode.
	init_info.SwapchainComposition = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;  // Only used in multi-viewports mode.
	init_info.PresentMode = SDL_GPU_PRESENTMODE_VSYNC;
	ImGui_ImplSDLGPU3_Init(&init_info);
*/
// Setup Platform/Renderer backends
	ImGui_ImplSDL3_InitForOpenGL(window, gl_context);
	ImGui_ImplOpenGL3_Init(glsl_version);

	static bool dock_initialized = false;

	// Load Fonts
	// - If fonts are not explicitly loaded, Dear ImGui will call AddFontDefault() to select an embedded font: either AddFontDefaultVector() or AddFontDefaultBitmap().
	//   This selection is based on (style.FontSizeBase * style.FontScaleMain * style.FontScaleDpi) reaching a small threshold.
	// - You can load multiple fonts and use ImGui::PushFont()/PopFont() to select them.
	// - If a file cannot be loaded, AddFont functions will return a nullptr. Please handle those errors in your code (e.g. use an assertion, display an error and quit).
	// - Read 'docs/FONTS.md' for more instructions and details.
	// - Use '#define IMGUI_ENABLE_FREETYPE' in your imconfig file to use FreeType for higher quality font rendering.
	// - Remember that in C/C++ if you want to include a backslash \ in a string literal you need to write a double backslash \\ !
	//style.FontSizeBase = 20.0f;
	//io.Fonts->AddFontDefaultVector();
	//io.Fonts->AddFontDefaultBitmap();
	//io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\segoeui.ttf");
	//io.Fonts->AddFontFromFileTTF("../../misc/fonts/DroidSans.ttf");
	//io.Fonts->AddFontFromFileTTF("../../misc/fonts/Roboto-Medium.ttf");
	//io.Fonts->AddFontFromFileTTF("../../misc/fonts/Cousine-Regular.ttf");
	//ImFont* font = io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\ArialUni.ttf");
	//IM_ASSERT(font != nullptr);

	// Our state
	bool show_demo_window = true;
	bool show_another_window = false;
	ImVec4 clear_color = ImVec4(0.f, 0.f, 0.f, 1.00f);

	// Main loop
	bool done = false;
	while(!done) {
		// Poll and handle events (inputs, window resize, etc.)
		// You can read the io.WantCaptureMouse, io.WantCaptureKeyboard flags to tell if dear imgui wants to use your inputs.
		// - When io.WantCaptureMouse is true, do not dispatch mouse input data to your main application, or clear/overwrite your copy of the mouse data.
		// - When io.WantCaptureKeyboard is true, do not dispatch keyboard input data to your main application, or clear/overwrite your copy of the keyboard data.
		// Generally you may always pass all inputs to dear imgui, and hide them from your application based on those two flags.
		// [If using SDL_MAIN_USE_CALLBACKS: call ImGui_ImplSDL3_ProcessEvent() from your SDL_AppEvent() function]
		SDL_Event event;
		while(SDL_PollEvent(&event)) {
			ImGui_ImplSDL3_ProcessEvent(&event);
			if(event.type == SDL_EVENT_QUIT)
				done = true;
			if(event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window))
				done = true;
			if(event.type == SDL_EVENT_WINDOW_RESIZED && event.window.windowID == SDL_GetWindowID(window))
				main_window->video->video_init(event.window.data1, event.window.data2, main_window->settings.video);
		}

		main_window->refresh_rate = display.refresh_rate;
		main_window->input->keyboard_captured = io.WantTextInput;
		if(!enable_debugger || state == running)
			main_window->run();

		// [If using SDL_MAIN_USE_CALLBACKS: all code below would likely be your SDL_AppIterate() function]
		if(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
			SDL_Delay(10);
			continue;
		}

		// Start the Dear ImGui frame
//		ImGui_ImplSDLGPU3_NewFrame();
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
		static bool show_debugger = true;
		if(ImGui::IsKeyPressed(ImGuiKey_F9, false))
			show_debugger = !show_debugger;

		// Keep the debugger windows below the FPS
		if(enable_debugger && show_debugger) {
			ImGui::BeginViewportSideBar("##fps", viewport, ImGuiDir_Up, ImGui::GetFrameHeight(), ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings);
			ImGui::End();
		}

		// Submit dockspace
		ImGui::DockSpaceOverViewport(dockspace_id, viewport, ImGuiDockNodeFlags_PassthruCentralNode);

		if(enable_debugger && show_debugger) {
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
/*
		// 1. Show the big demo window (Most of the sample code is in ImGui::ShowDemoWindow()! You can browse its code to learn more about Dear ImGui!).
		if(show_demo_window)
			ImGui::ShowDemoWindow(&show_demo_window);

		// 2. Show a simple window that we create ourselves. We use a Begin/End pair to create a named window.
		{
			static float f = 0.0f;
			static int counter = 0;

			ImGui::Begin("Hello, world!");                          // Create a window called "Hello, world!" and append into it.

			ImGui::Text("This is some useful text.");               // Display some text (you can use a format strings too)
			ImGui::Checkbox("Demo Window", &show_demo_window);      // Edit bools storing our window open/close state
			ImGui::Checkbox("Another Window", &show_another_window);

			ImGui::SliderFloat("float", &f, 0.0f, 1.0f);            // Edit 1 float using a slider from 0.0f to 1.0f
			ImGui::ColorEdit3("clear color", (float*)&clear_color); // Edit 3 floats representing a color

			if(ImGui::Button("Button"))                            // Buttons return true when clicked (most widgets return true when edited/activated)
				counter++;
			ImGui::SameLine();
			ImGui::Text("counter = %d", counter);

			ImGui::Text("Application average %.3f ms/frame (%.1f FPS)", 1000.0f / io.Framerate, io.Framerate);
			ImGui::End();
		}

		// 3. Show another simple window.
		if(show_another_window) {
			ImGui::Begin("Another Window", &show_another_window);   // Pass a pointer to our bool variable (the window will have a closing button that will clear the bool when clicked)
			ImGui::Text("Hello from another window!");
			if(ImGui::Button("Close Me"))
				show_another_window = false;
			ImGui::End();
		}
*/
		ImVec2 size(io.DisplaySize);
		ImVec2 origin(0, 0);
/*
		// Keep aspect ratio
		bool horizontal = true;
		if(main_window->video->desc->orientation == ROTATE_90 || main_window->video->desc->orientation == ROTATE_270)
			horizontal = false;

		if(main_window->settings.video.keep_aspect) {
			if(horizontal) {
				if(size.x > 4 * size.y / 3) {
					origin.x = (size.x - 4 * size.y / 3) / 2;
					size.x = 4 * size.y / 3;
				} else if(size.y > 3 * size.x / 4) {
					origin.y = (size.y - 3 * size.x / 4) / 2;
					size.y = 3 * size.x / 4;
				}
			} else { // vertical
				if(size.x > 3 * size.y / 4) {
					origin.x = (size.x - 3 * size.y / 4) / 2;
					size.x = 3 * size.y / 4;
				} else if(size.y > 4 * size.x / 3) {
					origin.y = (size.y - 4 * size.x / 3) / 2;
					size.y = 4 * size.x / 3;
				}
			}
		}

		const auto& data = main_window->video->get_data();
		auto draw_list = ImGui::GetBackgroundDrawList();
		if(data.scanline_time && data.v_size) {
			//draw_list->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32_BLACK);
			switch(main_window->video->desc->orientation) {
			case ROTATE_0:
				for(const auto& pixel : data.pixels)
					draw_list->AddRectFilled(ImVec2(origin.x + pixel.start_time * size.x / data.scanline_time, origin.y + pixel.v_pos * size.y / data.v_size), ImVec2(origin.x + pixel.end_time * size.x / data.scanline_time + 1, origin.y + (pixel.v_pos + 1) * size.y / data.v_size), pixel.color);
				break;
			case ROTATE_90:
				for(const auto& pixel : data.pixels)
					draw_list->AddRectFilled(ImVec2(origin.x + size.x - pixel.v_pos * size.x / data.v_size, origin.y + pixel.start_time * size.y / data.scanline_time), ImVec2(origin.x + size.x - (pixel.v_pos + 1) * size.x / data.v_size, origin.y + pixel.end_time * size.y / data.scanline_time + 1), pixel.color);
				break;
			case ROTATE_180:
				break;
			case ROTATE_270:
				break;
			}
		}
*/
		// FPS, on top of everything
		if(main_window->circuit) {
			const bool is_paused = enable_debugger && state != running;
			const auto text = is_paused ? std::string("Paused") : main_window->fps < 0 ? std::string("FPS: -") : std::format("FPS: {}", main_window->fps);
			const ImVec2 pos(viewport->Pos.x + style.FramePadding.x, viewport->Pos.y + style.FramePadding.y);
			const ImVec2 text_size = ImGui::CalcTextSize(text.c_str());
			auto fps_draw_list = ImGui::GetForegroundDrawList(viewport);
			fps_draw_list->AddRectFilled(viewport->Pos, ImVec2(pos.x + text_size.x + style.FramePadding.x, pos.y + text_size.y + style.FramePadding.y), IM_COL32(0, 0, 0, 200));
			fps_draw_list->AddText(pos, IM_COL32_WHITE, text.c_str());
		}

		// Rendering
		ImGui::Render();
		glViewport(0, 0, (int)io.DisplaySize.x, (int)io.DisplaySize.y);
		glClearColor(clear_color.x * clear_color.w, clear_color.y * clear_color.w, clear_color.z * clear_color.w, clear_color.w);
		glClear(GL_COLOR_BUFFER_BIT);

		if(main_window->video->get_output()) {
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

/*
		ImDrawData draw_data = *ImGui::GetDrawData();
		const bool is_minimized = (draw_data.DisplaySize.x <= 0.0f || draw_data.DisplaySize.y <= 0.0f);

		SDL_GPUCommandBuffer* command_buffer = SDL_AcquireGPUCommandBuffer(gpu_device); // Acquire a GPU command buffer

		SDL_GPUTexture* swapchain_texture;
		SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, window, &swapchain_texture, nullptr, nullptr); // Acquire a swapchain texture

		if(swapchain_texture != nullptr && !is_minimized) {
			// This is mandatory: call ImGui_ImplSDLGPU3_PrepareDrawData() to upload the vertex/index buffer!
			ImGui_ImplSDLGPU3_PrepareDrawData(&draw_data, command_buffer);

			// Setup and start a render pass
			SDL_GPUColorTargetInfo target_info = {};
			target_info.texture = swapchain_texture;
			target_info.clear_color = SDL_FColor{ clear_color.x, clear_color.y, clear_color.z, clear_color.w };
			target_info.load_op = SDL_GPU_LOADOP_CLEAR;
			target_info.store_op = SDL_GPU_STOREOP_STORE;
			target_info.mip_level = 0;
			target_info.layer_or_depth_plane = 0;
			target_info.cycle = false;
			SDL_GPURenderPass* render_pass = SDL_BeginGPURenderPass(command_buffer, &target_info, 1, nullptr);

			// Render ImGui
			ImGui_ImplSDLGPU3_RenderDrawData(&draw_data, command_buffer, render_pass);

			SDL_EndGPURenderPass(render_pass);
		}

		// Submit the command buffer
		SDL_SubmitGPUCommandBuffer(command_buffer);
*/
	}

	delete main_window;

	// Cleanup
	// [If using SDL_MAIN_USE_CALLBACKS: all code below would likely be your SDL_AppQuit() function]
//	SDL_WaitForGPUIdle(gpu_device);
	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplSDL3_Shutdown();
//	ImGui_ImplSDLGPU3_Shutdown();
	ImGui::DestroyContext();
/*
	SDL_ReleaseWindowFromGPUDevice(gpu_device, window);
	SDL_DestroyGPUDevice(gpu_device);
*/
	SDL_GL_DestroyContext(gl_context);
	SDL_DestroyWindow(window);
	SDL_Quit();

	return 0;

#ifdef DEBUG
	printf("chip size:%d\n", sizeof(Chip));
	if(main_window.circuit) printf("chips: %d\n", main_window.circuit->chips.size());
	uint64_t total_event_count = 0;
	uint64_t total_loop_count[8] = { 0 };
	for(int i = 0; main_window.circuit && i < main_window.circuit->chips.size(); i++) {
		total_event_count += main_window.circuit->chips[i]->total_event_count;
		printf("%p LUT=%llx, event_count=%lld, act_count=%lld, state=%d act_out:%d cyc_time:%lld act_time:%lld, max_cyc:%lld max_sub:%lld\n",
			main_window.circuit->chips[i],
			(uint32_t)main_window.circuit->chips[i]->lut_data,
			main_window.circuit->chips[i]->total_event_count,
			main_window.circuit->chips[i]->activation_count,
			main_window.circuit->chips[i]->state,
			main_window.circuit->chips[i]->active_outputs,
			main_window.circuit->chips[i]->cycle_time,
			main_window.circuit->chips[i]->activation_time,
			main_window.circuit->chips[i]->max_cycle_length,
			main_window.circuit->chips[i]->max_subcycle_length);
		main_window.circuit->chips[i]->print_input_events();
		main_window.circuit->chips[i]->print_output_events();
		for(int j = 0; j < 8; j++) {
			printf("loop_count%d:%lld, ", j, main_window.circuit->chips[i]->loop_count[j]);
			total_loop_count[j] += main_window.circuit->chips[i]->loop_count[j];
		}
		printf("\n");
	}
	printf("total event count:%lld\n", total_event_count);
	for(int j = 0; j < 8; j++) {
		printf("total_loop_count%d:%lld, ", j, total_loop_count[j]);
	}
	printf("\n");
#endif

	return 0;
}

