#include <algorithm>
#include <cstdlib>

#include "Card.h"
#include "CrashCheck.h"
#include "Profile.h"
#include "StartupTask.h"
#include "Tuning.h"

//-----------------------------------------------------------------------------

namespace
{
	constexpr auto	minTargetKhz = 100'000;

	// The deepest undervolt allowed: a clock never runs more than this below the voltage stock needs for it
	constexpr auto	maxUndervoltUv = 100'000;

	// The driver may round a written clock by a bin
	constexpr auto	matchToleranceKhz = 16'000;

	bool hasSameVoltages ( const std::vector<curve::Anchor>& anchors, const profile::Data& saved )
	{
		return std::ranges::equal ( anchors, saved.uv, {}, &curve::Anchor::uv );
	}

	bool isLive ( const std::vector<curve::Anchor>& anchors, const profile::Data& saved )
	{
		for ( auto i = size_t ( 0 ); i < anchors.size (); ++i )
			if ( std::abs ( anchors[ i ].liveKhz - saved.clockKhz[ i ] ) > matchToleranceKhz )
				return false;

		return true;
	}
}
//-----------------------------------------------------------------------------

bool Tuning::open ( bool isDemo, std::wstring& error )
{
	demo = isDemo;
	driver = driver::open ( demo, error );

	if ( driver == nullptr || ! card::read ( *driver, points, error ) )
		return false;

	quiet = presets::findQuiet ( driver->name () );

	auto		saved = profile::Data {};
	const auto	hasSaved = ! demo && profile::load ( profile::file (), saved ) && hasSameVoltages ( points, saved );

	if ( hasSaved )
	{
		capIndex = clampCap ( curve::nearestAnchor ( points, saved.capUv ) );
		target = clampTarget ( saved.targetKhz );
	}
	else
	{
		curve::inferPlateau ( points, capIndex, target );
		capIndex = clampCap ( capIndex );
		target = clampTarget ( target );
	}

	// Our own curve is live: shown as applied, exactly as it was written
	if ( hasSaved && isLive ( points, saved ) )
	{
		for ( auto i = size_t ( 0 ); i < points.size (); ++i )
			points[ i ].liveKhz = saved.clockKhz[ i ];

		plannedKhz = saved.clockKhz;
	}
	else
		replan ();

	if ( demo )
		return true;

	const auto	isInitialized = startupTask::initialize ( notice );
	logonTask = startupTask::isEnabled ();

	if ( ! isInitialized )
		return true;

	if ( auto crash = std::wstring {}; logonTask && hasSaved )
	{
		if ( crashCheck::findSinceLastApply ( crash, notice ) && ! crash.empty () )
			notice = L"Skipped at logon: " + crash + L" followed this curve. Lower the clock, then Apply.";
	}

	return true;
}

curve::ClockRange Tuning::allowedClocks ( size_t cap ) const
{
	const auto	range = curve::plateauClockRange ( points, cap, maxUndervoltUv );
	return { std::min ( std::max ( minTargetKhz, range.loKhz ), range.hiKhz ), range.hiKhz };
}

size_t Tuning::firstUsableCap () const
{
	return curve::firstUsableCap ( points, maxUndervoltUv );
}

bool Tuning::isDirty () const
{
	return ! std::ranges::equal ( plannedKhz, points, {}, {}, &curve::Anchor::liveKhz );
}

bool Tuning::isOffStock () const
{
	return std::ranges::any_of ( points, [] ( const curve::Anchor& anchor ) { return anchor.liveKhz != anchor.stockKhz; } );
}

void Tuning::setHandle ( size_t cap, int khz )
{
	capIndex = clampCap ( cap );
	target = clampTarget ( khz );
	notice.clear ();
	replan ();
}

void Tuning::applyQuietPreset ()
{
	setHandle ( curve::nearestAnchor ( points, quiet->capUv ), quiet->clockKhz );
}

void Tuning::apply ()
{
	if ( ! card::write ( *driver, points, plannedKhz, notice ) )
		return;

	for ( auto i = size_t ( 0 ); i < points.size (); ++i )
		points[ i ].liveKhz = plannedKhz[ i ];

	notice.clear ();

	if ( demo )
		return;

	auto	saved = profile::Data { points[ capIndex ].uv, target, {}, plannedKhz };
	for ( const auto& anchor : points )
		saved.uv.push_back ( anchor.uv );

	if ( ! profile::save ( profile::file (), saved ) )
	{
		notice = L"Applied, but the curve could not be saved, so it won't be applied at logon.\n\n" + profile::file ();
		return;
	}

	profile::clearCrashNotice ();
}

void Tuning::resetToStock ()
{
	if ( ! card::write ( *driver, points, curve::stockClocks ( points ), notice ) )
		return;

	if ( ! demo )
		profile::remove ();

	notice.clear ();

	if ( auto fresh = std::vector<curve::Anchor> {}; card::read ( *driver, fresh, notice ) && fresh.size () == points.size () )
		points = std::move ( fresh );

	for ( auto& anchor : points )
		anchor.liveKhz = anchor.stockKhz;

	// The handle goes to the stock position, so the planned curve is the stock curve
	curve::inferPlateau ( points, capIndex, target );
	capIndex = clampCap ( capIndex );
	target = clampTarget ( target );
	replan ();
}

void Tuning::toggleLogonTask ()
{
	const auto	wanted = ! logonTask;

	if ( ! demo && ! startupTask::setEnabled ( wanted, notice ) )
		return;

	logonTask = wanted;
}

void Tuning::replan ()
{
	plannedKhz = curve::planPlateau ( points, capIndex, target );
}

// Below the first usable cap no plateau clock keeps the curve flat above the cap
size_t Tuning::clampCap ( size_t cap ) const
{
	return std::clamp ( cap, firstUsableCap (), points.size () - 1 );
}

int Tuning::clampTarget ( int khz ) const
{
	const auto	range = allowedClocks ( capIndex );
	return std::clamp ( khz, range.loKhz, range.hiKhz );
}
//-----------------------------------------------------------------------------
