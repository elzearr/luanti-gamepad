// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "gui/focusnavigator.h"

#include "client/keycode.h"
#include "catch.h"

#include <Keycodes.h>

namespace {

SEvent makeButtonEvent(GamepadButton button, bool pressed_down)
{
	SEvent event;
	event.EventType = EET_GAMEPAD_BUTTON_EVENT;
	event.GamepadButtonEvent.Button = button;
	event.GamepadButtonEvent.PressedDown = pressed_down;
	return event;
}

SEvent makeAxisEvent(GamepadAxis axis, s16 value)
{
	SEvent event;
	event.EventType = EET_GAMEPAD_AXIS_EVENT;
	event.GamepadAxisEvent.Axis = axis;
	event.GamepadAxisEvent.Value = value;
	return event;
}

// Bindings mirroring the shipped defaults: D-pad buttons plus left stick
// axes for movement, South activates, East goes back; West/North are the
// container right-click/wheel-down actions, LT (axis 4 plus side) is the
// Shift quick-move action and LB/RB cycle menu sections.
FocusNavBindings makeDefaultLikeBindings()
{
	FocusNavBindings bindings;
	bindings.up = { KeyPress("GAMEPAD_BUTTON_11"), KeyPress("GAMEPAD_AXIS_MINUS_1") };
	bindings.down = { KeyPress("GAMEPAD_BUTTON_12"), KeyPress("GAMEPAD_AXIS_PLUS_1") };
	bindings.left = { KeyPress("GAMEPAD_BUTTON_13"), KeyPress("GAMEPAD_AXIS_MINUS_0") };
	bindings.right = { KeyPress("GAMEPAD_BUTTON_14"), KeyPress("GAMEPAD_AXIS_PLUS_0") };
	bindings.activate = { KeyPress("GAMEPAD_BUTTON_0") };
	bindings.back = { KeyPress("GAMEPAD_BUTTON_1") };
	bindings.right_click = { KeyPress("GAMEPAD_BUTTON_2") };
	bindings.wheel_down = { KeyPress("GAMEPAD_BUTTON_3") };
	bindings.shift_click = { KeyPress("GAMEPAD_AXIS_PLUS_4") };
	bindings.section_prev = { KeyPress("GAMEPAD_BUTTON_9") };
	bindings.section_next = { KeyPress("GAMEPAD_BUTTON_10") };
	return bindings;
}

}

TEST_CASE("spatial focus selection", "[focusnavigator]") {
	// 3x2 grid of centers, row-major: (0,0) (100,0) (200,0) / (0,100) (100,100) (200,100)
	const std::vector<v2s32> grid = {
		v2s32(0, 0), v2s32(100, 0), v2s32(200, 0),
		v2s32(0, 100), v2s32(100, 100), v2s32(200, 100),
	};

	// Empty list: never a valid index.
	CHECK(nextFocusSpatialIndex({}, v2s32(0, 0), 1, 0) == -1);
	CHECK(readingOrderFirst({}) == -1);

	// Plain steps along the grid.
	CHECK(nextFocusSpatialIndex(grid, grid[0], 1, 0) == 1);  // right
	CHECK(nextFocusSpatialIndex(grid, grid[2], -1, 0) == 1); // left
	CHECK(nextFocusSpatialIndex(grid, grid[0], 0, 1) == 3);  // down
	CHECK(nextFocusSpatialIndex(grid, grid[5], 0, -1) == 2); // up

	// Layout edges: nothing in the pressed half-plane, no wrap-around.
	CHECK(nextFocusSpatialIndex(grid, grid[2], 1, 0) == -1);  // rightmost, press right
	CHECK(nextFocusSpatialIndex(grid, grid[0], -1, 0) == -1); // leftmost, press left
	CHECK(nextFocusSpatialIndex(grid, grid[3], 0, 1) == -1);  // bottom row, press down

	// Aligned beats nearer-but-off-axis: pressing right from (0,0), the
	// aligned far candidate wins over the close diagonal one.
	const std::vector<v2s32> mixed = { v2s32(30, 50), v2s32(100, 0) };
	CHECK(nextFocusSpatialIndex(mixed, v2s32(0, 0), 1, 0) == 1);

	// Ties break toward the lower index: (50,25) and (100,0) both score 100.
	const std::vector<v2s32> tied = { v2s32(50, 25), v2s32(100, 0) };
	CHECK(nextFocusSpatialIndex(tied, v2s32(0, 0), 1, 0) == 0);

	// Co-located candidates never qualify (zero primary delta).
	const std::vector<v2s32> same = { v2s32(50, 50), v2s32(50, 50) };
	CHECK(nextFocusSpatialIndex(same, v2s32(50, 50), 1, 0) == -1);

	// Reading-order seed: topmost row first, then leftmost within the row.
	const std::vector<v2s32> messy = { v2s32(300, 10), v2s32(50, 400), v2s32(20, 10) };
	CHECK(readingOrderFirst(messy) == 2);
}

TEST_CASE("spatial selection: CEO main-menu scenario", "[focusnavigator]") {
	// Approximate model of the reported custom Name/Password/Port/Register
	// menu: links row above the Name field, Password to its right, Register
	// below, Server List region to the left. The rule must reproduce the
	// expected directions without any per-menu knowledge.
	const std::vector<v2s32> menu = {
		v2s32(200, 50),   // 0: links row (start sign / players / website)
		v2s32(200, 150),  // 1: Name field
		v2s32(400, 150),  // 2: Password field
		v2s32(200, 350),  // 3: Register button
		v2s32(50, 250),   // 4: Server List region
	};
	CHECK(nextFocusSpatialIndex(menu, menu[1], 0, 1) == 3);  // down -> Register
	CHECK(nextFocusSpatialIndex(menu, menu[1], 0, -1) == 0); // up -> links row
	CHECK(nextFocusSpatialIndex(menu, menu[1], 1, 0) == 2);  // right -> Password
	CHECK(nextFocusSpatialIndex(menu, menu[1], -1, 0) == 4); // left -> Server List

	// On the Server List region, up/down cycle rows (servers + refresh).
	const std::vector<v2s32> list = { v2s32(50, 200), v2s32(50, 260), v2s32(50, 400) };
	CHECK(nextFocusSpatialIndex(list, list[0], 0, 1) == 1);
	CHECK(nextFocusSpatialIndex(list, list[1], 0, -1) == 0);
}

TEST_CASE("focus axis stepper hysteresis", "[focusnavigator]") {
	SECTION("fires once per full excursion") {
		FocusAxisStepper stepper;
		CHECK(stepper.feed(0.6f));   // above fire threshold, armed -> step
		CHECK_FALSE(stepper.feed(0.6f)); // still held: disarmed, no repeat
		CHECK_FALSE(stepper.feed(0.4f)); // in the hysteresis band: stays disarmed
		CHECK_FALSE(stepper.feed(0.2f)); // back near center: re-arms
		CHECK(stepper.feed(0.6f));   // second excursion fires again
	}

	SECTION("small deflections never fire") {
		FocusAxisStepper stepper;
		CHECK_FALSE(stepper.feed(0.1f));
		CHECK_FALSE(stepper.feed(0.49f));
		CHECK(stepper.feed(0.5f)); // exactly at threshold fires
	}

	SECTION("reset re-arms") {
		FocusAxisStepper stepper;
		CHECK(stepper.feed(0.6f));
		stepper.reset();
		CHECK(stepper.feed(0.6f));
	}
}

TEST_CASE("focus nav button mapping", "[focusnavigator]") {
	auto bindings = makeDefaultLikeBindings();

	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::SOUTH, true), bindings)
			.action == FocusNavAction::Activate);
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::EAST, true), bindings)
			.action == FocusNavAction::Back);
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::DPAD_UP, true), bindings)
			.action == FocusNavAction::Up);
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::DPAD_DOWN, true), bindings)
			.action == FocusNavAction::Down);
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::DPAD_LEFT, true), bindings)
			.action == FocusNavAction::Left);
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::DPAD_RIGHT, true), bindings)
			.action == FocusNavAction::Right);

	// Unmapped buttons do nothing (NORTH/WEST/LB/RB are mapped now).
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::BACK, true), bindings)
			.action == FocusNavAction::None);
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::START, true), bindings)
			.action == FocusNavAction::None);

	// Releases must not re-trigger actions.
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::SOUTH, false), bindings)
			.action == FocusNavAction::None);
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::DPAD_UP, false), bindings)
			.action == FocusNavAction::None);

	// Non-gamepad events are ignored.
	SEvent key_event;
	key_event.EventType = EET_KEY_INPUT_EVENT;
	CHECK(matchFocusNavEvent(key_event, bindings).action == FocusNavAction::None);
}

TEST_CASE("focus nav axis mapping", "[focusnavigator]") {
	auto bindings = makeDefaultLikeBindings();

	// Left stick: axis 1 (Y) negative is up, positive is down.
	auto up = matchFocusNavEvent(makeAxisEvent(GamepadAxis::LEFTY, -20000), bindings);
	CHECK(up.action == FocusNavAction::Up);
	CHECK(up.axis_magnitude > 0.6f);
	CHECK(up.axis_magnitude < 0.62f);

	auto down = matchFocusNavEvent(makeAxisEvent(GamepadAxis::LEFTY, 20000), bindings);
	CHECK(down.action == FocusNavAction::Down);

	// Axis 0 (X) negative is left, positive is right.
	CHECK(matchFocusNavEvent(makeAxisEvent(GamepadAxis::LEFTX, -20000), bindings)
			.action == FocusNavAction::Left);
	CHECK(matchFocusNavEvent(makeAxisEvent(GamepadAxis::LEFTX, 20000), bindings)
			.action == FocusNavAction::Right);

	// Unbound axes do nothing.
	CHECK(matchFocusNavEvent(makeAxisEvent(GamepadAxis::RIGHTX, -20000), bindings)
			.action == FocusNavAction::None);

	// Activate/back are digital: axis events never match them even if the
	// binding lists contain only button presses.
	CHECK(matchFocusNavEvent(makeAxisEvent(GamepadAxis::LEFTY, -20000), bindings)
			.action != FocusNavAction::Activate);

	// Full deflection normalizes to 1.
	CHECK(focusNavAxisMagnitude(makeAxisEvent(GamepadAxis::LEFTY, -32768)) == 1.0f);
	CHECK(focusNavAxisMagnitude(makeAxisEvent(GamepadAxis::LEFTY, 32767)) == 1.0f);
	CHECK(focusNavAxisMagnitude(makeAxisEvent(GamepadAxis::LEFTY, 0)) == 0.0f);

	// Non-axis events have zero magnitude.
	CHECK(focusNavAxisMagnitude(makeButtonEvent(GamepadButton::SOUTH, true)) == 0.0f);
}

TEST_CASE("container action mapping", "[focusnavigator]") {
	auto bindings = makeDefaultLikeBindings();

	// West/North are digital container actions (right-click / wheel-down).
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::WEST, true), bindings)
			.action == FocusNavAction::RightClick);
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::NORTH, true), bindings)
			.action == FocusNavAction::WheelDown);

	// LT on the plus side (pulled) matches ShiftActivate with a magnitude.
	auto shift = matchFocusNavEvent(makeAxisEvent(GamepadAxis::LEFT_TRIGGER, 20000), bindings);
	CHECK(shift.action == FocusNavAction::ShiftActivate);
	CHECK(shift.axis_magnitude > 0.6f);

	// Container actions never fire on releases (the held-activation release
	// is handled separately in FocusNavigator::handleEvent).
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::WEST, false), bindings)
			.action == FocusNavAction::None);
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::NORTH, false), bindings)
			.action == FocusNavAction::None);
}

TEST_CASE("section cycling mapping", "[focusnavigator]") {
	auto bindings = makeDefaultLikeBindings();

	// LB/RB cycle the menu's sections; digital buttons only.
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::LEFT_SHOULDER, true), bindings)
			.action == FocusNavAction::SectionPrev);
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::RIGHT_SHOULDER, true), bindings)
			.action == FocusNavAction::SectionNext);

	// Releases never trigger.
	CHECK(matchFocusNavEvent(makeButtonEvent(GamepadButton::LEFT_SHOULDER, false), bindings)
			.action == FocusNavAction::None);
}

TEST_CASE("gamepad token parsing roundtrip", "[focusnavigator]") {
	// The navigation settings reuse the standard KeyPress name parser.
	CHECK(KeyPress("GAMEPAD_BUTTON_11").sym() == "GAMEPAD_BUTTON_11");
	CHECK(KeyPress("GAMEPAD_AXIS_MINUS_1").sym() == "GAMEPAD_AXIS_MINUS_1");
	CHECK(KeyPress("GAMEPAD_AXIS_PLUS_0").sym() == "GAMEPAD_AXIS_PLUS_0");

	// Parsed tokens compare equal to tokens built from real events, which is
	// what makes getKeySetting matching work.
	CHECK(KeyPress("GAMEPAD_BUTTON_11") == KeyPress(makeButtonEvent(GamepadButton::DPAD_UP, true).GamepadButtonEvent));
	CHECK(KeyPress("GAMEPAD_AXIS_MINUS_1") == KeyPress(makeAxisEvent(GamepadAxis::LEFTY, -100).GamepadAxisEvent));
}
