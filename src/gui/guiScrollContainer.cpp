// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2020 DS

#include "guiScrollContainer.h"
#include <IGUIEnvironment.h>

#include "log.h"      // infostream for the optional scroll trace
#include "porting.h"  // porting::getTimeMs (scroll trace stamp)
#include "settings.h" // gamepad_menu_nav_debug

#include <algorithm> // std::min/std::max (scroll position clamping)
#include <cmath>     // std::lround (pixel -> scrollbar-unit rounding)

GUIScrollContainer::GUIScrollContainer(gui::IGUIEnvironment *env,
		gui::IGUIElement *parent, s32 id, const core::rect<s32> &rectangle,
		const std::string &orientation, f32 scrollfactor) :
		gui::IGUIElement(gui::EGUIET_ELEMENT, env, parent, id, rectangle),
		m_scrollbar(nullptr), m_scrollfactor(scrollfactor)
{
	if (orientation == "vertical")
		m_orientation = VERTICAL;
	else if (orientation == "horizontal")
		m_orientation = HORIZONTAL;
	else
		m_orientation = UNDEFINED;
}

bool GUIScrollContainer::OnEvent(const SEvent &event)
{
	if (event.EventType == EET_MOUSE_INPUT_EVENT &&
			event.MouseInput.Event == EMIE_MOUSE_WHEEL &&
			!event.MouseInput.isLeftPressed() && m_scrollbar) {
		Environment->setFocus(m_scrollbar);
		bool retval = m_scrollbar->OnEvent(event);

		// a hacky fix for updating the hovering and co.
		IGUIElement *hovered_elem = getElementFromPoint(core::position2d<s32>(
				event.MouseInput.X, event.MouseInput.Y));
		SEvent mov_event = event;
		mov_event.MouseInput.Event = EMIE_MOUSE_MOVED;
		Environment->postEventFromUser(mov_event);
		if (hovered_elem)
			hovered_elem->OnEvent(mov_event);

		return retval;
	}

	return IGUIElement::OnEvent(event);
}

void GUIScrollContainer::draw()
{
	if (isVisible()) {
		for (auto child : Children)
			if (child->isNotClipped() ||
					AbsoluteClippingRect.isRectCollided(
							child->getAbsolutePosition()))
				child->draw();
	}
}

void GUIScrollContainer::setScrollBar(GUIScrollBar *scrollbar)
{
	m_scrollbar = scrollbar;

	if (m_scrollbar && m_content_padding_px.has_value() && m_scrollfactor != 0.0f) {
		// Set the scrollbar max value based on the content size.

		// Get content size based on elements
		core::rect<s32> size;
		for (gui::IGUIElement *e : Children) {
			core::rect<s32> abs_rect = e->getAbsolutePosition();
			size.addInternalPoint(abs_rect.LowerRightCorner);
		}

		s32 visible_content_px = (
			m_orientation == VERTICAL
				? AbsoluteClippingRect.getHeight()
				: AbsoluteClippingRect.getWidth()
		);

		s32 total_content_px = *m_content_padding_px + (
			m_orientation == VERTICAL
				? (size.LowerRightCorner.Y - AbsoluteClippingRect.UpperLeftCorner.Y)
				: (size.LowerRightCorner.X - AbsoluteClippingRect.UpperLeftCorner.X)
		);

		s32 hidden_content_px = std::max<s32>(0, total_content_px - visible_content_px);
		m_scrollbar->setMin(0);
		m_scrollbar->setMax(std::ceil(hidden_content_px / std::fabs(m_scrollfactor)));

		// Note: generally, the scrollbar has the same size as the scroll container.
		// However, in case it isn't, proportional adjustments are needed.
		s32 scrollbar_px = (
			m_scrollbar->isHorizontal()
				? m_scrollbar->getRelativePosition().getWidth()
				: m_scrollbar->getRelativePosition().getHeight()
		);

		m_scrollbar->setPageSize((total_content_px * scrollbar_px) / visible_content_px);
	}
}

void GUIScrollContainer::updateScrolling()
{
	s32 pos = m_scrollbar->getPos();
	core::rect<s32> rect = getRelativePosition();

	if (m_orientation == VERTICAL)
		rect.UpperLeftCorner.Y = pos * m_scrollfactor;
	else if (m_orientation == HORIZONTAL)
		rect.UpperLeftCorner.X = pos * m_scrollfactor;

	setRelativePosition(rect);
}

void GUIScrollContainer::scrollRectIntoView(const core::rect<s32> &abs_target)
{
	if (!m_scrollbar || m_scrollfactor == 0.0f)
		return;

	// The visible window is the clipping parent's (the scroll_container
	// formspec element's clipper) absolute rect: fixed, while this
	// container's own rect — and its clipping rect, recomputed on every move
	// — travel with the content offset.
	const core::rect<s32> window = getParent()
			? getParent()->getAbsolutePosition()
			: AbsoluteClippingRect;

	// How far the target sticks out of the window along the scroll axis:
	// positive when it is past the lower/forward edge, negative when it is
	// above/before the upper edge, 0 when already visible.
	s32 delta_px = 0;
	if (m_orientation == VERTICAL) {
		if (abs_target.LowerRightCorner.Y > window.LowerRightCorner.Y)
			delta_px = abs_target.LowerRightCorner.Y - window.LowerRightCorner.Y;
		else if (abs_target.UpperLeftCorner.Y < window.UpperLeftCorner.Y)
			delta_px = abs_target.UpperLeftCorner.Y - window.UpperLeftCorner.Y;
	} else if (m_orientation == HORIZONTAL) {
		if (abs_target.LowerRightCorner.X > window.LowerRightCorner.X)
			delta_px = abs_target.LowerRightCorner.X - window.LowerRightCorner.X;
		else if (abs_target.UpperLeftCorner.X < window.UpperLeftCorner.X)
			delta_px = abs_target.UpperLeftCorner.X - window.UpperLeftCorner.X;
	}
	if (delta_px == 0)
		return;

	// The content offset along the axis equals pos * m_scrollfactor (the
	// factor is signed so forward scrolling moves the content backwards),
	// so moving the content by delta_px moves pos by -delta_px / factor.
	// Round away from zero: any overhang scrolls at least one full unit, so
	// the target always ends up inside the window — rounding toward zero
	// would leave a sliver-clipped focus stranded until the overhang grew
	// past half a unit.
	f32 signed_delta = -(f32)delta_px / m_scrollfactor;
	s32 delta_pos = signed_delta > 0.f
			? (s32)std::ceil(signed_delta)
			: (s32)std::floor(signed_delta);
	if (delta_pos == 0)
		return; // unreachable while delta_px != 0; keeps the intent explicit

	s32 old_pos = m_scrollbar->getPos();
	s32 pos = old_pos + delta_pos;
	pos = std::min(std::max(pos, m_scrollbar->getMin()), m_scrollbar->getMax());
	if (pos == old_pos)
		return;

	// Debug trace (round 8): every scroll this container performs, so the
	// log shows when the view follows the focus and by how much — the
	// evidence base for the "something bounces" report.
	if (g_settings->getBool("gamepad_menu_nav_debug"))
		infostream << "[focusnav] scroll #" << getID() << " ("
				<< (m_orientation == VERTICAL ? "V" : "H")
				<< ") pos " << old_pos << "->" << pos
				<< " delta_px=" << delta_px
				<< " @" << porting::getTimeMs() << "\n";

	m_scrollbar->setPos(pos);
	updateScrolling();
}
