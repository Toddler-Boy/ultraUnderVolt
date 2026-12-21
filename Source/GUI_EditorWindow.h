#pragma once

#include "Tuning.h"

//-----------------------------------------------------------------------------

// The editor: the curve with its one handle, the two number fields and the buttons. Clock runs across and voltage up, so
// the plot reads as the voltage each clock needs

namespace editorWindow
{
	// Until the window closes
	[[ nodiscard ]] int run ( Tuning& tuning );
}
//-----------------------------------------------------------------------------
