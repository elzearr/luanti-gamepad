// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "gui/focusnavigator.h"

#include "settings.h"
#include "util/basic_macros.h" // CONTAINS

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