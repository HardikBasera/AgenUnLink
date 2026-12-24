#include "Neuron/ProjectGraph.h"

namespace AgenUnLink
{
	namespace
	{
		const TCHAR* const GraphKindNames[] = { TEXT("Class"), TEXT("Blueprint"), TEXT("Level"), TEXT("Asset") };
		const TCHAR* const GraphRelationNames[] = { TEXT("Inherits"), TEXT("Implements"), TEXT("HasField"), TEXT("Component"), TEXT("AssetRef"), TEXT("References") };

		template <typename EnumType, SIZE_T N>
		bool GraphParseName(FStringView Text, const TCHAR* const (&Names)[N], EnumType& Out)
		{
			Text.TrimStartAndEndInline();
			for (SIZE_T Index = 0; Index < N; ++Index)
			{
				if (Text.Equals(Names[Index], ESearchCase::IgnoreCase))
				{
					Out = EnumType(Index);
					return true;
				}
			}
			return false;
		}

		template <typename EnumType, SIZE_T N>
		uint32 GraphParseMask(TConstArrayView<FString> Texts, const TCHAR* const (&Names)[N])
		{
			uint32 Mask = 0;
			for (const FString& Text : Texts)
			{
				EnumType Value;
				if (GraphParseName(Text, Names, Value))
				{
					Mask |= 1u << uint8(Value);
				}
			}
			return Mask != 0 ? Mask : (1u << N) - 1;
		}
	}

	const TCHAR* GraphNodeKindName(EGraphNodeKind Kind) { return uint8(Kind) < UE_ARRAY_COUNT(GraphKindNames) ? GraphKindNames[uint8(Kind)] : TEXT(""); }
	const TCHAR* GraphRelationName(EGraphRelation Relation) { return uint8(Relation) < UE_ARRAY_COUNT(GraphRelationNames) ? GraphRelationNames[uint8(Relation)] : TEXT(""); }
	bool ParseGraphNodeKind(FStringView Text, EGraphNodeKind& Out) { return GraphParseName(Text, GraphKindNames, Out); }
	bool ParseGraphRelation(FStringView Text, EGraphRelation& Out) { return GraphParseName(Text, GraphRelationNames, Out); }
	uint32 ParseGraphKindMask(TConstArrayView<FString> Names) { return GraphParseMask<EGraphNodeKind>(Names, GraphKindNames); }
	uint32 ParseGraphRelationMask(TConstArrayView<FString> Names) { return GraphParseMask<EGraphRelation>(Names, GraphRelationNames); }

	EGraphDirection ParseGraphDirection(FStringView Text)
	{
		Text.TrimStartAndEndInline();
		return Text.Equals(TEXT("out"), ESearchCase::IgnoreCase) ? EGraphDirection::Out : Text.Equals(TEXT("in"), ESearchCase::IgnoreCase) ? EGraphDirection::In : EGraphDirection::Both;
	}

	FString FGraphSystem::Signature() const
	{
		TArray<FString> Ids = MemberIds;
		Ids.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
		uint64 Hash = 14695981039346656037ull;	// FNV-1a
		const auto Add = [&Hash](TCHAR C) { Hash = (Hash ^ uint64(uint16(C))) * 1099511628211ull; };
		for (const FString& Member : Ids)
		{
			for (const TCHAR C : Member)
			{
				Add(C);
			}
			Add(TEXT('|'));
		}
		return FString::Printf(TEXT("%llx"), Hash);
	}

	FGraphNode* FProjectGraph::AddNode(const FString& Id, EGraphNodeKind Kind, const FString& Name, const FString& Path, const FString& TypeName)
	{
		if (Id.IsEmpty())
		{
			return nullptr;
		}
		if (FGraphNode* const Known = FindNode(Id))
		{
			return Known;
		}
		NodeIndex.Add(Id, Nodes.Num());
		FGraphNode* const Node = new FGraphNode;
		Nodes.Add(Node);
		Node->Id = Id;
		Node->Kind = Kind;
		Node->Name = Name;
		Node->Path = Path;
		Node->TypeName = TypeName;
		return Node;
	}

	bool FProjectGraph::AddEdge(const FString& From, const FString& To, EGraphRelation Relation)
	{
		const int32* const FromAt = NodeIndex.Find(From);
		const int32* const ToAt = NodeIndex.Find(To);
		if (FromAt == nullptr || ToAt == nullptr || *FromAt == *ToAt)
		{
			return false;
		}
		bool bKnown = false;
		EdgeKeys.Add(MakeTuple(*FromAt, *ToAt, uint8(Relation)), &bKnown);
		if (bKnown)
		{
			return false;
		}
		const int32 At = Edges.Add({ Nodes[*FromAt].Id, Nodes[*ToAt].Id, Relation });
		OutEdges.FindOrAdd(*FromAt).Add(At);
		InEdges.FindOrAdd(*ToAt).Add(At);
		return true;
	}

	FGraphSystem* FProjectGraph::AddSystem(FGraphSystem System)
	{
		if (System.Id.IsEmpty())
		{
			return nullptr;
		}
		if (FGraphSystem* const Known = FindSystem(System.Id))
		{
			System.Id = Known->Id;
			*Known = MoveTemp(System);
			return Known;
		}
		SystemIndex.Add(System.Id, Systems.Num());
		FGraphSystem* const Added = new FGraphSystem(MoveTemp(System));
		Systems.Add(Added);
		return Added;
	}

	void FProjectGraph::ClearSystems()
	{
		Systems.Empty();
		SystemIndex.Empty();
		for (FGraphNode& Node : Nodes)
		{
			Node.SystemId.Empty();
			Node.bIsSystemMain = false;
		}
	}

	void FProjectGraph::Reset()
	{
		*this = FProjectGraph();
	}

	int32 FProjectGraph::NodeNum() const { return Nodes.Num(); }
	int32 FProjectGraph::EdgeNum() const { return Edges.Num(); }
	int32 FProjectGraph::SystemNum() const { return Systems.Num(); }
	FGraphNode& FProjectGraph::NodeAt(int32 Index) { return Nodes[Index]; }
	const FGraphNode& FProjectGraph::NodeAt(int32 Index) const { return Nodes[Index]; }
	FGraphSystem& FProjectGraph::SystemAt(int32 Index) { return Systems[Index]; }
	const FGraphSystem& FProjectGraph::SystemAt(int32 Index) const { return Systems[Index]; }
	TConstArrayView<FGraphEdge> FProjectGraph::GetEdges() const { return Edges; }

	const FGraphNode* FProjectGraph::FindNode(const FString& Id) const
	{
		const int32* const At = NodeIndex.Find(Id);
		return At != nullptr ? &Nodes[*At] : nullptr;
	}
	FGraphNode* FProjectGraph::FindNode(const FString& Id) { return const_cast<FGraphNode*>(AsConst(*this).FindNode(Id)); }

	const FGraphSystem* FProjectGraph::FindSystem(const FString& Id) const
	{
		const int32* const At = SystemIndex.Find(Id);
		return At != nullptr ? &Systems[*At] : nullptr;
	}
	FGraphSystem* FProjectGraph::FindSystem(const FString& Id) { return const_cast<FGraphSystem*>(AsConst(*this).FindSystem(Id)); }

	int32 FProjectGraph::Degree(const FString& Id) const
	{
		const int32* const At = NodeIndex.Find(Id);
		if (At == nullptr)
		{
			return 0;
		}
		const TArray<int32>* const Out = OutEdges.Find(*At);
		const TArray<int32>* const In = InEdges.Find(*At);
		return (Out != nullptr ? Out->Num() : 0) + (In != nullptr ? In->Num() : 0);
	}

	FGraphNeighborhood FProjectGraph::Neighbors(const FString& Id, int32 Depth, EGraphDirection Direction, uint32 KindMask, uint32 RelationMask, int32 MaxNodes) const
	{
		FGraphNeighborhood Result;
		Result.CenterId = Id;
		const int32* const Center = NodeIndex.Find(Id);
		if (Center == nullptr)
		{
			return Result;
		}
		Result.CenterId = Nodes[*Center].Id;
		MaxNodes = FMath::Max(MaxNodes, 1);

		TSet<int32> Seen = { *Center };
		TSet<int32> Included = { *Center };
		TArray<int32> Frontier = { *Center };
		Result.Nodes.Add(Nodes[*Center]);
		for (int32 Level = 0; Level < Depth && Frontier.Num() > 0 && Included.Num() < MaxNodes; ++Level)
		{
			TArray<int32> Next;
			const auto Follow = [&](const TArray<int32>* Found, bool bOut)
			{
				for (const int32 At : Found != nullptr ? TConstArrayView<int32>(*Found) : TConstArrayView<int32>())
				{
					const FGraphEdge& Edge = Edges[At];
					if ((GraphRelationBit(Edge.Relation) & RelationMask) == 0)
					{
						continue;
					}
					const int32 Other = NodeIndex[bOut ? Edge.To : Edge.From];
					if ((GraphKindBit(Nodes[Other].Kind) & KindMask) == 0 || Seen.Contains(Other))
					{
						continue;
					}
					Seen.Add(Other);
					if (Included.Num() >= MaxNodes)
					{
						Result.bTruncated = true;
						continue;
					}
					Included.Add(Other);
					Next.Add(Other);
					Result.Nodes.Add(Nodes[Other]);
				}
			};
			for (const int32 At : Frontier)
			{
				if (Direction != EGraphDirection::In)
				{
					Follow(OutEdges.Find(At), true);
				}
				if (Direction != EGraphDirection::Out)
				{
					Follow(InEdges.Find(At), false);
				}
			}
			Frontier = MoveTemp(Next);
		}
		CollectEdges(Result, Included, RelationMask);
		return Result;
	}

	FGraphNeighborhood FProjectGraph::Filtered(uint32 KindMask, uint32 RelationMask, int32 MaxNodes) const
	{
		FGraphNeighborhood Result;
		TSet<int32> Included;
		for (int32 At = 0; At < Nodes.Num(); ++At)
		{
			if ((GraphKindBit(Nodes[At].Kind) & KindMask) == 0)
			{
				continue;
			}
			if (Included.Num() >= FMath::Max(MaxNodes, 1))
			{
				Result.bTruncated = true;
				break;
			}
			Included.Add(At);
			Result.Nodes.Add(Nodes[At]);
		}
		CollectEdges(Result, Included, RelationMask);
		return Result;
	}

	void FProjectGraph::CollectEdges(FGraphNeighborhood& Result, const TSet<int32>& Included, uint32 RelationMask) const
	{
		for (const FGraphEdge& Edge : Edges)
		{
			if ((GraphRelationBit(Edge.Relation) & RelationMask) != 0 && Included.Contains(NodeIndex[Edge.From]) && Included.Contains(NodeIndex[Edge.To]))
			{
				Result.Edges.Add(Edge);
			}
		}
	}
}
