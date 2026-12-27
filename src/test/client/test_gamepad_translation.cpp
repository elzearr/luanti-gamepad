// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "gui/focusnavigator.h"
#include "gui/modalMenu.h"

#include "catch.h"

#include <Keycodes.h>

namespace {

constexpr u32 LEFT_MASK = SDL_BUTTON_MASK(SDL_BUTTON_LEFT);
constexpr u32 RIGHT_MASK = SDL_BUTTON_MASK(SDL_BUTTON_RIGHT);

}

TEST_CASE("simulated mouse event fields", "[gamepad-translation]") {
	// The synthesized events must carry exactly the fields the inventory and
	// table state machines read: coordinates, Simulated flag (so real-input
	// tracking skips them), button masks for held-button detection, wheel
	// direction and Shift.

	v2s32 pos(123, 456);

	auto press = GUIModalMenu::makeSimulatedMouseEvent(pos, EMIE_LMOUSE_PRESSED_DOWN, LEFT_MASK);
	CHECK(press.EventType == EET_MOUSE_INPUT_EVENT);
	CHECK(press.MouseInput.X == 123);
	CHECK(press.MouseInput.Y == 456);
	CHECK(press.MouseInput.Simulated == true);
	CHECK(press.MouseInput.Event == EMIE_LMOUSE_PRESSED_DOWN);
	CHECK(press.MouseInput.ButtonStates == LEFT_MASK);
	CHECK(press.MouseInput.isLeftPressed());
	CHECK_FALSE(press.MouseInput.isRightPressed());
	CHECK(press.MouseInput.Wheel == 0.f);
	CHECK(press.MouseInput.Shift == false);

	// Drag-move: same left mask as the touch drag translation, so the
	// inventory block's held-button entry condition passes.
	auto move = GUIModalMenu::makeSimulatedMouseEvent(pos, EMIE_MOUSE_MOVED, LEFT_MASK);
	CHECK(move.MouseInput.Event == EMIE_MOUSE_MOVED);
	CHECK(move.MouseInput.isLeftPressed());

	// Release: no button mask (the button is up).
	auto release = GUIModalMenu::makeSimulatedMouseEvent(pos, EMIE_LMOUSE_LEFT_UP, 0);
	CHECK(release.MouseInput.Event == EMIE_LMOUSE_LEFT_UP);
	CHECK_FALSE(release.MouseInput.isLeftPressed());

	// Wheel-down: negative wheel, no buttons.
	auto wheel = GUIModalMenu::makeSimulatedMouseEvent(pos, EMIE_MOUSE_WHEEL, 0, -1.f);
	CHECK(wheel.MouseInput.Event == EMIE_MOUSE_WHEEL);
	CHECK(wheel.MouseInput.Wheel < 0.f);

	// Right-click press carries the right mask only.
	auto rpress = GUIModalMenu::makeSimulatedMouseEvent(pos, EMIE_RMOUSE_PRESSED_DOWN, RIGHT_MASK);
	CHECK(rpress.MouseInput.isRightPressed());
	CHECK_FALSE(rpress.MouseInput.isLeftPressed());

	// Shift flag passes through for quick-move activations.
	auto shift = GUIModalMenu::makeSimulatedMouseEvent(pos, EMIE_LMOUSE_PRESSED_DOWN, LEFT_MASK, 0.f, true);
	CHECK(shift.MouseInput.Shift == true);
}

TEST_CASE("analog axis stepper hysteresis", "[gamepad-translation]") {
	// Triggers report raw signed SDL values. The stepper must fire once per
	// full positive excursion and re-arm correctly whether the trigger rests
	// at 0 (modern SDL) or at its negative extreme (some platforms).

	// The stepper compares in f32 (0.5 * S16_MAX = 16383.5, 0.25 * S16_MAX =
	// 8191.75), so use the nearest integers around those exact thresholds.
	constexpr s16 FIRE = 16384;  // just above the fire threshold
	constexpr s16 REARM = 8192;  // just above the re-arm threshold

	SECTION("rests at zero") {
		AnalogAxisStepper stepper;
		CHECK_FALSE(stepper.feed(0));      // neutral: re-arms, never fires
		CHECK(stepper.feed(FIRE));        // full pull: fires once
		CHECK_FALSE(stepper.feed(FIRE));  // still held: no repeat
		CHECK_FALSE(stepper.feed(REARM)); // hysteresis band: stays disarmed
		CHECK_FALSE(stepper.feed(0));     // released: re-arms
		CHECK(stepper.feed(FIRE));       // second pull fires again
	}

	SECTION("rests at negative extreme") {
		AnalogAxisStepper stepper;
		CHECK_FALSE(stepper.feed(-32768)); // resting below re-arm threshold: armed, no fire
		CHECK(stepper.feed(FIRE));       // pull fires
		CHECK_FALSE(stepper.feed(FIRE));  // held: no repeat
		CHECK_FALSE(stepper.feed(-32768));// released past re-arm threshold: re-arms
		CHECK(stepper.feed(FIRE));       // second pull fires again
	}

	SECTION("partial pulls never fire") {
		AnalogAxisStepper stepper;
		CHECK_FALSE(stepper.feed(REARM - 1)); // below re-arm: nothing
		CHECK_FALSE(stepper.feed(FIRE - 1));  // in the band while armed: nothing yet
		CHECK(stepper.feed(FIRE));           // exactly at threshold fires
	}

	SECTION("reset re-arms") {
		AnalogAxisStepper stepper;
		CHECK(stepper.feed(FIRE));
		stepper.reset();
		CHECK(stepper.feed(FIRE));
	}
}