#pragma once

#include <string>
#include <vector>

#include "Curve.h"
#include "Driver.h"

//-----------------------------------------------------------------------------

// The only place that turns offsets into absolute clocks and back; the profile just keeps the ones last written

namespace card
{
	// Stock is read with every offset at zero, since the driver holds some points at a floor whatever their offset; the
	// live offsets are put back after, and the live clock is stock plus the live offset
	[[ nodiscard ]] bool read ( driver::Driver& driver, std::vector<curve::Anchor>& anchors, std::wstring& error );

	// Each clock minus its stock clock goes to the driver
	[[ nodiscard ]] bool write ( driver::Driver& driver, const std::vector<curve::Anchor>& anchors, const std::vector<int>& clocksKhz,
								 std::wstring& error );

	// The offsets behind the live clocks. The stock curve drifts by more than a clock bin, and every clock with it; the
	// offsets stay as written, so only they tell whether a curve is still the applied one
	[[ nodiscard ]] std::vector<int> offsets ( const std::vector<curve::Anchor>& anchors );
	[[ nodiscard ]] bool hasOffsets ( const std::vector<curve::Anchor>& anchors, const std::vector<int>& offsetsKhz );

	// Exactly what an earlier write () sent
	[[ nodiscard ]] bool writeOffsets ( driver::Driver& driver, const std::vector<int>& offsetsKhz, std::wstring& error );
}
//-----------------------------------------------------------------------------
