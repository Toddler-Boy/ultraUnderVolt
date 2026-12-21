#pragma once

#include <string>
#include <vector>

#include "Curve.h"
#include "Driver.h"

//-----------------------------------------------------------------------------

// The only place offsets exist: the driver's offsets in, absolute clocks out, and the other way round

namespace card
{
	// Stock is read with every offset at zero, since the driver holds some points at a floor whatever their offset; the
	// live offsets are put back after, and the live clock is stock plus the live offset
	[[ nodiscard ]] bool read ( driver::Driver& driver, std::vector<curve::Anchor>& anchors, std::wstring& error );

	// Each clock minus its stock clock goes to the driver
	[[ nodiscard ]] bool write ( driver::Driver& driver, const std::vector<curve::Anchor>& anchors, const std::vector<int>& clocksKhz,
								 std::wstring& error );
}
//-----------------------------------------------------------------------------
