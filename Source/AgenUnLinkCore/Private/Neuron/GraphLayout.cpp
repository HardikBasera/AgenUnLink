#include "Neuron/GraphLayout.h"

#include "Algo/AnyOf.h"
#include "Neuron/GraphQuery.h"

namespace AgenUnLink
{
	namespace
	{
		constexpr double GraphClassWidth = 1.42;	// a class is an ellipse: so much wider than its radius
		constexpr double GraphClassHeight = 0.8;
		constexpr double GraphRingGap = 135.0;

		bool GraphLayoutBefore(const FString& A, const FString& B) { return A.Compare(B, ESearchCase::CaseSensitive) < 0; }

		/** Room that a node takes among others. */
		double GraphNodeRoom(const FGraphScene::FNode& Node)
		{
			return Node.Radius * (Node.Node.Kind == EGraphNodeKind::Class ? GraphClassWidth : Node.Node.Kind == EGraphNodeKind::Asset ? 1.05 : 1.0);
		}

		/** Circles that were placed, found by the square they are in. */
		class FGraphCircles
		{
		public:
			explicit FGraphCircles(double LargestReach) : Step(FMath::Max(LargestReach, 1.0)) {}

			bool IsFree(const FVector2D& At, double Radius, double Gap) const
			{
				const FIntPoint Square = SquareOf(At);
				for (int32 X = -1; X <= 1; ++X)
				{
					for (int32 Y = -1; Y <= 1; ++Y)
					{
						if (const TArray<FVector>* const Here = Squares.Find(Square + FIntPoint(X, Y)))
						{
							for (const FVector& Circle : *Here)
							{
								if (FMath::Square(At.X - Circle.X) + FMath::Square(At.Y - Circle.Y) < FMath::Square(Radius + Circle.Z + Gap))
								{
									return false;
								}
							}
						}
					}
				}
				return true;
			}
			void Add(const FVector2D& At, double Radius) { Squares.FindOrAdd(SquareOf(At)).Add(FVector(At.X, At.Y, Radius)); }

		private:
			FIntPoint SquareOf(const FVector2D& At) const { return FIntPoint(FMath::FloorToInt32(At.X / Step), FMath::FloorToInt32(At.Y / Step)); }

			double Step;
			TMap<FIntPoint, TArray<FVector>> Squares;
		};

		/** Places circles around (0, 0), the largest first, each at the first free spot of a growing spiral. Returns their places; OutRadius holds them all. */
		TArray<FVector2D> GraphPack(const TArray<double>& Radii, double Gap, double& OutRadius)
		{
			TArray<FVector2D> Places;
			Places.SetNumZeroed(Radii.Num());
			OutRadius = 0.0;
			TArray<int32> Order;
			for (int32 At = 0; At < Radii.Num(); ++At)
			{
				Order.Add(At);
			}
			Order.StableSort([&Radii](int32 A, int32 B) { return Radii[A] > Radii[B]; });
			FGraphCircles Placed(Radii.IsEmpty() ? 1.0 : 2.0 * Radii[Order[0]] + Gap);
			int32 Ring = 0;
			for (int32 Index = 0; Index < Order.Num(); ++Index)
			{
				const double Radius = Radii[Order[Index]];
				if (Index > 0 && Radius < Radii[Order[Index - 1]])
				{
					Ring = 0;	// a smaller circle may fit where the last ones did not; one of the same size does not
				}
				for (bool bFound = false; !bFound; )
				{
					const double Distance = Ring * (Gap * 0.6 + 6.0);
					const double Turn = Distance > 0.0 ? FMath::Min(0.32, Radius / Distance) : UE_DOUBLE_TWO_PI;
					for (double Angle = 0.0; Angle < UE_DOUBLE_TWO_PI && !bFound; Angle += Turn)
					{
						const FVector2D Spot(FMath::Cos(Angle) * Distance, FMath::Sin(Angle) * Distance);
						if (Placed.IsFree(Spot, Radius, Gap))
						{
							Places[Order[Index]] = Spot;
							Placed.Add(Spot, Radius);
							bFound = true;
						}
					}
					Ring += bFound ? 0 : 1;
				}
				OutRadius = FMath::Max(OutRadius, Places[Order[Index]].Size() + Radius);
			}
			return Places;
		}

		/** Middle of some circles, and the radius around it that holds them all. */
		struct FGraphBounds
		{
			TArray<FVector> Circles;
			void Add(const FVector2D& At, double Radius) { Circles.Add(FVector(At.X, At.Y, Radius)); }
			void Get(FVector2D& Center, double& Radius) const
			{
				Center = FVector2D::ZeroVector;
				for (const FVector& Circle : Circles)
				{
					Center += FVector2D(Circle.X, Circle.Y) / Circles.Num();
				}
				Radius = 0.0;
				for (const FVector& Circle : Circles)
				{
					Radius = FMath::Max(Radius, FVector2D::Distance(Center, FVector2D(Circle.X, Circle.Y)) + Circle.Z);
				}
			}
		};

		int32 GraphHubDegree(const FProjectGraph& Graph)
		{
			int32 Most = 0;
			for (int32 At = 0; At < Graph.NodeNum(); ++At)
			{
				Most = FMath::Max(Most, Graph.Degree(Graph.NodeAt(At).Id));
			}
			return FMath::Max(5, FMath::RoundToInt32(Most * 0.5));
		}

		FGraphScene::FNode GraphSceneNode(const FProjectGraph& Graph, const FGraphNode& Node, int32 HubDegree)
		{
			FGraphScene::FNode Made;
			Made.Node = Node;
			Made.Degree = Graph.Degree(Node.Id);
			Made.Radius = GraphNodeRadius(Node.Kind, Made.Degree, Node.bIsSystemMain);
			Made.bHub = Made.Degree >= HubDegree;
			return Made;
		}

		void GraphSceneEdges(FGraphScene& Scene, const TArray<FGraphEdge>& Edges)
		{
			TMap<FString, int32> Places;
			for (int32 At = 0; At < Scene.Nodes.Num(); ++At)
			{
				Places.Add(Scene.Nodes[At].Node.Id, At);
			}
			for (const FGraphEdge& Edge : Edges)
			{
				const int32* const From = Places.Find(Edge.From);
				const int32* const To = Places.Find(Edge.To);
				if (From != nullptr && To != nullptr)
				{
					Scene.Edges.Add({ *From, *To, Edge.Relation });
				}
			}
		}
	}

	double GraphNodeRadius(EGraphNodeKind Kind, int32 Degree, bool bIsMain)
	{
		const double Root = FMath::Sqrt(double(FMath::Max(0, Degree)));
		double Radius = 0.0;
		switch (Kind)
		{
		case EGraphNodeKind::Blueprint: Radius = FMath::Min(24.0, 14.0 + 3.0 * Root); break;
		case EGraphNodeKind::Class: Radius = FMath::Min(26.0, 10.0 + 5.2 * Root); break;
		case EGraphNodeKind::Asset: Radius = FMath::Min(14.0, 8.0 + 1.6 * Root); break;
		default: Radius = FMath::Min(17.0, 9.0 + 2.0 * Root); break;
		}
		return Radius * (bIsMain ? 1.32 : 1.0);
	}

	int32 FGraphScene::Find(const FString& Id) const
	{
		return Id.IsEmpty() ? INDEX_NONE : Nodes.IndexOfByPredicate([&Id](const FNode& Node) { return Node.Node.Id == Id; });
	}

	FGraphScene GraphOverviewScene(const FProjectGraph& Graph, uint32 KindMask)
	{
		FGraphScene Scene;
		const int32 HubDegree = GraphHubDegree(Graph);

		// A node keeps its place whatever kinds are shown, as long as the page can show the whole project.
		const uint32 Shapes = GraphAllKinds & ~GraphKindBit(EGraphNodeKind::Level);
		const FGraphNeighborhood Shown = Graph.Filtered(KindMask & Shapes, GraphAllRelations, GraphOverviewMaxNodes);
		TSet<FString> ToPlace;
		if (Graph.Filtered(Shapes, 0, GraphOverviewMaxNodes).bTruncated)
		{
			for (const FGraphNode& Node : Shown.Nodes)
			{
				ToPlace.Add(Node.Id);
			}
		}

		// Nodes in their system, systems in their owner, owners side by side.
		struct FPart
		{
			const FGraphSystem* System = nullptr;
			TArray<FGraphScene::FNode> Members;
			double Radius = 0.0;
		};
		TMap<FString, TArray<FPart>> ByOwner;
		TArray<const FGraphSystem*> Systems;
		for (int32 At = 0; At < Graph.SystemNum(); ++At)
		{
			Systems.Add(&Graph.SystemAt(At));
		}
		Systems.Sort([](const FGraphSystem& A, const FGraphSystem& B) { return GraphLayoutBefore(A.Id, B.Id); });
		for (const FGraphSystem* const System : Systems)
		{
			FPart Part;
			Part.System = System;
			TArray<double> Radii;
			int32 Main = INDEX_NONE;
			for (const FString& Id : System->MemberIds)
			{
				if (const FGraphNode* const Node = Graph.FindNode(Id); Node != nullptr && Node->Kind != EGraphNodeKind::Level && (ToPlace.IsEmpty() || ToPlace.Contains(Id)))
				{
					Main = Node->Id == System->MainId ? Part.Members.Num() : Main;
					Radii.Add(GraphNodeRoom(Part.Members.Add_GetRef(GraphSceneNode(Graph, *Node, HubDegree))));
				}
			}
			if (Part.Members.IsEmpty())
			{
				continue;
			}
			double Unused = 0.0;
			const TArray<FVector2D> Places = GraphPack(Radii, 9.0, Unused);
			for (int32 At = 0; At < Places.Num(); ++At)
			{
				// The main node is the middle of its system.
				Part.Members[At].At = Places[At] - (Main != INDEX_NONE ? Places[Main] : FVector2D::ZeroVector);
				Part.Radius = FMath::Max(Part.Radius, Part.Members[At].At.Size() + Radii[At]);
			}
			Part.Radius += 18.0;
			ByOwner.FindOrAdd(System->Owner).Add(MoveTemp(Part));
		}

		TArray<FString> LevelIds;
		for (int32 At = 0; At < Graph.NodeNum(); ++At)
		{
			if (Graph.NodeAt(At).Kind == EGraphNodeKind::Level)
			{
				LevelIds.Add(Graph.NodeAt(At).Id);
			}
		}
		LevelIds.Sort(&GraphLayoutBefore);

		TArray<FString> OwnerIds;
		ByOwner.GetKeys(OwnerIds);
		OwnerIds.Sort(&GraphLayoutBefore);
		TArray<TArray<FVector2D>> SystemPlaces;
		TArray<double> OwnerRadii;
		for (const FString& Owner : OwnerIds)
		{
			TArray<double> Radii;
			for (const FPart& Part : ByOwner[Owner])
			{
				Radii.Add(Part.Radius);
			}
			double Radius = 0.0;
			SystemPlaces.Add(GraphPack(Radii, 26.0, Radius));
			OwnerRadii.Add(Radius + 30.0);
		}
		double Unused = 0.0;
		const TArray<FVector2D> OwnerPlaces = GraphPack(OwnerRadii, 90.0, Unused);

		TMap<FString, FGraphScene::FNode> Placed;
		for (int32 OwnerAt = 0; OwnerAt < OwnerIds.Num(); ++OwnerAt)
		{
			FGraphBounds OwnerBounds;
			TArray<FPart>& Parts = ByOwner[OwnerIds[OwnerAt]];
			for (int32 PartAt = 0; PartAt < Parts.Num(); ++PartAt)
			{
				FGraphBounds Bounds;
				for (FGraphScene::FNode& Node : Parts[PartAt].Members)
				{
					Node.At += OwnerPlaces[OwnerAt] + SystemPlaces[OwnerAt][PartAt];
					Bounds.Add(Node.At, Node.Radius);
					OwnerBounds.Add(Node.At, Node.Radius);
				}
				if (Parts[PartAt].Members.Num() > 1)
				{
					FGraphScene::FSystem& System = Scene.Systems.AddDefaulted_GetRef();
					const FGraphNode* const MainNode = Graph.FindNode(Parts[PartAt].System->MainId);
					System.Name = MainNode != nullptr && MainNode->Name == Parts[PartAt].System->Name ? FString() : Parts[PartAt].System->Name;
					Bounds.Get(System.Center, System.Radius);
					System.Radius += 12.0;
				}
				for (FGraphScene::FNode& Node : Parts[PartAt].Members)
				{
					const FString Id = Node.Node.Id;
					Placed.Add(Id, MoveTemp(Node));
				}
			}
			FGraphScene::FOwner& Owner = Scene.Owners.AddDefaulted_GetRef();
			Owner.Id = OwnerIds[OwnerAt];
			Owner.Label = GraphOwnerLabel(Graph, Owner.Id);
			Owner.Tint = Owner.Id == GraphOwnerShared ? FGraphScene::FOwner::SharedTint : Owner.Id == GraphOwnerProject ? FGraphScene::FOwner::ProjectTint
				: FMath::Max(0, LevelIds.IndexOfByKey(Owner.Id));
			OwnerBounds.Get(Owner.Center, Owner.Radius);
			Owner.Radius += 26.0;
		}

		Scene.bTruncated = Shown.bTruncated;
		for (const FGraphNode& Node : Shown.Nodes)
		{
			if (FGraphScene::FNode* const Found = Placed.Find(Node.Id))
			{
				Scene.Nodes.Add(MoveTemp(*Found));
			}
		}
		GraphSceneEdges(Scene, Shown.Edges);

		TMap<TPair<int32, int32>, int32> Pairs;
		for (int32 At = 0; At < Graph.NodeNum(); ++At)
		{
			TArray<int32> Owners;
			for (const FString& Level : Graph.NodeAt(At).LevelIds)
			{
				const int32 Owner = Scene.Owners.IndexOfByPredicate([&Level](const FGraphScene::FOwner& Candidate) { return Candidate.Id == Level; });
				if (Owner != INDEX_NONE)
				{
					Owners.AddUnique(Owner);
				}
			}
			Owners.Sort();
			for (int32 A = 0; A < Owners.Num(); ++A)
			{
				for (int32 B = A + 1; B < Owners.Num(); ++B)
				{
					++Pairs.FindOrAdd({ Owners[A], Owners[B] });
				}
			}
		}
		for (const TPair<TPair<int32, int32>, int32>& Pair : Pairs)
		{
			Scene.Links.Add({ Pair.Key.Key, Pair.Key.Value, Pair.Value });
		}
		return Scene;
	}

	FGraphScene GraphFocusedScene(const FProjectGraph& Graph, const FString& CenterId, int32 Depth, uint32 KindMask)
	{
		FGraphScene Scene;
		const FGraphNeighborhood Found = Graph.Neighbors(CenterId, FMath::Clamp(Depth, 1, 4), EGraphDirection::Both, KindMask, GraphAllRelations, GraphFocusedMaxNodes);
		if (Found.Nodes.IsEmpty())
		{
			return Scene;
		}
		Scene.CenterId = Found.CenterId;
		Scene.bTruncated = Found.bTruncated;
		const int32 HubDegree = GraphHubDegree(Graph);
		for (const FGraphNode& Node : Found.Nodes)
		{
			Scene.Nodes.Add(GraphSceneNode(Graph, Node, HubDegree));
		}
		GraphSceneEdges(Scene, Found.Edges);

		TArray<TArray<int32>> Around;
		Around.SetNum(Scene.Nodes.Num());
		for (const FGraphScene::FEdge& Edge : Scene.Edges)
		{
			Around[Edge.From].Add(Edge.To);
			Around[Edge.To].Add(Edge.From);
		}
		TArray<bool> Seen;
		Seen.SetNumZeroed(Scene.Nodes.Num());
		Seen[0] = true;	// the centre comes first and stays at (0, 0)
		TArray<int32> Ring = { 0 };
		double Distance = 0.0;
		for (int32 Step = 1; !Ring.IsEmpty(); ++Step)
		{
			TArray<int32> Next;
			for (const int32 At : Ring)
			{
				for (const int32 Other : Around[At])
				{
					if (!Seen[Other])
					{
						Seen[Other] = true;
						Next.Add(Other);
					}
				}
			}
			Next.Sort([&Scene](int32 A, int32 B) { return GraphLayoutBefore(Scene.Nodes[A].Node.Id, Scene.Nodes[B].Node.Id); });
			double Widest = 0.0;
			for (const int32 At : Next)
			{
				Widest = FMath::Max(Widest, 2.0 * GraphNodeRoom(Scene.Nodes[At]) + 9.0);
			}
			// A ring with many nodes is wider, so that they stand side by side.
			const double Half = Next.Num() > 1 ? FMath::Sin(UE_DOUBLE_PI / Next.Num()) : 1.0;
			Distance = FMath::Max(Distance + GraphRingGap, Widest * 0.5 / Half);
			for (int32 Index = 0; Index < Next.Num(); ++Index)
			{
				const double Angle = UE_DOUBLE_TWO_PI * Index / Next.Num() + Step * 0.5;
				Scene.Nodes[Next[Index]].At = FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Distance;
			}
			Ring = MoveTemp(Next);
		}
		return Scene;
	}

	void FGraphCamera::ZoomAt(const FVector2D& Point, double Notches, const FVector2D& Size)
	{
		const double NewZoom = FMath::Clamp(Zoom * FMath::Max(0.1, 1.0 + 0.15 * Notches), MinZoom, MaxZoom);
		Pan += (Point - Origin(Size)) * (1.0 - NewZoom / Zoom);
		Zoom = NewZoom;
	}

	void FGraphCamera::Fit(const FGraphScene& Scene, const FVector2D& Size)
	{
		FBox2D Box(ForceInit);
		const auto Include = [&Box](const FVector2D& Center, double Radius) { Box += FBox2D(Center - FVector2D(Radius), Center + FVector2D(Radius)); };
		for (const FGraphScene::FNode& Node : Scene.Nodes)
		{
			Include(Node.At, Node.Radius);
		}
		for (const FGraphScene::FOwner& Owner : Scene.Owners)
		{
			Include(Owner.Center, Owner.Radius);
		}
		*this = FGraphCamera();
		if (Box.bIsValid && Size.X > 0.0 && Size.Y > 0.0)
		{
			const FVector2D Extent = Box.GetSize() + FVector2D(60.0);	// with room for the labels at the edge
			Zoom = FMath::Clamp(FMath::Min(Size.X / Extent.X, Size.Y / Extent.Y), MinZoom, 1.0);
			Pan = Box.GetCenter() * -Zoom;
		}
	}

	int32 GraphNodeAt(const FGraphScene& Scene, const FGraphCamera& Camera, const FVector2D& Size, const FVector2D& Point)
	{
		for (int32 At = Scene.Nodes.Num() - 1; At >= 0; --At)
		{
			if (FVector2D::Distance(Point, Camera.ToPage(Scene.Nodes[At].At, Size)) <= Scene.Nodes[At].Radius * Camera.Zoom + 3.0)
			{
				return At;
			}
		}
		return INDEX_NONE;
	}

	double GraphNodeReach(EGraphNodeKind Kind, double Radius, const FVector2D& Direction)
	{
		return Kind != EGraphNodeKind::Class ? Radius
			: 1.0 / FMath::Sqrt(FMath::Square(Direction.X / (Radius * GraphClassWidth)) + FMath::Square(Direction.Y / (Radius * GraphClassHeight)));
	}

	FVector2D GraphEdgeBend(const FVector2D& A, const FVector2D& B)
	{
		const FVector2D Way = B - A;
		const double Length = Way.Size();
		return (A + B) * 0.5 + (Length > 0.0 ? FVector2D(-Way.Y, Way.X) / Length * FMath::Min(30.0, Length * 0.12) : FVector2D::ZeroVector);
	}

	TArray<TOptional<FVector2D>> PlaceGraphLabels(TConstArrayView<FGraphLabel> Labels)
	{
		TArray<TOptional<FVector2D>> Places;
		Places.SetNum(Labels.Num());
		TArray<int32> Order;
		for (int32 At = 0; At < Labels.Num(); ++At)
		{
			if (Labels[At].Size.X > 0.0)
			{
				Order.Add(At);
			}
		}
		Order.StableSort([&Labels](int32 A, int32 B) { return Labels[A].Priority > Labels[B].Priority; });
		TArray<FBox2D> Taken;
		for (const int32 At : Order)
		{
			const FGraphLabel& Label = Labels[At];
			const FVector2D Half = Label.Size * 0.5;
			const FVector2D Spots[] = {
				Label.Center + FVector2D(-Half.X, Label.Radius + 4.0),
				Label.Center + FVector2D(-Half.X, -Label.Radius - 4.0 - Label.Size.Y),
				Label.Center + FVector2D(Label.Radius + 6.0, -Half.Y),
				Label.Center + FVector2D(-Label.Radius - 6.0 - Label.Size.X, -Half.Y),
			};
			for (const FVector2D& Spot : Spots)
			{
				const FBox2D Box(Spot, Spot + Label.Size);
				const auto IsInTheWay = [&](const FGraphLabel& Other) { return &Other != &Label && Box.ComputeSquaredDistanceToPoint(Other.Center) < FMath::Square(Other.Radius + 1.0); };
				if (!Taken.ContainsByPredicate([&Box](const FBox2D& Other) { return Other.Intersect(Box); }) && !Algo::AnyOf(Labels, IsInTheWay))
				{
					Places[At] = Spot;
					Taken.Add(Box);
					break;
				}
			}
		}
		return Places;
	}
}
