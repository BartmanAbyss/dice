#ifndef CHIP_H
#define CHIP_H

#include <memory>
#include <cstddef>
#include <stdint.h>
#include <vector>
#include <array>
#include <string>
#include "cirque.h"

// TODO: remove
#include <cstdio>

#ifdef _MSC_VER
#include <intrin.h>
static inline int __builtin_ctzll(uint64_t x) {
	if(x == 0) return 64;
	unsigned long index;
	_BitScanForward64(&index, x);
	return (int)index;
}
#endif

class Circuit;
struct LazyGroup;
struct ChipDesc;
class Chip;

enum ChipType : uint8_t { SIMPLE_CHIP = 0, BASIC_CHIP, CUSTOM_CHIP };

enum ChipState : uint8_t { ACTIVE = 0, PASSIVE, ASLEEP };

struct ChipLink
{
    Chip* chip;
    uint64_t mask;

    ChipLink(Chip* c = NULL, uint64_t m = 0) : chip(c), mask(m) {}
};

struct Cycle;

struct Event
{
    enum EventType { SUBCYCLE_MASK = 1 };
    
    uint64_t time;
    //union { int state; Cycle* sub_cycle; };
    union {
        //struct { uint32_t state; uint32_t type; };
        uint32_t state;
        Cycle* sub_cycle;
    };
    uint32_t type;

    //Event(uint64_t t = 0, int s = 0) : time(t), state(s) { }
    Event(uint64_t t = 0, uint32_t s = 0, int e = 0) : time(t), state(s), type(e) { }

    bool operator<(const Event& e) const { return time < e.time; }
};

template <unsigned N> class big_int
{
private:
    uint64_t bits[N];

public:
    big_int() : bits{{0}} { }

    class biterator
    {
    private:
        const uint64_t* bits;
        unsigned pos;
    
    public:  
        biterator(const uint64_t* b) : bits(b), pos(0) { }
        
        bool operator==(const biterator& b) const
        { return bits == b.bits && pos == b.pos; }

        bool operator!=(const biterator& b) const
        { return bits != b.bits || pos != b.pos; }

        bool has_bit()
        {
            if(pos == 64*N) return false;

            while(!(bits[pos >> 6] >> (pos & 63)))
            {
                pos = (pos & ~63) + 64;
                if(pos == 64*N) return false;
            }
            return true;
        }

        int next_bit() // DO NOT call if no bits are set
        {
            // not needed if has_bit always called first ??
            //while(!(bits[pos >> 6] >> (pos & 63))) pos = (pos & ~63) + 64;
            pos += __builtin_ctzll(bits[pos >> 6] >> (pos & 63)); // TODO: non-gcc version
            return pos;
        }
    };

    biterator begin() { return biterator(&bits[0]); }

    void operator|=(const big_int& a)
    { for(int i = 0; i < N; i++) bits[i] |= a.bits[i]; }

    void operator&=(const big_int& a)
    { for(int i = 0; i < N; i++) bits[i] &= a.bits[i]; }

    void operator^=(const big_int& a)
    { for(int i = 0; i < N; i++) bits[i] ^= a.bits[i]; }

};

struct SubcycleAllocator
{
    uint64_t* bits;
    int N;

    SubcycleAllocator(int SIZE) : N(SIZE >> 6)
    { 
        bits = new uint64_t[N]; 
        memset(bits, 0, sizeof(uint64_t)*N);
    }
    ~SubcycleAllocator() { delete[] bits; }

    int size() const { return N << 6; }
    bool full() const
    {
        uint64_t result = bits[0];
        for(int i = 1; i < N; i++) result &= bits[i];
        return ~result == 0;
    }
    void deallocate(const SubcycleAllocator& a)
    {
        for(int i = 0; i < N; i++) bits[i] &= ~a.bits[i];
    }
    int allocate() // Set a bit and return that bit also
    {
        for(int i = 0; i < N-1; i++)
            if(~bits[i]) 
            {
                int b = __builtin_ctzll(~bits[i]); // TODO: gcc alternative
                bits[i] |= (1ull << b);
                return 64*i + b;
            }

         int b = __builtin_ctzll(~bits[N-1]);
         bits[N-1] |= (1ull << b);
         return 64*(N-1) + b;
    }
    void operator |=(const SubcycleAllocator& a)
    {
        for(int i = 0; i < N; i++) bits[i] |= a.bits[i];
    }
    void clear()
    {
        for(int i = 0; i < N; i++) bits[i] = 0;
    }
    void set(int n)
    {
        bits[n >> 6] |= (1ull << (n & 63));
    }
};

struct Cycle
{
    Cycle* parent_cycle;
    //uint64_t allocated_sub_cycles; // or 128 bit?
    SubcycleAllocator allocated_sub_cycles;

    cirque<Event> output_events;
    //uint64_t output_event_type;
    cirque<Event>::index first_output_event;
    cirque<Event>::index current_output_event;
    
    uint64_t activation_time;
    uint64_t cycle_time;
    uint64_t cycle_duration;
    uint64_t end_time;
    uint64_t active_outputs;

    Cycle(int QUEUE_SIZE, int SUBCYCLE_SIZE) : parent_cycle(NULL), /*allocated_sub_cycles(0),*/ /*output_event_type(0),*/ activation_time(0), cycle_time(0), active_outputs(0), end_time(0), cycle_duration(0),
        output_events(QUEUE_SIZE), first_output_event(QUEUE_SIZE), current_output_event(QUEUE_SIZE), allocated_sub_cycles(SUBCYCLE_SIZE)
    { }
        
    uint64_t next_output_event_delay()
    {
        if(current_output_event == first_output_event)
            return output_events[first_output_event].time + cycle_time - output_events.back().time;
        else
            return output_events[current_output_event].time - output_events[current_output_event-1].time;
    }

    Cycle* next_output_cycle(uint64_t time) // time = time of next event?
    {
        // TODO: Make iterative?
        if(output_events[current_output_event].type) // Sub-cycle
        {
            Cycle* cycle = output_events[current_output_event].sub_cycle;
            
            current_output_event++;
            if(current_output_event == output_events.end()) current_output_event = first_output_event;
            
            //cycle->end_time = time + (cycle->end_time - cycle->activation_time);
            cycle->end_time = time + cycle->cycle_duration;
            if(cycle->end_time > end_time) // TODO: is this correct?
                cycle->end_time = end_time;
            cycle->activation_time = time;
            cycle->active_outputs = active_outputs;
            cycle->current_output_event = cycle->first_output_event;
            
            //printf("decend act:%lld end:%lld\n", cycle->activation_time, cycle->end_time);
                
            return cycle->next_output_cycle(time);
        }

        current_output_event++;
        if(current_output_event == output_events.end()) current_output_event = first_output_event;
        
        return this;
    }

    void print_output_events(int level = 0)
    {
        /*if(level == 0) printf("Print Output Events:%p\n", this);
        
        for(int i = 0; i < level*4; i++) printf(" ");
        printf("cycle:%p cycle_time:%lld act:%lld end:%lld\n", this, cycle_time, activation_time, end_time);

        for(cirque<Event>::index i = output_events.begin(); i != output_events.end(); i++)
        {
            for(int i = 0; i < level*4; i++) printf(" ");

            if(output_events[i].type) // Sub-cycle
            {
                printf("i:%d t:%lld, sub-cycle\n", int(i.getRawIndex()), output_events[i].time);
                output_events[i].sub_cycle->print_output_events(level+1);
            }
            else
                printf("i:%d t:%lld, state:%d\n", int(i.getRawIndex()), output_events[i].time, output_events[i].state);
        }*/
    }
};

typedef typename std::vector<ChipLink>::iterator LinkIterator;

#if 0
class debug_var
{
    uint64_t val;
public:
    debug_var(uint64_t v = 0) : val(v) { }
    void operator++(int) { val++; }
    void operator=(uint64_t x) { val = x; }
    operator uint64_t() const { return val; } 
};
#else
class debug_var
{
public:
    debug_var(uint64_t v = 0) { }
    void operator++(int) { }
    void operator=(uint64_t x) { }
    operator uint64_t() const { return 0; } 
};
#endif

/* 
class Chip
{
public:
    Circuit* circuit;
	
    uint32_t inputs;
    uint32_t output;

    uint64_t active_outputs;

    std::vector<ChipLink> output_links;
    std::vector<ChipLink> input_links;

    virtual void update_inputs(uint32_t mask) = 0;
	virtual void update_output() = 0;

    virtual void activate_inputs() = 0;
    virtual void deactivate_outputs() = 0;
    virtual void wake_up(uint32_t mask) = 0;
    uint64_t (Chip::*activation_check)(uint64_t min, uint64_t max);
    // void (Chip::*wake_up)(uint32_t mask); // ??????????

    static int next_bit(uint32_t x);
    static int next_bit64(uint64_t x);
};

class BasicChip : public Chip, public Cycle
{

}

class CustomChip : public Chip
{
    virtual void update_inputs(uint32_t mask) = 0;
}

*/

class Chip : public Cycle
{
public:
    // Everything that's needed to process an input event of a lazy chip is in this cache line,
    // there can be more than 50 million of them per second.
    alignas(64) int inputs;
    int output;

	union {
		uint64_t lut_data;
		uint32_t* lut;
        void (*custom_update)(Chip* chip, int mask);
	};

  	uint64_t pending_event;
	uint64_t delay[2];
    Circuit* circuit;

    LazyGroup* group = nullptr;     // Set if inputs are processed together with other lazy chips

	ChipType type;
    ChipState state;
    bool optimization_disabled;
    bool lazy = false;              // See set_lazy
    bool dormant = false;           // No one is listening, output is not up to date
    bool chained = false;           // Part of a chain, see push_lazy
    int8_t enable_pin = -1;         // Index of the input that can make others irrelevant
    int8_t enable_inactive = 0;     // Value of that input that does it
    int8_t group_index = 0;

    // This one is needed in addition when the output changes
    alignas(64) std::vector<ChipLink> output_links;
    Cycle* current_cycle;
    uint64_t last_output_event;
    Chip* chain_prev = nullptr;     // Neighbors in the chain, see push_lazy
    Chip* chain_next = nullptr;
    uint64_t delivered = 0;         // While update_output is running: mask of output links that were already processed
	int event_mask;
	int prev_output_mask;
    uint32_t disconnected = 0;      // Mask of inputs that are not up to date, see set_lazy
    uint32_t disabled_inputs = 0;   // Mask of inputs that don't matter if is_disabled
    uint32_t select_inputs = 0;     // Mask of inputs that often don't matter because of the others, see LAZY_EVALUATION_SELECT
    uint32_t fixed_inputs = 0;      // Mask of inputs that can't be disconnected
    std::vector<uint32_t> select_irrelevant; // Bit for each combination of inputs: select_inputs don't matter
    uint64_t unplugged = 0;         // Mask of output links that were disconnected by lazy chips

    // Input from a clock that never stops, see LAZY_EVALUATION_CLOCK
    struct ClockInput
    {
        int pin;
        bool locked = false;        // The times of all edges are known, and the input is disconnected for good
        int value = 0;              // Current value
        int num_edges = 0;          // Seen until now
        uint64_t edges[5] = {};     // Their times
        uint64_t duration[2] = {};  // How long the clock stays low and high
        uint64_t next_edge = 0;
        uint64_t cause = 0;         // Edge that causes our pending event, can be in the future. 0 if it is another input
        uint64_t postponed = 0;     // Time when the output changes if the next edge doesn't prevent it, see push_clocked
    };
    std::unique_ptr<ClockInput> clock;

    std::vector<ChipLink> input_links;

    void* custom_data;
    bool custom_initialized = false;

    // Back off from looking for cycles when that keeps failing, see update_inputs
    unsigned check_skip = 0, check_backoff = 0;

    // Begin new stuff

    cirque<Event> input_events;
    cirque<uint64_t> input_event_end_time;
    //cirque<uint64_t> next_check_time; 
    //std::vector<cirque<uint8_t, EVENT_QUEUE_SIZE/2>> input_event_table;
    std::vector<cirque<uint16_t>> input_event_table;
    cirque<uint16_t>::index first_input_table_pos;
    //std::unordered_map<int,cirque<uint8_t>> input_event_table;
    
    //std::vector<int> deactivation_table;
    //int deactive_inputs;

    //uint64_t input_event_type;
    cirque<Event>::index first_input_event;
    int first_input_mask;
    int active_inputs;

    uint64_t sleep_time;

    std::vector<Cycle*> sub_cycles;
    ~Chip()
    {
        for(Cycle* c : sub_cycles) if(c != NULL) delete c;
    }
    //std::vector<Cycle> sub_cycles;
    //Cycle sub_cycles[sizeof(allocated_sub_cycles) * 8]; // TODO: Make into vector and autosize to reduce memory usage
    std::vector<Cycle*> activation_cycles;

    std::vector<uint64_t> last_input_event; // Bitmask of cirque indexes where input was updated? or just time? (just time for now)

    bool visited;
    // End new stuff
	
	Chip(int QUEUE_SIZE, int SUBCYCLE_SIZE, Circuit* cir, const ChipDesc* desc, void* custom = NULL);
    void connect(Chip* chip, const ChipDesc* desc, uint8_t pin);
	void initialize();

    void update_inputs(uint32_t mask);
	void update_output();

    //virtual void custom_update(uint32_t mask) = 0;

    uint64_t activation_check(uint64_t min_time, uint64_t max_time);
    void activate_inputs();
    //void activate_outputs();
    void deactivate_outputs();
    void wake_up();
    int get_next_output(uint64_t time);

    static int next_bit(uint32_t x);
    static int next_bit64(uint64_t x);

    static void update_inputs_simple(Chip* chip, int mask);

    void set_lazy(uint32_t enable_inputs = 0, uint32_t select_inputs = 0);
    void set_clock_input(uint32_t input);
    void learn_clock();
    void update_clock();
    void follow_clock(bool with_chain = true);
    void push_clocked(uint64_t time);
    void update_inputs_clocked();
    uint32_t get_irrelevant_inputs() const;
    void update_inputs_lazy(int mask);
    void wake_lazy();
    void make_dormant();
    void push_lazy();
    void push_lazy(uint64_t cause, uint64_t limit);
    void split_chain();
    Chip* finish_chain();
    int evaluate() const { return evaluate(inputs); }
    int evaluate(int in) const { return (type == SIMPLE_CHIP ? lut_data >> in : lut[in >> 5] >> (in & 0x1f)) & 1; }
    uint32_t find_irrelevant_inputs(int pin, int value) const;
    bool is_disabled() const { return enable_pin >= 0 && ((inputs >> enable_pin) & 1) == enable_inactive; }
    bool has_same_enable(const Chip& c) const { return enable_pin == c.enable_pin && enable_inactive == c.enable_inactive; }
    void connect_inputs(uint32_t mask);
    void disconnect_inputs(uint32_t mask);

    double analog_output;

    //For debugging
    debug_var total_event_count;
    debug_var activation_count;
    debug_var loop_count[8];
    debug_var max_cycle_length;
    debug_var max_subcycle_length;
    
    double analog_input(int n) { return input_links[n].chip->analog_output; }

    void print_input_events()
    {
        /*printf("Print Input Events:%p\n", this);

        for(cirque<Event>::index i = input_events.begin(); i != input_events.end(); i++)
        {
            if(input_events[i].type) // Sub-cycle
            {
                printf("i:%d t:%lld end:%lld state:%d, sub-cycle\n", int(i.getRawIndex()), input_events[i].time, input_event_end_time[i], input_events[i].state);
            }
            else
                printf("i:%d t:%lld, state:%d\n", int(i.getRawIndex()), input_events[i].time, input_events[i].state);
        }*/
    }

#ifdef _DEBUG
    std::string name;
#endif
};

// Lazy chips with identical inputs (and enable pin, if any) but different outputs, like the bits of a PROM.
// Only the first one (the leader) is connected to the inputs, it looks up all outputs at once.
struct LazyGroup
{
    static constexpr int MAX_SIZE = 16;

    std::vector<Chip*> chips;
    std::vector<uint16_t> lut;  // Outputs of all chips for each combination of inputs
    uint16_t target = 0;        // Value that each output has, or will have after its pending event
    uint16_t awake = 0;         // Chips that are not dormant

    LazyGroup(const std::vector<Chip*>& c);

    Chip* leader() const { return chips.front(); }
    void start();               // Call after all chips were initialized
    void update_inputs(int mask);
};

#endif
