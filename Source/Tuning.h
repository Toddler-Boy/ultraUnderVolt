#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Curve.h"
#include "Driver.h"
#include "Presets.h"

//-----------------------------------------------------------------------------

// The editor's state: the card's curve, the handle (cap anchor and plateau clock) and the curve it plans. Every change of
// the handle stays within the undervolt limits

class Tuning
{
public:
	// Starts from the last curve applied here, else from the live one
	[[ nodiscard ]] bool open ( bool demo, std::wstring& error );

	[[ nodiscard ]] std::wstring gpuName () const { return driver->name (); }
	[[ nodiscard ]] const std::vector<curve::Anchor>& anchors () const { return points; }
	[[ nodiscard ]] const std::vector<int>& planned () const { return plannedKhz; }
	[[ nodiscard ]] size_t cap () const { return capIndex; }
	[[ nodiscard ]] int targetKhz () const { return target; }

	// The last error or notice, empty when there is none
	[[ nodiscard ]] const std::wstring& message () const { return notice; }

	[[ nodiscard ]] curve::ClockRange allowedClocks ( size_t cap ) const;
	[[ nodiscard ]] size_t firstUsableCap () const;

	[[ nodiscard ]] bool isDirty () const;
	[[ nodiscard ]] bool isOffStock () const;
	[[ nodiscard ]] bool hasQuietPreset () const { return quiet != nullptr; }
	[[ nodiscard ]] bool isLogonTaskEnabled () const { return logonTask; }

	void setHandle ( size_t cap, int khz );
	void applyQuietPreset ();
	void apply ();
	void resetToStock ();
	void toggleLogonTask ();

private:
	struct Handle
	{
		size_t	cap;
		int		targetKhz;

		bool operator== ( const Handle& ) const = default;
	};

	void replan ();
	[[ nodiscard ]] size_t clampCap ( size_t cap ) const;
	[[ nodiscard ]] int clampTarget ( int khz ) const;

	std::unique_ptr<driver::Driver>	driver;
	bool							demo = false;
	std::vector<curve::Anchor>		points;
	std::vector<int>				plannedKhz;
	size_t							capIndex = 0;
	int								target = 0;
	std::optional<Handle>			applied;	// of the live curve, when it is one of ours
	const presets::Quiet*			quiet = nullptr;
	bool							logonTask = false;
	std::wstring					notice;
};
//-----------------------------------------------------------------------------
