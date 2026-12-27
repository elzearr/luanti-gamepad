// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "client/keycode.h" // KeyPress; SEvent comes along via IEventReceiver.h
#include <vector>

/* Gamepad menu focus navigation (decision D3).
 *
 * When a modal menu is active, gamepad button/axis events are matched against
 * the gamepad_menu_* settings (D4, parsed with the standard KeyPress parser)
 * and routed to FocusNavigator, which moves CGUIEnvironment::setFocus() along
 * an ordered list of focusable elements exposed by the menu. Activation goes
 * through the focused element's normal GUI action path (button-click
 * equivalent); no synthetic key events are injected anywhere.
 */

/// Actions a gamepad event can be mapped to for menu focus navigation (D5).
enum class FocusNavAction {
	None,
	Up,
	Down,
	Left,
	Right,
	Activate,
	Back,
};

/// Gamepad bindings for menu focus navigation, parsed from the
/// gamepad_menu_* settings with the standard KeyPress parser (D4).
struct FocusNavBindings {
	std::vector<KeyPress> up;
	std::vector<KeyPress> down;
	std::vector<KeyPress> left;
	std::vector<KeyPress> right;
	std::vector<KeyPress> activate;
	std::vector<KeyPress> back;
};

/// Reads the gamepad_menu_* settings. Uses the cached getKeySetting parser,
/// so invalid tokens are reported once and lookups stay cheap.
FocusNavBindings loadFocusNavBindings();

/// Result of matching a gamepad event against the navigation bindings.
struct FocusNavMatch {
	FocusNavAction action = FocusNavAction::None;
	/// Normalized deflection in [0, 1] for axis-driven actions; 0 otherwise.
	f32 axis_magnitude = 0.f;
};

/// Matches a gamepad button or axis event against the bindings.
/// Button events only match while pressed down (releases never re-trigger).
/// Axis events only match the four movement directions; activate/back are
/// digital-only. The caller decides whether an axis match actually steps
/// focus by feeding FocusNavMatch::axis_magnitude to a FocusAxisStepper.
FocusNavMatch matchFocusNavEvent(const SEvent &event, const FocusNavBindings &bindings);

/// Normalized magnitude (absolute deflection in [0, 1]) of a gamepad axis
/// event. Returns 0 for non-axis events.
f32 focusNavAxisMagnitude(const SEvent &event);

/// Hysteresis state machine for analog focus movement: a step fires once per
/// full stick excursion, so holding the stick does not auto-repeat. The stick
/// must return near center (<= REARM_THRESHOLD) before the next step can fire.
class FocusAxisStepper {
public:
	static constexpr f32 FIRE_THRESHOLD = 0.5f;
	static constexpr f32 REARM_THRESHOLD = 0.25f;

	/// Feeds a normalized axis magnitude. Returns true when a focus step
	/// should fire (and disarms until the stick returns near center).
	bool feed(f32 magnitude);

	void reset() { m_armed = true; }

private:
	bool m_armed = true;
};

/// Next focus index with wrap-around. @p direction is +1 (forward) or -1
/// (backward); @p current == -1 (or out of range) means no element is focused
/// yet, in which case the first step lands on the start (forward) or the end
/// (backward) of the list. Returns -1 if there are no elements.
s32 nextFocusIndex(s32 current, s32 count, s32 direction);

class GUIModalMenu;

namespace gui {
	class IGUIEnvironment;
}

/// Routes gamepad events to menu focus navigation while a modal menu is
/// active (decision D3). Owns the per-menu navigation state; all state is
/// reset when the top menu changes or no menu is open, so the navigator is
/// fully inactive outside menus and in-game pad controls are untouched.
///
/// The matching and stepping logic above is unit-tested; the GUI-effectful
/// part (moving focus, delivering the activation event) follows the engine's
/// normal paths and is validated manually per the T2 checklist.
class FocusNavigator {
public:
	/// Handles one gamepad event while @p menu is the top modal menu
	/// (nullptr when no menu is open). @p env is the GUI environment used to
	/// move focus. Returns true if the event was consumed by navigation;
	/// false leaves it to normal handling.
	bool handleEvent(GUIModalMenu *menu, gui::IGUIEnvironment *env,
			const SEvent &event);

private:
	void resetState();
	void moveFocus(gui::IGUIEnvironment *env, s32 direction);
	bool activateFocused(gui::IGUIEnvironment *env);

	GUIModalMenu *m_menu = nullptr;
	s32 m_focus_index = -1;
	FocusAxisStepper m_stepper_up;
	FocusAxisStepper m_stepper_down;
	FocusAxisStepper m_stepper_left;
	FocusAxisStepper m_stepper_right;
};