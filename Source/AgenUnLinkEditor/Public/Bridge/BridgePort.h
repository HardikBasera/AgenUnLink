#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

namespace AgenUnLink
{
	/** How far above the port in Settings the bridge looks for a free one. */
	inline constexpr int32 BridgePortSearchRange = 20;

	/**
	 * Wanted when it is free; otherwise the first free port of the BridgePortSearchRange ports above it, so that two open
	 * projects with the same setting each get their own. Wanted again when none is free: the bind warning then names it.
	 */
	AGENUNLINKEDITOR_API int32 ChooseBridgePort(int32 Wanted, TFunctionRef<bool(int32)> IsFree);

	/** Whether 127.0.0.1:Port can be bound exclusively right now. Binds it and lets go again. */
	AGENUNLINKEDITOR_API bool IsLoopbackPortFree(int32 Port);

	/** What the log says about a port that could not be bound for so long; after a minute with advice. */
	AGENUNLINKEDITOR_API FString BridgeBindFailureText(int32 Port, const FString& Reason, double FailingForSeconds);

	/** Game thread. (Re)starts FAgenBridgeServer on the port chosen from the one in Settings. Returns what Start() returns. */
	AGENUNLINKEDITOR_API bool RestartBridge();
}
