// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "gui/focusnavigator.h"

#include "gui/modalMenu.h"
#include "log.h"      // infostream for the optional geometry dump
#include "porting.h"  // porting::getTimeMs (movement cooldown, double-tap)
#include "settings.h" // gamepad_menu_nav_debug
#include "util/basic_macros.h" // CONTAINS

#include <IGUIEnvironment.h>
#include <IGUICheckBox.h>   // checkbox activation (T-0004 round 3)
#include <IGUITabControl.h> // tab-header cycling (T-0004)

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

bool DigitalMoveGate::press(s32 dir, u64 now_ms)
{
	if (dir < 0 || dir >= 4)
		return false;
	bool fresh = !m_held[dir];
	if (fresh)
		m_held[dir] = true; // gate until released
	if (!fresh)
		return false; // repeat press while held: one step per physical press
	if (now_ms - m_last_step_ms < COOLDOWN_MS)
		return false; // jitter backstop (also covers sub-ms-tick spam)
	m_last_step_ms = now_ms;
	return true;
}

void DigitalMoveGate::release(s32 dir)
{
	if (dir >= 0 && dir < 4)
		m_held[dir] = false;
}

bool DigitalMoveGate::isHeld(s32 dir) const
{
	return dir >= 0 && dir < 4 && m_held[dir];
}

void DigitalMoveGate::reset()
{
	for (int i = 0; i < 4; i++)
		m_held[i] = false;
	m_last_step_ms = 0;
}

s32 nextFocusSpatialIndex(const std::vector<FocusCandidate> &candidates,
		const v2s32 &current_center, const core::rect<s32> &current_rect,
		s32 dx, s32 dy)
{
	const bool vertical = dy != 0;
	const s32 direction_sign = vertical ? dy : dx;
	// Section headers (tab controls) are never horizontal targets: they span
	// wide bands at the top of menus and would win every fallback from below
	// (T-0004 round 3 — "left from the world list lands on the tabs").
	const bool skip_headers = !vertical;

	// Tier 1: same row (horizontal move) / same column (vertical move).
	// "Same" means the candidate's cross-axis rect band strictly overlaps the
	// current widget's band. Menus are laid out in rows and columns, so an
	// aligned candidate is what the pressed direction means; nearest wins on
	// primary distance, ties toward the smaller cross-center offset.
	s32 best = -1;
	s32 best_primary = 0;
	s32 best_cross_center = 0;
	for (size_t i = 0; i < candidates.size(); i++) {
		const FocusCandidate &c = candidates[i];
		if (c.skip)
			continue; // background/container widget: never a target (round 7)
		s32 delta_primary = vertical ? c.center.Y - current_center.Y
				: c.center.X - current_center.X;
		if (delta_primary * direction_sign <= 0)
			continue; // not in the pressed half-plane (or exactly co-located)

		if (skip_headers && c.section_header)
			continue;
		s32 cand_lo = vertical ? c.rect.UpperLeftCorner.X : c.rect.UpperLeftCorner.Y;
		s32 cand_hi = vertical ? c.rect.LowerRightCorner.X : c.rect.LowerRightCorner.Y;
		s32 cur_lo = vertical ? current_rect.UpperLeftCorner.X : current_rect.UpperLeftCorner.Y;
		s32 cur_hi = vertical ? current_rect.LowerRightCorner.X : current_rect.LowerRightCorner.Y;
		if (cand_hi <= cur_lo || cand_lo >= cur_hi)
			continue; // bands don't overlap: not on the same row/column

		s32 primary_dist = delta_primary * direction_sign;
		s32 cross_center = vertical ? std::abs(c.center.X - current_center.X)
				: std::abs(c.center.Y - current_center.Y);
		if (best < 0 || primary_dist < best_primary ||
				(primary_dist == best_primary && cross_center < best_cross_center)) {
			best = (s32)i;
			best_primary = primary_dist;
			best_cross_center = cross_center;
		}
	}
	if (best >= 0)
		return best;

	// Tier 2 (fallback): nothing aligned — half-plane nearest with the
	// cross-axis penalty. Cross-axis offset counts double: an element nearly
	// aligned with the pressed direction wins over a nearer but more off-axis one.
	static constexpr s32 CROSS_WEIGHT = 2;

	best = -1;
	s32 best_score = 0;
	for (size_t i = 0; i < candidates.size(); i++) {
		const FocusCandidate &c = candidates[i];
		if (c.skip)
			continue; // background/container widget: never a target (round 7)
		s32 delta_primary = vertical ? c.center.Y - current_center.Y
				: c.center.X - current_center.X;
		if (delta_primary * direction_sign <= 0)
			continue;
		if (skip_headers && c.section_header)
			continue;
		s32 delta_cross = vertical ? std::abs(c.center.X - current_center.X)
				: std::abs(c.center.Y - current_center.Y);
		s32 score = std::abs(delta_primary) + CROSS_WEIGHT * delta_cross;
		if (best < 0 || score < best_score) { // ties keep the lower index
			best = (s32)i;
			best_score = score;
		}
	}
	return best;
}

s32 readingOrderFirst(const std::vector<FocusCandidate> &candidates)
{
	s32 best = -1;
	for (size_t i = 0; i < candidates.size(); i++) {
		if (candidates[i].skip)
			continue; // background/container widget: never a seed (round 7)
		if (best < 0 ||
				candidates[i].rect.UpperLeftCorner.Y < candidates[best].rect.UpperLeftCorner.Y ||
				(candidates[i].rect.UpperLeftCorner.Y == candidates[best].rect.UpperLeftCorner.Y &&
					candidates[i].rect.UpperLeftCorner.X < candidates[best].rect.UpperLeftCorner.X))
			best = (s32)i;
	}
	return best;
}

s32 cycleTabIndex(s32 active, s32 count, s32 direction)
{
	if (count <= 0)
		return -1; // nothing to cycle
	s32 next = (active + direction) % count;
	if (next < 0)
		next += count; // wrap backwards at the first tab
	return next;
}

void markContainedWidgets(std::vector<FocusCandidate> &candidates,
		size_t widget_count)
{
	for (size_t i = 0; i < widget_count; i++) {
		if (candidates[i].skip)
			continue;
		for (size_t j = 0; j < widget_count; j++) {
			if (i == j)
				continue;
			const core::rect<s32> &outer = candidates[i].rect;
			const core::rect<s32> &inner = candidates[j].rect;
			// i is a background for j when it strictly contains it: j is the
			// real target, so i must never take focus. Mutual containment is
			// impossible here (the rects differ), so nested chains mark
			// every container and leave only the innermost widget.
			bool contains =
					outer.UpperLeftCorner.X <= inner.UpperLeftCorner.X &&
					outer.UpperLeftCorner.Y <= inner.UpperLeftCorner.Y &&
					outer.LowerRightCorner.X >= inner.LowerRightCorner.X &&
					outer.LowerRightCorner.Y >= inner.LowerRightCorner.Y &&
					outer != inner;
			if (contains) {
				candidates[i].skip = true;
				break;
			}
		}
	}
}

std::vector<std::vector<s32>> findButtonStrips(const std::vector<FocusCandidate> &candidates)
{
	// A strip needs at least this many buttons; fewer is an ordinary button
	// row (a dialog's confirm/cancel/...), not a tab strip.
	static constexpr size_t MIN_STRIP_MEMBERS = 4;

	if (candidates.size() < MIN_STRIP_MEMBERS)
		return {};

	// Sort by vertical position (then horizontal for stability) so rows are
	// built top-to-bottom.
	std::vector<s32> by_y;
	by_y.reserve(candidates.size());
	for (size_t i = 0; i < candidates.size(); i++)
		by_y.push_back((s32)i);
	std::stable_sort(by_y.begin(), by_y.end(), [&candidates](s32 a, s32 b) {
		if (candidates[a].center.Y != candidates[b].center.Y)
			return candidates[a].center.Y < candidates[b].center.Y;
		return candidates[a].center.X < candidates[b].center.X;
	});

	// Greedy row grouping: a button joins the current row while its center is
	// within half the row's representative (smallest-so-far) height. Tabs sit
	// on one horizontal line; vertically stacked buttons fall into separate
	// rows and never reach the member count.
	std::vector<std::vector<s32>> rows;
	std::vector<s32> row;
	s32 row_ref_y = 0;
	s32 row_height = 0;
	for (s32 idx : by_y) {
		s32 h = candidates[idx].rect.getHeight();
		if (row.empty()) {
			row.push_back(idx);
			row_ref_y = candidates[idx].center.Y;
			row_height = h;
		} else if (std::abs(candidates[idx].center.Y - row_ref_y) <= row_height / 2) {
			row.push_back(idx);
			row_height = std::min(row_height, h);
		} else {
			rows.push_back(row);
			row.assign(1, idx);
			row_ref_y = candidates[idx].center.Y;
			row_height = h;
		}
	}
	if (!row.empty())
		rows.push_back(row);

	// Every qualifying row (rows come out top-to-bottom), each left-to-right.
	// A menu can carry tab rows at several places — Mineclonia's inventory
	// has one at the top and one at the bottom of the screen — so all of
	// them are returned, in reading order, for LB/RB to cycle through.
	std::vector<std::vector<s32>> strips;
	for (const std::vector<s32> &r : rows) {
		if (r.size() < MIN_STRIP_MEMBERS)
			continue;
		s32 min_h = candidates[r[0]].rect.getHeight();
		s32 max_h = min_h;
		for (s32 idx : r) {
			s32 h = candidates[idx].rect.getHeight();
			min_h = std::min(min_h, h);
			max_h = std::max(max_h, h);
		}
		if (max_h > min_h * 2)
			continue; // mixed sizes: not a uniform tab strip
		std::vector<s32> strip = r;
		std::stable_sort(strip.begin(), strip.end(), [&candidates](s32 a, s32 b) {
			return candidates[a].center.X < candidates[b].center.X;
		});
		strips.push_back(std::move(strip));
	}
	return strips;
}

// Direction index for the digital-movement release gate (DigitalMoveGate).
// 0=up,1=down,2=left,3=right; -1 for anything that is not a movement
// direction. Kept in sync with the up/down/left/right binding checks in the
// movement-release re-arm below.
static s32 moveDirIndex(FocusNavAction action)
{
	switch (action) {
	case FocusNavAction::Up:    return 0;
	case FocusNavAction::Down:  return 1;
	case FocusNavAction::Left:  return 2;
	case FocusNavAction::Right: return 3;
	default:                    return -1;
	}
}

/*
	FocusNavigator: GUI-effectful routing (validated manually in-game)
*/

bool FocusNavigator::isDuplicateButtonEvent(s32 last_button, bool last_down,
		u64 last_ms, s32 button, bool down, u64 now_ms)
{
	return last_button >= 0 && button == last_button && down == last_down &&
			now_ms >= last_ms &&
			now_ms - last_ms < DUPLICATE_BUTTON_WINDOW_MS;
}

bool FocusNavigator::handleEvent(GUIModalMenu *menu, gui::IGUIEnvironment *env,
		const SEvent &event)
{
	if (event.EventType == EET_GAMEPAD_BUTTON_EVENT) {
		s32 btn = (s32)event.GamepadButtonEvent.Button;
		bool down = event.GamepadButtonEvent.PressedDown;
		u64 now_ms = porting::getTimeMs();
		bool duplicate = isDuplicateButtonEvent(m_last_btn, m_last_btn_down,
				m_last_btn_ms, btn, down, now_ms);
		// Raw gamepad button trace (debug only): every button event that
		// reaches the navigator, with a millisecond stamp; swallowed
		// duplicates are marked [dup].
		if (g_settings->getBool("gamepad_menu_nav_debug"))
			infostream << "[focusnav] raw btn=" << btn
					<< (down ? " down" : " up")
					<< (duplicate ? " [dup]" : "")
					<< " dev=" << event.GamepadButtonEvent.ID
					<< " @" << now_ms << "\n";
		if (duplicate)
			return true; // Phantom re-delivery of an already-handled press
		m_last_btn = btn;
		m_last_btn_down = down;
		m_last_btn_ms = now_ms;
	}

	if (!menu || !env) {
		m_menu = nullptr;
		m_form_gen = -1;
		resetState();
		return false;
	}
	if (menu != m_menu || menu->getFormGeneration() != m_form_gen) {
		// The top menu changed (opened, closed or a dialog was stacked on
		// top), or the same menu rebuilt its widgets from a new formspec —
		// the mainmenu reuses one GUIFormSpecMenu for tabs and dialogs.
		//
		// A regeneration under the same menu happens while Lua reacts to a
		// navigation action (tab switch, activation). Named widgets are
		// re-focused by name during the reparse, so Irrlicht's focus then
		// already points at a live candidate; tab headers are not re-focused
		// by the parser, leaving focus on the orphaned previous-generation
		// element (the environment's focus reference keeps it alive). Either
		// way the navigation position can usually be restored from focus —
		// only fall back to starting over when it can't be identified.
		bool same_menu = (menu == m_menu);
		gui::IGUIElement *focused = same_menu ? env->getFocus() : nullptr;
		m_menu = menu;
		m_form_gen = menu->getFormGeneration();
		resetState();

		auto elements = menu->getFocusableElements();
		s32 restored = -1;
		if (focused) {
			for (size_t i = 0; i < elements.size(); i++) {
				if (elements[i] == focused) {
					restored = (s32)i;
					break;
				}
			}
			if (restored < 0 &&
					focused->getType() == gui::EGUIET_TAB_CONTROL) {
				// Orphaned header from the previous generation: match by ID
				// and type. Header IDs are stable across regenerations of
				// the same tab structure (they are parsed first).
				s32 old_id = focused->getID();
				for (size_t i = 0; i < elements.size(); i++) {
					if (elements[i]->getType() == gui::EGUIET_TAB_CONTROL &&
							elements[i]->getID() == old_id) {
						restored = (s32)i;
						break;
					}
				}
			}
		}
		if (restored < 0 && same_menu && m_last_widget_fid >= 0) {
			// Focus landed on something that is not a navigation candidate.
			// After a tab switch setInitialFocus parks it on the first table
			// or editbox of the new tab, and tables are deliberately excluded
			// from the candidate list, so the focus-based restore above finds
			// nothing. Recover the widget the navigator was on before the
			// regeneration by its field ID instead of starting over: IDs are
			// assigned by parse order and are stable across a regeneration of
			// the same structure (the mainmenu reuses one menu for tabs).
			for (size_t i = 0; i < elements.size(); i++) {
				if (elements[i]->getID() == m_last_widget_fid) {
					restored = (s32)i;
					break;
				}
			}
		}
		if (restored >= 0) {
			m_nav_index = restored;
			m_last_widget_fid = elements[restored]->getID();
			env->setFocus(elements[restored]);
			menu->setFocusIndicatorVisible(true);
			menu->showActivationPoint(-1);
			// Resync the synthetic pointer to the restored focus. A held
			// stack is drawn at the pointer, and the stale pointer from the
			// previous generation parks it over unrelated widgets of the new
			// page (round 11: the carried stack appeared "stuck" over the
			// armor section after a creative-menu page switch — the old
			// grid coordinates land exactly there).
			menu->setPointerPos(
					elements[restored]->getAbsolutePosition().getCenter());
		}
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

	// Release-gating for digital movement: a movement-button release re-arms
	// its direction so the next press steps again. Releases never match in
	// matchFocusNavEvent, so this is checked separately (same pattern as the
	// activation release above). Without it a held/repeating D-pad button
	// would keep stepping; with it, one physical press = one step.
	if (event.EventType == EET_GAMEPAD_BUTTON_EVENT &&
			!event.GamepadButtonEvent.PressedDown) {
		KeyPress kp(event.GamepadButtonEvent);
		s32 dir = -1;
		if (CONTAINS(bindings.up, kp))         dir = 0;
		else if (CONTAINS(bindings.down, kp))  dir = 1;
		else if (CONTAINS(bindings.left, kp))  dir = 2;
		else if (CONTAINS(bindings.right, kp)) dir = 3;
		if (dir >= 0)
			m_move_gate.release(dir);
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
			// Digital (D-pad/button) movement goes through the release gate:
			// one step per physical press (a held/auto-repeating button stays
			// gated until released), with a cooldown backstop against event
			// jitter. See DigitalMoveGate.
			s32 dir = moveDirIndex(match.action);
			bool fresh = !m_move_gate.isHeld(dir);
			step = m_move_gate.press(dir, porting::getTimeMs());
			if (!step && fresh && g_settings->getBool("gamepad_menu_nav_debug"))
				infostream << "[focusnav] move suppressed (cooldown)\n";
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
				stepDrag(dx, dy); // sweep cells while the activation is held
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
		// A second press on the same point within the double-tap window
		// activates instead of selecting: 1×A selects the pointed row, 2×A
		// starts it (the table's DCL path — the world list plays the pointed
		// world). Non-table targets keep the press (see handleContainerAction).
		s32 point_idx = m_nav_index - widget_count;
		if (point_idx < 0 || point_idx >= (s32)m_menu->getActivationPoints().size())
			return false;
		u64 now = porting::getTimeMs();
		bool double_tap = (point_idx == m_last_activate_point_idx &&
				now - m_last_activate_ms < DOUBLE_TAP_WINDOW_MS);
		m_last_activate_point_idx = point_idx;
		m_last_activate_ms = now;
		if (g_settings->getBool("gamepad_menu_nav_debug"))
			infostream << "[focusnav] activate point #" << point_idx
					<< (double_tap ? " (double-tap)" : "")
					<< " @" << porting::getTimeMs() << "\n";
		m_activate_held = true;
		return m_menu->handleContainerAction(
				double_tap ? GamepadContainerAction::ActivateDoubleClick
						: GamepadContainerAction::ActivatePress,
				point_idx);
	}
	case FocusNavAction::Back:
		return m_menu->triggerBackClose();
	case FocusNavAction::SectionPrev:
	case FocusNavAction::SectionNext: {
		// Menu-level section cycling. The menu handles a real tab control;
		// when it has none, jump between its inventory lists (chest <->
		// backpack, creative grid <-> hotbar — round 11); only when there are
		// no lists either, cycle a detected horizontal strip of similarly-
		// sized buttons (button-based tabs — round 7). Container lists come
		// first because they are the primary content of an inventory menu
		// and what the player steers with section buttons — especially while
		// carrying a stack. Cycling a button strip first used to win here
		// and yank focus onto Mineclonia's creative category buttons, away
		// from the carried item (round 11e: "I lose focus on the item").
		// Navigation owns these bindings, so the event is consumed either
		// way — like movement events, which are consumed even when no step
		// fires.
		s32 direction = match.action == FocusNavAction::SectionPrev ? -1 : 1;
		bool handled = m_menu->cycleSection(direction);
		if (!handled) {
			s32 widget_count = (s32)m_menu->getFocusableElements().size();
			s32 point_idx = m_nav_index - widget_count;
			s32 target = m_menu->findListJumpTarget(
					point_idx >= 0
							&& point_idx < (s32)m_menu->getActivationPoints().size()
					? point_idx : -1,
					direction);
			if (target >= 0) {
				m_nav_index = widget_count + target;
				// No widget to restore to: clear the fid-based fallback.
				m_last_widget_fid = -1;
				m_menu->showActivationPoint(target);
				handled = true;
			}
		}
		if (!handled)
			handled = cycleButtonStrip(env, direction);
		if (g_settings->getBool("gamepad_menu_nav_debug"))
			infostream << "[focusnav] section cycle (" << direction << ") "
					<< (handled ? "handled" : "no sections")
					<< " @" << porting::getTimeMs() << "\n";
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
	m_move_gate.reset();
	m_last_activate_point_idx = -1;
	m_last_activate_ms = 0;
	m_last_section_fid = -1;
	m_stepper_up.reset();
	m_stepper_down.reset();
	m_stepper_left.reset();
	m_stepper_right.reset();
	m_stepper_shift.reset();
}

// Debug-only: short token for a candidate widget's Irrlicht type, so the
// [focusnav] geometry dump can be mapped back to formspec elements (button vs
// checkbox vs tab header vs …) without guessing. Activation points (table rows
// / inventory slots) are labelled separately by the caller.
static const char *focusNavTypeToken(gui::EGUI_ELEMENT_TYPE type)
{
	switch (type) {
	case gui::EGUIET_BUTTON: return "button";
	case gui::EGUIET_CHECK_BOX: return "checkbox";
	case gui::EGUIET_COMBO_BOX: return "combobox";
	case gui::EGUIET_EDIT_BOX: return "editbox";
	case gui::EGUIET_LIST_BOX: return "listbox";
	case gui::EGUIET_TABLE: return "table";
	case gui::EGUIET_TAB_CONTROL: return "tabcontrol";
	case gui::EGUIET_STATIC_TEXT: return "static_text";
	case gui::EGUIET_IMAGE: return "image";
	default: return "other";
	}
}

void FocusNavigator::moveFocus(gui::IGUIEnvironment *env, s32 dx, s32 dy)
{
	auto elements = m_menu->getFocusableElements();
	auto points = m_menu->getActivationPoints();
	auto rects = m_menu->getActivationRects();

	// Candidates: focusable widgets (absolute rects), then the menu's
	// activation points with their rects. Selection is spatial and
	// alignment-aware (T-0004 increment 2): same-row/column candidates win for
	// horizontal/vertical moves, so navigation follows how menus are laid out
	// instead of formspec creation order — no per-menu knowledge anywhere.
	std::vector<FocusCandidate> candidates;
	candidates.reserve(elements.size() + points.size());
	for (gui::IGUIElement *element : elements) {
		core::rect<s32> rect = element->getAbsolutePosition();
		candidates.push_back({rect.getCenter(), rect,
				element->getType() == gui::EGUIET_TAB_CONTROL});
	}
	auto reachable = m_menu->getActivationReachable();
	for (size_t i = 0; i < points.size(); i++) {
		// getActivationRects() is parallel to getActivationPoints(); a missing
		// rect degrades to a point-sized one, which never aligns and only
		// competes in the fallback tier. Slots a scroll_container clips out of
		// its window (invisible, unclickable) are marked skip: the vector keeps
		// its size — point indices stay aligned with m_nav_index across
		// scrolling — but they are never spatial targets, and focus landing on
		// one after a wheel scroll re-seeds instead of navigating from it.
		core::rect<s32> rect = i < rects.size() ? rects[i]
				: core::rect<s32>(points[i].X, points[i].Y, points[i].X, points[i].Y);
		bool clipped = i < reachable.size() && !reachable[i];
		candidates.push_back({points[i], rect, false, clipped});
	}
	if (candidates.empty())
		return;

	// Suppress background/container widgets that strictly contain another
	// focusable widget: the contained widget is the real target, so one visual
	// element is one focus stop (round 7 — Mineclonia's inventory tabs are a
	// background button with an icon button inside it). Geometry-only; the
	// vector keeps its size, so the widget/point index alignment with
	// m_nav_index is unaffected.
	markContainedWidgets(candidates, elements.size());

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
	} else if (current >= (s32)elements.size() && current < (s32)candidates.size()) {
		// Activation-point region: keep the index.
	} else {
		current = -1; // unset or out of range
	}

	// A background-suppressed widget never holds the navigation position: if
	// focus landed on one (a mouse click on the background of a stacked
	// control), re-seed instead of navigating from it.
	if (current >= 0 && current < (s32)candidates.size() && candidates[current].skip)
		current = -1;

	// Tab headers are section switches: left/right on a focused header cycles
	// its tabs instead of moving focus (gamepad convention; LB/RB keeps
	// cycling the menu's first header). Focus stays on the header either way,
	// and setActiveTab fires EGET_TAB_CHANGED so the menu notifies Lua —
	// exactly the mouse-click path.
	if (dx != 0 && current >= 0 && current < (s32)elements.size() &&
			elements[current]->getType() == gui::EGUIET_TAB_CONTROL) {
		auto *tabs = static_cast<gui::IGUITabControl *>(elements[current]);
		s32 next_tab = cycleTabIndex(tabs->getActiveTab(), tabs->getTabCount(), dx);
		if (g_settings->getBool("gamepad_menu_nav_debug"))
			infostream << "[focusnav] tab cycle from #" << current
					<< " active=" << tabs->getActiveTab()
					<< " -> " << next_tab << "\n";
		if (next_tab >= 0 && next_tab != tabs->getActiveTab())
			tabs->setActiveTab(next_tab);
		return; // consumed: focus stays on the header
	}

	s32 next;
	if (current < 0 || current >= (s32)candidates.size()) {
		// Nothing positioned yet (first navigation step, or the menu changed
		// under us): land on the seed itself — topmost, then leftmost — so the
		// entry point is predictable whatever direction was pressed.
		next = readingOrderFirst(candidates);
	} else {
		next = -1;
		if (current >= (s32)elements.size() && dx == 0) {
			// Clipped-list window rules (round 11): carrying a stack, "down"
			// leaves the list for the placement target below it (pick up →
			// down → hotbar, instead of walking rows that cannot receive the
			// stack); empty-handed, an edge step scrolls the list one row and
			// focuses the newly exposed cell, so the D-pad walks lists longer
			// than the window. Both return -1 outside their context, leaving
			// the plain spatial step unchanged.
			s32 point_idx = current - (s32)elements.size();
			s32 exit = m_menu->findListExitPoint(point_idx, dy);
			if (exit >= 0) {
				next = (s32)elements.size() + exit;
			} else {
				s32 exposed = m_menu->scrollListAtEdge(point_idx, dy);
				if (exposed >= 0)
					next = (s32)elements.size() + exposed;
			}
		}
		if (next < 0)
			next = nextFocusSpatialIndex(candidates, candidates[current].center,
					candidates[current].rect, dx, dy);
	}

	if (g_settings->getBool("gamepad_menu_nav_debug")) {
		// Validation aid: dump the candidate geometry and the chosen index so
		// runtime layouts can be checked against expectations without guessing.
		infostream << "[focusnav] step (" << dx << "," << dy << ") from #" << current
				<< " -> #" << next << " @" << porting::getTimeMs() << "\n";
		for (size_t i = 0; i < candidates.size(); i++) {
			const FocusCandidate &c = candidates[i];
			infostream << "[focusnav]   #" << i
					<< " center=(" << c.center.X << "," << c.center.Y << ")"
					<< " rect=[" << c.rect.UpperLeftCorner.X << ","
					<< c.rect.UpperLeftCorner.Y << ";" << c.rect.LowerRightCorner.X
					<< "," << c.rect.LowerRightCorner.Y << "]";
			// Identity: widget type for candidate widgets, activation-point
			// marker for table-row / inventory-slot targets (indices past the
			// widget list), so the dump maps to real formspec elements.
			if (i < elements.size())
				infostream << " " << focusNavTypeToken(elements[i]->getType());
			else
				infostream << " activation-point";
			infostream << "\n";
		}
	}

	if (next < 0)
		return; // layout edge: nothing in that half-plane, no wrap-around

	m_nav_index = next;

	if (next < (s32)elements.size()) {
		// Remember the widget for resync-after-regeneration (see m_last_widget_fid).
		m_last_widget_fid = elements[next]->getID();
		env->setFocus(elements[next]);
		m_menu->setFocusIndicatorVisible(true);
		// Back on widgets: clear any cell hover highlight.
		m_menu->showActivationPoint(-1);
	} else {
		// Activation-point target: no widget to restore to, so clear the
		// fid-based restore fallback.
		m_last_widget_fid = -1;
		s32 point_idx = next - (s32)elements.size();
		m_menu->showActivationPoint(point_idx);
		// Scroll the point into view when it lives inside a scroll_container
		// (Mineclonia's scrollbar-mode creative inventory clips the item
		// list): the view follows the focus, so walking the D-pad through a
		// clipped list reveals the rest instead of stopping at the window
		// edge (round 8).
		m_menu->scrollActivationIntoView(point_idx);
	}
}

void FocusNavigator::stepDrag(s32 dx, s32 dy)
{
	auto points = m_menu->getActivationPoints();
	auto rects = m_menu->getActivationRects();
	s32 widget_count = (s32)m_menu->getFocusableElements().size();
	s32 point_idx = m_nav_index - widget_count;
	if (point_idx < 0 || point_idx >= (s32)points.size()) {
		// The menu lost its targets mid-hold (regenerated or closed): drop
		// the held state; the pending release finds nothing to finalize.
		m_activate_held = false;
		return;
	}

	s32 next;
	if (dx != 0) {
		// Horizontal sweep: the adjacent cell in the row, clamped at the
		// ends — a sweep never wraps back into widgets or around to the
		// other end.
		next = point_idx + dx;
		if (next < 0 || next >= (s32)points.size())
			return;
	} else {
		// Vertical sweep: the cell above/below, chosen spatially with the
		// same alignment rules as moveFocus. Linear +-1 would slide
		// sideways along the row instead of changing rows (round 8: "can
		// move left/right but not up/down" while dragging).
		std::vector<FocusCandidate> candidates;
		candidates.reserve(points.size());
		for (size_t i = 0; i < points.size(); i++)
			candidates.push_back({points[i],
					i < rects.size() ? rects[i] : core::rect<s32>(),
					false, false});
		s32 found = nextFocusSpatialIndex(candidates, points[point_idx],
				(point_idx < (s32)rects.size() ? rects[point_idx]
						: core::rect<s32>()),
				0, dy);
		if (found < 0)
			return; // layout edge: nothing above/below
		next = found;
	}

	m_nav_index = widget_count + next;
	m_menu->showActivationPoint(next);
	// Keep the swept cell visible before synthesizing the drag: a sweep into
	// the clipped region scrolls the container instead of dragging at an
	// off-screen point (round 8).
	m_menu->scrollActivationIntoView(next);
	m_menu->handleContainerAction(GamepadContainerAction::DragMove, next);
}

bool FocusNavigator::activateFocused(gui::IGUIEnvironment *env)
{
	gui::IGUIElement *focused = env->getFocus();
	if (!focused)
		return false;

	// A formspec swap can leave Irrlicht's focus pointing at a destroyed
	// element (the mainmenu regenerates one menu for every UI change). Only
	// activate elements that are still in the menu's live candidate list —
	// pointer comparison only, no dereference of possibly-freed memory.
	bool live = false;
	for (gui::IGUIElement *element : m_menu->getFocusableElements()) {
		if (element == focused) {
			live = true;
			break;
		}
	}
	if (!live)
		return false;

	if (!focused->getParent())
		return false;

	// Debug trace (round 8): widget activations (tabs, checkboxes, buttons)
	// left no trace before — a tab switched with A was invisible in the log.
	// Log the element identity so the dump/fid correlation can follow it.
	if (g_settings->getBool("gamepad_menu_nav_debug")) {
		core::rect<s32> rect = focused->getAbsolutePosition();
		infostream << "[focusnav] activate widget fid=" << focused->getID()
				<< " type=" << focusNavTypeToken(focused->getType())
				<< " center=(" << rect.getCenter().X << ","
				<< rect.getCenter().Y << ")"
				<< " @" << porting::getTimeMs() << "\n";
	}

	// Deliver exactly the GUI event that the widget itself emits on a mouse
	// click or Enter/Space release (GUI-level equivalents -- no synthetic key
	// events anywhere). Other widget types are left to normal handling.
	gui::EGUI_EVENT_TYPE activation = gui::EGET_BUTTON_CLICKED;
	if (focused->getType() == gui::EGUIET_CHECK_BOX) {
		// Toggle first, then notify: exactly what CGUICheckBox does on
		// Space/Enter release. The menu reads the new state back from the
		// widget when it builds the field table for Lua.
		auto *checkbox = static_cast<gui::IGUICheckBox *>(focused);
		checkbox->setChecked(!checkbox->isChecked());
		activation = gui::EGET_CHECKBOX_CHANGED;
	} else if (focused->getType() != gui::EGUIET_BUTTON) {
		return false;
	}

	SEvent event;
	event.EventType = EET_GUI_EVENT;
	event.GUIEvent.Caller = focused;
	event.GUIEvent.Element = 0;
	event.GUIEvent.EventType = activation;
	focused->getParent()->OnEvent(event);
	return true;
}

bool FocusNavigator::cycleButtonStrip(gui::IGUIEnvironment *env, s32 direction)
{
	auto elements = m_menu->getFocusableElements();

	// Widget candidates with background suppression (same assembly as
	// moveFocus), so each tab contributes one stop: its icon, not the
	// background button behind it.
	std::vector<FocusCandidate> candidates;
	candidates.reserve(elements.size());
	for (gui::IGUIElement *element : elements) {
		core::rect<s32> rect = element->getAbsolutePosition();
		candidates.push_back({rect.getCenter(), rect,
				element->getType() == gui::EGUIET_TAB_CONTROL});
	}
	markContainedWidgets(candidates, candidates.size());

	// Strip members: plain, non-suppressed buttons. Other widget types
	// (checkboxes, tab controls, …) and activation points are never tabs.
	std::vector<FocusCandidate> buttons;
	std::vector<s32> button_element; // strip-candidate index -> element index
	for (size_t i = 0; i < elements.size(); i++) {
		if (candidates[i].skip ||
				elements[i]->getType() != gui::EGUIET_BUTTON)
			continue;
		buttons.push_back(candidates[i]);
		button_element.push_back((s32)i);
	}

	std::vector<std::vector<s32>> strips = findButtonStrips(buttons);
	if (strips.empty())
		return false;

	// Flatten every strip into one reading-order sequence — top row
	// left-to-right, then the next row, ... — so LB/RB walks all tab rows of
	// the menu with a single wrap-around (Mineclonia's inventory carries a
	// tab row at the top and at the bottom of the screen).
	std::vector<s32> strip;
	for (const std::vector<s32> &row : strips)
		strip.insert(strip.end(), row.begin(), row.end());

	// Current strip position: the focused widget when it is a strip member,
	// else the button section cycling last activated (by field ID), else
	// none (first press lands on an end of the strip).
	s32 current = -1;
	gui::IGUIElement *focused = env->getFocus();
	for (size_t pos = 0; pos < strip.size(); pos++) {
		if (elements[button_element[strip[pos]]] == focused) {
			current = (s32)pos;
			break;
		}
	}
	if (current < 0 && m_last_section_fid >= 0) {
		for (size_t pos = 0; pos < strip.size(); pos++) {
			if (elements[button_element[strip[pos]]]->getID() == m_last_section_fid) {
				current = (s32)pos;
				break;
			}
		}
	}

	// Wrap-around step; with no current position, land on the strip's first
	// (forward) or last (backward) button.
	s32 count = (s32)strip.size();
	s32 next_pos = current < 0 ?
			(direction > 0 ? 0 : count - 1) :
			(current + direction + count) % count;

	s32 elem_idx = button_element[strip[next_pos]];
	gui::IGUIElement *target = elements[elem_idx];

	// Focus the target and record it — but do NOT activate. Cycling a
	// button strip must not fire the buttons' actions: Mineclonia's
	// creative categories are plain buttons whose activation re-sends the
	// formspec and rewrites the shared item list under a held stack, which
	// clears the carried item (round 11 live reports: "bumper made the
	// item disappear"). Console convention keeps activation on the activate
	// button (A); real tab controls (the main menu) switch immediately via
	// cycleSection/EGET_TAB_CHANGED instead. A formspec swap from a later
	// activation is recovered by the fid resync.
	m_nav_index = elem_idx;
	m_last_widget_fid = target->getID();
	m_last_section_fid = target->getID();
	env->setFocus(target);
	m_menu->setFocusIndicatorVisible(true);
	m_menu->showActivationPoint(-1);

	if (g_settings->getBool("gamepad_menu_nav_debug"))
		infostream << "[focusnav] section cycle (" << (direction < 0 ? "prev" : "next")
				<< ") current=" << current << " -> #" << elem_idx
				<< " fid=" << m_last_section_fid
				<< " center=(" << candidates[elem_idx].center.X << ","
				<< candidates[elem_idx].center.Y << ")"
				<< " strips=" << strips.size() << " total=" << count
				<< " @" << porting::getTimeMs() << "\n";

	return true;
}
