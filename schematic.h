#pragma once

#include <compare>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "imgui/imgui.h"
#include "circuit.h"

// Debugger window that shows one chip in the center, surrounded by the chips it is connected to.
// Clicking one of them moves it to the center and brings in its neighbors.
class SchematicView {
public:
	struct PinRef {
		std::string chip;
		int pin{};
		auto operator<=>(const PinRef&) const = default;
	};

	// called with the output pin that drives the signal
	std::function<void(const PinRef&)> on_trace;

	// Copies what's needed, so the circuit may be deleted afterwards. Call after every (re)build of the circuit.
	void set_circuit(const Circuit& circuit);
	// Go to a chip, e.g. when clicking on a trace
	void select(const std::string& chip, int pin);
	// Contents of the window, between ImGui::Begin and End
	void draw();

private:
	struct Pin {
		int number{};
		std::string name;
		ChipPinType type{ nc };
		bool left{};
		int row{};
		bool open{}; // unconnected input, the emulation ties it to GND
		std::vector<std::string> nets;
		std::vector<PinRef> links;
		PinRef driver; // output that drives this pin, or the pin itself
	};
	struct ChipInfo {
		std::string name, type;
		int rows{};
		std::vector<Pin> pins;
		const Pin* find(int number) const;
	};
	struct View { // history entry
		std::string chip;
		int pin{};
	};
	// Positions are in world coordinates, pixels at zoom 1. Everything eases towards its target.
	struct Node { // chip on screen. The ones that aren't in the current scene fade out
		ImVec2 pos, target;
		float scale{ 1 }, scale_target{ 1 };
		float alpha{};
		bool visible{};
	};
	// Connection between the current chip and a neighbor. The route is made of horizontal and vertical lines,
	// relative to one of the two chips, so it stays attached while they move.
	struct Wire {
		int pin{};
		PinRef other;
		float start{}; // x where it leaves the current chip, after the label
		float track{}; // x of the vertical line beside the current chip
		bool around{}; // the neighbor is on the other side of the current chip
		float around_y{}, around_track{};
		bool behind{}; // the pin is on the far side of the neighbor
		float behind_y{}, behind_track{};
		bool dot{}; // branches off
		ImU32 color{};
	};
	struct Label { // beside a pin of the current chip
		int pin{};
		std::string net, more;
		ImU32 more_color{};
		bool clickable{};
	};
	struct Scene { // the current chip with its connections, or an old one that fades out
		std::string chip;
		std::vector<Wire> wires;
		std::vector<Label> labels;
		float alpha{};
	};
	struct Hit { // what is under the mouse
		enum { nothing, pin, label, wire, neighbor } type{ nothing };
		PinRef ref;   // pin of the current chip
		PinRef other; // pin of the neighbor, the number is 0 beside the pins
		bool operator==(const Hit&) const = default;
	};

	std::map<std::string, ChipInfo> chips;
	std::vector<std::string> sorted_chips;

	std::vector<View> history;
	int current{ -1 };
	std::string previous;   // chip we came from, stays on its side
	int previous_side{};
	ImVec2 spawn_direction; // where a chip comes from that isn't on screen

	std::map<std::string, Node> nodes;
	std::vector<Scene> scenes; // the last one is the current one
	bool layout_needed{};
	float layout_height{}, layout_width{};

	ImVec2 camera, camera_target;
	float zoom{ 1 }, zoom_target{ 1 }, zoom_fit{ 1 };
	bool zoom_manual{};
	ImVec2 zoom_anchor; // relative to the center of the canvas
	ImVec2 canvas_size{ 600, 400 }, canvas_center;
	float flash{}; // highlights the pin after arriving
	std::string search;
	bool dragged{}, mouse_rests{};
	bool background_click{}; // the last click didn't hit anything
	PinRef menu_pin;
	Hit hit; // of the last frame, for highlighting
	float hover_time{}; // for the tooltip delay

	const ChipInfo* info(const std::string& chip) const;
	float row_height() const;
	float pin_space() const;
	float half_width(const ChipInfo& chip) const;
	float half_height(const ChipInfo& chip) const;
	ImVec2 pin_pos(const ChipInfo& chip, const Pin& pin) const; // relative to the chip
	std::string link_text(const ChipInfo& from, const PinRef& link) const;
	std::string describe(const PinRef& ref) const;
	static bool can_trace(const Pin& pin);

	void push(const View& view, ImVec2 direction);
	void follow(int from_pin, const PinRef& to);
	void go(int index, ImVec2 direction);
	void center_view();
	float available_height() const;
	void layout();
	void animate();
	std::vector<ImVec2> route(const Scene& scene, const Wire& wire) const;

	ImVec2 to_screen(ImVec2 world) const { return canvas_center + (world - camera) * zoom; }
	void draw_text(ImVec2 world, float scale, ImU32 color, float alpha, const std::string& text) const; // y is the middle
	void draw_toolbar();
	void draw_search();
	void draw_canvas();
	Hit draw_wires(const Scene& scene, bool interactive);
	Hit draw_labels(const Scene& scene, bool interactive);
	Hit draw_node(const std::string& name, const Node& node, bool interactive);
	void draw_tooltip();
	void draw_menus();
};
