#include "analog.h"
#include "../circuit.h"
#include "../log.h"
#include "../simd.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int LEVELS = 7;              // A step can be divided into 2^LEVELS ticks
constexpr int TICKS = 1 << LEVELS;
constexpr double STEP = 1.0 / 48000;   // seconds
constexpr double TICK = STEP / TICKS;

constexpr double DIODE_VOLTAGE = 0.5, DIODE_RESISTANCE = 50;
constexpr double BASE_VOLTAGE = 0.65, BASE_RESISTANCE = 100, COLLECTOR_RESISTANCE = 10;
constexpr double SWITCH_RESISTANCE = 300, SINK_RESISTANCE = 20;
constexpr double NOISE_HZ = 100e3;
constexpr double TOLERANCE = 1e-7;

// An op-amp doesn't change its output immediately. As a comparator, its inner voltage is about 2 V beyond the limit of the output,
// and it has to get to about 3.7 V, where the transistors behind it react
constexpr double LM324_SLEW = 0.5e6, TL081_SLEW = 13e6; // V/s
constexpr double SATURATION = 2, REACTION_VOLTAGE = 3.7;

double parse_value(const std::string& s)
{
	size_t end = 0;
	double v = 0;
	try { v = std::stod(s, &end); } catch(...) { log_print("ERROR: analog: {} is not a value", s); return 1; }
	if(end < s.size())
		switch(s[end])
		{
			case 'p': return v * 1e-12;
			case 'n': return v * 1e-9;
			case 'u': return v * 1e-6;
			case 'm': return v * 1e-3;
			case 'k': return v * 1e3;
			case 'M': return v * 1e6;
		}
	return v;
}

// 2SC458 in the filter of the slip zone: almost saturated, without collector current. Its resistance depends on the
// base current. control: voltage before the 10K to the base
struct VariableResistor
{
	static constexpr int STEPS = 256;
	static int index(double control) { return std::clamp(int(control * 100), 0, STEPS - 1); }
	static double resistance(int i) { const double v = i / 100.; return v < 1.3 ? 1e4 : 100 + 47.9 / (v - 1.246); }
};

// MC3340: 13 dB gain. Attenuation from the data sheet, figure 3 (at 12 V)
struct Attenuator
{
	static constexpr double INPUT_RESISTANCE = 17.77e3, INPUT_VOLTAGE = 1.6, OUTPUT_VOLTAGE = 6, MAX_OUTPUT = 3.5;

	static std::array<double, 1024> create_table()
	{
		static constexpr double CURVE[][2] = { { 2.6, 0 }, { 3.04, 2 }, { 3.4, 10 }, { 3.55, 18 }, { 3.72, 26 }, { 3.91, 34 },
			{ 4.22, 46 }, { 4.66, 62 }, { 5.55, 90 } };
		std::array<double, 1024> table;
		for(int i = 0; i < table.size(); i++)
		{
			const double v = i / 100.;
			double db = v < CURVE[0][0] ? 0 : 120;
			for(int n = 0; n + 1 < std::size(CURVE); n++)
				if(v >= CURVE[n][0] && v < CURVE[n + 1][0])
					db = CURVE[n][1] + (CURVE[n + 1][1] - CURVE[n][1]) * (v - CURVE[n][0]) / (CURVE[n + 1][0] - CURVE[n][0]);
			table[i] = db >= 90 ? 0 : std::pow(10, (13 - db) / 20);
		}
		return table;
	}
	static double gain(double control)
	{
		static const std::array<double, 1024> table = create_table();
		const double x = std::clamp(control * 100, 0., 1022.);
		const int i = int(x);
		return table[i] + (table[i + 1] - table[i]) * (x - i);
	}
	static double output(double in, double control)
	{
		const double v = (in - INPUT_VOLTAGE) * gain(control);
		return OUTPUT_VOLTAGE + v / std::sqrt(1 + v * v / (MAX_OUTPUT * MAX_OUTPUT)); // soft limit
	}
};

typedef std::vector<double> Matrix; // row by row

// a * x = b for several right sides, the result replaces b
bool solve(Matrix& a, Matrix& b, int n, int columns)
{
	for(int i = 0; i < n; i++)
	{
		int pivot = i;
		for(int r = i + 1; r < n; r++)
			if(std::abs(a[r * n + i]) > std::abs(a[pivot * n + i])) pivot = r;
		if(std::abs(a[pivot * n + i]) < 1e-18) return false;
		if(pivot != i)
		{
			for(int c = 0; c < n; c++) std::swap(a[i * n + c], a[pivot * n + c]);
			for(int c = 0; c < columns; c++) std::swap(b[i * columns + c], b[pivot * columns + c]);
		}
		const double scale = 1 / a[i * n + i];
		for(int c = 0; c < n; c++) a[i * n + c] *= scale;
		for(int c = 0; c < columns; c++) b[i * columns + c] *= scale;
		for(int r = 0; r < n; r++)
			if(const double f = a[r * n + i]; r != i && f != 0)
			{
				for(int c = i; c < n; c++) a[r * n + c] -= f * a[i * n + c];
				for(int c = 0; c < columns; c++) b[r * columns + c] -= f * b[i * columns + c];
			}
	}
	return true;
}

Matrix multiply(const Matrix& a, const Matrix& b, int n)
{
	Matrix r(n * n);
	for(int i = 0; i < n; i++)
		for(int k = 0; k < n; k++)
			if(const double f = a[i * n + k]; f != 0)
				for(int j = 0; j < n; j++) r[i * n + j] += f * b[k * n + j];
	return r;
}

Matrix exponential(Matrix a, int n)
{
	double norm = 0;
	for(double v : a) norm = std::max(norm, std::abs(v));
	int squarings = 0;
	for(; norm * n > 0.25; norm /= 2) squarings++;
	for(double& v : a) v = std::ldexp(v, -squarings);

	Matrix result(n * n), term(n * n);
	for(int i = 0; i < n; i++) result[i * n + i] = term[i * n + i] = 1;
	for(int k = 1; k < 10; k++)
	{
		term = multiply(term, a, n);
		for(int i = 0; i < n * n; i++) result[i] += (term[i] /= k);
	}
	while(squarings--) result = multiply(result, result, n);
	return result;
}

// For apply: groups of 4 rows, the last one may have 2, each column by column. Missing rows are 0
constexpr int padded(int rows) { return (rows + 1) & ~1; }
Matrix pack(const double* m, int rows, int columns)
{
	Matrix result;
	result.reserve(padded(rows) * columns);
	for(int r = 0; r < rows; r += 4)
		for(int c = 0; c < columns; c++)
			for(int i = r; i < std::min(r + 4, padded(rows)); i++) result.push_back(i < rows ? m[i * columns + c] : 0);
	return result;
}

// Packed matrix * vector. Writes padded(rows) results, and returns true if one of them is below -TOLERANCE.
// The compiler unrolls the loops over the columns if their number is known (0: it isn't).
// The elements of x are read one by one, because reading pairs that were just written separately is slow
template<int COLUMNS> inline bool apply(const Matrix& m, const double* x, int columns, double* result, int rows)
{
	if constexpr(COLUMNS != 0) columns = COLUMNS;
	const double* p = m.data();
	const simd::Double2 limit = simd::set(-TOLERANCE);
	simd::Mask2 below = simd::no_mask();
	for(; rows > 2; rows -= 4, result += 4)
	{
		simd::Double2 a = simd::set(0.), b = a;
		for(int c = 0; c < columns; c++, p += 4)
		{
			const simd::Double2 v = simd::set(x[c]);
			a = simd::add(a, simd::mul(simd::load(p), v));
			b = simd::add(b, simd::mul(simd::load(p + 2), v));
		}
		simd::store(result, a);
		simd::store(result + 2, b);
		below = simd::either(below, simd::either(simd::less(a, limit), simd::less(b, limit)));
	}
	if(rows > 0)
	{
		simd::Double2 a = simd::set(0.);
		for(int c = 0; c < columns; c++, p += 2) a = simd::add(a, simd::mul(simd::load(p), simd::set(x[c])));
		simd::store(result, a);
		below = simd::either(below, simd::less(a, limit));
	}
	return simd::any(below);
}

struct Element
{
	char type;
	std::string name;
	std::vector<int> nodes;
	double value = 0, high = 0; // also the limits of an op-amp
	int pin = 0;
	double start = 0;           // voltage of a capacitor, or state of a comparator
	double speed = 1;           // no two op-amps are the same, otherwise a latch could oscillate
	double fall_delay = 0;      // seconds until a comparator goes low, 0: calculated

	bool is_opamp() const { return type == 'A' || type == 'X'; }
	int output() const { return is_opamp() || type == 'M' || type == 'T' ? nodes[2] : -1; } // it alone determines its voltage
	int get_delay(int new_state) const // ticks until a comparator reacts
	{
		if(!new_state && fall_delay > 0) return std::max(1, int(fall_delay / TICK));
		const double slew = value > 1 ? TL081_SLEW : LM324_SLEW; // the TL081 doesn't get to 0 V
		return std::max(1, int(std::max(0.5, new_state ? REACTION_VOLTAGE - value + SATURATION : high + SATURATION - REACTION_VOLTAGE) / slew / TICK * speed));
	}
	bool has_state() const { return strchr("DQAXKSGTO", type); }
};

struct Node
{
	std::string name;
	bool is_source = false; // its voltage doesn't depend on who else is connected
};

struct Block
{
	std::vector<int> elements;                 // all of them
	std::vector<int> capacitors, stateful;
	std::vector<int> inner, inputs;            // nodes, sorted
	std::vector<int> exported;                 // inner nodes whose voltage is used outside of the equations
	std::vector<std::pair<int, int>> controls; // state, pin: depends on a logic input
	std::vector<std::pair<int, int>> resistors; // state, node: depends on the control voltage of a VariableResistor

	std::vector<double> x, x_new;              // voltages of the capacitors, then the inputs, then 1
	std::vector<double> voltages;              // of the exported nodes
	std::vector<double> check_values;
	std::vector<int> states;
	std::vector<int> timers;                   // for each state: ticks until a comparator changes, 0 if it doesn't
	int active_timers = 0;

	void (*run)(AnalogBoard::Impl&, Block&, int ticks) = nullptr; // for this number of columns

	// Solution for one combination of states. The matrices are packed
	struct Check { int element; int other_state; };
	struct Solution
	{
		std::array<Matrix, LEVELS + 1> step; // new voltages of the capacitors after 1, 2, 4 ... ticks
		Matrix nodes;                        // voltages of the exported nodes
		Matrix conditions;                   // must all be >= 0, otherwise an element changes its state
		std::vector<Check> checks;           // which one
	};
	std::map<std::vector<int>, std::unique_ptr<Solution>> solutions;
	Solution* solution = nullptr;
	bool sleeping = false;
};

} // namespace

struct AnalogBoard::Impl
{
	std::vector<Element> elements;
	std::vector<int> signals; // elements: logic signals and noise
	std::vector<Node> nodes;
	std::vector<double> voltages; // of the nodes
	std::deque<Block> blocks; // can't be copied

	// Another task whose result we need, but not while all of these elements are closed (attenuators and switches)
	struct Dependency { int task; std::vector<int> gates; };
	struct Task // a block or an attenuator
	{
		bool is_block;
		int index;
		std::vector<Dependency> dependencies = {};
		bool needed = true;
	};
	std::vector<Task> tasks;                   // in the order of the signals

	struct Output { int node; int pin; double low, high; bool value; Chip* chip; };
	std::vector<Output> outputs;
	int audio = -1;

	uint32_t pins = 0;       // logic inputs
	uint32_t shift_register = 0x1ffff;
	double noise_phase = 0;
	uint64_t time = 0;       // ticks
	double sum = 0, sum_ticks = 0;
	int steps = 0;

	// Only for reading the netlist
	struct Sub { std::vector<std::string> parameters; std::vector<std::vector<std::string>> lines; };
	std::map<std::string, Sub> subs;
	std::set<std::string> supplies;
	std::map<std::string, int> node_index;

	int get_node(const std::string& name)
	{
		auto [it, added] = node_index.try_emplace(name, (int)nodes.size());
		if(added) { nodes.push_back({ .name = name }); voltages.push_back(0); }
		return it->second;
	}
	void parse(const char* text);
	void add_line(const std::vector<std::string>& words, const std::string& prefix, const std::map<std::string, std::string>& names);
	void divide();
	void find_exported();

	std::unique_ptr<Block::Solution> calculate(const Block& b) const;
	void select(Block& b);
	int find_violation(const Block& b) const;
	template<int COLUMNS> void settle(Block& b);
	template<int COLUMNS> void run(Block& b, int ticks);
	static void set_run(Block& b);
	double get_noise(int ticks);
	void add_dependencies();
	bool is_open(int element) const;
	void find_needed();
	void step(int ticks);
	void advance(uint64_t end);
};

void AnalogBoard::Impl::parse(const char* text)
{
	std::istringstream lines(text);
	std::string line, sub;
	std::vector<std::vector<std::string>> all;
	while(std::getline(lines, line))
	{
		if(auto comment = line.find('*'); comment != std::string::npos) line.erase(comment);
		std::istringstream in(line);
		std::vector<std::string> words;
		for(std::string w; in >> w;) words.push_back(w);
		if(words.empty()) continue;

		if(words[0] == ".sub") { sub = words[1]; subs[sub].parameters.assign(words.begin() + 2, words.end()); }
		else if(words[0] == ".end") sub.clear();
		else if(!sub.empty()) subs[sub].lines.push_back(words);
		else all.push_back(words);
	}

	all.insert(all.begin(), std::vector<std::string>{ "V", "0", "0" });
	for(const auto& words : all)
		if(words[0] == "V")
		{
			supplies.insert(words[1]);
			const int n = get_node(words[1]);
			voltages[n] = parse_value(words[2]);
			nodes[n].is_source = true;
		}
	for(const auto& words : all)
		if(words[0] != "V") add_line(words, "", {});
}

void AnalogBoard::Impl::add_line(const std::vector<std::string>& words, const std::string& prefix, const std::map<std::string, std::string>& names)
{
	auto node = [&](const std::string& name) {
		if(supplies.count(name)) return name;
		if(auto it = names.find(name); it != names.end()) return it->second;
		return prefix + name;
	};
	auto value = [&](const std::string& s) {
		auto it = names.find(s);
		return parse_value(it != names.end() ? it->second : s);
	};

	const char type = words[0][0];
	if(type == 'U')
	{
		const auto sub = subs.find(words[2]);
		if(sub == subs.end() || sub->second.parameters.size() != words.size() - 3) { log_print("ERROR: analog: can't insert {}", words[1]); return; }
		std::map<std::string, std::string> inner;
		for(size_t i = 0; i < sub->second.parameters.size(); i++)
		{
			const std::string& w = words[i + 3];
			inner[sub->second.parameters[i]] = isdigit(w[0]) && w != "0" ? w : node(w); // a value or a node
		}
		for(const auto& line : sub->second.lines) add_line(line, prefix + words[1] + ".", inner);
		return;
	}

	struct Count { char type; int nodes, values; };
	static constexpr Count COUNTS[] = { { 'R', 2, 1 }, { 'C', 2, 1 }, { 'D', 2, 0 }, { 'Q', 3, 0 }, { 'A', 3, 2 }, { 'X', 3, 2 }, { 'K', 3, 0 },
		{ 'S', 3, 0 }, { 'G', 3, 0 }, { 'M', 3, 0 }, { 'T', 6, 0 } };

	Element e{ .type = type };
	if(auto it = std::find_if(std::begin(COUNTS), std::end(COUNTS), [&](const Count& c) { return c.type == type; }); it != std::end(COUNTS))
	{
		const size_t first_optional = 2 + it->nodes + it->values, num_optional = type == 'X' ? 2 : type == 'C' ? 1 : 0;
		if(words.size() < first_optional || words.size() > first_optional + num_optional) { log_print("ERROR: analog: wrong number of values for {}", words.size() > 1 ? words[1] : "?"); return; }
		e.name = prefix + words[1];
		for(int i = 0; i < it->nodes; i++) e.nodes.push_back(get_node(node(words[2 + i])));
		if(it->values > 0) e.value = value(words[2 + it->nodes]);
		if(it->values > 1) e.high = value(words[3 + it->nodes]);
		if(words.size() > first_optional) e.start = value(words[first_optional]);
		if(words.size() > first_optional + 1) e.fall_delay = value(words[first_optional + 1]);
		e.speed = 1 + 0.02 * (elements.size() % 5);
	}
	else if(type == 'I' || type == 'O' || type == 'N' || type == 'H' || type == 'Y')
	{
		e.name = node(words[1]);
		e.nodes.push_back(get_node(e.name));
		const int first_value = type == 'N' ? 2 : 3;
		if(type == 'I' || type == 'O' || type == 'H') e.pin = std::stoi(words[2]);
		if(type == 'I' || type == 'N' || type == 'H') { e.value = value(words[first_value]); e.high = value(words[first_value + 1]); }
		if(type == 'Y') { audio = e.nodes[0]; return; }
		if(type == 'H') { outputs.push_back({ e.nodes[0], e.pin, e.value, e.high, false, nullptr }); return; }
		if(type != 'O') nodes[e.nodes[0]].is_source = true;
	}
	else { log_print("ERROR: analog: unknown element {}", words[0]); return; }

	if(int out = e.output(); out >= 0) nodes[out].is_source = true;
	if(type == 'I' || type == 'N') signals.push_back((int)elements.size());
	elements.push_back(e);
}

// Finds the blocks and their order
void AnalogBoard::Impl::divide()
{
	std::vector<int> group(elements.size());
	for(int i = 0; i < group.size(); i++) group[i] = i;
	auto find = [&](int i) { while(group[i] != i) i = group[i] = group[group[i]]; return i; };

	// Elements at a common node belong together, unless it's the output of an op-amp etc. Attenuators are no part of a block,
	// only their input resistance is
	std::map<int, int> first; // element at each other node
	std::map<int, int> source; // element that determines the voltage of a node
	for(int i = 0; i < elements.size(); i++)
	{
		const Element& e = elements[i];
		if(int out = e.output(); out >= 0) source[out] = i;
		if(e.type == 'I' || e.type == 'N' || e.type == 'M') continue;
		for(int n : e.nodes)
			if(!nodes[n].is_source)
				if(auto [it, added] = first.try_emplace(n, i); !added) group[find(i)] = find(it->second);
	}

	// Groups that a group needs
	auto get_dependencies = [&] {
		std::map<int, std::set<int>> result;
		for(int i = 0; i < elements.size(); i++)
		{
			const Element& e = elements[i];
			if(e.type == 'I' || e.type == 'N') continue;
			auto& needs = result[find(i)];
			for(int n : e.nodes)
			{
				if(n == e.output()) continue;
				if(auto it = source.find(n); it != source.end()) needs.insert(find(it->second));
				else if(e.type == 'M') if(auto f = first.find(n); f != first.end()) needs.insert(find(f->second));
			}
			needs.erase(find(i));
		}
		return result;
	};

	// Loops belong together, too, like an integrator and the comparator that resets it. Not with an attenuator
	for(bool changed = true; changed;)
	{
		changed = false;
		auto needs = get_dependencies();
		for(const auto& [g, direct] : needs)
		{
			if(elements[g].type == 'M') continue;
			for(int other : direct)
			{
				if(elements[other].type == 'M') continue;
				std::set<int> seen;
				std::vector<int> todo = { other };
				while(!todo.empty() && !seen.count(g))
				{
					const int t = todo.back();
					todo.pop_back();
					if(elements[t].type != 'M')
						for(int next : needs[t]) if(seen.insert(next).second) todo.push_back(next);
				}
				if(seen.count(g)) { group[find(g)] = find(other); changed = true; break; }
			}
			if(changed) break;
		}
	}

	std::map<int, std::vector<int>> members;
	for(int i = 0; i < elements.size(); i++)
		if(elements[i].type != 'I' && elements[i].type != 'N') members[find(i)].push_back(i);

	auto needs = get_dependencies();
	while(!members.empty())
	{
		auto next = std::find_if(members.begin(), members.end(), [&](const auto& m) {
			return std::none_of(needs[m.first].begin(), needs[m.first].end(), [&](int n) { return members.count(n); }); });
		if(next == members.end()) next = members.begin(); // a loop with an attenuator, it uses the voltage of the last step

		const int g = next->first;
		const std::vector<int> list = std::move(next->second);
		members.erase(next);
		if(elements[list[0]].type == 'M') { tasks.push_back({ false, list[0] }); continue; }

		Block b;
		b.elements = list;
		std::set<int> inner, inputs;
		for(int i : list)
		{
			const Element& e = elements[i];
			for(int n : e.nodes)
			{
				const bool own = !nodes[n].is_source || (source.count(n) && find(source[n]) == g);
				(own ? inner : inputs).insert(n);
			}
			if(e.type == 'C') b.capacitors.push_back(i);
			if(e.type == 'O') b.controls.push_back({ (int)b.stateful.size(), e.pin });
			if(e.type == 'G') b.resistors.push_back({ (int)b.stateful.size(), e.nodes[2] });
			if(e.has_state()) b.stateful.push_back(i);
			if(e.type == 'T') inputs.insert(e.nodes[4]);
		}
		for(int i = 0; i < elements.size(); i++)
			if(elements[i].type == 'M' && inner.count(elements[i].nodes[0])) b.elements.push_back(i);
		inputs.insert(0);

		b.inner.assign(inner.begin(), inner.end());
		b.inputs.assign(inputs.begin(), inputs.end());
		b.x.resize(b.capacitors.size() + b.inputs.size() + 1);
		b.x.back() = 1;
		for(int c = 0; c < b.capacitors.size(); c++) b.x[c] = elements[b.capacitors[c]].start;
		b.x_new = b.x;
		set_run(b);
		b.states.resize(b.stateful.size());
		b.timers.resize(b.stateful.size());
		for(int i = 0; i < b.states.size(); i++) b.states[i] = int(elements[b.stateful[i]].start);
		tasks.push_back({ true, (int)blocks.size() });
		blocks.push_back(std::move(b));
	}
}

// Most inner nodes only matter for the equations of their block, so their voltages are never calculated
void AnalogBoard::Impl::find_exported()
{
	std::set<int> used;
	if(audio >= 0) used.insert(audio);
	for(const Output& o : outputs) used.insert(o.node);
	for(const Block& b : blocks) used.insert(b.inputs.begin(), b.inputs.end());
	for(const Element& e : elements)
		if(e.type == 'M') used.insert({ e.nodes[0], e.nodes[1] });
		else if(e.type == 'G' || e.type == 'S') used.insert(e.nodes[2]); // see run and is_open

	for(Block& b : blocks)
	{
		std::copy_if(b.inner.begin(), b.inner.end(), std::back_inserter(b.exported), [&](int n) { return used.count(n) != 0; });
		b.voltages.resize(padded(b.exported.size()));
	}
}

// Sets up the equations of a block for its current states, and solves them (modified nodal analysis)
std::unique_ptr<Block::Solution> AnalogBoard::Impl::calculate(const Block& b) const
{
	const int num_nodes = b.inner.size(), num_caps = b.capacitors.size();
	const int num_drivers = std::count_if(b.elements.begin(), b.elements.end(), [&](int i) { return elements[i].is_opamp() || elements[i].type == 'T'; });

	// Unknown: voltages of the inner nodes, currents through the capacitors and out of the op-amps.
	// Right side: depends on the voltages of the capacitors and the inputs, and a constant
	const int n = num_nodes + num_caps + num_drivers;
	const int columns = b.x.size(), constant = columns - 1;
	Matrix a(n * n), r(n * columns);

	auto inner_index = [&](int node) {
		auto it = std::lower_bound(b.inner.begin(), b.inner.end(), node);
		return it != b.inner.end() && *it == node ? int(it - b.inner.begin()) : -1;
	};
	auto input_column = [&](int node) { return num_caps + int(std::lower_bound(b.inputs.begin(), b.inputs.end(), node) - b.inputs.begin()); };
	auto add = [&](int row, int node, double factor) {
		if(const int i = inner_index(node); i >= 0) a[row * n + i] += factor;
		else r[row * columns + input_column(node)] -= factor;
	};
	// Current from p to q: (p - q - voltage) / resistance
	auto conduct = [&](int p, int q, double resistance, double voltage = 0) {
		const double g = 1 / resistance;
		for(auto [node, sign] : { std::pair(p, g), std::pair(q, -g) })
			if(const int row = inner_index(node); row >= 0)
			{
				add(row, p, sign);
				add(row, q, -sign);
				r[row * columns + constant] += sign * voltage;
			}
	};

	for(int i = 0; i < num_nodes; i++) a[i * n + i] += 1e-11; // nodes may be connected to nothing at the moment

	int capacitor = 0, driver = num_nodes + num_caps;
	for(int index : b.elements)
	{
		const Element& e = elements[index];
		const auto& p = e.nodes;
		const auto found = std::find(b.stateful.begin(), b.stateful.end(), index);
		const int state = found != b.stateful.end() ? b.states[found - b.stateful.begin()] : 0;
		switch(e.type)
		{
			case 'R': conduct(p[0], p[1], e.value); break;
			case 'D': if(state) conduct(p[0], p[1], DIODE_RESISTANCE, DIODE_VOLTAGE); break;
			case 'Q':
				if(!state) break;
				conduct(p[1], p[2], BASE_RESISTANCE, BASE_VOLTAGE);
				conduct(p[0], p[2], COLLECTOR_RESISTANCE);
				break;
			case 'K': if(state) conduct(p[2], 0, SINK_RESISTANCE); break;
			case 'O': if(state) conduct(p[0], 0, SINK_RESISTANCE); break;
			case 'S': if(state) conduct(p[0], p[1], SWITCH_RESISTANCE); break;
			case 'G': conduct(p[0], p[1], VariableResistor::resistance(state)); break;
			case 'M': conduct(p[0], 0, Attenuator::INPUT_RESISTANCE, Attenuator::INPUT_VOLTAGE); break;
			case 'C':
			{
				const int row = num_nodes + capacitor; // also the column of its current
				if(const int i = inner_index(p[0]); i >= 0) a[i * n + row] += 1;
				if(const int i = inner_index(p[1]); i >= 0) a[i * n + row] -= 1;
				add(row, p[0], 1);
				add(row, p[1], -1);
				a[row * n + row] -= 0.5; // a small resistance in series, so that loops of capacitors are possible
				r[row * columns + capacitor++] += 1;
				break;
			}
			case 'A': case 'X': case 'T':
			{
				const int row = driver++;
				a[inner_index(p[2]) * n + row] += 1;
				double voltage = 0;
				if(e.type == 'A' && state == 0) { add(row, p[0], 1); add(row, p[1], -1); }
				else
				{
					add(row, p[2], 1);
					voltage = state == 1 ? e.high : e.value;
				}
				if(e.type == 'T')
				{
					voltage = state ? -1.7 : 0.05;
					if(state) add(row, p[5], -1); // relative to the supply
					else conduct(p[3], 0, 10);
					conduct(p[5], p[1], 5e3);
					conduct(p[1], 0, 10e3);
				}
				r[row * columns + constant] += voltage;
				break;
			}
		}
	}
	if(!solve(a, r, n, columns)) log_print("ERROR: analog: can't solve the block with {}", elements[b.elements[0]].name);

	auto s = std::make_unique<Block::Solution>();
	Matrix exported;
	for(int node : b.exported)
	{
		const auto row = r.begin() + inner_index(node) * columns;
		exported.insert(exported.end(), row, row + columns);
	}
	s->nodes = pack(exported.data(), b.exported.size(), columns);

	if(num_caps)
	{
		// Derivative of the voltages of the capacitors. The inputs don't change during a step
		Matrix m(columns * columns);
		for(int c = 0; c < num_caps; c++)
			for(int i = 0; i < columns; i++)
				m[c * columns + i] = r[(num_nodes + c) * columns + i] / elements[b.capacitors[c]].value * TICK;
		m = exponential(m, columns);
		for(int level = 0; level <= LEVELS; level++)
		{
			s->step[level] = pack(m.data(), num_caps, columns);
			m = multiply(m, m, columns);
		}
	}

	// factor * (p - q) + offset has to be positive
	auto add_check = [&](int element, int other_state, double factor, int p, int q, double offset) {
		const size_t start = s->conditions.size();
		s->conditions.resize(start + columns);
		double* row = &s->conditions[start];
		for(auto [node, f] : { std::pair(p, factor), std::pair(q, -factor) })
			if(const int i = inner_index(node); i >= 0)
				for(int c = 0; c < columns; c++) row[c] += f * r[i * columns + c];
			else
				row[input_column(node)] += f;
		row[constant] += offset;
		s->checks.push_back({ element, other_state });
	};
	for(int i = 0; i < b.stateful.size(); i++)
	{
		const Element& e = elements[b.stateful[i]];
		const auto& p = e.nodes;
		const int state = b.states[i];
		const double sign = state ? 1 : -1;
		switch(e.type)
		{
			case 'D': add_check(i, !state, sign, p[0], p[1], -sign * DIODE_VOLTAGE); break;
			case 'Q': add_check(i, !state, sign, p[1], p[2], -sign * BASE_VOLTAGE); break;
			case 'K': add_check(i, !state, sign, p[1], p[0], 0); break;
			case 'S': add_check(i, !state, sign, p[2], 0, -sign * 6); break;
			case 'X': add_check(i, !state, sign, p[0], p[1], 0); break;
			case 'A':
				if(state == 0) { add_check(i, 1, -1, p[2], 0, e.high); add_check(i, 2, 1, p[2], 0, -e.value); }
				else add_check(i, 0, state == 1 ? 1 : -1, p[0], p[1], 0);
				break;
			case 'T':
				if(state) { add_check(i, 0, 1, p[1], p[0], 0); add_check(i, 0, 1, p[4], 0, -0.7); }
				else
				{
					add_check(i, 1, 1, p[0], 0, 0); // above half of the control voltage
					double* row = &s->conditions[s->conditions.size() - columns];
					for(int c = 0; c < columns; c++) row[c] -= 0.5 * r[inner_index(p[1]) * columns + c];
				}
				break;
		}
	}
	s->conditions = pack(s->conditions.data(), s->checks.size(), columns);
	return s;
}

void AnalogBoard::Impl::select(Block& b)
{
	auto& s = b.solutions[b.states];
	if(!s) s = calculate(b);
	b.solution = s.get();
	b.check_values.resize(padded(s->checks.size()));
}

// The worst of check_values, or -1
int AnalogBoard::Impl::find_violation(const Block& b) const
{
	int worst = -1;
	double value = -TOLERANCE;
	for(int c = 0; c < b.solution->checks.size(); c++)
		if(b.check_values[c] < value)
		{
			const Element& e = elements[b.stateful[b.solution->checks[c].element]];
			if(b.timers[b.solution->checks[c].element]) continue; // will happen later
			if(e.type == 'T' && b.solution->checks[c].other_state == 1 && voltages[e.nodes[4]] < 0.7) continue; // reset
			worst = c;
			value = b.check_values[c];
		}
	return worst;
}

// Finds states that fit to the voltages of the capacitors and inputs
template<int COLUMNS> void AnalogBoard::Impl::settle(Block& b)
{
	for(int i = 0; i < 50; i++)
	{
		if(!apply<COLUMNS>(b.solution->conditions, b.x.data(), b.x.size(), b.check_values.data(), b.solution->checks.size())) return;
		const int c = find_violation(b);
		if(c < 0) return;
		const auto [element, other_state] = b.solution->checks[c];
		if(const Element& e = elements[b.stateful[element]]; e.type == 'X')
		{
			b.timers[element] = e.get_delay(other_state); // wasn't active, see find_violation
			b.active_timers++;
			continue;
		}
		b.states[element] = other_state;
		select(b);
	}
}

template<int COLUMNS> void AnalogBoard::Impl::run(Block& b, int ticks)
{
	const int num_caps = b.capacitors.size(), columns = COLUMNS ? COLUMNS : b.x.size();

	// Anything new?
	bool changed = false, new_states = !b.solution;
	for(int i = 0; i < b.inputs.size(); i++)
	{
		const double v = voltages[b.inputs[i]];
		double& x = b.x[num_caps + i];
		if(std::abs(x - v) > TOLERANCE) { x = v; changed = true; }
	}
	auto set_state = [&](int i, int state) { if(b.states[i] != state) { b.states[i] = state; new_states = true; } };
	for(auto [i, pin] : b.controls) set_state(i, !((pins >> pin) & 1));
	for(auto [i, node] : b.resistors) set_state(i, VariableResistor::index(voltages[node]));

	if(new_states) select(b);
	if(changed || new_states) settle<COLUMNS>(b);
	else if(b.sleeping) return;

	double movement = 0;
	if(num_caps || b.active_timers)
	{
		int max_level = LEVELS;
		for(int pos = 0; pos < ticks;)
		{
			int limit = ticks - pos;
			if(b.active_timers) for(int t : b.timers) if(t) limit = std::min(limit, t);
			const int level = std::min<int>(max_level, std::bit_width(uint32_t(limit)) - 1);
			apply<COLUMNS>(b.solution->step[level], b.x.data(), columns, b.x_new.data(), num_caps);
			for(int i = num_caps; i < columns; i++) b.x_new[i] = b.x[i]; // also replaces the padding
			const bool valid = !apply<COLUMNS>(b.solution->conditions, b.x_new.data(), columns, b.check_values.data(), b.solution->checks.size())
				|| find_violation(b) < 0;
			if(!valid && level > 0) { max_level = level - 1; continue; } // find out when it happens

			for(int c = 0; c < num_caps; c++) movement = std::max(movement, std::abs(b.x_new[c] - b.x[c]));
			std::swap(b.x, b.x_new);
			pos += 1 << level;
			bool reacted = false;
			if(b.active_timers) for(int i = 0; i < b.timers.size(); i++)
				if(int& t = b.timers[i]; t && (t -= 1 << level) == 0)
				{
					b.active_timers--;
					// Only if the inputs didn't change back in the meantime
					for(int c = 0; c < b.solution->checks.size(); c++)
						if(b.solution->checks[c].element == i && b.check_values[c] < 0) { b.states[i] = !b.states[i]; reacted = true; }
				}
			if(reacted) select(b);
			if(!valid || reacted)
			{
				settle<COLUMNS>(b);
				max_level = LEVELS;
				movement = 1;
			}
		}
	}
	b.sleeping = movement < 1e-9;

	apply<COLUMNS>(b.solution->nodes, b.x.data(), columns, b.voltages.data(), b.exported.size());
	for(int i = 0; i < b.exported.size(); i++) voltages[b.exported[i]] = b.voltages[i];
}

void AnalogBoard::Impl::set_run(Block& b)
{
	static constexpr int MAX_COLUMNS = 24;
	static constexpr auto functions = []<int... N>(std::integer_sequence<int, N...>) {
		return std::array{ +[](Impl& impl, Block& b, int ticks) { impl.run<N>(b, ticks); }... };
	}(std::make_integer_sequence<int, MAX_COLUMNS + 1>());
	b.run = functions[b.x.size() <= MAX_COLUMNS ? b.x.size() : 0];
}

// Shift register with 17 bits, like in the MM5837. Returns the average during this time
double AnalogBoard::Impl::get_noise(int ticks)
{
	const double total = ticks * TICK * NOISE_HZ; // periods
	double high = 0;
	for(double left = total; left > 1e-9;)
	{
		const double part = std::min(left, 1 - noise_phase);
		if(shift_register & 1) high += part;
		left -= part;
		noise_phase += part;
		if(noise_phase > 1 - 1e-9)
		{
			noise_phase = 0;
			const uint32_t bit = ((shift_register >> 3) ^ shift_register) & 1;
			shift_register = (shift_register >> 1) | (bit << 16);
		}
	}
	return high / total;
}

void AnalogBoard::Impl::add_dependencies()
{
	std::map<int, int> producer; // task for each node
	for(int t = 0; t < tasks.size(); t++)
		if(tasks[t].is_block) for(int n : blocks[tasks[t].index].inner) producer[n] = t;
		else producer[elements[tasks[t].index].nodes[2]] = t;

	for(int t = 0; t < tasks.size(); t++)
	{
		std::map<int, Dependency> found;
		auto add = [&](int node, int gate) {
			const auto it = producer.find(node);
			if(it == producer.end() || it->second == t) return;
			auto [d, added] = found.try_emplace(it->second, Dependency{ it->second });
			if(gate < 0) d->second.gates.assign(1, -1);
			else if(added || d->second.gates[0] >= 0) d->second.gates.push_back(gate);
		};
		if(!tasks[t].is_block)
		{
			const Element& e = elements[tasks[t].index];
			add(e.nodes[0], tasks[t].index);
			add(e.nodes[1], -1);
		}
		else
			for(int i : blocks[tasks[t].index].elements)
			{
				const Element& e = elements[i];
				for(int n : e.nodes)
					if(n != e.output() && !(e.type == 'M' && n == e.nodes[1]))
						add(n, e.type == 'S' && n != e.nodes[2] ? i : -1);
			}
		for(auto& [task, d] : found) tasks[t].dependencies.push_back(d);
	}
}

bool AnalogBoard::Impl::is_open(int element) const
{
	if(element < 0) return true;
	const Element& e = elements[element];
	if(e.type == 'M') return Attenuator::gain(voltages[e.nodes[1]]) > 1e-4;
	return voltages[e.nodes[2]] > 5; // a switch
}

// Many generators run all the time, but can't be heard
void AnalogBoard::Impl::find_needed()
{
	for(Task& t : tasks) t.needed = false;
	for(int n = tasks.size() - 1; n >= 0; n--)
	{
		Task& t = tasks[n];
		if(t.is_block)
			for(int node : blocks[t.index].inner)
				if(node == audio || std::any_of(outputs.begin(), outputs.end(), [&](const Output& o) { return o.node == node; })) t.needed = true;
		if(t.needed)
			for(const Dependency& d : t.dependencies)
				if(std::any_of(d.gates.begin(), d.gates.end(), [&](int g) { return is_open(g); })) tasks[d.task].needed = true;
	}
}

void AnalogBoard::Impl::step(int ticks)
{
	if(steps++ % 64 == 0) find_needed();

	for(int i : signals)
		if(const Element& e = elements[i]; e.type == 'I') voltages[e.nodes[0]] = (pins >> e.pin) & 1 ? e.high : e.value;
		else voltages[e.nodes[0]] = e.value + (e.high - e.value) * get_noise(ticks);

	for(const Task& t : tasks)
		if(!t.needed) continue;
		else if(t.is_block) blocks[t.index].run(*this, blocks[t.index], ticks);
		else
		{
			const auto& p = elements[t.index].nodes;
			voltages[p[2]] = Attenuator::output(voltages[p[0]], voltages[p[1]]);
		}

	if(audio >= 0) { sum += voltages[audio] * ticks; sum_ticks += ticks; }
}

void AnalogBoard::Impl::advance(uint64_t end)
{
	while(time < end)
	{
		const int ticks = (int)std::min<uint64_t>(end - time, TICKS);
		step(ticks);
		time += ticks;
	}
}

AnalogBoard::AnalogBoard(const char* text) : netlist(text) {}
AnalogBoard::~AnalogBoard() = default;

CUSTOM_LOGIC( AnalogBoard::update )
{
	AnalogBoard& board = *(AnalogBoard*)chip->custom_data;
	if(!mask && chip->circuit->global_time == 0) // initialization
	{
		chip->state = PASSIVE;
		chip->analog_output = 0;
		board.impl = std::make_unique<Impl>();
		board.impl->parse(board.netlist);
		board.impl->divide();
		board.impl->find_exported();
		board.impl->add_dependencies();
		log_print("Analog: {} elements in {} blocks", board.impl->elements.size(), board.impl->blocks.size());
		return;
	}

	Impl& impl = *board.impl;
	if(!impl.time) impl.pins = uint32_t(chip->inputs) << 1;
	impl.advance(uint64_t(chip->circuit->global_time * (Circuit::timescale / TICK)));
	chip->inputs ^= mask;
	impl.pins = uint32_t(chip->inputs) << 1; // pin 1 is the first input

	for(auto& o : impl.outputs)
	{
		const double v = impl.voltages[o.node];
		if(v > o.high) o.value = true;
		if(v < o.low) o.value = false;
		if(o.chip && o.chip->output != int(o.value) && !o.chip->pending_event)
			o.chip->pending_event = chip->circuit->queue_push(o.chip, uint64_t(1e-9 / Circuit::timescale));
	}

	if(!mask && impl.sum_ticks) // called by Audio for the next sample
	{
		chip->analog_output = impl.sum / impl.sum_ticks;
		impl.sum = impl.sum_ticks = 0;
	}
}

template<int N> CUSTOM_LOGIC( AnalogBoard::output )
{
	chip->state = PASSIVE;
	AnalogBoard& board = *(AnalogBoard*)chip->custom_data;
	for(auto& o : board.impl->outputs)
		if(o.pin == FIRST_OUTPUT + N) o.chip = chip;
}

CHIP_DESC( ANALOG_BOARD ) =
{
	CUSTOM_CHIP_START( &AnalogBoard::update )
		INPUT_PINS( 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29,
			AnalogBoard::SAMPLE_PIN )
		OUTPUT_PIN( AnalogBoard::SOUND_PIN ),

	CUSTOM_CHIP_START( &AnalogBoard::output<0> ) OUTPUT_PIN( AnalogBoard::FIRST_OUTPUT ),
	CUSTOM_CHIP_START( &AnalogBoard::output<1> ) OUTPUT_PIN( AnalogBoard::FIRST_OUTPUT + 1 ),
	CUSTOM_CHIP_START( &AnalogBoard::output<2> ) OUTPUT_PIN( AnalogBoard::FIRST_OUTPUT + 2 ),

	CHIP_DESC_END
};
