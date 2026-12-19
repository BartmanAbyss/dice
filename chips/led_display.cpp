#include "led_display.h"
#include "../circuit.h"

#include "GL/glew.h"

#include <algorithm>
#include <array>

// Inputs of each column, see INPUT_PINS
static constexpr uint32_t SEGMENTS_SHIFT = LedDisplay::ROWS;

template<int COLUMN> CUSTOM_LOGIC( LedDisplay::led_display )
{
	chip->state = PASSIVE;

	LedDisplay& display = *(LedDisplay*)chip->custom_data;
	chip->circuit->led_display = &display;

	Column& column = display.columns[COLUMN];
	display.update(column, chip->circuit->global_time);
	chip->inputs ^= mask;
	column.inputs = chip->inputs;
}

// Adds the time since the last change to the segments that were lit
void LedDisplay::update(Column& column, uint64_t time)
{
	if(time < column.last_change) column = {}; // the circuit was restarted

	const uint64_t elapsed = time - column.last_change;
	const uint32_t lit = ~column.inputs;
	for(int row = 0; row < ROWS; row++)
		if((lit >> row) & 1)
			for(int segment = 0; segment < SEGMENTS; segment++)
				if((lit >> (SEGMENTS_SHIFT + segment)) & 1) column.on_time[row][segment] += elapsed;

	column.last_change = time;
}

// 5x7 pixels, only the letters that are needed
static std::array<uint8_t, 7> get_letter(char c)
{
	switch(c) {
	case 'A': return { 0b01110, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001 };
	case 'B': return { 0b11110, 0b10001, 0b10001, 0b11110, 0b10001, 0b10001, 0b11110 };
	case 'C': return { 0b01110, 0b10001, 0b10000, 0b10000, 0b10000, 0b10001, 0b01110 };
	case 'D': return { 0b11110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b11110 };
	case 'E': return { 0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b11111 };
	case 'G': return { 0b01110, 0b10001, 0b10000, 0b10111, 0b10001, 0b10001, 0b01110 };
	case 'H': return { 0b10001, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001 };
	case 'I': return { 0b01110, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110 };
	case 'K': return { 0b10001, 0b10010, 0b10100, 0b11000, 0b10100, 0b10010, 0b10001 };
	case 'L': return { 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b11111 };
	case 'M': return { 0b10001, 0b11011, 0b10101, 0b10101, 0b10001, 0b10001, 0b10001 };
	case 'N': return { 0b10001, 0b11001, 0b10101, 0b10011, 0b10001, 0b10001, 0b10001 };
	case 'O': return { 0b01110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110 };
	case 'P': return { 0b11110, 0b10001, 0b10001, 0b11110, 0b10000, 0b10000, 0b10000 };
	case 'R': return { 0b11110, 0b10001, 0b10001, 0b11110, 0b10100, 0b10010, 0b10001 };
	case 'S': return { 0b01111, 0b10000, 0b10000, 0b01110, 0b00001, 0b00001, 0b11110 };
	case 'T': return { 0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100 };
	case 'Y': return { 0b10001, 0b10001, 0b01010, 0b00100, 0b00100, 0b00100, 0b00100 };
	case '1': return { 0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110 };
	case '2': return { 0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111 };
	case '3': return { 0b11110, 0b00001, 0b00001, 0b01110, 0b00001, 0b00001, 0b11110 };
	case '4': return { 0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010 };
	case '5': return { 0b11111, 0b10000, 0b11110, 0b00001, 0b00001, 0b10001, 0b01110 };
	case '\'': return { 0b00100, 0b00100, 0b01000, 0b00000, 0b00000, 0b00000, 0b00000 };
	default: return {};
	}
}

static void draw_quad(float x0, float y0, float x1, float y1)
{
	glVertex2f(x0, y0);
	glVertex2f(x1, y0);
	glVertex2f(x1, y1);
	glVertex2f(x0, y1);
}

void LedDisplay::draw(uint64_t time, int window_width, int window_height, int x, int width)
{
	// Brightness of each segment. Each row is lit 1/8 of the time
	const uint64_t elapsed = time - last_draw;
	float level[ROWS][COLUMNS][SEGMENTS]{};
	for(int c = 0; c < COLUMNS; c++) {
		update(columns[c], time);
		for(int row = 0; row < ROWS; row++)
			for(int segment = 0; segment < SEGMENTS; segment++) {
				// A frame doesn't have a whole number of scans, so full brightness needs a bit less than 1/8. Otherwise it flickers
				if(time > last_draw) level[row][c][segment] = std::min(float(columns[c].on_time[row][segment]) / elapsed * ROWS * 1.3f, 1.f);
				columns[c].on_time[row][segment] = 0;
			}
	}
	last_draw = time;

	// The panels get smaller if there isn't enough space, e.g. in a narrow window
	const float unit = std::min(window_height / 100.f, x / PANEL_WIDTH);
	if(unit <= 0.f) return;
	const float left[] = { x - PANEL_WIDTH * unit, float(x + width) }; // of each panel

	glMatrixMode(GL_PROJECTION);
	glPushMatrix();
	glLoadIdentity();
	glOrtho(0.0, window_width, window_height, 0.0, -1.0, 1.0);
	glBegin(GL_QUADS);

	for(const Box& b : boxes) {
		const float x0 = left[b.panel] + b.x * unit, y0 = b.y * unit, x1 = x0 + b.width * unit, y1 = y0 + b.height * unit, border = b.border * unit;
		glColor3f(b.color.r, b.color.g, b.color.b);
		if(border <= 0.f)
			draw_quad(x0, y0, x1, y1);
		else {
			draw_quad(x0, y0, x1, y0 + border);
			draw_quad(x0, y1 - border, x1, y1);
			draw_quad(x0, y0, x0 + border, y1);
			draw_quad(x1 - border, y0, x1, y1);
		}
	}

	for(const Text& t : texts) {
		const float size = t.height * unit / 7.f;
		const float y0 = t.y * unit;
		float x0 = left[t.panel] + t.x * unit;
		glColor3f(t.color.r, t.color.g, t.color.b);
		for(const char* c = t.text; *c; c++, x0 += 6 * size) {
			const auto letter = get_letter(*c);
			for(int row = 0; row < 7; row++)
				for(int column = 0; column < 5; column++)
					if((letter[row] >> (4 - column)) & 1)
						draw_quad(x0 + column * size, y0 + row * size, x0 + (column + 1) * size, y0 + (row + 1) * size);
		}
	}

	for(const Digit& d : digits) {
		// Segments a-g, in a grid of 2 x 4 half segments
		static constexpr float lines[SEGMENTS][4] = { { 0, 0, 1, 0 }, { 1, 0, 1, 1 }, { 1, 1, 1, 2 }, { 0, 2, 1, 2 }, { 0, 1, 0, 2 }, { 0, 0, 0, 1 }, { 0, 1, 1, 1 } };
		const float h = d.height * unit, thickness = h * 0.055f, gap = h * 0.07f;
		const float x0 = left[d.panel] + d.x * unit, y0 = d.y * unit;
		auto vertex = [&](float vx, float vy) { glVertex2f(x0 + vx + (h - vy) * 0.1f, y0 + vy); }; // slanted

		for(int segment = 0; segment < SEGMENTS; segment++) {
			const float l = 0.07f + 0.93f * level[d.row][d.column][segment]; // unlit segments are faintly visible
			glColor3f(l, 0.08f * l, 0.12f * l);

			const float* p = lines[segment];
			const float ax = p[0] * h * 0.5f, ay = p[1] * h * 0.5f, bx = p[2] * h * 0.5f, by = p[3] * h * 0.5f;
			if(ay == by) { // horizontal
				vertex(ax + gap, ay - thickness); vertex(bx - gap, ay - thickness); vertex(bx - gap, ay + thickness); vertex(ax + gap, ay + thickness);
			} else {
				vertex(ax - thickness, ay + gap); vertex(ax + thickness, ay + gap); vertex(ax + thickness, by - gap); vertex(ax - thickness, by - gap);
			}
		}
	}

	glEnd();
	glPopMatrix();
	glMatrixMode(GL_MODELVIEW);
}

#define LED_COLUMN(C) \
	CUSTOM_CHIP_START( &LedDisplay::led_display<C> ) \
		INPUT_PINS( 1, 2, 3, 4, 5, 6, 7, 8, \
		            9 + 7 * C, 10 + 7 * C, 11 + 7 * C, 12 + 7 * C, 13 + 7 * C, 14 + 7 * C, 15 + 7 * C ),

CHIP_DESC( LED_DISPLAY ) =
{
	LED_COLUMN( 0 )
	LED_COLUMN( 1 )
	LED_COLUMN( 2 )
	LED_COLUMN( 3 )

	CHIP_DESC_END
};
