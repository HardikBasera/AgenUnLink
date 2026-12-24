#pragma once

#include "Neuron/ProjectGraph.h"

namespace AgenUnLink
{
	/** Names that an AI gave to systems: signature of the membership -> name. They outlive a rebuild as long as the membership stays. */
	using FGraphNames = TMap<FString, FString>;

	/** Assigns every node except levels to a system. Works within one owner (a level, shared, project), so no system crosses levels. The same graph always gives the same systems. */
	AGENUNLINKCORE_API void ClusterGraph(FProjectGraph& Graph);

	/**
	 * Nodes that Entity may mean, at most Max: the node with that id; else those whose path, class or name is Entity; else
	 * those whose name, then path contains it. A C++ class may be given with its A, U or F. Pure.
	 */
	AGENUNLINKCORE_API TArray<const FGraphNode*> GraphCandidates(const FProjectGraph& Graph, const FString& Entity, int32 Max = 10);
	/** The only candidate for Entity, null when there is none or more than one. Pure. */
	AGENUNLINKCORE_API const FGraphNode* ResolveGraphEntity(const FProjectGraph& Graph, const FString& Entity);

	/** "Shared · Core", "Project · no level" or "Level · <name>". Pure. */
	AGENUNLINKCORE_API FString GraphOwnerLabel(const FProjectGraph& Graph, const FString& Owner);
	/** True for a system that no AI has named yet. The bucket of single nodes never needs a name. Pure. */
	AGENUNLINKCORE_API bool GraphNeedsName(const FGraphSystem& System, const FGraphNames& Names);
	/** Puts known names on the systems of a graph that was just built. */
	AGENUNLINKCORE_API void ApplyGraphNames(FProjectGraph& Graph, const FGraphNames& Names);
	/** Names systems by id, in the graph and in Names. Returns how many; empty names and unknown ids are skipped. */
	AGENUNLINKCORE_API int32 NameGraphSystems(FProjectGraph& Graph, FGraphNames& Names, TConstArrayView<FString> Ids, TConstArrayView<FString> NewNames);

	/** The text of the cache file. Pure. */
	AGENUNLINKCORE_API FString SaveGraphText(const FProjectGraph& Graph, const FGraphNames& Names);
	/** Reads it back. False for damaged text or another version of the file; the graph and the names are then unchanged. */
	AGENUNLINKCORE_API bool LoadGraphText(const FString& Text, FProjectGraph& Graph, FGraphNames& Names);
}
