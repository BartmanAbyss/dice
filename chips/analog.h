#ifndef ANALOG_H
#define ANALOG_H

#include "../chip_desc.h"

#include <memory>

class Chip;

/*
	Analog part of a sound board, described by a netlist:

		R name a b ohm              resistor
		C name a b farad [volt]     capacitor, and its voltage at the start
		D name anode cathode        silicon diode
		Q name c b e                NPN transistor used as a switch
		A name + - out low high     op-amp that works linearly, with the limits of its output
		X name + - out low high [start [delay]]
		                            op-amp used as a comparator or latch. start: 1 if its output is high at the start.
		                            delay: seconds until it goes low, otherwise calculated from its slew rate
		K name + - out              comparator with open collector (LM339)
		S name a b control          analog switch (4016), on if the control is above 6 V
		G name a b control          transistor used as a variable resistor, see VariableResistor
		M name in control out       electronic attenuator (MC3340)
		T name threshold control out discharge reset vcc     555 with connected trigger and threshold
		V node volt                 supply
		I node pin low high         output of a logic chip
		O node pin                  output of a logic chip with open collector
		N node low high             digital noise source (S2688, MM5837)
		H node pin low high         output to a logic chip, it changes at these levels (schmitt trigger)
		Y node                      audio output

	.sub name parameters... / .end defines a part of the circuit, "U name sub arguments..." inserts it. Its inner nodes get
	the name as prefix. Supplies are global, 0 is ground. * starts a comment. Pins are those of the chip ANALOG_BOARD.

	The outputs of op-amps are ideal voltage sources, so the circuit is divided there into many small blocks with only a few
	capacitors each. Comparators, diodes, transistors and op-amps at their limits only have two or three states. For each
	combination of them, a block is linear, and there is an exact solution for any step of time. It's calculated when it is
	needed for the first time. If one of them changes its state within a step, the step is divided there.
	Blocks where nothing happens anymore are skipped, and those behind a closed attenuator or switch.
*/
class AnalogBoard
{
public:
	static constexpr int SAMPLE_PIN = 30;   // has to be connected to pin i1 of AUDIO
	static constexpr int FIRST_OUTPUT = 41; // for H
	static constexpr int SOUND_PIN = 40;

	explicit AnalogBoard(const char* netlist);
	~AnalogBoard();

	static CUSTOM_LOGIC( update );
	template<int N> static CUSTOM_LOGIC( output );

	struct Impl;

private:
	const char* netlist;
	std::unique_ptr<Impl> impl;
};

extern CHIP_DESC( ANALOG_BOARD );

#endif
