#ifndef CIRCUIT_H
#define CIRCUIT_H

#include <stdint.h>
#include <functional>
#include <vector>

#include "settings.h"
#include "game_config.h"

#include "chip.h"
#include "realtime.h"
#include "chips/video.h"
#include "chips/audio.h"
#include "chips/input.h"
#include "pipeline.h"

#include <xmmintrin.h>

#define MIN_QUEUE_SIZE 256 // Initial size of the event queue

struct CircuitDesc;
class LedDisplay;
class CircuitBuilder;

struct QueueEntry {
	uint64_t time;
	Chip* chip;

    QueueEntry(uint64_t t = 0, Chip* c = NULL) : time(t), chip(c) { }
};

struct DebugEvent {
    uint64_t time;
    uint32_t value, valid_mask;
};

struct DebugEvents {
    std::vector<DebugEvent> events;
    std::string chip;
    int pin{};
};

struct DebugTrace {
    std::string name;
    TraceType type;
    std::vector<DebugEvents> events;
};

struct DebugTraceCustomData {
	std::vector<DebugEvent>* bit_events;
	std::vector<DebugEvent>* bus_events;
	uint32_t bus_shift; // number of left-shift bits to write to bus
};

struct DebugChip {
    std::string name;
    const ChipDebug* debug; // pinout, NULL if unknown
    const ChipDesc* desc;
};

struct DebugConnection { // out -> in
	std::string outChip;
	uint8_t outPin;
	std::string inChip;
	uint8_t inPin;
};

struct DebugNet {
    std::string name;
    std::string chip;
    uint8_t pin;

    auto operator<=>(const DebugNet&) const = default;
};

// Connects an input to something else than in the netlist, for tests
struct ConnectionOverride { std::string chip; uint8_t pin; std::string source_chip; uint8_t source_pin; };

class Circuit
{
public:
	std::vector<Chip*> chips;
    uint64_t global_time;

    const Settings& settings;
    GameConfig game_config;
    Input& input;
    Video& video;
    Audio audio;
    RealTimeClock rtc;
   
    bool optimization_backoff = false; // see OPTIMIZATION_BACKOFF

    LedDisplay* led_display = nullptr; // drawn by Video

    std::vector<std::function<void()>> on_close; // called before the circuit is deleted, e.g. to save something

    int queue_size;
    std::vector<QueueEntry> queue;

    std::vector<std::unique_ptr<LazyGroup>> lazy_groups;

    std::vector<std::unique_ptr<DebugTrace>> debug_traces;
	std::vector<std::unique_ptr<DebugTraceCustomData>> debug_traces_custom_data;
    std::vector<DebugConnection> debug_connections;
	std::vector<DebugNet> debug_nets;
	std::vector<DebugChip> debug_chips;

    static inline std::vector<ConnectionOverride> connection_overrides;
    static inline bool game_traces = true; // false: with the debugger on, only trace extra_desc

	Circuit(const Settings& s, Input& i, Video& v, const CircuitDesc* desc, const CircuitDesc* extra_desc, bool enable_debugger, const char* name);
    ~Circuit();

	uint64_t queue_push(Chip* chip, uint64_t delay);
	void queue_cleanup();
	void run(int64_t time);
	bool run_event(uint64_t limit);

	static const double timescale;

private:
    // Later stages of the pipeline only use the event queue
    explicit Circuit(const Circuit& circuit);
    std::vector<std::unique_ptr<Circuit>> stages;
    std::unique_ptr<Pipeline> pipeline;

    friend class CircuitBuilder;
};

// Processes the next event if there is one before the limit
inline bool Circuit::run_event(uint64_t limit)
{
    if(queue_size == 0) return false;

    const QueueEntry* const q = &queue[queue_size - 1];
    if(q->time >= limit) return false;

    const QueueEntry event = *q;
    queue_size--;
    if(queue_size) _mm_prefetch((const char*)&q[-1].chip->inputs, _MM_HINT_T0);
    global_time = event.time;

    if(event.time == event.chip->pending_event)
        event.chip->update_output();
    return true;
}

#endif
