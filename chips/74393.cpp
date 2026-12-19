#include "../chip_desc.h"

/*
74393
Dual 4-bit binary ripple counter

      +---+--+---+                 +---+--+---+
 1/CP |1  +--+ 14| VCC		 CLK a |1  +--+ 14| VCC
  1MR |2       13| 2/CP	   RESET a |2       13| CLOCK b
  1Q0 |3       12| 2MR		   Q1a |3       12| RESET b
  1Q1 |4 74393 11| 2Q0		   Q2a |4 74393 11| Q1b
  1Q2 |5       10| 2Q1		   Q3a |5       10| Q2b
  1Q3 |6        9| 2Q2		   Q4a |6        9| Q3b
  GND |7        8| 2Q3		   GND |7        8| Q4b
      +----------+			       +----------+
	    Nexperia			 	  National Semi

Nexperia: https://assets.nexperia.com/documents/data-sheet/74HC_HCT393.pdf
National Semi: https://www.onsemi.com/download/data-sheet/pdf/mc74hc393a-d.pdf
*/

CHIP_DEBUG {
	.name = "74393",
	.shape = dip14,
	.pins = {
		{ "1/CP", input_pin }, // 1
		{ "1MR", input_pin }, // 2
		{ "1Q0", output_pin }, // 3
		{ "1Q1", output_pin }, // 4
		{ "1Q2", output_pin }, // 5
		{ "1Q3", output_pin }, // 6
		{ "GND", gnd }, // 7
		{ "2Q3", output_pin }, // 8
		{ "2Q2", output_pin }, // 9
		{ "2Q1", output_pin }, // 10
		{ "2Q0", output_pin }, // 11
		{ "2MR", input_pin }, // 12
		{ "2/CP", input_pin }, // 13
		{ "Vcc", vcc }, // 14
	}
};

/* Typical delays from the TI datasheet (SDLS107, same for 74393 and 74LS393):
   clock->QA 12/13 ns, clock->QD 40/40 ns, clear->any Q 24 ns
   QB-QD: 9 ns per stage, so that the ripple adds up to clock->QD.
   The clear buffers add what's missing to the 24 ns.
 */

static CHIP_LOGIC( 74393_CLR1A ) { pin[i1] = pin[2]; }
static CHIP_LOGIC( 74393_CLR1B ) { pin[i2] = pin[2]; }
static CHIP_LOGIC( 74393_CLR2A ) { pin[i3] = pin[12]; }
static CHIP_LOGIC( 74393_CLR2B ) { pin[i4] = pin[12]; }

static CHIP_LOGIC( 74393A1 )
{
	if(pin[i1])
		pin[3] = 0;
	else if(NEG_EDGE_PIN(1))
		pin[3] = prev_pin[3] ^ 1;
	else
		pin[3] = prev_pin[3];
}

static CHIP_LOGIC( 74393B1 )
{
	if(pin[i2])
		pin[4] = 0;
	else if(NEG_EDGE_PIN(3))
		pin[4] = prev_pin[4] ^ 1;
	else
		pin[4] = prev_pin[4];
}

static CHIP_LOGIC( 74393C1 )
{
	if(pin[i2])
		pin[5] = 0;
	else if(NEG_EDGE_PIN(4))
		pin[5] = prev_pin[5] ^ 1;
	else
		pin[5] = prev_pin[5];
}

static CHIP_LOGIC( 74393D1 )
{
	if(pin[i2])
		pin[6] = 0;
	else if(NEG_EDGE_PIN(5))
		pin[6] = prev_pin[6] ^ 1;
	else
		pin[6] = prev_pin[6];
}

static CHIP_LOGIC(74393A2) {
	if(pin[i3])
		pin[11] = 0;
	else if(NEG_EDGE_PIN(13))
		pin[11] = prev_pin[11] ^ 1;
	else
		pin[11] = prev_pin[11];
}

static CHIP_LOGIC(74393B2) {
	if(pin[i4])
		pin[10] = 0;
	else if(NEG_EDGE_PIN(11))
		pin[10] = prev_pin[10] ^ 1;
	else
		pin[10] = prev_pin[10];
}

static CHIP_LOGIC(74393C2) {
	if(pin[i4])
		pin[9] = 0;
	else if(NEG_EDGE_PIN(10))
		pin[9] = prev_pin[9] ^ 1;
	else
		pin[9] = prev_pin[9];
}

static CHIP_LOGIC(74393D2) {
	if(pin[i4])
		pin[8] = 0;
	else if(NEG_EDGE_PIN(9))
		pin[8] = prev_pin[8] ^ 1;
	else
		pin[8] = prev_pin[8];
}


CHIP_DESC( 74393 ) =
{
	CHIP_START( 74393_CLR1A )
		INPUT_PINS( 2 )
		OUTPUT_PIN( i1 )
		OUTPUT_DELAY_NS( 11.0, 11.0 ),

	CHIP_START( 74393_CLR1B )
		INPUT_PINS( 2 )
		OUTPUT_PIN( i2 )
		OUTPUT_DELAY_NS( 15.0, 15.0 ),

	CHIP_START( 74393_CLR2A )
		INPUT_PINS( 12 )
		OUTPUT_PIN( i3 )
		OUTPUT_DELAY_NS( 11.0, 11.0 ),

	CHIP_START( 74393_CLR2B )
		INPUT_PINS( 12 )
		OUTPUT_PIN( i4 )
		OUTPUT_DELAY_NS( 15.0, 15.0 ),

	CHIP_START( 74393A1 )
		INPUT_PINS( 1, i1 )
		EVENT_PINS( 1 )
		OUTPUT_PIN( 3 )
		PREV_OUTPUT_PIN( 3 )
		OUTPUT_DELAY_NS( 12.0, 13.0 ),

	CHIP_START( 74393B1 )
		INPUT_PINS( 3, i2 )
		EVENT_PINS( 3 )
		OUTPUT_PIN( 4 )
		PREV_OUTPUT_PIN( 4 )
		OUTPUT_DELAY_NS( 9.0, 9.0 ),

	CHIP_START( 74393C1 )
		INPUT_PINS( 4, i2 )
		EVENT_PINS( 4 )
		OUTPUT_PIN( 5 )
		PREV_OUTPUT_PIN( 5 )
		OUTPUT_DELAY_NS( 9.0, 9.0 ),

	CHIP_START( 74393D1 )
		INPUT_PINS( 5, i2 )
		EVENT_PINS( 5 )
		OUTPUT_PIN( 6 )
		PREV_OUTPUT_PIN( 6 )
		OUTPUT_DELAY_NS( 9.0, 9.0 ),

	CHIP_START( 74393A2 )
		INPUT_PINS( 13, i3 )
		EVENT_PINS( 13 )
		OUTPUT_PIN( 11 )
		PREV_OUTPUT_PIN( 11 )
		OUTPUT_DELAY_NS( 12.0, 13.0 ),

	CHIP_START( 74393B2 )
		INPUT_PINS( 11, i4 )
		EVENT_PINS( 11 )
		OUTPUT_PIN( 10 )
		PREV_OUTPUT_PIN( 10 )
		OUTPUT_DELAY_NS( 9.0, 9.0 ),

	CHIP_START( 74393C2 )
		INPUT_PINS( 10, i4 )
		EVENT_PINS( 10 )
		OUTPUT_PIN( 9 )
		PREV_OUTPUT_PIN( 9 )
		OUTPUT_DELAY_NS( 9.0, 9.0 ),

	CHIP_START( 74393D2 )
		INPUT_PINS( 9, i4 )
		EVENT_PINS( 9 )
		OUTPUT_PIN( 8 )
		PREV_OUTPUT_PIN( 8 )
		OUTPUT_DELAY_NS( 9.0, 9.0 ),

	CHIP_DESC_END_DEBUG
};
