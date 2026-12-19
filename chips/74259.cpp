#include "../chip_desc.h"

/*
74259
8-bit addressable latch. With /CLR low it is a 1-of-8 decoder/demultiplexer.

     +---+--+---+             +------+----+-----------+-----------+
  A0 |1  +--+ 16| VCC         | /CLR | /E | addressed | others    |
  A1 |2       15| /CLR        +======+====+===========+===========+
  A2 |3       14| /E          |  1   | 0  |     D     | unchanged |
  Q0 |4   74  13| D           |  1   | 1  | unchanged | unchanged |
  Q1 |5  259  12| Q7          |  0   | 0  |     D     |     0     |
  Q2 |6       11| Q6          |  0   | 1  |     0     |     0     |
  Q3 |7       10| Q5          +------+----+-----------+-----------+
 GND |8        9| Q4
     +----------+
*/

CHIP_DEBUG {
	.name = "74259",
	.shape = dip16,
	.pins = {
		{ "A0", input_pin }, // 1
		{ "A1", input_pin }, // 2
		{ "A2", input_pin }, // 3
		{ "Q0", output_pin }, // 4
		{ "Q1", output_pin }, // 5
		{ "Q2", output_pin }, // 6
		{ "Q3", output_pin }, // 7
		{ "GND", gnd }, // 8
		{ "Q4", output_pin }, // 9
		{ "Q5", output_pin }, // 10
		{ "Q6", output_pin }, // 11
		{ "Q7", output_pin }, // 12
		{ "D", input_pin }, // 13
		{ "/E", input_pin }, // 14
		{ "/CLR", input_pin }, // 15
		{ "Vcc", vcc }, // 16
	}
};

template<int N> static CHIP_LOGIC( 74259 )
{
	static constexpr int OUT = N < 4 ? 4 + N : 5 + N;
	const int address = pin[1] + 2*pin[2] + 4*pin[3];

	if(!pin[14] && address == N)
		pin[OUT] = pin[13];
	else if(!pin[15])
		pin[OUT] = 0;
	else
		pin[OUT] = prev_pin[OUT];
}

CHIP_DESC( 74259 ) =
{
	CHIP_START( 74259<0> )
		INPUT_PINS( 1, 2, 3, 13, 14, 15 )
		OUTPUT_PIN( 4 )
		PREV_OUTPUT_PIN( 4 )
		OUTPUT_DELAY_NS( 17.0, 13.0 ),

	CHIP_START( 74259<1> )
		INPUT_PINS( 1, 2, 3, 13, 14, 15 )
		OUTPUT_PIN( 5 )
		PREV_OUTPUT_PIN( 5 )
		OUTPUT_DELAY_NS( 17.0, 13.0 ),

	CHIP_START( 74259<2> )
		INPUT_PINS( 1, 2, 3, 13, 14, 15 )
		OUTPUT_PIN( 6 )
		PREV_OUTPUT_PIN( 6 )
		OUTPUT_DELAY_NS( 17.0, 13.0 ),

	CHIP_START( 74259<3> )
		INPUT_PINS( 1, 2, 3, 13, 14, 15 )
		OUTPUT_PIN( 7 )
		PREV_OUTPUT_PIN( 7 )
		OUTPUT_DELAY_NS( 17.0, 13.0 ),

	CHIP_START( 74259<4> )
		INPUT_PINS( 1, 2, 3, 13, 14, 15 )
		OUTPUT_PIN( 9 )
		PREV_OUTPUT_PIN( 9 )
		OUTPUT_DELAY_NS( 17.0, 13.0 ),

	CHIP_START( 74259<5> )
		INPUT_PINS( 1, 2, 3, 13, 14, 15 )
		OUTPUT_PIN( 10 )
		PREV_OUTPUT_PIN( 10 )
		OUTPUT_DELAY_NS( 17.0, 13.0 ),

	CHIP_START( 74259<6> )
		INPUT_PINS( 1, 2, 3, 13, 14, 15 )
		OUTPUT_PIN( 11 )
		PREV_OUTPUT_PIN( 11 )
		OUTPUT_DELAY_NS( 17.0, 13.0 ),

	CHIP_START( 74259<7> )
		INPUT_PINS( 1, 2, 3, 13, 14, 15 )
		OUTPUT_PIN( 12 )
		PREV_OUTPUT_PIN( 12 )
		OUTPUT_DELAY_NS( 17.0, 13.0 ),

	CHIP_DESC_END_DEBUG
};
