#pragma once

#include "CoreMinimal.h"

namespace AgenLink
{
	/**
	 * False when running as a commandlet, on a build machine, or unattended. Editor services must not start then.
	 * The command-line switch -AgenLinkForceServices allows them in an unattended run, for end-to-end tests; it
	 * changes nothing for commandlets and build machines.
	 */
	AGENLINKEDITOR_API bool ShouldRunEditorServices();
}
