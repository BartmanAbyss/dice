#include "../circuit.h"
#include "8225.h"

/*
Signetics 8225 (aka TI 7489)
64-Bit Bipolar RAM (16x4)

       +--------+
    A0 |1     16| VCC
   /CE |2     15| A1
   /WE |3     14| A2
    D0 |4  82 13| A3
   /Q0 |5  25 12| D3
    D1 |6     11| /Q3
   /Q1 |7     10| D2
   GND |8      9| /Q2
       +--------+
*/

CHIP_DEBUG {
	.name = "8225",
	.shape = dip16,
	.pins = {
		{ "A0", input_pin }, // 1
		{ "/CE", input_pin }, // 2
		{ "/WE", input_pin }, // 3
		{ "D0", input_pin }, // 4
		{ "/Q0", output_pin }, // 5
		{ "D1", input_pin }, // 6
		{ "/Q1", output_pin }, // 7
		{ "GND", gnd }, // 8
		{ "/Q2", output_pin }, // 9
		{ "D2", input_pin }, // 10
		{ "/Q3", output_pin }, // 11
		{ "D3", input_pin }, // 12
		{ "A3", input_pin }, // 13
		{ "A2", input_pin }, // 14
		{ "A1", input_pin }, // 15
		{ "Vcc", vcc }, // 16
	}
};

// TODO: Optimize

enum { ADDR_MASK = 0xf, CE_MASK = 0x10, WE_MASK = 0x20, D_SHIFT = 6 }; 

template<int BIT> CUSTOM_LOGIC( RAM_8225 )
{
    N8225Desc& data = *(N8225Desc*)chip->custom_data;
    
    chip->state = PASSIVE;
    chip->inputs ^= mask;

    int addr = chip->inputs & ADDR_MASK;
    int new_out = 0;

    if((chip->inputs & CE_MASK) == 0)
    {
        if((chip->inputs & WE_MASK) == 0) // write enabled
        {
            data[addr][BIT] = (chip->inputs >> D_SHIFT) & 1;
            new_out = ~data[addr][BIT] & 1;
            //printf("write addr:%d data:%d t:%lld inputs:%d\n", addr, data[addr][BIT], chip->circuit->global_time, chip->inputs);
        }
        else // read mode
        {
            new_out = ~data[addr][BIT] & 1;
            //printf("read addr:%d data:%d t:%lld inputs:%d\n", addr, data[addr][BIT], chip->circuit->global_time, chip->inputs);
        }
    }
    else
        new_out = 1;

    if(new_out != chip->output && chip->pending_event == 0)
    {
        // Schedule event
        chip->pending_event = chip->circuit->queue_push(chip, chip->delay[chip->output]);
    }
    else if(chip->pending_event && new_out == chip->output)
    {
        // Cancel event
        chip->pending_event = 0;
    }
}

CHIP_DESC( 8225 ) = 
{
	CUSTOM_CHIP_START( &RAM_8225<0> )
        INPUT_PINS( /* ADDR: */ 1, 15, 14, 13, /* /CE, /WE, D: */ 2, 3, 4 )
	    OUTPUT_PIN( 5 )
	    OUTPUT_DELAY_NS( 30.0, 35.0 ),

	CUSTOM_CHIP_START( &RAM_8225<1> )
        INPUT_PINS( /* ADDR: */ 1, 15, 14, 13, /* /CE, /WE, D: */ 2, 3, 6 )
	    OUTPUT_PIN( 7 )
	    OUTPUT_DELAY_NS( 30.0, 35.0 ),

	CUSTOM_CHIP_START( &RAM_8225<2> )
        INPUT_PINS( /* ADDR: */ 1, 15, 14, 13, /* /CE, /WE, D: */ 2, 3, 10 )
	    OUTPUT_PIN( 9 )
	    OUTPUT_DELAY_NS( 30.0, 35.0 ),

	CUSTOM_CHIP_START( &RAM_8225<3> )
        INPUT_PINS( /* ADDR: */ 1, 15, 14, 13, /* /CE, /WE, D: */ 2, 3, 12 )
	    OUTPUT_PIN( 11 )
	    OUTPUT_DELAY_NS( 30.0, 35.0 ),

   	CHIP_DESC_END_DEBUG
};

