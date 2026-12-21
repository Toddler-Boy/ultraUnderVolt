#pragma once

#include <cstddef>
#include <vector>

//-----------------------------------------------------------------------------

// Plateau planning on the voltage/frequency curve. Every clock here is absolute; offsets exist only in card::read and
// card::write

namespace curve
{
	struct Anchor
	{
		int	uv;			// fixed by the driver
		int	stockKhz;
		int	liveKhz;	// what the driver holds for this voltage now
	};

	struct ClockRange
	{
		int	loKhz;
		int	hiKhz;

		[[ nodiscard ]] bool isEmpty () const { return loKhz > hiKhz; }
	};

	// The most the driver can move one point away from stock
	constexpr auto	driverLimitKhz = 1'000'000;

	// The lowest anchor stays at stock: the tool its table layout was verified with never writes it
	constexpr auto	firstEditableAnchor = size_t ( 1 );

	// Between anchors on the stock curve; flat beyond both ends
	[[ nodiscard ]] int stockKhzAt ( const std::vector<Anchor>& anchors, int uv );

	// Lowest voltage at which stock reaches khz, between anchors; the top anchor's voltage when it never does
	[[ nodiscard ]] int stockUvFor ( const std::vector<Anchor>& anchors, int khz );

	// Lowest anchor whose stock clock reaches khz, or anchors.size () when none does
	[[ nodiscard ]] size_t stockIndexFor ( const std::vector<Anchor>& anchors, int khz );

	[[ nodiscard ]] size_t nearestAnchor ( const std::vector<Anchor>& anchors, int uv );

	[[ nodiscard ]] std::vector<int> stockClocks ( const std::vector<Anchor>& anchors );

	// The clock per anchor for a plateau: the cap anchor and all above it run at targetKhz; below the cap every anchor
	// runs the stock clock of a voltage as much higher as the cap anchor is cut, so none is cut deeper
	[[ nodiscard ]] std::vector<int> planPlateau ( const std::vector<Anchor>& anchors, size_t capIndex, int targetKhz );

	// The handle that plans the live curve; a live curve at stock gives the top anchor at its stock clock
	void inferPlateau ( const std::vector<Anchor>& anchors, size_t& capIndex, int& targetKhz );

	// Low end: every anchor from the cap up still reaches the plateau, or the curve climbs again above the cap. High end:
	// at most maxCutUv below the voltage stock needs for the clock
	[[ nodiscard ]] ClockRange plateauClockRange ( const std::vector<Anchor>& anchors, size_t capIndex, int maxCutUv );

	// Lowest cap anchor with any possible plateau clock
	[[ nodiscard ]] size_t firstUsableCap ( const std::vector<Anchor>& anchors, int maxCutUv );
}
//-----------------------------------------------------------------------------
