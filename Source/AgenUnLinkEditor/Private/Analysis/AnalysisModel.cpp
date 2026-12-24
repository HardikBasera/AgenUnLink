#include "Analysis/AnalysisModel.h"
#include "Analysis/Auditors.h"
#include "Analysis/AuditRules.h"
#include "Analysis/FixApplier.h"
#include "Analysis/FixTypes.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"

namespace AgenUnLink
{
	FAnalysisModel& FAnalysisModel::Get()
	{
		static FAnalysisModel Instance;
		return Instance;
	}

	FString FAnalysisModel::KeyOf(const FAuditFinding& Finding)
	{
		return Finding.Id + TEXT("|") + Finding.Target + TEXT("|") + Finding.FixType;
	}

	void FAnalysisModel::Analyze(UWorld& World)
	{
		LevelPackage = World.GetOutermost()->GetFName();
		Level = AuditLevel(World, LevelStats);
		Assets = AuditLevelAssets(World, AssetStats);
		SortFindings(Level);
		SortFindings(Assets);
		Unticked.Reset();
		Errors.Reset();
		bLevelDirty = false;
		NumFixed = NumFailed = 0;
		RanAt = FDateTime::Now();
		OnChanged.Broadcast();
	}

	bool FAnalysisModel::Apply(UWorld& World, const FString& LogDir)
	{
		// The same names may stand for other actors there.
		if (World.GetOutermost()->GetFName() != LevelPackage)
		{
			return false;
		}
		TArray<FFixRequest> Fixes;
		TArray<FString> Keys;
		for (const TArray<FAuditFinding>* List : { &Level, &Assets })
		{
			for (const FAuditFinding& Finding : *List)
			{
				if (IsTicked(Finding))
				{
					Fixes.Add({ Finding.FixType, Finding.Target, Finding.FixValue });
					Keys.Add(KeyOf(Finding));
				}
			}
		}
		if (Fixes.IsEmpty())
		{
			return true;
		}
		bool bDirty = false;
		const TArray<FFixResult> Results = ApplyFixes(World, Fixes, TEXT("tab"), LogDir, bDirty);
		bLevelDirty |= bDirty;
		NumFixed = NumFailed = 0;
		TSet<FString> Fixed;
		for (int32 Index = 0; Index < Results.Num(); ++Index)
		{
			if (Results[Index].bOk)
			{
				++NumFixed;
				Fixed.Add(Keys[Index]);
				Errors.Remove(Keys[Index]);
			}
			else
			{
				++NumFailed;
				Errors.Add(Keys[Index], Results[Index].Text);
			}
		}
		const auto IsFixed = [&Fixed](const FAuditFinding& Finding) { return Fixed.Contains(KeyOf(Finding)); };
		Level.RemoveAll(IsFixed);
		Assets.RemoveAll(IsFixed);
		OnChanged.Broadcast();
		return true;
	}

	void FAnalysisModel::SetTicked(const FAuditFinding& Finding, bool bTicked)
	{
		if (bTicked)
		{
			Unticked.Remove(KeyOf(Finding));
		}
		else if (Finding.IsAutoFixable())
		{
			Unticked.Add(KeyOf(Finding));
		}
	}

	void FAnalysisModel::SetAllTicked(bool bTicked)
	{
		for (const TArray<FAuditFinding>* List : { &Level, &Assets })
		{
			for (const FAuditFinding& Finding : *List)
			{
				SetTicked(Finding, bTicked);
			}
		}
	}

	int32 FAnalysisModel::NumTicked(bool bOnlyPermanent) const
	{
		int32 Out = 0;
		for (const TArray<FAuditFinding>* List : { &Level, &Assets })
		{
			for (const FAuditFinding& Finding : *List)
			{
				Out += IsTicked(Finding) && (!bOnlyPermanent || IsPermanentFix(Finding.FixType)) ? 1 : 0;
			}
		}
		return Out;
	}

	FString FAnalysisModel::StatsText() const
	{
		if (!LevelStats.IsValid() || !AssetStats.IsValid())
		{
			return FString();
		}
		const auto Number = [](const TSharedPtr<FJsonObject>& Stats, const TCHAR* Key) { double Value = 0.0; Stats->TryGetNumberField(Key, Value); return FormatThousands(int64(Value)); };
		const FString Dot = TEXT(" \u00B7 ");
		FString Out = Number(LevelStats, TEXT("levelTriangles")) + TEXT(" triangles") + Dot + Number(LevelStats, TEXT("meshComponents")) + TEXT(" meshes (") + Number(LevelStats, TEXT("staticMeshComponents"))
			+ TEXT(" not movable)") + Dot + Number(LevelStats, TEXT("movableLights")) + TEXT(" movable lights") + Dot;
		return Out + (AssetStats->HasField(TEXT("note")) ? FString(TEXT("assets: save the level first"))
			: Number(AssetStats, TEXT("texturesAudited")) + TEXT(" textures, ") + Number(AssetStats, TEXT("meshesAudited")) + TEXT(" static meshes, ") + Number(AssetStats, TEXT("soundsAudited")) + TEXT(" sounds"));
	}
}
