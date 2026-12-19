#include "../chip_desc.h"

/*
74147
10-to-4 line priority encoder in a 16-pin DIP package

	 +---+--+---+
   4 |1  +--+ 16| VCC
   5 |2       15|
   6 |3       14| D
   7 |4   74  13| 3
   8 |5  174  12| 2
   C |6       11| 1
   B |7       10| 9
 GND |8        9| A
	 +----------+

 Texas Instruments: https://www.ti.com/lit/ds/symlink/sn54ls148.pdf
 ST: http://www.frankshospitalworkshop.com/electronics/data_sheets/7400/74147.pdf

      FUNCTION TABLE – '147, 'LS147

        - INPUTS -         | - OUTPUTS -
 1  2  3  4  5  6  7  8  9 | D  C  B  A
 --------------------------|------------
 H  H  H  H  H  H  H  H  H | H  H  H  H
 X  X  X  X  X  X  X  X  L | L  H  H  L
 X  X  X  X  X  X  X  L  H | L  H  H  H
 X  X  X  X  X  X  L  H  H | H  L  L  L
 X  X  X  X  X  L  H  H  H | H  L  L  H
 X  X  X  X  L  H  H  H  H | H  L  H  L
 X  X  X  L  H  H  H  H  H | H  L  H  H
 X  X  L  H  H  H  H  H  H | H  H  L  L
 X  L  H  H  H  H  H  H  H | H  H  L  H
 L  H  H  H  H  H  H  H  H | H  H  H  L

 H = high logic level, L = low logic level, X = irrelevant
*/

// pins of inputs 1-9
static const int IN_PINS[] = { 11, 12, 13, 1, 2, 3, 4, 5, 10 };

// highest active (low) input wins, 0 if none is active
static int encode(const int* pin) {
	for(int i = 9; i >= 1; i--)
		if(!pin[IN_PINS[i - 1]])
			return i;
	return 0;
}

// outputs are active low
static CHIP_LOGIC(74147A) {
	pin[9] = (~encode(pin) >> 0) & 1;
}

static CHIP_LOGIC(74147B) {
	pin[7] = (~encode(pin) >> 1) & 1;
}

static CHIP_LOGIC(74147C) {
	pin[6] = (~encode(pin) >> 2) & 1;
}

static CHIP_LOGIC(74147D) {
	pin[14] = (~encode(pin) >> 3) & 1;
}

CHIP_DEBUG {
	.name = "74147",
	.shape = dip16,
	.pins = {
		{ "4", input_pin }, // 1
		{ "5", input_pin }, // 2
		{ "6", input_pin }, // 3
		{ "7", input_pin }, // 4
		{ "8", input_pin }, // 5
		{ "C", output_pin }, // 6
		{ "B", output_pin }, // 7
		{ "GND", gnd }, // 8
		{ "A", output_pin }, // 9
		{ "9", input_pin }, // 10
		{ "1", input_pin }, // 11
		{ "2", input_pin }, // 12
		{ "3", input_pin }, // 13
		{ "D", output_pin }, // 14
		{ "", nc }, // 15
		{ "Vcc", vcc }, // 16
	}
};

// TI datasheet (SDLS053): 10 ns typical. It depends on the path: 9/7 ns in-phase, 13/12 ns out-of-phase.
CHIP_DESC(74147) =
{
	CHIP_START(74147A)
		INPUT_PINS(11, 12, 13, 1, 2, 3, 4, 5, 10)
		OUTPUT_PIN(9)
		OUTPUT_DELAY_NS(10.0, 10.0),

	CHIP_START(74147B)
		INPUT_PINS(11, 12, 13, 1, 2, 3, 4, 5, 10)
		OUTPUT_PIN(7)
		OUTPUT_DELAY_NS(10.0, 10.0),

	CHIP_START(74147C)
		INPUT_PINS(11, 12, 13, 1, 2, 3, 4, 5, 10)
		OUTPUT_PIN(6)
		OUTPUT_DELAY_NS(10.0, 10.0),

	CHIP_START(74147D)
		INPUT_PINS(11, 12, 13, 1, 2, 3, 4, 5, 10)
		OUTPUT_PIN(14)
		OUTPUT_DELAY_NS(10.0, 10.0),

	CHIP_DESC_END_DEBUG
};
