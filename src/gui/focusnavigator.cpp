// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "gui/focusnavigator.h"

#include "gui/modalMenu.h"
#include "util/basic_macros.h" // CONTAINS

#include <IGUIEnvironment.h>

#include <algorithm>
#include <cmath>

FocusNavBindings loadFocusNavBindings()
{
	FocusNavBindings bindings;
	bindings.up = getKeySetting("gamepad_menu_nav_up");
	bindings.down = getKeySetting("gamepad_menu_nav_down");
	bindings.left = getKeySetting("gamepad_menu_nav_left");
	bindings.right = getKeySetting("gamepad_menu_nav_right");
	bindings.activate = getKeySetting("gamepad_menu_activate");
	bindings.back = getKeySetting("gamepad_menu_back");
	bindings.right_click = getKeySetting("gamepad_menu_right_click");
	bindings.wheel_down = getKeySetting("gamepad_menu_wheel_down");
	bindings.shift_click = getKeySetting("gamepad_menu_shift_click");
	bindings.section_prev = getKeySetting("gamepad_menu_section_prev");
	bindings.section_next = getKeySetting("gamepad_menu_section_next");
	return bindings;
}

FocusNavMatch matchFocusNavEvent(const SEvent &event, const FocusNavBindings &bindings)
{
	FocusNavMatch match;

	switch (event.EventType) {
	case EET_GAMEPAD_BUTTON_EVENT: {
		if (!event.GamepadButtonEvent.PressedDown)
			break; // releases never trigger navigation
		KeyPress kp(event.GamepadButtonEvent);
		if (CONTAINS(bindings.up, kp))
			match.action = FocusNavAction::Up;
		else if (CONTAINS(bindings.down, kp))
			match.action = FocusNavAction::Down;
		else if (CONTAINS(bindings.left, kp))
			match.action = FocusNavAction::Left;
		else if (CONTAINS(bindings.right, kp))
			match.action = FocusNavAction::Right;
		else if (CONTAINS(bindings.activate, kp))
			match.action = FocusNavAction::Activate;
		else if (CONTAINS(bindings.back, kp))
			match.action = FocusNavAction::Back;
		else if (CONTAINS(bindings.right_click, kp))
			match.action = FocusNavAction::RightClick;
		else if (CONTAINS(bindings.wheel_down, kp))
			match.action = FocusNavAction::WheelDown;
		else if (CONTAINS(bindings.shift_click, kp))
			match.action = FocusNavAction::ShiftActivate;
		else if (CONTAINS(bindings.section_prev, kp))
			match.action = FocusNavAction::SectionPrev;
		else if (CONTAINS(bindings.section_next, kp))
			match.action = FocusNavAction::SectionNext;
		break;
	}
	case EET_GAMEPAD_AXIS_EVENT: {
		// Axes only drive movement directions; activate/back are digital.
		KeyPress kp(event.GamepadAxisEvent);
		if (CONTAINS(bindings.up, kp))
			match.action = FocusNavAction::Up;
		else if (CONTAINS(bindings.down, kp))
			match.action = FocusNavAction::Down;
		else if (CONTAINS(bindings.left, kp))
			match.action = FocusNavAction::Left;
		else if (CONTAINS(bindings.right, kp))
			match.action = FocusNavAction::Right;
		else if (CONTAINS(bindings.shift_click, kp))
			match.action = FocusNavAction::ShiftActivate;
		if (match.action != FocusNavAction::None)
			match.axis_magnitude = focusNavAxisMagnitude(event);
		break;
	}
	default:
		break;
	}

	return match;
}

f32 focusNavAxisMagnitude(const SEvent &event)
{
	if (event.EventType != EET_GAMEPAD_AXIS_EVENT)
		return 0.f;
	f32 value = std::abs((f32)event.GamepadAxisEvent.Value) / (f32)S16_MAX;
	return std::min(value, 1.0f);
}

bool FocusAxisStepper::feed(f32 magnitude)
{
	if (magnitude <= REARM_THRESHOLD) {
		m_armed = true;
		return false;
	}
	if (m_armed && magnitude >= FIRE_THRESHOLD) {
		m_armed = false;
		return true;
	}
	return false;
}

bool AnalogAxisStepper::feed(s16 value)
{
	const f32 v = (f32)value;
	if (v <= REARM_THRESHOLD * (f32)S16_MAX) {
		m_armed = true;
		return false;
	}
	if (m_armed && v >= FIRE_THRESHOLD * (f32)S16_MAX) {
		m_armed = false;
		return true;
	}
	return false;
}

s32 nextFocusSpatialIndex(const std::vector<v2s32> &centers, const v2s32 &current,
		s32 dx, s32 dy)
{
	// Cross-axis offset counts double: an element nearly aligned with the
	// pressed direction wins over a nearer but more off-axis one.
	static constexpr s32 CROSS_WEIGHT = 2;

	const bool vertical = dy != 0;
	s32 best = -1;
	s32 best_score = 0;
	for (size_t i = 0; i < centers.size(); i++) {
		s32 delta_primary = vertical ? centers[i].Y - current.Y : centers[i].X - current.X;
		s32 direction_sign = vertical ? dy : dx;
		if (delta_primary * direction_sign <= 0)
			continue; // not in the pressed half-plane (or exactly co-located)
		s32 delta_cross = vertical ? std::abs(centers[i].X - current.X)
				: std::abs(centers[i].Y - current.Y);
		s32 score = std::abs(delta_primary) + CROSS_WEIGHT * delta_cross;
		if (best < 0 || score < best_score) { // ties keep the lower index
			best = (s32)i;
			best_score = score;
		}
	}
	return best;
}

s32 readingOrderFirst(const std::vector<v2s32> &centers)
{
	s32 best = -1;
	for (size_t i = 0; i < centers.size(); i++) {
		if (best < 0 || centers[i].Y < centers[best].Y ||
				(centers[i].Y == centers[best].Y && centers[i].X < centers[best].X))
			best = (s32)i;
	}
	return best;
}

/*
	FocusNavigator: GUI-effectful routing (validated manually in-game)
*/

bool FocusNavigator::handleEvent(GUIModalMenu *menu, gui::IGUIEnvironment *env,
		const SEvent &event)
{
	if (!menu || !env) {
		m_menu = nullptr;
		resetState();
		return false;
	}
	if (menu != m_menu) {
		// The top menu changed (opened, closed or a dialog was stacked on
		// top): navigation starts over.
		m_menu = menu;
		resetState();
	}

	FocusNavBindings bindings = loadFocusNavBindings();

	// Releasing the activate button finalizes a held container activation.
	// Releases never match in matchFocusNavEvent (they must not re-trigger
	// navigation), so this is checked separately before matching.
	if (event.EventType == EET_GAMEPAD_BUTTON_EVENT &&
			!event.GamepadButtonEvent.PressedDown && m_activate_held) {
		KeyPress kp(event.GamepadButtonEvent);
		if (CONTAINS(bindings.activate, kp)) {
			m_activate_held = false;
			return m_menu->handleContainerAction(GamepadContainerAction::ActivateRelease,
					heldPointIndex());
		}
	}

	FocusNavMatch match = matchFocusNavEvent(event, bindings);

	switch (match.action) {
	case FocusNavAction::Up:
	case FocusNavAction::Down:
	case FocusNavAction::Left:
	case FocusNavAction::Right: {
		// Analog movement steps once per stick excursion; digital buttons
		// step on every press. Either way the event belongs to navigation
		// and is consumed, even when no step fires.
		bool step;
		if (event.EventType == EET_GAMEPAD_AXIS_EVENT) {
			FocusAxisStepper *stepper = nullptr;
			switch (match.action) {
			case FocusNavAction::Up: stepper = &m_stepper_up; break;
			case FocusNavAction::Down: stepper = &m_stepper_down; break;
			case FocusNavAction::Left: stepper = &m_stepper_left; break;
			case FocusNavAction::Right: stepper = &m_stepper_right; break;
			default: break; // can't happen
			}
			step = stepper && stepper->feed(match.axis_magnitude);
		} else {
			step = true;
		}
		if (step) {
			s32 dx = 0, dy = 0;
			switch (match.action) {
			case FocusNavAction::Up: dy = -1; break;
			case FocusNavAction::Down: dy = 1; break;
			case FocusNavAction::Left: dx = -1; break;
			case FocusNavAction::Right: dx = 1; break;
			default: break; // can't happen
			}
			if (m_activate_held)
				stepDrag(dx != 0 ? dx : dy); // sweep cells while the activation is held
			else
				moveFocus(env, dx, dy);
		}
		return true;
	}
	case FocusNavAction::Activate: {
		s32 widget_count = (s32)m_menu->getFocusableElements().size();
		if (m_nav_index >= 0 && m_nav_index < widget_count)
			return activateFocused(env);

		// Activation-point region: press-and-hold. The left press happens now
		// (pickup or drag start), movement while held sweeps cells, and the
		// release above finalizes — the touch drag translation (T9 step 0 §4).
		s32 point_idx = m_nav_index - widget_count;
		if (point_idx < 0 || point_idx >= (s32)m_menu->getActivationPoints().size())
			return false;
		m_activate_held = true;
		return m_menu->handleContainerAction(GamepadContainerAction::ActivatePress,
				point_idx);
	}
	case FocusNavAction::Back:
		return m_menu->triggerBackClose();
	case FocusNavAction::SectionPrev:
	case FocusNavAction::SectionNext: {
		// Menu-level section cycling; the menu decides whether it has
		// switchable sections (no-op otherwise). Navigation owns these
		// bindings, so the event is consumed either way — like movement
		// events, which are consumed even when no step fires.
		m_menu->cycleSection(match.action == FocusNavAction::SectionPrev ? -1 : 1);
		return true;
	}
	case FocusNavAction::RightClick:
	case FocusNavAction::WheelDown:
	case FocusNavAction::ShiftActivate: {
		// Container actions only exist at activation points; elsewhere the
		// event is left to normal handling.
		s32 widget_count = (s32)m_menu->getFocusableElements().size();
		s32 point_idx = m_nav_index - widget_count;
		if (point_idx < 0 || point_idx >= (s32)m_menu->getActivationPoints().size())
			return false;

		// An analog shift_click binding (trigger axis) fires once per full
		// excursion; digital buttons fire on every press.
		if (match.action == FocusNavAction::ShiftActivate &&
				event.EventType == EET_GAMEPAD_AXIS_EVENT &&
				!m_stepper_shift.feed(event.GamepadAxisEvent.Value))
			return true; // consumed, but the excursion hasn't completed

		GamepadContainerAction action = GamepadContainerAction::RightClick;
		if (match.action == FocusNavAction::WheelDown)
			action = GamepadContainerAction::WheelDown;
		else if (match.action == FocusNavAction::ShiftActivate)
			action = GamepadContainerAction::ShiftActivate;
		return m_menu->handleContainerAction(action, point_idx);
	}
	case FocusNavAction::None:
		break;
	}

	return false;
}

s32 FocusNavigator::heldPointIndex()
{
	return m_nav_index - (s32)m_menu->getFocusableElements().size();
}

void FocusNavigator::resetState()
{
	m_nav_index = -1;
	m_activate_held = false;
	m_stepper_up.reset();
	m_stepper_down.reset();
	m_stepper_left.reset();
	m_stepper_right.reset();
	m_stepper_shift.reset();
}

void FocusNavigator::moveFocus(gui::IGUIEnvironment *env, s32 dx, s32 dy)
{
	auto elements = m_menu->getFocusableElements();
	auto points = m_menu->getActivationPoints();

	// Candidate centers: focusable widgets (absolute rect centers), then the
	// menu's activation points. Selection is spatial — the nearest candidate
	// in the pressed half-plane — so navigation follows the visual layout
	// instead of formspec creation order (T-0004). This works for any menu,
	// including custom ones whose declaration order differs from their layout.
	std::vector<v2s32> centers;
	centers.reserve(elements.size() + points.size());
	for (gui::IGUIElement *element : elements)
		centers.push_back(element->getAbsolutePosition().getCenter());
	for (const v2s32 &point : points)
		centers.push_back(point);
	if (centers.empty())
		return;

	// Widget-territory indices re-sync with the actual focus in case it moved
	// via mouse or TAB since the last navigation step. Activation-point
	// indices have no Irrlicht focus to re-sync with and are kept as-is.
	s32 current = m_nav_index;
	if (current >= 0 && current < (s32)elements.size()) {
		gui::IGUIElement *focused = env->getFocus();
		if (elements[current] != focused) {
			current = -1;
			for (size_t i = 0; i < elements.size(); i++) {
				if (elements[i] == focused) {
					current = (s32)i;
					break;
				}
			}
		}
	} else if (current >= (s32)elements.size() && current < (s32)centers.size()) {
		// Activation-point region: keep the index.
	} else {
		current = -1; // unset or out of range
	}

	s32 next;
	if (current < 0 || current >= (s32)centers.size()) {
		// Nothing positioned yet (first navigation step, or the menu changed
		// under us): land on the seed itself — topmost, then leftmost — so the
		// entry point is predictable whatever direction was pressed.
		next = readingOrderFirst(centers);
	} else {
		next = nextFocusSpatialIndex(centers, centers[current], dx, dy);
		if (next < 0)
			return; // layout edge: nothing in that half-plane, no wrap-around
	}

	m_nav_index = next;

	if (next < (s32)elements.size()) {
		env->setFocus(elements[next]);
		m_menu->setFocusIndicatorVisible(true);
		// Back on widgets: clear any cell hover highlight.
		m_menu->showActivationPoint(-1);
	} else {
		m_menu->showActivationPoint(next - (s32)elements.size());
	}
}

void FocusNavigator::stepDrag(s32 direction)
{
	auto points = m_menu->getActivationPoints();
	s32 widget_count = (s32)m_menu->getFocusableElements().size();
	s32 point_idx = m_nav_index - widget_count;
	if (point_idx < 0 || point_idx >= (s32)points.size()) {
		// The menu lost its targets mid-hold (regenerated or closed): drop
		// the held state; the pending release finds nothing to finalize.
		m_activate_held = false;
		return;
	}

	// Clamp at the ends of the activation region: a sweep never wraps back
	// into widgets or around to the other end.
	s32 next = point_idx + direction;
	if (next < 0 || next >= (s32)points.size())
		return;

	m_nav_index = widget_count + next;
	m_menu->showActivationPoint(next);
	m_menu->handleContainerAction(GamepadContainerAction::DragMove, next);
}

bool FocusNavigator::activateFocused(gui::IGUIEnvironment *env)
{
	gui::IGUIElement *focused = env->getFocus();
	if (!focused || !focused->getParent())
		return false;

	// Deliver exactly the GUI event that CGUIButton emits on a mouse click or
	// Enter/Space release (a button-click equivalent at the GUI level -- no
	// synthetic key events anywhere). Other widget types are left to normal
	// handling.
	if (focused->getType() != gui::EGUIET_BUTTON)
		return false;

	SEvent event;
	event.EventType = EET_GUI_EVENT;
	event.GUIEvent.Caller = focused;
	event.GUIEvent.Element = 0;
	event.GUIEvent.EventType = gui::EGET_BUTTON_CLICKED;
	focused->getParent()->OnEvent(event);
	return true;
}
