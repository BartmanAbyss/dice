#include "../chip_desc.h"

/*
7430
8-input NAND gate.

    +---+--+---+                 ________
  A |1  +--+ 14| VCC        /Y = ABCDEFGH
  B |2       13|
  C |3       12| H
  D |4  7430 11| G
  E |5       10|
  F |6        9|
GND |7        8| /Y
    +----------+
*/

CHIP_DEBUG {
	.name = "7430",
	.shape = dip14,
	.pins = {
		{ "A", input_pin }, // 1
		{ "B", input_pin }, // 2
		{ "C", input_pin }, // 3
		{ "D", input_pin }, // 4
		{ "E", input_pin }, // 5
		{ "F", input_pin }, // 6
		{ "GND", gnd }, // 7
		{ "/Y", output_pin }, // 8
		{ "", nc }, // 9
		{ "", nc }, // 10
		{ "G", input_pin }, // 11
		{ "H", input_pin }, // 12
		{ "", nc }, // 13
		{ "Vcc", vcc }, // 14
	}
};

static CHIP_LOGIC( 7430 )
{
	pin[8] = (pin[1] & pin[2] & pin[3] & pin[4] & pin[5] & pin[6] & pin[11] & pin[12]) ^ 1;
}

CHIP_DESC( 7430 ) =
{
	CHIP_START( 7430 )
		INPUT_PINS( 1, 2, 3, 4, 5, 6, 11, 12 )
		OUTPUT_PIN( 8 )
		OUTPUT_DELAY_NS( 13.0, 8.0 ),
	CHIP_DESC_END_DEBUG
};

