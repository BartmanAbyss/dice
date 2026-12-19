#include "../chip_desc.h"

/*
7486
Quad 2-input XOR gates.

    +---+--+---+             +---+---*---+                    _   _
 1A |1  +--+ 14| VCC         | A | B | Y |       Y = A$B = (A.B)+(A.B)
 1B |2       13| 4B          +===+===*===+
 1Y |3       12| 4A          | 0 | 0 | 0 |
 2A |4  7486 11| 4Y          | 0 | 1 | 1 |
 2B |5       10| 3B          | 1 | 0 | 1 |
 2Y |6        9| 3A          | 1 | 1 | 0 |
GND |7        8| 3Y          +---+---*---+
    +----------+

*/

CHIP_DEBUG {
	.name = "7486",
	.shape = dip14,
	.pins = {
		{ "1A", input_pin }, // 1
		{ "1B", input_pin }, // 2
		{ "1Y", output_pin }, // 3
		{ "2A", input_pin }, // 4
		{ "2B", input_pin }, // 5
		{ "2Y", output_pin }, // 6
		{ "GND", gnd }, // 7
		{ "3Y", output_pin }, // 8
		{ "3A", input_pin }, // 9
		{ "3B", input_pin }, // 10
		{ "4Y", output_pin }, // 11
		{ "4A", input_pin }, // 12
		{ "4B", input_pin }, // 13
		{ "Vcc", vcc }, // 14
	}
};

static CHIP_LOGIC( 7486A )
{
	pin[3] = pin[1] ^ pin[2];
}

static CHIP_LOGIC( 7486B )
{
    pin[6] = pin[4] ^ pin[5];
}

static CHIP_LOGIC( 7486C )
{
    pin[8] = pin[9] ^ pin[10];
}

static CHIP_LOGIC( 7486D )
{
    pin[11] = pin[12] ^ pin[13];
}

CHIP_DESC( 7486 ) =
{
	CHIP_START( 7486A )
        INPUT_PINS( 1, 2 )
        OUTPUT_PIN( 3 )
        OUTPUT_DELAY_NS( 15.0, 11.0 ),

	CHIP_START( 7486B )
        INPUT_PINS( 4, 5 )
        OUTPUT_PIN( 6 )
        OUTPUT_DELAY_NS( 15.0, 11.0 ),

	CHIP_START( 7486C )
        INPUT_PINS( 9, 10 )
        OUTPUT_PIN( 8 )
        OUTPUT_DELAY_NS( 15.0, 11.0 ),

	CHIP_START( 7486D )
        INPUT_PINS( 12, 13 )
        OUTPUT_PIN( 11 )
        OUTPUT_DELAY_NS( 15.0, 11.0 ),

	CHIP_DESC_END_DEBUG
};

