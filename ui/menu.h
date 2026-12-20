#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../settings.h"

union SDL_Event;
struct GameConfig;
struct GameDesc;
struct InputDesc;
class Input;

// The user interface outside of the debugger: list of games, pause menu and settings.
// Drawn over the picture of the paused game.
class Menu {
public:
	// Called while drawing, so anything that replaces the circuit should wait until the next frame
	struct Actions {
		std::function<void(const GameDesc&)> start_game;
		std::function<void()> reset_game;
		std::function<void()> toggle_debugger; // also restarts the game
		std::function<void()> video_changed;
		std::function<void(bool)> set_fullscreen, set_throttle;
		std::function<void()> quit;
	};

	Menu(Settings& settings, Input& input, Actions actions);
	~Menu();

	bool debugger_enabled = false;

	bool is_open() const { return screen != Screen::NONE; }
	bool is_assigning() const { return assigning != nullptr; } // waiting for a key

	void show_games(std::string message = {});
	void game_started(const GameDesc& game, std::vector<std::string> rom_problems);
	void toggle(); // opens the pause menu, or goes back to where we came from

	bool process_event(const SDL_Event& event); // true: it was for an assignment, nobody else should see it
	void draw(float scale, bool allow_gamepad); // false: a button was already used for something else in this frame

	static void set_style(float scale);
	static bool uses_mouse(const GameDesc& game, const Settings& settings);

private:
	enum class Screen { NONE, GAMES, PAUSE, SETTINGS, ROM_PROBLEMS };

	Settings& settings;
	Input& input;
	Actions actions;

	Screen screen = Screen::NONE;
	Screen settings_parent = Screen::PAUSE;
	const GameDesc* running = nullptr;
	bool popup_was_open = false; // in the last frame, e.g. a list of choices

	// List of games
	int selected = 0;
	bool scroll_to_selected = false;
	std::string message;
	std::vector<std::vector<std::string>> game_problems; // of their ROMs
	std::vector<std::string> problems; // of the running game

	// Settings
	std::unique_ptr<GameConfig> config; // DIP switches and potentiometers of config_game
	const GameDesc* config_game = nullptr;
	bool show_all_inputs = false;
	KeyAssignment* assigning = nullptr;
	bool assign_axis = false;             // also allow an axis of a joystick
	std::vector<std::vector<int>> axes;   // of each joystick, when the assignment started

	const GameDesc& current_game() const; // running or selected
	void open_settings();
	void start_assignment(KeyAssignment& key, bool allow_axis);
	void key_button(KeyAssignment& key, bool allow_axis);

	void draw_logo(float scale, float dialog_height);
	void draw_games(float scale);
	void draw_controls(const GameDesc& game);
	void draw_pause();
	void draw_rom_problems();
	void draw_settings();
	void draw_game_settings();
	void draw_input_settings();
	void draw_input(const InputDesc& desc);
	void draw_audio_settings();
	void draw_video_settings();
};
