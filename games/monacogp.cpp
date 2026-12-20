/* Monaco GP, by Sega, 1979 */

#pragma warning(disable: 4146 4267 4101 4018 4244 4099)

#include "../circuit_desc.h"
#include "../circuit.h"
#include "monacogp_sound.h"
#include "../log.h"

#include <filesystem>
#include <fstream>

// TODO
// - V counts 0x008-0x0ff, then 0x1f0-0x1ff, that doesn't seem right

// schematic https://www.arcade-museum.com/manuals-videogames/M/MonacoGPStandModel4200445_00004.pdf

// Not on the boards: swallows pulses that are too short for a 7474 (datasheet minimum: 30ns clock/clear),
// because the emulated 7474 reacts to pulses of any length.
static CHIP_LOGIC(PULSE_FILTER) { pin[2] = pin[1]; }
static CHIP_DESC(PULSE_FILTER) = {
	CHIP_START(PULSE_FILTER)
		INPUT_PINS(1) OUTPUT_PIN(2)
		OUTPUT_DELAY_NS(25.0, 25.0),
	CHIP_DESC_END
};

// Not on the boards: IC52 on B77, which counts the dots of the player's car, is a ripple counter. After the last dot, its
// lower bits are 0 up to 54 ns before the higher ones close the window (IC62), so dots of the car were visible again, as a
// dark line below it. Real machines don't show it. A filter doesn't help, some real dots are shorter (73 ns). So delay the
// picture a bit more than that and cut it off when the window closes. The delay also removes gaps of up to
// 64 ns in the car. Only for the video mixer, not for accidents.
// Inputs: 1-4 (/PLAYER, body, tires, blue), 9 (window closed), outputs: 5-8
template<int N> static CHIP_LOGIC(PLAYER_DELAY) { pin[i1 + N - 1] = pin[N]; }
template<int N> static CHIP_LOGIC(PLAYER_WINDOW) { pin[4 + N] = pin[i1 + N - 1] | pin[9]; }
static CHIP_DESC(PLAYER_WINDOW) = {
	CHIP_START(PLAYER_DELAY<1>) INPUT_PINS(1) OUTPUT_PIN(i1) OUTPUT_DELAY_NS(68.0, 68.0),
	CHIP_START(PLAYER_DELAY<2>) INPUT_PINS(2) OUTPUT_PIN(i2) OUTPUT_DELAY_NS(68.0, 68.0),
	CHIP_START(PLAYER_DELAY<3>) INPUT_PINS(3) OUTPUT_PIN(i3) OUTPUT_DELAY_NS(68.0, 68.0),
	CHIP_START(PLAYER_DELAY<4>) INPUT_PINS(4) OUTPUT_PIN(i4) OUTPUT_DELAY_NS(68.0, 68.0),
	CHIP_START(PLAYER_WINDOW<1>) INPUT_PINS(i1, 9) OUTPUT_PIN(5) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_START(PLAYER_WINDOW<2>) INPUT_PINS(i2, 9) OUTPUT_PIN(6) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_START(PLAYER_WINDOW<3>) INPUT_PINS(i3, 9) OUTPUT_PIN(7) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_START(PLAYER_WINDOW<4>) INPUT_PINS(i4, 9) OUTPUT_PIN(8) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_DESC_END
};

// Not on the boards: bus shared by two chips, e.g. PROMs (B78 IC12, IC17). Disabled outputs are high.
// Inputs: 1-8 and 9-16, outputs: 17-24
template<int BIT> static CHIP_LOGIC(PROM_BUS) { pin[17 + BIT] = pin[1 + BIT] & pin[9 + BIT]; }
static CHIP_DESC(PROM_BUS) = {
	CHIP_START(PROM_BUS<0>) INPUT_PINS(1,  9) OUTPUT_PIN(17) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_START(PROM_BUS<1>) INPUT_PINS(2, 10) OUTPUT_PIN(18) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_START(PROM_BUS<2>) INPUT_PINS(3, 11) OUTPUT_PIN(19) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_START(PROM_BUS<3>) INPUT_PINS(4, 12) OUTPUT_PIN(20) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_START(PROM_BUS<4>) INPUT_PINS(5, 13) OUTPUT_PIN(21) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_START(PROM_BUS<5>) INPUT_PINS(6, 14) OUTPUT_PIN(22) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_START(PROM_BUS<6>) INPUT_PINS(7, 15) OUTPUT_PIN(23) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_START(PROM_BUS<7>) INPUT_PINS(8, 16) OUTPUT_PIN(24) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_DESC_END
};

// Not on the boards: the gas pedal has two light barriers, so it has four positions.
// Position (0-100) is updated by THROTTLE1_INPUT, outputs: 1 = ACCE.CONT.A, 2 = ACCE.CONT.B
static double pedal_pos = 0.0;
static Throttle1Desc throttle_desc(&pedal_pos);

extern CUSTOM_LOGIC( clock );

template<int OUTPUT> static CUSTOM_LOGIC( pedal ) {
	static constexpr int A[4] = { 1, 0, 0, 1 }, B[4] = { 1, 1, 0, 0 };
	const int step = std::clamp(int(pedal_pos / 25.0), 0, 3);
	if((OUTPUT == 1 ? A : B)[step] != chip->output)
		chip->pending_event = chip->circuit->queue_push(chip, 0);
}
static CHIP_DESC(PEDAL) = {
	CUSTOM_CHIP_START(&clock) OUTPUT_DELAY_MS(5.0, 5.0) OUTPUT_PIN(i1),
	CUSTOM_CHIP_START(&pedal<1>) INPUT_PINS(i1) OUTPUT_PIN(1),
	CUSTOM_CHIP_START(&pedal<2>) INPUT_PINS(i1) OUTPUT_PIN(2),
	CHIP_DESC_END
};

// Not on the boards: the tachometer of the cockpit cabinet (the upright has none) and the gear.
// It shows the voltage that controls the pitch of the engine (sound board, sheet D-3, IC50 pin 8 -> IC49 pin 14 -> pad H).
// That part of the sheet is simulated here again, see monacogp_sound.h, because the sound has its own thread, and the
// picture would have to wait for it.
// The other end of the meter is at pad 7 (IC47 pin 6), which is only connected to ground while the engine can be heard.
// Inputs: 1-4 (S-ACCE.A-D), 5 (SHIFT, high in high gear), 6 (/COIN IN), 7 (/GAME), 8 (/S-ACCI)
class Tachometer
{
public:
	static CUSTOM_LOGIC( update );

	// 1: full scale. The meter has 15K and 750 uA (note on sheet D-3)
	float get_value(uint64_t time) { advance(time); return float(needle / (15e3 * 750e-6)); }
	bool is_high_gear() const { return (inputs >> 4) & 1; }

private:
	static constexpr double STEP = 1e-3;         // seconds
	static constexpr double OPAMP_MAX = 10.5;    // LM324 with 12 V
	static constexpr double DIODE_VOLTAGE = 0.5;
	static constexpr double NEEDLE_TIME = 0.1;   // inertia of the needle, a guess

	uint32_t inputs = 0;
	uint64_t last_time = 0;
	double capacitor = 0, needle = 0;            // C62, and the voltage that the needle shows

	// MY CAR SOUND ON, like IC60 on sheet D-4
	bool is_engine_on() const {
		const bool coin_in = !((inputs >> 5) & 1), game = !((inputs >> 6) & 1), accident = !((inputs >> 7) & 1);
		return coin_in && !(game && accident);
	}
	void advance(uint64_t time);
};
static Tachometer tachometer;

CUSTOM_LOGIC( Tachometer::update )
{
	Tachometer& t = *(Tachometer*)chip->custom_data;
	chip->state = PASSIVE;
	t.advance(chip->circuit->global_time);
	chip->inputs ^= mask;
	t.inputs = chip->inputs;
}

void Tachometer::advance(uint64_t time)
{
	if(time < last_time) { capacitor = needle = 0; last_time = 0; } // the circuit was restarted

	// R294-R298: 4 bits to analog. Low is a bit more than 0 V, because of the pull-ups with 1K
	static constexpr double BITS[] = { 1 / 390e3, 1 / 220e3, 1 / 100e3, 1 / 51e3 }, R298 = 1 / 390e3;
	double current = R298, sum = R298;
	for(int i = 0; i < 4; i++) {
		sum += BITS[i];
		current += BITS[i] * ((inputs >> i) & 1 ? 1 : 0.02);
	}
	const double speed = std::min(12 * current / sum, OPAMP_MAX);

	for(double left = (time - last_time) * Circuit::timescale; left > 0; left -= STEP) {
		const double step = std::min(left, STEP);

		// C62 is charged by R300, below speed 8 also by R302 (IC54), and discharged by R299 and D21 as well
		double conductance = 1 / 150e3, target = speed / 150e3;
		if(!((inputs >> 3) & 1)) { conductance += 1 / 68.3e3; target += speed / 68.3e3; }
		if(capacitor > speed + DIODE_VOLTAGE) { conductance += 1 / 33e3; target += (speed + DIODE_VOLTAGE) / 33e3; }
		target /= conductance;
		capacitor += (target - capacitor) * (1 - std::exp(-step * conductance / 47e-6));

		// R301, R303: in high gear, the engine is slower at the same speed
		const double voltage = capacitor * (is_high_gear() ? 470. / (470 + 220) : 1);
		needle += ((is_engine_on() ? voltage : 0) - needle) * (1 - std::exp(-step / NEEDLE_TIME));
	}
	last_time = time;
}

static CHIP_DESC(TACHOMETER) = {
	CUSTOM_CHIP_START(&Tachometer::update) INPUT_PINS(1, 2, 3, 4, 5, 6, 7, 8),
	CHIP_DESC_END
};

// The LEDs, arranged like on the cabinet. Rows: 1ST-5TH, score, players / 10s of the time, ranking / 1s of the time
static LedDisplay create_led_display() {
	using enum LedDisplay::Panel;
	static constexpr LedDisplay::Color white{ 0.85f, 0.85f, 0.85f }, red{ 0.75f, 0.f, 0.1f }, blue{ 0.1f, 0.35f, 0.85f };
	LedDisplay d;

	auto group = [&](LedDisplay::Panel panel, float y, float height, float text_x, const char* text) {
		d.boxes.push_back({ panel, 1.5f, y, 38.f, height, 0.5f, blue });
		d.boxes.push_back({ panel, 3.f, y + 1.5f, 35.f, 4.f, 0.f, red });
		d.texts.push_back({ panel, text_x, y + 2.2f, 2.6f, text, white });
	};
	auto number = [&](LedDisplay::Panel panel, float x, float y, float height, int row, int first_column, int num_digits) {
		for(int i = 0; i < num_digits; i++)
			d.digits.push_back({ panel, x + i * height * 0.85f, y, height, row, first_column - i });
	};

	group(LEFT, 3.f, 19.f, 15.f, "SCORE");
	number(LEFT, 7.5f, 10.5f, 9.f, 5, 3, 4);

	group(LEFT, 26.f, 19.f, 16.f, "TIME");
	number(LEFT, 14.5f, 33.5f, 9.f, 6, 0, 1);
	number(LEFT, 22.2f, 33.5f, 9.f, 7, 0, 1);

	group(LEFT, 49.f, 29.f, 12.8f, "RANKING");
	number(LEFT, 5.f, 57.f, 7.f, 6, 3, 3);
	d.texts.push_back({ LEFT, 24.5f, 58.f, 2.f, "PLAYERS", white });
	d.texts.push_back({ LEFT, 24.5f, 61.f, 2.f, "TO DATE", white });
	number(LEFT, 5.f, 68.f, 7.f, 7, 3, 3);
	d.texts.push_back({ LEFT, 24.5f, 70.5f, 2.f, "RANKING", white });

	group(RIGHT, 3.f, 62.f, 5.f, "TODAY'S BEST 5");
	static constexpr const char* names[] = { "1ST", "2ND", "3RD", "4TH", "5TH" };
	for(int i = 0; i < 5; i++) {
		d.texts.push_back({ RIGHT, 4.f, 13.5f + i * 11.f, 3.f, names[i], white });
		number(RIGHT, 13.5f, 11.5f + i * 11.f, 7.f, i, 3, 4);
	}

	// The dial is like on a cockpit cabinet, also that L is above H on the shifter. The machine has no lamps for the gear
	d.boxes.push_back({ RIGHT, 1.5f, 68.f, 38.f, 29.f, 0.5f, blue });
	d.gauges.push_back({ RIGHT, 15.5f, 82.5f, 12.5f, 120.f, 12, "RPM X1000", [](uint64_t time) { return tachometer.get_value(time); } });
	d.texts.push_back({ RIGHT, 30.1f, 71.5f, 2.2f, "GEAR", white });
	d.lamps.push_back({ RIGHT, 29.5f, 86.f, 8.f, 8.f, "H", { 1.f, 0.55f, 0.05f }, [] { return tachometer.is_high_gear(); } });
	d.lamps.push_back({ RIGHT, 29.5f, 76.f, 8.f, 8.f, "L", { 0.1f, 0.85f, 0.2f }, [] { return !tachometer.is_high_gear(); } });
	return d;
}
static LedDisplay b97_led_display = create_led_display();

static CapacitorDesc b97_c1_desc(P_FARAD(470));
static Ram2111Desc b97_10f_desc, b97_11f_desc, b97_11e_desc, b97_11h_desc; // scores of the last 256 games, one digit each

static DipswitchDesc b97_save_desc("savescores", "Save high scores", 1, "Off", "On");

// Not on the boards: keeps the scores and the number of players in a text file. The real machine forgets them without power.
// During the reset after power on, the board fills the RAM with the score 0, and stops at any address. So the scores are
// loaded at the end of the reset. The file has them from the oldest to the newest one, the next game overwrites the oldest.
// The counter for the players (10B, 10C, 10D) is set with additional clock pulses, and another one starts the search for
// the best 5 scores, which the board only does after a game.
// Inputs: 1 (clock for both, after a game), 2 (reset, high at power on)
// Outputs: 3 (clock for the players with additional pulses), 4 (clock for the search with an additional pulse)
class ScoreMemory
{
public:
	static CUSTOM_LOGIC( update );
	static CUSTOM_LOGIC( start_search );

private:
	static constexpr double START_DELAY = 1e-3;     // after the reset
	static constexpr double SEARCH_DELAY = 5e-3;    // after the pulses for the players
	static constexpr double PULSE = 1e-6;
	static constexpr Ram2111Desc* RAMS[] = { &b97_10f_desc, &b97_11f_desc, &b97_11e_desc, &b97_11h_desc }; // 1s first

	std::filesystem::path filename;                 // empty: off
	std::vector<int> scores;                        // from the file, the oldest one first
	int players = 0, pulses = 0;                    // pulses: still to do
	bool ready = false;                             // the scores are in the RAM

	static std::filesystem::path get_filename(const Circuit& circuit);
	void load();
	void write_ram() const;
	void save() const;
};
static ScoreMemory score_memory;

CUSTOM_LOGIC( ScoreMemory::update )
{
	ScoreMemory& m = *(ScoreMemory*)chip->custom_data;
	chip->state = PASSIVE;

	if(!mask) { // initialization
		m = {};
		m.filename = get_filename(*chip->circuit);
		if(!m.filename.empty()) {
			m.load();
			chip->circuit->on_close.push_back([&m] { m.save(); });
		}
		return;
	}

	chip->inputs ^= mask;
	const bool clock = chip->inputs & 1, reset = chip->inputs & 2;
	if(mask == 1 && !clock && !reset) m.players = (m.players + 1) % 1000;
	if(mask == 2 && !reset && !m.ready && !m.filename.empty()) {
		m.write_ram();
		m.ready = true;
		if(m.pulses) chip->pending_event = chip->circuit->queue_push(chip, uint64_t(START_DELAY / Circuit::timescale));
	}
	if(mask == 4) { // our own output, a bit later
		if(!chip->output) m.pulses--;
		if(m.pulses) chip->pending_event = chip->circuit->queue_push(chip, uint64_t(PULSE / Circuit::timescale));
	}
}

CUSTOM_LOGIC( ScoreMemory::start_search )
{
	const ScoreMemory& m = *(ScoreMemory*)chip->custom_data;
	chip->state = PASSIVE;
	if(!mask) return;

	chip->inputs ^= mask;
	const bool reset = chip->inputs & 1;
	if(mask == 1 && !reset && !m.scores.empty())
		chip->pending_event = chip->circuit->queue_push(chip, uint64_t(SEARCH_DELAY / Circuit::timescale));
	if(mask == 2 && chip->output) // our own output, a bit later
		chip->pending_event = chip->circuit->queue_push(chip, uint64_t(PULSE / Circuit::timescale));
}

std::filesystem::path ScoreMemory::get_filename(const Circuit& circuit)
{
	if(!Settings::keep_scores) return {};
	if(!Settings::scores_file.empty()) return Settings::scores_file;
	if(!((DipswitchBase*)&b97_save_desc)->state) return {};
	return circuit.game_config.filename.parent_path() / "monacogp_scores.txt";
}

void ScoreMemory::load()
{
	if(!std::filesystem::exists(filename)) return;

	std::ifstream file(filename);
	std::string word;
	bool valid = bool(file >> word >> players) && word == "players" && players >= 0 && players <= 999;
	for(int score; valid && file >> score; scores.push_back(score))
		valid = score >= 0 && score <= 9999;
	if(!valid || !file.eof()) {
		log_print("ERROR: {} is damaged, the high scores are not loaded and won't be saved", to_utf8(filename));
		filename.clear();
		scores.clear();
		players = 0;
		return;
	}

	pulses = players;
	log_print("Loaded {} scores from {}", scores.size(), to_utf8(filename));
}

void ScoreMemory::write_ram() const
{
	// Not at the last address: in its first pass (9999), the search starts after it
	const int count = std::min<int>(scores.size(), 255);
	for(int i = 0; i < count; i++) {
		int score = scores[scores.size() - 1 - i]; // the newest one first
		for(Ram2111Desc* ram : RAMS) {
			ram->data[(RAMS[0]->last_write - 1 - i) & 0xff] = score % 10;
			score /= 10;
		}
	}
}

void ScoreMemory::save() const
{
	if(!ready) return; // quit during the reset

	// First to another file, so that the old one stays if something goes wrong
	std::filesystem::path temp = filename;
	temp += ".tmp";
	std::ofstream file(temp);
	file << "players " << players << "\n";
	for(int i = 1; i <= 256; i++) {
		int score = 0;
		for(int digit = 3; digit >= 0; digit--) score = score * 10 + RAMS[digit]->data[(RAMS[0]->last_write + i) & 0xff];
		if(score) file << score << "\n"; // 0 is the same as an empty place
	}
	file.close();

	std::error_code error;
	if(file) std::filesystem::rename(temp, filename, error);
	if(!file || error) log_print("ERROR: can't write {}", to_utf8(filename));
}

template<int FROM, int TO> static CHIP_LOGIC(SCORE_MEMORY_FEEDBACK) { pin[TO] = pin[FROM]; }
template<int TO, int PULSES> static CHIP_LOGIC(SCORE_MEMORY_CLOCK) { pin[TO] = pin[1] ^ pin[PULSES]; }
static CHIP_DESC(SCORE_MEMORY) = {
	CUSTOM_CHIP_START(&ScoreMemory::update) INPUT_PINS(1, 2, i2) OUTPUT_PIN(i1),
	CHIP_START(SCORE_MEMORY_FEEDBACK<i1, i2>) INPUT_PINS(i1) OUTPUT_PIN(i2) OUTPUT_DELAY_NS(10.0, 10.0),
	CHIP_START(SCORE_MEMORY_CLOCK<3, i1>) INPUT_PINS(1, i1) OUTPUT_PIN(3) OUTPUT_DELAY_NS(1.0, 1.0),
	CUSTOM_CHIP_START(&ScoreMemory::start_search) INPUT_PINS(2, i4) OUTPUT_PIN(i3),
	CHIP_START(SCORE_MEMORY_FEEDBACK<i3, i4>) INPUT_PINS(i3) OUTPUT_PIN(i4) OUTPUT_DELAY_NS(10.0, 10.0),
	CHIP_START(SCORE_MEMORY_CLOCK<4, i3>) INPUT_PINS(1, i3) OUTPUT_PIN(4) OUTPUT_DELAY_NS(1.0, 1.0),
	CHIP_DESC_END
};

static Wheel1Desc wheel_desc;
static CapacitorDesc b99_c4_desc(U_FARAD(1), 220); // R3

// B78 IC18, only the second half is used: C4, R16
static Mono74123Desc b78_ic18_desc(K_OHM(47), U_FARAD(1.5), K_OHM(47), U_FARAD(1.5));

// B77 IC26, the timer. One count takes 0.9 to 1.2 seconds, depending on VR1
static Astable555Desc b77_ic26_desc(K_OHM(5.0 + 3.3), K_OHM(12), U_FARAD(47)); // VR1 + R5, R4, C5
static PotentimeterAstable555Desc b77_vr1_desc("playtime", "Play Time", K_OHM(5.0 + 3.3), K_OHM(3.3), K_OHM(10.0 + 3.3), b77_ic26_desc);

static Mono74123Desc b77_ic1_desc(K_OHM(47), U_FARAD(4.7), K_OHM(47), U_FARAD(4.7)); // R3, C2, R2, C1
static Mono74123Desc b77_ic43_desc(K_OHM(47), U_FARAD(10), K_OHM(47), U_FARAD(15)); // R11, C20, R10, C18
// C19 is 470 uF, but then the game ignores coins for 6 seconds after each start
static Mono74123Desc b77_ic38_desc(K_OHM(47), U_FARAD(4.7), K_OHM(47), U_FARAD(0.1)); // R9, C19, R8, C15
static Mono74123Desc b77_ic119_desc(K_OHM(47), U_FARAD(10), K_OHM(47), U_FARAD(10)); // R19, C33, R16, C30
static Mono74123Desc b77_ic120_desc(K_OHM(47), U_FARAD(220), K_OHM(47), U_FARAD(220)); // R20, C34, R17, C31
static Mono74123Desc b77_ic121_desc(K_OHM(47), U_FARAD(100), K_OHM(47), U_FARAD(100)); // R21, C35, R18, C32
static Mono74123Desc b77_ic49_desc(K_OHM(47), U_FARAD(100), K_OHM(47), U_FARAD(22)); // R13, C24, R12, C21

static CapacitorDesc b77_power_desc(N_FARAD(10)); // not on the board: the supply voltage rises after power on, about 1 us
static CapacitorDesc b77_470p_desc(P_FARAD(470)); // swallows glitches: C3, C17, C23, C26, C29, C39, C41, C42, C66
// C28 and C43 are 470 pF, too, but with that CAPACITOR takes 54 ns instead of about 26 ns. Cars in area 3 and the third car
// were switched off so late that the beginning of their picture was visible again below them, as a dark line
static CapacitorDesc b77_car_enable_desc(P_FARAD(225));
static CapacitorDesc b77_c40_desc(P_FARAD(680));
static CapacitorDesc b77_c16_desc(P_FARAD(330));
static CapacitorDesc b77_c10_desc(U_FARAD(0.1), 560 + 100); // RA1 + RA2
static CapacitorDesc b77_c14_desc(U_FARAD(47), 560 + 100); // charged through RA1 + RA2
static CapacitorDesc b77_c25_desc(P_FARAD(1000), 220); // R15
static CapacitorDesc b77_c27_desc(P_FARAD(1000), 220); // R14

static DipswitchDesc b77_sw1_desc("plays", "Plays per coin", 0, "1 Coin 1 Play", "1 Coin 2 Plays");

// from https://github.com/mamedev/mame/blob/master/src/mame/sega/monacogp.cpp
static RomDesc ic59_desc("monacogp", "pra125.ic59", 0x7a66ed4c);
static RomDesc ic65_desc("monacogp", "pra126.ic65", 0x5d7a8f12);
static RomDesc ic71_desc("monacogp", "pra127.ic71", 0xff31eb01);
static RomDesc ic77_desc("monacogp", "pra127.ic77", 0x8ffdc2f0);
static RomDesc ic84_desc("monacogp", "pra128.ic84", 0xdde29dea);
static RomDesc ic91_desc("monacogp", "pra129.ic91", 0x7b18af26);
static RomDesc ic98_desc("monacogp", "pra130.ic98", 0x9ef1913b);
static RomDesc ic111_desc("monacogp", "pra132.ic111", 0x6b8ad9bc);

static RomDesc ic12_desc("monacogp", "pra140.ic12", 0x48e9971b);
static RomDesc ic17_desc("monacogp", "pra141.ic17", 0x99934236);
static RomDesc ic30_desc("monacogp", "pra138.ic30", 0x058e53cf);
static RomDesc ic51_desc("monacogp", "pra139.ic51", 0xe8ba0794);
static RomDesc ic64_desc("monacogp", "pra133.ic64", 0xd50641d9);
static RomDesc ic99_desc("monacogp", "pra136.ic99", 0xecc5d1a2);
static RomDesc ic106_desc("monacogp", "pra135.ic106", 0x986eda32);
static RomDesc ic113_desc("monacogp", "pra134.ic113", 0x8ebd50bb);
static RomDesc ic120_desc("monacogp", "pra137.ic120", 0xddd9004e);

static RomDesc ic21_desc("monacogp", "prm40.ic21", 0x87d12d57); // oscillator board
// Sound board
static Mono74123Desc b98_explosion_desc(K_OHM(47), U_FARAD(4.7), K_OHM(47), U_FARAD(4.7)); // IC61 (R360, C76, R372, C86), IC69 (R373, C87)
static Mono74123Desc b98_ic58_desc(K_OHM(47), U_FARAD(47), K_OHM(47), U_FARAD(47)); // only one half is used
static Mono74123Desc b98_ic59_desc(K_OHM(10), U_FARAD(2.2), K_OHM(10), U_FARAD(2.2)); // R259, C75, R371, C85
static Mono74123Desc b98_note_desc(K_OHM(47), U_FARAD(3.3), K_OHM(47), U_FARAD(3.3)); // R358, C74
static CapacitorDesc b98_c46_desc(P_FARAD(1000)); // with R267
static RomDesc b98_ic21_desc("monacogp", "prm40.ic21", 0x87d12d57);

static RomDesc ic105_desc("monacogp", "prm39.ic105", 0x6acfa0da);
static RomDesc ic115_desc("monacogp", "prm38.ic115", 0x82dd0a0f);

static AUDIO_DESC( monacogp )
	AUDIO_GAIN(16.0)
	AUDIO_SPEAKER_CONFIG(MONO)
AUDIO_DESC_END

// A monitor can't show pulses that are much shorter than a dot (140 ns). There are many of them, e.g. when a PROM needs longer
// for its next address than the multiplexer behind it (30 ns), or because the mixer switches a car off faster than it switches
// the road on (50 ns). They made dark lines in the scenery and at the end of the cars. The shortest real ones are the 7 MHz dots
// of extended play with 62 ns, so the limit must stay below that.
static VIDEO_DESC( monacogp )
	VIDEO_ORIENTATION(ROTATE_90)
    VIDEO_MONITOR_TYPE(RGB)
	VIDEO_MIN_PULSE_NS(60)
VIDEO_DESC_END

static INPUT_DESC( monacogp )
	INPUT_INFO(COIN_INPUT, {{ 1 }}, "Insert Coin")
	INPUT_INFO(COIN_INPUT, {{ 2 }}, "Test (Free Game)")
	INPUT_INFO(START_INPUT, {{ 1 }}, "Second Play (1 Coin 2 Plays)")
	INPUT_INFO(THROTTLE1_INPUT, "Accelerate")
	INPUT_INFO(WHEEL1_INPUT, "Steer")
	INPUT_INFO(BUTTONS1_INPUT, {{ 2 }}, "Low Gear")
	INPUT_INFO(BUTTONS1_INPUT, {{ 3 }}, "High Gear")
INPUT_DESC_END


/**************************************************************************
    Board Prefixes
**************************************************************************/
#define B77 "B77."
#define B78 "B78."
#define B97 "B97."
#define B98 "B98."
#define B99 "B99."

#define icX "UNKNOWN"

#define ic1 "IC1"
#define ic2 "IC2"
#define ic3 "IC3"
#define ic4 "IC4"
#define ic5 "IC5"
#define ic6 "IC6"
#define ic7 "IC7"
#define ic8 "IC8"
#define ic9 "IC9"
#define ic10 "IC10"
#define ic11 "IC11"
#define ic12 "IC12"
#define ic13 "IC13"
#define ic14 "IC14"
#define ic15 "IC15"
#define ic16 "IC16"
#define ic17 "IC17"
#define ic18 "IC18"
#define ic19 "IC19"
#define ic20 "IC20"
#define ic21 "IC21"
#define ic22 "IC22"
#define ic23 "IC23"
#define ic24 "IC24"
#define ic25 "IC25"
#define ic26 "IC26"
#define ic27 "IC27"
#define ic28 "IC28"
#define ic29 "IC29"
#define ic30 "IC30"
#define ic31 "IC31"
#define ic32 "IC32"
#define ic33 "IC33"
#define ic34 "IC34"
#define ic35 "IC35"
#define ic36 "IC36"
#define ic37 "IC37"
#define ic38 "IC38"
#define ic39 "IC39"
#define ic40 "IC40"
#define ic41 "IC41"
#define ic42 "IC42"
#define ic43 "IC43"
#define ic44 "IC44"
#define ic45 "IC45"
#define ic46 "IC46"
#define ic47 "IC47"
#define ic48 "IC48"
#define ic49 "IC49"
#define ic50 "IC50"
#define ic51 "IC51"
#define ic52 "IC52"
#define ic53 "IC53"
#define ic54 "IC54"
#define ic55 "IC55"
#define ic56 "IC56"
#define ic57 "IC57"
#define ic58 "IC58"
#define ic59 "IC59"
#define ic60 "IC60"
#define ic61 "IC61"
#define ic62 "IC62"
#define ic63 "IC63"
#define ic64 "IC64"
#define ic65 "IC65"
#define ic66 "IC66"
#define ic67 "IC67"
#define ic68 "IC68"
#define ic69 "IC69"
#define ic70 "IC70"
#define ic71 "IC71"
#define ic72 "IC72"
#define ic73 "IC73"
#define ic74 "IC74"
#define ic75 "IC75"
#define ic76 "IC76"
#define ic77 "IC77"
#define ic78 "IC78"
#define ic79 "IC79"
#define ic80 "IC80"
#define ic81 "IC81"
#define ic82 "IC82"
#define ic83 "IC83"
#define ic84 "IC84"
#define ic85 "IC85"
#define ic86 "IC86"
#define ic87 "IC87"
#define ic88 "IC88"
#define ic89 "IC89"
#define ic90 "IC90"
#define ic91 "IC91"
#define ic92 "IC92"
#define ic93 "IC93"
#define ic94 "IC94"
#define ic95 "IC95"
#define ic96 "IC96"
#define ic97 "IC97"
#define ic98 "IC98"
#define ic99 "IC99"
#define ic100 "IC100"
#define ic101 "IC101"
#define ic102 "IC102"
#define ic103 "IC103"
#define ic104 "IC104"
#define ic105 "IC105"
#define ic106 "IC106"
#define ic107 "IC107"
#define ic108 "IC108"
#define ic109 "IC109"
#define ic110 "IC110"
#define ic111 "IC111"
#define ic112 "IC112"
#define ic113 "IC113"
#define ic114 "IC114"
#define ic115 "IC115"
#define ic116 "IC116"
#define ic117 "IC117"
#define ic118 "IC118"
#define ic119 "IC119"
#define ic120 "IC120"
#define ic121 "IC121"
#define ic122 "IC122"
#define ic123 "IC123"
#define ic124 "IC124"
#define ic125 "IC125"
#define ic201 "IC201"
#define ic202 "IC202"
#define ic203 "IC203"
#define ic204 "IC204"
#define ic205 "IC205"
#define ic206 "IC206"

/**************************************************************************
    Signals
**************************************************************************/
// A
#define _COININ         "COININ"
#define _COININn        "/COININ"
#define _COIN_TESTn     "/COIN_TEST"
#define _EX_SIGNALn     "/EX_SIGNAL"
#define _EX_SIGNAL_CPn  "/EX_SIGNAL_CP"
#define _GAME           "GAME"
#define _GAMEn          "/GAME"
#define _EXTEND         "EXTEND"
#define _EXTENDn        "/EXTEND"
#define _INI_RESETn     "/INI_RESET"
#define _CAR_CONT_CL    "CAR_CONT_CL"
#define _8000           "8000"

// B
#define _EX_GAMEOVERn "EX_GAMEOVERn"
#define _COIN_STARTn  "COIN_STARTn"
#define _MH0          "MH0"         
#define _MH1          "MH1"         
#define _MH2          "MH2"         
#define _MH3          "MH3"         
#define _MH4          "MH4"         
#define _MH5          "MH5"         
#define _MH6          "MH6"         
#define _MH7          "MH7"         
#define _MH8          "MH8"         
#define _MHLDn        "/MHLD"       
#define _M1V0         "M1V0"        
#define _M1V1         "M1V1"        
#define _M1V2         "M1V2"        
#define _M1V3         "M1V3"        
#define _M1V4         "M1V4"        
#define _M1V5         "M1V5"        
#define _M1V6         "M1V6"        
#define _M1V7         "M1V7"        
#define _M1VLDn       "/M1VLD"      
#define _M2V0         "M2V0"        
#define _M2V1         "M2V1"        
#define _M2V2         "M2V2"        
#define _M2V3         "M2V3"        
#define _M2V4         "M2V4"        
#define _M2V5         "M2V5"        
#define _M2V6         "M2V6"        
#define _M2V7         "M2V7"        
#define _M2VLDn       "/M2VLD"      
#define _V_Circle1    "V_Circle1"   
#define _V_Circle2    "V_Circle2"   
#define _V_Circle3    "V_Circle3"   
#define _V_Circle4    "V_Circle4"   
#define _V_Circle5    "V_Circle5"   

// C
#define _TV_RED       B78 ic7,8
#define _TV_GREEN     B78 ic7,12
#define _TV_BLUE      B78 ic7,10

// D
#define _ROAD           "ROAD"
#define _ROADn          "/ROAD"
#define _SIDELINEn      "/SIDELINE"
#define _GRAVELn        "/GRAVEL"
#define _GREENBELTn     "/GREENBELT"
#define _Y_LINEn        "/Y_LINE"
#define _SLIPn          "/SLIP"
#define _SLIDEn         "/SLIDE"
#define _GRASS_AREAn    "/GRASS_AREA"
#define _RI_SIDEn       "/RI_SIDE"
#define _LI_SIDEn       "/LI_SIDE"
#define _TREE_GRASS_Gn  "/TREE_GRASS_G"
#define _TREE_GRASS_BLn "/TREE_GRASS_BL"
#define _HOUSE_STn      "/HOUSE_ST"
#define _HOUSE_Rn       "/HOUSE_R"
#define _HOUSE_MGn      "/HOUSE_MG"
#define _HOUSE_NIn      "/HOUSE_NI"
#define _HOUSE_Wn       "/HOUSE_W"
#define _WALL_Rn        "/WALL_R"
#define _TUNNEL_AP      "TUNNEL_AP"
#define _TUNNELn        "/TUNNEL"
#define _TUNNEL_BRIDGEn "/TUNNEL_BRIDGE"
#define _M_ROADn        "/M_ROAD"
#define _BRIDGE_AP      "BRIDGE_AP"
#define _BRIDGE_APn     "/BRIDGE_AP"
#define _EXT_500        "EXT_500"
#define _EXT_500n       "/EXT_500"
#define _CAR_NO_CONTn   "/CAR_NO_CONT"
#define _GRASS_BUn      "/GRASS_BU"
#define _POOL_SIn       "/POOL_SI"
#define _0_AREAn        "/0_AREA"

// E
#define _14MHZ        "14MHZ"
#define _7MHZ         "7MHZ"
#define _7MHZ_M       "7MHZ_M"
#define _H0           "H0"
#define _H1           "H1"
#define _H2           "H2"
#define _H3           "H3"
#define _H4           "H4"
#define _H5           "H5"
#define _H5n          "/H5"
#define _H6           "H6"
#define _H6n          "/H6"
#define _H7           "H7"
#define _H8           "H8"
#define _H8n          "/H8"
#define _V0           "V0"
#define _V1           "V1"
#define _V2           "V2"
#define _V3           "V3"
#define _V4           "V4"
#define _V4n          "/V4"
#define _V5           "V5"
#define _V5n          "/V5"
#define _V6           "V6"
#define _V6n          "/V6"
#define _V7           "V7"
#define _V7n          "/V7"
#define _V8           "V8"
#define _V8n          "/V8"
#define _VSn          "/VS"
#define _HSn          "/HS"
#define _V_CAXVBn     "/V_CAXVB"
#define _V_CA         "V_CA"
#define _SYNCROn      "/SYNCRO"
#define _TVBLANKINGn  "/TVBLANKING"
#define _HSYNCn       "/HSYNC"
#define _VSYNCn       "/VSYNC"
#define _HSYNC        "HSYNC"
#define _VSYNC        "VSYNC"

// F
#define _ACCE_A       "ACCE_A"
#define _ACCE_B       "ACCE_B"
#define _ACCE_C       "ACCE_C"
#define _ACCE_D       "ACCE_D"
#define _ACCE_ST      "ACCE_ST"
#define _EXPLO_SEL_A  "EXPLO_SEL_A"
#define _EXPLO_SEL_B  "EXPLO_SEL_B"
#define _EXPLO_SEL_C  "EXPLO_SEL_C"
#define _EXPLO_SEL_D  "EXPLO_SEL_D"
#define _EXPLO_ST     "EXPLO_ST"
#define _EXPLO_STn    "/EXPLO_ST"
#define _SPLAY_An     "/SPLAY_A"
#define _SPLAY_B      "SPLAY_B"
#define _SP_IRREGn    "/SP_IRREG"
#define _PL_H_ST      "PL_H_ST"
#define _PL_V_ST      "PL_V_ST"
#define _HOME_POSn    "/HOME_POS"
#define _ACCIn        "/ACCI"

// G
#define _LIGHTn       "/LIGHT"
#define _PLAYERn      "/PLAYER"
#define _PLAYER_BLn   "/PLAYER_BL"
#define _PLAYER_BODYn "/PLAYER_BODY"
#define _PLAYER_TIARn "/PLAYER_TIAR"
#define _SPLAYn       "/SPLAY"
#define _EXPLO_Yn     "/EXPLO_Y"
#define _EXPLO_Rn     "/EXPLO_R"
#define _EXPLO_AREAn  "/EXPLO_AREA"
#define _PLAYER       "PLAYER"
#define _SP_DOWN      "SP_DOWN"
#define _SP_DOWNn     "/SP_DOWN"
#define _SCORE_STn    "/SCORE_ST"
#define _ACCI_STn     "/ACCI_ST"
#define _ACCI_PULSEn  "/ACCI_PULSE"

// H
#define _VS2          "VS2"
#define _VS4          "VS4"
#define _VS8          "VS8"
#define _VS16         "VS16"
#define _VS32         "VS32"
#define _VS64         "VS64"
#define _VS256        "VS256"
#define _VS512        "VS512"
#define _VS1K         "VS1K"
#define _OTHER_BODYn  "/OTHER_BODY"
#define _OTHER_TIARn  "/OTHER_TIAR"
#define _OTHER_CARn   "/OTHER_CAR"
#define _AREA1        "AREA1"
#define _AREA2        "AREA2"
#define _AREA3        "AREA3"
#define _AREA4        "AREA4"
#define _AREA5        "AREA5"
#define _SP_A         "SP_A"
#define _SP_B         "SP_B"
#define _SP_C         "SP_C"
#define _SP_D         "SP_D"

// I
#define _S_100_A      "S_100_A"
#define _S_100_B      "S_100_B"
#define _S_100_C      "S_100_C"
#define _S_100_D      "S_100_D"
#define _S_100_D_buf  "S_100_D'"
#define _SP_CONT      "SP_CONT"
#define _LATCH_CL     "LATCH_CL"

// L
#define _HAN_L_CP       "HAN_L_CP"
#define _HAN_R_CP       "HAN_R_CP"

// M
#define _RESCUE_Wn      "/RESCUE_W"
#define _RESCUE_Rn      "/RESCUE_R"
#define _RESCUE_BLn     "/RESCUE_BL"
#define _RESCUE_Yn      "/RESCUE_Y"
#define _R_L_SIDEn      "/R_L_SIDE"
#define _EXT_CAR_CONT   "EXT_CAR_CONT"
#define _RESCUE_CPn     "/RESCUE_CP"
#define _SIG_Yn         "/SIG_Y"
#define _SIG_BLn        "/SIG_BL"
#define _DUMMY_AREAn    "/DUMMY_AREA"
#define _DUMMY_Wn       "/DUMMY_W"
#define _DUMMY_Rn       "/DUMMY_R"
#define _DUMMY_BLn      "/DUMMY_BL"
#define _GAME_OVER      "GAME_OVER"
#define _BRIDGE_BUn     "/BRIDGE_BU"
#define _BRIDGE_Rn      "/BRIDGE_R"
#define _BRIDGE_Yn      "/BRIDGE_Y"
#define _BRIDGE_DBUn    "/BRIDGE_DBU"
#define _BRIDGE_Wn      "/BRIDGE_W"
#define _L2_SIDEn       "/L2_SIDE"
#define _R2_SIDEn       "/R2_SIDE"

/**************************************************************************
**** 96577X ****
**************************************************************************/

#pragma region B77

static CIRCUIT_LAYOUT(board77)
    CHIP(ic1, 74123, &b77_ic1_desc)
	CHIP(ic2, 7408)
	CHIP(ic3, 74153)
	CHIP(ic4, 74151)
	CHIP(ic5, 74393)
	CHIP(ic6, 7414)
	CHIP(ic7, 7485)
	CHIP(ic8, 7400)
	CHIP(ic9, 74153)

	CHIP(ic10, 7485)
	CHIP(ic11, 7485)
	CHIP(ic12, 7400)
	CHIP(ic13, 7417)
	CHIP(ic14, 7420)
	CHIP(ic15, 74193)
	CHIP(ic16, 7486)
	CHIP(ic17, 7485)
	CHIP(ic18, 7485)
	CHIP(ic19, 74393)

    CHIP(ic20, 74192)
	CHIP(ic21, 74192)
	CHIP(ic22, 7408)
	CHIP(ic23, 7432)
	CHIP(ic24, 74193)
	CHIP(ic25, 74193)
	CHIP(ic26, 555_Astable, &b77_ic26_desc)
	CHIP(ic27, 74279)
	CHIP(ic28, 7410)
	CHIP(ic29, 7417)

	CHIP(ic30, 7400)
	CHIP(ic31, 7417)
	CHIP(ic32, 74279)
	CHIP(ic33, 7474)
	CHIP(ic34, 7408)
	CHIP(ic35, 74193)
	CHIP(ic36, 74193)
	CHIP(ic37, 7474)
	CHIP(ic38, 74123, &b77_ic38_desc)
	CHIP(ic39, 74393)

	CHIP(ic40, 74393)
	CHIP(ic41, 7485)
	CHIP(ic42, 7485)
	CHIP(ic43, 74123, &b77_ic43_desc)
	CHIP(ic44, 7404)
	CHIP(ic45, 7410)
	CHIP(ic46, 7404)
	CHIP(ic47, 7425)
	CHIP(ic48, 7400)
	CHIP(ic49, 74123, &b77_ic49_desc)

	CHIP(ic50, 7474)
	CHIP(ic51, 74279)
	CHIP(ic52, 74393)
	CHIP(ic53, 7485)
	CHIP(ic54, 74393)
	CHIP(ic55, 7432)
	CHIP(ic56, 7400)
	CHIP(ic57, 7425)
	CHIP(ic58, 7485)

	CHIP(ic60, 74157)
	CHIP(ic61, 7402)
	CHIP(ic62, 7432)
	CHIP(ic63, 7402)
	CHIP(ic64, 74151)
	CHIP(ic66, 7408)
	CHIP(ic67, 7450)
	CHIP(ic68, 7400)
	CHIP(ic69, 74153)

	CHIP(ic70, 74151)
	CHIP(ic72, 7402)
	CHIP(ic73, 7404)
	CHIP(ic74, 7427)
	CHIP(ic75, 7474)
	CHIP(ic76, 74153)
	CHIP(ic78, 74393)
	CHIP(ic79, 74393)

	CHIP(ic80, 7410)
	CHIP(ic81, 74279)
	CHIP(ic82, 7404)
	CHIP(ic83, 7442)
	CHIP(ic85, 7411)
	CHIP(ic86, 7402)
	CHIP(ic87, 74107)
	CHIP(ic88, 7432)
	CHIP(ic89, 74157)

	CHIP(ic90, 74161)
	CHIP(ic92, 7474)
	CHIP(ic93, 7408)
	CHIP(ic94, 74259)
	CHIP(ic95, 7432)
	CHIP(ic96, 74161)
	CHIP(ic97, 74367)
	CHIP(ic99, 7474)

	CHIP(ic100, 7450)
	CHIP(ic101, 74161)
	CHIP(ic102, 74161)
	CHIP(ic103, 74157)
	CHIP(ic104, 74161)
	CHIP(ic105, 6331, &ic105_desc)
	CHIP(ic106, 7408)
	CHIP(ic107, 7427)
	CHIP(ic108, 74157)
	CHIP(ic109, 74161)

	CHIP(ic110, 74367)
	CHIP(ic112, 74393)
	CHIP(ic113, 7485)
	CHIP(ic114, 7404)
	CHIP(ic115, 6331, &ic115_desc)
	CHIP(ic116, 74161)
	CHIP(ic117, 74161)
	CHIP(ic118, 74157)
	CHIP(ic119, 74123, &b77_ic119_desc)

	CHIP(ic120, 74123, &b77_ic120_desc)
	CHIP(ic121, 74123, &b77_ic121_desc)
	CHIP(ic122, 7402)
	CHIP(ic123, 7410)
	CHIP(ic124, 74367)
	CHIP(ic125, 7411)

    CHIP(ic59, 7641, &ic59_desc) // Light data
    CHIP(ic65, 7641, &ic65_desc) // Explosion
    CHIP(ic71, 7641, &ic71_desc) // ????
    CHIP(ic77, 7641, &ic77_desc) // car(2)
    CHIP(ic84, 7641, &ic84_desc) // car(2)rotated
    CHIP(ic91, 7641, &ic91_desc) // car
    CHIP(ic98, 7641, &ic98_desc) // car(2)spinout
    CHIP(ic111, 7641, &ic111_desc) //car(2)(main

	// Page 31: A - Start, Timer Control
	//////////////////////////////////////////////////////////////////////////

	CHIP("COIN", COIN_INPUT)
	CHIP("START", START_INPUT)
	CHIP("SW1", DIPSWITCH, &b77_sw1_desc)
	CHIP("VR1", POT_555_ASTABLE, &b77_vr1_desc)
	POTENTIOMETER_CONNECTION("VR1", ic26)
	CHIP("POWER", CAPACITOR, &b77_power_desc)
	CHIP("C14", CAPACITOR, &b77_c14_desc)
	CHIP("C25", CAPACITOR, &b77_c25_desc)
	CHIP("C27", CAPACITOR, &b77_c27_desc)

	NET(_COININ       , B77 ic37,5)
	NET(_COININn      , B77 ic37,6)
	NET(_COIN_TESTn   , B77 ic73,4)
	NET(_EX_SIGNALn   , B77 ic49,4)
	NET(_EX_SIGNAL_CPn, B77 ic55,3)
	NET(_GAME         , B77 ic37,9)
	NET(_GAMEn        , B77 ic37,8)
	NET(_EXTEND       , B77 ic50,9)
	NET(_EXTENDn      , B77 ic50,8)
	NET(_INI_RESETn   , B77 ic38,4)
	NET(_CAR_CONT_CL  , B77 ic55,8)
	NET(_8000         , B77 ic79,6)

	// Coin, test and credit switches, each has two contacts and a latch against bouncing
	CONNECTION("COIN",1_NO, ic32,5)
	CONNECTION("COIN",1_NC, ic32,6)
	CONNECTION("COIN",2_NO, ic32,1)
	CONNECTION("COIN",2_NC, ic32,2)
	CONNECTION("COIN",2_NC, ic32,3)
	CONNECTION("START",1_NO, ic32,10)
	CONNECTION("START",1_NC, ic32,12)
	CONNECTION(ic72,10, ic32,11)

	// SW1, 1 coin 1 play / 1 coin 2 plays
	CONNECTION(VCC, "SW1",1)
	CONNECTION(ic32,9, "SW1",2)

	// IC125
	CONNECTION("SW1",3, ic125,3)
	CONNECTION(ic32,4, ic125,4)
	CONNECTION(ic32,7, ic125,5)

	// IC33, there is a second play left
	CONNECTION(GND, ic33,12)
	CONNECTION("SW1",3, ic33,11)
	CONNECTION(ic32,7, ic33,10)
	CONNECTION(ic38,4, ic33,13)

	// IC72
	CONNECTION(ic33,8, ic72,9)
	CONNECTION(ic37,5, ic72,8)

	// IC12, credit lamp (A6)
	CONNECTION(_VS16, ic12,10)
	CONNECTION(ic72,10, ic12,9)

	// IC44, coin meter
	CONNECTION(ic32,7, ic44,5)

	// IC38, reset at power on (pins 1-4, 13, also after tilting the cabinet) and high score
	CONNECTION(VCC, "POWER",1)
	CONNECTION(VCC, "C14",1)
	CONNECTION("C14",2, ic38,1)
	CONNECTION("POWER",2, ic38,2) // VCC, rises while C14 still holds pin 1 low
	CONNECTION(VCC, ic38,3)
	CONNECTION(ic74,8, ic38,9)
	CONNECTION(ic50,9, ic38,10)
	CONNECTION(VCC, ic38,11)

	// IC37, a coin was inserted / a game is running
	CONNECTION(VCC, ic37,2)
	CONNECTION(VCC, ic37,4)
	CONNECTION(ic125,6, ic37,3)
	CONNECTION(ic74,8, ic37,1)
	CONNECTION(ic37,5, ic37,12)
	CONNECTION(_ACCE_ST, ic37,11)
	CONNECTION(VCC, ic37,10)
	CONNECTION(ic74,8, ic37,13)

	// IC74, end of the game
	CONNECTION(ic38,13, ic74,9)
	CONNECTION(ic61,13, ic74,10)
	CONNECTION(_GAME_OVER, ic74,11)

	// IC26, timer clock
	CONNECTION(ic37,9, ic26,4)

	// IC22
	CONNECTION(ic26,3, ic22,4)
	CONNECTION(ic20,13, ic22,5)
	CONNECTION(ic125,6, ic22,12)
	CONNECTION(ic74,8, ic22,13)

	// IC21, IC20, timer, starts at 90. Outputs go to the display (J)
	CONNECTION(GND, ic21,15)
	CONNECTION(GND, ic21,1)
	CONNECTION(GND, ic21,10)
	CONNECTION(GND, ic21,9)
	CONNECTION(VCC, ic21,5)
	CONNECTION(ic22,6, ic21,4)
	CONNECTION(ic125,6, ic21,11)
	CONNECTION(ic38,13, ic21,14)

	CONNECTION(VCC, ic20,15)
	CONNECTION(GND, ic20,1)
	CONNECTION(GND, ic20,10)
	CONNECTION(VCC, ic20,9)
	CONNECTION(VCC, ic20,5)
	CONNECTION(ic21,13, ic20,4)
	CONNECTION(ic125,6, ic20,11)
	CONNECTION(ic38,13, ic20,14)

	// IC50, 2000 points reached / extended play
	CONNECTION(VCC, ic50,2)
	CONNECTION(VCC, ic50,4)
	CONNECTION(ic55,3, ic50,3)
	CONNECTION(ic22,11, ic50,1)
	CONNECTION(VCC, ic50,12)
	CONNECTION(VCC, ic50,11)
	CONNECTION(ic55,6, ic50,10)
	CONNECTION(ic22,11, ic50,13)

	// IC61
	CONNECTION(ic20,13, ic61,11)
	CONNECTION(ic50,5, ic61,12)
	CONNECTION(ic55,6, ic61,5)
	CONNECTION("C27",2, ic61,6)

	// IC44, short pulse at the start of the extended play
	CONNECTION(ic55,6, ic44,9)
	CONNECTION(ic44,8, "C27",1)

	// IC55
	CONNECTION(ic50,6, ic55,4)
	CONNECTION(ic20,13, ic55,5)
	CONNECTION(ic61,4, ic55,10)
	CONNECTION(ic73,2, ic55,9)
	CONNECTION(ic79,3, ic55,12)
	CONNECTION(ic37,8, ic55,13)
	CONNECTION(ic55,11, ic55,2)
	CONNECTION("C25",2, ic55,1)

	// IC73
	CONNECTION(ic125,6, ic73,1)
	CONNECTION(ic73,2, ic73,3)
	CONNECTION(ic79,3, ic73,13)
	CONNECTION(ic73,12, "C25",1)

	// IC79, thousands of points
	CONNECTION(_S_100_D_buf, ic79,1)
	CONNECTION(ic73,2, ic79,2)

	// IC49, signal for the extended play
	CONNECTION(ic55,3, ic49,1)
	CONNECTION(VCC, ic49,2)
	CONNECTION(VCC, ic49,3)

	// IC85
	CONNECTION(_V2, ic85,13)
	CONNECTION(_VS16, ic85,1)
	CONNECTION(ic49,13, ic85,2)

	// Drivers for the other boards
	CONNECTION(ic85,12, ic29,13) // EX.CP (S)
	CONNECTION(ic38,13, ic31,1)  // MUTE (S)
	CONNECTION(ic125,6, ic31,3)  // /COIN & TEST (I)
	CONNECTION(ic37,9, ic31,5)   // GAME (I)
	CONNECTION(ic37,8, ic31,9)   // /GAME (S)
	CONNECTION(ic37,6, ic31,11)  // /COIN IN (S)
	CONNECTION(ic38,12, ic31,13) // /HI SCORE (S)

	// Page 32: F - Player (Accelerator, Steering Wheel, Shift Lever) Control
	//////////////////////////////////////////////////////////////////////////

	CHIP("GEAR", BUTTONS1_INPUT)
	CHIP("THROTTLE", THROTTLE1_INPUT, &throttle_desc)
	CHIP("PEDAL", PEDAL)
	CHIP("C3", CAPACITOR, &b77_470p_desc)
	CHIP("C17", CAPACITOR, &b77_470p_desc)
	CHIP("C16", CAPACITOR, &b77_c16_desc)
	CHIP("C10", CAPACITOR, &b77_c10_desc)

	NET(_ACCE_A      , B77 ic15,3)
	NET(_ACCE_B      , B77 ic15,2)
	NET(_ACCE_C      , B77 ic15,6)
	NET(_ACCE_D      , B77 ic6,12)
	NET(_ACCE_ST     , B77 ic34,6)
	NET(_EXPLO_SEL_A , B77 ic39,3)
	NET(_EXPLO_SEL_B , B77 ic39,4)
	NET(_EXPLO_SEL_C , B77 ic39,5)
	NET(_EXPLO_SEL_D , B77 ic39,6)
	NET(_EXPLO_ST    , B77 ic33,5)
	NET(_EXPLO_STn   , B77 ic33,6)
	NET(_SPLAY_An    , B77 ic48,8)
	NET(_SPLAY_B     , B77 ic49,5)
	NET(_SP_IRREGn   , B77 ic80,12)
	NET(_PL_H_ST     , B77 ic17,6)
	NET(_PL_V_ST     , B77 ic41,6)
	NET(_HOME_POSn   , B77 ic23,8)
	NET(_ACCIn       , B77 ic16,3)

	// Gas pedal

	// IC6, IC16, IC23: pedal position to gray code
	CONNECTION("PEDAL",1, ic6,9)
	CONNECTION("PEDAL",2, ic6,11)
	CONNECTION(ic6,10, ic16,4)
	CONNECTION(ic6,8, ic16,5)
	CONNECTION(ic6,10, ic23,4)
	CONNECTION(ic16,6, ic23,5)

	// IC2, IC22
	CONNECTION(ic6,10, ic2,13)
	CONNECTION(_SP_DOWNn, ic2,12)
	CONNECTION(ic23,6, ic22,1)
	CONNECTION(ic32,13, ic22,2)

	// IC34, starts the game
	CONNECTION(ic23,6, ic34,4)
	CONNECTION(ic60,7, ic34,5)

	// IC7 '85, compares the speed with the one that belongs to pedal and gear.
	// Pin 10 is VCC in both manuals, but connected to IC15.3 on the KiCad board
	CONNECTION(VCC, ic7,9)
	CONNECTION(ic16,6, ic7,11)
	CONNECTION(ic2,11, ic7,14)
	CONNECTION(ic22,3, ic7,1)
	CONNECTION(VCC, ic7,10)
	CONNECTION(ic15,2, ic7,12)
	CONNECTION(ic15,6, ic7,13)
	CONNECTION(ic15,7, ic7,15)
	CONNECTION(VCC, ic7,2)
	CONNECTION(VCC, ic7,3)
	CONNECTION(VCC, ic7,4)

	// Shift lever, IC32 is set in high gear. C7 at pin 15 is left out, so that the game starts in low gear
	CONNECTION("GEAR",2_NO, "C10",1)
	CONNECTION("C10",2, ic32,14)
	CONNECTION("GEAR",3_NO, ic32,15)

	// IC28, IC44, IC14, IC27: in high gear, the car accelerates slowly until it has reached speed 7
	CONNECTION(ic32,13, ic28,9)
	CONNECTION(ic16,11, ic28,10)
	CONNECTION(_COIN_TESTn, ic28,11)
	CONNECTION(ic28,8, ic44,13)
	CONNECTION(ic15,6, ic14,1)
	CONNECTION(ic15,3, ic14,2)
	CONNECTION(ic15,2, ic14,4)
	CONNECTION(ic6,2, ic14,5)
	CONNECTION(ic44,12, ic27,14)
	CONNECTION(ic14,6, ic27,15)
	CONNECTION(ic32,13, ic16,9)
	CONNECTION(ic27,13, ic16,10)

	// IC60 '157
	CONNECTION(ic16,8, ic60,1)
	CONNECTION(_VS16, ic60,2)
	CONNECTION(_VS64, ic60,3)
	CONNECTION(_VS2, ic60,5)
	CONNECTION(_VS8, ic60,6)
	CONNECTION(GND, ic60,15)

	// IC8
	CONNECTION(ic60,4, ic8,4)
	CONNECTION(ic7,7, ic8,5)
	CONNECTION(_VS8, ic8,1)
	CONNECTION(ic7,5, ic8,2)

	// IC15 '193, speed
	CONNECTION(GND, ic15,15)
	CONNECTION(GND, ic15,1)
	CONNECTION(GND, ic15,10)
	CONNECTION(GND, ic15,9)
	CONNECTION(ic8,6, ic15,5)
	CONNECTION(ic8,3, ic15,4)
	CONNECTION(ic16,11, ic15,11)
	CONNECTION(_GAMEn, ic15,14)

	// IC6
	CONNECTION(ic15,7, ic6,1)
	CONNECTION(ic15,6, ic6,3)
	CONNECTION(ic15,2, ic6,5)
	CONNECTION(ic6,2, ic6,13)

	// Score, depends on the speed and counts twice in tunnels and on slippery roads

	// IC61, IC8
	CONNECTION(ic43,5, ic61,2)
	CONNECTION(ic43,13, ic61,3)
	CONNECTION(_TUNNELn, ic8,13)
	CONNECTION(ic61,1, ic8,12)

	// IC73, IC67
	CONNECTION(ic8,11, ic73,5)
	CONNECTION(_V6, ic67,2)
	CONNECTION(ic8,11, ic67,3)
	CONNECTION(_V7, ic67,4)
	CONNECTION(ic73,6, ic67,5)

	// IC5 '393
	CONNECTION(ic67,6, ic5,1)
	CONNECTION(_GAMEn, ic5,2)

	// IC4 '151
	CONNECTION(ic5,3, ic4,4)
	CONNECTION(ic5,3, ic4,3)
	CONNECTION(ic5,4, ic4,2)
	CONNECTION(ic5,4, ic4,1)
	CONNECTION(ic5,5, ic4,15)
	CONNECTION(ic5,5, ic4,14)
	CONNECTION(ic5,6, ic4,13)
	CONNECTION(ic5,6, ic4,12)
	CONNECTION(ic6,6, ic4,11)
	CONNECTION(ic6,4, ic4,10)
	CONNECTION(ic6,2, ic4,9)
	CONNECTION(ic23,3, ic4,7)

	// IC8, /SCORE CP
	CONNECTION(_SCORE_STn, ic8,9)
	CONNECTION(ic4,5, ic8,10)

	// Slippery road, puddles

	// IC43, IC49 '123
	CONNECTION(_SLIPn, ic43,1)
	CONNECTION(_PLAYER, ic43,2)
	CONNECTION(ic15,7, ic43,3)
	CONNECTION(_POOL_SIn, ic43,9)
	CONNECTION(_PLAYER, ic43,10)
	CONNECTION(ic15,7, ic43,11)
	CONNECTION(_POOL_SIn, ic49,9)
	CONNECTION(_PLAYER, ic49,10)
	CONNECTION(ic15,7, ic49,11)

	// IC48
	CONNECTION(ic43,5, ic48,9)
	CONNECTION(ic49,5, ic48,10)

	// IC2
	CONNECTION(ic43,12, ic2,1)
	CONNECTION(_SP_DOWNn, ic2,2)

	// Steering wheel

	// IC1 '123, IC2: the car keeps sliding in the direction of the last movement
	CONNECTION(ic43,4, ic1,1)
	CONNECTION(_HAN_L_CP, ic1,2)
	CONNECTION(ic1,12, ic1,3)
	CONNECTION(ic43,4, ic1,9)
	CONNECTION(_HAN_R_CP, ic1,10)
	CONNECTION(ic1,4, ic1,11)
	CONNECTION(ic1,13, ic2,9)
	CONNECTION(_V6n, ic2,10)
	CONNECTION(ic1,5, ic2,5)
	CONNECTION(_V6n, ic2,4)

	// IC3 '153
	CONNECTION(ic43,12, ic3,14)
	CONNECTION(ic43,4, ic3,2)
	CONNECTION(GND, ic3,6)
	CONNECTION(ic2,8, ic3,5)
	CONNECTION(ic72,4, ic3,4)
	CONNECTION(_HAN_L_CP, ic3,3)
	CONNECTION(GND, ic3,10)
	CONNECTION(ic2,6, ic3,11)
	CONNECTION(ic66,8, ic3,12)
	CONNECTION(_HAN_R_CP, ic3,13)
	CONNECTION(GND, ic3,1)
	CONNECTION(GND, ic3,15)

	// IC72, IC66: puddle, left and right in turns
	CONNECTION(ic69,9, ic72,5)
	CONNECTION(_VS32, ic72,6)
	CONNECTION(ic69,9, ic66,9)
	CONNECTION(_VS32, ic66,10)

	// IC9 '153
	CONNECTION(ic16,11, ic9,14)
	CONNECTION(ic44,2, ic9,2)
	CONNECTION(GND, ic9,6)
	CONNECTION(ic3,7, ic9,5)
	CONNECTION(ic72,4, ic9,4)
	CONNECTION(ic3,7, ic9,3)
	CONNECTION(ic69,9, ic9,10)
	CONNECTION(ic3,9, ic9,11)
	CONNECTION(ic66,8, ic9,12)
	CONNECTION(ic3,9, ic9,13)
	CONNECTION(GND, ic9,1)
	CONNECTION(GND, ic9,15)

	// Player position, left/right

	// IC30, stops at the edges
	CONNECTION(ic9,7, ic30,9)
	CONNECTION(ic30,11, ic30,10)
	CONNECTION(ic9,9, ic30,1)
	CONNECTION(ic46,2, ic30,2)
	CONNECTION(ic35,7, ic30,12)
	CONNECTION(ic35,6, ic30,13)

	// IC36, IC35 '193
	CONNECTION(VCC, ic36,15)
	CONNECTION(VCC, ic36,1)
	CONNECTION(VCC, ic36,10)
	CONNECTION(VCC, ic36,9)
	CONNECTION(ic30,8, ic36,5)
	CONNECTION(ic30,3, ic36,4)
	CONNECTION(_COIN_TESTn, ic36,11)
	CONNECTION(GND, ic36,14)

	CONNECTION(GND, ic35,15)
	CONNECTION(GND, ic35,1)
	CONNECTION(GND, ic35,10)
	CONNECTION(GND, ic35,9)
	CONNECTION(ic36,12, ic35,5)
	CONNECTION(ic36,13, ic35,4)
	CONNECTION(_COIN_TESTn, ic35,11)
	CONNECTION(GND, ic35,14)

	// IC47, C17: start of the line counter
	CONNECTION(_V5n, ic47,9)
	CONNECTION(_V6n, ic47,10)
	CONNECTION(_V4, ic47,12)
	CONNECTION(_V7n, ic47,13)
	CONNECTION(ic47,8, "C17",1)

	// IC40 '393
	CONNECTION(_HSn, ic40,1)
	CONNECTION("C17",2, ic40,2)
	CONNECTION(ic40,6, ic40,13)
	CONNECTION("C17",2, ic40,12)

	// IC42, IC41 '85
	CONNECTION(VCC, ic42,2)
	CONNECTION(VCC, ic42,3)
	CONNECTION(VCC, ic42,4)
	CONNECTION(ic40,3, ic42,9)
	CONNECTION(ic40,4, ic42,11)
	CONNECTION(ic40,5, ic42,14)
	CONNECTION(ic40,6, ic42,1)
	CONNECTION(ic36,3, ic42,10)
	CONNECTION(ic36,2, ic42,12)
	CONNECTION(ic36,6, ic42,13)
	CONNECTION(ic36,7, ic42,15)

	CONNECTION(VCC, ic41,2)
	CONNECTION(ic42,6, ic41,3)
	CONNECTION(VCC, ic41,4)
	CONNECTION(ic40,11, ic41,9)
	CONNECTION(ic40,10, ic41,11)
	CONNECTION(ic40,9, ic41,14)
	CONNECTION(ic40,8, ic41,1)
	CONNECTION(ic35,3, ic41,10)
	CONNECTION(ic35,2, ic41,12)
	CONNECTION(ic35,6, ic41,13)
	CONNECTION(ic35,7, ic41,15)

	// IC47, IC46: at the right edge
	CONNECTION(ic35,7, ic47,1)
	CONNECTION(ic35,6, ic47,2)
	CONNECTION(ic35,2, ic47,4)
	CONNECTION(ic35,3, ic47,5)
	CONNECTION(ic47,6, ic46,1)

	// Player position, up/down: depends on the speed

	// IC11, IC10 '85
	CONNECTION(GND, ic11,9)
	CONNECTION(GND, ic11,11)
	CONNECTION(GND, ic11,14)
	CONNECTION(GND, ic11,1)
	CONNECTION(ic25,3, ic11,10)
	CONNECTION(ic25,2, ic11,12)
	CONNECTION(ic25,6, ic11,13)
	CONNECTION(ic25,7, ic11,15)
	CONNECTION(VCC, ic11,2)
	CONNECTION(VCC, ic11,3)
	CONNECTION(VCC, ic11,4)

	CONNECTION(ic6,6, ic10,9)
	CONNECTION(ic6,4, ic10,11)
	CONNECTION(ic6,2, ic10,14)
	CONNECTION(VCC, ic10,1)
	CONNECTION(ic24,3, ic10,10)
	CONNECTION(ic24,2, ic10,12)
	CONNECTION(ic24,6, ic10,13)
	CONNECTION(VCC, ic10,15)
	CONNECTION(ic11,7, ic10,2)
	CONNECTION(ic11,6, ic10,3)
	CONNECTION(ic11,5, ic10,4)

	// IC12
	CONNECTION(ic69,7, ic12,1)
	CONNECTION(ic10,7, ic12,2)
	CONNECTION(ic60,7, ic12,4)
	CONNECTION(ic10,5, ic12,5)

	// IC25, IC24 '193
	CONNECTION(GND, ic25,15)
	CONNECTION(GND, ic25,1)
	CONNECTION(GND, ic25,10)
	CONNECTION(GND, ic25,9)
	CONNECTION(ic12,3, ic25,5)
	CONNECTION(ic12,6, ic25,4)
	CONNECTION(_COIN_TESTn, ic25,11)
	CONNECTION(GND, ic25,14)

	CONNECTION(VCC, ic24,15)
	CONNECTION(VCC, ic24,1)
	CONNECTION(VCC, ic24,10)
	CONNECTION(VCC, ic24,9)
	CONNECTION(ic25,12, ic24,5)
	CONNECTION(ic25,13, ic24,4)
	CONNECTION(_COIN_TESTn, ic24,11)
	CONNECTION(GND, ic24,14)

	// IC68, IC74, C3: start of the pixel counter
	CONNECTION(_H4, ic68,12)
	CONNECTION(_H6, ic68,13)
	CONNECTION(_H5, ic74,1)
	CONNECTION(ic68,11, ic74,2)
	CONNECTION(_H8, ic74,13)
	CONNECTION(ic74,12, "C3",1)

	// IC63, IC19 '393 (the KiCad board uses the halves of IC19 and IC17, IC18 the other way round)
	CONNECTION(ic19,8, ic63,11)
	CONNECTION(_7MHZ_M, ic63,12)
	CONNECTION(ic63,13, ic19,1)
	CONNECTION("C3",2, ic19,2)
	CONNECTION(ic19,6, ic19,13)
	CONNECTION("C3",2, ic19,12)

	// IC18, IC17 '85
	CONNECTION(VCC, ic18,2)
	CONNECTION(ic63,13, ic18,3)
	CONNECTION(VCC, ic18,4)
	CONNECTION(ic25,3, ic18,9)
	CONNECTION(ic25,2, ic18,11)
	CONNECTION(ic25,6, ic18,14)
	CONNECTION(ic25,7, ic18,1)
	CONNECTION(ic19,3, ic18,10)
	CONNECTION(ic19,4, ic18,12)
	CONNECTION(ic19,5, ic18,13)
	CONNECTION(ic19,6, ic18,15)

	CONNECTION(VCC, ic17,2)
	CONNECTION(ic18,6, ic17,3)
	CONNECTION(VCC, ic17,4)
	CONNECTION(ic24,3, ic17,9)
	CONNECTION(ic24,2, ic17,11)
	CONNECTION(ic24,6, ic17,14)
	CONNECTION(VCC, ic17,1)
	CONNECTION(ic19,11, ic17,10)
	CONNECTION(ic19,10, ic17,12)
	CONNECTION(ic19,9, ic17,13)
	CONNECTION(VCC, ic17,15)

	// Accident: the car explodes (only in extended play), then returns to its home position

	// IC14, IC80, IC34
	CONNECTION(_RESCUE_Yn, ic14,9)
	CONNECTION(_BRIDGE_Wn, ic14,10)
	CONNECTION(_ROAD, ic14,12)
	CONNECTION(_OTHER_BODYn, ic14,13)
	CONNECTION(_ACCI_STn, ic80,3)
	CONNECTION(ic14,8, ic80,4)
	CONNECTION(_PLAYER, ic80,5)
	CONNECTION(ic80,6, ic34,1)
	CONNECTION(_ACCI_PULSEn, ic34,2)

	// IC27
	CONNECTION(ic23,8, ic27,5)
	CONNECTION(ic34,3, ic27,6)

	// IC28, IC27, IC44: lower end of the screen
	CONNECTION(ic24,2, ic28,3)
	CONNECTION(ic24,3, ic28,4)
	CONNECTION(ic24,6, ic28,5)
	CONNECTION(ic23,3, ic27,1)
	CONNECTION(ic28,6, ic27,2)
	CONNECTION(ic28,6, ic27,3)
	CONNECTION(ic27,4, ic44,1)

	// IC23
	CONNECTION(ic33,5, ic23,1)
	CONNECTION(ic27,7, ic23,2)
	CONNECTION(ic46,2, ic23,9)
	CONNECTION(ic44,2, ic23,10)
	CONNECTION(ic68,6, ic23,12)
	CONNECTION(ic27,7, ic23,13)

	// IC33 '74
	CONNECTION(_EXTEND, ic33,2)
	CONNECTION(ic27,7, ic33,3)
	CONNECTION(VCC, ic33,4)
	CONNECTION(ic23,11, ic33,1)

	// IC34, IC39 '393, IC68: steps of the explosion
	CONNECTION(ic68,6, ic34,9)
	CONNECTION(_VS8, ic34,10)
	CONNECTION(ic34,8, "C16",1)
	CONNECTION("C16",2, ic39,1)
	CONNECTION(ic33,6, ic39,2)
	CONNECTION(ic39,5, ic68,4)
	CONNECTION(ic39,6, ic68,5)

	// IC16
	CONNECTION(VCC, ic16,1)
	CONNECTION(ic23,3, ic16,2)
	CONNECTION(ic23,3, ic16,12)
	CONNECTION(VCC, ic16,13)

	// IC72, IC73, IC67: speed of the way back
	CONNECTION(_SP_DOWN, ic72,12)
	CONNECTION(ic23,3, ic72,11)
	CONNECTION(ic72,13, ic73,9)
	CONNECTION(_V6, ic67,1)
	CONNECTION(ic73,8, ic67,13)
	CONNECTION(_V7, ic67,9)
	CONNECTION(ic72,13, ic67,10)

	// IC69 '153
	CONNECTION(ic39,6, ic69,14)
	CONNECTION(ic33,5, ic69,2)
	CONNECTION(ic67,8, ic69,6)
	CONNECTION(ic67,8, ic69,5)
	CONNECTION(GND, ic69,4)
	CONNECTION(_V5n, ic69,3)
	CONNECTION(_V6n, ic69,10)
	CONNECTION(_V6n, ic69,11)
	CONNECTION(GND, ic69,12)
	CONNECTION(_V5n, ic69,13)
	CONNECTION(GND, ic69,1)
	CONNECTION(GND, ic69,15)

	// IC62, IC80
	CONNECTION(_8000, ic62,1)
	CONNECTION(_EXT_500n, ic62,2)
	CONNECTION(ic6,2, ic80,1)
	CONNECTION(ic62,3, ic80,2)
	CONNECTION(_EXT_CAR_CONT, ic80,13)

	// Drivers for the other boards
	CONNECTION(ic2,3, ic29,1)  // /NON ROAD & POOL SLIP (S)
	CONNECTION(ic43,4, ic29,3) // /SLIP ZONE (S)
	CONNECTION(ic32,13, ic29,9)// SHIFT (S)
	CONNECTION(ic6,12, ic13,1) // S-ACCE.D (S)
	CONNECTION(ic15,6, ic13,3) // S-ACCE.C (S)
	CONNECTION(ic15,2, ic13,5) // S-ACCE.B (S)
	CONNECTION(ic15,3, ic13,9) // S-ACCE.A (S)
	CONNECTION(ic8,8, ic13,11) // /SCORE CP (I)
	CONNECTION(ic16,11, ic13,13)// /S-ACCI (S)

	// Page 33: G - Player Car, Headlights, Explosion, Splash
	//////////////////////////////////////////////////////////////////////////

	CHIP("IC77_84", PROM_BUS)
	CHIP("IC91_98", PROM_BUS)
	CHIP("IC77_98", PROM_BUS)
	CHIP("C23", CAPACITOR, &b77_470p_desc)
	CHIP("C40", CAPACITOR, &b77_c40_desc)
	CHIP("C26", CAPACITOR, &b77_470p_desc)
	CHIP("C39", CAPACITOR, &b77_470p_desc)

	NET(_LIGHTn      , B77 ic51,9)
	NET(_PLAYERn     , B77 ic61,10)
	NET(_PLAYER_BLn  , B77 ic83,4)
	NET(_PLAYER_BODYn, B77 ic83,2)
	NET(_PLAYER_TIARn, B77 ic83,3)
	NET(_SPLAYn      , B77 ic70,6)
	NET(_EXPLO_Yn    , B77 ic56,3)
	NET(_EXPLO_Rn    , B77 ic62,11)
	NET(_EXPLO_AREAn , B77 ic64,6)
	NET(_PLAYER      , B77 ic44,10)
	NET(_SP_DOWN     , B77 ic119,5)
	NET(_SP_DOWNn    , B77 ic72,1)
	NET(_SCORE_STn   , B77 ic119,4)
	NET(_ACCI_STn    , B77 ic51,7)
	NET(_ACCI_PULSEn , B77 ic45,6)

	// Line counter of the player car (VC), stops at 128
	// IC63
	CONNECTION(_HSn, ic63,5)
	CONNECTION(ic54,8, ic63,6)

	// IC54 '393
	CONNECTION(_PL_V_ST, "C40",1)
	CONNECTION(ic63,4, ic54,1)
	CONNECTION("C40",2, ic54,2)
	CONNECTION(ic54,6, ic54,13)
	CONNECTION("C40",2, ic54,12)

	// Pixel counter of the player car (HC), stops at 160
	// IC63, IC34
	CONNECTION(_7MHZ_M, ic63,3)
	CONNECTION(ic34,11, ic63,2)
	CONNECTION(ic52,10, ic34,13)
	CONNECTION(ic52,8, ic34,12)

	// IC52 '393. Without C23, the car jumps down when it reaches the top position
	CONNECTION(_PL_H_ST, "C23",1)
	CONNECTION(ic63,1, ic52,1)
	CONNECTION("C23",2, ic52,2)
	CONNECTION(ic52,6, ic52,13)
	CONNECTION("C23",2, ic52,12)

	// Window of the player car: VC 48-79, HC 128-159
	// IC48, IC46, IC45, IC51
	CONNECTION(ic54,9, ic48,1)
	CONNECTION(ic54,11, ic48,2)
	CONNECTION(ic54,9, ic46,3)
	CONNECTION(ic46,4, ic45,1)
	CONNECTION(ic54,10, ic45,2)
	CONNECTION(ic54,11, ic45,13)
	CONNECTION(ic48,3, ic51,1)
	CONNECTION(ic45,12, ic51,2)
	CONNECTION(ic45,12, ic51,3)

	// IC46, IC57. The sheet labels pin 5 as 3
	CONNECTION(ic52,8, ic46,5)
	CONNECTION(_COININn, ic57,1)
	CONNECTION(ic46,6, ic57,2)
	CONNECTION(ic52,10, ic57,4)
	CONNECTION(ic52,9, ic57,5)

	// IC56, IC62
	CONNECTION(ic51,4, ic56,4)
	CONNECTION(ic57,6, ic56,5)
	CONNECTION(ic56,6, ic62,9)
	CONNECTION(_EXPLO_ST, ic62,10)

	// IC77 PR-127: straight
	CONNECTION(ic54,3, ic77,8)
	CONNECTION(ic54,4, ic77,7)
	CONNECTION(ic54,5, ic77,6)
	CONNECTION(ic54,6, ic77,5)
	CONNECTION(ic54,11, ic77,4)
	CONNECTION(ic52,5, ic77,3)
	CONNECTION(ic52,6, ic77,2)
	CONNECTION(ic52,11, ic77,1)
	CONNECTION(_VS4, ic77,23)
	CONNECTION(GND, ic77,20)
	CONNECTION(GND, ic77,21)
	CONNECTION(ic66,3, ic77,18)
	CONNECTION(ic66,3, ic77,19)

	// IC84 PR-128: sliding
	CONNECTION(ic54,3, ic84,8)
	CONNECTION(ic54,4, ic84,7)
	CONNECTION(ic54,5, ic84,6)
	CONNECTION(ic54,6, ic84,5)
	CONNECTION(ic54,11, ic84,4)
	CONNECTION(ic52,5, ic84,3)
	CONNECTION(ic52,6, ic84,2)
	CONNECTION(ic52,11, ic84,1)
	CONNECTION(_VS8, ic84,23)
	CONNECTION(ic72,1, ic84,20)
	CONNECTION(ic72,1, ic84,21)
	CONNECTION(_EXPLO_STn, ic84,18)
	CONNECTION(_EXPLO_STn, ic84,19)

	// IC95, IC73
	CONNECTION(_VS16, ic95,4)
	CONNECTION(_ACCIn, ic95,5)
	CONNECTION(_ACCIn, ic95,9)
	CONNECTION(ic73,10, ic95,10)
	CONNECTION(_VS16, ic73,11)

	// IC91, IC98 PR-129, PR-130: spinning after an accident
	CONNECTION(ic54,3, ic91,8)
	CONNECTION(ic54,4, ic91,7)
	CONNECTION(ic54,5, ic91,6)
	CONNECTION(ic54,6, ic91,5)
	CONNECTION(ic54,11, ic91,4)
	CONNECTION(ic52,5, ic91,3)
	CONNECTION(ic52,6, ic91,2)
	CONNECTION(ic52,11, ic91,1)
	CONNECTION(_VS8, ic91,23)
	CONNECTION(ic95,6, ic91,20)
	CONNECTION(ic95,6, ic91,21)
	CONNECTION(_EXPLO_STn, ic91,18)
	CONNECTION(_EXPLO_STn, ic91,19)

	CONNECTION(ic54,3, ic98,8)
	CONNECTION(ic54,4, ic98,7)
	CONNECTION(ic54,5, ic98,6)
	CONNECTION(ic54,6, ic98,5)
	CONNECTION(ic54,11, ic98,4)
	CONNECTION(ic52,5, ic98,3)
	CONNECTION(ic52,6, ic98,2)
	CONNECTION(ic52,11, ic98,1)
	CONNECTION(_VS8, ic98,23)
	CONNECTION(ic95,8, ic98,20)
	CONNECTION(ic95,8, ic98,21)
	CONNECTION(_EXPLO_STn, ic98,18)
	CONNECTION(_EXPLO_STn, ic98,19)

	// Data bus
	CONNECTION(ic77,9, "IC77_84",1)
	CONNECTION(ic77,10, "IC77_84",2)
	CONNECTION(ic77,11, "IC77_84",3)
	CONNECTION(ic77,13, "IC77_84",4)
	CONNECTION(ic77,14, "IC77_84",5)
	CONNECTION(ic77,15, "IC77_84",6)
	CONNECTION(ic77,16, "IC77_84",7)
	CONNECTION(ic77,17, "IC77_84",8)
	CONNECTION(ic84,9, "IC77_84",9)
	CONNECTION(ic84,10, "IC77_84",10)
	CONNECTION(ic84,11, "IC77_84",11)
	CONNECTION(ic84,13, "IC77_84",12)
	CONNECTION(ic84,14, "IC77_84",13)
	CONNECTION(ic84,15, "IC77_84",14)
	CONNECTION(ic84,16, "IC77_84",15)
	CONNECTION(ic84,17, "IC77_84",16)
	CONNECTION(ic91,9, "IC91_98",1)
	CONNECTION(ic91,10, "IC91_98",2)
	CONNECTION(ic91,11, "IC91_98",3)
	CONNECTION(ic91,13, "IC91_98",4)
	CONNECTION(ic91,14, "IC91_98",5)
	CONNECTION(ic91,15, "IC91_98",6)
	CONNECTION(ic91,16, "IC91_98",7)
	CONNECTION(ic91,17, "IC91_98",8)
	CONNECTION(ic98,9, "IC91_98",9)
	CONNECTION(ic98,10, "IC91_98",10)
	CONNECTION(ic98,11, "IC91_98",11)
	CONNECTION(ic98,13, "IC91_98",12)
	CONNECTION(ic98,14, "IC91_98",13)
	CONNECTION(ic98,15, "IC91_98",14)
	CONNECTION(ic98,16, "IC91_98",15)
	CONNECTION(ic98,17, "IC91_98",16)
	CONNECTION("IC77_84",17, "IC77_98",1)
	CONNECTION("IC77_84",18, "IC77_98",2)
	CONNECTION("IC77_84",19, "IC77_98",3)
	CONNECTION("IC77_84",20, "IC77_98",4)
	CONNECTION("IC77_84",21, "IC77_98",5)
	CONNECTION("IC77_84",22, "IC77_98",6)
	CONNECTION("IC77_84",23, "IC77_98",7)
	CONNECTION("IC77_84",24, "IC77_98",8)
	CONNECTION("IC91_98",17, "IC77_98",9)
	CONNECTION("IC91_98",18, "IC77_98",10)
	CONNECTION("IC91_98",19, "IC77_98",11)
	CONNECTION("IC91_98",20, "IC77_98",12)
	CONNECTION("IC91_98",21, "IC77_98",13)
	CONNECTION("IC91_98",22, "IC77_98",14)
	CONNECTION("IC91_98",23, "IC77_98",15)
	CONNECTION("IC91_98",24, "IC77_98",16)

	// IC76 '153
	CONNECTION(ic52,3, ic76,14)
	CONNECTION(ic52,4, ic76,2)
	CONNECTION(ic62,8, ic76,1)
	CONNECTION(ic62,8, ic76,15)
	CONNECTION("IC77_98",17, ic76,6)
	CONNECTION("IC77_98",18, ic76,5)
	CONNECTION("IC77_98",19, ic76,4)
	CONNECTION("IC77_98",20, ic76,3)
	CONNECTION("IC77_98",21, ic76,10)
	CONNECTION("IC77_98",22, ic76,11)
	CONNECTION("IC77_98",23, ic76,12)
	CONNECTION("IC77_98",24, ic76,13)

	// IC83 '42, IC61, IC44
	CONNECTION(ic76,7, ic83,15)
	CONNECTION(ic76,9, ic83,14)
	CONNECTION(ic62,8, ic83,13)
	CONNECTION(ic62,8, ic83,12)
	CONNECTION(ic76,9, ic61,9)
	CONNECTION(ic76,7, ic61,8)
	CONNECTION(ic83,2, ic44,11)

	// Gravel and oil: the car slides for a moment
	// IC66, IC68
	CONNECTION(_GRAVELn, ic66,12)
	CONNECTION(_SLIDEn, ic66,13)
	CONNECTION(_EXPLO_STn, ic68,1)
	CONNECTION(ic83,2, ic68,2)

	// IC119 '123 (the half with pins 1-4 is labeled 19 on the sheet)
	CONNECTION(_SLIDEn, ic119,1)
	CONNECTION(ic68,3, ic119,2)
	CONNECTION(VCC, ic119,3)
	CONNECTION(ic66,11, ic119,9)
	CONNECTION(ic68,3, ic119,10)
	CONNECTION(ic51,7, ic119,11)

	// IC51
	CONNECTION(_HOME_POSn, ic51,5)
	CONNECTION(ic119,13, ic51,6)

	// IC62, IC39 '393, IC45 (labeled 38 and 80 on the sheet): only count in extended play while /ACCI.ST is low
	CONNECTION(ic51,7, ic62,4)
	CONNECTION(_EXTENDn, ic62,5)
	CONNECTION(_VS32, ic39,13)
	CONNECTION(ic62,6, ic39,12)
	CONNECTION(ic39,10, ic45,3)
	CONNECTION(ic39,9, ic45,4)
	CONNECTION(ic39,8, ic45,5)

	// IC72, IC66
	CONNECTION(ic39,8, ic72,3)
	CONNECTION(ic119,5, ic72,2)
	CONNECTION(_ACCIn, ic66,1)
	CONNECTION(ic119,12, ic66,2)

	// Headlights in tunnels. The PROM has the first and the last pixel for each line
	// IC57, IC46
	CONNECTION(ic52,10, ic57,12)
	CONNECTION(ic52,9, ic57,10)
	CONNECTION(ic52,8, ic57,9)
	CONNECTION(_TUNNELn, ic57,13)
	CONNECTION(ic57,8, ic46,9)
	CONNECTION(ic54,8, ic46,11)

	// IC59 PR-125
	CONNECTION(ic54,3, ic59,8)
	CONNECTION(ic54,4, ic59,7)
	CONNECTION(ic54,5, ic59,6)
	CONNECTION(ic54,6, ic59,5)
	CONNECTION(ic54,11, ic59,4)
	CONNECTION(ic54,10, ic59,3)
	CONNECTION(ic54,9, ic59,2)
	CONNECTION(ic46,8, ic59,1)
	CONNECTION(GND, ic59,23)
	CONNECTION(GND, ic59,20)
	CONNECTION(GND, ic59,21)
	CONNECTION(_ACCIn, ic59,18)
	CONNECTION(_ACCIn, ic59,19)

	// IC53, IC58 '85
	CONNECTION(ic52,3, ic53,10)
	CONNECTION(ic52,4, ic53,12)
	CONNECTION(ic52,5, ic53,13)
	CONNECTION(ic52,6, ic53,15)
	CONNECTION(ic59,9, ic53,9)
	CONNECTION(ic59,10, ic53,11)
	CONNECTION(ic59,11, ic53,14)
	CONNECTION(ic59,13, ic53,1)
	CONNECTION(VCC, ic53,2)
	CONNECTION(ic46,10, ic53,3)
	CONNECTION(VCC, ic53,4)

	CONNECTION(ic52,11, ic58,10)
	CONNECTION(ic52,10, ic58,12)
	CONNECTION(ic52,9, ic58,13)
	CONNECTION(ic52,8, ic58,15)
	CONNECTION(ic59,14, ic58,9)
	CONNECTION(ic59,15, ic58,11)
	CONNECTION(ic59,16, ic58,14)
	CONNECTION(ic59,17, ic58,1)
	CONNECTION(VCC, ic58,2)
	CONNECTION(ic53,6, ic58,3)
	CONNECTION(VCC, ic58,4)

	// IC56, IC51
	CONNECTION(ic58,6, "C26",1)
	CONNECTION(ic46,8, ic56,13)
	CONNECTION("C26",2, ic56,12)
	CONNECTION("C26",2, ic56,10)
	CONNECTION(ic57,8, ic56,9)
	CONNECTION(ic56,8, "C39",1)
	CONNECTION(ic66,3, ic51,11)
	CONNECTION(ic56,11, ic51,12)
	CONNECTION("C39",2, ic51,10)

	// Explosion
	// IC74, IC44
	CONNECTION(ic56,6, ic74,5)
	CONNECTION(_EXPLO_SEL_D, ic74,4)
	CONNECTION(_EXPLO_STn, ic74,3)
	CONNECTION(ic74,6, ic44,3)

	// IC65 PR-126
	CONNECTION(ic54,3, ic65,8)
	CONNECTION(ic54,4, ic65,7)
	CONNECTION(ic54,5, ic65,6)
	CONNECTION(ic54,6, ic65,5)
	CONNECTION(ic54,11, ic65,4)
	CONNECTION(ic52,6, ic65,3)
	CONNECTION(ic52,11, ic65,2)
	CONNECTION(_EXPLO_SEL_A, ic65,1)
	CONNECTION(_EXPLO_SEL_B, ic65,23)
	CONNECTION(GND, ic65,20)
	CONNECTION(GND, ic65,21)
	CONNECTION(_EXPLO_ST, ic65,18)
	CONNECTION(_EXPLO_ST, ic65,19)

	// IC64 '151
	CONNECTION(ic52,3, ic64,11)
	CONNECTION(ic52,4, ic64,10)
	CONNECTION(ic52,5, ic64,9)
	CONNECTION(ic65,9, ic64,4)
	CONNECTION(ic65,10, ic64,3)
	CONNECTION(ic65,11, ic64,2)
	CONNECTION(ic65,13, ic64,1)
	CONNECTION(ic65,14, ic64,15)
	CONNECTION(ic65,15, ic64,14)
	CONNECTION(ic65,16, ic64,13)
	CONNECTION(ic65,17, ic64,12)
	CONNECTION(ic44,4, ic64,7)

	// IC63, IC56, IC62: yellow or red
	CONNECTION(_EXPLO_SEL_A, ic63,9)
	CONNECTION(_EXPLO_SEL_C, ic63,8)
	CONNECTION(ic63,10, ic56,1)
	CONNECTION(ic64,5, ic56,2)
	CONNECTION(ic64,6, ic62,12)
	CONNECTION(ic63,10, ic62,13)

	// Splash on both sides of the car
	// IC48, IC46 (labeled 44 on the sheet), IC51, IC45
	CONNECTION(ic54,11, ic48,12)
	CONNECTION(ic54,10, ic48,13)
	CONNECTION(ic54,10, ic46,13)
	CONNECTION(ic54,11, ic48,4)
	CONNECTION(ic46,12, ic48,5)
	CONNECTION(ic48,11, ic51,14)
	CONNECTION(ic48,6, ic51,15)
	CONNECTION(ic57,6, ic45,9)
	CONNECTION(ic51,13, ic45,10)
	CONNECTION(_SPLAY_B, ic45,11)

	// IC71 PR-131
	CONNECTION(ic54,3, ic71,8)
	CONNECTION(ic54,4, ic71,7)
	CONNECTION(ic54,5, ic71,6)
	CONNECTION(ic54,6, ic71,5)
	CONNECTION(ic54,11, ic71,4)
	CONNECTION(ic52,6, ic71,3)
	CONNECTION(ic52,11, ic71,2)
	CONNECTION(_SPLAY_An, ic71,1)
	CONNECTION(ic54,9, ic71,23)
	CONNECTION(GND, ic71,20)
	CONNECTION(GND, ic71,21)
	CONNECTION(VCC, ic71,18)
	CONNECTION(VCC, ic71,19)

	// IC70 '151
	CONNECTION(ic52,3, ic70,11)
	CONNECTION(ic52,4, ic70,10)
	CONNECTION(ic52,5, ic70,9)
	CONNECTION(ic71,9, ic70,4)
	CONNECTION(ic71,10, ic70,3)
	CONNECTION(ic71,11, ic70,2)
	CONNECTION(ic71,13, ic70,1)
	CONNECTION(ic71,14, ic70,15)
	CONNECTION(ic71,15, ic70,14)
	CONNECTION(ic71,16, ic70,13)
	CONNECTION(ic71,17, ic70,12)
	CONNECTION(ic45,8, ic70,7)

	// Page 34: H - Other Car Output & Control
	//////////////////////////////////////////////////////////////////////////

	NET(_VS2          , B77 ic79,11)
	NET(_VS4          , B77 ic79,10)
	NET(_VS8          , B77 ic79,9)
	NET(_VS16         , B77 ic79,8)
	NET(_VS32         , B77 ic78,3)
	NET(_VS64         , B77 ic78,4)
	NET(_VS256        , B77 ic78,6)
	NET(_VS512        , B77 ic78,11)
	NET(_VS1K         , B77 ic78,10)

	// IC79 '393
	CONNECTION(GND, ic79,12)
	CONNECTION(_VSn, ic79,13)

	// IC78 '393
	CONNECTION(GND, ic78,2)
	CONNECTION(GND, ic78,12)
	CONNECTION(ic79,8, ic78,1)
	CONNECTION(ic78,6, ic78,13)

	CHIP("C28", CAPACITOR, &b77_car_enable_desc)
	CHIP("C29", CAPACITOR, &b77_470p_desc)
	CHIP("C41", CAPACITOR, &b77_470p_desc)
	CHIP("C42", CAPACITOR, &b77_470p_desc)
	CHIP("C43", CAPACITOR, &b77_car_enable_desc)
	CHIP("C66", CAPACITOR, &b77_470p_desc)
	CHIP("IC97_110", PROM_BUS)
	CHIP("IC97_124", PROM_BUS)

	NET(_OTHER_BODYn , B77 ic114,12)
	NET(_OTHER_TIARn , B77 ic114,2)
	NET(_OTHER_CARn  , B77 ic114,10)
	NET(_AREA1       , B77 ic94,10)
	NET(_AREA2       , B77 ic94,4)
	NET(_AREA3       , B77 "C28",2)
	NET(_AREA4       , B77 ic106,3)
	NET(_AREA5       , B77 ic94,12)
	NET(_SP_A        , B77 ic115,1)
	NET(_SP_B        , B77 ic115,2)
	NET(_SP_C        , B77 ic115,3)
	NET(_SP_D        , B77 ic115,4)

	// Divider for the horizontal position (on the screen: vertical). It runs a bit longer than a line, depending on the speed

	// IC115 PR-38
	CONNECTION(_ACCE_A, ic115,10)
	CONNECTION(_ACCE_B, ic115,11)
	CONNECTION(_ACCE_C, ic115,12)
	CONNECTION(_ACCE_D, ic115,13)
	CONNECTION(_SP_CONT, ic115,14)
	CONNECTION(GND, ic115,15)

	// IC108 '157
	CONNECTION(_V_CAXVBn, ic108,1)
	CONNECTION(ic115,5, ic108,2)
	CONNECTION(ic115,6, ic108,5)
	CONNECTION(ic115,7, ic108,11)
	CONNECTION(ic115,9, ic108,14)
	CONNECTION(GND, ic108,3)
	CONNECTION(GND, ic108,6)
	CONNECTION(GND, ic108,10)
	CONNECTION(VCC, ic108,13)
	CONNECTION(GND, ic108,15)

	// IC102, IC101 '161
	CONNECTION(VCC, ic102,1)
	CONNECTION(_7MHZ_M, ic102,2)
	CONNECTION(ic108,4, ic102,3)
	CONNECTION(ic108,7, ic102,4)
	CONNECTION(ic108,9, ic102,5)
	CONNECTION(ic108,12, ic102,6)
	CONNECTION(ic81,9, ic102,7)
	CONNECTION("C41",2, ic102,9)
	CONNECTION(VCC, ic102,10)

	CONNECTION(VCC, ic101,1)
	CONNECTION(_7MHZ_M, ic101,2)
	CONNECTION(VCC, ic101,3)
	CONNECTION(VCC, ic101,4)
	CONNECTION(GND, ic101,5)
	CONNECTION(GND, ic101,6)
	CONNECTION(VCC, ic101,7)
	CONNECTION("C41",2, ic101,9)
	CONNECTION(ic102,15, ic101,10)

	// IC87 '107, IC80: reload on every second carry. C42 only filters the clock here, with C41 the load pulse would come too late
	CONNECTION(ic101,15, "C42",1)
	CONNECTION(VCC, ic87,8)
	CONNECTION("C42",2, ic87,9)
	CONNECTION(VCC, ic87,10)
	CONNECTION(VCC, ic87,11)
	CONNECTION(ic102,15, ic80,9)
	CONNECTION(ic101,15, ic80,10)
	CONNECTION(ic87,5, ic80,11)
	CONNECTION(ic80,8, "C41",1)

	// IC86, IC114: once per frame, the divider waits for a moment
	CONNECTION("C41",2, ic86,8)
	CONNECTION(_V_CAXVBn, ic86,9)
	CONNECTION(ic86,10, ic114,3)

	// IC112 '393, IC106, IC113 '85
	CONNECTION(_14MHZ, ic112,13)
	CONNECTION(ic86,10, ic112,12)
	CONNECTION(_SP_IRREGn, ic106,12)
	CONNECTION(_ACCE_C, ic106,13)
	CONNECTION(ic112,11, ic113,9)
	CONNECTION(ic112,10, ic113,11)
	CONNECTION(ic112,9, ic113,14)
	CONNECTION(ic112,8, ic113,1)
	CONNECTION(VCC, ic113,10)
	CONNECTION(_ACCE_B, ic113,12)
	CONNECTION(ic106,11, ic113,13)
	CONNECTION(_ACCE_D, ic113,15)
	CONNECTION(GND, ic113,2)
	CONNECTION(VCC, ic113,3)
	CONNECTION(GND, ic113,4)

	// IC114, IC81
	CONNECTION(ic113,6, ic114,5)
	CONNECTION(ic114,4, ic81,10)
	CONNECTION(ic114,6, ic81,11)
	CONNECTION(ic114,6, ic81,12)

	// Vertical position of three cars (on the screen: horizontal), each turns around at the side of the road

	// IC85
	CONNECTION(VCC, ic85,3)
	CONNECTION(_LI_SIDEn, ic85,4)
	CONNECTION(_L2_SIDEn, ic85,5)
	CONNECTION(_RI_SIDEn, ic85,9)
	CONNECTION(_R2_SIDEn, ic85,10)
	CONNECTION(_R_L_SIDEn, ic85,11)

	// Car 1, 0.25 speed

	// IC95, IC81, IC82
	CONNECTION(ic85,6, ic95,12)
	CONNECTION(ic123,12, ic95,13)
	CONNECTION(ic85,8, ic95,2)
	CONNECTION(ic123,12, ic95,1)
	CONNECTION(ic95,11, ic81,2)
	CONNECTION(ic95,11, ic81,3)
	CONNECTION(ic95,3, ic81,1)
	CONNECTION(ic81,4, ic82,5)

	// IC121 '123: waits after turning around
	CONNECTION(ic121,5, ic121,1)
	CONNECTION(ic81,4, ic121,2)
	CONNECTION(_BRIDGE_AP, ic121,3)
	CONNECTION(ic81,4, ic121,9)
	CONNECTION(ic121,4, ic121,10)
	CONNECTION(_BRIDGE_AP, ic121,11)

	// IC30, IC107
	CONNECTION(_VS4, ic30,4)
	CONNECTION(_VS2, ic30,5)
	CONNECTION(ic121,13, ic107,1)
	CONNECTION(ic30,6, ic107,2)
	CONNECTION(ic121,5, ic107,13)

	// IC89 '157
	CONNECTION(ic107,12, ic89,1)
	CONNECTION(GND, ic89,2)
	CONNECTION(VCC, ic89,3)
	CONNECTION(GND, ic89,5)
	CONNECTION(ic82,6, ic89,6)
	CONNECTION(ic82,6, ic89,10)
	CONNECTION(GND, ic89,11)
	CONNECTION(ic81,4, ic89,13)
	CONNECTION(VCC, ic89,14)
	CONNECTION(GND, ic89,15)

	// IC90, IC96 '161, IC82
	CONNECTION(VCC, ic90,1)
	CONNECTION("C41",2, ic90,2)
	CONNECTION(ic89,4, ic90,3)
	CONNECTION(ic89,7, ic90,4)
	CONNECTION(ic89,9, ic90,5)
	CONNECTION(ic89,12, ic90,6)
	CONNECTION(VCC, ic90,7)
	CONNECTION(ic82,10, ic90,9)
	CONNECTION(_V8n, ic90,10)

	CONNECTION(VCC, ic96,1)
	CONNECTION("C41",2, ic96,2)
	CONNECTION(GND, ic96,3)
	CONNECTION(GND, ic96,4)
	CONNECTION(GND, ic96,5)
	CONNECTION(GND, ic96,6)
	CONNECTION(VCC, ic96,7)
	CONNECTION(ic82,10, ic96,9)
	CONNECTION(ic90,15, ic96,10)
	CONNECTION(ic96,15, ic82,11)

	// IC122, IC123: the car is in 16 of 256 lines
	CONNECTION(ic96,14, ic122,8)
	CONNECTION(ic96,12, ic122,9)
	CONNECTION(ic96,13, ic123,1)
	CONNECTION(ic96,11, ic123,2)
	CONNECTION(ic122,10, ic123,13)

	// Car 2, 0.5 speed

	// IC88, IC81, IC82
	CONNECTION(ic85,6, ic88,1)
	CONNECTION(ic123,6, ic88,2)
	CONNECTION(ic85,8, ic88,13)
	CONNECTION(ic123,6, ic88,12)
	CONNECTION(ic88,3, ic81,15)
	CONNECTION(ic88,11, ic81,14)
	CONNECTION(ic81,13, ic82,9)

	// IC120 '123: waits after turning around
	CONNECTION(ic120,5, ic120,1)
	CONNECTION(ic81,13, ic120,2)
	CONNECTION(_BRIDGE_AP, ic120,3)
	CONNECTION(ic81,13, ic120,9)
	CONNECTION(ic120,4, ic120,10)
	CONNECTION(_BRIDGE_AP, ic120,11)

	// IC107
	CONNECTION(ic120,13, ic107,9)
	CONNECTION(ic120,5, ic107,10)
	CONNECTION(_VS2, ic107,11)

	// IC103 '157
	CONNECTION(ic107,8, ic103,1)
	CONNECTION(GND, ic103,2)
	CONNECTION(VCC, ic103,3)
	CONNECTION(GND, ic103,5)
	CONNECTION(ic82,8, ic103,6)
	CONNECTION(ic82,8, ic103,10)
	CONNECTION(GND, ic103,11)
	CONNECTION(ic81,13, ic103,13)
	CONNECTION(VCC, ic103,14)
	CONNECTION(GND, ic103,15)

	// IC104, IC109 '161, IC82
	CONNECTION(VCC, ic104,1)
	CONNECTION("C41",2, ic104,2)
	CONNECTION(ic103,4, ic104,3)
	CONNECTION(ic103,7, ic104,4)
	CONNECTION(ic103,9, ic104,5)
	CONNECTION(ic103,12, ic104,6)
	CONNECTION(VCC, ic104,7)
	CONNECTION(ic82,4, ic104,9)
	CONNECTION(_V8n, ic104,10)

	CONNECTION(VCC, ic109,1)
	CONNECTION("C41",2, ic109,2)
	CONNECTION(GND, ic109,3)
	CONNECTION(GND, ic109,4)
	CONNECTION(GND, ic109,5)
	CONNECTION(GND, ic109,6)
	CONNECTION(VCC, ic109,7)
	CONNECTION(ic82,4, ic109,9)
	CONNECTION(ic104,15, ic109,10)
	CONNECTION(ic109,15, ic82,3)

	// IC122, IC123: the car is in 16 of 256 lines
	CONNECTION(ic109,14, ic122,3)
	CONNECTION(ic109,12, ic122,2)
	CONNECTION(ic109,13, ic123,3)
	CONNECTION(ic109,11, ic123,5)
	CONNECTION(ic122,1, ic123,4)

	// Car 3, full speed

	// IC88, IC81, IC82
	CONNECTION(ic85,6, ic88,4)
	CONNECTION(ic123,8, ic88,5)
	CONNECTION(ic85,8, ic88,10)
	CONNECTION(ic123,8, ic88,9)
	CONNECTION(ic88,6, ic81,6)
	CONNECTION(ic88,8, ic81,5)
	CONNECTION(ic81,7, ic82,1)

	// IC117, IC116 '161, IC82
	CONNECTION(VCC, ic117,1)
	CONNECTION("C41",2, ic117,2)
	CONNECTION(VCC, ic117,3)
	CONNECTION(ic82,2, ic117,4)
	CONNECTION(ic82,2, ic117,5)
	CONNECTION(ic81,7, ic117,6)
	CONNECTION(VCC, ic117,7)
	CONNECTION(ic82,12, ic117,9)
	CONNECTION(_V8n, ic117,10)

	CONNECTION(VCC, ic116,1)
	CONNECTION("C41",2, ic116,2)
	CONNECTION(GND, ic116,3)
	CONNECTION(GND, ic116,4)
	CONNECTION(GND, ic116,5)
	CONNECTION(GND, ic116,6)
	CONNECTION(VCC, ic116,7)
	CONNECTION(ic82,12, ic116,9)
	CONNECTION(ic117,15, ic116,10)
	CONNECTION(ic116,15, ic82,13)

	// IC122, IC123: the car is in 16 of 256 lines
	CONNECTION(ic116,14, ic122,11)
	CONNECTION(ic116,12, ic122,12)
	CONNECTION(ic116,13, ic123,11)
	CONNECTION(ic116,11, ic123,9)
	CONNECTION(ic122,13, ic123,10)

	// Which car is shown in which area of the screen

	// IC94 '259, IC107, IC106
	CONNECTION(ic101,13, ic94,1)
	CONNECTION(ic101,12, ic94,2)
	CONNECTION(ic101,11, ic94,3)
	CONNECTION(VCC, ic94,13)
	CONNECTION(ic87,6, ic94,14)
	CONNECTION(GND, ic94,15)
	CONNECTION(ic94,9, "C28",1)
	CONNECTION(ic87,5, ic107,3)
	CONNECTION(ic101,13, ic107,4)
	CONNECTION(ic101,12, ic107,5)
	CONNECTION(ic107,6, ic106,1)
	CONNECTION(ic101,11, ic106,2)

	// IC106, IC86, IC112 '393: number of the zone, up to 3
	CONNECTION(ic112,4, ic106,9)
	CONNECTION(ic112,3, ic106,10)
	CONNECTION(_CAR_NO_CONTn, ic86,5)
	CONNECTION(ic106,8, ic86,6)
	CONNECTION(ic86,4, "C29",1)
	CONNECTION("C29",2, ic112,1)
	CONNECTION(_CAR_CONT_CL, ic112,2)

	// IC105 PR-39
	CONNECTION(_VS256, ic105,10)
	CONNECTION(_VS512, ic105,11)
	CONNECTION(_VS1K, ic105,12)
	CONNECTION(ic112,3, ic105,13)
	CONNECTION(ic112,4, ic105,14)
	CONNECTION(GND, ic105,15)

	// IC86, IC93, IC66
	CONNECTION(_HSn, ic86,11)
	CONNECTION(_VSn, ic86,12)
	CONNECTION(_AREA3, ic93,1)
	CONNECTION(ic86,13, ic93,2)
	CONNECTION(ic86,13, ic93,4)
	CONNECTION(_AREA2, ic93,5)
	CONNECTION(_AREA5, ic93,9)
	CONNECTION(ic86,13, ic93,10)
	CONNECTION(_AREA4, ic93,12)
	CONNECTION(ic86,13, ic93,13)
	CONNECTION(ic86,13, ic66,4)
	CONNECTION(_AREA1, ic66,5)

	// IC99 '74
	CONNECTION(VCC, ic99,1)
	CONNECTION(ic105,2, ic99,2)
	CONNECTION(ic93,3, ic99,3)
	CONNECTION(VCC, ic99,4)
	CONNECTION(VCC, ic99,10)
	CONNECTION(ic93,11, ic99,11)
	CONNECTION(ic105,4, ic99,12)
	CONNECTION(VCC, ic99,13)

	// IC92 '74
	CONNECTION(VCC, ic92,1)
	CONNECTION(ic105,1, ic92,2)
	CONNECTION(ic93,8, ic92,3)
	CONNECTION(VCC, ic92,4)
	CONNECTION(VCC, ic92,10)
	CONNECTION(ic93,6, ic92,11)
	CONNECTION(ic105,3, ic92,12)
	CONNECTION(VCC, ic92,13)

	// IC106, IC75 '74: no car 3 on bridges
	CONNECTION(_EXT_500n, ic106,4)
	CONNECTION(ic105,5, ic106,5)
	CONNECTION(ic66,6, "C66",1)
	CONNECTION(VCC, ic75,1)
	CONNECTION(ic106,6, ic75,2)
	CONNECTION("C66",2, ic75,3)
	CONNECTION(VCC, ic75,4)

	// IC100 '50, IC68
	CONNECTION(ic99,5, ic100,1)
	CONNECTION(_AREA3, ic100,13)
	CONNECTION(ic99,9, ic100,9)
	CONNECTION(_AREA4, ic100,10)
	CONNECTION(ic92,5, ic100,2)
	CONNECTION(_AREA5, ic100,3)
	CONNECTION(ic92,9, ic100,4)
	CONNECTION(_AREA2, ic100,5)
	CONNECTION(ic75,5, ic68,9)
	CONNECTION(_AREA1, ic68,10)
	CONNECTION(ic68,8, "C43",1)

	// Picture

	// IC97, IC110, IC124 '367
	CONNECTION(ic100,8, ic97,1)
	CONNECTION(ic100,8, ic97,15)
	CONNECTION(ic90,14, ic97,2)
	CONNECTION(ic90,13, ic97,4)
	CONNECTION(ic90,12, ic97,6)
	CONNECTION(ic90,11, ic97,10)
	CONNECTION(VCC, ic97,12)
	CONNECTION(ic123,12, ic97,14)

	CONNECTION(ic100,6, ic110,1)
	CONNECTION(ic100,6, ic110,15)
	CONNECTION(ic104,14, ic110,2)
	CONNECTION(ic104,13, ic110,4)
	CONNECTION(ic104,12, ic110,6)
	CONNECTION(ic104,11, ic110,10)
	CONNECTION(VCC, ic110,12)
	CONNECTION(ic123,6, ic110,14)

	CONNECTION("C43",2, ic124,1)
	CONNECTION("C43",2, ic124,15)
	CONNECTION(ic117,14, ic124,2)
	CONNECTION(ic117,13, ic124,4)
	CONNECTION(ic117,12, ic124,6)
	CONNECTION(ic117,11, ic124,10)
	CONNECTION(VCC, ic124,12)
	CONNECTION(ic123,8, ic124,14)

	// Bus with pull-ups
	CONNECTION(ic97,3, "IC97_110",1)
	CONNECTION(ic97,5, "IC97_110",2)
	CONNECTION(ic97,7, "IC97_110",3)
	CONNECTION(ic97,9, "IC97_110",4)
	CONNECTION(ic97,13, "IC97_110",5)
	CONNECTION(ic110,3, "IC97_110",9)
	CONNECTION(ic110,5, "IC97_110",10)
	CONNECTION(ic110,7, "IC97_110",11)
	CONNECTION(ic110,9, "IC97_110",12)
	CONNECTION(ic110,13, "IC97_110",13)
	CONNECTION("IC97_110",17, "IC97_124",1)
	CONNECTION("IC97_110",18, "IC97_124",2)
	CONNECTION("IC97_110",19, "IC97_124",3)
	CONNECTION("IC97_110",20, "IC97_124",4)
	CONNECTION("IC97_110",21, "IC97_124",5)
	CONNECTION(ic124,3, "IC97_124",9)
	CONNECTION(ic124,5, "IC97_124",10)
	CONNECTION(ic124,7, "IC97_124",11)
	CONNECTION(ic124,9, "IC97_124",12)
	CONNECTION(ic124,13, "IC97_124",13)
	CONNECTION(VCC, "IC97_110",6)
	CONNECTION(VCC, "IC97_110",7)
	CONNECTION(VCC, "IC97_110",8)
	CONNECTION(VCC, "IC97_110",14)
	CONNECTION(VCC, "IC97_110",15)
	CONNECTION(VCC, "IC97_110",16)
	CONNECTION(VCC, "IC97_124",6)
	CONNECTION(VCC, "IC97_124",7)
	CONNECTION(VCC, "IC97_124",8)
	CONNECTION(VCC, "IC97_124",14)
	CONNECTION(VCC, "IC97_124",15)
	CONNECTION(VCC, "IC97_124",16)

	// IC111 PR-132
	CONNECTION("IC97_124",17, ic111,8)
	CONNECTION("IC97_124",18, ic111,7)
	CONNECTION("IC97_124",19, ic111,6)
	CONNECTION("IC97_124",20, ic111,5)
	CONNECTION(ic102,13, ic111,4)
	CONNECTION(ic102,12, ic111,3)
	CONNECTION(ic102,11, ic111,2)
	CONNECTION(ic101,14, ic111,1)
	CONNECTION(_VS4, ic111,23)
	CONNECTION(VCC, ic111,18)
	CONNECTION(VCC, ic111,19)
	CONNECTION(GND, ic111,20)
	CONNECTION(GND, ic111,21)

	// IC118 '157, IC114
	CONNECTION(ic102,14, ic118,1)
	CONNECTION("IC97_124",21, ic118,15)
	CONNECTION(ic111,9, ic118,2)
	CONNECTION(ic111,10, ic118,3)
	CONNECTION(ic111,11, ic118,5)
	CONNECTION(ic111,13, ic118,6)
	CONNECTION(ic111,14, ic118,11)
	CONNECTION(ic111,15, ic118,10)
	CONNECTION(ic111,16, ic118,14)
	CONNECTION(ic111,17, ic118,13)
	CONNECTION(ic118,7, ic114,1)
	CONNECTION(ic118,9, ic114,13)
	CONNECTION(ic118,12, ic114,11)

	// IC75 '74, IC29: /F-SOUND (S)
	CONNECTION(VCC, ic75,10)
	CONNECTION("IC97_124",21, ic75,11)
	CONNECTION(_H6n, ic75,12)
	CONNECTION(_H8n, ic75,13)
	CONNECTION(ic75,8, ic29,11)

	// IC29: Vs/16 (I)
	CONNECTION(_VS16, ic29,5)

	// Performance
	//////////////////////////////////////////////////////////////////////////

	LAZY_EVALUATION_ENABLE(ic119, 2, 10) // low outside of the car
	LAZY_EVALUATION(ic66) // the texture of the rough road only matters under the car
	LAZY_EVALUATION_ENABLE_GATE(ic80, 6, 5) // low outside of the car. Not the other gates, 8 is part of a feedback loop
	LAZY_EVALUATION(ic14) // so does the picture of the bridge

	// Graphics PROMs and their multiplexers. Not the comparators for the position of the car (IC17, IC18, IC41, IC42),
	// they clear counters and cost twice as much when lazy
	LAZY_EVALUATION(ic59)
	LAZY_EVALUATION(ic65)
	LAZY_EVALUATION(ic71)
	LAZY_EVALUATION(ic77)
	LAZY_EVALUATION(ic84)
	LAZY_EVALUATION(ic91)
	LAZY_EVALUATION(ic98)
	LAZY_EVALUATION("IC77_84")
	LAZY_EVALUATION("IC91_98")
	LAZY_EVALUATION("IC77_98")
	LAZY_EVALUATION(ic76)
	LAZY_EVALUATION(ic83)
	LAZY_EVALUATION(ic61)
	LAZY_EVALUATION(ic64)
	LAZY_EVALUATION(ic70)
	LAZY_EVALUATION(ic111)
	LAZY_EVALUATION(ic118)
	LAZY_EVALUATION("IC97_110")
	LAZY_EVALUATION("IC97_124")

	// Edges of the road, high in lines without another car. Then everything that only looks for the edges of a bridge
	// can sleep (B78 IC11 etc.)
	LAZY_EVALUATION(ic85)
	LAZY_EVALUATION_ENABLE(ic88, 2, 5, 9, 12)
	LAZY_EVALUATION_ENABLE(ic95, 1, 13)
CIRCUIT_LAYOUT_END

#pragma endregion

#pragma region B97

// 96597: score, high scores and their display. Chips are named by their position on the board.
// Some gates have a wrong or double label on the sheet. They are in the 7402s and 7404s here that have free gates,
// a photo of the board shows that there are no others. 2E-1 is a 7417 there, not a 7416
// Pages 28 (I), 29 (K) and 30 (J) of monaco gp.pdf
static CIRCUIT_LAYOUT(board97)
	CHIP("SAVE", DIPSWITCH, &b97_save_desc) // only for the setting
	CHIP("SCORES", SCORE_MEMORY, &score_memory)
	CHIP("2E-1", 7417)
	CHIP("2H", 7408)
	CHIP("3F", 7485)
	CHIP("4F", 7485)
	CHIP("5F", 7485)
	CHIP("6F", 7485)
	CHIP("3H", 7485)
	CHIP("4H", 7485)
	CHIP("5H", 7485)
	CHIP("6H", 7485)
	CHIP("3E", 8216)
	CHIP("4E", 8216)
	CHIP("5E", 8216)
	CHIP("6E", 8216)
	CHIP("7F", 74390)
	CHIP("8F", 74390)
	CHIP("9F", 74393)
	CHIP("7H", 74192)
	CHIP("8H", 74192)
	CHIP("9H", 74192)
	CHIP("10H", 74192)
	CHIP("10A", 74259)
	CHIP("10B", 74390)
	CHIP("10C", 74390)
	CHIP("10D", 74390)
	CHIP("10F", 2111, &b97_10f_desc)
	CHIP("11A", 74390)
	CHIP("11B", 7408)
	CHIP("11C", 7432)
	CHIP("11D", 7404)
	CHIP("11E", 2111, &b97_11e_desc)
	CHIP("11F", 2111, &b97_11f_desc)
	CHIP("11H", 2111, &b97_11h_desc)
	CHIP("12A", 7442)
	CHIP("12B", 74107)
	CHIP("12C", 74393)
	CHIP("12D", 74393)
	CHIP("12E", 7402)
	CHIP("12F", 7430)
	CHIP("13A", 7404)
	CHIP("13D", 7404)
	CHIP("13E", 74279)
	CHIP("13F", 7402)
	CHIP("13H", 7400)
	CHIP("14H", 74259)
	CHIP("13C", 74259)
	CHIP("C1", CAPACITOR, &b97_c1_desc)

	NET(_S_100_A     , B97 "2E-1",12)
	NET(_S_100_B     , B97 "2E-1",2)
	NET(_S_100_C     , B97 "2E-1",8)
	NET(_S_100_D     , B97 "2E-1",4)
	NET(_S_100_D_buf , B97 "2E-1",10)
	NET(_SP_CONT     , B97 "13E",13)
	NET(_LATCH_CL    , B97 "13A",6)

	// 13H, 13A: reset for each new game
	CONNECTION(B77 ic31,4, "13H",1) // /COIN & TEST
	CONNECTION(_INI_RESETn, "13H",2)
	CONNECTION("13H",3, "13A",1)

	// 12F, 13H: the score stops at 9999
	CONNECTION("7F",3, "12F",6)
	CONNECTION("7F",7, "12F",12)
	CONNECTION("7F",13, "12F",11)
	CONNECTION("7F",9, "12F",4)
	CONNECTION("8F",3, "12F",5)
	CONNECTION("8F",7, "12F",2)
	CONNECTION("8F",13, "12F",3)
	CONNECTION("8F",9, "12F",1)
	CONNECTION(B77 ic13,10, "13H",12) // /SCORE CP
	CONNECTION("12F",8, "13H",13)

	// 7F, 8F '390: score, 4 digits
	CONNECTION("13H",3, "7F",2)
	CONNECTION("13H",3, "7F",14)
	CONNECTION("13H",3, "8F",2)
	CONNECTION("13H",3, "8F",14)
	CONNECTION("13H",11, "7F",1)
	CONNECTION("7F",3, "7F",4)
	CONNECTION("7F",7, "7F",15)
	CONNECTION("7F",13, "7F",12)
	CONNECTION("7F",9, "8F",1)
	CONNECTION("8F",3, "8F",4)
	CONNECTION("8F",7, "8F",15)
	CONNECTION("8F",13, "8F",12)

	// S-100: hundreds of the score, for the zones. D is also high unless the tens are 4-7, so that the zones start at x80
	CONNECTION("7F",10, "11D",13)
	CONNECTION("11D",12, "11C",12)
	CONNECTION("8F",7, "11C",13)
	CONNECTION("8F",3, "2E-1",13)
	CONNECTION("8F",5, "2E-1",1)
	CONNECTION("8F",6, "2E-1",9)
	CONNECTION("11C",11, "2E-1",3)
	CONNECTION("8F",7, "2E-1",11)

	// 13H, 13E: SP.CONT., from 6000 points
	CONNECTION("8F",11, "13H",4)
	CONNECTION("8F",10, "13H",5)
	CONNECTION("13H",6, "C1",1)
	CONNECTION("C1",2, "13E",15)
	CONNECTION("13A",2, "13E",14)

	// 12C, 13A: after power on, wait for 8 periods of V2
	CONNECTION("12C",8, "12E",3)
	CONNECTION(_V2, "12E",2)
	CONNECTION("12E",1, "12C",13)
	CONNECTION(_INI_RESETn, "13A",11)
	CONNECTION("13A",10, "12C",12)
	CONNECTION("12C",8, "13A",5)

	// 11A '390, 12A '42: after a game 1. next address, 2. load 9999 into the '192, 3. write the score to the RAM, 4. start searching
	CONNECTION("11A",7, "11B",12)
	CONNECTION(_INI_RESETn, "11B",13)
	CONNECTION("11B",11, "13F",3)
	CONNECTION(_H5, "13F",2)
	CONNECTION("13F",1, "11A",1)
	CONNECTION(_INI_RESETn, "2H",10)
	CONNECTION(B77 ic31,6, "2H",9) // GAME
	CONNECTION("2H",8, "11A",2)
	CONNECTION("11A",3, "11A",4)
	CONNECTION("11A",3, "13A",9)
	CONNECTION("11A",5, "12A",15)
	CONNECTION("11A",6, "12A",14)
	CONNECTION("11A",7, "12A",13)
	CONNECTION("13A",8, "12A",12)
	CONNECTION("12A",4, "13F",5)
	CONNECTION("13A",6, "13F",6)
	CONNECTION("11A",6, "11D",5)

	// 12B, 12C, 12D: the search. Compares each of the 256 scores in the RAM with 9999, 9998, ... 0 (1.4 seconds)
	CONNECTION("SCORES",4, "11C",1)
	CONNECTION("13D",8, "11C",2)
	CONNECTION("11C",3, "12B",12)
	CONNECTION(VCC, "12B",1)
	CONNECTION(VCC, "12B",4)
	CONNECTION("13A",2, "12B",13)
	CONNECTION("12B",2, "12E",5)
	CONNECTION(_14MHZ, "12E",6)
	CONNECTION("12E",4, "12C",1)
	CONNECTION("13H",3, "12C",2)
	CONNECTION("13H",3, "12D",12)
	CONNECTION("13H",3, "12D",2)
	CONNECTION("12C",5, "12D",13)
	CONNECTION("12D",8, "12D",1)

	// 13C '259 ("J2" on the sheet) as decoder: compare the RAM first, then the score
	CONNECTION(GND, "13C",14)
	CONNECTION(GND, "13C",15)
	CONNECTION(GND, "13C",3)
	CONNECTION("12C",3, "13C",13)
	CONNECTION("12C",4, "13C",1)
	CONNECTION("12C",5, "13C",2)

	// 9F '393: RAM address, never cleared
	CONNECTION("12A",1, "13D",5)
	CONNECTION("12C",5, "11C",4)
	CONNECTION("13D",6, "11C",5)
	CONNECTION("11C",6, "9F",1)
	CONNECTION(GND, "9F",2)
	CONNECTION(GND, "9F",12)
	CONNECTION("9F",6, "9F",13)

	// 10F, 11F, 11E, 11H 2111: RAM. 6E, 5E, 4E, 3E 8216
	CONNECTION("12A",3, "13D",3)
	CONNECTION("9F",3, "10F",4)
	CONNECTION("9F",4, "10F",3)
	CONNECTION("9F",5, "10F",2)
	CONNECTION("9F",6, "10F",1)
	CONNECTION("9F",11, "10F",17)
	CONNECTION("9F",10, "10F",5)
	CONNECTION("9F",9, "10F",6)
	CONNECTION("9F",8, "10F",7)
	CONNECTION(GND, "10F",10)
	CONNECTION(GND, "10F",15)
	CONNECTION("13D",4, "10F",9)
	CONNECTION("12A",3, "10F",16)
	CONNECTION("9F",3, "11F",4)
	CONNECTION("9F",4, "11F",3)
	CONNECTION("9F",5, "11F",2)
	CONNECTION("9F",6, "11F",1)
	CONNECTION("9F",11, "11F",17)
	CONNECTION("9F",10, "11F",5)
	CONNECTION("9F",9, "11F",6)
	CONNECTION("9F",8, "11F",7)
	CONNECTION(GND, "11F",10)
	CONNECTION(GND, "11F",15)
	CONNECTION("13D",4, "11F",9)
	CONNECTION("12A",3, "11F",16)
	CONNECTION("9F",3, "11E",4)
	CONNECTION("9F",4, "11E",3)
	CONNECTION("9F",5, "11E",2)
	CONNECTION("9F",6, "11E",1)
	CONNECTION("9F",11, "11E",17)
	CONNECTION("9F",10, "11E",5)
	CONNECTION("9F",9, "11E",6)
	CONNECTION("9F",8, "11E",7)
	CONNECTION(GND, "11E",10)
	CONNECTION(GND, "11E",15)
	CONNECTION("13D",4, "11E",9)
	CONNECTION("12A",3, "11E",16)
	CONNECTION("9F",3, "11H",4)
	CONNECTION("9F",4, "11H",3)
	CONNECTION("9F",5, "11H",2)
	CONNECTION("9F",6, "11H",1)
	CONNECTION("9F",11, "11H",17)
	CONNECTION("9F",10, "11H",5)
	CONNECTION("9F",9, "11H",6)
	CONNECTION("9F",8, "11H",7)
	CONNECTION(GND, "11H",10)
	CONNECTION(GND, "11H",15)
	CONNECTION("13D",4, "11H",9)
	CONNECTION("12A",3, "11H",16)

	CONNECTION(GND, "6E",1)
	CONNECTION("11D",6, "6E",15)
	CONNECTION("7F",3, "6E",4)
	CONNECTION("10F",11, "6E",17)
	CONNECTION("6E",3, "10F",19)
	CONNECTION("7F",5, "6E",7)
	CONNECTION("10F",12, "6E",18)
	CONNECTION("6E",6, "10F",20)
	CONNECTION("7F",6, "6E",9)
	CONNECTION("10F",13, "6E",19)
	CONNECTION("6E",10, "10F",21)
	CONNECTION("7F",7, "6E",12)
	CONNECTION("10F",14, "6E",20)
	CONNECTION("6E",13, "10F",22)

	CONNECTION(GND, "5E",1)
	CONNECTION("11D",6, "5E",15)
	CONNECTION("7F",13, "5E",4)
	CONNECTION("11F",11, "5E",17)
	CONNECTION("5E",3, "11F",19)
	CONNECTION("7F",11, "5E",7)
	CONNECTION("11F",12, "5E",18)
	CONNECTION("5E",6, "11F",20)
	CONNECTION("7F",10, "5E",9)
	CONNECTION("11F",13, "5E",19)
	CONNECTION("5E",10, "11F",21)
	CONNECTION("7F",9, "5E",12)
	CONNECTION("11F",14, "5E",20)
	CONNECTION("5E",13, "11F",22)

	CONNECTION(GND, "4E",1)
	CONNECTION("11D",6, "4E",15)
	CONNECTION("8F",3, "4E",4)
	CONNECTION("11E",11, "4E",17)
	CONNECTION("4E",3, "11E",19)
	CONNECTION("8F",5, "4E",7)
	CONNECTION("11E",12, "4E",18)
	CONNECTION("4E",6, "11E",20)
	CONNECTION("8F",6, "4E",9)
	CONNECTION("11E",13, "4E",19)
	CONNECTION("4E",10, "11E",21)
	CONNECTION("8F",7, "4E",12)
	CONNECTION("11E",14, "4E",20)
	CONNECTION("4E",13, "11E",22)

	CONNECTION(GND, "3E",1)
	CONNECTION("11D",6, "3E",15)
	CONNECTION("8F",13, "3E",4)
	CONNECTION("11H",11, "3E",17)
	CONNECTION("3E",3, "11H",19)
	CONNECTION("8F",11, "3E",7)
	CONNECTION("11H",12, "3E",18)
	CONNECTION("3E",6, "11H",20)
	CONNECTION("8F",10, "3E",9)
	CONNECTION("11H",13, "3E",19)
	CONNECTION("3E",10, "11H",21)
	CONNECTION("8F",9, "3E",12)
	CONNECTION("11H",14, "3E",20)
	CONNECTION("3E",13, "11H",22)

	// 7H, 8H, 9H, 10H '192: counts down from 9999
	CONNECTION("12D",6, "11D",9)
	CONNECTION("11D",8, "7H",4)
	CONNECTION(VCC, "7H",5)
	CONNECTION("12A",2, "7H",11)
	CONNECTION(GND, "7H",14)
	CONNECTION(VCC, "7H",15)
	CONNECTION(GND, "7H",1)
	CONNECTION(GND, "7H",10)
	CONNECTION(VCC, "7H",9)
	CONNECTION("7H",13, "8H",4)
	CONNECTION(VCC, "8H",5)
	CONNECTION("12A",2, "8H",11)
	CONNECTION(GND, "8H",14)
	CONNECTION(VCC, "8H",15)
	CONNECTION(GND, "8H",1)
	CONNECTION(GND, "8H",10)
	CONNECTION(VCC, "8H",9)
	CONNECTION("8H",13, "9H",4)
	CONNECTION(VCC, "9H",5)
	CONNECTION("12A",2, "9H",11)
	CONNECTION(GND, "9H",14)
	CONNECTION(VCC, "9H",15)
	CONNECTION(GND, "9H",1)
	CONNECTION(GND, "9H",10)
	CONNECTION(VCC, "9H",9)
	CONNECTION("9H",13, "10H",4)
	CONNECTION(VCC, "10H",5)
	CONNECTION("12A",2, "10H",11)
	CONNECTION(GND, "10H",14)
	CONNECTION(VCC, "10H",15)
	CONNECTION(GND, "10H",1)
	CONNECTION(GND, "10H",10)
	CONNECTION(VCC, "10H",9)
	CONNECTION("10H",13, "13D",9)

	// 6H, 5H, 4H, 3H '85: score
	CONNECTION(VCC, "6H",2)
	CONNECTION(VCC, "6H",4)
	CONNECTION("13C",7, "6H",3)
	CONNECTION("7F",3, "6H",10)
	CONNECTION("7H",3, "6H",9)
	CONNECTION("7F",5, "6H",12)
	CONNECTION("7H",2, "6H",11)
	CONNECTION("7F",6, "6H",13)
	CONNECTION("7H",6, "6H",14)
	CONNECTION("7F",7, "6H",15)
	CONNECTION("7H",7, "6H",1)
	CONNECTION(VCC, "5H",2)
	CONNECTION(VCC, "5H",4)
	CONNECTION("6H",6, "5H",3)
	CONNECTION("7F",13, "5H",10)
	CONNECTION("8H",3, "5H",9)
	CONNECTION("7F",11, "5H",12)
	CONNECTION("8H",2, "5H",11)
	CONNECTION("7F",10, "5H",13)
	CONNECTION("8H",6, "5H",14)
	CONNECTION("7F",9, "5H",15)
	CONNECTION("8H",7, "5H",1)
	CONNECTION(VCC, "4H",2)
	CONNECTION(VCC, "4H",4)
	CONNECTION("5H",6, "4H",3)
	CONNECTION("8F",3, "4H",10)
	CONNECTION("9H",3, "4H",9)
	CONNECTION("8F",5, "4H",12)
	CONNECTION("9H",2, "4H",11)
	CONNECTION("8F",6, "4H",13)
	CONNECTION("9H",6, "4H",14)
	CONNECTION("8F",7, "4H",15)
	CONNECTION("9H",7, "4H",1)
	CONNECTION(VCC, "3H",2)
	CONNECTION(VCC, "3H",4)
	CONNECTION("4H",6, "3H",3)
	CONNECTION("8F",13, "3H",10)
	CONNECTION("10H",3, "3H",9)
	CONNECTION("8F",11, "3H",12)
	CONNECTION("10H",2, "3H",11)
	CONNECTION("8F",10, "3H",13)
	CONNECTION("10H",6, "3H",14)
	CONNECTION("8F",9, "3H",15)
	CONNECTION("10H",7, "3H",1)

	// 6F, 5F, 4F, 3F '85: RAM
	CONNECTION(VCC, "6F",2)
	CONNECTION(VCC, "6F",4)
	CONNECTION("13C",6, "6F",3)
	CONNECTION("6E",2, "6F",10)
	CONNECTION("7H",3, "6F",9)
	CONNECTION("6E",5, "6F",12)
	CONNECTION("7H",2, "6F",11)
	CONNECTION("6E",11, "6F",13)
	CONNECTION("7H",6, "6F",14)
	CONNECTION("6E",14, "6F",15)
	CONNECTION("7H",7, "6F",1)
	CONNECTION(VCC, "5F",2)
	CONNECTION(VCC, "5F",4)
	CONNECTION("6F",6, "5F",3)
	CONNECTION("5E",2, "5F",10)
	CONNECTION("8H",3, "5F",9)
	CONNECTION("5E",5, "5F",12)
	CONNECTION("8H",2, "5F",11)
	CONNECTION("5E",11, "5F",13)
	CONNECTION("8H",6, "5F",14)
	CONNECTION("5E",14, "5F",15)
	CONNECTION("8H",7, "5F",1)
	CONNECTION(VCC, "4F",2)
	CONNECTION(VCC, "4F",4)
	CONNECTION("5F",6, "4F",3)
	CONNECTION("4E",2, "4F",10)
	CONNECTION("9H",3, "4F",9)
	CONNECTION("4E",5, "4F",12)
	CONNECTION("9H",2, "4F",11)
	CONNECTION("4E",11, "4F",13)
	CONNECTION("9H",6, "4F",14)
	CONNECTION("4E",14, "4F",15)
	CONNECTION("9H",7, "4F",1)
	CONNECTION(VCC, "3F",2)
	CONNECTION(VCC, "3F",4)
	CONNECTION("4F",6, "3F",3)
	CONNECTION("3E",2, "3F",10)
	CONNECTION("10H",3, "3F",9)
	CONNECTION("3E",5, "3F",12)
	CONNECTION("10H",2, "3F",11)
	CONNECTION("3E",11, "3F",13)
	CONNECTION("10H",6, "3F",14)
	CONNECTION("3E",14, "3F",15)
	CONNECTION("10H",7, "3F",1)

	// 12B: high until the score was found
	CONNECTION(VCC, "12B",8)
	CONNECTION(GND, "12B",11)
	CONNECTION("3H",6, "12B",9)
	CONNECTION("13A",2, "12B",10)

	// 11A '390, 10A '259: 1ST - 5TH, clocks for the best 5 scores (K)
	CONNECTION("13A",2, "13D",1)
	CONNECTION("11A",9, "11D",11)
	CONNECTION("11D",10, "11B",4)
	CONNECTION("3F",6, "11B",5)
	CONNECTION("11B",6, "11A",15)
	CONNECTION("11A",13, "11A",12)
	CONNECTION("13D",2, "11A",14)
	CONNECTION("11B",6, "10A",13)
	CONNECTION(GND, "10A",14)
	CONNECTION(GND, "10A",15)
	CONNECTION("11A",13, "10A",1)
	CONNECTION("11A",11, "10A",2)
	CONNECTION("11A",10, "10A",3)

	// 10B, 10C, 10D '390: N, number of players (J)
	CONNECTION("13F",4, "SCORES",1)
	CONNECTION("13A",6, "SCORES",2)
	CONNECTION("SCORES",3, "10B",1)
	CONNECTION("13A",6, "10B",2)
	CONNECTION("10B",3, "10B",4)
	CONNECTION("13A",6, "10C",2)
	CONNECTION("10C",3, "10C",4)
	CONNECTION("13A",6, "10D",2)
	CONNECTION("10D",3, "10D",4)
	CONNECTION("10B",7, "10C",1)
	CONNECTION("10C",7, "10D",1)

	// 10B, 10C, 10D '390: R, rank of the score (J)
	CONNECTION("3F",6, "11B",9)
	CONNECTION("12B",6, "11B",10)
	CONNECTION("11B",8, "10B",15)
	CONNECTION("13D",2, "10B",14)
	CONNECTION("10B",13, "10B",12)
	CONNECTION("13D",2, "10C",14)
	CONNECTION("10C",13, "10C",12)
	CONNECTION("13D",2, "10D",14)
	CONNECTION("10D",13, "10D",12)
	CONNECTION("10B",9, "10C",15)
	CONNECTION("10C",9, "10D",15)

	// 14H '259: 1ST FLASH - 5TH FLASH, the score blinks if it is one of the best 5 (J)
	CONNECTION("10B",9, "13A",13)
	CONNECTION("13A",12, "13E",2)
	CONNECTION(VCC, "13E",3)
	CONNECTION("13A",2, "13E",1)
	CONNECTION("12B",6, "12E",12)
	CONNECTION(B77 ic29,6, "12E",11) // Vs/16
	CONNECTION("12E",13, "14H",13)
	CONNECTION("13E",4, "14H",14)
	CONNECTION("11A",9, "14H",15)
	CONNECTION("10B",13, "14H",1)
	CONNECTION("10B",11, "14H",2)
	CONNECTION("10B",10, "14H",3)

	// Page 29: K - Best 5 Scores
	//////////////////////////////////////////////////////////////////////////

	CHIP("9A", 74174)
	CHIP("8A", 74174)
	CHIP("7A", 74174)
	CHIP("9B", 74174)
	CHIP("8B", 74174)
	CHIP("7B", 74174)
	CHIP("9C", 74174)
	CHIP("8C", 74174)
	CHIP("7C", 74174)
	CHIP("9D", 74174)
	CHIP("8D", 74174)
	CHIP("7D", 74174)
	CHIP("9E", 74174)
	CHIP("8E", 74174)
	CHIP("7E", 74174)

	// 11D: LATCH CL.
	CONNECTION(_LATCH_CL, "11D",1)
	CONNECTION(_LATCH_CL, "11D",3)

	// 1ST: 9A, 8A, 7A '174
	CONNECTION("11D",2, "9A",1)
	CONNECTION("10A",4, "9A",9)
	CONNECTION("11D",2, "8A",1)
	CONNECTION("10A",4, "8A",9)
	CONNECTION("11D",2, "7A",1)
	CONNECTION("10A",4, "7A",9)
	CONNECTION("6E",2, "9A",3)
	CONNECTION("6E",5, "9A",4)
	CONNECTION("6E",11, "9A",6)
	CONNECTION("6E",14, "9A",11)
	CONNECTION("5E",2, "9A",13)
	CONNECTION("5E",5, "9A",14)
	CONNECTION("5E",11, "8A",3)
	CONNECTION("5E",14, "8A",4)
	CONNECTION("4E",2, "8A",6)
	CONNECTION("4E",5, "8A",11)
	CONNECTION("4E",11, "8A",13)
	CONNECTION("4E",14, "8A",14)
	CONNECTION("3E",2, "7A",3)
	CONNECTION("3E",5, "7A",4)
	CONNECTION("3E",11, "7A",6)
	CONNECTION("3E",14, "7A",11)
	CONNECTION(VCC, "7A",13)
	CONNECTION(VCC, "7A",14)

	// 2ND: 9B, 8B, 7B '174
	CONNECTION("11D",2, "9B",1)
	CONNECTION("10A",5, "9B",9)
	CONNECTION("11D",2, "8B",1)
	CONNECTION("10A",5, "8B",9)
	CONNECTION("11D",2, "7B",1)
	CONNECTION("10A",5, "7B",9)
	CONNECTION("6E",2, "9B",3)
	CONNECTION("6E",5, "9B",4)
	CONNECTION("6E",11, "9B",6)
	CONNECTION("6E",14, "9B",11)
	CONNECTION("5E",2, "9B",13)
	CONNECTION("5E",5, "9B",14)
	CONNECTION("5E",11, "8B",3)
	CONNECTION("5E",14, "8B",4)
	CONNECTION("4E",2, "8B",6)
	CONNECTION("4E",5, "8B",11)
	CONNECTION("4E",11, "8B",13)
	CONNECTION("4E",14, "8B",14)
	CONNECTION("3E",2, "7B",3)
	CONNECTION("3E",5, "7B",4)
	CONNECTION("3E",11, "7B",6)
	CONNECTION("3E",14, "7B",11)
	CONNECTION(VCC, "7B",13)
	CONNECTION(VCC, "7B",14)

	// 3RD: 9C, 8C, 7C '174 (9C is labeled 9E on the sheet)
	CONNECTION("11D",2, "9C",1)
	CONNECTION("10A",6, "9C",9)
	CONNECTION("11D",2, "8C",1)
	CONNECTION("10A",6, "8C",9)
	CONNECTION("11D",2, "7C",1)
	CONNECTION("10A",6, "7C",9)
	CONNECTION("6E",2, "9C",3)
	CONNECTION("6E",5, "9C",4)
	CONNECTION("6E",11, "9C",6)
	CONNECTION("6E",14, "9C",11)
	CONNECTION("5E",2, "9C",13)
	CONNECTION("5E",5, "9C",14)
	CONNECTION("5E",11, "8C",3)
	CONNECTION("5E",14, "8C",4)
	CONNECTION("4E",2, "8C",6)
	CONNECTION("4E",5, "8C",11)
	CONNECTION("4E",11, "8C",13)
	CONNECTION("4E",14, "8C",14)
	CONNECTION("3E",2, "7C",3)
	CONNECTION("3E",5, "7C",4)
	CONNECTION("3E",11, "7C",6)
	CONNECTION("3E",14, "7C",11)
	CONNECTION(VCC, "7C",13)
	CONNECTION(VCC, "7C",14)

	// 4TH: 9D, 8D, 7D '174
	CONNECTION("11D",4, "9D",1)
	CONNECTION("10A",7, "9D",9)
	CONNECTION("11D",4, "8D",1)
	CONNECTION("10A",7, "8D",9)
	CONNECTION("11D",4, "7D",1)
	CONNECTION("10A",7, "7D",9)
	CONNECTION("6E",2, "9D",3)
	CONNECTION("6E",5, "9D",4)
	CONNECTION("6E",11, "9D",6)
	CONNECTION("6E",14, "9D",11)
	CONNECTION("5E",2, "9D",13)
	CONNECTION("5E",5, "9D",14)
	CONNECTION("5E",11, "8D",3)
	CONNECTION("5E",14, "8D",4)
	CONNECTION("4E",2, "8D",6)
	CONNECTION("4E",5, "8D",11)
	CONNECTION("4E",11, "8D",13)
	CONNECTION("4E",14, "8D",14)
	CONNECTION("3E",2, "7D",3)
	CONNECTION("3E",5, "7D",4)
	CONNECTION("3E",11, "7D",6)
	CONNECTION("3E",14, "7D",11)
	CONNECTION(VCC, "7D",13)
	CONNECTION(VCC, "7D",14)

	// 5TH: 9E, 8E, 7E '174
	CONNECTION("11D",4, "9E",1)
	CONNECTION("10A",9, "9E",9)
	CONNECTION("11D",4, "8E",1)
	CONNECTION("10A",9, "8E",9)
	CONNECTION("11D",4, "7E",1)
	CONNECTION("10A",9, "7E",9)
	CONNECTION("6E",2, "9E",3)
	CONNECTION("6E",5, "9E",4)
	CONNECTION("6E",11, "9E",6)
	CONNECTION("6E",14, "9E",11)
	CONNECTION("5E",2, "9E",13)
	CONNECTION("5E",5, "9E",14)
	CONNECTION("5E",11, "8E",3)
	CONNECTION("5E",14, "8E",4)
	CONNECTION("4E",2, "8E",6)
	CONNECTION("4E",5, "8E",11)
	CONNECTION("4E",11, "8E",13)
	CONNECTION("4E",14, "8E",14)
	CONNECTION("3E",2, "7E",3)
	CONNECTION("3E",5, "7E",4)
	CONNECTION("3E",11, "7E",6)
	CONNECTION("3E",14, "7E",11)
	CONNECTION(VCC, "7E",13)
	CONNECTION(VCC, "7E",14)

	// Page 30: J - Score Display
	//////////////////////////////////////////////////////////////////////////

	CHIP("12H", 74393)
	CHIP("2F", 7445)
	CHIP("2E-2", 7402)
	CHIP("1E", 7406)
	CHIP("3A", 74151)
	CHIP("4A", 74151)
	CHIP("5A", 74151)
	CHIP("6A", 74151)
	CHIP("2A", 7448)
	CHIP("1A", 75468)
	CHIP("3B", 74151)
	CHIP("4B", 74151)
	CHIP("5B", 74151)
	CHIP("6B", 74151)
	CHIP("2B", 7448)
	CHIP("1B", 75468)
	CHIP("3C", 74151)
	CHIP("4C", 74151)
	CHIP("5C", 74151)
	CHIP("6C", 74151)
	CHIP("2C", 7448)
	CHIP("1C", 75468)
	CHIP("3D", 74151)
	CHIP("4D", 74151)
	CHIP("5D", 74151)
	CHIP("6D", 74151)
	CHIP("2D", 7448)
	CHIP("1D", 75468)
	CHIP("LEDS", LED_DISPLAY, &b97_led_display)

	// 12H '393 ("K9" on the sheet), 2H, 2F '45: one row after the other
	CONNECTION(_V2, "12H",1)
	CONNECTION(GND, "12H",2)
	CONNECTION(GND, "12H",12)
	CONNECTION(GND, "12H",13)
	CONNECTION(VCC, "2H",1)
	CONNECTION("12H",3, "2H",2)
	CONNECTION("2H",3, "2F",15)
	CONNECTION(VCC, "2H",13)
	CONNECTION("12H",4, "2H",12)
	CONNECTION("2H",11, "2F",14)
	CONNECTION(VCC, "2H",4)
	CONNECTION("12H",5, "2H",5)
	CONNECTION("2H",6, "2F",13)
	CONNECTION(GND, "2F",12)

	// 2E-2, 12E, 1E, TR1-TR8: drivers for the rows. A row is dark while its FLASH is high
	CONNECTION("2F",1, "2E-2",2)
	CONNECTION("14H",5, "2E-2",3)
	CONNECTION("2E-2",1, "1E",3)
	CONNECTION("1E",4, "LEDS",LedDisplay::row_pin(0))
	CONNECTION("2F",2, "2E-2",5)
	CONNECTION("14H",6, "2E-2",6)
	CONNECTION("2E-2",4, "1E",1)
	CONNECTION("1E",2, "LEDS",LedDisplay::row_pin(1))
	CONNECTION("2F",3, "2E-2",11)
	CONNECTION("14H",7, "2E-2",12)
	CONNECTION("2E-2",13, "1E",5)
	CONNECTION("1E",6, "LEDS",LedDisplay::row_pin(2))
	CONNECTION("2F",4, "12E",8)
	CONNECTION("14H",9, "12E",9)
	CONNECTION("12E",10, "1E",9)
	CONNECTION("1E",8, "LEDS",LedDisplay::row_pin(3))
	CONNECTION("2F",5, "2E-2",8)
	CONNECTION("14H",10, "2E-2",9)
	CONNECTION("2E-2",10, "1E",13)
	CONNECTION("1E",12, "LEDS",LedDisplay::row_pin(4))
	CONNECTION("2F",6, "LEDS",LedDisplay::row_pin(5))
	CONNECTION("2F",7, "LEDS",LedDisplay::row_pin(6))
	CONNECTION("2F",9, "LEDS",LedDisplay::row_pin(7))

	// 6A, 5A, 4A, 3A '151: 1s and the time
	CONNECTION("12H",3, "6A",11)
	CONNECTION("12H",4, "6A",10)
	CONNECTION("12H",5, "6A",9)
	CONNECTION(GND, "6A",7)
	CONNECTION("9A",2, "6A",4)
	CONNECTION("9B",2, "6A",3)
	CONNECTION("9C",2, "6A",2)
	CONNECTION("9D",2, "6A",1)
	CONNECTION("9E",2, "6A",15)
	CONNECTION("7F",3, "6A",14)
	CONNECTION(B77 ic20,3, "6A",13)
	CONNECTION(B77 ic21,3, "6A",12)
	CONNECTION("6A",5, "2A",7)
	CONNECTION("12H",3, "5A",11)
	CONNECTION("12H",4, "5A",10)
	CONNECTION("12H",5, "5A",9)
	CONNECTION(GND, "5A",7)
	CONNECTION("9A",5, "5A",4)
	CONNECTION("9B",5, "5A",3)
	CONNECTION("9C",5, "5A",2)
	CONNECTION("9D",5, "5A",1)
	CONNECTION("9E",5, "5A",15)
	CONNECTION("7F",5, "5A",14)
	CONNECTION(B77 ic20,2, "5A",13)
	CONNECTION(B77 ic21,2, "5A",12)
	CONNECTION("5A",5, "2A",1)
	CONNECTION("12H",3, "4A",11)
	CONNECTION("12H",4, "4A",10)
	CONNECTION("12H",5, "4A",9)
	CONNECTION(GND, "4A",7)
	CONNECTION("9A",7, "4A",4)
	CONNECTION("9B",7, "4A",3)
	CONNECTION("9C",7, "4A",2)
	CONNECTION("9D",7, "4A",1)
	CONNECTION("9E",7, "4A",15)
	CONNECTION("7F",6, "4A",14)
	CONNECTION(B77 ic20,6, "4A",13)
	CONNECTION(B77 ic21,6, "4A",12)
	CONNECTION("4A",5, "2A",2)
	CONNECTION("12H",3, "3A",11)
	CONNECTION("12H",4, "3A",10)
	CONNECTION("12H",5, "3A",9)
	CONNECTION(GND, "3A",7)
	CONNECTION("9A",10, "3A",4)
	CONNECTION("9B",10, "3A",3)
	CONNECTION("9C",10, "3A",2)
	CONNECTION("9D",10, "3A",1)
	CONNECTION("9E",10, "3A",15)
	CONNECTION("7F",7, "3A",14)
	CONNECTION(B77 ic20,7, "3A",13)
	CONNECTION(B77 ic21,7, "3A",12)
	CONNECTION("3A",5, "2A",6)

	CONNECTION(VCC, "2A",3)
	CONNECTION(VCC, "2A",4)
	CONNECTION(VCC, "2A",5)
	CONNECTION("2A",13, "1A",1)
	CONNECTION("1A",16, "LEDS",LedDisplay::segment_pin(0, 0))
	CONNECTION("2A",12, "1A",2)
	CONNECTION("1A",15, "LEDS",LedDisplay::segment_pin(0, 1))
	CONNECTION("2A",11, "1A",3)
	CONNECTION("1A",14, "LEDS",LedDisplay::segment_pin(0, 2))
	CONNECTION("2A",10, "1A",4)
	CONNECTION("1A",13, "LEDS",LedDisplay::segment_pin(0, 3))
	CONNECTION("2A",9, "1A",5)
	CONNECTION("1A",12, "LEDS",LedDisplay::segment_pin(0, 4))
	CONNECTION("2A",15, "1A",6)
	CONNECTION("1A",11, "LEDS",LedDisplay::segment_pin(0, 5))
	CONNECTION("2A",14, "1A",7)
	CONNECTION("1A",10, "LEDS",LedDisplay::segment_pin(0, 6))

	// 6B, 5B, 4B, 3B '151: 10s
	CONNECTION("12H",3, "6B",11)
	CONNECTION("12H",4, "6B",10)
	CONNECTION("12H",5, "6B",9)
	CONNECTION(GND, "6B",7)
	CONNECTION("9A",12, "6B",4)
	CONNECTION("9B",12, "6B",3)
	CONNECTION("9C",12, "6B",2)
	CONNECTION("9D",12, "6B",1)
	CONNECTION("9E",12, "6B",15)
	CONNECTION("7F",13, "6B",14)
	CONNECTION("10B",3, "6B",13)
	CONNECTION("10B",13, "6B",12)
	CONNECTION("6B",5, "2B",7)
	CONNECTION("12H",3, "5B",11)
	CONNECTION("12H",4, "5B",10)
	CONNECTION("12H",5, "5B",9)
	CONNECTION(GND, "5B",7)
	CONNECTION("9A",15, "5B",4)
	CONNECTION("9B",15, "5B",3)
	CONNECTION("9C",15, "5B",2)
	CONNECTION("9D",15, "5B",1)
	CONNECTION("9E",15, "5B",15)
	CONNECTION("7F",11, "5B",14)
	CONNECTION("10B",5, "5B",13)
	CONNECTION("10B",11, "5B",12)
	CONNECTION("5B",5, "2B",1)
	CONNECTION("12H",3, "4B",11)
	CONNECTION("12H",4, "4B",10)
	CONNECTION("12H",5, "4B",9)
	CONNECTION(GND, "4B",7)
	CONNECTION("8A",2, "4B",4)
	CONNECTION("8B",2, "4B",3)
	CONNECTION("8C",2, "4B",2)
	CONNECTION("8D",2, "4B",1)
	CONNECTION("8E",2, "4B",15)
	CONNECTION("7F",10, "4B",14)
	CONNECTION("10B",6, "4B",13)
	CONNECTION("10B",10, "4B",12)
	CONNECTION("4B",5, "2B",2)
	CONNECTION("12H",3, "3B",11)
	CONNECTION("12H",4, "3B",10)
	CONNECTION("12H",5, "3B",9)
	CONNECTION(GND, "3B",7)
	CONNECTION("8A",5, "3B",4)
	CONNECTION("8B",5, "3B",3)
	CONNECTION("8C",5, "3B",2)
	CONNECTION("8D",5, "3B",1)
	CONNECTION("8E",5, "3B",15)
	CONNECTION("7F",9, "3B",14)
	CONNECTION("10B",7, "3B",13)
	CONNECTION("10B",9, "3B",12)
	CONNECTION("3B",5, "2B",6)

	CONNECTION(VCC, "2B",3)
	CONNECTION(VCC, "2B",4)
	CONNECTION(VCC, "2B",5)
	CONNECTION("2B",13, "1B",1)
	CONNECTION("1B",16, "LEDS",LedDisplay::segment_pin(1, 0))
	CONNECTION("2B",12, "1B",2)
	CONNECTION("1B",15, "LEDS",LedDisplay::segment_pin(1, 1))
	CONNECTION("2B",11, "1B",3)
	CONNECTION("1B",14, "LEDS",LedDisplay::segment_pin(1, 2))
	CONNECTION("2B",10, "1B",4)
	CONNECTION("1B",13, "LEDS",LedDisplay::segment_pin(1, 3))
	CONNECTION("2B",9, "1B",5)
	CONNECTION("1B",12, "LEDS",LedDisplay::segment_pin(1, 4))
	CONNECTION("2B",15, "1B",6)
	CONNECTION("1B",11, "LEDS",LedDisplay::segment_pin(1, 5))
	CONNECTION("2B",14, "1B",7)
	CONNECTION("1B",10, "LEDS",LedDisplay::segment_pin(1, 6))

	// 6C, 5C, 4C, 3C '151: 100s
	CONNECTION("12H",3, "6C",11)
	CONNECTION("12H",4, "6C",10)
	CONNECTION("12H",5, "6C",9)
	CONNECTION(GND, "6C",7)
	CONNECTION("8A",7, "6C",4)
	CONNECTION("8B",7, "6C",3)
	CONNECTION("8C",7, "6C",2)
	CONNECTION("8D",7, "6C",1)
	CONNECTION("8E",7, "6C",15)
	CONNECTION("8F",3, "6C",14)
	CONNECTION("10C",3, "6C",13)
	CONNECTION("10C",13, "6C",12)
	CONNECTION("6C",5, "2C",7)
	CONNECTION("12H",3, "5C",11)
	CONNECTION("12H",4, "5C",10)
	CONNECTION("12H",5, "5C",9)
	CONNECTION(GND, "5C",7)
	CONNECTION("8A",10, "5C",4)
	CONNECTION("8B",10, "5C",3)
	CONNECTION("8C",10, "5C",2)
	CONNECTION("8D",10, "5C",1)
	CONNECTION("8E",10, "5C",15)
	CONNECTION("8F",5, "5C",14)
	CONNECTION("10C",5, "5C",13)
	CONNECTION("10C",11, "5C",12)
	CONNECTION("5C",5, "2C",1)
	CONNECTION("12H",3, "4C",11)
	CONNECTION("12H",4, "4C",10)
	CONNECTION("12H",5, "4C",9)
	CONNECTION(GND, "4C",7)
	CONNECTION("8A",12, "4C",4)
	CONNECTION("8B",12, "4C",3)
	CONNECTION("8C",12, "4C",2)
	CONNECTION("8D",12, "4C",1)
	CONNECTION("8E",12, "4C",15)
	CONNECTION("8F",6, "4C",14)
	CONNECTION("10C",6, "4C",13)
	CONNECTION("10C",10, "4C",12)
	CONNECTION("4C",5, "2C",2)
	CONNECTION("12H",3, "3C",11)
	CONNECTION("12H",4, "3C",10)
	CONNECTION("12H",5, "3C",9)
	CONNECTION(GND, "3C",7)
	CONNECTION("8A",15, "3C",4)
	CONNECTION("8B",15, "3C",3)
	CONNECTION("8C",15, "3C",2)
	CONNECTION("8D",15, "3C",1)
	CONNECTION("8E",15, "3C",15)
	CONNECTION("8F",7, "3C",14)
	CONNECTION("10C",7, "3C",13)
	CONNECTION("10C",9, "3C",12)
	CONNECTION("3C",5, "2C",6)

	CONNECTION(VCC, "2C",3)
	CONNECTION(VCC, "2C",4)
	CONNECTION(VCC, "2C",5)
	CONNECTION("2C",13, "1C",1)
	CONNECTION("1C",16, "LEDS",LedDisplay::segment_pin(2, 0))
	CONNECTION("2C",12, "1C",2)
	CONNECTION("1C",15, "LEDS",LedDisplay::segment_pin(2, 1))
	CONNECTION("2C",11, "1C",3)
	CONNECTION("1C",14, "LEDS",LedDisplay::segment_pin(2, 2))
	CONNECTION("2C",10, "1C",4)
	CONNECTION("1C",13, "LEDS",LedDisplay::segment_pin(2, 3))
	CONNECTION("2C",9, "1C",5)
	CONNECTION("1C",12, "LEDS",LedDisplay::segment_pin(2, 4))
	CONNECTION("2C",15, "1C",6)
	CONNECTION("1C",11, "LEDS",LedDisplay::segment_pin(2, 5))
	CONNECTION("2C",14, "1C",7)
	CONNECTION("1C",10, "LEDS",LedDisplay::segment_pin(2, 6))

	// 6D, 5D, 4D, 3D '151: 1000s (4D is labeled 4A on the sheet)
	CONNECTION("12H",3, "6D",11)
	CONNECTION("12H",4, "6D",10)
	CONNECTION("12H",5, "6D",9)
	CONNECTION(GND, "6D",7)
	CONNECTION("7A",2, "6D",4)
	CONNECTION("7B",2, "6D",3)
	CONNECTION("7C",2, "6D",2)
	CONNECTION("7D",2, "6D",1)
	CONNECTION("7E",2, "6D",15)
	CONNECTION("8F",13, "6D",14)
	CONNECTION("10D",3, "6D",13)
	CONNECTION("10D",13, "6D",12)
	CONNECTION("6D",5, "2D",7)
	CONNECTION("12H",3, "5D",11)
	CONNECTION("12H",4, "5D",10)
	CONNECTION("12H",5, "5D",9)
	CONNECTION(GND, "5D",7)
	CONNECTION("7A",5, "5D",4)
	CONNECTION("7B",5, "5D",3)
	CONNECTION("7C",5, "5D",2)
	CONNECTION("7D",5, "5D",1)
	CONNECTION("7E",5, "5D",15)
	CONNECTION("8F",11, "5D",14)
	CONNECTION("10D",5, "5D",13)
	CONNECTION("10D",11, "5D",12)
	CONNECTION("5D",5, "2D",1)
	CONNECTION("12H",3, "4D",11)
	CONNECTION("12H",4, "4D",10)
	CONNECTION("12H",5, "4D",9)
	CONNECTION(GND, "4D",7)
	CONNECTION("7A",7, "4D",4)
	CONNECTION("7B",7, "4D",3)
	CONNECTION("7C",7, "4D",2)
	CONNECTION("7D",7, "4D",1)
	CONNECTION("7E",7, "4D",15)
	CONNECTION("8F",10, "4D",14)
	CONNECTION("10D",6, "4D",13)
	CONNECTION("10D",10, "4D",12)
	CONNECTION("4D",5, "2D",2)
	CONNECTION("12H",3, "3D",11)
	CONNECTION("12H",4, "3D",10)
	CONNECTION("12H",5, "3D",9)
	CONNECTION(GND, "3D",7)
	CONNECTION("7A",10, "3D",4)
	CONNECTION("7B",10, "3D",3)
	CONNECTION("7C",10, "3D",2)
	CONNECTION("7D",10, "3D",1)
	CONNECTION("7E",10, "3D",15)
	CONNECTION("8F",9, "3D",14)
	CONNECTION("10D",7, "3D",13)
	CONNECTION("10D",9, "3D",12)
	CONNECTION("3D",5, "2D",6)

	CONNECTION(VCC, "2D",3)
	CONNECTION(VCC, "2D",4)
	CONNECTION(VCC, "2D",5)
	CONNECTION("2D",13, "1D",1)
	CONNECTION("1D",16, "LEDS",LedDisplay::segment_pin(3, 0))
	CONNECTION("2D",12, "1D",2)
	CONNECTION("1D",15, "LEDS",LedDisplay::segment_pin(3, 1))
	CONNECTION("2D",11, "1D",3)
	CONNECTION("1D",14, "LEDS",LedDisplay::segment_pin(3, 2))
	CONNECTION("2D",10, "1D",4)
	CONNECTION("1D",13, "LEDS",LedDisplay::segment_pin(3, 3))
	CONNECTION("2D",9, "1D",5)
	CONNECTION("1D",12, "LEDS",LedDisplay::segment_pin(3, 4))
	CONNECTION("2D",15, "1D",6)
	CONNECTION("1D",11, "LEDS",LedDisplay::segment_pin(3, 5))
	CONNECTION("2D",14, "1D",7)
	CONNECTION("1D",10, "LEDS",LedDisplay::segment_pin(3, 6))
CIRCUIT_LAYOUT_END

#pragma endregion

#pragma region B99

// 96599: steering wheel with two light barriers, gives a pulse on one of two lines for each step.
// Page 14 of monaco gp (gremlin).pdf: L
static CIRCUIT_LAYOUT(board99)
	CHIP("WHEEL", WHEEL1_INPUT, &wheel_desc)
	CHIP(ic1, 7414)
	CHIP(ic2, 74107)
	CHIP(ic3, 7400)
	CHIP("C4", CAPACITOR, &b99_c4_desc)

	NET(_HAN_L_CP, B99 ic1,4)
	NET(_HAN_R_CP, B99 ic1,2)

	// IC1, light barriers
	CONNECTION("WHEEL",Wheel::B, ic1,13)
	CONNECTION("WHEEL",Wheel::A, ic1,11)

	// IC2
	CONNECTION(ic1,10, ic2,1)
	CONNECTION(ic1,12, ic2,12)
	CONNECTION(ic1,10, ic2,4)
	CONNECTION(ic1,8, ic2,13)

	CONNECTION(ic1,12, ic2,8)
	CONNECTION(ic1,10, ic2,9)
	CONNECTION(ic1,12, ic2,11)
	CONNECTION(ic1,8, ic2,10)

	// IC3
	CONNECTION(ic2,3, ic3,1)
	CONNECTION(ic1,10, ic3,2)
	CONNECTION(ic1,12, ic3,9)
	CONNECTION(ic2,5, ic3,10)
	CONNECTION(ic3,3, ic3,4)
	CONNECTION(ic3,8, ic3,5)

	// IC1, the pulse ends after C4 is charged
	CONNECTION(ic3,6, "C4",1)
	CONNECTION("C4",2, ic1,9)
	CONNECTION(ic3,3, ic1,3)
	CONNECTION(ic3,8, ic1,1)
CIRCUIT_LAYOUT_END

#pragma endregion

#pragma region B78

static CIRCUIT_LAYOUT(board78)
    CHIP("CRYSTAL", CLOCK_14_305_MHZ)

	CHIP(ic1, 7417)
	CHIP(ic2, 74147)
	CHIP(ic3, 7404)
	CHIP(ic4, 7430)
	CHIP(ic5, 74157)
	CHIP(ic6, 7442)
	CHIP(ic7, 7416)
	CHIP(ic8, 7411)
	CHIP(ic9, 7400)

	CHIP(ic10, 7432)
	CHIP(ic11, 74157)
	CHIP(ic13, 7430)
	CHIP(ic14, 7420)
	CHIP(ic15, 7408)
	CHIP(ic16, 7400)
	CHIP(ic18, 74123, &b78_ic18_desc)
	CHIP(ic19, 7410)

	CHIP(ic20, 74157)
	CHIP(ic21, 7411)
	CHIP(ic22, 7404)
	CHIP(ic23, 7486)
	CHIP(ic24, 7442)
	CHIP(ic25, 7474)
	CHIP(ic26, 7420)
	CHIP(ic27, 7430)
	CHIP(ic28, 7486)
	CHIP(ic29, 74157)

	CHIP(ic31, 7474)
	CHIP(ic32, 7425)
	CHIP(ic33, 7430)
	CHIP(ic34, 7402)
	CHIP(ic35, 7474)
	CHIP(ic36, 74161)
	CHIP(ic37, 74161)
	CHIP(ic38, 7474)
	CHIP(ic39, 7432)

	CHIP(ic40, 7474)
	CHIP(ic41, 74151)
	CHIP(ic42, 7410)
	CHIP(ic43, 74157)
	CHIP(ic44, 7410)
	CHIP(ic45, 7400)
	CHIP(ic46, 74193)
	CHIP(ic47, 7408)
	CHIP(ic48, 74151)
	CHIP(ic49, 74393)

	CHIP(ic50, 74157)
	CHIP(ic52, 7408)
	CHIP(ic53, 74153)
	CHIP(ic54, 7442)
	CHIP(ic55, 7410)
	CHIP(ic56, 7400)
	CHIP(ic57, 74107)
	CHIP(ic58, 7408)
	CHIP(ic59, 7404)

	CHIP(ic60, 7427)
	CHIP(ic61, 7427)
	CHIP(ic62, 7404)
	CHIP(ic63, 74151)
	CHIP(ic65, 7402)
	CHIP(ic66, 7411)
	CHIP(ic67, 74157)
	CHIP(ic68, 74279)
	CHIP(ic69, 7474)

	CHIP(ic70, 7432)
	CHIP(ic71, 7420)
	CHIP(ic72, 7400)
	CHIP(ic73, 7427)
	CHIP(ic74, 7474)
	CHIP(ic75, 7410)
	CHIP(ic76, 74161)
	CHIP(ic77, 74161)
	CHIP(ic78, 7420)
	CHIP(ic79, 74174)

	CHIP(ic80, 7402)
	CHIP(ic81, 7400)
	CHIP(ic82, 7404)
	CHIP(ic83, 74157)
	CHIP(ic84, 74157)
	CHIP(ic85, 74161)
	CHIP(ic86, 74368)
	CHIP(ic87, 7408)
	CHIP(ic88, 7474)
	CHIP(ic89, 7427)

	CHIP(ic90, 7425)
	CHIP(ic91, 74161)
	CHIP(ic92, 74157)
	CHIP(ic93, 7404)
	CHIP(ic94, 7410)
	CHIP(ic95, 7408)
	CHIP(ic96, 7442)
	CHIP(ic97, 7442)
	CHIP(ic98, 74157)

	CHIP(ic100, 74161)
	CHIP(ic101, 7425)
	CHIP(ic102, 74161)
	CHIP(ic103, 74161)
	CHIP(ic104, 7432)
	CHIP(ic105, 74153)
	CHIP(ic107, 74161)
	CHIP(ic108, 74161)
	CHIP(ic109, 74107)

	CHIP(ic110, 7400)
	CHIP(ic111, 74157)
	CHIP(ic112, 74153)
	CHIP(ic114, 7404)
	CHIP(ic115, 7410)
	CHIP(ic116, 74107)
	CHIP(ic117, 7404)
	CHIP(ic118, 74161)
	CHIP(ic119, 74153)

	CHIP(ic201, 74393)
	CHIP(ic202, 74157)
	CHIP(ic203, 74157)
	CHIP(ic204, 7486)
	CHIP(ic205, 74157)
	CHIP(ic206, 7474)

	CHIP(ic12, 7641, &ic12_desc) // bridge-water
	CHIP(ic17, 7641, &ic17_desc) // bridge-pillar
	CHIP(ic30, 7641, &ic30_desc) // firetruck
	CHIP(ic51, 7641, &ic51_desc) // car+bridge sym
	CHIP(ic64, 7641, &ic64_desc) // text(4)
	CHIP(ic99, 7641, &ic99_desc) // house
	CHIP(ic106, 7641, &ic106_desc) // shrub
	CHIP(ic113, 7641, &ic113_desc) // tree, grass
	CHIP(ic120, 7641, &ic120_desc) // tunnel, oil slip

	// Page 38: E - Sync Signal
	//////////////////////////////////////////////////////////////////////////

	NET(_14MHZ        ,B78"CRYSTAL", 1)
	NET(_7MHZ_M       ,B78 ic117,6) // same signal, for sheet M and the other boards
	NET(_7MHZ         ,B78 ic109,6) // ic117,6 is the same signal for the other boards
	NET(_H0           ,B78 ic108,14)
	NET(_H1           ,B78 ic108,13)
	NET(_H2           ,B78 ic108,12)
	NET(_H3           ,B78 ic108,11)
	NET(_H4           ,B78 ic107,14)
	NET(_H5           ,B78 ic107,13)
	NET(_H5n          ,B78 ic114,10)
	NET(_H6           ,B78 ic107,12)
	NET(_H6n          ,B78 ic114,8)
	NET(_H7           ,B78 ic107,11)
	NET(_H8           ,B78 ic116,3)
	NET(_H8n          ,B78 ic116,2)
	NET(_V0           ,B78 ic102,14)
	NET(_V1           ,B78 ic102,13)
	NET(_V2           ,B78 ic102,12)
	NET(_V3           ,B78 ic102,11)
	NET(_V4           ,B78 ic100,14)
	NET(_V4n          ,B78 ic93,2)
	NET(_V5           ,B78 ic100,13)
	NET(_V5n          ,B78 ic93,4)
	NET(_V6           ,B78 ic100,12)
	NET(_V6n          ,B78 ic93,6)
	NET(_V7           ,B78 ic100,11)
	NET(_V7n          ,B78 ic93,8)
	NET(_V8           ,B78 ic114,4)
	NET(_V8n          ,B78 ic114,2)
	NET(_VSn          ,B78 ic115,12) // V2 & !V3 & V8
	NET(_HSn          ,B78 ic95,3)
	NET(_V_CAXVBn     ,B78 ic110,3)
	NET(_V_CA         ,B78 ic100,15)
	NET(_SYNCROn      ,B78 ic28,8)
	NET(_TVBLANKINGn  ,B78 ic101,6)
	NET(_HSYNCn       ,B78 ic95,3) // = _HSn
	NET(_VSYNCn       ,B78 ic115,12) // = VSn
	NET(_HSYNC        ,"XF",4)
	NET(_VSYNC        ,"XF",2)

	// IC109 '107/2
	CONNECTION(VCC, ic109,8) // J
	CONNECTION(_14MHZ, ic109,9) // CP
	CONNECTION(VCC, ic109,10) // CL
	CONNECTION(VCC, ic109,11) // K
	CONNECTION(ic109,5, ic117,5) // Q
	CONNECTION(ic109,6, ic108,2) // /Q -> CP
	CONNECTION(ic109,6, ic107,2) // /Q -> CP

	// IC108 '161
	CONNECTION(VCC, ic108,10) // T = ENT
	CONNECTION(VCC, ic108, 7) // LD = /LOAD
	CONNECTION(VCC, ic108, 1) // ? = /RST
	CONNECTION(GND, ic108, 3) // A
	CONNECTION(GND, ic108, 4) // B
	CONNECTION(GND, ic108, 5) // C
	CONNECTION(ic108, 15, ic107, 7) // RCO
	CONNECTION(ic108, 15, ic115, 11) // RCO
	CONNECTION(ic108, 9, ic115, 8) // /LOAD

	// IC107 '161
	CONNECTION(VCC, ic107, 10)
	CONNECTION(VCC, ic107, 1)
	CONNECTION(VCC, ic107, 6) // D
	CONNECTION(GND, ic107, 5) // C
	CONNECTION(ic107, 15, ic116, 12)
	CONNECTION(ic107, 15, ic116, 9)
	CONNECTION(ic107, 15, ic115, 9)
	CONNECTION(ic107, 13, ic114, 11) // QB
	CONNECTION(ic107, 12, ic114, 9)  // QC
	CONNECTION(ic107, 12, ic115, 4)
	CONNECTION(ic115, 8, ic107, 9)

	// IC114
	CONNECTION(ic114, 10, ic115, 3)
	CONNECTION(ic114, 12, ic115, 13)

	// IC115
	CONNECTION(ic115, 12, ic28, 10)
	CONNECTION(ic115, 6, ic28, 9)

	// IC116 '107/2
	CONNECTION(VCC, ic116,13) // CL
	CONNECTION(ic116,3, ic116,8) // Q -> J
	CONNECTION(ic116,3, ic116,10) // Q -> CL
	CONNECTION(ic116,3, ic116,11) // Q -> K
	CONNECTION(ic116,3, ic115,10) // Q
	CONNECTION(ic116,5, ic115,5) // Q
	CONNECTION(ic116,5, ic101,4) // Q
	CONNECTION(ic116,5, ic116,4) // Q -> K
	CONNECTION(ic116,5, ic107,3) // Q -> A
	CONNECTION(ic116,5, ic108,6) // Q -> D
	CONNECTION(ic116,6, ic116,1) // /Q -> J
	CONNECTION(ic116,6, ic107,4) // /Q -> B

	// IC117
	CONNECTION(_14MHZ, ic117,9) // -> _14MHZn

	// IC102 '161
	CONNECTION(VCC, ic102,7) // P
	CONNECTION(VCC, ic102,10) // T
	CONNECTION(VCC, ic102,1)
	CONNECTION(GND, ic102,3)
	CONNECTION(GND, ic102,4)
	CONNECTION(GND, ic102,5)
	CONNECTION(ic93,12, ic102, 9) // LOAD

	CONNECTION(ic115,6, ic102,2)
	CONNECTION(ic102,12, ic115,1) // C
	CONNECTION(ic102,11, ic114,13) // D

	// IC100 '161
	CONNECTION(VCC, ic100,7)
	CONNECTION(VCC, ic100,1)
	CONNECTION(ic115,6, ic100,2)
	CONNECTION(ic109,2, ic100,3)
	CONNECTION(ic109,2, ic100,4)
	CONNECTION(ic109,2, ic100,5)
	CONNECTION(ic109,2, ic100,6)
	CONNECTION(ic93,12, ic100,9) // LOAD
	CONNECTION(ic102,15, ic100,10)

	CONNECTION(ic100,15, ic109,12)
	CONNECTION(ic100,15, ic93,13)
	CONNECTION(ic100,15, ic110,1)
	CONNECTION(ic100,14, ic101,9) // A
	CONNECTION(ic100,14, ic93,1) // A
	CONNECTION(ic100,13, ic101,10) // B
	CONNECTION(ic100,13, ic93,3) // B
	CONNECTION(ic100,12, ic101,12) // C
	CONNECTION(ic100,12, ic93,5) // C
	CONNECTION(ic100,11, ic101,13) // D
	CONNECTION(ic100,11, ic93,9) // D

	// IC109 '107/2
	CONNECTION(VCC, ic109,1) // J
	CONNECTION(VCC, ic109,4) // K
	CONNECTION(VCC, ic109,13) // CL
	CONNECTION(ic109,3, ic101,1) // Q
	CONNECTION(ic109,3, ic102,6) // Q -> D
	CONNECTION(ic109,3, ic115,2)
	CONNECTION(ic109,3, ic110,2)
	CONNECTION(ic109,3, ic114,1)
	CONNECTION(ic109,2, ic114,3) // /Q

	// IC101
	CONNECTION(ic101, 8, ic101, 5)
	CONNECTION(GND, ic101, 2)

	// IC95
	CONNECTION(VCC, ic95,1)
	CONNECTION(ic115,6, ic95,2)

	// Page 35: B - Character Display | Movement of the road
	//////////////////////////////////////////////////////////////////////////

	NET(_EX_GAMEOVERn, B78 ic70,11)
	NET(_COIN_STARTn , B78 ic70,8)
	NET(_MH0         , B78 ic118,14)
	NET(_MH1         , B78 ic118,13)
	NET(_MH2         , B78 ic118,12)
	NET(_MH3         , B78 ic118,11)
	NET(_MH4         , B78 ic103,14)
	NET(_MH5         , B78 ic103,13)
	NET(_MH6         , B78 ic103,12)
	NET(_MH7         , B78 ic103,11)
	NET(_MH8         , B78 ic57,3)
	NET(_MHLDn       , B78 ic55,8)
	NET(_M1V0        , B78 ic85,14)
	NET(_M1V1        , B78 ic85,13)
	NET(_M1V2        , B78 ic85,12)
	NET(_M1V3        , B78 ic85,11)
	NET(_M1V4        , B78 ic76,14)
	NET(_M1V5        , B78 ic76,13)
	NET(_M1V6        , B78 ic76,12)
	NET(_M1V7        , B78 ic76,11)
	NET(_M1VLDn      , B78 ic62,4)
	NET(_M2V0        , B78 ic91,14)
	NET(_M2V1        , B78 ic91,13)
	NET(_M2V2        , B78 ic91,12)
	NET(_M2V3        , B78 ic91,11)
	NET(_M2V4        , B78 ic77,14)
	NET(_M2V5        , B78 ic77,13)
	NET(_M2V6        , B78 ic77,12)
	NET(_M2V7        , B78 ic77,11)
	NET(_M2VLDn      , B78 ic62,8)
	NET(_V_Circle1   , B78 ic54,2)
	NET(_V_Circle2   , B78 ic54,3)
	NET(_V_Circle3   , B78 ic54,4)
	NET(_V_Circle4   , B78 ic54,5)
	NET(_V_Circle5   , B78 ic54,6)

	// Character Display

	// IC63 '151
	CONNECTION(_H0, ic63,11)
	CONNECTION(_H1, ic63,10)
	CONNECTION(_H2, ic63,9)
	CONNECTION(ic64,9,  ic63,4)
	CONNECTION(ic64,10, ic63,3)
	CONNECTION(ic64,11, ic63,2)
	CONNECTION(ic64,13, ic63,1)
	CONNECTION(ic64,14, ic63,15)
	CONNECTION(ic64,15, ic63,14)
	CONNECTION(ic64,16, ic63,13)
	CONNECTION(ic64,17, ic63,12)
	CONNECTION(ic63,6, ic70,12)
	CONNECTION(ic63,6, ic70,10)
	//CONNECTION(_VS16, ic63,7) // TEST to always enable
	CONNECTION(ic70,6, ic63,7)

	// IC64 PR-133
	CONNECTION(VCC, ic64,18)
	CONNECTION(VCC, ic64,19)
	CONNECTION(GND, ic64,20)
	CONNECTION(GND, ic64,21)
	CONNECTION(_V1, ic64,8)
	CONNECTION(_V2, ic64,7)
	CONNECTION(_V3, ic64,6)
	CONNECTION(_V4, ic64,5)
	CONNECTION(_V5, ic64,4)
	CONNECTION(_V6, ic64,3)
	CONNECTION(_H3, ic64,2)
	CONNECTION(_H8, ic64,1)
	CONNECTION(_COININn, ic64,23)

	// IC70
	CONNECTION(ic71,6, ic70,4)
	CONNECTION(ic52,6, ic70,5)
	CONNECTION(ic71,8, ic70,13)
	CONNECTION(ic55,6, ic70,9)

	// IC71
	CONNECTION(_H4, ic71,1)
	CONNECTION(_H6, ic71,4)
	CONNECTION(_H7, ic71,2)
	CONNECTION(ic68,13, ic71,5)

	CONNECTION(_H5, ic71,12)
	CONNECTION(_H8n, ic71,9)
	CONNECTION(ic72,6, ic71,13)
	CONNECTION(_VS16, ic71,10)

	// IC72
	CONNECTION(_EX_SIGNALn, ic72,4)
	CONNECTION(_COININ, ic72,5)

	// IC55
	CONNECTION(_H5n, ic55,5)
	CONNECTION(_H8, ic55,4)
	CONNECTION(_GAMEn, ic55,3)

	// IC52
	CONNECTION(ic71,8, ic52,5)
	CONNECTION(ic55,6, ic52,4)

	// IC68 '279/4
	CONNECTION(ic54,3, ic68,15)
	CONNECTION(ic54,7, ic68,14)

	// IC54 '42
	CONNECTION(_V5, ic54,15)
	CONNECTION(_V6, ic54,14)
	CONNECTION(_V7, ic54,13)
	CONNECTION(GND, ic54,12)

	// Movement of the road "H" direction (vertical,screen)

	// IC118 '161
	CONNECTION(VCC, ic118,1)
	CONNECTION(VCC, ic118,7)
	CONNECTION(VCC, ic118,10)
	CONNECTION(_7MHZ, ic118,2)
	CONNECTION(GND, ic118,3)
	CONNECTION(ic111,4, ic118,4)
	CONNECTION(ic111,7, ic118,5)
	CONNECTION(ic111,9, ic118,6)
	CONNECTION(ic55,8, ic118,9)

	// IC103 '161
	CONNECTION(VCC, ic103,1)
	CONNECTION(VCC, ic103,7)
	CONNECTION(ic118,15, ic103,10)
	CONNECTION(_7MHZ, ic103,2)
	CONNECTION(VCC, ic103,4)
	CONNECTION(GND, ic103,5)
	CONNECTION(GND, ic103,6)
	CONNECTION(ic55,8, ic103,9)
	CONNECTION(ic111,12, ic103,3)

	// IC55
	CONNECTION(ic118,15, ic55,9)
	CONNECTION(ic103,15, ic55,10)
	CONNECTION(ic57,3, ic55,11)

	// IC57 '107/2
	CONNECTION(ic103,15, ic57, 12)
	CONNECTION(VCC, ic57, 1)
	CONNECTION(VCC, ic57, 4)
	CONNECTION(VCC, ic57, 13)

	// IC111 '157
	CONNECTION(_V_CAXVBn, ic111,1)
	CONNECTION(_SP_A, ic111,2)
	CONNECTION(_SP_B, ic111,5)
	CONNECTION(_SP_C, ic111,11)
	CONNECTION(_SP_D, ic111,14)
	CONNECTION(GND, ic111,3)
	CONNECTION(GND, ic111,6)
	CONNECTION(VCC, ic111,10)
	CONNECTION(VCC, ic111,13)
	CONNECTION(GND, ic111,15)

	// IC110
	CONNECTION(_SP_C, ic110,13)
	CONNECTION(_SP_D, ic110,12)

	CONNECTION(ic96,3, ic110,4)
	CONNECTION(ic96,5, ic110,5)

	// Movement of the road "V" direction (horizontal,screen)

	// - Right side
	// IC85 '161
	CONNECTION(VCC, ic85,1)
	CONNECTION(VCC, ic85,7)
	CONNECTION(_V8n, ic85,10)
	CONNECTION(_HSn, ic85,2)
	CONNECTION(ic83,4, ic85,3)
	CONNECTION(ic83,7, ic85,4)
	CONNECTION(ic83,9, ic85,5)
	CONNECTION(ic83,12, ic85,6)
	CONNECTION(ic62,4, ic85,9)

	// IC76 '161
	CONNECTION(VCC, ic76,1)
	CONNECTION(VCC, ic76,7)
	CONNECTION(_HSn, ic76,2)
	CONNECTION(ic85,15, ic76,10)
	CONNECTION(ic62,4, ic76,9)
	CONNECTION(GND, ic76,3)
	CONNECTION(GND, ic76,4)
	CONNECTION(GND, ic76,5)
	CONNECTION(GND, ic76,6)

	// IC62
	CONNECTION(ic76,15, ic62,3)
	CONNECTION(ic77,15, ic62,9)
	CONNECTION(ic61,12, ic62,11)
	CONNECTION(ic61,6, ic62,1)
	CONNECTION(ic61,8, ic62,13)

	// IC61
	CONNECTION(ic54,2, ic61,13)
	CONNECTION(_V4, ic61,1)
	CONNECTION(ic62,4, ic61,2)

	CONNECTION(ic54,3, ic61,3)
	CONNECTION(_V4n, ic61,5)
	CONNECTION(ic62,4, ic61,4)

	CONNECTION(ic54,9, ic61,9)
	CONNECTION(_V4n, ic61,10)
	CONNECTION(ic62,8, ic61,11)

	// IC83 '157
	CONNECTION(ic87,3, ic83,1)
	CONNECTION(VCC, ic83,2)
	CONNECTION(ic69,9, ic83,5)
	CONNECTION(ic69,9, ic83,11)
	CONNECTION(ic69,8, ic83,14)
	CONNECTION(GND, ic83,3)
	CONNECTION(GND, ic83,6)
	CONNECTION(GND, ic83,10)
	CONNECTION(VCC, ic83,13)
	CONNECTION(GND, ic83,15)

	// - Left side
	// IC91 '161
	CONNECTION(VCC, ic91,7)
	CONNECTION(VCC, ic91,1)
	CONNECTION(_V8n, ic91,10)
	CONNECTION(_HSn, ic91,2)
	CONNECTION(ic84,4, ic91,3)
	CONNECTION(ic84,7, ic91,4)
	CONNECTION(ic84,9, ic91,5)
	CONNECTION(ic84,12, ic91,6)
	CONNECTION(ic62,8, ic91,9)

	// IC77 '161
	CONNECTION(VCC, ic77,7)
	CONNECTION(VCC, ic77,1)
	CONNECTION(ic91,15, ic77,10)
	CONNECTION(_HSn, ic77,2)
	CONNECTION(ic62,8, ic77,9)
	CONNECTION(GND, ic77,3)
	CONNECTION(GND, ic77,4)
	CONNECTION(GND, ic77,5)
	CONNECTION(GND, ic77,6)

	// IC84 '157
	CONNECTION(ic87,3, ic84,1)
	CONNECTION(VCC, ic84,2)
	CONNECTION(ic69,5, ic84,5)
	CONNECTION(ic69,5, ic84,11)
	CONNECTION(ic69,6, ic84,14)
	CONNECTION(GND, ic84,3)
	CONNECTION(GND, ic84,6)
	CONNECTION(GND, ic84,10)
	CONNECTION(VCC, ic84,13)
	CONNECTION(GND, ic84,15)

	// IC69 '74/2
	CONNECTION(ic70,3, ic69,4)
	CONNECTION(ic62,10, ic69,10)
	CONNECTION(ic62,2, ic69,13)
	CONNECTION(ic62,12, ic69,1)

	// IC70 '32
	CONNECTION(ic62,8, ic70,1)
	CONNECTION(ic54,6, ic70,2)

	// IC95
	CONNECTION(_TUNNEL_BRIDGEn, ic95,9)
	CONNECTION(ic110,11, ic95,10)

	// IC94
	CONNECTION(_VS4, ic94,1)
	CONNECTION(_VS2, ic94,2)
	CONNECTION(ic95,8, ic94,13)

	// IC87
	CONNECTION(ic94,12, ic87,2)
	CONNECTION(_INI_RESETn, ic87,1)

	// Page 36: C - Video Mixer
	//////////////////////////////////////////////////////////////////////////

	CHIP("PLAYER_WINDOW", PLAYER_WINDOW)
	CONNECTION(_PLAYERn, "PLAYER_WINDOW",1)
	CONNECTION(_PLAYER_BODYn, "PLAYER_WINDOW",2)
	CONNECTION(_PLAYER_TIARn, "PLAYER_WINDOW",3)
	CONNECTION(_PLAYER_BLn, "PLAYER_WINDOW",4)
	CONNECTION(B77 ic62,8, "PLAYER_WINDOW",9)

	// IC86 '368
	CONNECTION(_AREA1, ic86,2)
	CONNECTION(_AREA2, ic86,4)
	CONNECTION(_AREA3, ic86,6)
	CONNECTION(_AREA4, ic86,10)
	CONNECTION(_AREA5, ic86,12)
	CONNECTION(_OTHER_BODYn, ic86,1)
	CONNECTION(_OTHER_BODYn, ic86,15)

	// IC79 '174
	CONNECTION(ic86,3,  ic79,3)
	CONNECTION(ic86,5,  ic79,4)
	CONNECTION(ic86,7,  ic79,6)
	CONNECTION(ic86,9,  ic79,11)
	CONNECTION(ic86,11, ic79,13)
	CONNECTION(_7MHZ,   ic79,9)

	// IC58
	CONNECTION(ic79,5, ic58,10)
	CONNECTION(_HOUSE_MGn, ic58,9)

	// IC21
	CONNECTION(_TREE_GRASS_Gn, ic21,5)
	CONNECTION(_HOUSE_STn, ic21,3)
	CONNECTION(_GRASS_AREAn, ic21,4)

	// IC19
	CONNECTION(ic79,2, ic19,2)
	CONNECTION(ic20,9, ic19,13)
	CONNECTION(ic10,8, ic19,1)

	CONNECTION(ic21,6, ic19,10)
	CONNECTION(_ROADn, ic19,9)
	CONNECTION(_TREE_GRASS_BLn, ic19,11)

	CONNECTION(_LIGHTn, ic19,3)
	CONNECTION(_TUNNEL_AP, ic19,4)
	CONNECTION(ic66,12, ic19,5)

	// IC15
	CONNECTION(_ROADn, ic15,1)
	CONNECTION(_LIGHTn, ic15,2)

	CONNECTION(_RESCUE_BLn, ic15,4)
	CONNECTION(_GRAVELn, ic15,5)

	// IC26
	CONNECTION(ic19,6, ic26,5)
	CONNECTION(_SIG_BLn, ic26,1)
	CONNECTION(_DUMMY_BLn, ic26,2)
	CONNECTION("PLAYER_WINDOW",8, ic26,4) // /PLAYER BL

	// IC20 '157
	CONNECTION(_EXTEND, ic20,1)
	CONNECTION(_TREE_GRASS_Gn, ic20,2)
	CONNECTION(_TREE_GRASS_Gn, ic20,6)
	CONNECTION(_GRASS_BUn, ic20,11)
	CONNECTION(ic10,3, ic20,5)
	CONNECTION(ic19,8, ic20,14)
	CONNECTION(ic14,6 , ic20,10)
	CONNECTION(_TREE_GRASS_BLn, ic20,13)

	// IC34
	CONNECTION(ic10,3, ic34,3)
	CONNECTION(_EXTEND, ic34,2)

	// IC8
	CONNECTION(ic79,7, ic8,5)
	CONNECTION(ic20,4, ic8,3)

	CONNECTION(ic79,12, ic8,9)
	CONNECTION(_COIN_STARTn, ic8,10)
	CONNECTION(ic9,8, ic8,11)

	CONNECTION(_RESCUE_BLn, ic8,13)
	CONNECTION(_OTHER_CARn, ic8, 1)
	CONNECTION(ic66,12, ic8,2)

	// IC10
	CONNECTION(ic15,3, ic10,2)
	CONNECTION(ic13,8, ic10,1)

	CONNECTION(_EXTENDn, ic10,10)
	CONNECTION(ic5,7, ic10,9)

	// IC4
	CONNECTION(ic79,10, ic4,6)
	CONNECTION(ic20,12, ic4,3)
	CONNECTION(_SIG_Yn, ic4,12)
	CONNECTION(_EXPLO_Yn, ic4,5)
	CONNECTION(_RESCUE_Yn, ic4,1)
	CONNECTION(ic5,9, ic4,11)

	// IC2 '147
	CONNECTION(ic3,8, ic2,12)
	CONNECTION(ic58,8, ic2,13)
	CONNECTION(ic8,6, ic2,1)
	CONNECTION(ic3,6, ic2,2)
	CONNECTION(ic8,8, ic2,3)
	CONNECTION(ic3,4, ic2,4)
	CONNECTION(ic3,2, ic2,5)
	CONNECTION(ic3,10, ic2,10)

	// IC1 '17
	CONNECTION(ic3,12, ic1,5)
	CONNECTION(ic3,12, ic1,3)
	CONNECTION(ic3,12, ic1,1)

	// IC7
	CONNECTION(ic2,9, ic7,9)
	CONNECTION(ic2,7, ic7,11)
	CONNECTION(ic2,6, ic7,13)

	// IC3
	CONNECTION(ic19,12, ic3,9)
	CONNECTION(ic34,1, ic3,13)
	CONNECTION(ic26,6, ic3,1)
	CONNECTION(ic27,8, ic3,3)
	CONNECTION(ic33,8, ic3,11)
	CONNECTION(ic4,8, ic3,5)

	// IC27
	CONNECTION(ic20,7, ic27,6)
	CONNECTION("PLAYER_WINDOW",7, ic27,5) // /PLAYER TIAR
	CONNECTION(_OTHER_TIARn, ic27,11)
	CONNECTION(_HOUSE_Wn, ic27,12)
	CONNECTION(_RESCUE_Wn, ic27,2)
	CONNECTION(_DUMMY_Wn, ic27,1)
	CONNECTION(ic5,12, ic27,3)

	// IC13
	CONNECTION(_TREE_GRASS_BLn, ic13,2)
	CONNECTION(ic21,6, ic13,12)
	CONNECTION(ic8,12, ic13,3)
	CONNECTION(_GREENBELTn, ic13,11)
	CONNECTION(_Y_LINEn, ic13,4)
	CONNECTION(ic3,10, ic13,5)
	CONNECTION(ic8,8, ic13,6)

	// IC14
	CONNECTION(_7MHZ, ic14,4)
	CONNECTION(ic15,6, ic14,1)
	CONNECTION(ic8,12, ic14,5)
	CONNECTION(ic5,4, ic14,2)

	CONNECTION(_SPLAYn, ic14,10)
	CONNECTION(_POOL_SIn, ic14,12)
	CONNECTION(_SLIPn, ic14,9)
	CONNECTION(_HOUSE_NIn, ic14,13)

	// IC5 '157
	CONNECTION(_BRIDGE_AP, ic5,1)
	CONNECTION(GND, ic5,15)
	CONNECTION(_SIDELINEn, ic5,14)
	CONNECTION(_ROAD, ic5,2)
	CONNECTION(_ROAD, ic5,5)
	CONNECTION(_Y_LINEn, ic5,11)
	CONNECTION(ic9,6, ic5,3)
	CONNECTION(_BRIDGE_BUn, ic5,6)
	CONNECTION(_BRIDGE_Yn, ic5,10)
	CONNECTION(_BRIDGE_Wn, ic5,13)

	// IC9
	CONNECTION(ic14,8, ic9,9)
	CONNECTION(ic8,12, ic9,10)

	CONNECTION(_V_Circle4, ic9,4)
	CONNECTION(_BRIDGE_DBUn, ic9,5)

	// IC44
	CONNECTION(_HOUSE_Rn, ic44,13)
	CONNECTION(_WALL_Rn, ic44,2)
	CONNECTION(_BRIDGE_Rn, ic44,1)

	// IC45
	CONNECTION(ic44,12, ic45,12)
	CONNECTION(ic66,12, ic45,13)

	CONNECTION(ic38,5, ic45,2)
	CONNECTION(ic40,8, ic45,1)

	// IC66
	CONNECTION("PLAYER_WINDOW",5, ic66,2) // /PLAYER
	CONNECTION(_DUMMY_AREAn, ic66,1)
	CONNECTION(_EXPLO_AREAn, ic66,13)

	// IC33
	CONNECTION(ic45,11, ic33,11)
	CONNECTION("PLAYER_WINDOW",6, ic33,6) // /PLAYER BODY
	CONNECTION(_EX_GAMEOVERn, ic33,12)
	CONNECTION(_DUMMY_Rn, ic33,2)
	CONNECTION(_RESCUE_Rn, ic33,1)
	CONNECTION(_EXPLO_Rn, ic33,3)

	// Page 37: D - Road Output (Tunnel, Bridge, ?) & Control
	//////////////////////////////////////////////////////////////////////////

	NET(_ROAD,            B78 ic74,5)
	NET(_ROADn,           B78 ic74,6)
	NET(_SIDELINEn      , B78 ic104,8)
	NET(_GRAVELn        , B78 ic72,11)
	NET(_GREENBELTn     , B78 ic94,8)
	NET(_Y_LINEn        , B78 ic87,11)
	NET(_SLIPn          , B78 ic59,12)
	NET(_SLIDEn         , B78 ic65,4)
	NET(_GRASS_AREAn    , B78 ic56,11)
	NET(_RI_SIDEn       , B78 ic81,11)
	NET(_LI_SIDEn       , B78 ic81,3)
	NET(_TREE_GRASS_Gn  , B78 ic60,8)
	NET(_TREE_GRASS_BLn , B78 ic34,13)
	NET(_HOUSE_STn      , B78 ic81,8)
	NET(_HOUSE_Rn       , B78 ic97,2)
	NET(_HOUSE_MGn      , B78 ic97,3)
	NET(_HOUSE_NIn      , B78 ic97,4)
	NET(_HOUSE_Wn       , B78 ic97,5)
	NET(_WALL_Rn        , B78 ic72,3)
	NET(_TUNNEL_AP      , B78 ic80,13)
	NET(_TUNNELn        , B78 ic31,8)
	NET(_TUNNEL_BRIDGEn , B78 ic34,4)
	NET(_M_ROADn        , B78 ic88,8)
	NET(_BRIDGE_AP      , B78 ic80,1)
	NET(_BRIDGE_APn     , B78 ic22,6)
	NET(_EXT_500        , B78 ic25,9)
	NET(_EXT_500n       , B78 ic25,8)
	NET(_CAR_NO_CONTn   , B78 ic24,6)
	NET(_GRASS_BUn      , B78 ic22,4)
	NET(_POOL_SIn       , B78 ic72,8)
	NET(_0_AREAn        , B78 ic82,10)

	// IC92 '157
	CONNECTION(GND, ic92,15)
	CONNECTION(ic104,3, ic92,1)
	CONNECTION(_M1V0, ic92,2)
	CONNECTION(_M1V1, ic92,5)
	CONNECTION(_M1V2, ic92,11)
	CONNECTION(_M1V3, ic92,14)
	CONNECTION(_M2V0, ic92,3)
	CONNECTION(_M2V1, ic92,6)
	CONNECTION(_M2V2, ic92,10)
	CONNECTION(_M2V3, ic92,13)

	// IC67 '157
	CONNECTION(GND, ic67,15)
	CONNECTION(ic104,3, ic67,1)
	CONNECTION(_M1V4, ic67,2)
	CONNECTION(_M1VLDn, ic67,5)
	CONNECTION(_M2V4, ic67,3)
	CONNECTION(_M2VLDn, ic67,6)

	// IC104
	CONNECTION(ic67,7, ic104,10)
	CONNECTION(_MH4, ic104,9)

	CONNECTION(ic80,10, ic104,4)
	CONNECTION(ic66,6, ic104,5)

	CONNECTION(_V7, ic104,1)
	CONNECTION(ic88,9, ic104,2)

	CONNECTION(_MH8, ic104,13)
	CONNECTION(ic95,6, ic104,12)

	// IC113 PR-134
	CONNECTION(VCC, ic113,18)
	CONNECTION(VCC, ic113,19)
	CONNECTION(GND, ic113,20)
	CONNECTION(GND, ic113,21)
	CONNECTION(ic92,4, ic113,8)
	CONNECTION(ic92,7, ic113,7)
	CONNECTION(ic92,9, ic113,6)
	CONNECTION(ic92,12, ic113,5)
	CONNECTION(ic67,4, ic113,4)
	CONNECTION(_MH2, ic113,3)
	CONNECTION(_MH3, ic113,2)
	CONNECTION(_MH4, ic113,1)
	CONNECTION(ic110,8, ic113,23)

	// IC112 '153
	CONNECTION(_MH0, ic112,14)
	CONNECTION(_MH1, ic112,2)
	CONNECTION(ic81,6, ic112,1)
	CONNECTION(ic81,6, ic112,15)
	CONNECTION(ic113,9,  ic112,6)
	CONNECTION(ic113,10, ic112,5)
	CONNECTION(ic113,11, ic112,4)
	CONNECTION(ic113,13, ic112,3)
	CONNECTION(ic113,14, ic112,10)
	CONNECTION(ic113,15, ic112,11)
	CONNECTION(ic113,16, ic112,12)
	CONNECTION(ic113,17, ic112,13)

	// IC60
	CONNECTION(ic112,9, ic60,9)
	CONNECTION(ic105,7, ic60,10)
	CONNECTION(ic58,11, ic60,11)

	// IC34
	CONNECTION(ic112,7, ic34,11)
	CONNECTION(ic105,9, ic34,12)

	// IC22
	CONNECTION(ic105,9, ic22,3)

	// IC106 PR-133
	CONNECTION(VCC, ic106,18)
	CONNECTION(VCC, ic106,19)
	CONNECTION(GND, ic106,20)
	CONNECTION(GND, ic106,21)
	CONNECTION(ic92,4, ic106,8)
	CONNECTION(ic92,7, ic106,7)
	CONNECTION(ic92,9, ic106,6)
	CONNECTION(ic92,12, ic106,5)
	CONNECTION(ic67,4, ic106,4)
	CONNECTION(_MH2, ic106,3)
	CONNECTION(_MH3, ic106,2)
	CONNECTION(_MH4, ic106,1)
	CONNECTION(GND, ic106,23)

	// IC105 '153
	CONNECTION(_MH0, ic105,14)
	CONNECTION(_MH1, ic105,2)
	CONNECTION(ic56,11, ic105,1)
	CONNECTION(ic56,11, ic105,15)
	CONNECTION(ic106,9,  ic105,6)
	CONNECTION(ic106,10, ic105,5)
	CONNECTION(ic106,11, ic105,4)
	CONNECTION(ic106,13, ic105,3)
	CONNECTION(ic106,14, ic105,10)
	CONNECTION(ic106,15, ic105,11)
	CONNECTION(ic106,16, ic105,12)
	CONNECTION(ic106,17, ic105,13)

	// IC99 PR-136 HOUSE
	CONNECTION(VCC, ic99,18)
	CONNECTION(VCC, ic99,19)
	CONNECTION(GND, ic99,20)
	CONNECTION(GND, ic99,21)
	CONNECTION(ic92,4, ic99,8)
	CONNECTION(ic92,7, ic99,7)
	CONNECTION(ic92,9, ic99,6)
	CONNECTION(ic92,12, ic99,5)
	CONNECTION(ic67,4, ic99,4)
	CONNECTION(_MH1, ic99,3)
	CONNECTION(_MH2, ic99,2)
	CONNECTION(_MH3, ic99,1)
	CONNECTION(_MH4, ic99,23)

	// IC98 '157
	CONNECTION(_MH0, ic98,1)
	CONNECTION(ic81,8,  ic98,15)
	CONNECTION(ic99,9,  ic98,2)
	CONNECTION(ic99,10, ic98,3)
	CONNECTION(ic99,11, ic98,5)
	CONNECTION(ic99,13, ic98,6)
	CONNECTION(ic99,14, ic98,11)
	CONNECTION(ic99,15, ic98,10)
	CONNECTION(ic99,16, ic98,14)
	CONNECTION(ic99,17, ic98,13)

	// IC96 '42
	CONNECTION(_MH5, ic96,15)
	CONNECTION(_MH6, ic96,14)
	CONNECTION(_MH7, ic96,13)
	CONNECTION(ic88,9, ic96,12)

	// IC97 '42
	CONNECTION(ic98,4, ic97,15)
	CONNECTION(ic98,7, ic97,14)
	CONNECTION(ic98,9, ic97,13)
	CONNECTION(GND, ic97,12)

	// IC120 PR-137 WALL | POOL | GREEN BELT
	CONNECTION(VCC, ic120,18)
	CONNECTION(VCC, ic120,19)
	CONNECTION(GND, ic120,20)
	CONNECTION(GND, ic120,21)
	CONNECTION(ic92,4, ic120,8)
	CONNECTION(ic92,7, ic120,7)
	CONNECTION(ic92,9, ic120,6)
	CONNECTION(ic92,12, ic120,5)
	CONNECTION(ic67,4, ic120,4)
	CONNECTION(_MH2, ic120,3)
	CONNECTION(_MH3, ic120,2)
	CONNECTION(_MH4, ic120,1)
	CONNECTION(ic117,2, ic120,23)

	// IC119 '153
	CONNECTION(_MH0, ic119,14)
	CONNECTION(_MH1, ic119,2)
	CONNECTION(ic89,8, ic119,1)
	CONNECTION(ic89,8, ic119,15)
	CONNECTION(ic120,9,  ic119,6)
	CONNECTION(ic120,10, ic119,5)
	CONNECTION(ic120,11, ic119,4)
	CONNECTION(ic120,13, ic119,3)
	CONNECTION(ic120,14, ic119,10)
	CONNECTION(ic120,15, ic119,11)
	CONNECTION(ic120,16, ic119,12)
	CONNECTION(ic120,17, ic119,13)

	// IC56
	CONNECTION(ic56,3, ic56,12)
	CONNECTION(ic87,8, ic56,13)

	CONNECTION(ic104,11, ic56,2)
	CONNECTION(ic68,7, ic56,1)

	// IC58
	CONNECTION(_M_ROADn, ic58,2)
	CONNECTION(_BRIDGE_APn, ic58,1)

	CONNECTION(_BRIDGE_AP, ic58,5)
	CONNECTION(_V_Circle4, ic58,4)

	CONNECTION(ic119,7, ic58,13)
	CONNECTION(ic80,10, ic58,12)

	// IC59
	CONNECTION(ic73,12, ic59,13)

	// IC65
	CONNECTION(ic58,3, ic65,5)
	CONNECTION(ic58,6, ic65,6)

	CONNECTION(ic56,3, ic65,12)
	CONNECTION(ic82,8, ic65,11)

	// IC66
	CONNECTION(ic82,10, ic66,4)
	CONNECTION(ic75,6, ic66,3)
	CONNECTION(ic73,6, ic66,5)

	// IC95
	CONNECTION(_MH8, ic95,12)
	CONNECTION(_MH7, ic95,13)

	CONNECTION(ic96,7, ic95,4)
	CONNECTION(ic96,6, ic95,5)

	// IC82
	CONNECTION(_M2V6, ic82,3)
	CONNECTION(_M2V5, ic82,5)

	// IC88
	CONNECTION(ic95,11, ic88,1)
	CONNECTION(_MH6, ic88,2)
	CONNECTION(_MH5, ic88,3)
	CONNECTION(VCC, ic88,4) // /SET, open

	CONNECTION(_V8n, ic88,12)
	// The counters feeding IC81 cause ~10ns glitches when they are reloaded
	CHIP("IC88_CK", PULSE_FILTER)
	CHIP("IC88_CL", PULSE_FILTER)
	CONNECTION(ic81,11, "IC88_CK",1)
	CONNECTION("IC88_CK",2, ic88,11)
	CONNECTION(ic81,3, "IC88_CL",1)
	CONNECTION("IC88_CL",2, ic88,13)
	CONNECTION(VCC, ic88,10) // /SET, open

	// IC73
	CONNECTION(ic40,6, ic73,4)
	CONNECTION(ic68,7, ic73,3)
	CONNECTION(ic88,8, ic73,5)

	CONNECTION(ic31,6, ic73,1)
	CONNECTION(ic68,7, ic73,13)
	CONNECTION(ic88,8, ic73,2)

	// IC74
	CONNECTION(_M2VLDn, ic74,1)
	CONNECTION(_V8n, ic74,2)
	CONNECTION(_M1VLDn, ic74,3)

	// IC75
	CONNECTION(_M2V5, ic75,9)
	CONNECTION(ic82,4, ic75,11)
	CONNECTION(_M2V7, ic75,10)

	CONNECTION(ic82,6, ic75,5)
	CONNECTION(_M2V7, ic75,4)
	CONNECTION(_M2V6, ic75,3)

	// IC78
	CONNECTION(_M1V0, ic78,1)
	CONNECTION(_M1V1, ic78,2)
	CONNECTION(_M1V3, ic78,5)
	CONNECTION(_M1V4, ic78,4)

	CONNECTION(_M2V3, ic78,13)
	CONNECTION(_M2V5, ic78,12)
	CONNECTION(_M2V6, ic78,10)
	CONNECTION(_M2V7, ic78,9)

	// IC89
	CONNECTION(ic75,8, ic89,5)
	CONNECTION(ic88,6, ic89,3)
	CONNECTION(ic38,6, ic89,4)

	CONNECTION(ic89,6, ic89,9)
	CONNECTION(ic87,6, ic89,10)
	CONNECTION(ic104,6, ic89,11)

	CONNECTION(_MH7, ic89,13)
	CONNECTION(_MH6, ic89,2)
	CONNECTION(_MH5, ic89,1)

	// IC90
	CONNECTION(_M1V2, ic90,13)
	CONNECTION(_M1V5, ic90,12)
	CONNECTION(_M1V6, ic90,10)
	CONNECTION(_M1V7, ic90,9)

	CONNECTION(_M2V0, ic90,2)
	CONNECTION(_M2V1, ic90,1)
	CONNECTION(_M2V2, ic117,3)
	CONNECTION(ic117,4, ic90,4)
	CONNECTION(_M2V4, ic90,5)

	// IC80
	CONNECTION(ic25,6, ic80,2)
	CONNECTION(ic68,7, ic80,3)
	CONNECTION(ic80,1, ic80,6)
	CONNECTION(ic80,13, ic80,5)

	CONNECTION(ic31,8, ic80,11)
	CONNECTION(ic68,7, ic80,12)

	CONNECTION(ic94,6, ic80,9)
	CONNECTION(ic94,8, ic80,8)

	// IC81
	CONNECTION(ic82,12, ic81,13)
	CONNECTION(ic90,8, ic81,12)

	CONNECTION(ic90,6, ic81,2)
	CONNECTION(ic82,2, ic81,1)

	CONNECTION(ic65,13, ic81,4)
	CONNECTION(ic87,8, ic81,5)

	CONNECTION(ic82,8, ic81,9)
	CONNECTION(ic87,8, ic81,10)

	// IC82
	CONNECTION(ic78,6, ic82,13)
	CONNECTION(ic78,8, ic82,1)
	CONNECTION(ic89,12, ic82,11)
	CONNECTION(ic96,1, ic82,9)

	// IC87
	CONNECTION(ic80,13, ic87,5)
	CONNECTION(ic74,6, ic87,4)

	CONNECTION(ic74,6, ic87,10)
	CONNECTION(ic80,4, ic87,9)

	CONNECTION(ic81,11, ic87,13)
	CONNECTION(ic81,3, ic87,12)

	// IC47
	CONNECTION(VCC, ic47,1)
	CONNECTION(_HSn, ic47,2)

	CONNECTION(ic49,9, ic47,12)
	CONNECTION(ic49,8, ic47,13)

	CONNECTION(ic24,2, ic47,4)
	CONNECTION(ic24,7, ic47,5)

	// IC24 '42
	CONNECTION(_S_100_A, ic24,15)
	CONNECTION(_S_100_B, ic24,14)
	CONNECTION(_S_100_C, ic24,13)
	CONNECTION(_S_100_D, ic24,12)

	// IC38
	CONNECTION(ic45,3, ic38,13)
	CONNECTION(ic40,9, ic38,3)
	CONNECTION(ic38,9, ic38,2)
	CONNECTION(ic47,6, ic38,11)
	CONNECTION(ic31,8, ic38,12)

	// IC39
	CONNECTION(ic49,10, ic39,12)
	CONNECTION(ic49,9, ic39,13)

	// IC40
	CONNECTION(_EXTEND, ic40,2)
	CONNECTION(ic47,3, ic40,12)
	CONNECTION(_MHLDn, ic40,11)
	CONNECTION(ic34,10, ic40,1)
	CONNECTION(ic24,1, ic40,3)

	// IC49
	CONNECTION(ic40,8, ic49,13)
	CONNECTION(ic32,6, ic49,12)

	// IC25
	CONNECTION(_EXTEND, ic25,12)
	CONNECTION(ic45,3, ic25,13)
	CONNECTION(ic25,9, ic25,2)
	CONNECTION(ic24,6, ic25,3)
	CONNECTION(ic24,5, ic25,11)
	CONNECTION(ic34,10, ic25,1)

	// IC31
	CONNECTION(ic38,6, ic31,2)
	CONNECTION(ic34,10, ic31,1)
	CONNECTION(ic34,10, ic31,13)
	CONNECTION(ic24,3, ic31,3)
	CONNECTION(ic24,9, ic31,11)
	CONNECTION(ic31,6, ic31,12)

	// IC32
	CONNECTION(ic31,5, ic32,5)
	CONNECTION(ic31,9, ic32,2)
	CONNECTION(ic25,5, ic32,4)
	CONNECTION(ic40,5, ic32,1)

	// IC34
	CONNECTION(ic47,11, ic34,8)
	CONNECTION(_COININn, ic34,9)

	CONNECTION(ic31,9, ic34,6)
	CONNECTION(ic25,5, ic34,5)

	// IC48 '151
	CONNECTION(ic47,3, ic48,4)
	CONNECTION(_MHLDn, ic48,3)
	CONNECTION(VCC, ic48,2)
	CONNECTION(VCC, ic48,1)
	CONNECTION(VCC, ic48,15)
	CONNECTION(VCC, ic48,14)
	CONNECTION(VCC, ic48,13)
	CONNECTION(ic47,3, ic48,12)
	CONNECTION(GND, ic48,7)
	CONNECTION(ic49,11, ic48,11)
	CONNECTION(ic39,11, ic48,10)
	CONNECTION(ic49,8, ic48,9)

	// IC41 '151
	CONNECTION(VCC, ic41,4)
	CONNECTION(ic47,3, ic41,3)
	CONNECTION(ic47,3, ic41,2)
	CONNECTION(ic47,3, ic41,1)
	CONNECTION(ic47,3, ic41,15)
	CONNECTION(ic47,3, ic41,14)
	CONNECTION(ic47,3, ic41,13)
	CONNECTION(_MHLDn, ic41,12)
	CONNECTION(GND, ic41,7)
	CONNECTION(ic49,11, ic41,11)
	CONNECTION(ic39,11, ic41,10)
	CONNECTION(ic49,8, ic41,9)

	// IC68 '279/4
	CONNECTION(ic48,5, ic68,6)
	CONNECTION(ic41,5, ic68,5)

	// IC110
	CONNECTION(_MH8, ic110,10)
	CONNECTION(ic110,6, ic110,9)

	// IC117
	CONNECTION(ic87,6, ic117,1)

	// IC22
	CONNECTION(ic80,1, ic22,5)

	// IC72
	CONNECTION(ic119,9, ic72,9)
	CONNECTION(ic89,6, ic72,10)

	CONNECTION(ic119,7, ic72,2)
	CONNECTION(ic87,6, ic72,1)

	CONNECTION(ic119,7, ic72,13)
	CONNECTION(ic66,6, ic72,12)

	// IC94
	CONNECTION(ic87,11, ic94,4)
	CONNECTION(ic96,1, ic94,3)
	CONNECTION(ic80,4, ic94,5)

	CONNECTION(ic80,4, ic94,9)
	CONNECTION(ic74,5, ic94,11)
	CONNECTION(ic88,8, ic94,10)

	// Page 39: M - Rescue Car, Dummy Car (lives), Signal, Bridge Ends
	//////////////////////////////////////////////////////////////////////////

	NET(_RESCUE_Wn     , B78 ic22,8)
	NET(_RESCUE_Rn     , B78 ic16,6)
	NET(_RESCUE_BLn    , B78 ic22,10)
	NET(_RESCUE_Yn     , B78 ic22,12)
	NET(_R_L_SIDEn     , B78 ic59,10)
	NET(_EXT_CAR_CONT  , B78 ic49,4)
	NET(_RESCUE_CPn    , B78 ic7,4)
	NET(_SIG_Yn        , B78 ic9,3)
	NET(_SIG_BLn       , B78 ic9,11)
	NET(_DUMMY_AREAn   , B78 ic26,8)
	NET(_DUMMY_Wn      , B78 ic56,6)
	NET(_DUMMY_Rn      , B78 ic56,8)
	NET(_DUMMY_BLn     , B78 ic55,12)
	NET(_GAME_OVER     , B78 ic59,6)
	NET(_BRIDGE_BUn    , B78 ic6,1)
	NET(_BRIDGE_Rn     , B78 ic6,2)
	NET(_BRIDGE_Yn     , B78 ic6,3)
	NET(_BRIDGE_DBUn   , B78 ic6,5)
	NET(_BRIDGE_Wn     , B78 ic6,6)
	NET(_L2_SIDEn      , B78 ic16,3)
	NET(_R2_SIDEn      , B78 ic16,11)

	// Rescue car: position in "H" direction (vertical, screen)

	// IC42
	CONNECTION(_V_CA, ic42,3)
	CONNECTION(_V8, ic42,4)
	CONNECTION(ic35,5, ic42,5)

	// IC43 '157
	CONNECTION(ic42,6, ic43,1)
	CONNECTION(GND, ic43,2)
	CONNECTION(GND, ic43,3)
	CONNECTION(VCC, ic43,5)
	CONNECTION(GND, ic43,6)
	CONNECTION(GND, ic43,11)
	CONNECTION(GND, ic43,10)
	CONNECTION(VCC, ic43,14)
	CONNECTION(VCC, ic43,13)
	CONNECTION(GND, ic43,15)

	// IC36 '161
	CONNECTION(VCC, ic36,1)
	CONNECTION(VCC, ic36,7)
	CONNECTION(VCC, ic36,10)
	CONNECTION(_7MHZ_M, ic36,2)
	CONNECTION(ic43,4, ic36,3)
	CONNECTION(ic43,7, ic36,4)
	CONNECTION(ic43,9, ic36,5)
	CONNECTION(ic43,12, ic36,6)
	CONNECTION(ic44,8, ic36,9)

	// IC37 '161
	CONNECTION(VCC, ic37,1)
	CONNECTION(VCC, ic37,7)
	CONNECTION(ic36,15, ic37,10)
	CONNECTION(_7MHZ_M, ic37,2)
	CONNECTION(VCC, ic37,3)
	CONNECTION(VCC, ic37,4)
	CONNECTION(GND, ic37,5)
	CONNECTION(GND, ic37,6)
	CONNECTION(ic44,8, ic37,9)

	// IC57 '107/2
	CONNECTION(VCC, ic57,8)
	CONNECTION(ic37,15, ic57,9)
	CONNECTION(VCC, ic57,10)
	CONNECTION(VCC, ic57,11)

	// IC44
	CONNECTION(ic36,15, ic44,9)
	CONNECTION(ic37,15, ic44,10)
	CONNECTION(ic57,5, ic44,11)

	CONNECTION(ic57,5, ic44,3)
	CONNECTION(ic37,12, ic44,4)
	CONNECTION(ic37,11, ic44,5)

	// IC35 '74
	CONNECTION(_HSn, ic35,2)
	CONNECTION(ic44,6, ic35,3)
	CONNECTION(ic42,8, ic35,4)
	CONNECTION(VCC, ic35,1)

	// IC60
	CONNECTION(ic35,6, ic60,1)
	CONNECTION(_V_Circle3, ic60,2)
	CONNECTION(_V4n, ic60,13)

	// IC59
	CONNECTION(ic60,12, ic59,11)

	// IC10
	CONNECTION(ic59,10, ic10,4)
	CONNECTION(ic44,6, ic10,5)

	// IC30 PR-138
	CONNECTION(VCC, ic30,18)
	CONNECTION(VCC, ic30,19)
	CONNECTION(GND, ic30,20)
	CONNECTION(GND, ic30,21)
	CONNECTION(_V0, ic30,8)
	CONNECTION(_V1, ic30,7)
	CONNECTION(_V2, ic30,6)
	CONNECTION(_V3, ic30,5)
	CONNECTION(ic36,12, ic30,4)
	CONNECTION(ic36,11, ic30,3)
	CONNECTION(ic37,14, ic30,2)
	CONNECTION(ic37,13, ic30,1)
	CONNECTION(_VS4, ic30,23)

	// IC29 '157
	CONNECTION(ic36,13, ic29,1)
	CONNECTION(ic10,6, ic29,15)
	CONNECTION(ic30,9, ic29,2)
	CONNECTION(ic30,10, ic29,3)
	CONNECTION(ic30,11, ic29,5)
	CONNECTION(ic30,13, ic29,6)
	CONNECTION(ic30,14, ic29,11)
	CONNECTION(ic30,15, ic29,10)
	CONNECTION(ic30,16, ic29,14)
	CONNECTION(ic30,17, ic29,13)

	// IC22, IC16
	CONNECTION(ic29,12, ic22,11)
	CONNECTION(ic29,7, ic22,9)
	CONNECTION(ic29,4, ic22,13)
	CONNECTION(_VS32, ic16,4)
	CONNECTION(ic29,9, ic16,5)

	// Rescue car: control

	// IC49 '393/2
	CONNECTION(_VS64, ic49,1)
	CONNECTION(_EXTENDn, ic49,2)

	// IC42
	CONNECTION(ic35,8, ic42,9)
	CONNECTION(ic49,4, ic42,10)
	CONNECTION(ic49,3, ic42,11)

	// IC45, IC47
	CONNECTION(_ACCE_D, ic45,9)
	CONNECTION(ic49,6, ic45,10)

	CONNECTION(ic45,8, ic47,9)
	CONNECTION(_VS64, ic47,10)

	// IC35 '74
	CONNECTION(ic49,5, ic35,10)
	CONNECTION(ic47,8, ic35,11)
	CONNECTION(_S_100_C, ic35,12)
	CONNECTION(VCC, ic35,13)

	// IC18 '123/2
	CONNECTION(ic35,9, ic18,9)
	CONNECTION(VCC, ic18,10)
	CONNECTION(VCC, ic18,11)

	// IC7
	CONNECTION(ic18,5, ic7,3)

	// Signal

	// IC42, IC73
	CONNECTION(_H6, ic42,1)
	CONNECTION(_H5, ic42,2)
	CONNECTION(_H8n, ic42,13)

	CONNECTION(_VS16, ic73,9)
	CONNECTION(_GAMEn, ic73,10)
	CONNECTION(ic42,12, ic73,11)

	// IC59, IC65
	CONNECTION(_CAR_NO_CONTn, ic59,9)

	CONNECTION(_EXT_500n, ic65,2)
	CONNECTION(_V_Circle4, ic65,3)

	// IC66
	CONNECTION(ic73,8, ic66,9)
	CONNECTION(ic59,8, ic66,10)
	CONNECTION(ic65,1, ic66,11)

	// IC51 PR-139
	CONNECTION(VCC, ic51,18)
	CONNECTION(VCC, ic51,19)
	CONNECTION(GND, ic51,20)
	CONNECTION(GND, ic51,21)
	CONNECTION(_V0, ic51,8)
	CONNECTION(_V1, ic51,7)
	CONNECTION(_V2, ic51,6)
	CONNECTION(_V3, ic51,5)
	CONNECTION(_V4, ic51,4)
	CONNECTION(_H1, ic51,3)
	CONNECTION(_H2, ic51,2)
	CONNECTION(_H3, ic51,1)
	CONNECTION(_H4, ic51,23)

	// IC50 '157
	CONNECTION(_H0, ic50,1)
	CONNECTION(GND, ic50,15)
	CONNECTION(ic51,9, ic50,2)
	CONNECTION(ic51,10, ic50,3)
	CONNECTION(ic51,11, ic50,5)
	CONNECTION(ic51,13, ic50,6)
	CONNECTION(ic51,14, ic50,11)
	CONNECTION(ic51,15, ic50,10)
	CONNECTION(ic51,16, ic50,14)
	CONNECTION(ic51,17, ic50,13)

	// IC9
	CONNECTION(ic50,12, ic9,1)
	CONNECTION(ic66,8, ic9,2)

	CONNECTION(ic9,3, ic9,12)
	CONNECTION(ic66,8, ic9,13)

	// Dummy cars: number of lives in extended play

	// IC39, IC52, IC59
	CONNECTION(ic52,3, ic39,4)
	CONNECTION(_EX_SIGNAL_CPn, ic39,5)

	CONNECTION(ic46,2, ic52,1)
	CONNECTION(ic46,3, ic52,2)

	CONNECTION(_EXPLO_SEL_D, ic59,1)

	// IC46 '193
	CONNECTION(ic39,6, ic46,5)
	CONNECTION(ic59,2, ic46,4)
	CONNECTION(_COININn, ic46,14)
	CONNECTION(VCC, ic46,11)
	CONNECTION(GND, ic46,15)
	CONNECTION(GND, ic46,1)
	CONNECTION(GND, ic46,10)
	CONNECTION(GND, ic46,9)

	CONNECTION(ic46,13, ic59,5)

	// IC39
	CONNECTION(_H6, ic39,9)
	CONNECTION(_H5, ic39,10)

	// IC53 '153
	CONNECTION(ic46,3, ic53,14)
	CONNECTION(ic46,2, ic53,2)
	CONNECTION(_H8, ic53,1)
	CONNECTION(GND, ic53,6)
	CONNECTION(_H5, ic53,5)
	CONNECTION(VCC, ic53,4)
	CONNECTION(VCC, ic53,3)
	CONNECTION(_V_Circle1, ic53,15)
	CONNECTION(GND, ic53,10)
	CONNECTION(_H6, ic53,11)
	CONNECTION(_H6, ic53,12)
	CONNECTION(ic39,8, ic53,13)

	// IC26
	CONNECTION(_EXTEND, ic26,12)
	CONNECTION(_V4, ic26,13)
	CONNECTION(ic53,7, ic26,10)
	CONNECTION(ic53,9, ic26,9)

	// IC59, IC52
	CONNECTION(ic26,8, ic59,3)

	CONNECTION(_VS16, ic52,9)
	CONNECTION(ic59,4, ic52,10)

	// IC56, IC55
	CONNECTION(ic52,8, ic56,4)
	CONNECTION(ic50,7, ic56,5)

	CONNECTION(ic50,4, ic56,9)
	CONNECTION(ic52,8, ic56,10)

	CONNECTION(ic56,6, ic55,1)
	CONNECTION(ic59,4, ic55,2)
	CONNECTION(ic56,8, ic55,13)

	// Bridge ends

	// IC52, the lower half is mirrored
	CONNECTION(_V7, ic52,12)
	CONNECTION(VCC, ic52,13)

	// IC23, IC28
	CONNECTION(_V0, ic23,10)
	CONNECTION(ic52,11, ic23,9)
	CONNECTION(_V1, ic23,4)
	CONNECTION(ic52,11, ic23,5)
	CONNECTION(_V2, ic23,13)
	CONNECTION(ic52,11, ic23,12)
	CONNECTION(_V3, ic23,1)
	CONNECTION(ic52,11, ic23,2)

	CONNECTION(_V4, ic28,2)
	CONNECTION(ic52,11, ic28,1)
	CONNECTION(_V6, ic28,4)
	CONNECTION(ic52,11, ic28,5)

	// IC21
	CONNECTION(ic28,6, ic21,9)
	CONNECTION(_V_Circle2, ic21,10)
	CONNECTION(ic28,3, ic21,11)

	// IC15, IC10
	CONNECTION(_V_Circle3, ic15,12)
	CONNECTION(_V_Circle5, ic15,13)

	CONNECTION(ic15,11, ic10,12)
	CONNECTION(_0_AREAn, ic10,13)

	// IC12 PR-140, enabled if IC10 is high
	CONNECTION(ic10,11, ic12,18)
	CONNECTION(ic10,11, ic12,19)
	CONNECTION(GND, ic12,20)
	CONNECTION(GND, ic12,21)
	CONNECTION(ic23,8, ic12,8)
	CONNECTION(ic23,6, ic12,7)
	CONNECTION(ic23,11, ic12,6)
	CONNECTION(ic23,3, ic12,5)
	CONNECTION(ic21,8, ic12,4)
	CONNECTION(_MH1, ic12,3)
	CONNECTION(_MH2, ic12,2)
	CONNECTION(_MH3, ic12,1)
	CONNECTION(_MH4, ic12,23)

	// IC17 PR-141, enabled if IC10 is low
	CONNECTION(VCC, ic17,18)
	CONNECTION(VCC, ic17,19)
	CONNECTION(ic10,11, ic17,20)
	CONNECTION(ic10,11, ic17,21)
	CONNECTION(ic23,8, ic17,8)
	CONNECTION(ic23,6, ic17,7)
	CONNECTION(ic23,11, ic17,6)
	CONNECTION(ic23,3, ic17,5)
	CONNECTION(ic21,8, ic17,4)
	CONNECTION(_MH1, ic17,3)
	CONNECTION(_MH2, ic17,2)
	CONNECTION(_MH3, ic17,1)
	CONNECTION(_MH4, ic17,23)

	// Both drive the same data lines
	CHIP("IC12_17", PROM_BUS)
	CONNECTION(ic12,9, "IC12_17",1)
	CONNECTION(ic12,10, "IC12_17",2)
	CONNECTION(ic12,11, "IC12_17",3)
	CONNECTION(ic12,13, "IC12_17",4)
	CONNECTION(ic12,14, "IC12_17",5)
	CONNECTION(ic12,15, "IC12_17",6)
	CONNECTION(ic12,16, "IC12_17",7)
	CONNECTION(ic12,17, "IC12_17",8)
	CONNECTION(ic17,9, "IC12_17",9)
	CONNECTION(ic17,10, "IC12_17",10)
	CONNECTION(ic17,11, "IC12_17",11)
	CONNECTION(ic17,13, "IC12_17",12)
	CONNECTION(ic17,14, "IC12_17",13)
	CONNECTION(ic17,15, "IC12_17",14)
	CONNECTION(ic17,16, "IC12_17",15)
	CONNECTION(ic17,17, "IC12_17",16)

	// IC22, IC11 '157
	CONNECTION(_V_Circle4, ic22,1)

	CONNECTION(_MH0, ic11,1)
	CONNECTION(ic22,2, ic11,15)
	CONNECTION("IC12_17",17, ic11,2)
	CONNECTION("IC12_17",18, ic11,5)
	CONNECTION("IC12_17",19, ic11,11)
	CONNECTION("IC12_17",20, ic11,14)
	CONNECTION("IC12_17",21, ic11,3)
	CONNECTION("IC12_17",22, ic11,6)
	CONNECTION("IC12_17",23, ic11,10)
	CONNECTION("IC12_17",24, ic11,13)

	// IC21, IC16
	CONNECTION(_V_Circle4, ic21,1)
	CONNECTION(ic26,8, ic21,2)
	CONNECTION(_OTHER_CARn, ic21,13)

	CONNECTION(ic21,12, ic16,9)
	CONNECTION(_BRIDGE_AP, ic16,10)

	// IC6 '42
	CONNECTION(ic11,4, ic6,15)
	CONNECTION(ic11,7, ic6,14)
	CONNECTION(ic11,9, ic6,13)
	CONNECTION(ic16,8, ic6,12)

	// IC15, IC16
	CONNECTION(_EXT_500, ic15,9)
	CONNECTION(ic11,4, ic15,10)

	CONNECTION(ic52,11, ic16,1)
	CONNECTION(ic15,8, ic16,2)
	CONNECTION(_V7n, ic16,12)
	CONNECTION(ic15,8, ic16,13)

	// Inputs left open in the schematic
	//////////////////////////////////////////////////////////////////////////

	// Open TTL inputs read as high, but the emulator connects them to GND.
	// That would e.g. permanently set and reset all the 7474s.
	CONNECTION(VCC, ic2,11) // 74147
	CONNECTION(VCC, ic4,2) // 7430
	CONNECTION(VCC, ic4,4)
	CONNECTION(VCC, ic8,4) // 7411
	CONNECTION(VCC, ic13,1) // 7430
	CONNECTION(VCC, ic20,3) // 74157
	CONNECTION(VCC, ic25,4) // 7474
	CONNECTION(VCC, ic25,10)
	CONNECTION(VCC, ic27,4) // 7430
	CONNECTION(VCC, ic31,4) // 7474
	CONNECTION(VCC, ic31,10)
	CONNECTION(VCC, ic33,4) // 7430
	CONNECTION(VCC, ic33,5)
	CONNECTION(VCC, ic38,1) // 7474
	CONNECTION(VCC, ic38,4)
	CONNECTION(VCC, ic38,10)
	CONNECTION(VCC, ic40,4) // 7474
	CONNECTION(VCC, ic40,10)
	CONNECTION(VCC, ic40,13)
	CONNECTION(VCC, ic74,4) // 7474
	CONNECTION(VCC, ic79,1) // 74174
	CONNECTION(GND, ic20,15) // /EN

	// Performance
	//////////////////////////////////////////////////////////////////////////

	OPTIMIZATION_BACKOFF

	// Graphics PROMs and their multiplexers
	LAZY_EVALUATION(ic63)
	LAZY_EVALUATION(ic64)
	LAZY_EVALUATION(ic97)
	LAZY_EVALUATION_SELECT(ic98, 1)
	LAZY_EVALUATION(ic99)
	LAZY_EVALUATION_SELECT(ic105, 14, 2) // most of the time, all pixels from the PROM are the same
	LAZY_EVALUATION(ic106)
	LAZY_EVALUATION_SELECT(ic112, 14, 2)
	LAZY_EVALUATION(ic113)
	LAZY_EVALUATION_SELECT(ic119, 14, 2)
	LAZY_EVALUATION(ic120)
	LAZY_EVALUATION_ENABLE(ic6, 12) // high if there is no bridge
	LAZY_EVALUATION(ic11)
	LAZY_EVALUATION_ENABLE(ic12, 18) // only one of IC12 and IC17 is enabled
	LAZY_EVALUATION_ENABLE(ic17, 20)
	LAZY_EVALUATION(ic23)
	LAZY_EVALUATION(ic29)
	LAZY_EVALUATION(ic30)
	LAZY_EVALUATION(ic50)
	LAZY_EVALUATION(ic51)
	LAZY_EVALUATION("IC12_17")

	// Video mixer. Not IC14, it passes the 7MHz clock, where the cycle detection works well
	LAZY_EVALUATION(ic1)
	LAZY_EVALUATION_ENABLE(ic2, 5) // low where the picture is black, e.g. in a tunnel
	LAZY_EVALUATION(ic3)
	LAZY_EVALUATION(ic4)
	LAZY_EVALUATION(ic5)
	LAZY_EVALUATION(ic7)
	LAZY_EVALUATION(ic8)
	LAZY_EVALUATION_ENABLE(ic9, 2, 13) // low if there is no signal
	LAZY_EVALUATION(ic10)
	LAZY_EVALUATION(ic13)
	LAZY_EVALUATION_CLOCK(ic14, 4) // the 7 MHz clock makes the dots of extended play
	LAZY_EVALUATION_ENABLE(ic15, 9) // low if there is no extended play
	LAZY_EVALUATION(ic16)
	LAZY_EVALUATION(ic19)
	LAZY_EVALUATION_ENABLE(ic20, 1) // selects the colors for extended play, only those need the 7MHz pattern from IC14
	LAZY_EVALUATION(ic21)
	LAZY_EVALUATION(ic22)
	LAZY_EVALUATION(ic26)
	LAZY_EVALUATION(ic27)
	LAZY_EVALUATION(ic33)
	LAZY_EVALUATION(ic34)
	LAZY_EVALUATION(ic45)
	LAZY_EVALUATION_ENABLE(ic56, 4, 10) // low outside of the dummy cars
	LAZY_EVALUATION(ic58)
	LAZY_EVALUATION(ic60)
	LAZY_EVALUATION(ic66)
	LAZY_EVALUATION(ic70)
	LAZY_EVALUATION(ic72)

	// Threads. Stage 1: pictures of the scenery, with their own copy of the counter that addresses them
	PIPELINE_STAGE(ic98, 1)
	PIPELINE_STAGE(ic99, 1)
	PIPELINE_STAGE(ic105, 1)
	PIPELINE_STAGE(ic106, 1)
	PIPELINE_STAGE(ic112, 1)
	PIPELINE_STAGE(ic113, 1)
	PIPELINE_STAGE(ic119, 1)
	PIPELINE_STAGE(ic120, 1)
	PIPELINE_COPY(ic6, 1) // bridge, the game needs it only under the car and for the other cars
	PIPELINE_COPY(ic11, 1)
	PIPELINE_COPY(ic12, 1)
	PIPELINE_COPY(ic17, 1)
	PIPELINE_COPY("IC12_17", 1)
	PIPELINE_COPY(ic118, 1)
	PIPELINE_COPY("CRYSTAL", 1)
	PIPELINE_COPY(ic109, 1) // 7 MHz

	// Stage 2 and 3: video mixer (sheet C)
	PIPELINE_STAGE(ic34, 2)
	PIPELINE_STAGE(ic58, 2)
	PIPELINE_STAGE(ic60, 2)
	PIPELINE_STAGE(ic3, 2)
	PIPELINE_STAGE(ic4, 2)
	PIPELINE_STAGE(ic5, 2)
	PIPELINE_STAGE(ic8, 2)
	PIPELINE_STAGE(ic10, 2)
	PIPELINE_STAGE(ic13, 2)
	PIPELINE_STAGE(ic14, 2)
	PIPELINE_STAGE(ic15, 2)
	PIPELINE_STAGE(ic16, 2)
	PIPELINE_STAGE(ic19, 2)
	PIPELINE_STAGE(ic20, 2)
	PIPELINE_STAGE(ic21, 2)
	PIPELINE_STAGE(ic22, 2)
	PIPELINE_STAGE(ic26, 2)
	PIPELINE_STAGE(ic27, 2)
	PIPELINE_STAGE(ic33, 2)
	PIPELINE_STAGE(ic44, 2)
	PIPELINE_STAGE(ic45, 2)
	PIPELINE_STAGE(ic66, 2)
	PIPELINE_STAGE(ic79, 2)
	PIPELINE_STAGE("PLAYER_WINDOW", 2)
	PIPELINE_STAGE(ic86, 2)
	PIPELINE_STAGE_PIN(ic9, 6, 2)
	PIPELINE_STAGE_PIN(ic9, 8, 2)
	PIPELINE_COPY("CRYSTAL", 2)
	PIPELINE_COPY(ic109, 2) // 7 MHz for IC79, and for IC14 to learn its period

	PIPELINE_STAGE_PIN(ic3, 6, 4)
	PIPELINE_STAGE_PIN(ic3, 4, 4)
	PIPELINE_STAGE_PIN(ic3, 2, 4)
	PIPELINE_STAGE(ic1, 4)
	PIPELINE_STAGE(ic2, 4)
	PIPELINE_STAGE(ic7, 4)
CIRCUIT_LAYOUT_END

#pragma endregion

#pragma region B98

// 96598: sound (sheets D-1 to D-7). Most of it is analog, see monacogp_sound.h
static AnalogBoard b98_analog(monacogp_sound);

static CIRCUIT_LAYOUT(board98)
	CHIP(ic21, 82S123, &b98_ic21_desc)
	CHIP(ic22, 74393)
	CHIP(ic26, 74161)
	CHIP(ic27, 74132)
	CHIP(ic35, 7402)
	CHIP(ic36, 74145)
	CHIP(ic37, 7400)
	CHIP(ic38, 7400)
	CHIP(ic46, 7404)
	CHIP(ic47, 7416)
	CHIP(ic48, 7407)
	CHIP(ic55, 7427)
	CHIP(ic56, 7416)
	CHIP(ic57, 7417)
	CHIP(ic58, 74123, &b98_ic58_desc)
	CHIP(ic59, 74123, &b98_ic59_desc)
	CHIP(ic60, 7402)
	CHIP(ic61, 74123, &b98_explosion_desc)
	CHIP(ic67, 7432)
	CHIP(ic68, 7404)
	CHIP(ic69, 74123, &b98_explosion_desc)
	CHIP("WIRED1", 7421)
	CHIP("WIRED2", 7408)
	CHIP("NOTE", 74123, &b98_note_desc) // no number on the sheet
	CHIP("C46", CAPACITOR, &b98_c46_desc)
	CHIP("ANALOG", ANALOG_BOARD, &b98_analog)

	// D-3: my car
	CONNECTION(B77 ic13,8, ic57,11)
	CONNECTION(B77 ic13,6, ic57,9)
	CONNECTION(B77 ic13,4, ic48,3)
	CONNECTION(B77 ic13,2, ic48,5)
	CONNECTION(B77 ic13,2, ic47,13)
	CONNECTION(ic60,4, ic57,13)
	CONNECTION(ic60,10, ic47,1)
	CONNECTION(ic57,10, "ANALOG",SND_ACCE_A)
	CONNECTION(ic57,8, "ANALOG",SND_ACCE_B)
	CONNECTION(ic48,4, "ANALOG",SND_ACCE_C)
	CONNECTION(ic48,6, "ANALOG",SND_ACCE_D)
	CONNECTION(ic47,12, "ANALOG",SND_LAG)
	CONNECTION(ic47,2, "ANALOG",SND_SHIFT)
	CONNECTION(ic57,12, "ANALOG",SND_MY_CAR)

	// D-4: what can be heard
	CONNECTION(B77 ic29,2, ic68,1)
	CONNECTION(B77 ic31,8, ic68,3)
	CONNECTION(B77 ic29,8, ic68,5)
	CONNECTION(B77 ic31,10, ic68,13)
	CONNECTION(B77 ic13,12, ic60,3)
	CONNECTION(B77 ic31,8, ic60,2)
	CONNECTION(ic60,1, ic60,6)
	CONNECTION(B77 ic31,10, ic60,5)
	CONNECTION(B77 ic31,10, ic60,12)
	CONNECTION(ic68,4, ic60,11)
	CONNECTION(ic60,13, ic60,8)
	CONNECTION(ic68,6, ic60,9)
	CONNECTION(ic60,1, ic67,4)
	CONNECTION(ic68,2, ic67,5)
	CONNECTION(ic67,6, "ANALOG",SND_SKID)
	CONNECTION(ic68,12, ic67,9)
	CONNECTION(ic35,4, ic67,10)
	CONNECTION(ic67,8, ic57,3)
	CONNECTION(ic67,8, ic57,5)
	CONNECTION(ic57,4, "ANALOG",SND_MUTE)
	CONNECTION(ic57,6, "ANALOG",SND_BACK_STB)
	CONNECTION(B77 ic29,12, "ANALOG",SND_EX_CP)

	// D-4: explosion
	CONNECTION(GND, ic61,1)
	CONNECTION(ic60,1, ic61,2)
	CONNECTION(VCC, ic61,3)
	CONNECTION(ic69,13, ic61,9)
	CONNECTION(VCC, ic61,10)
	CONNECTION(VCC, ic61,11)
	CONNECTION(GND, ic69,1)
	CONNECTION(ic60,1, ic69,2)
	CONNECTION(VCC, ic69,3)
	CONNECTION(ic61,13, "ANALOG",SND_EXPLO1)
	CONNECTION(ic61,5, "ANALOG",SND_EXPLO2)

	// D-1: slippery zone. D-2: rescue car
	CONNECTION(B77 ic29,4, ic56,5)
	CONNECTION(ic56,6, "ANALOG",SND_SLIP)
	CONNECTION(B78 ic7,4, "ANALOG",SND_RESCUE)

	// D-7: speed. The outputs of IC36 have open collectors, WIRED connects them
	CONNECTION(B77 ic13,6, ic36,15)
	CONNECTION(B77 ic13,4, ic36,14)
	CONNECTION(B77 ic13,2, ic36,13)
	CONNECTION(GND, ic36,12)
	CONNECTION(ic36,1, "WIRED1",1)
	CONNECTION(ic36,2, "WIRED1",2)
	CONNECTION(ic36,3, "WIRED1",4)
	CONNECTION(ic36,4, "WIRED1",5)
	CONNECTION(ic36,5, "WIRED2",1)
	CONNECTION(ic36,6, "WIRED2",2)
	CONNECTION(ic36,7, "WIRED2",4)
	CONNECTION(ic36,9, "WIRED2",5)
	CONNECTION("WIRED1",6, ic38,10)
	CONNECTION("WIRED2",3, ic38,9)
	CONNECTION(ic38,8, ic47,9)
	CONNECTION(ic47,8, "ANALOG",SND_SPEED_05)
	CONNECTION("WIRED2",6, "ANALOG",SND_SPEED_67)
	CONNECTION("WIRED1",6, ic56,13)

	// D-7: a car appears
	CONNECTION(B77 ic29,10, ic55,1)
	CONNECTION("ANALOG",SND_CAR1_FAR, ic55,2)
	CONNECTION(ic56,12, ic55,13)
	CONNECTION(B77 ic29,10, ic55,4)
	CONNECTION("ANALOG",SND_CAR2_FAR, ic55,5)
	CONNECTION(ic56,12, ic55,3)
	CONNECTION(ic55,6, ic46,5)
	CONNECTION("ANALOG",SND_CAR1_FAR, ic46,3)
	CONNECTION(ic46,6, ic55,9)
	CONNECTION(ic46,4, ic55,11)
	CONNECTION(ic58,5, ic55,10)
	CONNECTION(GND, ic59,1)
	CONNECTION(ic55,12, ic59,2)
	CONNECTION(VCC, ic59,3)
	CONNECTION(GND, ic59,9)
	CONNECTION(ic55,8, ic59,10)
	CONNECTION(VCC, ic59,11)
	CONNECTION(GND, ic58,9)
	CONNECTION(ic55,12, ic58,10)
	CONNECTION(VCC, ic58,11)
	CONNECTION(ic59,13, "ANALOG",SND_CAR1)
	CONNECTION(ic59,5, "ANALOG",SND_CAR2)

	// D-5: melody, clock
	CONNECTION("ANALOG",SND_TEMPO_CAP, ic27,12)
	CONNECTION(ic38,11, ic27,13)
	CONNECTION(ic27,11, "ANALOG",SND_TEMPO)
	CONNECTION(ic27,11, ic27,9)
	CONNECTION(ic27,11, ic27,10)
	CONNECTION(VCC, ic27,1)
	CONNECTION(ic27,8, ic27,2)
	CONNECTION(ic27,3, ic27,4)
	CONNECTION(ic27,3, ic27,5)
	CONNECTION(ic27,6, ic46,1)

	// D-5: started by a high score, until address 17
	CONNECTION(B77 ic31,12, ic37,9)
	CONNECTION(ic37,11, ic37,10)
	CONNECTION(ic37,8, ic37,12)
	CONNECTION(ic46,2, ic37,13)
	CONNECTION(B77 ic31,12, ic37,5)
	CONNECTION(ic37,3, ic37,4)
	CONNECTION(ic37,6, ic37,2)
	CONNECTION(ic38,3, ic37,1)
	CONNECTION(ic37,3, ic35,5)
	CONNECTION(B77 ic31,2, ic35,6)
	CONNECTION(ic22,11, ic38,12)
	CONNECTION(ic22,3, ic38,13)
	CONNECTION(ic38,11, ic46,13)
	CONNECTION(ic46,12, ic46,11)
	CONNECTION(ic46,12, ic38,1)
	CONNECTION(ic46,10, "C46",1)
	CONNECTION("C46",2, ic38,2)

	// D-5: notes
	CONNECTION(ic38,11, ic26,1)
	CONNECTION(ic27,6, ic26,2)
	CONNECTION(ic21,1, ic26,3)
	CONNECTION(ic21,2, ic26,4)
	CONNECTION(ic21,3, ic26,5)
	CONNECTION(ic21,4, ic26,6)
	CONNECTION(VCC, ic26,7)
	CONNECTION(VCC, ic26,10)
	CONNECTION(ic35,13, ic26,9)
	CONNECTION(ic26,15, ic35,8)
	CONNECTION(ic46,12, ic35,9)
	CONNECTION(ic37,8, ic35,11)
	CONNECTION(ic26,15, ic35,12)
	CONNECTION(ic35,10, ic22,13)
	CONNECTION(ic37,8, ic22,2)
	CONNECTION(ic37,8, ic22,12)
	CONNECTION(ic22,8, ic22,1)
	CONNECTION(ic22,11, ic21,10)
	CONNECTION(ic22,10, ic21,11)
	CONNECTION(ic22,9, ic21,12)
	CONNECTION(ic22,8, ic21,13)
	CONNECTION(ic22,3, ic21,14)
	CONNECTION(GND, ic21,15)
	CONNECTION(ic21,7, "ANALOG",SND_NOTE_A)
	CONNECTION(ic21,6, "ANALOG",SND_NOTE_B)
	CONNECTION(ic21,5, "ANALOG",SND_NOTE_C)
	CONNECTION(ic21,9, ic48,1)
	CONNECTION(ic48,2, "ANALOG",SND_NOTE_H)
	CONNECTION(ic35,13, "NOTE",1)
	CONNECTION(VCC, "NOTE",2)
	CONNECTION(ic38,11, "NOTE",3)
	CONNECTION("NOTE",13, "ANALOG",SND_NOTE)

	// Output
	CONNECTION("AUDIO",i1, "ANALOG",AnalogBoard::SAMPLE_PIN)
	CONNECTION("ANALOG",AnalogBoard::SOUND_PIN, "AUDIO",Audio::OUTPUT_MONO)

	// It only listens to the other boards, so it has its own thread
	PIPELINE_STAGE(ic21, 3)
	PIPELINE_STAGE(ic22, 3)
	PIPELINE_STAGE(ic26, 3)
	PIPELINE_STAGE(ic27, 3)
	PIPELINE_STAGE(ic35, 3)
	PIPELINE_STAGE(ic36, 3)
	PIPELINE_STAGE(ic37, 3)
	PIPELINE_STAGE(ic38, 3)
	PIPELINE_STAGE(ic46, 3)
	PIPELINE_STAGE(ic47, 3)
	PIPELINE_STAGE(ic48, 3)
	PIPELINE_STAGE(ic55, 3)
	PIPELINE_STAGE(ic56, 3)
	PIPELINE_STAGE(ic57, 3)
	PIPELINE_STAGE(ic58, 3)
	PIPELINE_STAGE(ic59, 3)
	PIPELINE_STAGE(ic60, 3)
	PIPELINE_STAGE(ic61, 3)
	PIPELINE_STAGE(ic67, 3)
	PIPELINE_STAGE(ic68, 3)
	PIPELINE_STAGE(ic69, 3)
	PIPELINE_STAGE("WIRED1", 3)
	PIPELINE_STAGE("WIRED2", 3)
	PIPELINE_STAGE("NOTE", 3)
	PIPELINE_STAGE("C46", 3)
	PIPELINE_STAGE("ANALOG", 3)
CIRCUIT_LAYOUT_END

#pragma endregion

/**************************************************************************
**** main ****
**************************************************************************/
CIRCUIT_LAYOUT( monacogp )
	SUB_CIRCUIT(B77, board77)
	SUB_CIRCUIT(B78, board78)
	SUB_CIRCUIT(B97, board97)
	SUB_CIRCUIT(B98, board98)
	SUB_CIRCUIT(B99, board99)

	VIDEO(monacogp)
	AUDIO(monacogp)
	INPUT(monacogp)

	// Drawn beside the picture, like the LEDs. The outputs go to the sound board, too
	CHIP("TACHOMETER", TACHOMETER, &tachometer)
	CONNECTION(B77 ic13,8, "TACHOMETER",1)
	CONNECTION(B77 ic13,6, "TACHOMETER",2)
	CONNECTION(B77 ic13,4, "TACHOMETER",3)
	CONNECTION(B77 ic13,2, "TACHOMETER",4)
	CONNECTION(B77 ic29,8, "TACHOMETER",5)
	CONNECTION(B77 ic31,10, "TACHOMETER",6)
	CONNECTION(B77 ic31,8, "TACHOMETER",7)
	CONNECTION(B77 ic13,12, "TACHOMETER",8)
	PIPELINE_STAGE("TACHOMETER", 4)

	// Helper gates, not on the boards
	CHIP("XF", 7404)
	CHIP("XG", 7432)
	LAZY_EVALUATION("XF")
	LAZY_EVALUATION("VIDEO") // the buffers for the colors
	PIPELINE_STAGE("AUDIO", 3)
	PIPELINE_STAGE("VIDEO", 4)
	PIPELINE_STAGE("XF", 4)
	PIPELINE_STAGE("XG", 4)
	PIPELINE_STAGE("B97.LEDS", 4) // drawn together with the video output
	CONNECTION(_VSYNCn, "XF",1)
	CONNECTION(_HSYNCn, "XF",3)
	CONNECTION(B78 ic1,6, "XF",5)
	CONNECTION(_V8, "XG",1)
	CONNECTION(B78 ic101,8, "XG",2)

    //********************************************
    // OUTPUT
    //********************************************

	// The two parts of /TV-BLANKING (IC101), which forces the colors to black
	NET("HBLANK", B78 ic116,5)
	NET("VBLANK", "XG",3)

    CONNECTION("VIDEO", Video::VBLANK_PIN, "VBLANK")
    CONNECTION("VIDEO", Video::HBLANK_PIN, "HBLANK")

	NET("VIDEO_R", _TV_RED)
	NET("VIDEO_G", _TV_GREEN)
	NET("VIDEO_B", _TV_BLUE)
	NET("VIDEO_HALF", "XF",6) // IC1 low pulls R, G, B to half level with 470 Ohm

    CONNECTION("VIDEO_R",  "VIDEO",1) // R
    CONNECTION("VIDEO_G",  "VIDEO",2) // G
    CONNECTION("VIDEO_B",  "VIDEO",3) // B
    CONNECTION("VIDEO_HALF",  "VIDEO",4)

	// Debug Traces
	//////////////////////////////////////////////////////////////////////////
	TRACE("7MHZ",            TRACE_NORMAL, { {_7MHZ} })
	TRACE("H",               TRACE_NORMAL, { { _H8 }, { _H7 }, { _H6 }, { _H5 }, { _H4 }, { _H3 }, { _H2 }, { _H1 }, { _H0 } })
	TRACE("V",               TRACE_NORMAL, { { _V8 }, { _V7 }, { _V6 }, { _V5 }, { _V4 }, { _V3 }, { _V2 }, { _V1 }, { _V0 } })
	TRACE("MH",              TRACE_NORMAL, { { _MH8 }, { _MH7 }, { _MH6 }, { _MH5 }, { _MH4 }, { _MH3 }, { _MH2 }, { _MH1 }, { _MH0 } })
	TRACE("M1V",             TRACE_NORMAL, { { _M1V7 }, { _M1V6 }, { _M1V5 }, { _M1V4 }, { _M1V3 }, { _M1V2 }, { _M1V1 }, { _M1V0 } })
	TRACE("M2V",             TRACE_NORMAL, { { _M2V7 }, { _M2V6 }, { _M2V5 }, { _M2V4 }, { _M2V3 }, { _M2V2 }, { _M2V1 }, { _M2V0 } })
	TRACE("HSYNC",           TRACE_NORMAL, { {_HSYNC} })
	TRACE("VSYNC",           TRACE_NORMAL, { {_VSYNC} })
	TRACE("/SIDELINE",       TRACE_NORMAL, { {_SIDELINEn} })
	TRACE("/TREE_GRASS_G",   TRACE_NORMAL, { {_TREE_GRASS_Gn} })
	TRACE("/TREE_GRASS_BL",  TRACE_NORMAL, { {_TREE_GRASS_BLn} })
	TRACE("/GRASS_AREA",     TRACE_NORMAL, { {_GRASS_AREAn} })
	TRACE("/GRASS_BU",       TRACE_NORMAL, { {_GRASS_BUn} })
	TRACE("/RI_SIDE",        TRACE_NORMAL, { {_RI_SIDEn} })
	TRACE("/LI_SIDE",        TRACE_NORMAL, { {_LI_SIDEn} })
	TRACE("/HOUSE_ST",       TRACE_NORMAL, { {_HOUSE_STn} })
	TRACE("/HOUSE_R",        TRACE_NORMAL, { {_HOUSE_Rn} })
	TRACE("/HOUSE_MG",       TRACE_NORMAL, { {_HOUSE_MGn} })
	TRACE("/HOUSE_NI",       TRACE_NORMAL, { {_HOUSE_NIn} })
	TRACE("/HOUSE_W",        TRACE_NORMAL, { {_HOUSE_Wn} })
	TRACE("/POOL_SI",        TRACE_NORMAL, { {_POOL_SIn} })
	TRACE("/WALL_R",         TRACE_NORMAL, { {_WALL_Rn} })
	TRACE("/GRAVEL",         TRACE_NORMAL, { {_GRAVELn} })
	TRACE("ROAD",            TRACE_NORMAL, { {_ROAD} })
	TRACE("VIDEO_R",         TRACE_NORMAL, { { "VIDEO_R" } })
	TRACE("VIDEO_G",         TRACE_NORMAL, { { "VIDEO_G" } })
	TRACE("VIDEO_B",         TRACE_NORMAL, { { "VIDEO_B" } })
//	TRACE("HOUSE_ROM",       TRACE_NORMAL, { {B78 ic99, 9}, {B78 ic99,10}, {B78 ic99,11}, {B78 ic99,13}, {B78 ic99,14}, {B78 ic99,15}, {B78 ic99,16}, {B78 ic99,17} })
//	TRACE("HOUSE_MUX0",      TRACE_NORMAL, { {B78 ic99, 9},                {B78 ic99,11},                {B78 ic99,14},                {B78 ic99,16}                })
//	TRACE("HOUSE_MUX1",      TRACE_NORMAL, {                {B78 ic99,10},                {B78 ic99,13},                {B78 ic99,15},                {B78 ic99,17} })
//	TRACE("HOUSE_BIN",       TRACE_NORMAL, { { B78 ic98,9 }, { B78 ic98,7 }, { B78 ic98,4 } })
CIRCUIT_LAYOUT_END
