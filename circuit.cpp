#include "circuit.h"
#include "circuit_desc.h"
#include "log.h"

#include <map>
#include <string>
//#include <sstream>
//#include <cstdio>

#define DEBUG
#undef DEBUG

#define EVENT_QUEUE_SIZE 128
#define SUBCYCLE_SIZE 64

CHIP_DESC( _VCC ) = 
{
	CUSTOM_CHIP_START(NULL)
	OUTPUT_PIN(1)
};

CHIP_DESC( _GND ) = 
{
	CUSTOM_CHIP_START(NULL)
	OUTPUT_PIN(1)
};

// Option to disable optimizations
// on chips where they do not perform well
CUSTOM_LOGIC( deoptimize )
{
    for(ChipLink& cl : chip->output_links)
    {
#ifdef DEBUG
        log_print("Deoptimizing {}", cl.chip->name);
#endif
        cl.chip->optimization_disabled = true;
    }
}

CHIP_DESC( _DEOPTIMIZER ) = 
{
	CUSTOM_CHIP_START(deoptimize)
	OUTPUT_PIN(1)
};



CUSTOM_LOGIC(trace) {
    auto data = (DebugTraceCustomData*)chip->custom_data;
	
	chip->inputs ^= mask;

	if(data == nullptr) return;

	if(mask == 0) return;

	uint32_t value = (chip->inputs & 1) ? 1 : 0;
    data->bit_events->emplace_back(chip->circuit->global_time, value, 0);

    if(data->bus_events) {
        auto v = value << data->bus_shift;
        auto m = 1 << data->bus_shift;
        if(data->bus_events->empty()) {
            data->bus_events->emplace_back(chip->circuit->global_time, v, m);
        } else {
            auto& back = data->bus_events->back();
            if(back.time == chip->circuit->global_time)
                back.value = (back.value & ~m) | v, back.valid_mask |= m;
            else
                data->bus_events->emplace_back(chip->circuit->global_time, (back.value & ~m) | v, back.valid_mask | m);
        }
    }
}

CHIP_DESC(_TRACE) {
    CUSTOM_CHIP_START(trace)
    INPUT_PINS(1),

    CHIP_DESC_END
};


const double Circuit::timescale = 1.0e-12; // 1 ps

class CircuitBuilder
{
private:
    typedef std::pair<Chip*, const ChipDesc*> ChipDescPair;
	typedef std::pair<uint8_t, ChipDescPair> Connection;
    typedef std::multimap<std::string, ChipDescPair>::iterator ChipMapIterator;

    std::multimap<std::string, ChipDescPair> chip_map;
    std::vector<Connection> connection_list_out, connection_list_in;

    Circuit* circuit;
    std::vector<Chip*>& chips;
	int trace_count = 0;

    // Chips with identical inputs, see LazyGroup
    std::vector<std::vector<Chip*>> lazy_candidates;

    void createChip(const ChipDesc* chip_desc, std::string name, void* custom, int queue_size, int subcycle_size);
    bool findConnection(const std::string& name1, uint8_t pin1, const std::string& name2, uint8_t pin2);

public:
    CircuitBuilder(Circuit* cir, std::vector<Chip*>& ch) : circuit(cir), chips(ch) { }

    void createChips(std::string prefix, const CircuitDesc* desc);
    void createSpecialChips(const CircuitDesc* desc);

	void createNets(const CircuitDesc* desc);
    void createTraces(const CircuitDesc* desc);
    
    void findConnections(std::string prefix, const CircuitDesc* desc);
    void applyOverrides();

    std::map<std::string, OptimizationHintDesc> gate_hints; // "chip,pin" with the prefix of the board

    // Pipeline
    struct Copy { std::string name; int stage; };
    std::map<std::string, int> chip_stages;
    std::vector<Copy> copies;
    std::map<std::pair<Chip*, int>, ChipDescPair> chip_copies; // for a chip and a stage
    const int max_stages = Pipeline::max_stages();
    void createStages(std::string prefix, const CircuitDesc* desc);
    Circuit* getStage(int stage) const { return stage ? circuit->stages[stage - 1].get() : circuit; }
    int findStage(const Chip* chip) const;
    void pullBack();
    void connectCopies();
    void makeAllConnections();

    const std::string getOutputInfo(const Chip* chip)
    {
        for(auto x : chip_map)
            if(x.second.first == chip)
                return std::format("{}.{}", x.first, x.second.second->output_pin);

        return std::string("unknown");
    }

    const std::string getInputInfo(const Chip* chip, int num)
    {
        for(auto x : chip_map)
            if(x.second.first == chip)
				return std::format("{}.{}", x.first, x.second.second->input_pins[num]);

        return std::string("unknown");
    }

    std::vector<DebugChip> debug_chips;
	std::vector<DebugConnection> debug_connections;
	std::vector<DebugNet> debug_nets;
};


Circuit::Circuit(const Settings& s, Input& i, Video& v, const CircuitDesc* desc, const CircuitDesc* extra_desc, bool enable_debugger, const char* name) 
    : settings(s), game_config(desc, name), input(i), video(v), global_time(0), queue_size(0), queue(MIN_QUEUE_SIZE)
{
    CircuitBuilder converter(this, chips);

    converter.createNets(desc);
    for(const SubcircuitDesc& d : desc->get_sub_circuits())
        converter.createNets(d.desc());

    if(!enable_debugger) // it needs all chips to have the same time
    {
        converter.createStages("", desc);
        for(const SubcircuitDesc& d : desc->get_sub_circuits())
            converter.createStages(d.prefix, d.desc());
    }

    // Construct special chips
    converter.createSpecialChips(desc);

    // Find and construct all chips
    converter.createChips("", desc);

    for(const SubcircuitDesc& d : desc->get_sub_circuits())
        converter.createChips(d.prefix, d.desc());

    // Create list of connections
    converter.findConnections("", desc);

    for(const SubcircuitDesc& d : desc->get_sub_circuits())
        converter.findConnections(d.prefix, d.desc());

    converter.applyOverrides();
    converter.pullBack();
    converter.connectCopies();

    if(enable_debugger) {
        debug_connections = std::move(converter.debug_connections); // before createTraces
        if(game_traces)
            converter.createTraces(desc);
        if(extra_desc)
            converter.createTraces(extra_desc);
        debug_chips = std::move(converter.debug_chips);
    }

    // Make all connections
    converter.makeAllConnections();

    if(enable_debugger) {
        debug_nets = std::move(converter.debug_nets);
    }

    // Check for unconnected inputs, connect to GND
    for(int i = 2; i < chips.size(); i++)
        for(int j = 0; j < chips[i]->input_links.size(); j++)
            if(chips[i]->input_links[j].chip == NULL && (!chips[i]->group || chips[i] == chips[i]->group->leader()))
            {
                std::string name = converter.getInputInfo(chips[i], j);

                if(chips[i]->type != CUSTOM_CHIP)
                    log_print("WARNING: Unconnected input pin: {}, connecting to GND", name.c_str());
                
                chips[1]->output_links.push_back(ChipLink(chips[i], 1 << j));
                chips[i]->input_links[j] = ChipLink(chips[1], 0);
            }


    // Grab video descriptor
    if(desc->video != nullptr) video.desc = desc->video;
    else video.desc = &VideoDesc::DEFAULT;

    // Set up VCC & GND for analog
    chips[0]->analog_output = 5.0;
    chips[1]->analog_output = 0.0;

    // Grab audio descriptor
    if(desc->audio != nullptr) audio.desc = desc->audio;
    else audio.desc = nullptr;

    audio.audio_init(this);

    std::vector<Circuit*> all_stages = { this };
    for(const auto& stage : stages)
    {
        stage->optimization_backoff = optimization_backoff;
        all_stages.push_back(stage.get());
    }
    std::pair<Chip*, Chip*> wrong;
    if(!Pipeline::check(chips, all_stages, &wrong))
    {
        log_print("ERROR: {} -> {} goes to an earlier stage of the pipeline, using only one thread", converter.getOutputInfo(wrong.first), converter.getOutputInfo(wrong.second));
        for(Chip* chip : chips)
            chip->circuit = this;
        stages.clear();
    }

    // Run VCC
    chips[0]->output = 1;
    for(LinkIterator it = chips[0]->output_links.begin(); it != chips[0]->output_links.end(); ++it)
		it->chip->inputs |= it->mask;

	for(int i = 2; i < chips.size(); i++)
		chips[i]->initialize();

    for(auto& group : lazy_groups)
        group->start();

    if(!stages.empty())
    {
        std::vector<Chip*> new_chips;
        pipeline = std::make_unique<Pipeline>(all_stages, chips, new_chips);
        chips.insert(chips.end(), new_chips.begin(), new_chips.end());
    }

    // Later, this is done when the enable changes
    for(Chip* chip : chips)
        if(chip->lazy && (!chip->group || chip == chip->group->leader()))
            chip->disconnect_inputs(chip->get_irrelevant_inputs());
}

void CircuitBuilder::createChip(const ChipDesc* chip_desc, std::string name, void* custom, int chip_queue_size, int chip_subcycle_size)
{
    std::map<uint8_t, ChipDescPair> output_pin_map;
    int chip = chips.size();
    const ChipDesc* lazy_desc = nullptr;

    int chip_stage = 0;
    if(auto it = chip_stages.find(name); it != chip_stages.end()) chip_stage = it->second;

    for(const ChipDesc* d = chip_desc; !d->endOfDesc(); d++)
    {
        // This gate may be in a different stage of the pipeline
        int stage = chip_stage;
        if(auto it = chip_stages.find(std::format("{},{}", name, d->output_pin)); it != chip_stages.end()) stage = it->second;
        Circuit* const circuit = getStage(stage);

        // It may also have its own hint, see LAZY_EVALUATION_ENABLE_GATE
        int queue_size = chip_queue_size, subcycle_size = chip_subcycle_size;
        if(auto it = gate_hints.find(std::format("{},{}", name.substr(0, name.find('@')), d->output_pin)); it != gate_hints.end())
        {
            queue_size = it->second.queue_size;
            subcycle_size = it->second.subcycle_size;
        }

        if(queue_size != 0)
            chips.push_back(new Chip(queue_size, subcycle_size, circuit, d, custom));
        else if(d->isCombinational()) // LAZY_EVALUATION, doesn't need a history
        {
            chips.push_back(new Chip(1, 64, circuit, d, custom));

            // LAZY_EVALUATION_ENABLE, or with bit 0: LAZY_EVALUATION_SELECT, or with bit 30: LAZY_EVALUATION_CLOCK
            uint32_t enable_inputs = 0;
            for(int i = 0; d->input_pins[i]; i++)
                if((uint32_t(subcycle_size & ~LAZY_CLOCK_FLAG) >> d->input_pins[i]) & 1)
                    enable_inputs |= 1u << i;

            if(subcycle_size & 1)
                chips.back()->set_lazy(0, enable_inputs);
            else if(subcycle_size & LAZY_CLOCK_FLAG)
            {
                chips.back()->set_lazy();
                chips.back()->set_clock_input(enable_inputs);
            }
            else
                chips.back()->set_lazy(enable_inputs);

            if(chips.back()->select_inputs || chips.back()->clock)
                lazy_desc = nullptr; // can't be in a group, because it disconnects these inputs individually
            else
            {
                if(!lazy_desc || lazy_desc->input_pins != d->input_pins || lazy_candidates.back().size() == LazyGroup::MAX_SIZE
                    || !chips.back()->has_same_enable(*lazy_candidates.back().back()))
                    lazy_candidates.emplace_back();
                lazy_candidates.back().push_back(chips.back());
                lazy_desc = d;
            }
        }
        else
        {
            bool partly_lazy = false; // e.g. the buffers of VIDEO, or the trigger inputs of a 74123
            for(const ChipDesc* other = chip_desc; !other->endOfDesc(); other++)
                if(other->isCombinational()) partly_lazy = true;

            if(!partly_lazy)
                log_print("WARNING: Ignoring LAZY_EVALUATION for {}.{}, its output doesn't only depend on its inputs", name, d->output_pin);
            chips.push_back(new Chip(EVENT_QUEUE_SIZE, SUBCYCLE_SIZE, circuit, d, custom));
        }
#ifdef _DEBUG
        chips.back()->name = name;
#endif

        ChipDescPair cd(chips.back(), d);
        chip_map.insert(std::pair<std::string, ChipDescPair>(name, cd));

        if(d->output_pin) output_pin_map[d->output_pin] = cd;

        #ifdef DEBUG
        log_print("chip name:{} p:{}", name, chips.back());
        #endif
    }

    // Create list of internal connections
    for(const ChipDesc* d = chip_desc; !d->endOfDesc(); d++, chip++)
        for(int i = 0; d->input_pins[i]; i++)
            if(output_pin_map.count(d->input_pins[i]))
            {
                connection_list_out.push_back(*output_pin_map.find(d->input_pins[i]));
                connection_list_in.push_back(Connection(d->input_pins[i], ChipDescPair(chips[chip], d)));
            }

    const ChipDesc* end = chip_desc;
    while(!end->endOfDesc()) end++;
    debug_chips.push_back({ .name = name, .debug = end->debug, .desc = chip_desc });
}

void CircuitBuilder::createSpecialChips(const CircuitDesc* desc)
{
    // Construct special chips
    chips.push_back(new Chip(1, 64, circuit, chip__VCC));
    chip_map.insert( std::pair<std::string, ChipDescPair>("_VCC", ChipDescPair(chips.back(), chip__VCC)) );

    chips.push_back(new Chip(1, 64, circuit, chip__GND));
    chip_map.insert( std::pair<std::string, ChipDescPair>("_GND", ChipDescPair(chips.back(), chip__GND)) );

    chips.push_back(new Chip(1, 64, circuit, chip__DEOPTIMIZER));
    chip_map.insert( std::pair<std::string, ChipDescPair>("_DEOPTIMIZER", ChipDescPair(chips.back(), chip__DEOPTIMIZER)) );

    // Create Video & Audio chips
    int video_queue_size = 8;
    for(const OptimizationHintDesc& hint : desc->get_hints())
        if(hint.chip == std::string("VIDEO")) video_queue_size = hint.queue_size;
    const size_t first_video_chip = chips.size();
    createChip(chip_VIDEO, "VIDEO", &circuit->video, video_queue_size, 64);
    if(desc->video && desc->video->min_pulse > 0.0)
    {
        // All buffers get the same delay, so that the colors stay aligned with HBLANK. Not VBLANK, it has a much longer one
        size_t i = first_video_chip;
        for(const ChipDesc* d = chip_VIDEO; !d->endOfDesc(); d++, i++)
            if(d->output_pin && d->output_pin != Video::VBLANK_PIN + 10)
                chips[i]->delay[0] = chips[i]->delay[1] = uint64_t(desc->video->min_pulse / Circuit::timescale);
    }
    createChip(chip_AUDIO, "AUDIO", &circuit->audio, 8, 64);
}

void CircuitBuilder::createTraces(const CircuitDesc* desc) {
    for(const auto& trace : desc->get_traces()) {
        auto debug_trace = std::make_unique<DebugTrace>(trace.name, trace.type);
        if(trace.elem_count == 1) {
			debug_trace->events.resize(1);
			auto chip_name = std::format("_TRACE_{}", trace_count);
			if(trace.elems[0].pin == 0) {
                if(auto it = std::find_if(debug_nets.begin(), debug_nets.end(), [&](const auto& n) { return n.name == trace.elems[0].chip; }); it != debug_nets.end()) {
					debug_trace->events[0].chip = it->chip;
					debug_trace->events[0].pin = it->pin;
				} else {
					log_print("WARNING: unknown net {}", trace.elems[0].chip);
				}
            } else {
                debug_trace->events[0].chip = trace.elems[0].chip;
                debug_trace->events[0].pin = trace.elems[0].pin;
            }
			auto custom_data = std::make_unique<DebugTraceCustomData>(&debug_trace->events[0].events, nullptr, 0);
			createChip(chip__TRACE, chip_name, custom_data.get(), 1, 64);
            if(!findConnection(debug_trace->events[0].chip, debug_trace->events[0].pin, chip_name, 1))
                log_print("WARNING: can't find connection");
			circuit->debug_traces_custom_data.push_back(std::move(custom_data));
			trace_count++;
        } else {
            debug_trace->events.resize(1 + trace.elem_count);
            for(int i = 0; i < trace.elem_count; i++) {
                auto chip_name = std::format("_TRACE_{}", trace_count);
				if(trace.elems[i].pin == 0) {
					if(auto it = std::find_if(debug_nets.begin(), debug_nets.end(), [&](const auto& n) { return n.name == trace.elems[i].chip; }); it != debug_nets.end()) {
						debug_trace->events[1 + i].chip = it->chip;
						debug_trace->events[1 + i].pin = it->pin;
					} else {
						log_print("WARNING: unknown net {}", trace.elems[i].chip);
					}
				} else {
					debug_trace->events[1 + i].chip = trace.elems[i].chip;
					debug_trace->events[1 + i].pin = trace.elems[i].pin;
				}
                auto custom_data = std::make_unique<DebugTraceCustomData>(&debug_trace->events[1 + i].events, &debug_trace->events[0].events, trace.elem_count - 1 - i);
                createChip(chip__TRACE, chip_name, custom_data.get(), 1, 64);
                if(!findConnection(debug_trace->events[1 + i].chip, debug_trace->events[1 + i].pin, chip_name, 1))
					log_print("WARNING: can't find connection");
                circuit->debug_traces_custom_data.push_back(std::move(custom_data));
                trace_count++;
            }
        }
        circuit->debug_traces.push_back(std::move(debug_trace));
    }
}

void CircuitBuilder::createChips(std::string prefix, const CircuitDesc* desc)
{
    // Create map of simulator optimization hints
    std::map<std::string, OptimizationHintDesc> hint_list;
    for(const OptimizationHintDesc& hint : desc->get_hints())
    {
        if(hint.queue_size) log_print("Hinting {}", hint.chip);
        hint_list[hint.chip] = hint;
        if(strchr(hint.chip, ',')) gate_hints[prefix + hint.chip] = hint;
    }

    if(hint_list.count("*")) circuit->optimization_backoff = true;

    // Find and construct all chips
    //std::map<const ChipDesc*, Chip*> desc_map; // Doesn't work with custom chips, TODO: fix
    for(const ChipInstance& instance : desc->get_chips())
    {
        //std::map<const ChipDesc*, Chip*> desc_map;
        
        int queue_size = EVENT_QUEUE_SIZE;
        int subcycle_size = SUBCYCLE_SIZE;
        
        if(hint_list.find(instance.name) != hint_list.end())
        {
            queue_size = hint_list[instance.name].queue_size;
            subcycle_size = hint_list[instance.name].subcycle_size;
        }

        createChip(instance.chip, prefix + instance.name, (void*)instance.custom_data, queue_size, subcycle_size);

        for(const Copy& copy : copies)
            if(copy.name == prefix + instance.name)
            {
                // Its parts are in the same order
                size_t original = 0;
                while(chip_map.find(copy.name)->second.first != chips[original]) original++;
                const size_t first = chips.size();

                const std::string name = std::format("{}@{}", copy.name, copy.stage);
                chip_stages[name] = copy.stage;
                createChip(instance.chip, name, (void*)instance.custom_data, queue_size, subcycle_size);
                for(size_t i = first; i < chips.size(); i++)
                    chip_copies[{ chips[original + i - first], copy.stage }] = { chips[i], instance.chip + (i - first) };
            }
    }
}

void CircuitBuilder::createStages(std::string prefix, const CircuitDesc* desc)
{
    for(const PipelineDesc& p : desc->get_pipeline())
    {
        // Not enough processor cores: the last stages are done together
        const int stage = std::min(p.stage, max_stages - 1);
        if(stage == 0) continue;

        while(circuit->stages.size() < stage)
            circuit->stages.push_back(std::unique_ptr<Circuit>(new Circuit(*circuit)));

        const std::string name = prefix + p.chip;
        if(!p.copy)
            chip_stages[p.pin ? std::format("{},{}", name, p.pin) : name] = stage;
        else if(std::none_of(copies.begin(), copies.end(), [&](const Copy& c) { return c.name == name && c.stage == stage; }))
            copies.push_back({ name, stage });
    }
}

int CircuitBuilder::findStage(const Chip* chip) const
{
    for(int i = 0; i < circuit->stages.size(); i++)
        if(chip->circuit == circuit->stages[i].get()) return i + 1;
    return 0;
}

// If a chip in an earlier stage needs the output of a chip, that one must be in the earlier stage, too
void CircuitBuilder::pullBack()
{
    if(circuit->stages.empty()) return;

    int count = 0;
    for(bool changed = true; changed;)
    {
        changed = false;
        auto pull = [&](Chip* chip, int stage) {
            if(findStage(chip) <= stage) return;
            chip->circuit = getStage(stage);
            changed = true;
            count++;
        };

        for(size_t i = 0; i < connection_list_in.size(); i++)
            pull(connection_list_out[i].second.first, findStage(connection_list_in[i].second.first));

        // They are looked up together
        for(const auto& candidates : lazy_candidates)
            for(Chip* a : candidates)
                for(Chip* b : candidates)
                    pull(a, findStage(b));
    }
    log_print("Pipeline: {} gates are needed in an earlier stage", count);
}

// Connects the copies of chips to the same inputs, and the chips in the same or later stages to the copy instead of the original
void CircuitBuilder::connectCopies()
{
    if(chip_copies.empty()) return;

    const size_t count = connection_list_in.size();
    for(const auto& [key, copy] : chip_copies)
        for(size_t i = 0; i < count; i++)
        {
            Chip* const source = connection_list_out[i].second.first;
            if(connection_list_in[i].second.first != key.first) continue;

            // Connections inside of the copy already exist
            const bool exists = std::any_of(connection_list_in.begin(), connection_list_in.end(), [&](const Connection& c) {
                return c.second.first == copy.first && c.first == connection_list_in[i].first; });
            if(exists) continue;

            connection_list_out.push_back(connection_list_out[i]);
            connection_list_in.push_back(Connection(connection_list_in[i].first, copy));
        }

    for(size_t i = 0; i < connection_list_in.size(); i++)
    {
        auto& source = connection_list_out[i].second;
        const int stage = findStage(connection_list_in[i].second.first);

        // Sorted by stage, so this is the nearest one
        const auto original = source.first;
        for(auto it = chip_copies.lower_bound({ original, 0 }); it != chip_copies.end() && it->first.first == original; ++it)
            if(it->first.second <= stage) source = it->second;
    }
}

// Replaces connections of the netlist
void CircuitBuilder::applyOverrides()
{
    for(const ConnectionOverride& o : Circuit::connection_overrides)
    {
        const size_t old_size = connection_list_in.size();
        for(size_t i = connection_list_in.size(); i-- > 0;)
        {
            const auto range = chip_map.equal_range(o.chip);
            const bool same = connection_list_in[i].first == o.pin &&
                std::any_of(range.first, range.second, [&](const auto& c) { return c.second == connection_list_in[i].second; });
            if(!same) continue;
            connection_list_in.erase(connection_list_in.begin() + i);
            connection_list_out.erase(connection_list_out.begin() + i);
        }
        std::erase_if(debug_connections, [&](const auto& c) { return c.inChip == o.chip && c.inPin == o.pin; });

        std::string source = o.source_chip;
        uint8_t source_pin = o.source_pin;
        if(source_pin == 0)
            if(auto it = std::find_if(debug_nets.begin(), debug_nets.end(), [&](const auto& n) { return n.name == source; }); it != debug_nets.end()) {
                source = it->chip;
                source_pin = it->pin;
            }

        if(connection_list_in.size() == old_size || !findConnection(source, source_pin, o.chip, o.pin))
            log_print("ERROR: can't connect {},{} to {}", o.chip, o.pin, o.source_chip);
    }
}

void CircuitBuilder::createNets(const CircuitDesc* desc) {
    for(const NetDesc& n : desc->get_nets())
        debug_nets.push_back({ .name = n.name, .chip = n.chip, .pin = n.pin });
}

void CircuitBuilder::findConnections(std::string prefix, const CircuitDesc* desc)
{
    // Create list of connections
    for(ConnectionDesc c : desc->get_connections())
    {
        if(c.pin1 == 0) {
			if(auto it = std::find_if(debug_nets.begin(), debug_nets.end(), [&](const auto& n) { return n.name == c.name1; }); it != debug_nets.end()) {
                c.name1 = it->chip.c_str();
                c.pin1 = it->pin;
            } else {
				log_print("WARNING: unknown net {}", c.name1);
            }
        }
		if(c.pin2 == 0) {
			if(auto it = std::find_if(debug_nets.begin(), debug_nets.end(), [&](const auto& n) { return n.name == c.name2; }); it != debug_nets.end()) {
				c.name2 = it->chip.c_str();
				c.pin2 = it->pin;
			} else {
				log_print("WARNING: unknown net {}", c.name2);
			}
		}

        // Try appending prefix to both signals first
        if(findConnection(prefix + c.name1, c.pin1, prefix + c.name2, c.pin2)) continue;
        
        if(prefix.size() != 0)
        {
            // Try appending prefix to 1 signal only 
            if(findConnection(prefix + c.name1, c.pin1, c.name2, c.pin2)) continue;
            if(findConnection(c.name1, c.pin1, prefix + c.name2, c.pin2)) continue;

            // Try without prefix, but only if 1 of the signals already has prefix appended
            if((prefix.compare(0, prefix.size(), c.name1) == 0 ||
                prefix.compare(0, prefix.size(), c.name2) == 0) &&
                findConnection(c.name1, c.pin1, c.name2, c.pin2)) continue;
        }
        
        // No connection found
        log_print("WARNING: Invalid connection: {}({}.{} -> {}.{})", prefix, c.name1, c.pin1, c.name2, c.pin2);
    }
}

bool CircuitBuilder::findConnection(const std::string& name1, uint8_t pin1, const std::string& name2, uint8_t pin2)
{
    ChipMapIterator it1, it2;
    std::pair<ChipMapIterator, ChipMapIterator> range1, range2;

    range1 = chip_map.equal_range(name1);
    range2 = chip_map.equal_range(name2);

    // Find output pin
    bool connected = false;
    for(it1 = range1.first; it1 != range1.second; ++it1)
        if(it1->second.second->output_pin == pin1)
        {
            for(it2 = range2.first; it2 != range2.second; ++it2)
                for(int i = 0; it2->second.second->input_pins[i]; i++)
                    if(it2->second.second->input_pins[i] == pin2)
                    {
                        if(std::find(connection_list_in.begin(), connection_list_in.end(), Connection(pin2, it2->second)) != connection_list_in.end())
                        {
                            log_print("WARNING: Attempted multiple connections to input: {}.{}", name2, pin2);
                        }
                        //else
                        {
                            connected = true;
                            connection_list_out.push_back(Connection(pin1, it1->second));
                            connection_list_in.push_back(Connection(pin2, it2->second));
                            debug_connections.push_back({ .outChip = name1, .outPin = pin1, .inChip = name2, .inPin = pin2 });
                        }
                    }
            break;
        }

    for(it2 = range2.first; it2 != range2.second; ++it2)
        if(it2->second.second->output_pin == pin2)
        {
            for(it1 = range1.first; it1 != range1.second; ++it1)
                for(int i = 0; it1->second.second->input_pins[i]; i++)
                    if(it1->second.second->input_pins[i] == pin1)
                    {
                        if(std::find(connection_list_in.begin(), connection_list_in.end(), Connection(pin1, it1->second)) != connection_list_in.end())
                        {
                            log_print("WARNING: Attempted multiple connections to input: {}.{}", name1, pin1);
                        }
                        //else
                        {
                            connected = true;
                            connection_list_out.push_back(Connection(pin2, it2->second));
                            connection_list_in.push_back(Connection(pin1, it1->second));
							debug_connections.push_back({ .outChip = name2, .outPin = pin2, .inChip = name1, .inPin = pin1 });
                        }
                    }
            break;
        }

    return connected;
}



void CircuitBuilder::makeAllConnections()
{
    // Delete all chips w/ unconnected outputs
    bool removed;
    do 
    { 
        removed = false;
        for(std::vector<Chip*>::iterator it = chips.begin(); it != chips.end(); ++it)
        {
            // Skip custom chips
            if((*it)->type == CUSTOM_CHIP) continue;
            
            bool found = false;
            for(std::vector<Connection>::iterator it2 = connection_list_out.begin(); it2 != connection_list_out.end(); ++it2)
                if(*it == it2->second.first)
                {
                    found = true;
                    break;
                }
    
            if(!found)
            {
                log_print("Removing unused chip {}", getOutputInfo(*it));
                removed = true;
                
                // Remove all connections to this chip
                for(int i = 0; i < connection_list_in.size(); i++)
                    if(*it == connection_list_in[i].second.first)
                    {
                        connection_list_in.erase(connection_list_in.begin() + i);
                        connection_list_out.erase(connection_list_out.begin() + i);
                        i--;
                    }
                
                if((*it)->type == BASIC_CHIP)
                    delete[] (*it)->lut;

                for(auto& c : lazy_candidates)
                    std::erase(c, *it);
 
                delete *it;
                it = chips.erase(it) - 1;
            }
        }
    } while(removed);

    for(auto& c : lazy_candidates)
        if(c.size() > 1)
            circuit->lazy_groups.push_back(std::make_unique<LazyGroup>(c));

    // Make all connections
    for(int i = 0; i < connection_list_out.size(); i++)
    {
        Chip* c_out          = connection_list_out[i].second.first;
        Chip* c_in           = connection_list_in[i].second.first;
        const ChipDesc* desc = connection_list_in[i].second.second;
        uint8_t pin          = connection_list_in[i].first;

        if(c_in->group && c_in != c_in->group->leader()) continue;

        c_out->connect(c_in, desc, pin);

        if(c_out->output_links.size() > 64) 
        {
            std::string name = getOutputInfo(c_out);

            if(name != "_VCC.1" && name != "_GND.1")
                log_print("ERROR: Maximum output connection limit reached, chip:{}, cout:{}", name, c_out->output_links.size());
        }
    }
}

Circuit::Circuit(const Circuit& c)
    : settings(c.settings), game_config(c.game_config), input(c.input), video(c.video), global_time(0), queue_size(0), queue(MIN_QUEUE_SIZE)
{
}

Circuit::~Circuit()
{
    pipeline.reset(); // stops its threads
    for(const auto& f : on_close) f();

    for(std::vector<Chip*>::iterator it = chips.begin(); it != chips.end(); ++it)
    {
        if((*it)->type == BASIC_CHIP)
            delete[] (*it)->lut;

        delete *it;
    }
}

// The queue is sorted by time, the next event is the last element. New events are mostly
// due soon, so only a few elements have to be moved. Events with the same time are FIFO.
uint64_t Circuit::queue_push(Chip* chip, uint64_t delay)
{
    const uint64_t time = global_time + delay;

    if(queue_size == queue.size()) queue_cleanup();

    QueueEntry* const q = queue.data(); // the compiler doesn't know that it stays the same
    int i = queue_size++;
    for(; i > 0 && q[i - 1].time <= time; i--)
        q[i] = q[i - 1];

    q[i] = QueueEntry(time, chip);

	return time;
}

// The queue is full. Cancelled events stay in the queue until their time has come, that can be thousands
// if something retriggers a 74123 with a long pulse all the time. If there aren't many, the queue is too small.
void Circuit::queue_cleanup()
{
    const auto end = std::remove_if(queue.begin(), queue.end(), [](const QueueEntry& e) { return e.time != e.chip->pending_event; });
    queue_size = end - queue.begin();

    if(queue_size > queue.size() / 2) queue.resize(queue.size() * 2);
}

void Circuit::run(int64_t run_time)
{
    if(pipeline)
    {
        pipeline->run(run_time);
        return;
    }

    const uint64_t start = global_time;
    while(int64_t(global_time - start) < run_time)
        if(!run_event(~0ull))
        {
            global_time = start + run_time;
            return;
        }
}
