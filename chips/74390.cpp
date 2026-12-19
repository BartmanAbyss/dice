#include "../chip_desc.h"

/*
74390
Dual 4-bit decade ripple counter, each with separate /2 and /5 sections.

       +---+--+---+
/1CLKA |1  +--+ 16| VCC
  1RST |2       15| /2CLKA
   1QA |3       14| 2RST
/1CLKB |4   74  13| 2QA
   1QB |5  390  12| /2CLKB
   1QC |6       11| 2QB
   1QD |7       10| 2QC
   GND |8        9| 2QD
       +----------+
*/

CHIP_DEBUG {
	.name = "74390",
	.shape = dip16,
	.pins = {
		{ "/1CLKA", input_pin }, // 1
		{ "1RST", input_pin }, // 2
		{ "1QA", output_pin }, // 3
		{ "/1CLKB", input_pin }, // 4
		{ "1QB", output_pin }, // 5
		{ "1QC", output_pin }, // 6
		{ "1QD", output_pin }, // 7
		{ "GND", gnd }, // 8
		{ "2QD", output_pin }, // 9
		{ "2QC", output_pin }, // 10
		{ "2QB", output_pin }, // 11
		{ "/2CLKB", input_pin }, // 12
		{ "2QA", output_pin }, // 13
		{ "2RST", input_pin }, // 14
		{ "/2CLKA", input_pin }, // 15
		{ "Vcc", vcc }, // 16
	}
};

// Same as in 7490
template<int RST, int CLKA, int QA> static CHIP_LOGIC( 74390_A )
{
	if(pin[RST])
		pin[QA] = 0;
	else if(NEG_EDGE_PIN(CLKA))
		pin[QA] = prev_pin[QA] ^ 1;
	else
		pin[QA] = prev_pin[QA];
}

template<int RST, int CLKB, int QB, int QD> static CHIP_LOGIC( 74390_B )
{
	if(pin[RST])
		pin[QB] = 0;
	else if(NEG_EDGE_PIN(CLKB))
		pin[QB] = pin[QD] ? 0 : prev_pin[QB] ^ 1;
	else
		pin[QB] = prev_pin[QB];
}

template<int RST, int QB, int QC> static CHIP_LOGIC( 74390_C )
{
	if(pin[RST])
		pin[QC] = 0;
	else if(NEG_EDGE_PIN(QB))
		pin[QC] = prev_pin[QC] ^ 1;
	else
		pin[QC] = prev_pin[QC];
}

template<int RST, int CLKB, int QB, int QC, int QD> static CHIP_LOGIC( 74390_D )
{
	if(pin[RST])
		pin[QD] = 0;
	else if(NEG_EDGE_PIN(CLKB))
		pin[QD] = !prev_pin[QD] && pin[QB] && pin[QC];
	else
		pin[QD] = prev_pin[QD];
}

#define SECTION_74390(RST, CLKA, CLKB, QA, QB, QC, QD) \
	CHIP_START( 74390_A<RST, CLKA, QA> ) \
		INPUT_PINS( RST, CLKA ) \
		EVENT_PINS( CLKA ) \
		OUTPUT_PIN( QA ) \
		PREV_OUTPUT_PIN( QA ) \
		OUTPUT_DELAY_NS( 12.0, 13.0 ), \
	CHIP_START( 74390_B<RST, CLKB, QB, QD> ) \
		INPUT_PINS( RST, CLKB, QD ) \
		EVENT_PINS( CLKB ) \
		OUTPUT_PIN( QB ) \
		PREV_OUTPUT_PIN( QB ) \
		OUTPUT_DELAY_NS( 13.0, 14.0 ), \
	CHIP_START( 74390_C<RST, QB, QC> ) \
		INPUT_PINS( RST, QB ) \
		EVENT_PINS( QB ) \
		OUTPUT_PIN( QC ) \
		PREV_OUTPUT_PIN( QC ) \
		OUTPUT_DELAY_NS( 11.0, 12.0 ), \
	CHIP_START( 74390_D<RST, CLKB, QB, QC, QD> ) \
		INPUT_PINS( RST, CLKB, QB, QC ) \
		EVENT_PINS( CLKB ) \
		OUTPUT_PIN( QD ) \
		PREV_OUTPUT_PIN( QD ) \
		OUTPUT_DELAY_NS( 21.0, 21.0 ), // after QB and QC, like in 7490

CHIP_DESC( 74390 ) =
{
	SECTION_74390( 2, 1, 4, 3, 5, 6, 7 )
	SECTION_74390( 14, 15, 12, 13, 11, 10, 9 )

	CHIP_DESC_END_DEBUG
};
