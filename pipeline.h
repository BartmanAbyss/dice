#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

class Chip;
class Circuit;

/*
	Simulates a circuit on several threads.

	The chips are divided into stages, see PIPELINE_STAGE. Each stage has its own event queue, time and thread.
	Signals can only go to the same or a later stage, so a stage never has to wait for a later one. They are passed on
	together with their exact time through a ring buffer, and a later stage only runs up to the time that all stages
	before it have reached. So the result is always the same, whatever the threads do. Compared to a single thread,
	some edges move by a few ns, because lazy chips can't unplug chips of an earlier stage.

	The last stage runs on the thread that calls run(), because the video output needs its OpenGL context.
*/
class Pipeline
{
public:
	struct Signal { uint64_t time; uint32_t index; };

	// Ring buffer for the signals from one stage to a later one
	struct Link
	{
		static constexpr uint64_t SIZE = 1 << 16;

		int from = 0;
		std::unique_ptr<Signal[]> signals = std::make_unique<Signal[]>(SIZE);
		std::vector<Chip*> sources; // in the later stage, for each signal

		// Written by the earlier stage
		alignas(64) std::atomic<uint64_t> written = 0;  // Number of signals
		std::atomic<uint64_t> time = 0;                 // No more signals before this time
		uint64_t next_write = 0, read_before = 0;       // Not shared

		// Written by the later stage
		alignas(64) std::atomic<uint64_t> read = 0;
		uint64_t next_read = 0, written_before = 0;     // Not shared
	};

	struct Stage
	{
		Circuit* circuit = nullptr;
		std::vector<Link*> inputs, outputs;
	};

	// stages[0] is the circuit itself. Call this after it was initialized, before it runs
	Pipeline(const std::vector<Circuit*>& stages, const std::vector<Chip*>& chips, std::vector<Chip*>& new_chips);
	~Pipeline();

	// False if a signal goes to an earlier stage, and where
	static bool check(const std::vector<Chip*>& chips, const std::vector<Circuit*>& stages, std::pair<Chip*, Chip*>* wrong);

	void run(int64_t run_time);

	// Stages that this PC can run at the same time
	static int max_stages();
	static inline int stage_limit = 0; // fewer, for tests

	struct Port { Pipeline* pipeline; Link* link; uint32_t index; };
	void send(Port& port, uint64_t time);

private:
	std::vector<Stage> stages;
	std::vector<std::unique_ptr<Link>> links;
	std::vector<std::unique_ptr<Port>> ports;

	std::vector<std::thread> threads;
	std::atomic<uint32_t> run_count = 0;  // Incremented to start the threads
	std::atomic<int> num_running = 0;
	std::atomic<uint64_t> end_time = 0;   // Of the current run, not known until the first stage has reached it
	int64_t run_time = 0;
	bool quit = false;

	void thread(int stage);
	void run_first(Stage& stage);
	void run_later(Stage& stage);
	static void publish(Stage& stage, uint64_t time);
};
