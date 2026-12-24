#include "Neuron/GraphStore.h"
#include "Ops/OpsCommon.h"

namespace AgenUnLink::Ops
{
	namespace
	{
		constexpr int32 GraphShownMembers = 14;

		TSharedRef<FJsonObject> GraphNodeJson(const FProjectGraph& Graph, const FGraphNode& Node)
		{
			const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
			Json->SetStringField(TEXT("id"), Node.Id);
			Json->SetStringField(TEXT("kind"), GraphNodeKindName(Node.Kind));
			Json->SetStringField(TEXT("name"), Node.Name);
			Json->SetField(TEXT("path"), JsonTextOrNull(Node.Path));
			Json->SetField(TEXT("typeName"), JsonTextOrNull(Node.TypeName));
			const FGraphSystem* const System = Graph.FindSystem(Node.SystemId);
			Json->SetField(TEXT("systemId"), JsonTextOrNull(Node.SystemId));
			Json->SetField(TEXT("system"), JsonTextOrNull(System != nullptr ? System->Name : FString()));
			Json->SetBoolField(TEXT("main"), Node.bIsSystemMain);
			Json->SetArrayField(TEXT("levels"), JsonStrings(Node.LevelIds));
			return Json;
		}

		TArray<TSharedPtr<FJsonValue>> GraphNodesJson(const FProjectGraph& Graph, const TArray<FGraphNode>& Nodes)
		{
			TArray<TSharedPtr<FJsonValue>> Values;
			for (const FGraphNode& Node : Nodes)
			{
				Values.Add(MakeShared<FJsonValueObject>(GraphNodeJson(Graph, Node)));
			}
			return Values;
		}

		/** The answer while there is no graph. */
		FAgenResult GraphNotReady()
		{
			const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
			Data->SetBoolField(TEXT("ready"), false);
			Data->SetStringField(TEXT("hint"), TEXT("There is no graph yet. Call agen_graph_build, then poll agen_graph_status until building is false and hasCache is true."));
			return AgenUnLink::Ok(Data);
		}
	}

	FAgenResult GraphBuild(const FJsonObject& Params)
	{
		check(IsInGameThread());
		const bool bStarted = FGraphStore::Get().RequestRebuild();
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("status"), bStarted ? TEXT("building") : TEXT("already_building"));
		Data->SetBoolField(TEXT("building"), true);
		return AgenUnLink::Ok(Data);
	}

	FAgenResult GraphStatus(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FGraphStore& Store = FGraphStore::Get();
		const FProjectGraph* const Graph = Store.Graph();
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetBoolField(TEXT("building"), Store.IsBuilding());
		if (Store.IsBuilding())
		{
			Data->SetStringField(TEXT("stage"), Store.Stage());
			Data->SetNumberField(TEXT("percent"), FMath::RoundToInt32(Store.Fraction() * 100.0f));
		}
		Data->SetBoolField(TEXT("hasCache"), Graph != nullptr);
		Data->SetBoolField(TEXT("stale"), Graph != nullptr && Store.IsStale());
		Data->SetNumberField(TEXT("nodeCount"), Graph != nullptr ? Graph->NodeNum() : 0);
		Data->SetNumberField(TEXT("edgeCount"), Graph != nullptr ? Graph->EdgeNum() : 0);
		Data->SetNumberField(TEXT("systemCount"), Graph != nullptr ? Graph->SystemNum() : 0);
		Data->SetNumberField(TEXT("builtAtUnixMs"), Graph != nullptr ? double(Graph->BuiltAtUnixMs) : 0.0);
		Data->SetField(TEXT("projectRoot"), JsonTextOrNull(Graph != nullptr ? Graph->ProjectRoot : FString()));
		Data->SetArrayField(TEXT("folders"), JsonStrings(Store.Folders()));
		return AgenUnLink::Ok(Data);
	}

	FAgenResult GraphQuery(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error;
		FString Entity;
		FString Direction;
		TArray<FString> Kinds;
		TArray<FString> Relations;
		if (!ReadStringParam(Params, TEXT("entity"), Entity, Error) || !ReadStringParam(Params, TEXT("direction"), Direction, Error)
			|| !ReadStringsParam(Params, TEXT("kinds"), Kinds, Error) || !ReadStringsParam(Params, TEXT("relations"), Relations, Error))
		{
			return AgenUnLink::Fail(Error);
		}
		const FProjectGraph* const Graph = FGraphStore::Get().Graph();
		if (Graph == nullptr)
		{
			return GraphNotReady();
		}
		const int32 Limit = ReadIntParam(Params, TEXT("limit"), 200, 1, 500);
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetBoolField(TEXT("ready"), true);
		FGraphNeighborhood Found;
		if (!Entity.TrimStartAndEnd().IsEmpty())
		{
			const FGraphNode* const Node = ResolveGraphEntity(*Graph, Entity);
			if (Node == nullptr)
			{
				TArray<FGraphNode> Candidates;
				for (const FGraphNode* const Candidate : GraphCandidates(*Graph, Entity, 10))
				{
					Candidates.Add(*Candidate);
				}
				Data->SetBoolField(TEXT("resolved"), false);
				Data->SetStringField(TEXT("entity"), Entity);
				Data->SetArrayField(TEXT("candidates"), GraphNodesJson(*Graph, Candidates));
				return AgenUnLink::Ok(Data);
			}
			Found = Graph->Neighbors(Node->Id, ReadIntParam(Params, TEXT("depth"), 1, 1, 4), ParseGraphDirection(Direction), ParseGraphKindMask(Kinds), ParseGraphRelationMask(Relations), Limit);
		}
		else
		{
			Found = Graph->Filtered(ParseGraphKindMask(Kinds), ParseGraphRelationMask(Relations), Limit);
		}
		TArray<TSharedPtr<FJsonValue>> Edges;
		for (const FGraphEdge& Edge : Found.Edges)
		{
			const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
			Json->SetStringField(TEXT("from"), Edge.From);
			Json->SetStringField(TEXT("to"), Edge.To);
			Json->SetStringField(TEXT("relation"), GraphRelationName(Edge.Relation));
			Edges.Add(MakeShared<FJsonValueObject>(Json));
		}
		Data->SetBoolField(TEXT("resolved"), true);
		Data->SetField(TEXT("centerId"), JsonTextOrNull(Found.CenterId));
		Data->SetBoolField(TEXT("truncated"), Found.bTruncated);
		Data->SetBoolField(TEXT("stale"), FGraphStore::Get().IsStale());
		Data->SetNumberField(TEXT("nodeCount"), Found.Nodes.Num());
		Data->SetNumberField(TEXT("edgeCount"), Edges.Num());
		Data->SetArrayField(TEXT("nodes"), GraphNodesJson(*Graph, Found.Nodes));
		Data->SetArrayField(TEXT("edges"), Edges);
		return AgenUnLink::Ok(Data);
	}

	FAgenResult GraphSystems(const FJsonObject& Params)
	{
		check(IsInGameThread());
		const FProjectGraph* const Graph = FGraphStore::Get().Graph();
		if (Graph == nullptr)
		{
			return GraphNotReady();
		}
		TArray<TSharedPtr<FJsonValue>> Systems;
		int32 Unnamed = 0;
		for (int32 At = 0; At < Graph->SystemNum(); ++At)
		{
			const FGraphSystem& System = Graph->SystemAt(At);
			const bool bNeedsName = GraphNeedsName(System, FGraphStore::Get().Names());
			Unnamed += bNeedsName ? 1 : 0;
			TArray<FString> Members;
			for (int32 Member = 0; Member < FMath::Min(System.MemberIds.Num(), GraphShownMembers); ++Member)
			{
				Members.Add(Graph->FindNode(System.MemberIds[Member])->Name);
			}
			const FGraphNode* const Main = Graph->FindNode(System.MainId);
			const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
			Json->SetStringField(TEXT("id"), System.Id);
			Json->SetStringField(TEXT("name"), System.Name);
			Json->SetStringField(TEXT("owner"), GraphOwnerLabel(*Graph, System.Owner));
			Json->SetField(TEXT("mainId"), JsonTextOrNull(System.MainId));
			Json->SetField(TEXT("main"), JsonTextOrNull(Main != nullptr ? Main->Name : FString()));
			Json->SetNumberField(TEXT("memberCount"), System.MemberIds.Num());
			Json->SetBoolField(TEXT("needsNaming"), bNeedsName);
			Json->SetBoolField(TEXT("scattered"), System.IsScattered());
			Json->SetArrayField(TEXT("members"), JsonStrings(Members));
			Systems.Add(MakeShared<FJsonValueObject>(Json));
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetBoolField(TEXT("ready"), true);
		Data->SetNumberField(TEXT("systemCount"), Systems.Num());
		Data->SetNumberField(TEXT("needsNaming"), Unnamed);
		Data->SetArrayField(TEXT("systems"), Systems);
		return AgenUnLink::Ok(Data);
	}

	FAgenResult GraphNameSystems(const FJsonObject& Params)
	{
		check(IsInGameThread());
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (!Params.TryGetArrayField(TEXT("assignments"), Items) || Items->IsEmpty())
		{
			return AgenUnLink::Fail(TEXT("agen_graph_name_systems needs assignments: [{id, name}, ...]"));
		}
		if (FGraphStore::Get().Graph() == nullptr)
		{
			return GraphNotReady();
		}
		TArray<FString> Ids;
		TArray<FString> Names;
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FString& Id = Ids.AddDefaulted_GetRef();
			FString& Name = Names.AddDefaulted_GetRef();
			if (Item.IsValid() && Item->TryGetObject(Object))
			{
				(*Object)->TryGetStringField(TEXT("id"), Id);
				(*Object)->TryGetStringField(TEXT("name"), Name);
			}
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetNumberField(TEXT("applied"), FGraphStore::Get().NameSystems(Ids, Names));
		Data->SetNumberField(TEXT("requested"), Ids.Num());
		return AgenUnLink::Ok(Data);
	}
}
