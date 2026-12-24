#include "Neuron/GraphQuery.h"

#include "Dom/JsonObject.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace AgenUnLink
{
	namespace
	{
		constexpr int32 GraphFileVersion = 1;
		constexpr int32 GraphMaxRounds = 20;

		bool GraphBefore(const FString& A, const FString& B) { return A.Compare(B, ESearchCase::CaseSensitive) < 0; }

		int32 GraphWeight(EGraphRelation Relation)
		{
			switch (Relation)
			{
			case EGraphRelation::Inherits:
			case EGraphRelation::Implements:
			case EGraphRelation::HasField:
			case EGraphRelation::Component: return 3;   // how things are made of each other
			case EGraphRelation::References: return 2;  // use in code
			default: return 1;
			}
		}

		void GraphMakeSystem(FProjectGraph& Graph, const FString& Owner, const FString& Id, TConstArrayView<FGraphNode*> Members, bool bScattered)
		{
			FGraphSystem System;
			System.Id = Id;
			System.Owner = Owner;
			FGraphNode* Main = Members[0];
			for (FGraphNode* const Member : Members)
			{
				// Members come sorted by id, so the lower id wins a tie.
				if (Graph.Degree(Member->Id) > Graph.Degree(Main->Id))
				{
					Main = Member;
				}
				Member->SystemId = Id;
				System.MemberIds.Add(Member->Id);
				for (const FString& Level : Member->LevelIds)
				{
					System.LevelIds.AddUnique(Level);
				}
			}
			System.LevelIds.Sort(&GraphBefore);
			System.MainId = Main->Id;
			System.Name = bScattered ? TEXT("Scattered") : Main->Name;
			Main->bIsSystemMain = !bScattered;
			Graph.AddSystem(MoveTemp(System));
		}
	}

	void ClusterGraph(FProjectGraph& Graph)
	{
		Graph.ClearSystems();
		TArray<FGraphNode*> Nodes;
		for (int32 At = 0; At < Graph.NodeNum(); ++At)
		{
			if (Graph.NodeAt(At).Kind != EGraphNodeKind::Level)
			{
				Nodes.Add(&Graph.NodeAt(At));
			}
		}
		Nodes.Sort([](const FGraphNode& A, const FGraphNode& B) { return GraphBefore(A.Id, B.Id); });

		TMap<FString, int32> Rank;
		TArray<FString> Owners;
		for (const FGraphNode* const Node : Nodes)
		{
			Rank.Add(Node->Id, Owners.Num());
			Owners.Add(Node->OwnerKey());
		}
		TArray<TMap<int32, int32>> Weights;
		Weights.SetNum(Nodes.Num());
		for (const FGraphEdge& Edge : Graph.GetEdges())
		{
			const int32* const From = Rank.Find(Edge.From);
			const int32* const To = Rank.Find(Edge.To);
			if (From != nullptr && To != nullptr && Owners[*From] == Owners[*To])
			{
				Weights[*From].FindOrAdd(*To) += GraphWeight(Edge.Relation);
				Weights[*To].FindOrAdd(*From) += GraphWeight(Edge.Relation);
			}
		}

		// Label propagation: each node takes the label that weighs most around it, the lower one when two weigh the same.
		TArray<int32> Labels;
		for (int32 At = 0; At < Nodes.Num(); ++At)
		{
			Labels.Add(At);
		}
		bool bChanged = true;
		for (int32 Round = 0; Round < GraphMaxRounds && bChanged; ++Round)
		{
			bChanged = false;
			for (int32 At = 0; At < Nodes.Num(); ++At)
			{
				TMap<int32, int32> Scores;
				for (const TPair<int32, int32>& Neighbor : Weights[At])
				{
					Scores.FindOrAdd(Labels[Neighbor.Key]) += Neighbor.Value;
				}
				int32 Best = Labels[At];
				int32 BestScore = -1;
				for (const TPair<int32, int32>& Score : Scores)
				{
					if (Score.Value > BestScore || (Score.Value == BestScore && Score.Key < Best))
					{
						Best = Score.Key;
						BestScore = Score.Value;
					}
				}
				bChanged |= Best != Labels[At];
				Labels[At] = Best;
			}
		}

		struct FGroup
		{
			FString Owner;
			FString Id;
			TArray<FGraphNode*> Members;
		};
		TMap<int32, FGroup> Groups;		// a label belongs to one owner
		for (int32 At = 0; At < Nodes.Num(); ++At)
		{
			FGroup& Group = Groups.FindOrAdd(Labels[At]);
			Group.Owner = Owners[At];
			Group.Id = Owners[At] + TEXT("#") + Nodes[Labels[At]]->Id;
			Group.Members.Add(Nodes[At]);
		}
		TArray<FGroup> Real;
		TArray<FGroup> Scattered;
		for (TPair<int32, FGroup>& Pair : Groups)
		{
			if (Pair.Value.Members.Num() >= 2)
			{
				Real.Add(MoveTemp(Pair.Value));
				continue;
			}
			FGroup* Bucket = Scattered.FindByPredicate([&Pair](const FGroup& Group) { return Group.Owner == Pair.Value.Owner; });
			if (Bucket == nullptr)
			{
				Bucket = &Scattered.Add_GetRef({ Pair.Value.Owner, Pair.Value.Owner + GraphScatteredSuffix });
			}
			Bucket->Members.Add(Pair.Value.Members[0]);
		}
		const auto ById = [](const FGroup& A, const FGroup& B) { return GraphBefore(A.Id, B.Id); };
		Real.Sort(ById);
		Scattered.Sort(ById);
		for (const FGroup& Group : Real)
		{
			GraphMakeSystem(Graph, Group.Owner, Group.Id, Group.Members, false);
		}
		for (FGroup& Group : Scattered)
		{
			Group.Members.Sort([](const FGraphNode& A, const FGraphNode& B) { return GraphBefore(A.Id, B.Id); });
			GraphMakeSystem(Graph, Group.Owner, Group.Id, Group.Members, true);
		}
	}

	TArray<const FGraphNode*> GraphCandidates(const FProjectGraph& Graph, const FString& Entity, int32 Max)
	{
		TArray<const FGraphNode*> Found;
		const FString Wanted = Entity.TrimStartAndEnd();
		if (Wanted.IsEmpty())
		{
			return Found;
		}
		if (const FGraphNode* const ById = Graph.FindNode(Wanted))
		{
			return { ById };
		}
		const auto Collect = [&](TFunctionRef<bool(const FGraphNode&)> Matches)
		{
			for (int32 At = 0; At < Graph.NodeNum() && Found.Num() < Max; ++At)
			{
				if (Matches(Graph.NodeAt(At)))
				{
					Found.AddUnique(&Graph.NodeAt(At));
				}
			}
		};
		const auto IsExactly = [](const FGraphNode& Node, const FString& Text)
		{
			int32 Dot = INDEX_NONE;
			return Node.Path == Text || Node.Name == Text || Node.TypeName == Text || (Node.TypeName.FindLastChar(TEXT('.'), Dot) && Node.TypeName.Mid(Dot + 1) == Text);
		};
		// The class path of an asset names what it is, not the asset itself.
		const auto IsMeant = [&](const FGraphNode& Node, const FString& Text)
		{
			return Node.Kind == EGraphNodeKind::Asset || Node.Kind == EGraphNodeKind::Level ? Node.Path == Text || Node.Name == Text : IsExactly(Node, Text);
		};
		Collect([&](const FGraphNode& Node) { return IsMeant(Node, Wanted); });
		if (Found.IsEmpty() && Wanted.Len() > 2 && FString(TEXT("AUF")).Contains(Wanted.Left(1), ESearchCase::CaseSensitive) && FChar::IsUpper(Wanted[1]))
		{
			Collect([&, Bare = Wanted.Mid(1)](const FGraphNode& Node) { return Node.Kind == EGraphNodeKind::Class && Node.Name == Bare; });
		}
		if (Found.IsEmpty())
		{
			Collect([&](const FGraphNode& Node) { return Node.Name.Contains(Wanted); });
			Collect([&](const FGraphNode& Node) { return Node.Path.Contains(Wanted); });
		}
		return Found;
	}

	const FGraphNode* ResolveGraphEntity(const FProjectGraph& Graph, const FString& Entity)
	{
		const TArray<const FGraphNode*> Found = GraphCandidates(Graph, Entity, 2);
		return Found.Num() == 1 ? Found[0] : nullptr;
	}

	FString GraphOwnerLabel(const FProjectGraph& Graph, const FString& Owner)
	{
		if (Owner == GraphOwnerShared)
		{
			return TEXT("Shared \x00B7 Core");
		}
		if (Owner == GraphOwnerProject)
		{
			return TEXT("Project \x00B7 no level");
		}
		const FGraphNode* const Level = Graph.FindNode(Owner);
		return Level != nullptr ? FString(TEXT("Level \x00B7 ")) + Level->Name : Owner;
	}

	bool GraphNeedsName(const FGraphSystem& System, const FGraphNames& Names)
	{
		return !System.IsScattered() && !Names.Contains(System.Signature());
	}

	void ApplyGraphNames(FProjectGraph& Graph, const FGraphNames& Names)
	{
		for (int32 At = 0; At < Graph.SystemNum(); ++At)
		{
			const FString* const Name = Names.Find(Graph.SystemAt(At).Signature());
			if (Name != nullptr && !Name->IsEmpty())
			{
				Graph.SystemAt(At).Name = *Name;
			}
		}
	}

	int32 NameGraphSystems(FProjectGraph& Graph, FGraphNames& Names, TConstArrayView<FString> Ids, TConstArrayView<FString> NewNames)
	{
		int32 Count = 0;
		for (int32 At = 0; At < FMath::Min(Ids.Num(), NewNames.Num()); ++At)
		{
			const FString Name = NewNames[At].TrimStartAndEnd();
			FGraphSystem* const System = Graph.FindSystem(Ids[At]);
			if (System != nullptr && !Name.IsEmpty())
			{
				System->Name = Name;
				Names.Add(System->Signature(), Name);
				++Count;
			}
		}
		return Count;
	}

	FString SaveGraphText(const FProjectGraph& Graph, const FGraphNames& Names)
	{
		// Nodes are named by their place in the list: their ids are long and would be written many times.
		TMap<FString, int32> Place;
		for (int32 At = 0; At < Graph.NodeNum(); ++At)
		{
			Place.Add(Graph.NodeAt(At).Id, At);
		}
		FString Text;
		const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
		const auto Places = [&](const TCHAR* Field, const TArray<FString>& Ids)
		{
			Writer->WriteArrayStart(Field);
			for (const FString& Id : Ids)
			{
				if (const int32* const At = Place.Find(Id))
				{
					Writer->WriteValue(*At);
				}
			}
			Writer->WriteArrayEnd();
		};
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("version"), GraphFileVersion);
		Writer->WriteValue(TEXT("builtAtUnixMs"), Graph.BuiltAtUnixMs);
		Writer->WriteValue(TEXT("projectRoot"), Graph.ProjectRoot);
		Writer->WriteArrayStart(TEXT("nodes"));
		for (int32 At = 0; At < Graph.NodeNum(); ++At)
		{
			const FGraphNode& Node = Graph.NodeAt(At);
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("id"), Node.Id);
			Writer->WriteValue(TEXT("kind"), GraphNodeKindName(Node.Kind));
			Writer->WriteValue(TEXT("name"), Node.Name);
			Writer->WriteValue(TEXT("path"), Node.Path);
			Writer->WriteValue(TEXT("type"), Node.TypeName);
			Places(TEXT("levels"), Node.LevelIds);
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
		Writer->WriteArrayStart(TEXT("edges"));
		for (const FGraphEdge& Edge : Graph.GetEdges())
		{
			Writer->WriteValue(Place[Edge.From]);
			Writer->WriteValue(Place[Edge.To]);
			Writer->WriteValue(int32(Edge.Relation));
		}
		Writer->WriteArrayEnd();
		Writer->WriteArrayStart(TEXT("systems"));
		for (int32 At = 0; At < Graph.SystemNum(); ++At)
		{
			const FGraphSystem& System = Graph.SystemAt(At);
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("id"), System.Id);
			Writer->WriteValue(TEXT("name"), System.Name);
			Writer->WriteValue(TEXT("main"), System.MainId);
			Writer->WriteValue(TEXT("owner"), System.Owner);
			Places(TEXT("levels"), System.LevelIds);
			Places(TEXT("members"), System.MemberIds);
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
		Writer->WriteObjectStart(TEXT("systemNames"));
		for (const TPair<FString, FString>& Name : Names)
		{
			Writer->WriteValue(Name.Key, Name.Value);
		}
		Writer->WriteObjectEnd();
		Writer->WriteObjectEnd();
		Writer->Close();
		return Text;
	}

	bool LoadGraphText(const FString& Text, FProjectGraph& Graph, FGraphNames& Names)
	{
		TSharedPtr<FJsonObject> Root;
		int32 Version = 0;
		const TArray<TSharedPtr<FJsonValue>>* Nodes = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Edges = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Systems = nullptr;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Root) || !Root.IsValid()
			|| !Root->TryGetNumberField(TEXT("version"), Version) || Version != GraphFileVersion
			|| !Root->TryGetArrayField(TEXT("nodes"), Nodes) || !Root->TryGetArrayField(TEXT("edges"), Edges) || !Root->TryGetArrayField(TEXT("systems"), Systems))
		{
			return false;
		}

		FProjectGraph Read;
		Root->TryGetNumberField(TEXT("builtAtUnixMs"), Read.BuiltAtUnixMs);
		Root->TryGetStringField(TEXT("projectRoot"), Read.ProjectRoot);
		const auto TextOf = [](const FJsonObject& Object, const TCHAR* Field) { FString Value; Object.TryGetStringField(Field, Value); return Value; };
		for (const TSharedPtr<FJsonValue>& Value : *Nodes)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			EGraphNodeKind Kind;
			if (!Value->TryGetObject(Object) || !ParseGraphNodeKind(TextOf(**Object, TEXT("kind")), Kind)
				|| Read.AddNode(TextOf(**Object, TEXT("id")), Kind, TextOf(**Object, TEXT("name")), TextOf(**Object, TEXT("path")), TextOf(**Object, TEXT("type"))) == nullptr)
			{
				return false;
			}
		}
		if (Read.NodeNum() != Nodes->Num())
		{
			return false;	// a node twice: the places would be wrong
		}
		const auto IdsOf = [&Read](const FJsonObject& Object, const TCHAR* Field)
		{
			TArray<FString> Ids;
			const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
			if (Object.TryGetArrayField(Field, Values))
			{
				for (const TSharedPtr<FJsonValue>& Value : *Values)
				{
					int32 At = INDEX_NONE;
					if (Value->TryGetNumber(At) && At >= 0 && At < Read.NodeNum())
					{
						Ids.Add(Read.NodeAt(At).Id);
					}
				}
			}
			return Ids;
		};
		for (int32 At = 0; At < Nodes->Num(); ++At)
		{
			Read.NodeAt(At).LevelIds = IdsOf(*(*Nodes)[At]->AsObject(), TEXT("levels"));
		}
		for (int32 At = 0; At + 2 < Edges->Num(); At += 3)
		{
			int32 From = INDEX_NONE, To = INDEX_NONE, Relation = INDEX_NONE;
			if (!(*Edges)[At]->TryGetNumber(From) || !(*Edges)[At + 1]->TryGetNumber(To) || !(*Edges)[At + 2]->TryGetNumber(Relation)
				|| From < 0 || From >= Read.NodeNum() || To < 0 || To >= Read.NodeNum() || Relation < 0 || Relation > int32(EGraphRelation::References))
			{
				return false;
			}
			Read.AddEdge(Read.NodeAt(From).Id, Read.NodeAt(To).Id, EGraphRelation(Relation));
		}
		for (const TSharedPtr<FJsonValue>& Value : *Systems)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (!Value->TryGetObject(Object))
			{
				return false;
			}
			FGraphSystem System;
			System.Id = TextOf(**Object, TEXT("id"));
			System.Name = TextOf(**Object, TEXT("name"));
			System.MainId = TextOf(**Object, TEXT("main"));
			System.Owner = TextOf(**Object, TEXT("owner"));
			System.LevelIds = IdsOf(**Object, TEXT("levels"));
			System.MemberIds = IdsOf(**Object, TEXT("members"));
			for (const FString& Member : System.MemberIds)
			{
				FGraphNode* const Node = Read.FindNode(Member);
				Node->SystemId = System.Id;
				Node->bIsSystemMain = !System.IsScattered() && Node->Id == System.MainId;
			}
			Read.AddSystem(MoveTemp(System));
		}

		Names.Reset();
		const TSharedPtr<FJsonObject>* NameFields = nullptr;
		if (Root->TryGetObjectField(TEXT("systemNames"), NameFields))
		{
			for (const auto& Field : (*NameFields)->Values)
			{
				FString Name;
				if (Field.Value->TryGetString(Name))
				{
					Names.Add(FString(Field.Key), Name);
				}
			}
		}
		Graph = MoveTemp(Read);
		return true;
	}
}
