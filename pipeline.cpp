#include "circuit.h"
#include "chip_desc.h"
#include "log.h"
#include "processors.h"
#include "simd.h"

#include <algorithm>

// Sends the output of a chip to a later stage
static CUSTOM_LOGIC( pipeline_port )
{
	chip->inputs ^= mask;
	if(!mask) return;
	auto& port = *(Pipeline::Port*)chip->custom_data;
	port.pipeline->send(port, chip->circuit->global_time);
}

static CHIP_DESC( PIPELINE_PORT ) =
{
	CUSTOM_CHIP_START( &pipeline_port )
		INPUT_PINS( 1 ),
	CHIP_DESC_END
};

// Stands for that chip in the later stage, its input isn't connected
static CHIP_LOGIC( PIPELINE_SOURCE ) { pin[2] = pin[1]; }
static CHIP_DESC( PIPELINE_SOURCE ) =
{
	CHIP_START( PIPELINE_SOURCE )
		INPUT_PINS( 1 )
		OUTPUT_PIN( 2 ),
	CHIP_DESC_END
};

static constexpr int PUBLISH_INTERVAL = 64; // events

static int find_stage(const std::vector<Circuit*>& stages, const Chip* chip)
{
	return int(std::find(stages.begin(), stages.end(), chip->circuit) - stages.begin());
}

bool Pipeline::check(const std::vector<Chip*>& chips, const std::vector<Circuit*>& stages, std::pair<Chip*, Chip*>* wrong)
{
	for(Chip* chip : chips)
		for(const ChipLink& link : chip->output_links)
			if(chip != chips[0] && chip != chips[1] && find_stage(stages, link.chip) < find_stage(stages, chip))
			{
				if(wrong) *wrong = { chip, link.chip };
				return false;
			}
	return true;
}

Pipeline::Pipeline(const std::vector<Circuit*>& circuits, const std::vector<Chip*>& chips, std::vector<Chip*>& new_chips)
{
	for(Circuit* circuit : circuits)
		stages.push_back({ .circuit = circuit });

	auto get_link = [&](int from, int to) {
		for(Link* link : stages[to].inputs)
			if(link->from == from) return link;
		links.push_back(std::make_unique<Link>());
		links.back()->from = from;
		stages[from].outputs.push_back(links.back().get());
		stages[to].inputs.push_back(links.back().get());
		return links.back().get();
	};

	for(size_t i = 2; i < chips.size(); i++) // not VCC and GND, they never change
	{
		Chip* const chip = chips[i];
		const int from = find_stage(circuits, chip);

		for(int to = from + 1; to < stages.size(); to++)
		{
			Chip* source = nullptr;
			Chip* port = nullptr;
			for(size_t n = 0; n < chip->output_links.size(); n++)
			{
				ChipLink& output = chip->output_links[n];
				Chip* const listener = output.chip;
				if(listener->circuit != circuits[to]) continue;

				const bool first = !source;
				if(first)
				{
					source = new Chip(1, 64, circuits[to], chip_PIPELINE_SOURCE);
					source->input_links.clear();
					source->optimization_disabled = true;
					source->output = chip->output;
					new_chips.push_back(source);
				}

				// Connect it to the new source
				const uint64_t source_bit = 1ull << source->output_links.size();
				for(ChipLink& input : listener->input_links)
					if(input.chip == chip && input.mask == 1ull << n) input = ChipLink(source, source_bit);
				source->output_links.push_back(output);
				source->active_outputs |= source_bit;

				// The first one of these outputs goes to the port instead. The others are unused, but must not lead to
				// the other stage anymore: Chip::deactivate_outputs also follows outputs that are switched off
				if(first)
				{
					Link* link = get_link(from, to);
					ports.push_back(std::make_unique<Port>(Port{ this, link, (uint32_t)link->sources.size() }));
					link->sources.push_back(source);

					port = new Chip(1, 64, circuits[from], chip_PIPELINE_PORT, ports.back().get());
					port->inputs = chip->output;
					port->input_links[0] = ChipLink(chip, 1ull << n);
					new_chips.push_back(port);
					output = ChipLink(port, 1);
				}
				else
				{
					output = ChipLink(port, 0);
					chip->unplugged |= 1ull << n;
					chip->active_outputs &= ~(1ull << n);
				}
			}
		}
	}

	// Chips also change the state of the chips they are connected to, so nothing may lead to another stage.
	// VCC and GND are shared, but never change
	for(size_t i = 2; i < chips.size(); i++)
	{
		auto is_foreign = [&](const ChipLink& link) {
			return link.chip && link.chip != chips[0] && link.chip != chips[1] && link.chip->circuit != chips[i]->circuit; };
		if(std::any_of(chips[i]->input_links.begin(), chips[i]->input_links.end(), is_foreign)
			|| std::any_of(chips[i]->output_links.begin(), chips[i]->output_links.end(), is_foreign))
			log_print("ERROR: Pipeline: a chip of stage {} is directly connected to another stage", find_stage(circuits, chips[i]));
	}

	log_print("Pipeline: {} stages, {} signals between them", stages.size(), ports.size());

	const auto processors = find_processors();
	use_processors(processors); // for this thread, it runs the last stage
	for(int i = 0; i < stages.size() - 1; i++)
		threads.emplace_back([this, i, processors] { use_processors(processors); thread(i); });
}

int Pipeline::max_stages()
{
	const int processors = (int)std::max<size_t>(find_processors().size(), 1);
	return stage_limit > 0 ? std::min(stage_limit, processors) : processors;
}

Pipeline::~Pipeline()
{
	quit = true;
	run_count.fetch_add(1);
	run_count.notify_all();
	for(std::thread& t : threads) t.join();
	use_processors({}); // all
}

void Pipeline::thread(int stage)
{
	for(uint32_t last_run = 0;; last_run++)
	{
		// The next run usually follows after a few microseconds
		for(int i = 0; i < 2000 && run_count.load(std::memory_order_acquire) == last_run; i++) simd::pause();
		run_count.wait(last_run, std::memory_order_acquire);
		if(quit) return;

		if(stage == 0) run_first(stages[0]);
		else run_later(stages[stage]);
		num_running.fetch_sub(1, std::memory_order_release);
	}
}

void Pipeline::run(int64_t time)
{
	run_time = time;
	end_time.store(~0ull, std::memory_order_relaxed);
	num_running.store((int)threads.size(), std::memory_order_relaxed);
	run_count.fetch_add(1, std::memory_order_release);
	run_count.notify_all();

	run_later(stages.back());
	while(num_running.load(std::memory_order_acquire)) simd::pause();
}

// All signals before this time have been sent
void Pipeline::publish(Stage& stage, uint64_t time)
{
	for(Link* link : stage.outputs)
	{
		link->written.store(link->next_write, std::memory_order_release);
		link->time.store(time, std::memory_order_release);
	}
}

void Pipeline::send(Port& port, uint64_t time)
{
	Link& link = *port.link;
	if(link.next_write - link.read_before >= Link::SIZE)
	{
		publish(stages[link.from], time); // the later stage may have to wait for another one that needs this
		while(link.next_write - (link.read_before = link.read.load(std::memory_order_acquire)) >= Link::SIZE) simd::pause();
	}
	link.signals[link.next_write % Link::SIZE] = { time, port.index };
	link.next_write++;
}

void Pipeline::run_first(Stage& stage)
{
	Circuit& circuit = *stage.circuit;
	const uint64_t start = circuit.global_time;
	for(int64_t remaining = run_time; remaining > 0; remaining = run_time - int64_t(circuit.global_time - start))
	{
		int events = 0;
		while(circuit.global_time - start < run_time && events < PUBLISH_INTERVAL)
		{
			if(!circuit.run_event(~0ull))
				circuit.global_time = start + run_time;
			events++;
		}
		publish(stage, circuit.global_time);
	}

	const uint64_t end = circuit.global_time + 1; // the others have to reach the same time
	end_time.store(end, std::memory_order_release);
	publish(stage, end);
}

void Pipeline::run_later(Stage& stage)
{
	Circuit& circuit = *stage.circuit;
	uint64_t last_limit = 0;
	int waited = 0;

	for(;;)
	{
		// How far are the others?
		uint64_t limit = ~0ull;
		for(Link* link : stage.inputs)
		{
			limit = std::min(limit, link->time.load(std::memory_order_acquire));
			link->written_before = link->written.load(std::memory_order_acquire);
		}
		if(limit == last_limit)
		{
			if(limit == end_time.load(std::memory_order_acquire)) break;
			if(++waited > 10000) std::this_thread::yield(); // not enough processor cores?
			else simd::pause();
			continue;
		}
		last_limit = limit;
		waited = 0;

		// The next signal from another stage
		Link* next;
		uint64_t time;
		auto find_next = [&] {
			next = nullptr;
			time = limit;
			for(Link* link : stage.inputs)
				if(link->next_read != link->written_before)
					if(const uint64_t t = link->signals[link->next_read % Link::SIZE].time; t < time)
					{
						next = link;
						time = t;
					}
		};
		find_next();

		for(int events = 1;; events++)
		{
			// Signals from other stages go first if something else happens at the same time
			if(!circuit.run_event(time))
			{
				if(!next) break;
				circuit.global_time = time;
				Chip* const source = next->sources[next->signals[next->next_read % Link::SIZE].index];
				source->pending_event = time; // Chip::deactivate_outputs needs to know which input is changing
				source->update_output();
				next->next_read++;
				find_next();
			}

			if(events % PUBLISH_INTERVAL == 0)
			{
				publish(stage, circuit.global_time);
				for(Link* link : stage.inputs) link->read.store(link->next_read, std::memory_order_release);
			}
		}

		publish(stage, limit);
		for(Link* link : stage.inputs) link->read.store(link->next_read, std::memory_order_release);
	}

	circuit.global_time = last_limit - 1;
}
