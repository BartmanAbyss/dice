#ifndef LED_DISPLAY_H
#define LED_DISPLAY_H

#include <functional>
#include <vector>
#include "../chip_desc.h"

// A matrix of 7-segment digits, 8 rows and 4 columns, that are lit one row at a time.
// It is drawn in the free space beside the picture, see LedDisplay::draw, together with other instruments of the cabinet.
//
// Pins, all active low: 1-8 rows, 9-15 segments a-g of column 0, 16-22 column 1, 23-29 column 2, 30-36 column 3
class LedDisplay
{
public:
	static constexpr int ROWS = 8, COLUMNS = 4, SEGMENTS = 7;
	static constexpr int row_pin(int row) { return 1 + row; }
	static constexpr int segment_pin(int column, int segment) { return 1 + ROWS + column * SEGMENTS + segment; }

	// Where to draw it. All sizes are in percent of the height of the picture, each panel is PANEL_WIDTH wide
	static constexpr float PANEL_WIDTH = 41.f;
	enum Panel { LEFT, RIGHT };
	struct Color { float r, g, b; };
	struct Digit { Panel panel; float x, y, height; int row, column; };
	struct Text { Panel panel; float x, y, height; const char* text; Color color; };
	struct Box { Panel panel; float x, y, width, height, border; Color color; }; // border 0 is a filled box

	// A dial with a needle. The scale goes clockwise from -angle to angle (degrees, 0 is up), with numbers from 0 to max
	struct Gauge {
		Panel panel; float x, y, radius; // center
		float angle;
		int max;
		const char* text;
		std::function<float(uint64_t time)> get_value; // 0 to 1
	};
	struct Lamp { Panel panel; float x, y, width, height; const char* text; Color color; std::function<bool()> is_lit; };

	std::vector<Digit> digits;
	std::vector<Text> texts;
	std::vector<Box> boxes;
	std::vector<Gauge> gauges;
	std::vector<Lamp> lamps;

	// Called by Video for each frame, x and width are those of the picture
	void draw(uint64_t time, int window_width, int window_height, int x, int width);

	template<int COLUMN> static CUSTOM_LOGIC( led_display );

private:
	struct Column {
		uint32_t inputs = ~0u;
		uint64_t last_change = 0;
		uint64_t on_time[ROWS][SEGMENTS]{};
	} columns[COLUMNS];
	uint64_t last_draw = 0;

	void update(Column& column, uint64_t time);
};

extern CHIP_DESC( LED_DISPLAY );

#endif
