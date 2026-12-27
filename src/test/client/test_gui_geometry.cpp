// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "gui/guiInventoryList.h"
#include "gui/guiTable.h"

#include "catch.h"

/* Unit tests for the gamepad container geometry helpers (T9 step 1).
 *
 * The helpers are pure statics so they can be tested without a GUI
 * environment; the instance methods that compose them (getSlotRect,
 * getRowCenter) follow the engine's normal hit-test paths and are
 * validated through manual in-game testing, like the rest of T2/T9.
 */

namespace {

// Mirrors GUIInventoryList::getItemIndexAtPos()'s index expression
// (guiInventoryList.cpp) so the round-trip below tests the same math the
// engine hit-test uses. If the engine expression changes, this mirror and
// the helper must change together.
s32 mirroredSlotIndexAt(v2s32 base_pos, v2s32 geom, v2f32 slot_spacing,
		v2s32 p)
{
	return static_cast<s32>((p.X - base_pos.X) / slot_spacing.X)
			+ static_cast<s32>((p.Y - base_pos.Y) / slot_spacing.Y) * geom.X;
}

// Mirrors GUITable::getRowAt()'s row expression (guiTable.cpp).
s32 mirroredRowAt(s32 y, s32 absolute_top_y, s32 scrollpos, s32 rowheight)
{
	s32 rel_y = y - absolute_top_y - 1;
	return (rel_y + scrollpos) / rowheight;
}

}

TEST_CASE("GUIInventoryList slot rect math", "[gui][geometry]")
{
	const v2s32 base(100, 50);
	const v2s32 geom(4, 3);
	const v2s32 slot_size(20, 20);
	const v2f32 spacing(24.f, 24.f);

	SECTION("slots land on the grid with slot-size rects")
	{
		core::rect<s32> r0 = GUIInventoryList::slotRectForLocalIndex(
				base, geom, slot_size, spacing, 0);
		REQUIRE(r0.UpperLeftCorner == base);
		REQUIRE(r0.LowerRightCorner == base + slot_size);

		core::rect<s32> r1 = GUIInventoryList::slotRectForLocalIndex(
				base, geom, slot_size, spacing, 1);
		REQUIRE(r1.UpperLeftCorner == base + v2s32(24, 0));

		core::rect<s32> r4 = GUIInventoryList::slotRectForLocalIndex(
				base, geom, slot_size, spacing, 4);
		REQUIRE(r4.UpperLeftCorner == base + v2s32(0, 24));

		core::rect<s32> r5 = GUIInventoryList::slotRectForLocalIndex(
				base, geom, slot_size, spacing, 5);
		REQUIRE(r5.UpperLeftCorner == base + v2s32(24, 24));

		core::rect<s32> rlast = GUIInventoryList::slotRectForLocalIndex(
				base, geom, slot_size, spacing, geom.X * geom.Y - 1);
		REQUIRE(rlast.UpperLeftCorner == base + v2s32(72, 48));
	}

	SECTION("slot centers hit-test back to the same slot index")
	{
		for (s32 local_i = 0; local_i < geom.X * geom.Y; ++local_i) {
			core::rect<s32> rect = GUIInventoryList::slotRectForLocalIndex(
					base, geom, slot_size, spacing, local_i);
			v2s32 center = rect.getCenter();
		CAPTURE(local_i);
			REQUIRE(mirroredSlotIndexAt(base, geom, spacing, center) == local_i);
		}
	}
}

TEST_CASE("GUITable row center math", "[gui][geometry]")
{
	const s32 top = 200;
	const s32 rowheight = 20;

	SECTION("unscrolled rows round-trip through getRowAt's expression")
	{
		for (s32 i = 0; i < 10; ++i) {
			s32 y = GUITable::visibleRowCenterY(top, 0, rowheight, i);
			CAPTURE(i);
			REQUIRE(mirroredRowAt(y, top, 0, rowheight) == i);
		}
	}

	SECTION("scrolled rows round-trip at any scroll position")
	{
		for (s32 scrollpos : {0, 7, 17, 40, 99}) {
			for (s32 i = 0; i < 10; ++i) {
				s32 y = GUITable::visibleRowCenterY(top, scrollpos, rowheight, i);
				CAPTURE(scrollpos);
				CAPTURE(i);
				REQUIRE(mirroredRowAt(y, top, scrollpos, rowheight) == i);
			}
		}
	}

	SECTION("known values")
	{
		// top + 1 + i*rowheight - scrollpos + rowheight/2
		REQUIRE(GUITable::visibleRowCenterY(top, 0, rowheight, 0) == 211);
		REQUIRE(GUITable::visibleRowCenterY(top, 0, rowheight, 3) == 271);
		REQUIRE(GUITable::visibleRowCenterY(top, 17, rowheight, 2) == 234);
	}
}