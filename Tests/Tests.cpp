#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include <windows.h>

#include "Curve.h"
#include "Profile.h"
#include "VfBuffers.h"

//-----------------------------------------------------------------------------

namespace
{
	auto	failures = 0;

	void check ( bool condition, const char* what, int line )
	{
		if ( condition )
			return;

		std::printf ( "FAIL line %d: %s\n", line, what );
		++failures;
	}

	#define CHECK( condition ) check ( ( condition ), #condition, __LINE__ )

	constexpr auto	maxCutUv = 100'000;

	std::vector<curve::Anchor> stockCurve ()
	{
		auto	anchors = std::vector<curve::Anchor> {};
		auto	uv = 700'000;

		for ( auto i = 0; i < 60; ++i )
		{
			const auto	khz = 1'500'000 + i * 20'000;
			anchors.push_back ( { uv, khz, khz } );
			uv += ( i % 4 == 3 ) ? 10'000 : 5'000;
		}

		return anchors;
	}

	void testPlateauAboveStock ()
	{
		const auto	anchors = stockCurve ();
		const auto	cap = size_t ( 30 );
		const auto	target = anchors[ cap + 9 ].stockKhz;
		const auto	cutUv = anchors[ cap + 9 ].uv - anchors[ cap ].uv;
		const auto	clocks = curve::planPlateau ( anchors, cap, target );

		CHECK ( clocks.size () == anchors.size () );

		for ( auto i = size_t ( 0 ); i < anchors.size (); ++i )
		{
			CHECK ( clocks[ i ] <= target );

			if ( i >= cap )
				CHECK ( clocks[ i ] == target );
			else if ( i == 0 )
				CHECK ( clocks[ i ] == anchors[ i ].stockKhz );	// the lowest anchor is never written
			else
			{
				CHECK ( clocks[ i ] == curve::stockKhzAt ( anchors, anchors[ i ].uv + cutUv ) );
				CHECK ( curve::stockUvFor ( anchors, clocks[ i ] ) - anchors[ i ].uv <= cutUv );	// no deeper cut than at the cap
			}

			if ( i > 0 )
				CHECK ( clocks[ i ] >= clocks[ i - 1 ] );	// never descends
		}
	}

	void testPlateauBelowStock ()
	{
		const auto	anchors = stockCurve ();
		const auto	cap = size_t ( 30 );
		const auto	target = anchors[ cap ].stockKhz - 200'000;
		const auto	clocks = curve::planPlateau ( anchors, cap, target );

		for ( auto i = size_t ( 0 ); i < anchors.size (); ++i )
			CHECK ( clocks[ i ] == std::min ( anchors[ i ].stockKhz, target ) );	// the stock curve, clipped
	}

	void testDriverLimitAndBounds ()
	{
		auto	anchors = stockCurve ();
		anchors.back ().stockKhz = 5'000'000;

		const auto	clocks = curve::planPlateau ( anchors, 10, anchors[ 10 ].stockKhz );
		CHECK ( clocks.back () == 5'000'000 - curve::driverLimitKhz );

		CHECK ( curve::planPlateau ( anchors, anchors.size (), 1'000'000 ) == curve::stockClocks ( anchors ) );
		CHECK ( curve::planPlateau ( {}, 0, 1'000'000 ).empty () );
	}

	void testInferRoundTrip ()
	{
		auto		anchors = stockCurve ();
		const auto	cap = size_t ( 22 );
		const auto	target = anchors[ cap ].stockKhz + 95'000;
		const auto	clocks = curve::planPlateau ( anchors, cap, target );

		for ( auto i = size_t ( 0 ); i < anchors.size (); ++i )
			anchors[ i ].liveKhz = clocks[ i ] + ( ( i % 2 ) != 0 ? 3'000 : -3'000 );	// driver rounding

		auto	gotCap = size_t ( 0 );
		auto	gotTarget = 0;
		curve::inferPlateau ( anchors, gotCap, gotTarget );

		CHECK ( gotCap == cap );
		CHECK ( std::abs ( gotTarget - target ) <= 3'000 );

		for ( auto& anchor : anchors )
			anchor.liveKhz = anchor.stockKhz;

		// At stock the handle plans exactly the stock curve
		curve::inferPlateau ( anchors, gotCap, gotTarget );
		CHECK ( gotCap == anchors.size () - 1 );
		CHECK ( gotTarget == anchors.back ().stockKhz );
		CHECK ( curve::planPlateau ( anchors, gotCap, gotTarget ) == curve::stockClocks ( anchors ) );
	}

	void testHelpers ()
	{
		const auto	anchors = stockCurve ();

		CHECK ( curve::nearestAnchor ( anchors, anchors[ 17 ].uv + 2'000 ) == 17 );
		CHECK ( curve::nearestAnchor ( anchors, 0 ) == 0 );
		CHECK ( curve::nearestAnchor ( anchors, 9'000'000 ) == anchors.size () - 1 );
		CHECK ( curve::stockIndexFor ( anchors, anchors[ 40 ].stockKhz ) == 40 );
		CHECK ( curve::stockIndexFor ( anchors, 99'000'000 ) == anchors.size () );

		CHECK ( curve::stockKhzAt ( anchors, anchors[ 12 ].uv ) == anchors[ 12 ].stockKhz );
		CHECK ( curve::stockKhzAt ( anchors, ( anchors[ 12 ].uv + anchors[ 13 ].uv ) / 2 ) == ( anchors[ 12 ].stockKhz + anchors[ 13 ].stockKhz ) / 2 );
		CHECK ( curve::stockKhzAt ( anchors, 0 ) == anchors.front ().stockKhz );
		CHECK ( curve::stockKhzAt ( anchors, 9'000'000 ) == anchors.back ().stockKhz );
		CHECK ( curve::stockUvFor ( anchors, anchors[ 12 ].stockKhz ) == anchors[ 12 ].uv );
		CHECK ( curve::stockUvFor ( anchors, ( anchors[ 12 ].stockKhz + anchors[ 13 ].stockKhz ) / 2 ) == ( anchors[ 12 ].uv + anchors[ 13 ].uv ) / 2 );

		const auto	range = curve::plateauClockRange ( anchors, 20, maxCutUv );
		CHECK ( range.hiKhz == curve::stockKhzAt ( anchors, anchors[ 20 ].uv + maxCutUv ) );
		CHECK ( curve::stockUvFor ( anchors, range.hiKhz ) - anchors[ 20 ].uv <= maxCutUv );
		CHECK ( range.loKhz == anchors.back ().stockKhz - curve::driverLimitKhz );
		CHECK ( curve::firstUsableCap ( anchors, maxCutUv ) == 0 );
	}

	void testPlateauStaysFlatAboveCap ()
	{
		auto	tall = stockCurve ();
		tall.back ().stockKhz = 5'000'000;	// a top anchor no plateau near the cap can be pulled down to

		CHECK ( curve::firstUsableCap ( tall, maxCutUv ) == tall.size () - 1 );
		CHECK ( curve::plateauClockRange ( tall, tall.size () - 2, maxCutUv ).isEmpty () );

		const auto	anchors = stockCurve ();
		const auto	cap = size_t ( 20 );
		const auto	range = curve::plateauClockRange ( anchors, cap, maxCutUv );
		const auto	clocks = curve::planPlateau ( anchors, cap, range.loKhz );

		for ( auto i = cap; i < anchors.size (); ++i )
			CHECK ( clocks[ i ] == range.loKhz );	// every anchor from the cap up reaches the plateau
	}

	void testBuffers ()
	{
		auto		status = std::vector<uint8_t> ( vfBuffers::statusSize, 0 );
		auto		control = std::vector<uint8_t> ( vfBuffers::controlSize, 0 );
		const auto	core = 127;

		for ( auto i = 0; i < core + 5; ++i )
		{
			auto*	entry = status.data () + vfBuffers::statusBase + size_t ( i ) * vfBuffers::statusStride;

			vfBuffers::write32 ( entry + vfBuffers::statusType, i < core ? 0 : 1 );	// memory clock slots follow the core ones
			vfBuffers::write32 ( entry + vfBuffers::statusFrequency, 225'000 + i * 22'000 );
			vfBuffers::write32 ( entry + vfBuffers::statusVoltage, 450'000 + i * 5'000 );
		}

		const auto	points = vfBuffers::decodeStatus ( status );

		CHECK ( points.size () == size_t ( core ) );
		CHECK ( points.front ().uv == 450'000 && points.front ().khz == 225'000 );
		CHECK ( points.back ().uv == 450'000 + ( core - 1 ) * 5'000 );
		CHECK ( vfBuffers::isPlausible ( points ) );

		// LACT's reading of the same buffer: frequency at 0x48 + i * 0x1C, voltage right after it
		CHECK ( vfBuffers::read32 ( status.data () + 0x48 + 3 * 0x1C ) == points[ 3 ].khz );
		CHECK ( vfBuffers::read32 ( status.data () + 0x48 + 3 * 0x1C + 4 ) == points[ 3 ].uv );

		// The same offset position, as two independent write-ups of the control table describe it
		CHECK ( vfBuffers::controlDeltaBase + 5 * vfBuffers::controlStride == 0x64 + ( 5 - 1 ) * 36 + 0x18 );
		CHECK ( vfBuffers::controlDeltaBase + 5 * vfBuffers::controlStride == 0x44 + 5 * 36 + 20 );
		CHECK ( vfBuffers::versionWord ( vfBuffers::statusSize, 1 ) == 0x00011C28 );
		CHECK ( vfBuffers::versionWord ( vfBuffers::controlSize, 1 ) == 0x00012420 );

		auto	collapsed = status;
		for ( auto i = 0; i < core; ++i )
			vfBuffers::write32 ( collapsed.data () + vfBuffers::statusBase + size_t ( i ) * vfBuffers::statusStride + vfBuffers::statusFrequency, 300'000 );

		CHECK ( ! vfBuffers::isPlausible ( vfBuffers::decodeStatus ( collapsed ) ) );
		CHECK ( vfBuffers::decodeStatus ( std::vector<uint8_t> ( vfBuffers::statusSize, 0 ) ).empty () );

		vfBuffers::writeDelta ( control, 0, 111 );
		vfBuffers::writeDelta ( control, 80, -250'000 );
		vfBuffers::writeDelta ( control, vfBuffers::maxPoints - 1, 7 );

		CHECK ( vfBuffers::readDelta ( control, 0 ) == 111 && vfBuffers::read32 ( control.data () + 0x58 ) == 111 );
		CHECK ( vfBuffers::readDelta ( control, 80 ) == -250'000 );
		CHECK ( vfBuffers::readDelta ( control, vfBuffers::maxPoints - 1 ) == 7 );
		CHECK ( vfBuffers::readDelta ( control, 79 ) == 0 && vfBuffers::readDelta ( control, 81 ) == 0 );
	}

	void testProfile ()
	{
		wchar_t	temp[ MAX_PATH ] = {};
		GetTempPathW ( MAX_PATH, temp );

		const auto	folder = std::wstring ( temp ) + L"ultraUnderVolt_test";
		const auto	file = folder + L"\\profile.txt";

		const auto	saved = profile::Data { 900'000, 2'650'000, { 895'000, 900'000, 905'000 }, { 2'640'000, 2'650'000, 2'650'000 }, { 709'000, 641'000, -40'000 } };
		CHECK ( profile::save ( file, saved ) );

		auto	loaded = profile::Data {};
		CHECK ( profile::load ( file, loaded ) );
		CHECK ( loaded.capUv == saved.capUv && loaded.targetKhz == saved.targetKhz && loaded.uv == saved.uv && loaded.clockKhz == saved.clockKhz );
		CHECK ( loaded.offsetKhz == saved.offsetKhz );
		CHECK ( ! profile::load ( folder + L"\\missing.txt", loaded ) );

		const auto	write = [ & ] ( std::string_view text )
		{
			const auto	handle = CreateFileW ( file.c_str (), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr );
			auto		written = DWORD ( 0 );
			WriteFile ( handle, text.data (), DWORD ( text.size () ), &written, nullptr );
			CloseHandle ( handle );
		};

		// Version 1 held offsets, not clocks: never read
		write ( "ultraUnderVolt 1\n900000 2650000\n1\n900000 180000\n" );
		CHECK ( ! profile::load ( file, loaded ) );

		// Version 2 held clocks without their offsets
		write ( "ultraUnderVolt 2\n900000 2650000\n2\n895000 2640000\n900000 2650000\n" );
		CHECK ( profile::load ( file, loaded ) );
		CHECK ( loaded.uv.size () == 2 && loaded.clockKhz[ 1 ] == 2'650'000 && loaded.offsetKhz.empty () );

		DeleteFileW ( file.c_str () );
		RemoveDirectoryW ( folder.c_str () );
	}
}
//-----------------------------------------------------------------------------

int main ()
{
	testPlateauAboveStock ();
	testPlateauBelowStock ();
	testDriverLimitAndBounds ();
	testInferRoundTrip ();
	testHelpers ();
	testPlateauStaysFlatAboveCap ();
	testBuffers ();
	testProfile ();

	if ( failures == 0 )
		std::printf ( "all tests passed\n" );
	else
		std::printf ( "%d failure(s)\n", failures );

	return failures == 0 ? 0 : 1;
}
//-----------------------------------------------------------------------------
