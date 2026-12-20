#include "menu.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>

#include "imgui/imgui.h"
#include "imgui/imgui_internal.h" // ImGuiSelectableFlags_SelectOnNav
#include <SDL3/SDL.h>

#include "../chips/dipswitch.h"
#include "../chips/input.h"
#include "../game_config.h"
#include "../game_list.h"
#include "logo.h"

static const ImVec4 WARNING_COLOR(1.f, 0.7f, 0.3f, 1.f);

// What an INPUT_INFO of a game is about
struct Control {
	enum Type { PADDLE_HORIZONTAL, PADDLE_VERTICAL, WHEEL, THROTTLE, JOYSTICK, BUTTONS, COIN, START } type;
	int index; // of the settings

	int player() const { return type == COIN || type == START ? 0 : index + 1; }
};

static std::optional<Control> find_control(const ChipDesc* chip) {
	static const struct { const ChipDesc* chip; Control control; } CONTROLS[] = {
		{ chip_PADDLE1_HORIZONTAL_INPUT, { Control::PADDLE_HORIZONTAL, 0 } },
		{ chip_PADDLE2_HORIZONTAL_INPUT, { Control::PADDLE_HORIZONTAL, 1 } },
		{ chip_PADDLE3_HORIZONTAL_INPUT, { Control::PADDLE_HORIZONTAL, 2 } },
		{ chip_PADDLE4_HORIZONTAL_INPUT, { Control::PADDLE_HORIZONTAL, 3 } },
		{ chip_PADDLE1_VERTICAL_INPUT, { Control::PADDLE_VERTICAL, 0 } },
		{ chip_PADDLE2_VERTICAL_INPUT, { Control::PADDLE_VERTICAL, 1 } },
		{ chip_PADDLE3_VERTICAL_INPUT, { Control::PADDLE_VERTICAL, 2 } },
		{ chip_PADDLE4_VERTICAL_INPUT, { Control::PADDLE_VERTICAL, 3 } },
		{ chip_WHEEL1_INPUT, { Control::WHEEL, 0 } },
		{ chip_WHEEL2_INPUT, { Control::WHEEL, 1 } },
		{ chip_WHEEL3_INPUT, { Control::WHEEL, 2 } },
		{ chip_WHEEL4_INPUT, { Control::WHEEL, 3 } },
		{ chip_THROTTLE1_INPUT, { Control::THROTTLE, 0 } },
		{ chip_JOYSTICK1_INPUT, { Control::JOYSTICK, 0 } },
		{ chip_JOYSTICK2_INPUT, { Control::JOYSTICK, 1 } },
		{ chip_BUTTONS1_INPUT, { Control::BUTTONS, 0 } },
		{ chip_BUTTONS2_INPUT, { Control::BUTTONS, 1 } },
		{ chip_BUTTONS3_INPUT, { Control::BUTTONS, 2 } },
		{ chip_BUTTONS4_INPUT, { Control::BUTTONS, 3 } },
		{ chip_BUTTONS5_INPUT, { Control::BUTTONS, 4 } },
		{ chip_BUTTONS6_INPUT, { Control::BUTTONS, 5 } },
		{ chip_COIN_INPUT, { Control::COIN, 0 } },
		{ chip_START_INPUT, { Control::START, 0 } },
	};
	for(const auto& c : CONTROLS)
		if(c.chip == chip) return c.control;
	return {};
}

// For "show all", in the same format as those of the games
static const InputDesc ALL_INPUTS[] = {
	INPUT_INFO(COIN_INPUT, {{ 1, 2, 3, 4 }}, "Coins")
	INPUT_INFO(COIN_INPUT, {{ 5 }}, "Dollar bill")
	INPUT_INFO(START_INPUT, {{ 1, 2 }}, "Start")
	INPUT_INFO(PADDLE1_HORIZONTAL_INPUT, "Paddle, horizontal")
	INPUT_INFO(PADDLE1_VERTICAL_INPUT, "Paddle, vertical")
	INPUT_INFO(JOYSTICK1_INPUT, "Joystick")
	INPUT_INFO(WHEEL1_INPUT, "Wheel")
	INPUT_INFO(THROTTLE1_INPUT, "Throttle")
	INPUT_INFO(BUTTONS1_INPUT, {{ 1, 2, 3 }}, "Buttons")
	INPUT_INFO(PADDLE2_HORIZONTAL_INPUT, "Paddle, horizontal")
	INPUT_INFO(PADDLE2_VERTICAL_INPUT, "Paddle, vertical")
	INPUT_INFO(JOYSTICK2_INPUT, "Joystick")
	INPUT_INFO(WHEEL2_INPUT, "Wheel")
	INPUT_INFO(BUTTONS2_INPUT, {{ 1, 2, 3 }}, "Buttons")
	INPUT_INFO(PADDLE3_HORIZONTAL_INPUT, "Paddle, horizontal")
	INPUT_INFO(PADDLE3_VERTICAL_INPUT, "Paddle, vertical")
	INPUT_INFO(WHEEL3_INPUT, "Wheel")
	INPUT_INFO(BUTTONS3_INPUT, {{ 1, 2 }}, "Buttons")
	INPUT_INFO(PADDLE4_HORIZONTAL_INPUT, "Paddle, horizontal")
	INPUT_INFO(PADDLE4_VERTICAL_INPUT, "Paddle, vertical")
	INPUT_INFO(WHEEL4_INPUT, "Wheel")
	INPUT_INFO(BUTTONS4_INPUT, {{ 1, 2 }}, "Buttons")
	INPUT_INFO(BUTTONS5_INPUT, {{ 1 }}, "Button")
	INPUT_INFO(BUTTONS6_INPUT, {{ 1 }}, "Button")
	InputDesc(nullptr, nullptr)
};

static const char* player_name(int player) {
	static const char* const NAMES[] = { "Coin / Start", "Player 1", "Player 2", "Player 3", "Player 4", "Player 5", "Player 6" };
	return NAMES[player];
}

// The players first, then coins and start buttons
template<typename F>
static void for_each_player(const InputDesc* inputs, F f) {
	for(int player : { 1, 2, 3, 4, 5, 6, 0 }) {
		std::vector<const InputDesc*> result;
		for(auto i = inputs; i && i->chip; i++)
			if(auto control = find_control(i->chip); control && control->player() == player) result.push_back(i);
		if(!result.empty()) f(player, result);
	}
}

struct Key {
	std::string name;
	KeyAssignment* key;
	bool allow_axis = true; // of a joystick
};

static std::vector<Key> get_keys(const InputDesc& desc, Settings::Input& settings) {
	const auto control = find_control(desc.chip);
	if(!control) return {};

	auto pins = [&](std::initializer_list<uint8_t> all) {
		std::vector<uint8_t> result;
		for(auto p : desc.pins) if(p) result.push_back(p);
		return result.empty() ? std::vector<uint8_t>(all) : result;
	};

	std::vector<Key> keys;
	switch(control->type) {
	case Control::PADDLE_HORIZONTAL: {
		auto& p = settings.paddle[control->index];
		if(p.use_keyboard) keys = { { "Left", &p.left, false }, { "Right", &p.right, false } };
		break;
	}
	case Control::PADDLE_VERTICAL: {
		auto& p = settings.paddle[control->index];
		if(p.use_keyboard) keys = { { "Up", &p.up, false }, { "Down", &p.down, false } };
		break;
	}
	case Control::WHEEL: {
		auto& w = settings.wheel[control->index];
		if(w.use_keyboard) keys = { { "Left", &w.left }, { "Right", &w.right } };
		break;
	}
	case Control::THROTTLE:
		keys = { { "Throttle", &settings.throttle[control->index].key } };
		break;
	case Control::JOYSTICK: {
		auto& j = settings.joystick[control->index];
		for(auto pin : pins({ Joystick::UP, Joystick::DOWN, Joystick::LEFT, Joystick::RIGHT }))
			switch(pin) {
			case Joystick::UP: keys.push_back({ "Up", &j.up }); break;
			case Joystick::DOWN: keys.push_back({ "Down", &j.down }); break;
			case Joystick::LEFT: keys.push_back({ "Left", &j.left }); break;
			case Joystick::RIGHT: keys.push_back({ "Right", &j.right }); break;
			}
		break;
	}
	case Control::BUTTONS: {
		auto& b = settings.buttons[control->index];
		KeyAssignment* const buttons[] = { &b.button1, &b.button2, &b.button3 };
		for(auto pin : pins({ 1, 2, 3 }))
			if(pin <= std::size(buttons)) keys.push_back({ std::format("Button {}", pin), buttons[pin - 1] });
		break;
	}
	case Control::COIN: {
		auto& c = settings.coin_start;
		KeyAssignment* const coins[] = { &c.coin1, &c.coin2, &c.coin3, &c.coin4, &c.dollar };
		for(auto pin : pins({ 1 }))
			if(pin <= std::size(coins)) keys.push_back({ pin == 5 ? std::string("Dollar bill") : std::format("Coin {}", pin), coins[pin - 1] });
		break;
	}
	case Control::START: {
		auto& c = settings.coin_start;
		KeyAssignment* const buttons[] = { &c.start1, &c.start2 };
		for(auto pin : pins({ 1 }))
			if(pin <= std::size(buttons)) keys.push_back({ std::format("Start {}", pin), buttons[pin - 1] });
		break;
	}
	}
	return keys;
}

static bool control_uses_mouse(const InputDesc& desc, const Settings::Input& settings) {
	const auto control = find_control(desc.chip);
	if(!control) return false;
	switch(control->type) {
	case Control::PADDLE_HORIZONTAL:
	case Control::PADDLE_VERTICAL: {
		const auto& p = settings.paddle[control->index];
		return p.use_mouse && !(p.use_joystick && p.joystick_mode == Settings::Input::JOYSTICK_ABSOLUTE);
	}
	case Control::WHEEL: return settings.wheel[control->index].use_mouse;
	default: return false;
	}
}

static bool control_uses_joystick(const InputDesc& desc, const Settings::Input& settings) {
	const auto control = find_control(desc.chip);
	return control && (control->type == Control::PADDLE_HORIZONTAL || control->type == Control::PADDLE_VERTICAL) && settings.paddle[control->index].use_joystick;
}

bool Menu::uses_mouse(const GameDesc& game, const Settings& settings) {
	if(!settings.num_mice) return false;
	for(auto i = game.desc->input; i && i->chip; i++)
		if(control_uses_mouse(*i, settings.input)) return true;
	return false;
}

// All chips of a game, also on its boards
template<typename F>
static void for_each_chip(const CircuitDesc* desc, F f) {
	for(const ChipInstance& c : desc->get_chips()) f(c);
	for(const SubcircuitDesc& s : desc->get_sub_circuits())
		for(const ChipInstance& c : s.desc()->get_chips()) f(c);
}

Menu::Menu(Settings& settings, Input& input, Actions actions) : settings(settings), input(input), actions(std::move(actions)) {
	for(int i = 0; i < game_list_size; i++)
		if(settings.last_game == game_list[i].command_line) selected = i;
}

Menu::~Menu() = default;

void Menu::set_style(float scale) {
	ImGui::StyleColorsDark();
	ImGuiStyle& style = ImGui::GetStyle();
	style.WindowRounding = style.PopupRounding = 6.f;
	style.FrameRounding = style.GrabRounding = 3.f;
	style.FramePadding = ImVec2(6, 4);
	style.ScaleAllSizes(scale);
	style.FontScaleDpi = scale;
}

const GameDesc& Menu::current_game() const {
	return running ? *running : game_list[selected];
}

void Menu::show_games(std::string new_message) {
	message = std::move(new_message);
	game_problems.clear();
	for(int i = 0; i < game_list_size; i++) {
		game_problems.push_back(RomDesc::check(game_list[i].desc));
		if(&game_list[i] == running) selected = i;
	}
	scroll_to_selected = true;
	screen = Screen::GAMES;
}

void Menu::game_started(const GameDesc& game, std::vector<std::string> rom_problems) {
	running = &game;
	settings.last_game = game.command_line;
	problems = std::move(rom_problems);
	screen = problems.empty() ? Screen::NONE : Screen::ROM_PROBLEMS;
}

void Menu::open_settings() {
	settings_parent = screen;
	screen = Screen::SETTINGS;
}

void Menu::toggle() {
	switch(screen) {
	case Screen::NONE:
		screen = Screen::PAUSE;
		break;
	case Screen::PAUSE:
	case Screen::ROM_PROBLEMS:
		screen = Screen::NONE;
		break;
	case Screen::GAMES:
		if(running) screen = Screen::PAUSE;
		break;
	case Screen::SETTINGS:
		settings.save();
		screen = settings_parent;
		break;
	}
}

void Menu::start_assignment(KeyAssignment& key, bool allow_axis) {
	assigning = &key;
	assign_axis = allow_axis;
	axes.clear();
	for(int j = 0; j < input.getNumJoysticks(); j++) {
		axes.emplace_back();
		for(int a = 0; a < input.getNumJoystickAxes(j); a++) axes.back().push_back(input.getJoystickAxis(j, a));
	}
}

bool Menu::process_event(const SDL_Event& event) {
	if(!assigning) return false;

	auto assign = [&](const KeyAssignment& key) {
		*assigning = key;
		assigning = nullptr;
		return true;
	};

	switch(event.type) {
	case SDL_EVENT_KEY_DOWN:
		if(event.key.repeat) return true;
		if(event.key.scancode == SDL_SCANCODE_ESCAPE) {
			assigning = nullptr;
			return true;
		}
		return assign({ KeyAssignment::KEYBOARD, event.key.scancode });
	case SDL_EVENT_MOUSE_BUTTON_DOWN:
		assigning = nullptr;
		return true;
	case SDL_EVENT_WINDOW_FOCUS_LOST:
		assigning = nullptr;
		return false;
	case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
		if(const int joystick = input.findJoystick(event.jbutton.which); joystick >= 0)
			return assign({ KeyAssignment::JOYSTICK_BUTTON, event.jbutton.button, (unsigned)joystick });
		return false;
	case SDL_EVENT_JOYSTICK_AXIS_MOTION: {
		const int joystick = input.findJoystick(event.jaxis.which), axis = event.jaxis.axis, value = event.jaxis.value;
		if(!assign_axis || joystick < 0 || joystick >= (int)axes.size() || axis >= (int)axes[joystick].size()) return false;
		// Triggers are at one end if they are not pressed
		if(std::abs(value) < 16384 || std::abs(value - axes[joystick][axis]) < 16384) return false;
		return assign({ KeyAssignment::JOYSTICK_AXIS, unsigned(axis << 1 | (value > 0)), (unsigned)joystick });
	}
	default:
		return false;
	}
}

// Each screen is a window in the center
static void begin_screen(const char* name, ImVec2 size_in_em) {
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	const float em = ImGui::GetFontSize();
	ImVec2 size(size_in_em.x * em, size_in_em.y * em); // 0: as needed
	size.x = std::min(size.x, viewport->WorkSize.x);
	size.y = std::min(size.y, viewport->WorkSize.y);
	ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::Begin(name, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking);
}

static void title(const char* text) {
	ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.5f);
	ImGui::TextUnformatted(text);
	ImGui::PopFont();
	ImGui::Spacing();
}

static ImVec2 button_size() {
	return ImVec2(ImGui::GetFontSize() * 10, 0);
}

void Menu::draw(float scale, bool allow_gamepad) {
	if(!is_open()) {
		popup_was_open = false;
		return;
	}

	// B on a gamepad, unless it closes a list
	const bool back = allow_gamepad && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) && !popup_was_open && !assigning;

	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImGui::GetBackgroundDrawList()->AddRectFilled(viewport->Pos, ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y), IM_COL32(0, 0, 0, 160));

	switch(screen) {
	case Screen::GAMES:
		draw_games(scale);
		break;
	case Screen::PAUSE: draw_pause(); break;
	case Screen::SETTINGS: draw_settings(); break;
	case Screen::ROM_PROBLEMS: draw_rom_problems(); break;
	default: break;
	}

	popup_was_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
	if(back) toggle();
}

// Above the list of games, if there is enough space
void Menu::draw_logo(float scale, float dialog_height) {
	const int width = logo_data[0x12], height = logo_data[0x16];
	const unsigned char* pixels = logo_data + 0x36; // of a BMP, so the last line is the first one
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	const float size = std::floor(3 * scale);
	const float top = viewport->Pos.y + (viewport->Size.y - dialog_height) / 4 - height * size / 2;
	if(top < viewport->Pos.y) return;

	const float left = std::floor(viewport->GetCenter().x - width * size / 2);
	auto draw_list = ImGui::GetBackgroundDrawList();
	for(int y = 0; y < height; y++)
		for(int x = 0; x < width; x++) {
			const unsigned char* p = pixels + ((height - 1 - y) * width + x) * 3;
			const ImVec2 pos(left + x * size, std::floor(top) + y * size);
			if(p[0] | p[1] | p[2]) draw_list->AddRectFilled(pos, ImVec2(pos.x + size, pos.y + size), IM_COL32(p[2], p[1], p[0], 255));
		}
}

void Menu::draw_games(float scale) {
	// All games fit without scrolling, if the window is large enough
	const ImGuiStyle& style = ImGui::GetStyle();
	const float em = ImGui::GetFontSize();
	const float list_height = (game_list_size + 1) * (em + 2 * style.CellPadding.y) + 4 * scale; // with headers and border
	const float title_height = 1.5f * em + 3 * style.ItemSpacing.y + (message.empty() ? 0 : ImGui::GetTextLineHeightWithSpacing());
	const float buttons_height = ImGui::GetFrameHeight() + 3 * style.ItemSpacing.y;
	const float height = list_height + title_height + buttons_height + 2 * style.WindowPadding.y;
	if(!running) draw_logo(scale, height);

	begin_screen("Games", ImVec2(62, height / em));
	title("Games");
	if(!message.empty()) ImGui::TextColored(WARNING_COLOR, "%s", message.c_str());

	const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
	bool start = false;

	if(ImGui::BeginTable("list", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter, ImVec2(ImGui::GetContentRegionAvail().x * 0.52f, -footer))) {
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableSetupColumn("Title", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Manufacturer", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableSetupColumn("Year", ImGuiTableColumnFlags_WidthFixed);
		ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
		ImGui::TableHeadersRow();
		ImGui::PopItemFlag();
		for(int i = 0; i < game_list_size; i++) {
			const GameDesc& g = game_list[i];
			const bool incomplete = !game_problems[i].empty() && selected != i; // gray is not readable on the highlight
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			if(incomplete) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
			if(scroll_to_selected && selected == i) ImGui::SetKeyboardFocusHere(); // so that the arrow keys start there
			if(ImGui::Selectable(g.name, selected == i, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick | (ImGuiSelectableFlags)ImGuiSelectableFlags_SelectOnNav)) {
				selected = i;
				start = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)
					|| ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false);
			}
			if(scroll_to_selected && selected == i) ImGui::SetScrollHereY();
			ImGui::TableNextColumn(); ImGui::TextUnformatted(g.manufacturer);
			ImGui::TableNextColumn(); ImGui::Text("%u", g.year);
			if(incomplete) ImGui::PopStyleColor();
		}
		scroll_to_selected = false;
		ImGui::EndTable();
	}

	ImGui::SameLine();
	ImGui::BeginChild("controls", ImVec2(0, -footer), ImGuiChildFlags_None, ImGuiWindowFlags_NoNav);
	draw_controls(game_list[selected]);
	ImGui::EndChild();

	ImGui::Spacing();
	if(ImGui::Button("Start", button_size())) start = true;
	ImGui::SameLine();
	if(running) {
		if(ImGui::Button("Back", button_size())) toggle();
	} else {
		if(ImGui::Button("Settings", button_size())) open_settings();
		ImGui::SameLine();
		if(ImGui::Button("Quit", button_size())) actions.quit();
	}
	ImGui::End();

	if(start) actions.start_game(game_list[selected]);
}

void Menu::draw_controls(const GameDesc& game) {
	const int index = int(&game - game_list);
	if(!game_problems[index].empty()) {
		ImGui::PushStyleColor(ImGuiCol_Text, WARNING_COLOR);
		ImGui::TextUnformatted("ROMs are missing or wrong:");
		for(const auto& p : game_problems[index]) ImGui::TextWrapped("%s", p.c_str());
		ImGui::PopStyleColor();
		ImGui::Spacing();
	}

	for_each_player(game.desc->input, [&](int player, const std::vector<const InputDesc*>& inputs) {
		ImGui::SeparatorText(player_name(player));
		if(!ImGui::BeginTable("inputs", 2, ImGuiTableFlags_SizingStretchSame)) return;
		for(auto i : inputs) {
			std::string keys;
			auto add = [&](const std::string& name) { keys += (keys.empty() ? "" : " / ") + name; };
			for(const auto& k : get_keys(*i, settings.input)) add(k.key->name());
			if(control_uses_mouse(*i, settings.input)) add("Mouse");
			if(control_uses_joystick(*i, settings.input)) add("Joystick");
			ImGui::TableNextRow();
			ImGui::TableNextColumn(); ImGui::TextWrapped("%s", i->info);
			ImGui::TableNextColumn(); ImGui::TextWrapped("%s", keys.empty() ? "None" : keys.c_str());
		}
		ImGui::EndTable();
	});
}

void Menu::draw_pause() {
	begin_screen("Pause", ImVec2(0, 0));
	title(running->name);

	const ImVec2 size(ImGui::GetFontSize() * 16, ImGui::GetFrameHeight() * 1.3f);
	if(ImGui::Button("Resume", size)) {
		settings.pause = false;
		screen = Screen::NONE;
	}
	ImGui::SetItemDefaultFocus();
	if(ImGui::Button("Reset", size)) {
		actions.reset_game();
		settings.pause = false;
		screen = Screen::NONE;
	}
	if(ImGui::Button("Change game", size)) show_games();
	if(ImGui::Button("Settings", size)) open_settings();
	if(ImGui::Button(settings.fullscreen ? "Leave fullscreen###fullscreen" : "Fullscreen###fullscreen", size)) actions.set_fullscreen(!settings.fullscreen);
	if(ImGui::Button(debugger_enabled ? "Restart without debugger###debugger" : "Restart with debugger###debugger", size)) {
		actions.toggle_debugger();
		settings.pause = false;
		screen = Screen::NONE;
	}
	if(ImGui::Button("Quit", size)) actions.quit();
	ImGui::End();
}

void Menu::draw_rom_problems() {
	begin_screen("ROMs", ImVec2(40, 0));
	title(running->name);
	ImGui::TextWrapped("The game will not work correctly, its ROMs are missing or wrong:");
	ImGui::Spacing();
	for(const auto& p : problems) {
		ImGui::Bullet();
		ImGui::TextWrapped("%s", p.c_str());
	}
	ImGui::Spacing();
	ImGui::TextWrapped("The zip files belong in the folder \"roms\" beside dice.exe.");
	ImGui::Spacing();
	if(ImGui::Button("Change game", button_size())) show_games();
	ImGui::SetItemDefaultFocus();
	ImGui::SameLine();
	if(ImGui::Button("Continue anyway", button_size())) screen = Screen::NONE;
	ImGui::End();
}

void Menu::draw_settings() {
	begin_screen("Settings", ImVec2(52, 34));
	title("Settings");

	const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
	if(ImGui::BeginTabBar("tabs")) {
		auto tab = [&](const char* name, void (Menu::*draw)()) {
			if(!ImGui::BeginTabItem(name)) return;
			ImGui::BeginChild(name, ImVec2(0, -footer), ImGuiChildFlags_NavFlattened);
			ImGui::Spacing();
			(this->*draw)();
			ImGui::EndChild();
			ImGui::EndTabItem();
		};
		tab("Game", &Menu::draw_game_settings);
		tab("Input", &Menu::draw_input_settings);
		tab("Audio", &Menu::draw_audio_settings);
		tab("Video", &Menu::draw_video_settings);
		ImGui::EndTabBar();
	}

	ImGui::Spacing();
	if(ImGui::Button("Back", button_size())) toggle();
	ImGui::End();
}

void Menu::draw_game_settings() {
	const GameDesc& game = current_game();
	if(config_game != &game) {
		config = std::make_unique<GameConfig>(game.desc, game.command_line); // also loads them
		config_game = &game;
	}

	ImGui::SeparatorText(game.name);
	ImGui::PushItemWidth(ImGui::GetFontSize() * 18);
	bool found = false, changed = false;
	for_each_chip(game.desc, [&](const ChipInstance& chip) {
		ImGui::PushID((const void*)chip.custom_data);
		if(GameConfig::isDipswitch(chip.chip)) {
			found = true;
			auto& d = *(DipswitchBase*)chip.custom_data;
			const auto names = d.getSettings();
			const char* current = d.state < d.settingsSize() && names[d.state] ? names[d.state] : "?";
			if(ImGui::BeginCombo(d.desc, current)) {
				for(unsigned i = 0; i < d.settingsSize(); i++) {
					if(!names[i]) continue;
					ImGui::PushID(i);
					if(ImGui::Selectable(names[i], d.state == i)) {
						d.state = i;
						changed = true;
					}
					if(d.state == i) ImGui::SetItemDefaultFocus();
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
		} else if(GameConfig::isPotentiometer(chip.chip)) {
			found = true;
			auto& p = *(PotentiometerBase*)chip.custom_data;
			const double range = p.max_val - p.min_val;
			float percent = range ? float((p.current_val - p.min_val) / range * 100) : 0.f;
			if(ImGui::SliderFloat(p.desc, &percent, 0.f, 100.f, "%.1f%%", ImGuiSliderFlags_AlwaysClamp))
				p.current_val = p.min_val + range * percent / 100;
			changed |= ImGui::IsItemDeactivatedAfterEdit();
		}
		ImGui::PopID();
	});
	ImGui::PopItemWidth();
	if(changed) config->save();

	if(found) {
		ImGui::Spacing();
		ImGui::TextDisabled("Some of them only have an effect after a reset.");
	} else
		ImGui::TextUnformatted("This game has no settings.");
}

void Menu::key_button(KeyAssignment& key, bool allow_axis) {
	ImGui::PushID(&key);
	const bool active = assigning == &key;
	const std::string name = active ? std::string(allow_axis ? "Press a key or button..." : "Press a key...") : key.name();
	if(active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
	if(ImGui::Button((name + "###key").c_str(), ImVec2(ImGui::GetFontSize() * 13, 0)) && !assigning) start_assignment(key, allow_axis);
	if(active) ImGui::PopStyleColor();
	ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
	ImGui::BeginDisabled(key.type == KeyAssignment::NONE);
	if(ImGui::Button("X")) key = KeyAssignment::None;
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Remove");
	ImGui::PopID();
}

static void sensitivity_slider(const char* label, unsigned& value) {
	int percent = int(value + 5) / 10;
	if(ImGui::SliderInt(label, &percent, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) value = percent * 10;
}

static std::string axis_name(const char* device, unsigned index, unsigned axis) {
	if(axis < 2) return std::format("{} {}, {} axis", device, index + 1, axis ? "Y" : "X");
	return std::format("{} {}, axis {}", device, index + 1, axis + 1);
}

// For both MouseAxis and JoystickAxis
template<typename F>
static void axis_combo(const char* label, const char* device, unsigned& index, unsigned& axis, unsigned count, F num_axes) {
	if(!ImGui::BeginCombo(label, axis_name(device, index, axis).c_str())) return;
	for(unsigned i = 0; i < count; i++)
		for(unsigned a = 0; a < num_axes(i); a++) {
			const bool is_selected = i == index && a == axis;
			if(ImGui::Selectable(axis_name(device, i, a).c_str(), is_selected)) {
				index = i;
				axis = a;
			}
			if(is_selected) ImGui::SetItemDefaultFocus();
		}
	if(!count) ImGui::TextDisabled("Not connected");
	ImGui::EndCombo();
}

void Menu::draw_input(const InputDesc& desc) {
	const Control control = *find_control(desc.chip);
	auto mouse_axes = [](unsigned) { return 2u; };
	auto joystick_axes = [&](unsigned i) { return (unsigned)input.getNumJoystickAxes(i); };

	auto draw_keys = [&] {
		for(const auto& k : get_keys(desc, settings.input)) {
			key_button(*k.key, k.allow_axis);
			ImGui::SameLine();
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted(k.name.c_str());
		}
	};

	ImGui::PushID(&desc);
	ImGui::TableNextRow();
	ImGui::TableNextColumn();
	ImGui::AlignTextToFramePadding();
	ImGui::TextWrapped("%s", desc.info);
	ImGui::TableNextColumn();
	ImGui::PushItemWidth(ImGui::GetFontSize() * 13);

	if(control.type == Control::PADDLE_HORIZONTAL || control.type == Control::PADDLE_VERTICAL) {
		auto& p = settings.input.paddle[control.index];
		const bool horizontal = control.type == Control::PADDLE_HORIZONTAL;
		const bool absolute = p.use_joystick && p.joystick_mode == Settings::Input::JOYSTICK_ABSOLUTE;

		ImGui::BeginDisabled(absolute); // it overrides the others
		ImGui::Checkbox("Keyboard or buttons", &p.use_keyboard);
		if(p.use_keyboard) {
			ImGui::Indent();
			draw_keys();
			sensitivity_slider("Speed##keyboard", p.keyboard_sensitivity);
			ImGui::Unindent();
		}
		ImGui::Checkbox("Mouse", &p.use_mouse);
		if(p.use_mouse) {
			ImGui::Indent();
			auto& axis = horizontal ? p.x_axis : p.y_axis;
			axis_combo("Axis##mouse", "Mouse", axis.mouse, axis.axis, settings.num_mice, mouse_axes);
			sensitivity_slider("Sensitivity##mouse", p.mouse_sensitivity);
			ImGui::Unindent();
		}
		ImGui::EndDisabled();
		ImGui::Checkbox("Joystick", &p.use_joystick);
		if(p.use_joystick) {
			ImGui::Indent();
			auto& axis = horizontal ? p.joy_x_axis : p.joy_y_axis;
			axis_combo("Axis##joystick", "Joystick", axis.joystick, axis.axis, input.getNumJoysticks(), joystick_axes);
			if(ImGui::RadioButton("Moves the paddle", !absolute)) p.joystick_mode = Settings::Input::JOYSTICK_RELATIVE;
			if(ImGui::RadioButton("Is the position of the paddle", absolute)) p.joystick_mode = Settings::Input::JOYSTICK_ABSOLUTE;
			sensitivity_slider("Sensitivity##joystick", p.joystick_sensitivity);
			ImGui::Unindent();
		}
	} else if(control.type == Control::WHEEL) {
		auto& w = settings.input.wheel[control.index];
		ImGui::Checkbox("Keyboard or joystick", &w.use_keyboard);
		if(w.use_keyboard) {
			ImGui::Indent();
			draw_keys();
			sensitivity_slider("Speed##keyboard", w.keyboard_sensitivity);
			ImGui::Unindent();
		}
		ImGui::Checkbox("Mouse", &w.use_mouse);
		if(w.use_mouse) {
			ImGui::Indent();
			axis_combo("Axis##mouse", "Mouse", w.axis.mouse, w.axis.axis, settings.num_mice, mouse_axes);
			sensitivity_slider("Sensitivity##mouse", w.mouse_sensitivity);
			ImGui::Unindent();
		}
	} else {
		draw_keys();
		if(control.type == Control::THROTTLE) sensitivity_slider("Speed", settings.input.throttle[control.index].keyboard_sensitivity);
	}

	ImGui::PopItemWidth();
	ImGui::PopID();
}

void Menu::draw_input_settings() {
	ImGui::Checkbox("Show the controls of all games", &show_all_inputs);
	ImGui::SameLine(ImGui::GetContentRegionAvail().x - button_size().x);
	if(ImGui::Button("Use defaults", button_size())) ImGui::OpenPopup("defaults");
	if(ImGui::BeginPopup("defaults")) {
		ImGui::TextUnformatted("Reset the controls of all games?");
		if(ImGui::Button("Reset all")) {
			settings.input = Settings().input;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}

	auto begin_table = [](const char* name) {
		if(!ImGui::BeginTable(name, 2, ImGuiTableFlags_BordersInnerH)) return false;
		ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 1.f);
		ImGui::TableSetupColumn("keys", ImGuiTableColumnFlags_WidthStretch, 2.f);
		return true;
	};

	const GameDesc& game = current_game();
	if(!show_all_inputs) ImGui::TextDisabled("Controls of %s. Other games with the same kind of control share them.", game.name);
	for_each_player(show_all_inputs ? ALL_INPUTS : game.desc->input, [&](int player, const std::vector<const InputDesc*>& inputs) {
		ImGui::SeparatorText(player_name(player));
		if(!begin_table(player_name(player))) return;
		for(auto i : inputs) draw_input(*i);
		ImGui::EndTable();
	});

	ImGui::SeparatorText("DICE");
	if(begin_table("ui")) {
		auto& ui = settings.input.ui;
		for(auto [name, key] : { std::pair("Menu", &ui.menu), std::pair("Pause", &ui.pause), std::pair("Original speed on / off", &ui.throttle), std::pair("Fullscreen on / off", &ui.fullscreen) }) {
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted(name);
			ImGui::TableNextColumn();
			key_button(*key, true);
		}
		ImGui::EndTable();
	}
}

void Menu::draw_audio_settings() {
	auto& audio = settings.audio;
	ImGui::PushItemWidth(ImGui::GetFontSize() * 18);

	ImGui::Checkbox("Mute", &audio.mute);
	ImGui::BeginDisabled(audio.mute);
	int volume = int(audio.volume + 5) / 10;
	if(ImGui::SliderInt("Volume", &volume, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) audio.volume = volume * 10;
	ImGui::EndDisabled();

	auto name = [](unsigned i) { return std::format("{} Hz", Settings::Audio::FREQUENCIES[i]); };
	audio.frequency = std::min(audio.frequency, (unsigned)Settings::Audio::FREQ_96000);
	if(ImGui::BeginCombo("Sample rate", name(audio.frequency).c_str())) {
		for(unsigned i = 0; i <= Settings::Audio::FREQ_96000; i++) {
			if(ImGui::Selectable(name(i).c_str(), audio.frequency == i)) audio.frequency = i;
			if(audio.frequency == i) ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	ImGui::TextDisabled("The sample rate changes with the next reset or game.");
	ImGui::PopItemWidth();
}

void Menu::draw_video_settings() {
	auto& video = settings.video;
	ImGui::PushItemWidth(ImGui::GetFontSize() * 18);

	bool fullscreen = settings.fullscreen;
	if(ImGui::Checkbox("Fullscreen", &fullscreen)) actions.set_fullscreen(fullscreen);

	bool changed = ImGui::Checkbox("Keep the aspect ratio", &video.keep_aspect);

	static const char* const SAMPLES[] = { "Off", "2x", "4x", "8x" };
	int samples = std::min(video.multisampling, (unsigned)Settings::Video::EIGHT_X);
	if(ImGui::Combo("Multisampling", &samples, SAMPLES, (int)std::size(SAMPLES))) {
		video.multisampling = samples;
		changed = true;
	}
	if(changed) actions.video_changed();

	ImGui::Checkbox("Show the frames per second", &video.show_fps);

	bool throttle = settings.throttle;
	if(ImGui::Checkbox("Original speed", &throttle)) actions.set_throttle(throttle);
	ImGui::SetItemTooltip("Otherwise as fast as possible. Not saved");
	ImGui::PopItemWidth();
}
