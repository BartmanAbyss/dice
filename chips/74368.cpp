#include "../chip_desc.h"

/*
74368
TTL hex inverter buffer/line driver with 3-state outputs in a 16-pin DIP package.

      +---+--+---+      
  1G/ |1  +--+ 16| VCC
  1A1 |2       15| 2G/
  1Y1 |3       14| 2A2
  1A2 |4       13| 2Y2
  1Y2 |5 74393 12| 2A1
  1A3 |6       11| 2Y1
  1Y3 |7       10| 1A4
  GND |8        9| 1Y4
	  +----------+
   Texas Instruments

Nexperia: https://assets.nexperia.com/documents/data-sheet/74HC_HCT368.pdf
Texas Instruments: https://www.ti.com/lit/ds/symlink/sn74ls368a.pdf
National Semi: https://www.onsemi.com/download/data-sheet/pdf/mc74hc393a-d.pdf
*/

CHIP_DEBUG {
	.name = "74368",
	.shape = dip16,
	.pins = {
		{ "/1G", input_pin }, // 1
		{ "1A1", input_pin }, // 2
		{ "/1Y1", output_pin }, // 3
		{ "1A2", input_pin }, // 4
		{ "/1Y2", output_pin }, // 5
		{ "1A3", input_pin }, // 6
		{ "/1Y3", output_pin }, // 7
		{ "GND", gnd }, // 8
		{ "/1Y4", output_pin }, // 9
		{ "1A4", input_pin }, // 10
		{ "/2Y1", output_pin }, // 11
		{ "2A1", input_pin }, // 12
		{ "/2Y2", output_pin }, // 13
		{ "2A2", input_pin }, // 14
		{ "/2G", input_pin }, // 15
		{ "Vcc", vcc }, // 16
	}
};

// High impedance is not supported, disabled outputs read as 1 (like a floating TTL input)

// The TI datasheet (sn74ls368a.pdf) only lists maximum delays for the standard parts, so these are typical 74LS368A values:
// data->Y 7/12 ns, enable->Y low 28 ns. There is no typical disable time, 16 ns is an estimate.
// The enable buffers add the difference to the data delay.

static CHIP_LOGIC(74368_G1) { pin[i1] = pin[1]; }
static CHIP_LOGIC(74368_G2) { pin[i2] = pin[15]; }

static CHIP_LOGIC(74368A) {
	pin[3] = pin[i1] ? 1 : pin[2] ^ 1;
}

static CHIP_LOGIC(74368B) {
	pin[5] = pin[i1] ? 1 : pin[4] ^ 1;
}

static CHIP_LOGIC(74368C) {
	pin[7] = pin[i1] ? 1 : pin[6] ^ 1;
}

static CHIP_LOGIC(74368D) {
	pin[9] = pin[i1] ? 1 : pin[10] ^ 1;
}

static CHIP_LOGIC(74368E) {
	pin[11] = pin[i2] ? 1 : pin[12] ^ 1;
}

static CHIP_LOGIC(74368F) {
	pin[13] = pin[i2] ? 1 : pin[14] ^ 1;
}

CHIP_DESC( 74368 ) =
{
	CHIP_START(74368_G1)
		INPUT_PINS(1) OUTPUT_PIN(i1)
		OUTPUT_DELAY_NS(9.0, 16.0),

	CHIP_START(74368_G2)
		INPUT_PINS(15) OUTPUT_PIN(i2)
		OUTPUT_DELAY_NS(9.0, 16.0),

	CHIP_START(74368A)
		INPUT_PINS(i1, 2) OUTPUT_PIN(3)
		OUTPUT_DELAY_NS(7.0, 12.0),

	CHIP_START(74368B)
		INPUT_PINS(i1, 4) OUTPUT_PIN(5)
		OUTPUT_DELAY_NS(7.0, 12.0),

	CHIP_START(74368C)
		INPUT_PINS(i1, 6) OUTPUT_PIN(7)
		OUTPUT_DELAY_NS(7.0, 12.0),

	CHIP_START(74368D)
		INPUT_PINS(i1, 10) OUTPUT_PIN(9)
		OUTPUT_DELAY_NS(7.0, 12.0),

	CHIP_START(74368E)
		INPUT_PINS(i2, 12) OUTPUT_PIN(11)
		OUTPUT_DELAY_NS(7.0, 12.0),

	CHIP_START(74368F)
		INPUT_PINS(i2, 14) OUTPUT_PIN(13)
		OUTPUT_DELAY_NS(7.0, 12.0),

    CHIP_DESC_END_DEBUG
};
