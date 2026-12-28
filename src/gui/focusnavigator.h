// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "client/keycode.h" // KeyPress; SEvent comes along via IEventReceiver.h
#include "irrlichttypes_bloated.h" // v2s32 for candidate centers
#include <rect.h> // core::rect for candidate alignment rects (T-0004)
#include <vector>

/* Gamepad menu focus navigation.
 *
 * When a modal menu is active, gamepad button/axis events are matched against
 * the gamepad_menu_* settings (parsed with the standard KeyPress name parser)
 * and routed to FocusNavigator, which moves CGUIEnvironment::setFocus() along
 * an ordered list of focusable elements exposed by the menu. Activation goes
 * through the focused element's normal GUI action path (button-click
 * equivalent); no synthetic key events are injected anywhere.
 */

/// Actions a gamepad event can be mapped to for menu focus navigation.
enum class FocusNavAction {
	None,
	Up,
	Down,
	Left,
	Right,
	// Activate is a widget click in the widget region and a press-and-hold in
	// the activation-point region: press picks up / starts a drag, movement
	// while held sweeps cells (DragMove), release finalizes.
	Activate,
	Back,
	// Container actions at the current activation point (T9 increment 1):
	// routed to the menu's handleContainerAction(), which translates them
	// into synthesized mouse events at the pointed cell.
	RightClick,
	WheelDown,
	ShiftActivate,
	// Menu-level section cycling (LB/RB), routed to the menu's
	// cycleSection(); independent of the activation-point region.
	SectionPrev,
	SectionNext,
};

/// Gamepad bindings for menu focus navigation, parsed from the
/// gamepad_menu_* settings with the standard KeyPress name parser.
struct FocusNavBindings {
	std::vector<KeyPress> up;
	std::vector<KeyPress> down;
	std::vector<KeyPress> left;
	std::vector<KeyPress> right;
	std::vector<KeyPress> activate;
	std::vector<KeyPress> back;
	// Container actions (T9 increment 1). right_click/wheel_down are digital
	// only (button tokens); shift_click also accepts axis tokens for analog
	// triggers, gated by AnalogAxisStepper.
	std::vector<KeyPress> right_click;
	std::vector<KeyPress> wheel_down;
	std::vector<KeyPress> shift_click;
	// Menu-level section cycling (LB/RB): digital buttons only.
	std::vector<KeyPress> section_prev;
	std::vector<KeyPress> section_next;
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
/// Axis events only match the four movement directions and shift_click
/// (analog triggers); activate/back/right_click/wheel_down are digital-only.
/// The caller decides whether an axis match actually steps focus by feeding
/// FocusNavMatch::axis_magnitude to a FocusAxisStepper (movement) or the raw
/// signed value to an AnalogAxisStepper (shift_click).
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

/// Hysteresis for analog buttons that report as axes (gamepad triggers).
/// Signed scale, unlike FocusAxisStepper's absolute magnitude: fires once per
/// full positive excursion (value >= FIRE_THRESHOLD * S16_MAX) and re-arms
/// when the value drops to/below REARM_THRESHOLD * S16_MAX — including a
/// trigger that rests at its negative extreme, which is below the re-arm
/// threshold. This keeps firing correct whether the platform reports a
/// resting trigger as 0 or as its negative extreme.
class AnalogAxisStepper {
public:
	static constexpr f32 FIRE_THRESHOLD = 0.5f;
	static constexpr f32 REARM_THRESHOLD = 0.25f;

	/// Feeds a raw signed axis value (S16 range). Returns true when the
	/// action should fire (and disarms until the axis returns near zero).
	bool feed(s16 value);

	void reset() { m_armed = true; }

private:
	bool m_armed = true;
};

/// Rate limiter for digital (D-pad / button) focus movement — the digital
/// counterpart to FocusAxisStepper's stick-excursion hysteresis. It exists
/// because some pads emit more D-pad events than there are physical presses
/// (auto-repeat of a held button, double-fired events, contact-bounce
/// chatter), which otherwise machine-guns the menu. Two mechanisms:
///  - Release gating: a direction steps only on a fresh press and stays gated
///    until that button is released, so a held/auto-repeating D-pad yields
///    one step per physical press.
///  - Cooldown backstop: any step within COOLDOWN_MS of the previous one
///    (any direction) is suppressed, catching full press/release chatter
///    cycles faster than the cooldown that release gating alone cannot see.
/// Directions are indexed 0=up, 1=down, 2=left, 3=right (moveDirIndex()).
class DigitalMoveGate {
public:
	/// Minimum interval between two steps (any direction), in milliseconds.
	/// 100 ms still allows fast manual tapping. Analog sticks keep their
	/// excursion hysteresis and are not time-gated.
	static constexpr u64 COOLDOWN_MS = 100;

	/// Records a press of direction @p dir's movement button at time
	/// @p now_ms. Returns true when a focus step should fire: the press must
	/// be fresh (that direction not already held) and the cooldown elapsed.
	bool press(s32 dir, u64 now_ms);

	/// Records a release of direction @p dir's movement button, re-arming it
	/// so the next press steps again.
	void release(s32 dir);

	/// True while direction @p dir's button is held (pressed, not released).
	bool isHeld(s32 dir) const;

	void reset();

private:
	bool m_held[4] = {false, false, false, false};
	u64 m_last_step_ms = 0;
};

/// One spatial navigation candidate: a focusable widget or activation target,
/// with its absolute rect for row/column alignment (T-0004 increment 2).
struct FocusCandidate {
	v2s32 center;         // absolute screen center
	core::rect<s32> rect; // absolute rect
	/// True for tab-header widgets (section headers). Horizontal moves never
	/// target these: a header cycles its tabs in place while focused and is
	/// otherwise reached by vertical moves, so it must not capture left/right
	/// from anywhere below it (T-0004 round 3).
	bool section_header = false;
	/// True for a background/container widget whose rect strictly contains
	/// another widget's rect: navigation never focuses it, because the
	/// contained widget is the real target. Set by markContainedWidgets().
	/// Some games build one control from two stacked focusable elements --
	/// Mineclonia's inventory tabs are a background button with an icon
	/// button inside it -- and without this suppression each tab would be two
	/// focus stops (T-0004 round 7).
	bool skip = false;
};

/// Spatial focus selection in two tiers. Exactly one of @p dx / @p dy must be
/// nonzero (4-way directions); candidates outside the pressed half-plane never
/// qualify, so navigation does not wrap around at layout edges (returns -1).
/// Candidates sharing the current center never qualify (zero primary delta).
///
/// Tier 1 (aligned): candidates whose cross-axis rect band strictly overlaps
/// the current widget's band — same row for horizontal moves, same column for
/// vertical ones. Menus are laid out in rows and columns, so an aligned
/// candidate is what "left/right/up/down" means; the nearest wins on primary
/// distance, ties toward the smaller cross-center offset, then the lower index.
///
/// Tier 2 (fallback, only when nothing is aligned): half-plane nearest with a
/// double-weighted cross-axis penalty, so an element nearly in line still beats
/// a nearer but far-off-axis one.
///
/// Horizontal moves never select section headers (@p FocusCandidate's
/// section_header): tab headers span wide bands at the top of menus and would
/// otherwise win every fallback from anywhere below them.
s32 nextFocusSpatialIndex(const std::vector<FocusCandidate> &candidates,
		const v2s32 &current_center, const core::rect<s32> &current_rect,
		s32 dx, s32 dy);

/// Index of the first candidate in reading order (topmost rect edge, then
/// leftmost), used to seed navigation when nothing is positioned yet.
/// Returns -1 for an empty list.
s32 readingOrderFirst(const std::vector<FocusCandidate> &candidates);

/// Index of the next tab when cycling a tab control's tabs: wraps around at
/// both ends (like LB/RB section cycling). @p direction must be -1 or +1.
/// Returns -1 when there is nothing to cycle (@p count <= 0). Used for
/// left/right on a focused tab header (T-0004).
s32 cycleTabIndex(s32 active, s32 count, s32 direction);

/// Marks background/container widgets for suppression. A widget candidate
/// (one of the first @p widget_count entries) is marked @c skip when its rect
/// strictly contains another widget candidate's rect: the contained widget is
/// the real target, so the container must never take focus — one stop per
/// visual element. Some games build one control from two stacked focusable
/// elements (Mineclonia's inventory tabs are a background button with an icon
/// button inside it); without this each tab would be two focus stops (T-0004
/// round 7). Activation points (indices >= @p widget_count) are never
/// containers. Geometry-only; the vector is not resized, so candidate indices
/// stay aligned with the menu's element/activation-point lists.
void markContainedWidgets(std::vector<FocusCandidate> &candidates,
		size_t widget_count);

/// Finds every horizontal "tab strip" among @p candidates, which the caller
/// has already filtered to tab-like widgets (plain buttons with background
/// suppression applied). Groups them into horizontal rows and returns the
/// left-to-right indices of every row that qualifies as a strip: at least 4
/// members whose heights are within a factor of two. Rows come back
/// top-to-bottom (reading order), each strip left-to-right; empty when no
/// row qualifies (an ordinary button row such as a dialog's confirm/cancel
/// is never mistaken for tabs). Used for LB/RB section cycling where the
/// menu has no real tab control and its tabs are plain buttons — a menu can
/// carry tab rows at several places (Mineclonia's inventory has one at the
/// top and one at the bottom of the screen), and cycling covers all of them
/// (T-0004 rounds 7-8).
std::vector<std::vector<s32>> findButtonStrips(
		const std::vector<FocusCandidate> &candidates);

class GUIModalMenu;

namespace gui {
	class IGUIEnvironment;
}

/// Routes gamepad events to menu focus navigation while a modal menu is
/// active. Owns the per-menu navigation state; all state is
/// reset when the top menu changes or no menu is open, so the navigator is
/// fully inactive outside menus and in-game pad controls are untouched.
///
/// The matching and stepping logic above is unit-tested; the GUI-effectful
/// part (moving focus, delivering the activation event) follows the engine's
/// normal GUI paths and is validated through manual in-game testing.
class FocusNavigator {
public:
	/// Window for a double-tap on the same activation point: one press
	/// selects (the pointed row's click), a second press within the window
	/// activates it (double-click — the mainmenu world list plays the
	/// pointed world; inventory slots gather every matching stack into the
	/// held stack, the mouse's pickup-all). Matches the engine's listbox/
	/// table double-click window.
	static constexpr u64 DOUBLE_TAP_WINDOW_MS = 500;

	/// Window in milliseconds within which an identical re-delivery of a
	/// button event (same button, same pressed/released state) counts as a
	/// duplicate and is dropped. Some controller/SDL stacks deliver a single
	/// physical press as two events inside the same millisecond (measured in
	/// live testing: every release arrived doubled and the activation button
	/// pressed twice in ~80% of presses); the phantom second press fires an
	/// unintended double-tap or cancels the first action. Real double-taps
	/// are tens of milliseconds apart, so a small window is safe.
	static constexpr u32 DUPLICATE_BUTTON_WINDOW_MS = 10;

	/// True when (@p button, @p down) at @p now_ms repeats the previous
	/// event within DUPLICATE_BUTTON_WINDOW_MS. @p last_button < 0 means no
	/// previous event was seen. Pure predicate; unit-tested.
	static bool isDuplicateButtonEvent(s32 last_button, bool last_down,
			u64 last_ms, s32 button, bool down, u64 now_ms);

	/// Handles one gamepad event while @p menu is the top modal menu
	/// (nullptr when no menu is open). @p env is the GUI environment used to
	/// move focus. Returns true if the event was consumed by navigation;
	/// false leaves it to normal handling.
	bool handleEvent(GUIModalMenu *menu, gui::IGUIEnvironment *env,
			const SEvent &event);

private:
	void resetState();
	/// Moves focus to the spatially nearest element/point in the pressed
	/// direction (T-0004). @p dx / @p dy form a 4-way unit vector. When
	/// nothing is positioned yet, the first step lands on the reading-order
	/// first element; at layout edges (no candidate in the half-plane) focus
	/// does not move — there is no wrap-around.
	void moveFocus(gui::IGUIEnvironment *env, s32 dx, s32 dy);
	/// Steps the activation cursor while a container activation is held down:
	/// horizontal movement stays in the row (clamped, no wrap); vertical
	/// movement picks the cell above/below spatially (same alignment rules as
	/// moveFocus — linear +-1 would slide sideways along the row). Either way
	/// it synthesizes a drag-move at the new cell, so sweeping across slots
	/// accumulates the inventory's left-drag stacks (bulk fill).
	void stepDrag(s32 dx, s32 dy);
	bool activateFocused(gui::IGUIEnvironment *env);
	/// LB/RB fallback for menus without a real tab control: cycles every
	/// horizontal strip of similarly-sized buttons (button-based tabs, e.g.
	/// Mineclonia's inventory — a row at the top and a row at the bottom of
	/// the screen), flattened into one reading-order sequence and wrapped
	/// around, focusing and activating the next one through the same path as
	/// pressing A on a button. Returns false when no strip qualifies. Only
	/// reached when the menu's cycleSection() found no tab control (T-0004
	/// rounds 7-8).
	bool cycleButtonStrip(gui::IGUIEnvironment *env, s32 direction);
	/// Point-region index of the current navigation position (m_nav_index
	/// minus the widget count). Valid while m_activate_held is set; the
	/// release path uses it to finalize at the last swept cell.
	s32 heldPointIndex();

	GUIModalMenu *m_menu = nullptr;
	/// Form generation of m_menu when navigation state was last reset
	/// (GUIModalMenu::getFormGeneration). A change means the menu rebuilt its
	/// widgets from a new formspec under the same menu object — the mainmenu
	/// reuses one menu for tabs and dialogs — so navigation starts over.
	s32 m_form_gen = -1;
	/// Unified navigation index over focusable widgets first, then the menu's
	/// activation points (GUIModalMenu::getActivationPoints). -1 = nothing
	/// positioned yet. Widget-territory indices re-sync with env->getFocus();
	/// activation-point indices don't take Irrlicht focus at all.
	s32 m_nav_index = -1;
	/// Field ID (IGUIElement::getID) of the last widget the navigator
	/// positioned on; -1 when the last position was an activation point or
	/// nothing yet. A formspec regeneration can park Irrlicht focus on a
	/// non-candidate (setInitialFocus focuses the first table/editbox, and
	/// tables are not navigation candidates), which makes the focus-based
	/// resync in handleEvent fail; the remembered ID then restores the widget
	/// instead of starting over. Field IDs are assigned by parse order and are
	/// stable across a regeneration of the same structure.
	s32 m_last_widget_fid = -1;
	/// Field ID of the last button that section cycling (LB/RB) activated on a
	/// button strip, so consecutive presses keep cycling the same strip even if
	/// focus moved away in between. -1 when none yet. Reset with the navigation
	/// state.
	s32 m_last_section_fid = -1;
	/// True between an activation-button press in the point region and its
	/// release: movement sweeps cells (stepDrag) instead of moving focus, and
	/// the release finalizes the held drag.
	bool m_activate_held = false;
	/// Rate limiter for digital (D-pad/button) movement: release gating
	/// (one step per physical press) plus a cooldown backstop against event
	/// jitter. See DigitalMoveGate.
	DigitalMoveGate m_move_gate;
	/// Point-region index and timestamp of the last activation-button press,
	/// for the double-tap translation (select → activate) in the point
	/// region. Reset with the rest of the navigation state.
	s32 m_last_activate_point_idx = -1;
	u64 m_last_activate_ms = 0;
	/// Last gamepad button event seen, for duplicate-delivery dropping (see
	/// isDuplicateButtonEvent). Delivery-level state: not reset on menu
	/// change, so a duplicated press straddling a transition is still
	/// caught. m_last_btn == -1: nothing seen yet.
	s32 m_last_btn = -1;
	bool m_last_btn_down = false;
	u64 m_last_btn_ms = 0;
	FocusAxisStepper m_stepper_up;
	FocusAxisStepper m_stepper_down;
	FocusAxisStepper m_stepper_left;
	FocusAxisStepper m_stepper_right;
	AnalogAxisStepper m_stepper_shift;
};
