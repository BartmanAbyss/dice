#include "../circuit.h"
#include "2111.h"

/*
2111
1024-Bit static MOS RAM (256x4) with common inputs and outputs

There are no bidirectional pins in the emulator: 11-14 are outputs, and the data to write comes from
the additional inputs 19-22, which must be connected to the other chip on the bus.
Disabled outputs are high, TTL inputs read that if nothing drives a line.

       +---+--+---+
    A3 |1  +--+ 18| VCC
    A2 |2       17| A4
    A1 |3       16| R//W
    A0 |4  2111 15| /CE2
    A5 |5       14| I/O4
    A6 |6       13| I/O3
    A7 |7       12| I/O2
   GND |8       11| I/O1
    OD |9       10| /CE1
       +----------+
*/

CHIP_DEBUG {
	.name = "2111",
	.shape = dip18,
	.pins = {
		{ "A3", input_pin }, // 1
		{ "A2", input_pin }, // 2
		{ "A1", input_pin }, // 3
		{ "A0", input_pin }, // 4
		{ "A5", input_pin }, // 5
		{ "A6", input_pin }, // 6
		{ "A7", input_pin }, // 7
		{ "GND", gnd }, // 8
		{ "OD", input_pin }, // 9
		{ "/CE1", input_pin }, // 10
		{ "I/O1", output_pin }, // 11
		{ "I/O2", output_pin }, // 12
		{ "I/O3", output_pin }, // 13
		{ "I/O4", output_pin }, // 14
		{ "/CE2", input_pin }, // 15
		{ "R//W", input_pin }, // 16
		{ "A4", input_pin }, // 17
		{ "Vcc", vcc }, // 18
	}
};

enum { ADDR_MASK = 0xff, CE_MASK = 0x300, OD_MASK = 0x400, RW_MASK = 0x800, D_MASK = 0x1000 };

template<int BIT> static CUSTOM_LOGIC( RAM_2111 )
{
	chip->state = PASSIVE;
	chip->inputs ^= mask;

	Ram2111Desc& ram = *(Ram2111Desc*)chip->custom_data;
	uint8_t& word = ram.data[chip->inputs & ADDR_MASK];

	int new_out = 1;
	if(!(chip->inputs & CE_MASK))
	{
		if(!(chip->inputs & RW_MASK))
		{
			word = (word & ~(1 << BIT)) | ((chip->inputs & D_MASK) ? 1 << BIT : 0);
			ram.last_write = chip->inputs & ADDR_MASK;
		}
		else if(!(chip->inputs & OD_MASK))
			new_out = (word >> BIT) & 1;
	}

	if(new_out != chip->output && chip->pending_event == 0)
		chip->pending_event = chip->circuit->queue_push(chip, chip->delay[chip->output]);
	else if(new_out == chip->output)
		chip->pending_event = 0; // cancel
}

#define SECTION_2111(BIT, D, Q) \
	CUSTOM_CHIP_START( &RAM_2111<BIT> ) \
		INPUT_PINS( 4, 3, 2, 1, 17, 5, 6, 7, /* ADDR */ \
		            10, 15, 9, 16, D ) /* /CE1, /CE2, OD, R//W */ \
		OUTPUT_PIN( Q ) \
		OUTPUT_DELAY_NS( 250.0, 250.0 ), // 2111A-2

CHIP_DESC( 2111 ) =
{
	SECTION_2111( 0, 19, 11 )
	SECTION_2111( 1, 20, 12 )
	SECTION_2111( 2, 21, 13 )
	SECTION_2111( 3, 22, 14 )

	CHIP_DESC_END_DEBUG
};
