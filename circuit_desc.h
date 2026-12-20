#ifndef CIRCUITDESC_H
#define CIRCUITDESC_H

#include <algorithm>
#include <span>
#include <type_traits>
#include "chip_desc.h"
#include "chip_list.h"
#include "video_desc.h"
#include "audio_desc.h"
#include "input_desc.h"

enum CircuitDescType : uint8_t
{
    CHIP_INST = 0,
    CONNECTION,
    NET_LISTING,
    VIDEO_INST,
    AUDIO_INST,
    INPUT_INST,
    OPTIMIZATION_HINT,
    SUB_CIRCUIT,
    TRACE_,
    PIPELINE_INFO
};

struct RomDesc;

struct ChipInstance
{
    const char* name;
    const ChipDesc* chip;
	uintptr_t custom_data;
    const RomDesc* rom; // same as custom_data, if it is one
};

struct ConnectionDesc
{
    const char* name1;
    const char* name2;
    uint8_t pin1;
	uint8_t pin2;
};

struct OptimizationHintDesc
{
    const char* chip;
    int queue_size;
    int subcycle_size;
};

struct PipelineDesc
{
    const char* chip;
    int pin; // 0: whole chip
    int stage;
    bool copy;
};

struct NetDesc
{
    const char* name;
    const char* chip;
    uint8_t pin;
};

class CircuitDesc;
struct SubcircuitDesc
{
    const char* prefix;
    const CircuitDesc* (*desc)();
};

enum TraceType : uint8_t {
    TRACE_NORMAL
};

struct TraceElem {
    const char* chip;
    uint8_t pin;
};

struct TraceDesc {
    const char* name;
    TraceType type;
    uint8_t elem_count;
    TraceElem elems[32];
};

struct NetTag {};
struct PipelineTag {};

struct CircuitEntry
{
    union U
    {
		ChipInstance instance;
    	ConnectionDesc connection;
        NetDesc net;
        const VideoDesc* video;
        const AudioDesc* audio;
        const InputDesc* input;
        const SubcircuitDesc sub_circuit;
        OptimizationHintDesc hint;
        TraceDesc trace;
        PipelineDesc pipeline;

        constexpr U(const char* n, const ChipDesc* c, uintptr_t d) : instance({n, c, d}) { }
        constexpr U(const char* n1, uint8_t p1, const char* n2, uint8_t p2) : connection({n1, n2, p1, p2}) { }
        constexpr U(const char* n, const char* c, uint8_t p) : net({n, c, p}) { }
        constexpr U(const VideoDesc* v) : video(v) { }
        constexpr U(const AudioDesc* a) : audio(a) { }
        constexpr U(const InputDesc* i) : input(i) { }
        constexpr U(const char* c, int q, int s) : hint({c, q, s}) { }
        constexpr U(const PipelineTag&, const char* c, int p, int s, bool copy) : pipeline({c, p, s, copy}) { }
        constexpr U(const char* n, const CircuitDesc* (*s)()) : sub_circuit({n, s}) { }
		constexpr U(const char* n, TraceType t, std::initializer_list<TraceElem> e) : trace(n, t, e.size()) { std::copy_n(e.begin(), e.size(), trace.elems); }
	} u;
    CircuitDescType type;

    constexpr CircuitEntry(const char* n, const ChipDesc* c) : type(CHIP_INST), u(n, c, 0) { }
    template<typename T> constexpr CircuitEntry(const char* n, const ChipDesc* c, T* d) : type(CHIP_INST), u(n, c, (uintptr_t)d)
    {
        if constexpr(std::is_same_v<std::remove_cv_t<T>, RomDesc>) u.instance.rom = d;
    }
    constexpr CircuitEntry(const char* n, const ChipDesc* c, uintptr_t d) : type(CHIP_INST), u(n, c, d) { }
	constexpr CircuitEntry(const char* n1, uint8_t p1, const char* n2, uint8_t p2) : type(CONNECTION), u(n1, p1, n2, p2) { }
	constexpr CircuitEntry(const char* n1, const char* n2, uint8_t p2) : type(CONNECTION), u(n1, 0, n2, p2) {}
	constexpr CircuitEntry(const char* n1, uint8_t p1, const char* n2) : type(CONNECTION), u(n1, p1, n2, 0) {}
    constexpr CircuitEntry(const NetTag&, const char* n, const char* c, uint8_t p) : type(NET_LISTING), u(n, c, p) { }
    constexpr CircuitEntry(const char* c, int q, int s) : type(OPTIMIZATION_HINT), u(c, q, s) { }
    constexpr CircuitEntry(const PipelineTag& t, const char* c, int p, int s, bool copy) : type(PIPELINE_INFO), u(t, c, p, s, copy) { }
    constexpr CircuitEntry(const char* n, const CircuitDesc* (*s)()) : type(SUB_CIRCUIT), u(n, s) { }
	constexpr CircuitEntry(const char* n, TraceType t, std::initializer_list<TraceElem> e) : type(TRACE_), u(n, t, e) {}
    constexpr CircuitEntry(const VideoDesc* v) : type(VIDEO_INST), u(v) { }
    constexpr CircuitEntry(const AudioDesc* a) : type(AUDIO_INST), u(a) { }
    constexpr CircuitEntry(const InputDesc* i) : type(INPUT_INST), u(i) { }
};

struct CircuitDesc
{
    const VideoDesc* video;
    const AudioDesc* audio;
    const InputDesc* input;
    
    const CircuitEntry* begin;
    const CircuitEntry* end;

    template<typename T> static CircuitDescType GetType();

    template<typename T> struct Set
    {
        struct SetIterator
        { 
            const CircuitEntry* c;
            const CircuitEntry* end;
            //CircuitDescType type;
            
            SetIterator(const CircuitEntry* C, const CircuitEntry* E) : c(C), end(E) { while(c != end && c->type != GetType<T>()) c++; }
            void operator++() { do { c++; } while(c != end && c->type != GetType<T>()); }
            bool operator!=(const SetIterator& s) { return c != s.c; }
            bool operator!=(const CircuitEntry* e) { return c != e; }
            const T& operator*() { return (const T&)c->u; }
        };
        
        const CircuitEntry* _begin;
        const CircuitEntry* _end;

        const SetIterator begin() const { return SetIterator(_begin, _end); }
        const SetIterator end() const { return SetIterator(_end, _end); }

        constexpr Set(const CircuitEntry* b, const CircuitEntry* e) : _begin(b), _end(e) { }
    };

    CircuitDesc(std::span<CircuitEntry> b) : begin(b.data()), end(b.data() + b.size()) {
		Set<VideoDesc*>::SetIterator v(begin, end);
		Set<AudioDesc*>::SetIterator a(begin, end);
		Set<InputDesc*>::SetIterator i(begin, end);

		video = (v != end) ? *v : nullptr;
		audio = (a != end) ? *a : nullptr;
		input = (i != end) ? *i : nullptr;
    }

    const Set<ChipInstance> get_chips() const { return Set<ChipInstance>(begin, end); }
    const Set<ConnectionDesc> get_connections() const { return Set<ConnectionDesc>(begin, end); }
    const Set<OptimizationHintDesc> get_hints() const { return Set<OptimizationHintDesc>(begin, end); }
    const Set<SubcircuitDesc> get_sub_circuits() const { return Set<SubcircuitDesc>(begin, end); }
	const Set<TraceDesc> get_traces() const { return Set<TraceDesc>(begin, end); }
    const Set<PipelineDesc> get_pipeline() const { return Set<PipelineDesc>(begin, end); }
	const Set<NetDesc> get_nets() const { return Set<NetDesc>(begin, end); }
};

template<> inline CircuitDescType CircuitDesc::GetType<ChipInstance>() { return CHIP_INST; }
template<> inline CircuitDescType CircuitDesc::GetType<ConnectionDesc>() { return CONNECTION; }
template<> inline CircuitDescType CircuitDesc::GetType<NetDesc>() { return NET_LISTING; }
template<> inline CircuitDescType CircuitDesc::GetType<VideoDesc*>() { return VIDEO_INST; }
template<> inline CircuitDescType CircuitDesc::GetType<AudioDesc*>() { return AUDIO_INST; }
template<> inline CircuitDescType CircuitDesc::GetType<InputDesc*>() { return INPUT_INST; }
template<> inline CircuitDescType CircuitDesc::GetType<OptimizationHintDesc>() { return OPTIMIZATION_HINT; }
template<> inline CircuitDescType CircuitDesc::GetType<SubcircuitDesc>() { return SUB_CIRCUIT; }
template<> inline CircuitDescType CircuitDesc::GetType<TraceDesc>() { return TRACE_; }
template<> inline CircuitDescType CircuitDesc::GetType<PipelineDesc>() { return PIPELINE_INFO; }

constexpr int LAZY_CLOCK_FLAG = 1 << 30; // not a pin
template<typename... T> constexpr int lazy_enable_pins(T... pins) { return ((1 << pins) | ...); }

#define VCC "_VCC", 1
#define GND "_GND", 1

#define CIRCUIT_LAYOUT( name ) const CircuitDesc* circuit_##name() { static /*constexpr*/ CircuitEntry netlist[] = {
#define CIRCUIT_LAYOUT_END }; static CircuitDesc desc(netlist); return &desc; }

#define EXTERN_CIRCUIT_LAYOUT( name ) extern const CircuitDesc* circuit_##name();

#define CHIP( name, desc, ... )     CircuitEntry(name, chip_##desc, ##__VA_ARGS__),
#define CONNECTION( ... )     CircuitEntry(__VA_ARGS__),
#define SUB_CIRCUIT( name, desc ) CircuitEntry(name, &circuit_##desc),
#define TRACE( ... )     CircuitEntry(__VA_ARGS__),
#define NET( ... )        CircuitEntry(NetTag{}, __VA_ARGS__),
#define VIDEO( name )             CircuitEntry(&video_##name),
#define AUDIO( name )             CircuitEntry(&audio_##name),
#define INPUT( name )             CircuitEntry(input_##name),

#define DISABLE_OPTIMIZATION(chip, pin) CircuitEntry("_DEOPTIMIZER", 1, chip, pin),
#define OPTIMIZATION_HINT(chip, e, s) CircuitEntry(chip, e, s),
#define LAZY_EVALUATION(chip) CircuitEntry(chip, 0, 0), // only for combinational chips, see Chip::set_lazy
// Same, but for gates where the given pin (or pins, one for each gate of the chip) is mostly at a level that
// forces a constant output, or at least makes some other inputs irrelevant (like a high input of a priority encoder).
// Those inputs are disconnected then, and everything that only feeds them sleeps.
#define LAZY_EVALUATION_ENABLE(chip, ...) CircuitEntry(chip, 0, lazy_enable_pins(__VA_ARGS__)),
// Same, but only for the gate with this output, if another gate of the chip must not be lazy
#define LAZY_EVALUATION_ENABLE_GATE(chip, output, ...) CircuitEntry(chip "," #output, 0, lazy_enable_pins(__VA_ARGS__)),
// Same, but for multiplexers where the select inputs change often, and the data inputs are often all the same.
// The select inputs are disconnected then.
#define LAZY_EVALUATION_SELECT(chip, ...) CircuitEntry(chip, 0, lazy_enable_pins(__VA_ARGS__) | 1),
// Same, but for gates with an input from a clock that never stops and always has the same period.
// The gate then calculates the edges of the clock on its own, and the clock is disconnected.
#define LAZY_EVALUATION_CLOCK(chip, pin) CircuitEntry(chip, 0, (1 << pin) | LAZY_CLOCK_FLAG),
// For the whole circuit: search less often for cycles where that keeps failing.
// Can be much faster or much slower, depending on the game.
#define OPTIMIZATION_BACKOFF CircuitEntry("*", 0, 0),
// Simulate a chip on another thread, see pipeline.h. All others are in stage 0.
// Signals can't go back to an earlier stage, so a gate whose output is needed there is moved to that one automatically.
#define PIPELINE_STAGE(chip, stage) CircuitEntry(PipelineTag{}, chip, 0, stage, false),
#define PIPELINE_STAGE_PIN(chip, pin, stage) CircuitEntry(PipelineTag{}, chip, pin, stage, false), // only the gate with this output
// Have an additional copy of a chip in this stage, for signals that change very often, like clocks
#define PIPELINE_COPY(chip, stage) CircuitEntry(PipelineTag{}, chip, 0, stage, true),

#define OHM( val ) double(val)
#define K_OHM( val ) (double(val)*1e3)
#define M_OHM( val ) (double(val)*1e6)

#define M_FARAD( val ) (double(val)*1e-3)
#define U_FARAD( val ) (double(val)*1e-6)
#define N_FARAD( val ) (double(val)*1e-9)
#define P_FARAD( val ) (double(val)*1e-12)

#define DELAY_MS( t ) (double(t)*1e-3)
#define DELAY_US( t ) (double(t)*1e-6)
#define DELAY_NS( t ) (double(t)*1e-9)
#define DELAY_PS( t ) (double(t)*1e-12)

#endif
