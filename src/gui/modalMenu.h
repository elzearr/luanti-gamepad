// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2013 celeron55, Perttu Ahola <celeron55@gmail.com>

#pragma once

#include "IGUIElement.h"
#include "irrlichttypes_bloated.h"
#include "irr_ptr.h"
#include <vector>

#ifdef __ANDROID__
	#include <porting_android.h>
#endif

struct PointerAction {
	v2s32 pos;
	u64 time; // ms

	static PointerAction fromEvent(const SEvent &event);
	bool isRelated(PointerAction other);
};

/// Container actions a gamepad button can trigger at an activation point
/// (see GUIModalMenu::getActivationPoints). Each action translates into
/// synthesized mouse events following the touch precedent, so it lands on
/// the menu's existing GUI logic without new action code. ActivatePress /
/// DragMove / ActivateRelease are the three phases of one held activation
/// (button down, movement while held, button up): a quick tap degenerates to
/// press+release at the same point, and sweeping while held accumulates the
/// inventory's left-drag stacks for bulk fills.
enum class GamepadContainerAction {
	ActivatePress,   // left press only: whole take / place, row select, drag start
	ActivateDoubleClick, // second press of a double-tap: table DCL (activate)
	                     // or slot pickup-all (gather matching stacks)
	DragMove,        // move with left button held: accumulate drag stacks (bulk fill)
	ActivateRelease, // left release only: finalize the dragged sweep or no-op
	RightClick,      // fine control: place 1 (held) / take 1 (empty hand)
	WheelDown,       // half: take half (empty hand) / nudge held amount
	ShiftActivate,   // left click pair with Shift: quick-move / ring move
};

class GUIModalMenu;

class IMenuManager
{
public:
	// A GUIModalMenu calls these when this class is passed as a parameter
	virtual void createdMenu(gui::IGUIElement *menu) = 0;
	virtual void deletingMenu(gui::IGUIElement *menu) = 0;
	/// Ignores all events of the specified key until (and including) it is released
	virtual void inhibitKeyPress(EKEY_CODE key) = 0;
};

// Remember to drop() the menu after creating, so that it can
// remove itself when it wants to.

class GUIModalMenu : public gui::IGUIElement
{
public:
	GUIModalMenu(gui::IGUIEnvironment* env, gui::IGUIElement* parent, s32 id,
		IMenuManager *menumgr, bool remap_dbl_click = true);
	virtual ~GUIModalMenu();

	void allowFocusRemoval(bool allow);
	bool canTakeFocus(gui::IGUIElement *e);
	void draw();
	void quitMenu();

	virtual void regenerateGui(v2u32 screensize) = 0;
	virtual void drawMenu() = 0;
	virtual bool preprocessEvent(const SEvent &event);
	virtual bool OnEvent(const SEvent &event) { return false; };
	virtual bool pausesGame() { return false; } // Used for pause menu

	// --- Focus navigation seam (see src/gui/focusnavigator.h) ---

	/// Ordered list of elements that focus navigation cycles through, in
	/// visual order. Menus that don't support focus navigation return the
	/// default empty list.
	virtual std::vector<gui::IGUIElement *> getFocusableElements() { return {}; }

	/// Shows or hides the menu's focus indicator (e.g. a focus outline).
	/// Default: no-op for menus that don't draw one.
	virtual void setFocusIndicatorVisible(bool visible) {}

	/// Performs the menu's normal back/close action (the equivalent of
	/// pressing Escape). Returns false if the menu can't be closed this way.
	virtual bool triggerBackClose() { return false; }

	/// Ordered absolute center points of this menu's gamepad activation
	/// targets (container cells, table rows), in navigation order. Focus
	/// navigation cycles focusable widgets first, then these points; menus
	/// without containers keep the default empty list. See
	/// src/gui/focusnavigator.h for how navigation uses them.
	virtual std::vector<v2s32> getActivationPoints() const { return {}; }

	/// Absolute rects of the same activation targets as getActivationPoints(),
	/// parallel and same length. Spatial focus selection uses them for row/
	/// column alignment (T-0004 increment 2); menus without containers keep
	/// the default empty list.
	virtual std::vector<core::rect<s32>> getActivationRects() const { return {}; }

	/// Monotonically increasing counter, bumped every time this menu rebuilds
	/// its widgets from a (possibly new) formspec. Focus navigation uses it to
	/// reset when the formspec is swapped under an unchanged menu object — the
	/// mainmenu reuses one GUIFormSpecMenu for tabs and dialogs, so the menu
	/// pointer alone doesn't change there. Default: 0 (static).
	virtual s32 getFormGeneration() const { return 0; }

	/// True while the menu holds a picked-up stack (gamepad inventory flow).
	/// The focus navigator uses this to keep section-button cycling out of
	/// the way of an in-progress item move: bumpers switch tabs, not items
	/// (round 11g). Default: false.
	virtual bool hasHeldItem() const { return false; }

	/// Moves the menu's gamepad activation cursor to target @p index and
	/// updates hover feedback accordingly (e.g. an inventory slot highlight).
	/// A negative index clears all such feedback. Default: no-op.
	virtual void showActivationPoint(s32 index) {}

	/// Moves the menu's synthetic pointer (m_pointer) to @p pos. Focus
	/// navigation uses this to resync the pointer after a formspec
	/// regeneration re-seeds focus: a held item stack is drawn at the
	/// pointer, and without the resync it stays parked at the previous
	/// page's coordinates — the carried stack appeared "stuck" over
	/// unrelated widgets there (round 11: over the armor section after a
	/// creative-menu page switch).
	void setPointerPos(v2s32 pos) { m_pointer = pos; }

	/// Scrolls the menu's scroll containers so that the activation target at
	/// @p index (see getActivationPoints) is inside the visible window. No-op
	/// when the target is a table row, already visible, or not inside a
	/// scroll_container. The focus navigator calls it after landing on an
	/// activation point, so gamepad movement through a clipped list (e.g.
	/// Mineclonia's scrollbar-mode creative inventory) reveals the rest
	/// instead of stopping at the window edge. Default: no-op.
	virtual void scrollActivationIntoView(s32 index) {}

	/// Performs the menu's container action @p action at activation point
	/// @p index (see getActivationPoints), through the menu's normal GUI
	/// paths. Returns false if there is no such target or the action can't
	/// be performed. Default: no-op for menus without containers.
	virtual bool handleContainerAction(GamepadContainerAction action, s32 index) { return false; }

	/// Per-point spatial reachability, parallel to getActivationPoints():
	/// false for targets a scroll_container clips out of its window —
	/// invisible and unclickable, so the D-pad never lands on them. An empty
	/// vector means "everything reachable". Default: empty.
	virtual std::vector<bool> getActivationReachable() const { return {}; }

	/// Clipped-list window edge: when focus sits on the last visible row of
	/// an inventory list clipped by a scroll_container and @p dy points past
	/// the window edge with more list content there, scroll the list one
	/// step and return the activation-point index (target order, which
	/// stays stable across scrolling) of the newly exposed slot nearest the
	/// current focus — the console-style walk through a clipped list.
	/// Returns -1 when the list doesn't scroll that way (mid-list, at the
	/// end, or not clipped); the caller falls back to plain spatial
	/// movement. Default: -1.
	virtual s32 scrollListAtEdge(s32 point_idx, s32 dy)
	{
		(void)point_idx;
		(void)dy;
		return -1;
	}

	/// Carrying a stack, the first reachable activation point below the
	/// focused slot's list — the placement target (e.g. the hotbar under a
	/// creative grid), so "pick up, press down" lands where the item goes
	/// instead of walking rows that cannot receive the stack. Only clipped
	/// lists have a meaningful window edge; tables, unclipped lists, an
	/// empty hand and upward moves all return -1 (plain spatial movement).
	/// Default: -1.
	virtual s32 findListExitPoint(s32 point_idx, s32 dy)
	{
		(void)point_idx;
		(void)dy;
		return -1;
	}

	/// Cycle focus between the menu's inventory lists (chest <-> backpack
	/// fast transfer): the point index nearest the current focus in the
	/// next/previous list (@p direction -1/+1, wrap-around), or the entry
	/// point of the first/last list when focus is not on a list point.
	/// Returns -1 when the menu has fewer than two lists. Default: -1.
	virtual s32 findListJumpTarget(s32 point_idx, s32 direction)
	{
		(void)point_idx;
		(void)direction;
		return -1;
	}

	/// Cycles the menu's switchable sections (e.g. formspec tabs) by
	/// @p direction (-1 previous, +1 next), with wrap-around. No-op when the
	/// menu has no such sections. Default: no-op.
	virtual bool cycleSection(s32 direction) { return false; }

	/// Builds the SEvent used by simulateGamepadMouseClick(). Pure function,
	/// so the synthesized event fields are unit-testable without a GUI
	/// environment (src/test/client/test_gamepad_translation.cpp).
	static SEvent makeSimulatedMouseEvent(v2s32 pos, EMOUSE_INPUT_EVENT mouse_event,
			u32 button_states = 0, f32 wheel = 0.f, bool shift = false);
#ifdef __ANDROID__
	virtual void getAndroidUIInput() {};
	porting::AndroidDialogState getAndroidUIInputState();
#endif

protected:
	virtual std::wstring getLabelByID(s32 id) = 0;
	virtual std::string getNameByID(s32 id) = 0;

	// Stores the last known pointer position.
	// If the last input event was a mouse event, it's the cursor position.
	// If the last input event was a touch event, it's the finger position.
	v2s32 m_pointer;
	v2s32 m_old_pointer;  // Mouse position after previous mouse event

	v2u32 m_screensize_old;
	float m_gui_scale;
#ifdef __ANDROID__
	std::string m_jni_field_name;
#endif

	struct ScalingInfo {
		f32 scale;
		core::rect<s32> rect;
	};
	ScalingInfo getScalingInfo(v2u32 screensize, v2u32 base_size);

	// This is set to true if the menu is currently processing a second-touch event.
	bool m_second_touch = false;

	virtual bool remapClickOutside(const SEvent &event);

	// Synthesizes one Simulated=true mouse event at @p pos and delivers it
	// like simulateMouseEvent does, but targeting the element hit at @p pos
	// instead of the focused widget: gamepad activation must not steal focus
	// (FocusNavigator owns it), and the inventory/table logic hit-tests the
	// delivered coordinates. m_pointer is set to @p pos first, exactly like a
	// touch tap does, because the inventory state machine hit-tests m_pointer
	// rather than event coordinates (T9 step 0 trace §4).
	bool simulateGamepadMouseClick(v2s32 pos, EMOUSE_INPUT_EVENT mouse_event,
			u32 button_states = 0, f32 wheel = 0.f, bool shift = false);

	// Gesture helpers at @p pos. Press/DragMove/Release are the individual
	// events of one held activation (button down, movement while held, button
	// up — the touch drag precedent); LeftClick/RightClick compose discrete
	// press+release pairs and WheelDown a single wheel event. The SDL button
	// masks stay here next to the touch precedent's own mask usage; menus
	// above only pick gestures.
	bool simulateGamepadPress(v2s32 pos);
	bool simulateGamepadDoubleClick(v2s32 pos);
	bool simulateGamepadPickupAll(v2s32 pos);
	bool simulateGamepadDragMove(v2s32 pos);
	bool simulateGamepadRelease(v2s32 pos);
	bool simulateGamepadLeftClick(v2s32 pos, bool shift = false);
	bool simulateGamepadRightClick(v2s32 pos);
	bool simulateGamepadWheelDown(v2s32 pos);

private:
	IMenuManager *m_menumgr;
	bool m_is_window_focused = false;
	/* If true, remap a click outside the formspec to ESC. This is so that, for
	 * example, touchscreen users can close formspecs.
	 * The default for this setting is true. Currently, it's set to false for
	 * the mainmenu to prevent Luanti from closing unexpectedly.
	 */
	bool m_remap_click_outside;
	PointerAction m_last_click_outside{};

	// This might be necessary to expose to the implementation if it
	// wants to launch other menus
	bool m_allow_focus_removal = false;

	// Stuff related to touchscreen input

	irr_ptr<gui::IGUIElement> m_touch_hovered;

	// Converts touches into clicks.
	bool simulateMouseEvent(ETOUCH_INPUT_EVENT touch_event, bool second_try=false);

	void enter(gui::IGUIElement *element);
	void leave();

	// Used to detect double-taps and convert them into double-click events.
	PointerAction m_last_touch{};
};
