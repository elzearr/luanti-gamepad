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

// Candidate with a small square rect around the center (widget-like).
FocusCandidate pointCandidate(s32 x, s32 y, s32 half = 10)
{
	return FocusCandidate{v2s32(x, y), core::rect<s32>(x - half, y - half, x + half, y + half)};
}

// Candidate with an explicit rect (corner coordinates).
FocusCandidate rectCandidate(s32 left, s32 top, s32 right, s32 bottom)
{
	return FocusCandidate{v2s32((left + right) / 2, (top + bottom) / 2),
			core::rect<s32>(left, top, right, bottom)};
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
	// 3x2 grid of widgets, row-major: (0,0) (100,0) (200,0) /
	// (0,100) (100,100) (200,100), each a small square rect.
	const std::vector<FocusCandidate> grid = {
		pointCandidate(0, 0), pointCandidate(100, 0), pointCandidate(200, 0),
		pointCandidate(0, 100), pointCandidate(100, 100), pointCandidate(200, 100),
	};

	// Empty list: never a valid index.
	CHECK(nextFocusSpatialIndex({}, v2s32(0, 0), core::rect<s32>(), 1, 0) == -1);
	CHECK(readingOrderFirst({}) == -1);

	// Plain steps along the grid.
	CHECK(nextFocusSpatialIndex(grid, grid[0].center, grid[0].rect, 1, 0) == 1);  // right
	CHECK(nextFocusSpatialIndex(grid, grid[2].center, grid[2].rect, -1, 0) == 1); // left
	CHECK(nextFocusSpatialIndex(grid, grid[0].center, grid[0].rect, 0, 1) == 3);  // down
	CHECK(nextFocusSpatialIndex(grid, grid[5].center, grid[5].rect, 0, -1) == 2); // up

	// Layout edges: nothing in the pressed half-plane, no wrap-around.
	CHECK(nextFocusSpatialIndex(grid, grid[2].center, grid[2].rect, 1, 0) == -1);  // rightmost, press right
	CHECK(nextFocusSpatialIndex(grid, grid[0].center, grid[0].rect, -1, 0) == -1); // leftmost, press left
	CHECK(nextFocusSpatialIndex(grid, grid[3].center, grid[3].rect, 0, 1) == -1);  // bottom row, press down

	// Tier 1: an aligned same-row candidate beats a nearer diagonal one even
	// when the diagonal is much closer in primary distance.
	const std::vector<FocusCandidate> mixed = { pointCandidate(30, 50), pointCandidate(100, 0) };
	CHECK(nextFocusSpatialIndex(mixed, v2s32(0, 0), core::rect<s32>(-10, -10, 10, 10), 1, 0) == 1);

	// Tier 2 fallback: with nothing aligned, the cross-axis penalty decides —
	// (30,50) scores 30 + 2*50 = 130, (100,100) scores 100 + 2*100 = 300.
	const std::vector<FocusCandidate> fallback = { pointCandidate(30, 50), pointCandidate(100, 100) };
	CHECK(nextFocusSpatialIndex(fallback, v2s32(0, 0), core::rect<s32>(-10, -10, 10, 10), 1, 0) == 0);

	// Tier 1 tie-break: equal primary distance resolves toward the smaller
	// cross-center offset. Both candidates' bands overlap the tall current
	// rect; (100,5) is closer to the row center than (100,18).
	const std::vector<FocusCandidate> tied_primary = {
		rectCandidate(90, -5, 110, 15), rectCandidate(90, 8, 110, 28),
	};
	CHECK(nextFocusSpatialIndex(tied_primary, v2s32(0, 0),
			core::rect<s32>(-20, -20, 20, 20), 1, 0) == 0);

	// Full ties break toward the lower index.
	const std::vector<FocusCandidate> tied = { pointCandidate(100, 0), pointCandidate(100, 0) };
	CHECK(nextFocusSpatialIndex(tied, v2s32(0, 0), core::rect<s32>(-10, -10, 10, 10), 1, 0) == 0);

	// Co-located candidates never qualify (zero primary delta).
	const std::vector<FocusCandidate> same = { pointCandidate(50, 50), pointCandidate(50, 50) };
	CHECK(nextFocusSpatialIndex(same, v2s32(50, 50), core::rect<s32>(40, 40, 60, 60), 1, 0) == -1);

	// Reading-order seed: topmost rect edge first, then leftmost within the row.
	const std::vector<FocusCandidate> messy = {
		pointCandidate(300, 10), pointCandidate(50, 400), pointCandidate(20, 10),
	};
	CHECK(readingOrderFirst(messy) == 2);
}

TEST_CASE("spatial selection: stock Online tab (CEO re-validation)", "[focusnavigator]") {
	// Geometry transcribed from builtin/mainmenu/tab_online.lua (formspec
	// units x100), including the selected-server overlay. Candidates are in
	// formspec creation order — widgets first, then table rows appended as
	// activation points (the navigator's ordering). The table WIDGET is not a
	// candidate (T-0004 round 3): its rows are the activation points, and a
	// widget candidate would double-cover the list region. The description
	// textarea is not a candidate either: it has no field name, so it isn't
	// writable and thus not a tab stop.
	std::vector<FocusCandidate> menu = {
		rectCandidate(25, 25, 725, 100),     // 0: te_search
		rectCandidate(725, 25, 800, 100),    // 1: btn_mp_search
		rectCandidate(800, 25, 875, 100),    // 2: btn_mp_clear
		rectCandidate(875, 25, 950, 100),    // 3: btn_mp_refresh
		rectCandidate(1000, 50, 1400, 125),  // 4: te_address
		rectCandidate(1400, 50, 1525, 125),  // 5: te_port
		rectCandidate(1000, 500, 1262, 575), // 6: te_name
		rectCandidate(1262, 500, 1525, 575), // 7: te_pwd
		rectCandidate(1000, 600, 1250, 675), // 8: btn_mp_register
		rectCandidate(1275, 600, 1525, 675), // 9: btn_mp_login
		rectCandidate(1325, 130, 1375, 180), // 10: btn_server_url (overlay)
		rectCandidate(1375, 130, 1425, 180), // 11: btn_view_mods (overlay)
		rectCandidate(1425, 130, 1475, 180), // 12: btn_view_clients (overlay)
		rectCandidate(1475, 130, 1525, 180), // 13: btn_add_favorite (overlay)
	};
	// Server rows: row height ~50, bands [100+50i, 150+50i], full table width.
	for (s32 i = 0; i < 11; i++)
		menu.push_back(rectCandidate(25, 100 + 50 * i, 950, 150 + 50 * i)); // 14..24

	// Bug 1 (reproduced): from Port, the old center-only scoring picked the
	// overlay URL button below-left (|1350-1462| + 2*|155-87| = 248) over
	// Address (262). Banding excludes it — its band [130,180] doesn't overlap
	// the port row [50,125] — so left stays in-row.
	CHECK(nextFocusSpatialIndex(menu, menu[5].center, menu[5].rect, -1, 0) == 4);
	// From Address, left reaches Refresh (same row), not anything below.
	CHECK(nextFocusSpatialIndex(menu, menu[4].center, menu[4].rect, -1, 0) == 3);

	// Bug 2 (reproduced): from Register, the old scoring picked Name
	// (0.06 + 2*1.0 = 2.06 units) over the same-row Login (2.75). Banding
	// keeps the move in-row.
	CHECK(nextFocusSpatialIndex(menu, menu[8].center, menu[8].rect, 1, 0) == 9);
	CHECK(nextFocusSpatialIndex(menu, menu[9].center, menu[9].rect, -1, 0) == 8);

	// Target model: down from the search/X/Refresh row enters the server list.
	CHECK(nextFocusSpatialIndex(menu, menu[0].center, menu[0].rect, 0, 1) == 14);

	// The "Website" button: down from the address row lands on the overlay
	// URL button when a server is selected (same-column alignment; it wins
	// the primary tie with btn_view_mods on cross-center offset).
	CHECK(nextFocusSpatialIndex(menu, menu[4].center, menu[4].rect, 0, 1) == 10);

	// Target model: left from Name reaches the server list — the row whose
	// center is nearest the field's row wins the primary tie.
	CHECK(nextFocusSpatialIndex(menu, menu[6].center, menu[6].rect, -1, 0) == 22);

	// Up/down cycle through rows one by one (same column, nearest band).
	CHECK(nextFocusSpatialIndex(menu, menu[14].center, menu[14].rect, 0, 1) == 15);
	CHECK(nextFocusSpatialIndex(menu, menu[15].center, menu[15].rect, 0, -1) == 14);

	// Up from the first row exits to the search field above (nearest aligned
	// candidate; it wins the primary tie with the X/Refresh buttons on
	// cross-center offset).
	CHECK(nextFocusSpatialIndex(menu, menu[14].center, menu[14].rect, 0, -1) == 0);

	// Layout edge: nothing above the search row.
	CHECK(nextFocusSpatialIndex(menu, menu[0].center, menu[0].rect, 0, -1) == -1);
}

TEST_CASE("spatial selection: stock Content/Local tab list and action row", "[focusnavigator]") {
	// Same shape on both tabs: a package/world list (table) with an action
	// button directly below it — tab_content.lua's ContentDB button under the
	// package table, tab_local.lua's Delete/Select Mods/New row under the
	// world textlist. Geometry x100 from the Lua sources. The table widget is
	// not a candidate (T-0004 round 3): the rows are the activation points.
	std::vector<FocusCandidate> menu;
	for (s32 i = 0; i < 9; i++)
		menu.push_back(rectCandidate(40, 100 + 50 * i, 670, 150 + 50 * i)); // 0..8: rows
	menu.push_back(rectCandidate(40, 580, 670, 670)); // 9: action button below

	// Seed lands on the first row (topmost edge).
	CHECK(readingOrderFirst(menu) == 0);

	// Down from the bottom row reaches the action button (same column).
	CHECK(nextFocusSpatialIndex(menu, menu[8].center, menu[8].rect, 0, 1) == 9);

	// The list top is a layout edge: nothing above the first row.
	CHECK(nextFocusSpatialIndex(menu, menu[0].center, menu[0].rect, 0, -1) == -1);
}

TEST_CASE("section headers are never horizontal targets", "[focusnavigator]") {
	// Round 3 regression: the mainmenu tab header spans the full form width at
	// the top of the menu; with plain scoring it won every horizontal fallback
	// from anywhere below it ("left from the world list lands on the tabs").
	// Horizontal moves skip it entirely; vertical moves still reach it — that
	// is how navigation enters (and leaves) headers.
	FocusCandidate header = rectCandidate(0, 0, 1550, 85);
	header.section_header = true;
	const std::vector<FocusCandidate> menu = {
		header,                                    // 0: tab header
		rectCandidate(525, 572, 847, 652),         // 1: Delete
		rectCandidate(1018, 677, 1512, 757),       // 2: Play
		rectCandidate(525, 172, 1512, 222),        // 3: first list row
	};

	// Left from Delete: nothing else is left of it.
	CHECK(nextFocusSpatialIndex(menu, menu[1].center, menu[1].rect, -1, 0) == -1);
	// Left from Play falls back to Delete (the header is skipped).
	CHECK(nextFocusSpatialIndex(menu, menu[2].center, menu[2].rect, -1, 0) == 1);
	// Right from the first row reaches Play below-right (header skipped).
	CHECK(nextFocusSpatialIndex(menu, menu[3].center, menu[3].rect, 1, 0) == 2);
	// Up from the first row reaches the header (vertical moves don't skip).
	CHECK(nextFocusSpatialIndex(menu, menu[3].center, menu[3].rect, 0, -1) == 0);
	// Up from Play reaches the list row above it, not the header directly.
	CHECK(nextFocusSpatialIndex(menu, menu[2].center, menu[2].rect, 0, -1) == 3);
}

TEST_CASE("spatial selection: stock Local tab world list chain (round 3)",
		"[focusnavigator]") {
	// Geometry transcribed from builtin/mainmenu/tab_local.lua through the
	// fstk tabview wrapper (content shifted down by the 0.85u header band),
	// x100 units. The world textlist's widget is not a candidate — its rows
	// are the activation points. Checkbox widths/half-heights are font
	// estimates; every asserted landing below holds across the plausible
	// ranges (checkbox half-height 12..30px keeps the damage band overlapping
	// the first row and the creative band clear of it).
	FocusCandidate header = rectCandidate(0, 0, 1550, 85);
	header.section_header = true;
	std::vector<FocusCandidate> menu = {
		header,                                    // 0: maintab header (15.5u wide)
		rectCandidate(525, 572, 847, 652),         // 1: world_delete
		rectCandidate(857, 572, 1180, 652),        // 2: world_configure (Select Mods)
		rectCandidate(1190, 572, 1512, 652),       // 3: world_create (New)
		rectCandidate(37, 127, 207, 157),          // 4: cb_creative_mode
		rectCandidate(37, 146, 202, 176),          // 5: cb_enable_damage
		rectCandidate(37, 202, 177, 232),          // 6: cb_server (Host Server)
		rectCandidate(1018, 677, 1512, 757),       // 7: play
	};
	// World rows: list [525,172]-[1512,562], row height 50 -> 7 rows (8..14).
	for (s32 i = 0; i < 7; i++)
		menu.push_back(rectCandidate(525, 172 + 50 * i, 1512, 222 + 50 * i));

	// Seed lands on the header (topmost).
	CHECK(readingOrderFirst(menu) == 0);

	// Down from the header lands on the topmost content element: the header
	// spans the full form width, so every candidate is column-aligned (tier 1)
	// and the nearest one wins — the creative checkbox, first in the settings
	// column. From there, down walks the checkboxes and then enters the list.
	CHECK(nextFocusSpatialIndex(menu, menu[0].center, menu[0].rect, 0, 1) == 4);
	// Down through rows steps one row at a time (same column).
	CHECK(nextFocusSpatialIndex(menu, menu[8].center, menu[8].rect, 0, 1) == 9);
	// Down from the last row exits the list to the Delete/Select Mods/New row:
	// all three align on the column and Select Mods wins the cross-center tie
	// (it sits centered under the list).
	CHECK(nextFocusSpatialIndex(menu, menu[14].center, menu[14].rect, 0, 1) == 2);
	// Down from Select Mods reaches Play (the only column-aligned candidate
	// below it) — the CEO's "down, down, Play" chain.
	CHECK(nextFocusSpatialIndex(menu, menu[2].center, menu[2].rect, 0, 1) == 7);

	// Left from the top rows reaches the settings checkbox column, never the
	// tabs: row 0's band overlaps the damage checkbox (tier 1), row 1 the host
	// checkbox, and from row 2 down nothing aligns so the fallback picks the
	// nearest left-half-plane candidate (the Delete row — the only thing left
	// of the lower rows).
	CHECK(nextFocusSpatialIndex(menu, menu[8].center, menu[8].rect, -1, 0) == 5);
	CHECK(nextFocusSpatialIndex(menu, menu[9].center, menu[9].rect, -1, 0) == 6);
	CHECK(nextFocusSpatialIndex(menu, menu[10].center, menu[10].rect, -1, 0) == 1);
	// No horizontal move from anywhere in the list ever selects the header.
	for (s32 i = 8; i <= 14; i++) {
		s32 left = nextFocusSpatialIndex(menu, menu[i].center, menu[i].rect, -1, 0);
		CHECK(left != 0);
	}
}

TEST_CASE("spatial selection: stock Content tab subtab chain (round 3)",
		"[focusnavigator]") {
	// Geometry transcribed from builtin/mainmenu/tab_content.lua through the
	// fstk tabview wrapper (content shifted by the 0.85u header band), x100
	// units. The subtab header has an explicit size (no auto width); the
	// package table's widget is not a candidate — its rows are the activation
	// points. This is the CEO's model: subtab row, one down the list, one
	// more down Browse.
	FocusCandidate subtab = rectCandidate(40, 125, 670, 185);
	subtab.section_header = true;
	std::vector<FocusCandidate> menu = {
		subtab,                            // 0: content_subtab header
		rectCandidate(40, 665, 670, 755),  // 1: btn_contentdb (Browse)
	};
	// Package rows: table [40,185]-[670,645], row height 50 -> 9 rows (2..10).
	for (s32 i = 0; i < 9; i++)
		menu.push_back(rectCandidate(40, 185 + 50 * i, 670, 235 + 50 * i));

	// Down from the subtab header enters the first row of the list.
	CHECK(nextFocusSpatialIndex(menu, menu[0].center, menu[0].rect, 0, 1) == 2);
	// Down through the rows steps one row at a time.
	CHECK(nextFocusSpatialIndex(menu, menu[2].center, menu[2].rect, 0, 1) == 3);
	// Down from the last row exits the list to the Browse button.
	CHECK(nextFocusSpatialIndex(menu, menu[10].center, menu[10].rect, 0, 1) == 1);
	// Up from the first row returns to the subtab header (headers are
	// vertical targets; left/right on a focused header cycles its tabs).
	CHECK(nextFocusSpatialIndex(menu, menu[2].center, menu[2].rect, 0, -1) == 0);
	// Horizontal moves on rows never target the header; nothing else shares
	// the column, so they are layout edges (no wrap-around).
	CHECK(nextFocusSpatialIndex(menu, menu[5].center, menu[5].rect, -1, 0) == -1);
	CHECK(nextFocusSpatialIndex(menu, menu[5].center, menu[5].rect, 1, 0) == -1);
}

TEST_CASE("tab cycling math", "[focusnavigator]") {
	// Left/right on a focused tab header cycles its tabs, wrapping at both
	// ends (same convention as LB/RB section cycling).
	CHECK(cycleTabIndex(0, 3, 1) == 1);
	CHECK(cycleTabIndex(1, 3, 1) == 2);
	CHECK(cycleTabIndex(2, 3, 1) == 0); // wraps forward at the last tab
	CHECK(cycleTabIndex(0, 3, -1) == 2); // wraps backward at the first tab
	CHECK(cycleTabIndex(1, 3, -1) == 0);
	CHECK(cycleTabIndex(0, 1, 1) == 0); // single tab stays put
	CHECK(cycleTabIndex(0, 0, 1) == -1); // nothing to cycle
}

TEST_CASE("contained background widgets are suppressed", "[focusnavigator]") {
	// Round 7: Mineclonia's inventory tabs are two stacked focusable buttons
	// — a background button with an icon button inside it. Both are real click
	// targets, but navigation must present one stop per visual element: the
	// contained icon, never the background.
	FocusCandidate background = rectCandidate(216, 32, 286, 99); // outer, 70x67
	FocusCandidate icon = rectCandidate(227, 43, 274, 90);       // inner, 47x47
	std::vector<FocusCandidate> candidates = { background, icon };

	markContainedWidgets(candidates, candidates.size());
	CHECK(candidates[0].skip);       // background is suppressed
	CHECK_FALSE(candidates[1].skip); // icon stays the target

	// The suppressed background is never a navigation target or a seed.
	CHECK(nextFocusSpatialIndex(candidates, icon.center, icon.rect, 1, 0) == -1);
	CHECK(readingOrderFirst(candidates) == 1);

	// Nested chains mark every container and leave only the innermost widget.
	std::vector<FocusCandidate> nested = {
		rectCandidate(0, 0, 300, 300),     // 0: outermost
		rectCandidate(50, 50, 250, 250),   // 1: middle
		rectCandidate(100, 100, 150, 150), // 2: innermost
	};
	markContainedWidgets(nested, nested.size());
	CHECK(nested[0].skip);
	CHECK(nested[1].skip);
	CHECK_FALSE(nested[2].skip);

	// Partially overlapping (non-containing) widgets both stay: suppression is
	// strictly about containment, not overlap.
	std::vector<FocusCandidate> overlap = {
		rectCandidate(0, 0, 100, 100),
		rectCandidate(50, 50, 150, 150),
	};
	markContainedWidgets(overlap, overlap.size());
	CHECK_FALSE(overlap[0].skip);
	CHECK_FALSE(overlap[1].skip);

	// Identical rects: neither strictly contains the other, so both stay.
	std::vector<FocusCandidate> identical = {
		rectCandidate(10, 10, 60, 60),
		rectCandidate(10, 10, 60, 60),
	};
	markContainedWidgets(identical, identical.size());
	CHECK_FALSE(identical[0].skip);
	CHECK_FALSE(identical[1].skip);

	// Activation points (indices >= widget_count) are never containers and are
	// never suppressed, even when a container widget covers one.
	std::vector<FocusCandidate> with_point = {
		rectCandidate(0, 0, 300, 300),     // 0: widget (container)
		rectCandidate(100, 100, 150, 150), // 1: widget (target)
		rectCandidate(50, 50, 60, 60),     // 2: activation point inside 0
	};
	markContainedWidgets(with_point, 2); // only the first two are widgets
	CHECK(with_point[0].skip);
	CHECK_FALSE(with_point[1].skip);
	CHECK_FALSE(with_point[2].skip);
}

TEST_CASE("button strip detection", "[focusnavigator]") {
	// Rounds 7-8: LB/RB cycles button-based tabs (no real tab control).
	// Every horizontal row of at least 4 similarly-sized buttons is a strip;
	// rows come back top-to-bottom so cycling covers all tab rows (e.g.
	// Mineclonia's inventory tabs at the top and bottom of the screen);
	// ordinary button rows and vertical stacks are not.

	// A clean row of 5 uniform buttons is one strip, left-to-right even when
	// the input is out of order.
	std::vector<FocusCandidate> row = {
		rectCandidate(300, 30, 370, 100),
		rectCandidate(0, 30, 70, 100),
		rectCandidate(150, 30, 220, 100),
		rectCandidate(450, 30, 520, 100),
		rectCandidate(600, 30, 670, 100),
	};
	auto strips = findButtonStrips(row);
	REQUIRE(strips.size() == 1);
	REQUIRE(strips[0].size() == 5);
	CHECK(strips[0][0] == 1); // leftmost (x=0)
	CHECK(strips[0][1] == 2); // x=150
	CHECK(strips[0][2] == 0); // x=300
	CHECK(strips[0][3] == 3); // x=450
	CHECK(strips[0][4] == 4); // x=600

	// Fewer than 4 members: not a strip (a dialog confirm/cancel row).
	std::vector<FocusCandidate> trio = {
		rectCandidate(0, 30, 70, 100),
		rectCandidate(150, 30, 220, 100),
		rectCandidate(300, 30, 370, 100),
	};
	CHECK(findButtonStrips(trio).empty());

	// Two qualifying rows: both come back, topmost first, each left-to-right
	// — even when the bottom row is listed first in the input.
	std::vector<FocusCandidate> two_rows = {
		rectCandidate(0, 500, 70, 570),    // bottom row A
		rectCandidate(150, 500, 220, 570), // bottom row B
		rectCandidate(300, 500, 370, 570), // bottom row C
		rectCandidate(450, 500, 520, 570), // bottom row D
		rectCandidate(0, 30, 70, 100),     // top row A
		rectCandidate(150, 30, 220, 100),  // top row B
		rectCandidate(300, 30, 370, 100),  // top row C
		rectCandidate(450, 30, 520, 100),  // top row D
	};
	strips = findButtonStrips(two_rows);
	REQUIRE(strips.size() == 2);
	CHECK(strips[0] == std::vector<s32>{4, 5, 6, 7}); // topmost row first
	CHECK(strips[1] == std::vector<s32>{0, 1, 2, 3}); // then the bottom row

	// A non-qualifying row between two qualifying ones is skipped, order kept.
	std::vector<FocusCandidate> three_rows = {
		rectCandidate(0, 30, 70, 100),    // top strip member 1
		rectCandidate(150, 30, 220, 100), // top strip member 2
		rectCandidate(300, 30, 370, 100), // top strip member 3
		rectCandidate(450, 30, 520, 100), // top strip member 4
		rectCandidate(0, 300, 70, 370),   // middle row member 1 (only 3)
		rectCandidate(150, 300, 220, 370),
		rectCandidate(300, 300, 370, 370),
		rectCandidate(0, 600, 70, 670),   // bottom strip member 1
		rectCandidate(150, 600, 220, 670),
		rectCandidate(300, 600, 370, 670),
		rectCandidate(450, 600, 520, 670),
		rectCandidate(600, 600, 670, 670),
	};
	strips = findButtonStrips(three_rows);
	REQUIRE(strips.size() == 2);
	CHECK(strips[0] == std::vector<s32>{0, 1, 2, 3});
	CHECK(strips[1] == std::vector<s32>{7, 8, 9, 10, 11});

	// Vertically stacked buttons (one per row) never form a strip.
	std::vector<FocusCandidate> column = {
		rectCandidate(0, 0, 70, 70),
		rectCandidate(0, 100, 70, 170),
		rectCandidate(0, 200, 70, 270),
		rectCandidate(0, 300, 70, 370),
	};
	CHECK(findButtonStrips(column).empty());

	// A row with mixed sizes (heights differing by more than 2x) is not a
	// uniform tab strip.
	std::vector<FocusCandidate> mixed_sizes = {
		rectCandidate(0, 30, 70, 100),   // height 70
		rectCandidate(150, 30, 220, 100),// height 70
		rectCandidate(300, 30, 370, 100),// height 70
		rectCandidate(450, 60, 520, 70), // height 10 (tiny)
	};
	CHECK(findButtonStrips(mixed_sizes).empty());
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

TEST_CASE("digital move gate", "[focusnavigator]") {
	// Direction indices mirror moveDirIndex(): 0=up, 1=down, 2=left, 3=right.
	// Timestamps use a realistic base (ms) so the post-reset cooldown rewind is
	// observable without tripping the "first press always passes" case.

	SECTION("one step per physical press while held") {
		DigitalMoveGate gate;
		CHECK(gate.press(1, 1000));        // fresh DOWN press -> step
		CHECK(gate.isHeld(1));            // direction latched until release
		CHECK_FALSE(gate.press(1, 1100));  // auto-repeat while held -> no step
		CHECK_FALSE(gate.press(1, 1200));  // still held -> no step
		gate.release(1);                   // physical release re-arms
		CHECK_FALSE(gate.isHeld(1));
		CHECK(gate.press(1, 1300));       // next physical press -> step again
	}

	SECTION("cooldown backstop suppresses fast cross-direction presses") {
		DigitalMoveGate gate;
		CHECK(gate.press(1, 1000));        // DOWN steps; cooldown clock = 1000
		CHECK_FALSE(gate.press(3, 1050));  // RIGHT fresh but within COOLDOWN_MS
		gate.release(3);
		CHECK(gate.press(3, 1150));       // past the window (1150-1000) -> step
	}

	SECTION("directions are independent") {
		DigitalMoveGate gate;
		CHECK(gate.press(1, 1000));        // DOWN steps
		CHECK(gate.press(3, 1200));        // RIGHT is a different direction
		CHECK_FALSE(gate.press(1, 1300));  // DOWN still held -> gated
		gate.release(1);
		CHECK(gate.press(1, 1400));        // DOWN re-armed -> step
	}

	SECTION("reset clears gating and rewinds the cooldown") {
		DigitalMoveGate gate;
		CHECK(gate.press(1, 1000));        // step; cooldown clock = 1000
		CHECK(gate.isHeld(1));
		gate.reset();
		CHECK_FALSE(gate.isHeld(1));
		// A press 50 ms after the last step would have been cooldown-suppressed;
		// reset rewound the clock to 0, so it fires again.
		CHECK(gate.press(1, 1050));
	}

	SECTION("out-of-range direction is inert") {
		DigitalMoveGate gate;
		CHECK_FALSE(gate.press(-1, 1000));
		CHECK_FALSE(gate.press(4, 1000));
		gate.release(-1);
		gate.release(4);
		CHECK_FALSE(gate.isHeld(-1));
		CHECK_FALSE(gate.isHeld(4));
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

TEST_CASE("duplicate button delivery is dropped", "[focusnavigator]") {
	// Some controller/SDL stacks deliver one physical press as two identical
	// events in the same millisecond. The phantom re-delivery must not fire a
	// second action (double-tap, cancel of the first press).
	// Same button, same state, same millisecond: duplicate.
	CHECK(FocusNavigator::isDuplicateButtonEvent(0, true, 1000, 0, true, 1000));
	// Still inside the window: duplicate.
	CHECK(FocusNavigator::isDuplicateButtonEvent(0, true, 1000, 0, true, 1009));
	// At the window edge: a fresh event.
	CHECK(!FocusNavigator::isDuplicateButtonEvent(0, true, 1000, 0, true, 1010));
	// State change (press -> release) is never a duplicate.
	CHECK(!FocusNavigator::isDuplicateButtonEvent(0, true, 1000, 0, false, 1000));
	// A different button is never a duplicate.
	CHECK(!FocusNavigator::isDuplicateButtonEvent(0, true, 1000, 1, true, 1000));
	// Before any event was seen, nothing is a duplicate.
	CHECK(!FocusNavigator::isDuplicateButtonEvent(-1, false, 0, 0, true, 0));
	// Real double-tap shapes (separated press-release-press) all pass through.
	CHECK(!FocusNavigator::isDuplicateButtonEvent(0, true, 1000, 0, false, 1080));
	CHECK(!FocusNavigator::isDuplicateButtonEvent(0, false, 1080, 0, true, 1160));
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