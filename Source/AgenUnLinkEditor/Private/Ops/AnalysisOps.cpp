#include "AgenUnLinkPaths.h"
#include "Analysis/Auditors.h"
#include "Analysis/FixApplier.h"
#include "Analysis/PerfRecorder.h"
#include "Ops/OpsCommon.h"

namespace AgenUnLink::Ops
{
	FAgenResult AuditLevel(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error;
		UWorld* World = RequireEditWorld(TEXT("agen_audit_level"), Error);
		if (World == nullptr)
		{
			return AgenUnLink::Fail(Error);
		}
		TSharedPtr<FJsonObject> Stats;
		TArray<FAuditFinding> Findings = AgenUnLink::AuditLevel(*World, Stats);
		return AgenUnLink::Ok(BuildAuditReport(Findings, ReadIntParam(Params, TEXT("max"), DefaultAuditMaxFindings, 1, 1000), Stats));
	}

	FAgenResult AuditAssets(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error;
		const UWorld* World = RequireEditWorld(TEXT("agen_audit_assets"), Error);
		if (World == nullptr)
		{
			return AgenUnLink::Fail(Error);
		}
		TSharedPtr<FJsonObject> Stats;
		TArray<FAuditFinding> Findings = AuditLevelAssets(*World, Stats);
		return AgenUnLink::Ok(BuildAuditReport(Findings, ReadIntParam(Params, TEXT("max"), DefaultAuditMaxFindings, 1, 1000), Stats));
	}

	FAgenResult ApplyFixes(const FJsonObject& Params)
	{
		check(IsInGameThread());
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (!Params.TryGetArrayField(TEXT("fixes"), Items) || Items->IsEmpty())
		{
			return AgenUnLink::Fail(TEXT("agen_apply_fixes needs fixes: [{type, target, value?}, ...]"));
		}
		FString Error;
		UWorld* World = RequireEditWorld(TEXT("agen_apply_fixes"), Error);
		if (World == nullptr)
		{
			return AgenUnLink::Fail(Error);
		}
		TArray<FFixRequest> Fixes;
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FFixRequest& Fix = Fixes.AddDefaulted_GetRef();
			if (Item.IsValid() && Item->TryGetObject(Object))
			{
				(*Object)->TryGetStringField(TEXT("type"), Fix.Type);
				(*Object)->TryGetStringField(TEXT("target"), Fix.Target);
				(*Object)->TryGetStringField(TEXT("value"), Fix.Value);   // reads numbers and booleans as text
			}
		}
		bool bLevelDirty = false;
		const TArray<FFixResult> Results = AgenUnLink::ApplyFixes(*World, Fixes, TEXT("bridge"), ProjectDataDir(), bLevelDirty);
		TArray<TSharedPtr<FJsonValue>> Shown;
		int32 NumOk = 0;
		for (const FFixResult& Result : Results)
		{
			NumOk += Result.bOk ? 1 : 0;
			Shown.Add(MakeShared<FJsonValueObject>(FixResultToJson(Result)));
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetNumberField(TEXT("applied"), NumOk);
		Data->SetNumberField(TEXT("failed"), Results.Num() - NumOk);
		Data->SetBoolField(TEXT("levelDirty"), bLevelDirty);
		Data->SetField(TEXT("note"), DirtyNote(bLevelDirty, false));
		Data->SetArrayField(TEXT("results"), Shown);
		return AgenUnLink::Ok(Data);
	}

	FAgenResult PerfStart(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error;
		bool bEnter = true;
		bool bExit = true;
		if (!ReadBoolParam(Params, TEXT("enterPlayMode"), true, bEnter, Error) || !ReadBoolParam(Params, TEXT("exitPlayMode"), true, bExit, Error))
		{
			return AgenUnLink::Fail(Error);
		}
		const bool bPlaying = IsPlayingOrStarting();
		if (!bPlaying && bEnter)
		{
			FJsonObject Play;
			Play.SetStringField(TEXT("action"), TEXT("play"));
			FAgenResult Started = PlayMode(Play);
			if (Started.HasError())
			{
				return Started;
			}
		}
		const int32 Frames = ReadIntParam(Params, TEXT("frames"), 300, 1, 5000);
		FPerfRecorder::Get().Session().Arm(Frames, bExit);
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("status"), TEXT("recording armed"));
		Data->SetNumberField(TEXT("frames"), Frames);
		Data->SetBoolField(TEXT("wasPlaying"), bPlaying);
		Data->SetBoolField(TEXT("enteringPlayMode"), !bPlaying && bEnter);
		Data->SetStringField(TEXT("hint"), bPlaying || bEnter ? TEXT("Poll agen_perf_status until ready is true, then call agen_perf_report.")
			: TEXT("Recording begins when Play-In-Editor starts. Then poll agen_perf_status until ready is true and call agen_perf_report."));
		return AgenUnLink::Ok(Data);
	}

	FAgenResult PerfStatus(const FJsonObject& Params)
	{
		check(IsInGameThread());
		const FPerfSession& Session = FPerfRecorder::Get().Session();
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetBoolField(TEXT("armed"), Session.IsArmed());
		Data->SetBoolField(TEXT("playing"), IsPlayingOrStarting());
		Data->SetNumberField(TEXT("framesDone"), Session.GetFramesDone());
		Data->SetNumberField(TEXT("framesTarget"), Session.GetFramesTarget());
		Data->SetBoolField(TEXT("ready"), Session.IsDone());
		return AgenUnLink::Ok(Data);
	}

	FAgenResult PerfReport(const FJsonObject& Params)
	{
		check(IsInGameThread());
		const FPerfSession& Session = FPerfRecorder::Get().Session();
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetBoolField(TEXT("ready"), Session.IsDone());
		if (!Session.IsDone())
		{
			Data->SetStringField(TEXT("hint"), TEXT("No finished recording. Call agen_perf_start, then poll agen_perf_status until ready is true."));
			return AgenUnLink::Ok(Data);
		}
		Data->SetBoolField(TEXT("partial"), Session.IsPartial());
		const TSharedRef<FJsonObject> Stats = PerfReportToJson(Session.GetReport());
		TArray<TSharedPtr<FJsonValue>> Costs;
		for (const FPerfTopCost& Cost : FPerfRecorder::Get().TopCosts())
		{
			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("name"), Cost.Name);
			Row->SetField(TEXT("avgMs"), MakeShared<FJsonValueNumberString>(FormatDecimal(Cost.AvgMs, 3)));
			Costs.Add(MakeShared<FJsonValueObject>(Row));
		}
		if (!Costs.IsEmpty())
		{
			Stats->SetArrayField(TEXT("topCosts"), Costs);
		}
		Data->SetObjectField(TEXT("stats"), Stats);
		Data->SetStringField(TEXT("caveat"), TEXT("Play-In-Editor numbers are indicative only: they include the editor itself and any frame rate limit, and a device has another CPU and GPU. Profile a packaged build on the target device for the truth."));
		return AgenUnLink::Ok(Data);
	}
}
