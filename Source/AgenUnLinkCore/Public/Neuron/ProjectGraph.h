#pragma once

#include "CoreMinimal.h"
#include "Containers/IndirectArray.h"

namespace AgenUnLink
{
	/** Node kinds. The numeric values are bit positions in a kind mask and never change. */
	enum class EGraphNodeKind : uint8 { Class = 0, Blueprint = 1, Level = 2, Asset = 3 };

	/** Edge relations. The numeric values are bit positions in a relation mask and never change. */
	enum class EGraphRelation : uint8 { Inherits = 0, Implements = 1, HasField = 2, Component = 3, AssetRef = 4, References = 5 };

	enum class EGraphDirection : uint8 { Out = 0, In = 1, Both = 2 };

	inline constexpr uint32 GraphAllKinds = 0x0F;		// every kind passes
	inline constexpr uint32 GraphAllRelations = 0x3F;	// every relation passes
	constexpr uint32 GraphKindBit(EGraphNodeKind Kind) { return 1u << static_cast<uint8>(Kind); }
	constexpr uint32 GraphRelationBit(EGraphRelation Relation) { return 1u << static_cast<uint8>(Relation); }

	inline constexpr int32 GraphDefaultMaxNodes = 300;	// default cap of Neighbors and Filtered
	inline constexpr int32 GraphOverviewMaxNodes = 2000;	// cap the view passes to Filtered
	inline constexpr int32 GraphFocusedMaxNodes = 400;	// cap the view passes to Neighbors

	inline constexpr const TCHAR* GraphOwnerShared = TEXT("shared");	// owner key of a node in two or more levels
	inline constexpr const TCHAR* GraphOwnerProject = TEXT("project");	// owner key of a node in no level
	inline constexpr const TCHAR* GraphScatteredSuffix = TEXT("#scattered");	// id suffix of a per-owner bucket of singletons

	/** "Class", "Blueprint", "Level", "Asset"; TEXT("") for a value outside the enum (reachable only through a cast). Static storage; never null. */
	AGENUNLINKCORE_API const TCHAR* GraphNodeKindName(EGraphNodeKind Kind);
	/** "Inherits", "Implements", "HasField", "Component", "AssetRef", "References"; TEXT("") for a value outside the enum. Static storage; never null. */
	AGENUNLINKCORE_API const TCHAR* GraphRelationName(EGraphRelation Relation);
	/** Text is trimmed and compared with the four kind names ignoring ASCII case. False (Out untouched) for anything else, including digits. */
	AGENUNLINKCORE_API bool ParseGraphNodeKind(FStringView Text, EGraphNodeKind& Out);
	/** Same rule with the six relation names. */
	AGENUNLINKCORE_API bool ParseGraphRelation(FStringView Text, EGraphRelation& Out);
	/** Trimmed, ASCII case ignored: "out" -> Out, "in" -> In, anything else (also empty) -> Both. */
	AGENUNLINKCORE_API EGraphDirection ParseGraphDirection(FStringView Text);
	/** OR of the bits of every name ParseGraphNodeKind accepts; GraphAllKinds when no name is accepted (also for an empty list). */
	AGENUNLINKCORE_API uint32 ParseGraphKindMask(TConstArrayView<FString> Names);
	/** OR of the bits of every name ParseGraphRelation accepts; GraphAllRelations when no name is accepted. */
	AGENUNLINKCORE_API uint32 ParseGraphRelationMask(TConstArrayView<FString> Names);

	struct FGraphNode
	{
		FString Id;			// stable across rebuilds: object path (assets, Blueprints), "/Script/Module.Class" (native classes), package path (levels)
		EGraphNodeKind Kind = EGraphNodeKind::Asset;
		FString Name;			// display name
		FString Path;			// package path for assets, Blueprints and levels; may be empty for classes
		FString TypeName;		// Class: its class path. Blueprint: generated class path. Level, Asset: the asset's class path. May be empty.
		TArray<FString> LevelIds;	// ids of the Level nodes whose dependency closure contains this node; no duplicates; empty = project-level
		FString SystemId;		// id of the system this node belongs to; empty = none
		bool bIsSystemMain = false;	// true for the lead node of its system

		/** True when the node is in two or more levels. */
		bool IsShared() const { return LevelIds.Num() >= 2; }
		/** GraphOwnerProject for no level, LevelIds[0] for exactly one, GraphOwnerShared for two or more. */
		FString OwnerKey() const { return LevelIds.Num() == 0 ? FString(GraphOwnerProject) : LevelIds.Num() == 1 ? LevelIds[0] : FString(GraphOwnerShared); }
	};

	struct FGraphEdge
	{
		FString From;	// id of an existing node, in that node's stored spelling
		FString To;	// id of an existing node, in that node's stored spelling
		EGraphRelation Relation = EGraphRelation::AssetRef;
	};

	/** A cluster of nodes. Created by the clustering pass. Names: GraphQuery.h. Saving: GraphSerializer.h. */
	struct FGraphSystem
	{
		FString Id;			// "<owner>#<label>" or "<owner>#scattered"
		FString Name;			// placeholder until a name is assigned
		FString MainId;			// lead node id; empty for a scattered bucket
		FString Owner;			// a Level node id, GraphOwnerShared or GraphOwnerProject
		TArray<FString> LevelIds;
		TArray<FString> MemberIds;	// each entry in the stored FGraphNode::Id spelling of its node: Signature() is case-sensitive

		/** Content key of the membership. Does not modify MemberIds. Pure. */
		AGENUNLINKCORE_API FString Signature() const;
		/** True when Id ends with GraphScatteredSuffix, compared case-sensitively. */
		bool IsScattered() const { return Id.EndsWith(GraphScatteredSuffix, ESearchCase::CaseSensitive); }
	};

	/** Result of a traversal: copies, safe to keep after the graph changes. */
	struct FGraphNeighborhood
	{
		TArray<FGraphNode> Nodes;	// Neighbors: centre first, then discovery order. Filtered: insertion order.
		TArray<FGraphEdge> Edges;	// graph insertion order; both endpoints are in Nodes
		/**
		 * Neighbors: true when a node discovered during the traversal was refused because MaxNodes was reached.
		 * A traversal that stops because a level filled the cap exactly leaves it false, even when deeper nodes exist.
		 * Filtered: true when a qualifying node was left out because of MaxNodes.
		 */
		bool bTruncated = false;
		FString CenterId;		// Neighbors: the centre's stored id (the argument as given when it is unknown). Filtered: empty.
	};

	/**
	 * In-memory project dependency graph. Mutation is for the builder, the clustering pass and the cache loader;
	 * the const functions are pure and deterministic. Not thread-safe: one thread at a time.
	 * Node, system and edge order is insertion order. Ids are compared ignoring ASCII case.
	 * Pointers and references to nodes and systems stay valid until Reset(), ClearSystems() (systems only) or destruction;
	 * adding nodes or systems never invalidates them. Copying makes a deep copy.
	 */
	class AGENUNLINKCORE_API FProjectGraph
	{
	public:
		int64 BuiltAtUnixMs = 0;	// UTC milliseconds since 1970-01-01; 0 = never stamped
		FString ProjectRoot;		// informational; written by the builder

		/** Adds a node. Empty Id -> nullptr. Existing Id -> the existing node, unchanged. */
		FGraphNode* AddNode(const FString& Id, EGraphNodeKind Kind, const FString& Name, const FString& Path = FString(), const FString& TypeName = FString());
		/** Adds a directed edge; true when it was added. */
		bool AddEdge(const FString& From, const FString& To, EGraphRelation Relation);
		/** Adds a system, or replaces the stored system with the same Id in place (position and stored Id spelling kept). Empty Id -> nullptr, nothing stored. */
		FGraphSystem* AddSystem(FGraphSystem System);
		/** Removes every system and sets SystemId empty and bIsSystemMain false on every node. */
		void ClearSystems();
		/** Empties nodes, edges and systems, sets BuiltAtUnixMs to 0 and ProjectRoot to empty. */
		void Reset();

		int32 NodeNum() const;
		int32 EdgeNum() const;
		int32 SystemNum() const;
		FGraphNode& NodeAt(int32 Index);			// 0 <= Index < NodeNum(), insertion order
		const FGraphNode& NodeAt(int32 Index) const;
		FGraphNode* FindNode(const FString& Id);		// nullptr when unknown or Id is empty
		const FGraphNode* FindNode(const FString& Id) const;
		TConstArrayView<FGraphEdge> GetEdges() const;		// insertion order; the view is invalid after the next AddEdge or Reset
		FGraphSystem& SystemAt(int32 Index);			// 0 <= Index < SystemNum(), insertion order
		const FGraphSystem& SystemAt(int32 Index) const;
		FGraphSystem* FindSystem(const FString& Id);		// nullptr when unknown or Id is empty
		const FGraphSystem* FindSystem(const FString& Id) const;
		/** Number of edges that start or end at the node; 0 for an unknown id. */
		int32 Degree(const FString& Id) const;

		/** Bounded breadth-first neighbourhood of one node. */
		FGraphNeighborhood Neighbors(const FString& Id, int32 Depth, EGraphDirection Direction,
			uint32 KindMask = GraphAllKinds, uint32 RelationMask = GraphAllRelations, int32 MaxNodes = GraphDefaultMaxNodes) const;
		/** Whole-graph projection by kind, capped. */
		FGraphNeighborhood Filtered(uint32 KindMask = GraphAllKinds, uint32 RelationMask = GraphAllRelations, int32 MaxNodes = GraphDefaultMaxNodes) const;

	private:
		void CollectEdges(FGraphNeighborhood& Result, const TSet<int32>& Included, uint32 RelationMask) const;

		TIndirectArray<FGraphNode> Nodes;
		TMap<FString, int32> NodeIndex;			// id -> index in Nodes
		TArray<FGraphEdge> Edges;
		TMap<int32, TArray<int32>> OutEdges;		// node index -> indices into Edges, insertion order
		TMap<int32, TArray<int32>> InEdges;
		TSet<TTuple<int32, int32, uint8>> EdgeKeys;	// (from index, to index, relation)
		TIndirectArray<FGraphSystem> Systems;
		TMap<FString, int32> SystemIndex;
	};
}
