#include "../chip_desc.h"

/*
8216
4-bit bidirectional bus driver.

There are no bidirectional pins in the emulator: DB0-DB3 are outputs, and the bus is read through
the additional inputs 17-20, which must be connected to the other chip on the bus.
Disabled outputs are high, TTL inputs read that if nothing drives a line.

      +---+--+---+
  /CS |1  +--+ 16| VCC
  DO0 |2       15| /DIEN
  DB0 |3       14| DO3
  DI0 |4  8216 13| DB3
  DO1 |5       12| DI3
  DB1 |6       11| DO2
  DI1 |7       10| DB2
  GND |8        9| DI2
      +----------+
*/

CHIP_DEBUG {
	.name = "8216",
	.shape = dip16,
	.pins = {
		{ "/CS", input_pin }, // 1
		{ "DO0", output_pin }, // 2
		{ "DB0", output_pin }, // 3
		{ "DI0", input_pin }, // 4
		{ "DO1", output_pin }, // 5
		{ "DB1", output_pin }, // 6
		{ "DI1", input_pin }, // 7
		{ "GND", gnd }, // 8
		{ "DI2", input_pin }, // 9
		{ "DB2", output_pin }, // 10
		{ "DO2", output_pin }, // 11
		{ "DI3", input_pin }, // 12
		{ "DB3", output_pin }, // 13
		{ "DO3", output_pin }, // 14
		{ "/DIEN", input_pin }, // 15
		{ "Vcc", vcc }, // 16
	}
};

template<int DI, int DB> static CHIP_LOGIC( 8216_DB )
{
	pin[DB] = pin[1] || pin[15] || pin[DI];
}

template<int DB_IN, int DO> static CHIP_LOGIC( 8216_DO )
{
	pin[DO] = pin[1] || !pin[15] || pin[DB_IN];
}

#define SECTION_8216(DI, DB, DB_IN, DO) \
	CHIP_START( 8216_DB<DI, DB> ) \
		INPUT_PINS( 1, 15, DI ) \
		OUTPUT_PIN( DB ) \
		OUTPUT_DELAY_NS( 20.0, 20.0 ), \
	CHIP_START( 8216_DO<DB_IN, DO> ) \
		INPUT_PINS( 1, 15, DB_IN ) \
		OUTPUT_PIN( DO ) \
		OUTPUT_DELAY_NS( 15.0, 15.0 ),

CHIP_DESC( 8216 ) =
{
	SECTION_8216( 4, 3, 17, 2 )
	SECTION_8216( 7, 6, 18, 5 )
	SECTION_8216( 9, 10, 19, 11 )
	SECTION_8216( 12, 13, 20, 14 )

	CHIP_DESC_END_DEBUG
};
