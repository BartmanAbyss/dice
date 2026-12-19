#include "../chip_desc.h"

/*
75468
Seven darlington transistors with open collector outputs for high currents, pin-compatible to ULN2003.
Works like an inverter. COM is only for the protection diodes.

      +---+--+---+
   1B |1  +--+ 16| 1C
   2B |2       15| 2C
   3B |3       14| 3C
   4B |4 75468 13| 4C
   5B |5       12| 5C
   6B |6       11| 6C
   7B |7       10| 7C
    E |8        9| COM
      +----------+
*/

CHIP_DEBUG {
	.name = "75468",
	.shape = dip16,
	.pins = {
		{ "1B", input_pin }, // 1
		{ "2B", input_pin }, // 2
		{ "3B", input_pin }, // 3
		{ "4B", input_pin }, // 4
		{ "5B", input_pin }, // 5
		{ "6B", input_pin }, // 6
		{ "7B", input_pin }, // 7
		{ "E", gnd }, // 8
		{ "COM", nc }, // 9
		{ "7C", output_pin }, // 10
		{ "6C", output_pin }, // 11
		{ "5C", output_pin }, // 12
		{ "4C", output_pin }, // 13
		{ "3C", output_pin }, // 14
		{ "2C", output_pin }, // 15
		{ "1C", output_pin }, // 16
	}
};

template<int IN> static CHIP_LOGIC( 75468 )
{
	pin[17 - IN] = pin[IN] ^ 1;
}

CHIP_DESC( 75468 ) =
{
	CHIP_START( 75468<1> )
		INPUT_PINS( 1 )
		OUTPUT_PIN( 16 )
		OUTPUT_DELAY_NS( 130.0, 20.0 ),

	CHIP_START( 75468<2> )
		INPUT_PINS( 2 )
		OUTPUT_PIN( 15 )
		OUTPUT_DELAY_NS( 130.0, 20.0 ),

	CHIP_START( 75468<3> )
		INPUT_PINS( 3 )
		OUTPUT_PIN( 14 )
		OUTPUT_DELAY_NS( 130.0, 20.0 ),

	CHIP_START( 75468<4> )
		INPUT_PINS( 4 )
		OUTPUT_PIN( 13 )
		OUTPUT_DELAY_NS( 130.0, 20.0 ),

	CHIP_START( 75468<5> )
		INPUT_PINS( 5 )
		OUTPUT_PIN( 12 )
		OUTPUT_DELAY_NS( 130.0, 20.0 ),

	CHIP_START( 75468<6> )
		INPUT_PINS( 6 )
		OUTPUT_PIN( 11 )
		OUTPUT_DELAY_NS( 130.0, 20.0 ),

	CHIP_START( 75468<7> )
		INPUT_PINS( 7 )
		OUTPUT_PIN( 10 )
		OUTPUT_DELAY_NS( 130.0, 20.0 ),

	CHIP_DESC_END_DEBUG
};
