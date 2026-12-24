#include <algorithm>
#include <string>
#include <vector>

#include <windows.h>

#include "Card.h"
#include "CrashCheck.h"
#include "Driver.h"
#include "LogonRun.h"
#include "Profile.h"

//-----------------------------------------------------------------------------

namespace
{
	constexpr auto	title = L"ultraUnderVolt: curve not applied";

	// The driver can still be coming up right after logon
	constexpr auto	driverAttempts = 20;
	constexpr auto	driverRetryMilliseconds = DWORD ( 500 );

	void tellUser ( const std::wstring& text, UINT icon )
	{
		MessageBoxW ( nullptr, text.c_str (), title, icon | MB_OK );
	}

	bool write ( driver::Driver& driver, std::vector<curve::Anchor>& anchors, profile::Data& saved, std::wstring& error )
	{
		if ( ! saved.offsetKhz.empty () )
			return card::writeOffsets ( driver, saved.offsetKhz, error );

		// Saved before 1.0.5: the offsets come from the clocks once and are kept from then on
		if ( ! card::write ( driver, anchors, saved.clockKhz, error ) )
			return false;

		for ( auto i = size_t ( 0 ); i < anchors.size (); ++i )
			anchors[ i ].liveKhz = saved.clockKhz[ i ];

		saved.offsetKhz = card::offsets ( anchors );

		if ( ! profile::save ( profile::file (), saved ) )
			tellUser ( L"The curve was applied, but could not be saved again.\n\n" + profile::file (), MB_ICONWARNING );

		return true;
	}
}
//-----------------------------------------------------------------------------

namespace logonRun
{
	int run ()
	{
		auto	saved = profile::Data {};

		// Nothing applied yet, or reset to stock
		if ( ! profile::load ( profile::file (), saved ) )
			return 0;

		auto	error = std::wstring {};
		auto	crash = std::wstring {};

		// A curve that may have crashed the card stays off until it is applied again in the editor
		if ( ! crashCheck::findSinceLastApply ( crash, error ) )
		{
			tellUser ( error, MB_ICONERROR );
			return 1;
		}

		if ( ! crash.empty () )
		{
			if ( ! profile::isCrashNoticeShown () )
			{
				profile::markCrashNoticeShown ();
				tellUser ( L"Your undervolt was not applied: Windows recorded " + crash
						   + L" after it was applied.\n\nOpen ultraUnderVolt, lower the clock, then Apply to use it again.", MB_ICONWARNING );
			}

			return 0;
		}

		for ( auto attempt = 0; attempt < driverAttempts; ++attempt )
		{
			auto	anchors = std::vector<curve::Anchor> {};
			auto	driver = driver::open ( false, error );

			if ( driver != nullptr && card::read ( *driver, anchors, error ) )
			{
				if ( ! std::ranges::equal ( anchors, saved.uv, {}, &curve::Anchor::uv ) )
					error = L"The saved curve does not match this card's voltage points any more (a new card or driver?). Open ultraUnderVolt and "
							L"apply again.";
				else if ( write ( *driver, anchors, saved, error ) )
					return 0;

				break;
			}

			Sleep ( driverRetryMilliseconds );
		}

		tellUser ( error, MB_ICONERROR );
		return 1;
	}
}
//-----------------------------------------------------------------------------
