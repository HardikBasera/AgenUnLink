#pragma once

#include "Neuron/ProjectGraph.h"

namespace AgenUnLink
{
	/** Radius of a node: it grows with the number of its edges, most for classes. Pure. */
	AGENUNLINKCORE_API double GraphNodeRadius(EGraphNodeKind Kind, int32 Degree, bool bIsMain);

	/** What the Neuron page paints: nodes with places, in units of its own, Y down, the middle at (0, 0). */
	struct FGraphScene
	{
		struct FNode
		{
			FGraphNode Node;
			FVector2D At = FVector2D::ZeroVector;
			double Radius = 0.0;
			int32 Degree = 0;
			bool bHub = false;	// one of the most connected nodes of the project
		};
		struct FEdge
		{
			int32 From = 0;	// index into Nodes
			int32 To = 0;
			EGraphRelation Relation = EGraphRelation::AssetRef;
		};
		/** The area of a level, of what levels share, or of what is in no level. */
		struct FOwner
		{
			static constexpr int32 SharedTint = -1;
			static constexpr int32 ProjectTint = -2;
			FString Id;
			FString Label;
			FVector2D Center = FVector2D::ZeroVector;
			double Radius = 0.0;
			int32 Tint = ProjectTint;	// 0 and more: number of the level
			bool IsLevel() const { return Tint >= 0; }
		};
		struct FSystem
		{
			FString Name;	// empty while it only has the name of its main node, which is labelled anyway
			FVector2D Center = FVector2D::ZeroVector;
			double Radius = 0.0;
		};
		/** Two levels that use Count nodes both. */
		struct FLink
		{
			int32 A = 0;	// index into Owners
			int32 B = 0;
			int32 Count = 0;
		};

		TArray<FNode> Nodes;
		TArray<FEdge> Edges;
		TArray<FOwner> Owners;
		TArray<FSystem> Systems;
		TArray<FLink> Links;
		FString CenterId;		// focused only
		bool bTruncated = false;	// there are more nodes than the page shows

		AGENUNLINKCORE_API int32 Find(const FString& Id) const;
	};

	/** The whole project: circles of systems in circles of levels, none of them overlapping. Levels are areas, not nodes. Pure. */
	AGENUNLINKCORE_API FGraphScene GraphOverviewScene(const FProjectGraph& Graph, uint32 KindMask = GraphAllKinds);
	/** One node in the middle and its neighbours on rings around it, up to Depth steps away. Empty when the node is unknown. Pure. */
	AGENUNLINKCORE_API FGraphScene GraphFocusedScene(const FProjectGraph& Graph, const FString& CenterId, int32 Depth, uint32 KindMask = GraphAllKinds);

	/** What part of the scene is seen. Points are relative to the top left corner of the page. */
	struct FGraphCamera
	{
		static constexpr double MinZoom = 0.2;
		static constexpr double MaxZoom = 3.0;
		FVector2D Pan = FVector2D::ZeroVector;
		double Zoom = 1.0;

		FVector2D Origin(const FVector2D& Size) const { return Size * 0.5 + Pan; }
		FVector2D ToPage(const FVector2D& World, const FVector2D& Size) const { return Origin(Size) + World * Zoom; }
		/** Zooms by Notches of the wheel, up = closer; what is under Point stays there. */
		AGENUNLINKCORE_API void ZoomAt(const FVector2D& Point, double Notches, const FVector2D& Size);
		/** Shows the whole scene, not larger than its own size. */
		AGENUNLINKCORE_API void Fit(const FGraphScene& Scene, const FVector2D& Size);
	};
	/** The topmost node at Point of the page, INDEX_NONE when there is none. Pure. */
	AGENUNLINKCORE_API int32 GraphNodeAt(const FGraphScene& Scene, const FGraphCamera& Camera, const FVector2D& Size, const FVector2D& Point);

	/** Distance from the middle of a node to its edge in Direction (of length 1): classes are drawn as wide ellipses. Pure. */
	AGENUNLINKCORE_API double GraphNodeReach(EGraphNodeKind Kind, double Radius, const FVector2D& Direction);
	/** The middle control point of the slightly bent line from A to B. Pure. */
	AGENUNLINKCORE_API FVector2D GraphEdgeBend(const FVector2D& A, const FVector2D& B);

	struct FGraphLabel
	{
		FVector2D Center = FVector2D::ZeroVector;	// of its node
		double Radius = 0.0;
		FVector2D Size = FVector2D::ZeroVector;	// of the text; zero = the node has no label, it is only in the way
		int32 Priority = 0;
	};
	/**
	 * Top left corners for the labels: under, over, right or left of the node, wherever neither a node nor a label that was
	 * placed before is. Unset where there is no room. Higher priority first, then in the order given. Pure.
	 */
	AGENUNLINKCORE_API TArray<TOptional<FVector2D>> PlaceGraphLabels(TConstArrayView<FGraphLabel> Labels);
}
