// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "gui/focusnavigator.h"

#include "gui/modalMenu.h"
#include "settings.h"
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
	f32 value = std::abs((f32)event.GamepadAxisEvent.Value) / (f32)INT16_MAX;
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

s32 nextFocusIndex(s32 current, s32 count, s32 direction)
{
	if (count <= 0)
		return -1;
	if (current < 0 || current >= count) {
		// No focus yet: first step lands on an end of the list.
		return direction < 0 ? count - 1 : 0;
	}
	s32 next = (current + direction) % count;
	if (next < 0)
		next += count;
	return next;
}

/*
	FocusNavigator: GUI-effectful routing (validated manually, T2 checklist)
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

	FocusNavMatch match = matchFocusNavEvent(event, loadFocusNavBindings());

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
		if (step)
			moveFocus(env, match.action == FocusNavAction::Up ||
					match.action == FocusNavAction::Left ? -1 : 1);
		return true;
	}
	case FocusNavAction::Activate:
		return activateFocused(env);
	case FocusNavAction::Back:
		return m_menu->triggerBackClose();
	case FocusNavAction::None:
		break;
	}

	return false;
}

void FocusNavigator::resetState()
{
	m_focus_index = -1;
	m_stepper_up.reset();
	m_stepper_down.reset();
	m_stepper_left.reset();
	m_stepper_right.reset();
}

void FocusNavigator::moveFocus(gui::IGUIEnvironment *env, s32 direction)
{
	auto elements = m_menu->getFocusableElements();
	if (elements.empty())
		return;

	// Re-sync with the actual focus in case it moved via mouse or TAB since
	// the last navigation step.
	s32 current = m_focus_index;
	gui::IGUIElement *focused = env->getFocus();
	if (current < 0 || current >= (s32)elements.size() || elements[current] != focused) {
		current = -1;
		for (size_t i = 0; i < elements.size(); i++) {
			if (elements[i] == focused) {
				current = (s32)i;
				break;
			}
		}
	}

	s32 next = nextFocusIndex(current, (s32)elements.size(), direction);
	if (next < 0)
		return;

	m_focus_index = next;
	env->setFocus(elements[next]);
	m_menu->setFocusIndicatorVisible(true);
}

bool FocusNavigator::activateFocused(gui::IGUIEnvironment *env)
{
	gui::IGUIElement *focused = env->getFocus();
	if (!focused || !focused->getParent())
		return false;

	// T2 covers buttons: deliver exactly the GUI event that CGUIButton emits
	// on a mouse click or Enter/Space release (a button-click equivalent at
	// the GUI level, per D3 -- no synthetic key events anywhere). Other widget
	// types are left to normal handling.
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