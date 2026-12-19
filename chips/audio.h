#ifndef AUDIO_H
#define AUDIO_H

#include <cmath>
#include "../chip_desc.h"
#include "../audio_desc.h"
#include "../cirque.h"
#include "../settings.h"

struct SDL_AudioStream;


class Audio
{
public:
    const AudioDesc* desc;
    const Settings::Audio* settings;

    Audio();
    ~Audio();
    void audio_init(Circuit* circuit);
    void toggle_mute();
    // Plays the sound faster or slower, if the emulation is synchronized to the display.
    // This also keeps the delay constant, call it regularly
    void set_speed(double speed);
    static inline std::vector<int16_t>* recording = nullptr; // also put the samples here
    static void callback(void* userdata, uint8_t* str, int len);

    static CUSTOM_LOGIC( audio_input );
    static CUSTOM_LOGIC( audio_output );
    static CUSTOM_LOGIC( audio );

    enum AudioPins { OUTPUT_MONO = i13, OUTPUT_LEFT = i13, OUTPUT_RIGHT = i14 };

    double sample_time() { return sample_period; }
    double rc_charge_exponent(double rc) { return 1.0 - exp(-sample_time() / rc); }
    double rc_discharge_exponent(double rc) { return exp(-sample_time() / rc); }

    static double rc_charge_exponent(double dt, double rc) { return 1.0 - exp(-dt / rc); }
    static double rc_discharge_exponent(double dt, double rc) { return exp(-dt / rc); }
private:
    Circuit* circuit = nullptr; // the main one, the chip AUDIO may be in another stage of the pipeline
    std::vector<Chip*> audio_nodes;
    cirque<int16_t> audio_buffer;
    double gain;
    double average_buffered = 0; // samples
    double clock_error = 0;      // of the sound card
    double sample_period;
    SDL_AudioStream* audio_stream{};
};

extern CHIP_DESC( AUDIO );

#endif
