#include <algorithm>
#include <cstdlib>

#include "Curve.h"

//-----------------------------------------------------------------------------

namespace
{
	// The driver may round a written clock by a bin
	constexpr auto	liveToleranceKhz = 8'000;

	int interpolate ( int from, int to, long long part, long long whole )
	{
		return from + int ( ( to - from ) * part / whole );
	}
}
//-----------------------------------------------------------------------------

namespace curve
{
	int stockKhzAt ( const std::vector<Anchor>& anchors, int uv )
	{
		if ( uv <= anchors.front ().uv )
			return anchors.front ().stockKhz;

		for ( auto i = size_t ( 1 ); i < anchors.size (); ++i )
		{
			const auto&	lo = anchors[ i - 1 ];
			const auto&	hi = anchors[ i ];

			if ( uv <= hi.uv )
				return hi.uv == lo.uv ? hi.stockKhz : interpolate ( lo.stockKhz, hi.stockKhz, uv - lo.uv, hi.uv - lo.uv );
		}

		return anchors.back ().stockKhz;
	}

	int stockUvFor ( const std::vector<Anchor>& anchors, int khz )
	{
		if ( anchors.front ().stockKhz >= khz )
			return anchors.front ().uv;

		for ( auto i = size_t ( 1 ); i < anchors.size (); ++i )
		{
			const auto&	lo = anchors[ i - 1 ];
			const auto&	hi = anchors[ i ];

			if ( hi.stockKhz >= khz )
				return interpolate ( lo.uv, hi.uv, khz - lo.stockKhz, hi.stockKhz - lo.stockKhz );
		}

		return anchors.back ().uv;
	}

	size_t stockIndexFor ( const std::vector<Anchor>& anchors, int khz )
	{
		const auto	it = std::ranges::find_if ( anchors, [ & ] ( const Anchor& anchor ) { return anchor.stockKhz >= khz; } );
		return size_t ( it - anchors.begin () );
	}

	size_t nearestAnchor ( const std::vector<Anchor>& anchors, int uv )
	{
		const auto	it = std::ranges::min_element ( anchors, {}, [ & ] ( const Anchor& anchor ) { return std::abs ( anchor.uv - uv ); } );
		return size_t ( it - anchors.begin () );
	}

	std::vector<int> stockClocks ( const std::vector<Anchor>& anchors )
	{
		auto	clocks = std::vector<int> {};
		for ( const auto& anchor : anchors )
			clocks.push_back ( anchor.stockKhz );

		return clocks;
	}

	std::vector<int> planPlateau ( const std::vector<Anchor>& anchors, size_t capIndex, int targetKhz )
	{
		auto	clocks = stockClocks ( anchors );
		if ( capIndex >= anchors.size () )
			return clocks;

		const auto	cutUv = std::max ( 0, stockUvFor ( anchors, targetKhz ) - anchors[ capIndex ].uv );

		for ( auto i = firstEditableAnchor; i < anchors.size (); ++i )
		{
			const auto	stock = anchors[ i ].stockKhz;
			const auto	wanted = i < capIndex ? std::min ( stockKhzAt ( anchors, anchors[ i ].uv + cutUv ), targetKhz ) : targetKhz;

			clocks[ i ] = std::clamp ( wanted, stock - driverLimitKhz, stock + driverLimitKhz );
		}

		return clocks;
	}

	void inferPlateau ( const std::vector<Anchor>& anchors, size_t& capIndex, int& targetKhz )
	{
		capIndex = anchors.size () - 1;

		const auto	isStock = std::ranges::all_of ( anchors, [] ( const Anchor& anchor ) { return anchor.liveKhz == anchor.stockKhz; } );
		if ( isStock )
		{
			targetKhz = anchors[ capIndex ].stockKhz;
			return;
		}

		targetKhz = anchors[ capIndex ].liveKhz;

		while ( capIndex > 0 && std::abs ( anchors[ capIndex - 1 ].liveKhz - targetKhz ) <= liveToleranceKhz )
			--capIndex;
	}

	ClockRange plateauClockRange ( const std::vector<Anchor>& anchors, size_t capIndex, int maxCutUv )
	{
		auto	topKhz = 0;
		for ( auto i = capIndex; i < anchors.size (); ++i )
			topKhz = std::max ( topKhz, anchors[ i ].stockKhz );

		const auto&	cap = anchors[ capIndex ];
		return { topKhz - driverLimitKhz, std::min ( stockKhzAt ( anchors, cap.uv + maxCutUv ), cap.stockKhz + driverLimitKhz ) };
	}

	size_t firstUsableCap ( const std::vector<Anchor>& anchors, int maxCutUv )
	{
		for ( auto i = size_t ( 0 ); i < anchors.size (); ++i )
			if ( ! plateauClockRange ( anchors, i, maxCutUv ).isEmpty () )
				return i;

		return anchors.size () - 1;
	}
}
//-----------------------------------------------------------------------------
