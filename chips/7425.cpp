#include "../chip_desc.h"

/*
7425
Dual 4-input NOR gates.

    +---+--+---+                 _________
 1A |1  +--+ 14| VCC         Y = (A+B+C+D)
 1B |2       13| 2D
 1G |3       12| 2C
 1C |4  7425 11| 2G           (strobes 1G, 2G are not emulated)
 1D |5       10| 2B
/1Y |6        9| 2A
GND |7        8| /2Y
    +----------+
*/

CHIP_DEBUG {
	.name = "7425",
	.shape = dip14,
	.pins = {
		{ "1A", input_pin }, // 1
		{ "1B", input_pin }, // 2
		{ "1G", input_pin }, // 3
		{ "1C", input_pin }, // 4
		{ "1D", input_pin }, // 5
		{ "/1Y", output_pin }, // 6
		{ "GND", gnd }, // 7
		{ "/2Y", output_pin }, // 8
		{ "2A", input_pin }, // 9
		{ "2B", input_pin }, // 10
		{ "2G", input_pin }, // 11
		{ "2C", input_pin }, // 12
		{ "2D", input_pin }, // 13
		{ "Vcc", vcc }, // 14
	}
};

static CHIP_LOGIC( 7425A )
{
	pin[6] = (pin[1] | pin[2] | pin[4] | pin[5]) ^ 1;
}

static CHIP_LOGIC( 7425B )
{
	pin[8] = (pin[9] | pin[10] | pin[12] | pin[13]) ^ 1;
}

CHIP_DESC( 7425 ) =
{
	CHIP_START( 7425A )
        INPUT_PINS( 1, 2, 4, 5 )
        OUTPUT_PIN( 6 )
        OUTPUT_DELAY_NS( 13.0, 8.0 ),

	CHIP_START( 7425B )
        INPUT_PINS( 9, 10, 12, 13 )
        OUTPUT_PIN( 8 )
        OUTPUT_DELAY_NS( 13.0, 8.0 ),

	CHIP_DESC_END_DEBUG
};

