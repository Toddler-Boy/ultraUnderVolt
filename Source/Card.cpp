#include <algorithm>
#include <cstdlib>

#include <windows.h>

#include "Card.h"

//-----------------------------------------------------------------------------

namespace
{
	// The driver may round an offset by a clock bin
	constexpr auto	roundingToleranceKhz = 16'000;

	constexpr auto	settleAttempts = 40;
	constexpr auto	settleMilliseconds = DWORD ( 50 );

	bool isSameReading ( const driver::Reading& a, const driver::Reading& b )
	{
		return a.uv == b.uv && a.effectiveKhz == b.effectiveKhz && a.deltaKhz == b.deltaKhz;
	}

	// The clocks can trail a write by a moment: reads until two in a row agree
	bool readSettled ( driver::Driver& driver, std::vector<driver::Reading>& readings, std::wstring& error )
	{
		auto	previous = std::vector<driver::Reading> {};

		for ( auto attempt = 0; attempt < settleAttempts; ++attempt )
		{
			if ( ! driver.read ( readings, error ) )
				return false;
			if ( std::ranges::equal ( readings, previous, isSameReading ) )
				return true;

			previous = readings;
			Sleep ( settleMilliseconds );
		}

		error = L"The curve kept changing after the card was set to stock, so the stock curve could not be read.";
		return false;
	}
}
//-----------------------------------------------------------------------------

namespace card
{
	bool read ( driver::Driver& driver, std::vector<curve::Anchor>& anchors, std::wstring& error )
	{
		auto	live = std::vector<driver::Reading> {};
		if ( ! driver.read ( live, error ) )
			return false;

		auto	liveDeltas = std::vector<int> {};
		for ( const auto& reading : live )
			liveDeltas.push_back ( reading.deltaKhz );

		auto		stock = std::vector<driver::Reading> {};
		const auto	isStock = std::ranges::all_of ( liveDeltas, [] ( int delta ) { return delta == 0; } );

		if ( isStock )
		{
			if ( ! readSettled ( driver, stock, error ) )
				return false;
		}
		else
		{
			const auto	isMeasured = driver.write ( std::vector<int> ( live.size (), 0 ), error ) && readSettled ( driver, stock, error );

			if ( auto restoreError = std::wstring {}; ! driver.write ( liveDeltas, restoreError ) )
			{
				error = L"The card was set to stock to read its curve, and the previous curve could not be put back.\n\n" + restoreError;
				return false;
			}

			if ( ! isMeasured )
				return false;
		}

		if ( stock.size () != live.size () )
		{
			error = L"The curve changed while it was read. Open ultraUnderVolt again.";
			return false;
		}

		anchors.clear ();
		for ( auto i = size_t ( 0 ); i < live.size (); ++i )
			anchors.push_back ( { stock[ i ].uv, stock[ i ].effectiveKhz, stock[ i ].effectiveKhz + liveDeltas[ i ] } );

		return true;
	}

	bool write ( driver::Driver& driver, const std::vector<curve::Anchor>& anchors, const std::vector<int>& clocksKhz, std::wstring& error )
	{
		auto	deltas = std::vector<int> {};
		for ( auto i = size_t ( 0 ); i < anchors.size (); ++i )
			deltas.push_back ( clocksKhz[ i ] - anchors[ i ].stockKhz );

		return driver.write ( deltas, error );
	}

	std::vector<int> offsets ( const std::vector<curve::Anchor>& anchors )
	{
		auto	offsetsKhz = std::vector<int> {};
		for ( const auto& anchor : anchors )
			offsetsKhz.push_back ( anchor.liveKhz - anchor.stockKhz );

		return offsetsKhz;
	}

	bool hasOffsets ( const std::vector<curve::Anchor>& anchors, const std::vector<int>& offsetsKhz )
	{
		return std::ranges::equal ( offsets ( anchors ), offsetsKhz, [] ( int a, int b ) { return std::abs ( a - b ) <= roundingToleranceKhz; } );
	}

	bool writeOffsets ( driver::Driver& driver, const std::vector<int>& offsetsKhz, std::wstring& error )
	{
		return driver.write ( offsetsKhz, error );
	}
}
//-----------------------------------------------------------------------------
