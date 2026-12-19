#include <nall/platform.hpp> // must come before windows.h

#include "schematic.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <set>

#include "imgui/imgui_internal.h" // for ImLineClosestPoint

static constexpr float MOVE_SPEED = 13; // 1/s, 95% of the way after 0.23 s
static constexpr float FADE_SPEED = 11;
static constexpr float ZOOM_SPEED = 18;
static constexpr float TOOLTIP_DELAY = .35f; // s
static constexpr float NEIGHBOR_SCALE = .85f;
static constexpr float FIT_ZOOM = .8f; // neighbors are added until the window is full at this zoom
static constexpr float MIN_ZOOM = .3f, MAX_ZOOM = 3;

static constexpr ImU32 COLOR_INPUT = IM_COL32(120, 185, 255, 255);
static constexpr ImU32 COLOR_OUTPUT = IM_COL32(255, 185, 90, 255);
static constexpr ImU32 COLOR_SUPPLY = IM_COL32(150, 150, 150, 255);
static constexpr ImU32 COLOR_UNUSED = IM_COL32(110, 110, 110, 255);
static constexpr ImU32 COLOR_NET = IM_COL32(205, 205, 130, 255);
static constexpr ImU32 COLOR_LINK = IM_COL32(225, 225, 225, 255);
static constexpr ImU32 COLOR_OPEN = IM_COL32(230, 110, 110, 255);

static bool is_supply(const std::string& chip) { return chip == "_VCC" || chip == "_GND"; }

static std::string pin_number(int pin) {
	return pin > MAX_EXTERNAL_PINS ? std::format("i{}", pin - MAX_EXTERNAL_PINS) : std::to_string(pin);
}

// "IC2" before "IC10"
static bool natural_less(const std::string& a, const std::string& b) {
	size_t i = 0, j = 0;
	auto digit = [](char c) { return std::isdigit((unsigned char)c) != 0; };
	while(i < a.size() && j < b.size()) {
		if(digit(a[i]) && digit(b[j])) {
			size_t i2 = i, j2 = j;
			while(i2 < a.size() && digit(a[i2])) i2++;
			while(j2 < b.size() && digit(b[j2])) j2++;
			if(i2 - i != j2 - j) return i2 - i < j2 - j;
			if(int c = a.compare(i, i2 - i, b, j, j2 - j)) return c < 0;
			i = i2, j = j2;
		} else {
			if(a[i] != b[j]) return a[i] < b[j];
			i++, j++;
		}
	}
	return a.size() - i < b.size() - j;
}

static bool contains(const std::string& text, const std::string& pattern) {
	return std::search(text.begin(), text.end(), pattern.begin(), pattern.end(), [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }) != text.end();
}

static ImU32 with_alpha(ImU32 color, float alpha) {
	return ImGui::GetColorU32(color, std::clamp(alpha, 0.f, 1.f));
}

static float text_width(const std::string& text) { return ImGui::CalcTextSize(text.c_str(), text.c_str() + text.size()).x; }

const SchematicView::Pin* SchematicView::ChipInfo::find(int number) const {
	for(const auto& p : pins)
		if(p.number == number) return &p;
	return nullptr;
}

const SchematicView::ChipInfo* SchematicView::info(const std::string& chip) const {
	auto it = chips.find(chip);
	return it != chips.end() ? &it->second : nullptr;
}

void SchematicView::set_circuit(const Circuit& circuit) {
	chips.clear();
	sorted_chips.clear();

	// a pin can feed several sub-chips, so there are duplicates
	struct Connected { std::set<PinRef> drivers, sinks; };
	std::map<PinRef, Connected> connections;
	for(const auto& c : circuit.debug_connections) {
		PinRef out{ c.outChip, c.outPin }, in{ c.inChip, c.inPin };
		connections[in].drivers.insert(out);
		connections[out].sinks.insert(in);
	}
	std::map<PinRef, std::vector<std::string>> nets;
	for(const auto& n : circuit.debug_nets)
		nets[PinRef{ n.chip, n.pin }].push_back(n.name);

	for(const auto& c : circuit.debug_chips) {
		if(c.name.starts_with("_")) continue; // traces etc.

		std::set<int> inputs, outputs;
		for(auto d = c.desc; !d->endOfDesc(); d++) {
			for(int i = 0; d->input_pins[i]; i++) inputs.insert(d->input_pins[i]);
			if(d->output_pin) outputs.insert(d->output_pin);
		}

		ChipInfo chip{ .name = c.name };
		if(c.debug) {
			chip.type = c.debug->name;
			int count = (int)c.debug->pins.size();
			chip.rows = count / 2;
			for(int i = 0; i < count; i++) {
				bool left = i < chip.rows;
				chip.pins.push_back({ .number = i + 1, .name = c.debug->pins[i].name, .type = c.debug->pins[i].type, .left = left, .row = left ? i : count - 1 - i });
			}
			// Analog parts like paddles connect to internal pins, they get extra rows
			int rows[2]{};
			for(const auto& pins : { inputs, outputs })
				for(int pin : pins)
					if(pin > count && connections.contains(PinRef{ c.name, pin }) && !chip.find(pin)) {
						bool left = !outputs.contains(pin);
						chip.pins.push_back({ .number = pin, .type = left ? input_pin : output_pin, .left = left, .row = count / 2 + rows[left]++ });
					}
			chip.rows += std::max(rows[0], rows[1]);
		} else { // not a real part: inputs on the left, outputs on the right
			std::set<int> all;
			for(const auto& pins : { inputs, outputs })
				for(int pin : pins)
					if(pin <= MAX_EXTERNAL_PINS || connections.contains(PinRef{ c.name, pin })) all.insert(pin);
			int rows[2]{};
			for(int pin : all) {
				bool left = !outputs.contains(pin);
				chip.pins.push_back({ .number = pin, .type = left ? input_pin : output_pin, .left = left, .row = rows[left]++ });
			}
			chip.rows = std::max({ rows[0], rows[1], 1 });
		}

		for(auto& pin : chip.pins) {
			PinRef self{ c.name, pin.number };
			pin.driver = self;
			if(auto it = connections.find(self); it != connections.end()) {
				for(const auto& ref : it->second.drivers) {
					pin.links.push_back(ref);
					pin.driver = ref;
				}
				auto first_sink = pin.links.size();
				pin.links.insert(pin.links.end(), it->second.sinks.begin(), it->second.sinks.end());
				std::sort(pin.links.begin() + first_sink, pin.links.end(), [](const PinRef& a, const PinRef& b) { return a.chip != b.chip ? natural_less(a.chip, b.chip) : a.pin < b.pin; });
			}
			pin.open = pin.links.empty() && inputs.contains(pin.number) && !outputs.contains(pin.number);
			if(pin.open) pin.driver = {};
			if(auto it = nets.find(pin.driver); it != nets.end())
				pin.nets = it->second;
		}
		sorted_chips.push_back(c.name);
		chips[c.name] = std::move(chip);
	}
	std::sort(sorted_chips.begin(), sorted_chips.end(), natural_less);

	// normally it's the same game again, e.g. after adding a trace: stay where we are
	if(std::any_of(history.begin(), history.end(), [&](const View& v) { return !info(v.chip); })) {
		history.clear();
		current = -1;
		previous.clear();
		nodes.clear();
		scenes.clear();
	}
	layout_height = -1; // new layout, but without moving the camera
	hit = {};
}

//
// Layout
//
float SchematicView::row_height() const { return ImGui::GetTextLineHeightWithSpacing() * 1.15f; }

// beside the chip, for the pin number and the arrow
float SchematicView::pin_space() const { return 2.7f * ImGui::GetFontSize(); }

float SchematicView::half_width(const ChipInfo& chip) const {
	float pin_names = 0;
	for(const auto& pin : chip.pins)
		pin_names = std::max(pin_names, text_width(pin.name));
	float em = ImGui::GetFontSize();
	return std::floor(std::max(3.5f * em, pin_names + .5f * text_width(chip.type) + em));
}

float SchematicView::half_height(const ChipInfo& chip) const { return (.5f * chip.rows + .25f) * row_height(); }

ImVec2 SchematicView::pin_pos(const ChipInfo& chip, const Pin& pin) const {
	return { (pin.left ? -1 : 1) * half_width(chip), (pin.row + .5f - .5f * chip.rows) * row_height() };
}

// The board prefix is only shown for chips on another board
std::string SchematicView::link_text(const ChipInfo& from, const PinRef& link) const {
	if(is_supply(link.chip)) return link.chip.substr(1);
	auto name = link.chip;
	if(auto dot = from.name.find('.'); dot != std::string::npos && name.starts_with(from.name.substr(0, dot + 1)))
		name = name.substr(dot + 1);
	return std::format("{}.{}", name, pin_number(link.pin));
}

std::string SchematicView::describe(const PinRef& ref) const {
	if(is_supply(ref.chip)) return ref.chip.substr(1);
	auto chip = info(ref.chip);
	auto text = ref.pin ? std::format("{}.{}", ref.chip, pin_number(ref.pin)) : ref.chip;
	if(chip) {
		if(!chip->type.empty()) text += "  " + chip->type;
		if(auto pin = chip->find(ref.pin); pin && !pin->name.empty()) text += "  " + pin->name;
	}
	return text;
}

bool SchematicView::can_trace(const Pin& pin) {
	return !pin.driver.chip.empty() && !is_supply(pin.driver.chip) && (!pin.links.empty() || pin.type == output_pin);
}

// Zooming out makes room for more neighbors, but zooming in doesn't remove any
float SchematicView::available_height() const {
	return canvas_size.y / (zoom_manual ? std::min(zoom_target, FIT_ZOOM) : FIT_ZOOM);
}

// Puts the neighbors of the current chip in a column on each side. What doesn't fit is only mentioned in the labels.
void SchematicView::layout() {
	layout_needed = false;
	layout_height = available_height();
	layout_width = canvas_size.x;
	const auto& center = *info(history[current].chip);
	const float em = ImGui::GetFontSize(), track = .55f * em;

	if(!nodes.contains(center.name)) {
		Node node;
		if(!scenes.empty()) node.pos = camera_target + spawn_direction * canvas_size / zoom_target;
		node.target = node.pos;
		if(scenes.empty()) camera = node.pos;
		nodes[center.name] = node;
	}
	for(auto& [name, n] : nodes) n.visible = false;
	auto& center_node = nodes[center.name];
	center_node.visible = true;
	center_node.scale_target = 1;
	const ImVec2 origin = center_node.target;

	// Candidates
	struct Neighbor {
		const ChipInfo* chip;
		int links[2]{};
		size_t rank{ SIZE_MAX };
		float pin_y{};
		int side{};
		int above{}, below{}; // wires to the far side
		float y{};
	};
	std::map<std::string, Neighbor> found;
	for(const auto& pin : center.pins)
		for(size_t i = 0; i < pin.links.size(); i++) {
			auto chip = info(pin.links[i].chip);
			if(!chip || chip == &center) continue;
			auto& n = found[chip->name];
			n.chip = chip;
			n.links[!pin.left]++;
			n.rank = std::min(n.rank, i);
			n.pin_y += pin_pos(center, pin).y;
		}
	std::vector<Neighbor*> order;
	for(auto& [name, n] : found) {
		n.pin_y /= n.links[0] + n.links[1];
		n.side = name == previous && previous_side ? previous_side : n.links[0] >= n.links[1] ? -1 : 1;
		order.push_back(&n);
	}
	// where we came from, then at least one for every pin
	std::stable_sort(order.begin(), order.end(), [&](const Neighbor* a, const Neighbor* b) {
		bool pa = a->chip->name == previous, pb = b->chip->name == previous;
		if(pa != pb) return pa;
		if(a->rank != b->rank) return a->rank < b->rank;
		return a->links[0] + a->links[1] > b->links[0] + b->links[1];
	});
	const float name_height = 1.4f * ImGui::GetTextLineHeight();
	auto index = [](int side) { return side > 0 ? 1 : 0; };
	std::vector<Neighbor*> columns[2];
	std::map<std::string, Neighbor*> placed;
	float height[2]{};
	for(auto n : order) {
		float h = (2 * half_height(*n->chip) + name_height) * NEIGHBOR_SCALE + 1.5f * em;
		auto& used = height[index(n->side)];
		if(used > 0 && used + h > layout_height) continue;
		used += h;
		columns[index(n->side)].push_back(n);
		placed[n->chip->name] = n;
	}

	// Labels and wires
	Scene scene{ .chip = center.name };
	float label_width[2]{};
	int inputs = 0, outputs = 0;
	for(const auto& pin : center.pins) {
		Label label{ .pin = pin.number, .more_color = COLOR_LINK };
		if(!pin.nets.empty()) label.net = pin.nets[0];
		size_t hidden = 0;
		for(const auto& link : pin.links) {
			if(placed.contains(link.chip)) continue;
			hidden++;
			label.more = link_text(center, link);
			if(is_supply(link.chip)) label.more_color = COLOR_SUPPLY;
		}
		if(pin.open) label.more = "open", label.more_color = COLOR_OPEN;
		if(hidden > 1 || (hidden == 1 && pin.links.size() > 1)) label.more = std::format("+{}", hidden);
		label.clickable = std::any_of(pin.links.begin(), pin.links.end(), [&](const PinRef& link) { return info(link.chip); });

		float width = text_width(label.net) + text_width(label.more) + (label.net.empty() || label.more.empty() ? 0 : .6f * em);
		if(width > 0) {
			width += .5f * em;
			scene.labels.push_back(label);
		}
		label_width[!pin.left] = std::max(label_width[!pin.left], width);

		// shades of blue and orange, so that neighboring wires can be told apart
		int shade = pin.type == output_pin ? outputs++ : inputs++;
		ImU32 color = pin.type == output_pin ? ImColor::HSV(.06f + .035f * (shade % 4), .75f, 1) : ImColor::HSV(.5f + .045f * (shade % 5), .55f, 1);
		for(const auto& link : pin.links) {
			auto it = placed.find(link.chip);
			if(it == placed.end()) continue;
			auto& n = *it->second;
			auto other = n.chip->find(link.pin);
			if(!other) continue;
			Wire wire{ .pin = pin.number, .other = link, .color = color };
			wire.start = half_width(center) + pin_space() + width;
			wire.around = n.side != (pin.left ? -1 : 1);
			wire.behind = other->left == (n.side < 0);
			if(wire.behind) {
				bool top = pin_pos(*n.chip, *other).y < 0;
				int i = top ? n.above++ : n.below++;
				float edge = half_height(*n.chip) * NEIGHBOR_SCALE + .5f * em + i * track;
				wire.behind_y = top ? -edge : edge + name_height * NEIGHBOR_SCALE;
				wire.behind_track = n.side * ((half_width(*n.chip) + pin_space()) * NEIGHBOR_SCALE + (n.above + n.below) * track);
			}
			scene.wires.push_back(wire);
		}
	}

	// Columns, in the order of the pins to avoid crossings
	for(auto& column : columns) {
		std::stable_sort(column.begin(), column.end(), [](const Neighbor* a, const Neighbor* b) { return a->pin_y < b->pin_y; });
		float total = 0;
		auto top = [&](const Neighbor& n) { return .75f * em + n.above * track; };
		auto bottom = [&](const Neighbor& n) { return name_height * NEIGHBOR_SCALE + .75f * em + n.below * track; };
		for(auto n : column) total += top(*n) + 2 * half_height(*n->chip) * NEIGHBOR_SCALE + bottom(*n);
		float y = -.5f * total;
		for(auto n : column) {
			y += top(*n) + half_height(*n->chip) * NEIGHBOR_SCALE;
			n->y = y;
			y += half_height(*n->chip) * NEIGHBOR_SCALE + bottom(*n);
		}
		height[&column - columns] = total;
	}

	// Every pin gets its own vertical track, shared by the branches. Sorted so that wires in the same direction don't cross.
	struct Track { int pin; bool around; float from, to; int count; };
	std::vector<Track> tracks[2];
	auto add_track = [&](int side, int pin, bool around, float from, float to) {
		auto& list = tracks[index(side)];
		auto it = std::find_if(list.begin(), list.end(), [&](const Track& t) { return t.pin == pin && t.around == around; });
		if(it == list.end()) list.push_back({ pin, around, from, to, 1 });
		else it->to += to, it->count++;
	};
	std::vector<int> arounds[2]; // pins with a wire above and below the chip
	auto entry_y = [&](const Wire& w) {
		const auto& n = *placed[w.other.chip];
		return n.y + (w.behind ? w.behind_y : pin_pos(*n.chip, *n.chip->find(w.other.pin)).y * NEIGHBOR_SCALE);
	};
	for(auto& w : scene.wires) {
		const auto& pin = *center.find(w.pin);
		const int side = pin.left ? -1 : 1;
		const float y = pin_pos(center, pin).y;
		if(w.around) {
			bool above = y < 0;
			auto& list = arounds[!above];
			auto it = std::find(list.begin(), list.end(), w.pin);
			int i = int(it - list.begin());
			if(it == list.end()) list.push_back(w.pin);
			float edge = half_height(center) + .8f * em + i * track;
			w.around_y = above ? -edge : edge + name_height;
			add_track(side, w.pin, false, y, w.around_y);
			add_track(-side, w.pin, true, w.around_y, entry_y(w));
		} else
			add_track(side, w.pin, false, y, entry_y(w));
	}
	for(auto& list : tracks)
		std::stable_sort(list.begin(), list.end(), [](const Track& a, const Track& b) {
			bool up_a = a.to / a.count < a.from, up_b = b.to / b.count < b.from;
			if(up_a != up_b) return up_a;
			return up_a ? a.from < b.from : a.from > b.from;
		});
	auto track_x = [&](int side, int pin, bool around) {
		const auto& list = tracks[index(side)];
		auto i = std::find_if(list.begin(), list.end(), [&](const Track& t) { return t.pin == pin && t.around == around; }) - list.begin();
		return side * (half_width(center) + pin_space() + label_width[index(side)] + (i + 1) * track);
	};
	for(auto& w : scene.wires) {
		const int side = center.find(w.pin)->left ? -1 : 1;
		w.track = track_x(side, w.pin, false);
		if(w.around) w.around_track = track_x(-side, w.pin, true);
	}
	// a dot where a branch leaves the vertical line in the middle
	for(auto& w : scene.wires) {
		float from = w.around ? w.around_y : pin_pos(center, *center.find(w.pin)).y, low = from, high = from, y = entry_y(w);
		for(const auto& o : scene.wires)
			if(o.pin == w.pin && o.around == w.around)
				low = std::min(low, entry_y(o)), high = std::max(high, entry_y(o));
		w.dot = y > low + 1 && y < high - 1;
	}

	// Place the chips
	ImVec2 extent(0, std::max(half_height(center) + 2 * name_height, .5f * std::max(height[0], height[1])));
	for(int side : { -1, 1 }) {
		const float inner = half_width(center) + pin_space() + label_width[index(side)] + (tracks[index(side)].size() + 1) * track + pin_space() * NEIGHBOR_SCALE;
		extent.x = std::max(extent.x, half_width(center) + pin_space() + label_width[index(side)]);
		for(auto n : columns[index(side)]) {
			const float half = half_width(*n->chip) * NEIGHBOR_SCALE;
			const ImVec2 target = origin + ImVec2(side * (inner + half), n->y);
			auto [it, is_new] = nodes.try_emplace(n->chip->name);
			auto& node = it->second;
			if(is_new) node.pos = target + ImVec2(side * 3 * em, 0), node.scale = NEIGHBOR_SCALE;
			node.target = target;
			node.scale_target = NEIGHBOR_SCALE;
			node.visible = true;
			extent.x = std::max(extent.x, inner + 2 * half + pin_space() * NEIGHBOR_SCALE + (n->above + n->below + 1) * track);
		}
	}

	if(!scenes.empty() && scenes.back().chip == scene.chip) { // same chip, but e.g. the window was resized
		scene.alpha = scenes.back().alpha;
		scenes.pop_back();
	}
	scenes.push_back(std::move(scene));

	zoom_fit = std::clamp(std::min(canvas_size.x / (2 * extent.x + em), canvas_size.y / (2 * extent.y + em)), .6f, 1.f);
	if(!zoom_manual) zoom_target = zoom_fit;
}

std::vector<ImVec2> SchematicView::route(const Scene& scene, const Wire& w) const {
	auto a = nodes.find(scene.chip), b = nodes.find(w.other.chip);
	if(a == nodes.end() || b == nodes.end()) return {};
	const auto& from = *info(scene.chip);
	const auto& to = *info(w.other.chip);
	const auto& from_pin = *from.find(w.pin);
	const auto& to_pin = *to.find(w.other.pin);
	const ImVec2 center = a->second.pos, other = b->second.pos;
	const float scale = b->second.scale;

	const float y = center.y + pin_pos(from, from_pin).y * a->second.scale;
	std::vector<ImVec2> points{ { center.x + (from_pin.left ? -w.start : w.start), y }, { center.x + w.track, y } };
	auto vertical = [&](float y) { points.push_back({ points.back().x, y }); };
	auto horizontal = [&](float x) { points.push_back({ x, points.back().y }); };
	if(w.around) {
		vertical(center.y + w.around_y);
		horizontal(center.x + w.around_track);
	}
	if(w.behind) {
		vertical(other.y + w.behind_y);
		horizontal(other.x + w.behind_track);
	}
	ImVec2 end = pin_pos(to, to_pin) + ImVec2(to_pin.left ? -pin_space() : pin_space(), 0);
	vertical(other.y + end.y * scale);
	horizontal(other.x + end.x * scale);
	return points;
}

//
// Navigation
//
void SchematicView::push(const View& view, ImVec2 direction) {
	history.resize(current + 1);
	history.push_back(view);
	go(current + 1, direction);
}

void SchematicView::go(int index, ImVec2 direction) {
	if(index < 0 || index >= (int)history.size()) return;
	const auto& chip = history[index].chip;
	if(!scenes.empty() && scenes.back().chip != chip) {
		// The chip we leave becomes a neighbor. It stays on the side where it is
		previous = scenes.back().chip;
		auto from = nodes.find(previous), to = nodes.find(chip);
		float dx = from != nodes.end() && to != nodes.end() ? from->second.target.x - to->second.target.x : -direction.x;
		previous_side = dx < 0 ? -1 : dx > 0 ? 1 : 0;
	}
	current = index;
	spawn_direction = direction;
	zoom_anchor = {}; // or a zoom in progress would move the target
	flash = 1;
	mouse_rests = true;
	layout_needed = true;
}

void SchematicView::center_view() {
	camera_target = nodes[history[current].chip].target;
	zoom_manual = false;
	zoom_target = zoom_fit;
	zoom_anchor = {};
}

void SchematicView::select(const std::string& chip, int pin) {
	if(!info(chip)) return;
	if(current >= 0 && history[current].chip == chip) {
		history[current].pin = pin;
		go(current, {});
	} else
		push({ chip, pin }, { 0, 1 });
}

void SchematicView::follow(int from_pin, const PinRef& to) {
	if(!info(to.chip) || current < 0) return;
	if(history[current].chip == to.chip) { // feedback
		select(to.chip, to.pin);
		return;
	}
	auto pin = info(history[current].chip)->find(from_pin);
	if(pin) history[current].pin = pin->number; // Back returns to where we left
	push({ to.chip, to.pin }, { pin && pin->left ? -1.f : 1.f, 0 });
}

// Exponential easing: frame rate independent, and can be interrupted at any time without a jerk
void SchematicView::animate() {
	float dt = std::min(ImGui::GetIO().DeltaTime, .05f); // don't skip the animation after a long frame
	auto approach = [dt](float& value, float target, float speed, float epsilon) {
		value += (target - value) * (1 - std::exp(-dt * speed));
		if(std::abs(target - value) < epsilon) value = target;
	};
	auto move = [&](ImVec2& value, ImVec2 target) {
		approach(value.x, target.x, MOVE_SPEED, .1f);
		approach(value.y, target.y, MOVE_SPEED, .1f);
	};
	move(camera, camera_target);

	// zoom around the mouse
	float old_zoom = zoom;
	approach(zoom, zoom_target, ZOOM_SPEED, .001f);
	auto shift = zoom_anchor * (1 / old_zoom - 1 / zoom);
	camera += shift;
	camera_target += shift;

	flash = std::max(0.f, flash - dt * 1.2f);

	for(auto& [name, n] : nodes) {
		move(n.pos, n.target);
		approach(n.scale, n.scale_target, MOVE_SPEED, .001f);
		approach(n.alpha, n.visible ? 1.f : 0.f, FADE_SPEED, .02f);
	}
	std::erase_if(nodes, [](const auto& n) { return !n.second.visible && n.second.alpha == 0; });
	for(auto& s : scenes)
		approach(s.alpha, &s == &scenes.back() ? 1.f : 0.f, FADE_SPEED, .02f);
	std::erase_if(scenes, [&](const Scene& s) { return &s != &scenes.back() && s.alpha == 0; });
}

//
// Drawing
//
void SchematicView::draw() {
	animate();
	draw_toolbar();
	draw_canvas();
	draw_menus();
}

void SchematicView::draw_toolbar() {
	bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
	bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows);
	auto& io = ImGui::GetIO();
	bool back = (hovered && ImGui::IsMouseClicked(3)) || (focused && io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_LeftArrow));
	bool forward = (hovered && ImGui::IsMouseClicked(4)) || (focused && io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_RightArrow));

	ImGui::BeginDisabled(current <= 0);
	back |= ImGui::Button("<");
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Back (Alt+Left)");
	ImGui::SameLine();
	ImGui::BeginDisabled(current + 1 >= (int)history.size());
	forward |= ImGui::Button(">");
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Forward (Alt+Right)");
	if(back) go(current - 1, { 0, -1 });
	if(forward) go(current + 1, { 0, 1 });

	ImGui::SameLine();
	if(ImGui::Button("Find...") || (focused && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F)))
		ImGui::OpenPopup("find");
	ImGui::SetItemTooltip("Find a chip, type or net (Ctrl+F)");
	draw_search();

	ImGui::SameLine();
	ImGui::BeginDisabled(current < 0);
	if(ImGui::Button("Center")) center_view();
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Center the chip and reset the zoom (double-click the background)");

	if(current < 0) return;
	auto pin = info(history[current].chip)->find(history[current].pin);
	if(!pin) return;
	ImGui::SameLine();
	ImGui::BeginDisabled(!can_trace(*pin));
	if(ImGui::Button("Trace pin") && on_trace)
		on_trace(pin->driver);
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(describe({ history[current].chip, pin->number }).c_str());
}

void SchematicView::draw_search() {
	float em = ImGui::GetFontSize();
	ImGui::SetNextWindowSize({ 26 * em, 24 * em });
	if(!ImGui::BeginPopup("find")) return;

	if(ImGui::IsWindowAppearing()) {
		search.clear();
		ImGui::SetKeyboardFocusHere();
	}
	char buffer[128];
	snprintf(buffer, sizeof(buffer), "%s", search.c_str());
	ImGui::SetNextItemWidth(-FLT_MIN);
	bool enter = ImGui::InputTextWithHint("##search", "Chip, type or net", buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue);
	search = buffer;

	struct Match { const ChipInfo* chip; int pin; std::string net; int rank; };
	std::vector<Match> matches;
	for(const auto& name : sorted_chips) {
		const auto& chip = chips[name];
		if(contains(name, search) || contains(chip.type, search)) {
			// exact name, with or without board, first
			bool exact = !search.empty() && name.size() >= search.size() && contains(name.substr(name.size() - search.size()), search)
				&& (name.size() == search.size() || name[name.size() - search.size() - 1] == '.');
			matches.push_back({ &chip, 0, "", exact ? 0 : 1 });
		}
		if(search.empty()) continue;
		for(const auto& pin : chip.pins)
			if(pin.driver == PinRef{ name, pin.number })
				for(const auto& net : pin.nets)
					if(contains(net, search))
						matches.push_back({ &chip, pin.number, net, net.size() == search.size() ? 0 : 1 });
	}
	std::stable_sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) { return a.rank < b.rank; });

	const Match* chosen = enter && !matches.empty() ? &matches[0] : nullptr;
	if(ImGui::BeginChild("matches")) {
		ImGuiListClipper clipper;
		clipper.Begin((int)matches.size());
		while(clipper.Step())
			for(int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
				const auto& m = matches[i];
				ImGui::PushID(i);
				if(ImGui::Selectable("##match", i == 0 && !search.empty())) chosen = &m;
				ImGui::SameLine(0, 0);
				ImGui::TextUnformatted((m.pin ? std::format("{}.{}", m.chip->name, pin_number(m.pin)) : m.chip->name).c_str());
				ImGui::SameLine(9 * em);
				ImGui::TextDisabled("%s", m.chip->type.c_str());
				if(m.pin) {
					ImGui::SameLine(14 * em);
					ImGui::PushStyleColor(ImGuiCol_Text, COLOR_NET);
					ImGui::TextUnformatted(m.net.c_str());
					ImGui::PopStyleColor();
				}
				ImGui::PopID();
			}
		if(matches.empty()) ImGui::TextDisabled("Nothing found");
	}
	ImGui::EndChild();
	if(chosen) {
		select(chosen->chip->name, chosen->pin);
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
}

void SchematicView::draw_canvas() {
	ImVec2 origin = ImGui::GetCursorScreenPos();
	canvas_size = ImGui::GetContentRegionAvail();
	canvas_size = { std::max(canvas_size.x, 50.f), std::max(canvas_size.y, 50.f) };
	canvas_center = origin + canvas_size * .5f;

	bool clicked = ImGui::InvisibleButton("canvas", canvas_size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
	bool hovered = ImGui::IsItemHovered();
	auto draw_list = ImGui::GetWindowDrawList();
	if(current < 0) {
		const char* text = "Click a signal in the Debugger, or use Find";
		draw_list->AddText(canvas_center - ImGui::CalcTextSize(text) * .5f, ImGui::GetColorU32(ImGuiCol_TextDisabled), text);
		return;
	}

	if(layout_needed) {
		layout();
		camera_target = nodes[history[current].chip].target;
	} else if(available_height() != layout_height || canvas_size.x != layout_width)
		layout();

	auto& io = ImGui::GetIO();
	if(ImGui::IsItemActive()) {
		for(auto button : { ImGuiMouseButton_Left, ImGuiMouseButton_Middle })
			if(ImGui::IsMouseDragging(button)) {
				// the content sticks to the mouse, no easing
				camera -= (dragged ? io.MouseDelta : ImGui::GetMouseDragDelta(button)) / zoom;
				camera_target = camera;
				dragged = true;
			}
	} else if(!clicked)
		dragged = false;
	if(hovered && io.MouseWheel != 0) {
		zoom_manual = true;
		zoom_target = std::clamp(zoom_target * std::pow(1.15f, io.MouseWheel), MIN_ZOOM, MAX_ZOOM);
		zoom_anchor = io.MousePos - canvas_center;
	}

	draw_list->PushClipRect(origin, origin + canvas_size, true);
	// chips gliding past below a resting mouse don't light up
	if(io.MouseDelta.x != 0 || io.MouseDelta.y != 0 || flash < .5f) mouse_rests = false;
	const bool interactive = hovered && !dragged && !mouse_rests;
	const auto& center = history[current].chip;
	Hit new_hit;
	auto take = [&](const Hit& h) { if(h.type != Hit::nothing) new_hit = h; }; // what's drawn last is on top
	for(const auto& s : scenes) take(draw_wires(s, interactive && &s == &scenes.back()));
	for(const auto& [name, node] : nodes)
		if(name != center) take(draw_node(name, node, interactive && node.visible));
	take(draw_node(center, nodes[center], interactive));
	for(const auto& s : scenes) take(draw_labels(s, interactive && &s == &scenes.back()));
	draw_list->PopClipRect();

	hover_time = new_hit == hit && hit.type != Hit::nothing ? hover_time + io.DeltaTime : 0;
	hit = new_hit;
	if(hit.type != Hit::nothing) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
	if(hover_time > TOOLTIP_DELAY) draw_tooltip();

	if(clicked && !dragged && hit.type != Hit::nothing) {
		if(ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
			menu_pin = hit.other.pin ? hit.other : hit.ref;
			ImGui::OpenPopup("pin menu");
		} else if(ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
			switch(hit.type) {
			case Hit::pin:
				history[current].pin = hit.ref.pin;
				break;
			case Hit::label: {
				history[current].pin = hit.ref.pin;
				const auto& links = info(center)->find(hit.ref.pin)->links;
				if(links.size() == 1)
					follow(hit.ref.pin, links[0]);
				else {
					menu_pin = hit.ref;
					ImGui::OpenPopup("links");
				}
				break;
			}
			default:
				// beside the pins: arrive at the one that is connected
				follow(hit.ref.pin, hit.other.pin ? hit.other : info(center)->find(hit.ref.pin)->links[0]);
			}
		}
	}
	if(hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
		// the first click may have moved a chip away from the mouse, that isn't a double-click on the background
		const bool background = hit.type == Hit::nothing;
		if(background && background_click && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) center_view();
		background_click = background;
	}
}

void SchematicView::draw_tooltip() {
	if(!ImGui::BeginTooltip()) return;
	auto show_nets = [&](const PinRef& ref) {
		auto pin = info(ref.chip)->find(ref.pin);
		if(!pin) return;
		ImGui::PushStyleColor(ImGuiCol_Text, COLOR_NET);
		for(const auto& net : pin->nets) ImGui::TextUnformatted(net.c_str());
		ImGui::PopStyleColor();
	};
	if(hit.type == Hit::neighbor) {
		ImGui::TextUnformatted(describe(hit.other).c_str());
		show_nets(hit.other);
	} else {
		auto pin = info(hit.ref.chip)->find(hit.ref.pin);
		ImGui::TextUnformatted(describe(hit.ref).c_str());
		if(hit.type == Hit::wire)
			ImGui::BulletText("%s", describe(hit.other).c_str());
		else {
			if(pin->open) ImGui::TextDisabled("not connected, the emulation ties it to GND");
			constexpr size_t MAX_LINES = 12;
			for(size_t i = 0; i < std::min(pin->links.size(), MAX_LINES); i++)
				ImGui::BulletText("%s", describe(pin->links[i]).c_str());
			if(pin->links.size() > MAX_LINES) ImGui::TextDisabled("+%d more", int(pin->links.size() - MAX_LINES));
		}
		show_nets(hit.ref);
	}
	ImGui::EndTooltip();
}

void SchematicView::draw_text(ImVec2 world, float scale, ImU32 color, float alpha, const std::string& text) const {
	float size = ImGui::GetFontSize() * scale * zoom;
	auto p = to_screen(world);
	ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), size, { p.x, p.y - .5f * size }, with_alpha(color, alpha), text.c_str(), text.c_str() + text.size());
}

SchematicView::Hit SchematicView::draw_wires(const Scene& scene, bool interactive) {
	Hit result;
	auto draw_list = ImGui::GetWindowDrawList();
	const auto mouse = ImGui::GetIO().MousePos;
	const bool is_current = &scene == &scenes.back();
	// the wires under the mouse stand out, or those of the selected pin
	auto highlighted = [&](const Wire& w) {
		if(!is_current) return false;
		switch(hit.type) {
		case Hit::nothing: return w.pin == history[current].pin;
		case Hit::wire: return w.pin == hit.ref.pin && w.other == hit.other;
		case Hit::neighbor: return w.other.chip == hit.other.chip && (!hit.other.pin || hit.other.pin == w.other.pin || !std::any_of(scene.wires.begin(), scene.wires.end(), [&](const Wire& o) { return o.other == hit.other; }));
		default: return w.pin == hit.ref.pin;
		}
	};
	float nearest = 5;
	for(bool top : { false, true }) // highlighted ones last
		for(const auto& w : scene.wires) {
			bool highlight = highlighted(w);
			if(highlight != top) continue;
			auto points = route(scene, w);
			if(points.empty()) continue;
			for(auto& p : points) p = to_screen(p);

			float alpha = scene.alpha * std::min(nodes[scene.chip].alpha, nodes[w.other.chip].alpha);
			if(is_current && hit.type != Hit::nothing && !highlight) alpha *= .45f;
			ImU32 color = with_alpha(w.color, alpha * (highlight ? 1 : .8f));

			draw_list->PathLineTo(points[0]);
			for(size_t i = 1; i + 1 < points.size(); i++) { // rounded corners
				auto towards = [&](ImVec2 other) {
					auto d = other - points[i];
					float length = std::sqrt(d.x * d.x + d.y * d.y);
					return length > 0 ? points[i] + d * (std::min(4 * zoom, .5f * length) / length) : points[i];
				};
				draw_list->PathLineTo(towards(points[i - 1]));
				draw_list->PathBezierQuadraticCurveTo(points[i], towards(points[i + 1]), 4);
			}
			draw_list->PathLineTo(points.back());
			draw_list->PathStroke(color, 0, highlight ? std::max(2.f, 2 * zoom) : std::max(1.f, zoom));
			if(w.dot) draw_list->AddCircleFilled(points[w.around ? 4 : 2], 3 * zoom, color);

			if(interactive)
				for(size_t i = 1; i < points.size(); i++) {
					auto d = mouse - ImLineClosestPoint(points[i - 1], points[i], mouse);
					if(float distance = std::sqrt(d.x * d.x + d.y * d.y); distance < nearest) {
						nearest = distance;
						result = { Hit::wire, { scene.chip, w.pin }, w.other };
					}
				}
		}
	return result;
}

SchematicView::Hit SchematicView::draw_labels(const Scene& scene, bool interactive) {
	Hit result;
	auto it = nodes.find(scene.chip);
	if(it == nodes.end()) return result;
	const auto& node = it->second;
	const auto& chip = *info(scene.chip);
	const float em = ImGui::GetFontSize();
	for(const auto& label : scene.labels) {
		const auto& pin = *chip.find(label.pin);
		const ImVec2 p = node.pos + ImVec2(0, pin_pos(chip, pin).y * node.scale);
		float x = half_width(chip) + pin_space();
		const float begin = x;
		auto add = [&](const std::string& s, ImU32 color) {
			if(s.empty()) return;
			float w = text_width(s);
			draw_text(p + ImVec2(pin.left ? -x - w : x, 0), 1, color, scene.alpha * node.alpha, s);
			x += w + .6f * em;
		};
		add(label.net, COLOR_NET);
		add(label.more, label.more_color);

		const float end = x - .6f * em, half_row = .5f * row_height();
		const ImVec2 min = to_screen(p + ImVec2(pin.left ? -end : begin, -half_row)), max = to_screen(p + ImVec2(pin.left ? -begin : end, half_row));
		if(interactive && ImGui::IsMouseHoveringRect(min, max)) {
			result = { label.clickable ? Hit::label : Hit::pin, { scene.chip, pin.number }, {} };
			if(label.clickable) {
				float y = to_screen(p + ImVec2(0, .5f * em)).y;
				ImGui::GetWindowDrawList()->AddLine({ min.x, y }, { max.x, y }, with_alpha(COLOR_LINK, scene.alpha));
			}
		}
	}
	return result;
}

SchematicView::Hit SchematicView::draw_node(const std::string& name, const Node& node, bool interactive) {
	Hit result;
	auto draw_list = ImGui::GetWindowDrawList();
	const auto& chip = *info(name);
	const auto& scene = scenes.back();
	const bool is_center = name == scene.chip;
	const float em = ImGui::GetFontSize();
	const float row = row_height();
	const float alpha = node.alpha;

	// coordinates are relative to the chip
	auto world = [&](float x, float y) { return node.pos + ImVec2(x, y) * node.scale; };
	auto at = [&](float x, float y) { return to_screen(world(x, y)); };
	auto text = [&](float x, float y, ImU32 color, const std::string& s) { draw_text(world(x, y), node.scale, color, alpha, s); };
	auto hovering = [&](ImVec2 min, ImVec2 max) { return interactive && ImGui::IsMouseHoveringRect(min, max); };

	const ImVec2 size(half_width(chip), half_height(chip));
	const bool hover_chip = hovering(at(-size.x, -size.y), at(size.x, size.y + 1.4f * em));
	const Wire* connected = nullptr; // any wire to this neighbor
	if(!is_center)
		for(const auto& w : scene.wires)
			if(w.other.chip == name && !connected) connected = &w;
	if(hover_chip && connected) result = { Hit::neighbor, { scene.chip, connected->pin }, connected->other };

	const bool highlight = !is_center && hit.type != Hit::nothing && hit.other.chip == name;
	const float rounding = 3 * zoom;
	draw_list->AddRectFilled(at(-size.x, -size.y), at(size.x, size.y), with_alpha(highlight ? IM_COL32(45, 55, 75, 240) : IM_COL32(28, 32, 40, 240), alpha), rounding);
	draw_list->AddRect(at(-size.x, -size.y), at(size.x, size.y), with_alpha(is_center || highlight ? IM_COL32_WHITE : IM_COL32(150, 150, 150, 255), alpha), rounding, 0, is_center ? std::max(1.f, 1.5f * zoom) : 1.f);
	if(!chip.type.empty()) {
		draw_list->PathArcTo(at(0, -size.y), .4f * em * zoom * node.scale, 0, 3.14159265f); // notch
		draw_list->PathStroke(with_alpha(IM_COL32(200, 200, 200, 255), alpha));
		text(-.5f * text_width(chip.type), 0, IM_COL32_WHITE, chip.type);
	}
	text(-.5f * text_width(chip.name), size.y + .7f * em, IM_COL32_WHITE, chip.name);

	for(const auto& pin : chip.pins) {
		const float dir = pin.left ? -1.f : 1.f;
		const float y = pin_pos(chip, pin).y;
		ImU32 color = COLOR_UNUSED;
		switch(pin.type) {
		case input_pin: color = COLOR_INPUT; break;
		case output_pin: color = COLOR_OUTPUT; break;
		case vcc: case gnd: color = COLOR_SUPPLY; break;
		default: break;
		}

		const float inner = size.x * .45f, outer = size.x + pin_space();
		const ImVec2 min = at(pin.left ? -outer : inner, y - .5f * row), max = at(pin.left ? -inner : outer, y + .5f * row);
		const PinRef ref{ name, pin.number };
		const bool hover = hovering(min, max);
		if(hover) {
			if(is_center) result = { Hit::pin, ref, {} };
			else if(connected) {
				result = { Hit::neighbor, { scene.chip, connected->pin }, ref };
				for(const auto& w : scene.wires)
					if(w.other == ref) result.ref.pin = w.pin;
			}
		}
		const bool selected = is_center && pin.number == history[current].pin;
		const bool linked = hit.type == Hit::wire && (hit.other == ref || hit.ref == ref);
		if(selected) draw_list->AddRectFilled(min, max, with_alpha(IM_COL32(70, 110, 190, 255), alpha * (.35f + .55f * flash * flash)), rounding);
		else if(hover || linked) draw_list->AddRectFilled(min, max, with_alpha(IM_COL32(255, 255, 255, 35), alpha), rounding);

		text(pin.left ? -size.x + .4f * em : size.x - .4f * em - text_width(pin.name), y, color, pin.name);
		auto number = pin_number(pin.number);
		text(pin.left ? -size.x - .3f * em - text_width(number) : size.x + .3f * em, y, COLOR_UNUSED, number);

		if(!pin.links.empty() && (pin.type == input_pin || pin.type == output_pin)) { // arrow in signal direction
			const float a = .27f * em, d = pin.type == input_pin ? -dir : dir;
			const float middle = dir * (outer - .55f * em);
			draw_list->AddTriangleFilled(at(middle + d * a, y), at(middle - d * a, y + d * a), at(middle - d * a, y - d * a), with_alpha(color, alpha));
		}
	}
	return result;
}

void SchematicView::draw_menus() {
	auto chip = info(menu_pin.chip);
	auto pin = chip ? chip->find(menu_pin.pin) : nullptr;
	if(!pin) return;

	ImGui::SetNextWindowSizeConstraints({ 0, 0 }, { FLT_MAX, 20 * ImGui::GetTextLineHeightWithSpacing() });
	if(ImGui::BeginPopup("links")) {
		for(const auto& link : pin->links) {
			ImGui::PushID(&link);
			if(ImGui::Selectable(describe(link).c_str(), false, info(link.chip) ? 0 : ImGuiSelectableFlags_Disabled))
				follow(pin->number, link);
			ImGui::PopID();
		}
		ImGui::EndPopup();
	}

	if(ImGui::BeginPopup("pin menu")) {
		ImGui::TextDisabled("%s", describe(menu_pin).c_str());
		if(ImGui::MenuItem("Trace", nullptr, false, can_trace(*pin)) && on_trace)
			on_trace(pin->driver);
		if(ImGui::MenuItem("Copy name"))
			ImGui::SetClipboardText(std::format("{},{}", menu_pin.chip, menu_pin.pin).c_str());
		ImGui::EndPopup();
	}
}
