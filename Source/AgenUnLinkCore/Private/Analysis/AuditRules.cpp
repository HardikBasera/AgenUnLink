#include "Analysis/AuditRules.h"

namespace AgenUnLink
{
	TConstArrayView<FRuleSpec> GetAuditRules()
	{
		static const FRuleSpec Rules[] = {
			{ TEXT("level.missing-mesh"), ERuleScope::Level, TEXT("geometry"), ERuleTest::Flag, EAuditSeverity::Warn, 0, 0, TEXT(""), TEXT(""),
				TEXT("Mesh components with no mesh"), TEXT("mesh component with no mesh assigned"),
				TEXT("Assign a mesh or remove the empty component.") },
			{ TEXT("mesh.high-poly"), ERuleScope::Level, TEXT("geometry"), ERuleTest::Classify, EAuditSeverity::Warn, 30000, 100000, TEXT(""), TEXT(""),
				TEXT("High-poly meshes (decimate / LOD)"), TEXT("{0} triangles ({1})"),
				TEXT("Decimate this mesh, give it LODs or enable Nanite \u2014 it exceeds a sensible mobile/VR per-object budget.") },
			{ TEXT("mesh.no-lod"), ERuleScope::Level, TEXT("geometry"), ERuleTest::Above, EAuditSeverity::Warn, 20000, 0, TEXT("set_mesh_lod_group"), TEXT("LargeProp"),
				TEXT("Generate LODs for heavy meshes"), TEXT("{0} triangles, one LOD, Nanite off"),
				TEXT("Assign a LOD group so the engine generates LODs for this mesh (at minimum it should simplify when small on screen).") },
			{ TEXT("mesh.movable"), ERuleScope::Level, TEXT("rendering"), ERuleTest::Flag, EAuditSeverity::Info, 0, 0, TEXT("set_mobility"), TEXT("static"),
				TEXT("Set non-moving meshes to Static"), TEXT("Movable static mesh with no physics simulation or movement component"),
				TEXT("If this actor never moves, set its mobility to Static so it can use baked lighting and cheaper draw paths.") },
			{ TEXT("light.movable"), ERuleScope::Level, TEXT("lighting"), ERuleTest::Flag, EAuditSeverity::Info, 0, 0, TEXT("set_light_mobility"), TEXT("static"),
				TEXT("Make movable lights Static"), TEXT("{0} light, Movable, shadows={1}"),
				TEXT("If this light never moves, set it to Static (or Stationary) and rebuild lighting.") },
			{ TEXT("render.capture-every-frame"), ERuleScope::Level, TEXT("rendering"), ERuleTest::Flag, EAuditSeverity::Warn, 0, 0, TEXT("set_capture_every_frame"), TEXT("false"),
				TEXT("Stop capturing every frame"), TEXT("{0} captures every frame"),
				TEXT("Capturing every frame re-renders the level; turn Capture Every Frame off unless the image must update continuously.") },
			{ TEXT("physics.complex-collision"), ERuleScope::Level, TEXT("physics"), ERuleTest::Above, EAuditSeverity::Warn, 10000, 0, TEXT(""), TEXT(""),
				TEXT("Heavy complex collision"), TEXT("complex-as-simple collision over a {0}-triangle mesh"),
				TEXT("Replace with simple collision primitives or a decimated collision mesh.") },
			{ TEXT("level.triangle-budget"), ERuleScope::Level, TEXT("geometry"), ERuleTest::Classify, EAuditSeverity::Warn, 500000, 1200000, TEXT(""), TEXT(""),
				TEXT("Level over triangle budget"), TEXT("{0} non-Nanite triangles in level"),
				TEXT("Reduce the level's total polycount: decimate heavy meshes, add LODs/culling, remove hidden geometry.") },
			{ TEXT("light.movable-count"), ERuleScope::Level, TEXT("lighting"), ERuleTest::Classify, EAuditSeverity::Warn, 3, 6, TEXT(""), TEXT(""),
				TEXT("Too many movable lights"), TEXT("{0} movable lights ({1} with shadows)"),
				TEXT("Use Static or Stationary lights and build lighting \u2014 movable lights are expensive in mobile forward rendering.") },
			{ TEXT("light.movable-shadows"), ERuleScope::Level, TEXT("lighting"), ERuleTest::Above, EAuditSeverity::Warn, 2, 0, TEXT(""), TEXT(""),
				TEXT("Too many shadowed movable lights"), TEXT("{0} movable lights cast shadows"),
				TEXT("Limit movable shadow casters to one key light; make the rest Static or turn their shadows off.") },
			{ TEXT("light.unbuilt"), ERuleScope::Level, TEXT("lighting"), ERuleTest::Flag, EAuditSeverity::Warn, 0, 0, TEXT(""), TEXT(""),
				TEXT("Lighting needs rebuild"), TEXT("lighting needs to be rebuilt; {0} static or stationary lights present"),
				TEXT("Build lighting (Build \u25B8 Build Lighting Only) so static and stationary lights use baked data.") },
			{ TEXT("render.translucent-overdraw"), ERuleScope::Level, TEXT("rendering"), ERuleTest::Above, EAuditSeverity::Warn, 20, 0, TEXT(""), TEXT(""),
				TEXT("Translucent overdraw"), TEXT("{0} translucent material slots in level"),
				TEXT("Translucent surfaces cause overdraw (costly on tiled mobile GPUs). Convert to opaque or masked where possible.") },
			{ TEXT("physics.simulating-count"), ERuleScope::Level, TEXT("physics"), ERuleTest::Above, EAuditSeverity::Warn, 50, 0, TEXT(""), TEXT(""),
				TEXT("Many simulating bodies"), TEXT("{0} simulating bodies"),
				TEXT("Many simulating bodies are CPU-heavy; let them sleep, pool them, or merge where possible.") },
			{ TEXT("settings.mobile-hdr"), ERuleScope::Level, TEXT("settings"), ERuleTest::Flag, EAuditSeverity::Warn, 0, 0, TEXT(""), TEXT(""),
				TEXT("Mobile HDR enabled"), TEXT("Mobile HDR enabled in the project settings"),
				TEXT("Mobile HDR is expensive on mobile/VR tiled GPUs; disable it unless the look requires it.") },
			{ TEXT("settings.dynamic-gi"), ERuleScope::Level, TEXT("settings"), ERuleTest::Flag, EAuditSeverity::Warn, 0, 0, TEXT(""), TEXT(""),
				TEXT("Dynamic global illumination (Lumen) enabled"), TEXT("dynamic global illumination enabled ({0})"),
				TEXT("Lumen is too heavy for mobile/VR; set the dynamic global illumination method to None and use baked lighting.") },
			{ TEXT("settings.virtual-shadow-maps"), ERuleScope::Level, TEXT("settings"), ERuleTest::Flag, EAuditSeverity::Info, 0, 0, TEXT(""), TEXT(""),
				TEXT("Virtual shadow maps enabled"), TEXT("virtual shadow maps enabled"),
				TEXT("Virtual shadow maps are a desktop feature; switch to regular shadow maps for mobile/VR targets.") },
			{ TEXT("settings.csm-cascades"), ERuleScope::Level, TEXT("settings"), ERuleTest::Above, EAuditSeverity::Info, 3, 0, TEXT(""), TEXT(""),
				TEXT("Many shadow cascades"), TEXT("{0} shadow cascades"),
				TEXT("1-2 cascades is the usual mobile budget.") },
			{ TEXT("tex.large"), ERuleScope::Asset, TEXT("assets"), ERuleTest::Classify, EAuditSeverity::Warn, 2048, 4096, TEXT("set_texture_max_size"), TEXT("1024"),
				TEXT("Reduce texture max size"), TEXT("max texture dimension {0}"),
				TEXT("Lower the maximum texture size \u2014 most mobile/VR surfaces don't need more than 1024-2048.") },
			{ TEXT("tex.uncompressed"), ERuleScope::Asset, TEXT("assets"), ERuleTest::Flag, EAuditSeverity::Warn, 0, 0, TEXT("set_texture_compression"), TEXT("compressed"),
				TEXT("Compress textures"), TEXT("compression disabled"),
				TEXT("Use compressed formats (ASTC on Android/Quest) \u2014 uncompressed textures blow up memory and bandwidth.") },
			{ TEXT("tex.npot"), ERuleScope::Asset, TEXT("assets"), ERuleTest::Flag, EAuditSeverity::Info, 0, 0, TEXT(""), TEXT(""),
				TEXT("Non-power-of-two textures"), TEXT("{0}x{1} (non-power-of-two)"),
				TEXT("Non-power-of-two textures can't use mipmaps or streaming; resize the source to power-of-two dimensions.") },
			{ TEXT("tex.no-mip-streaming"), ERuleScope::Asset, TEXT("assets"), ERuleTest::Flag, EAuditSeverity::Info, 0, 0, TEXT("set_texture_mip_streaming"), TEXT("true"),
				TEXT("Enable texture mip streaming"), TEXT("mipmaps enabled, Never Stream on"),
				TEXT("Enable mip streaming so only the mip levels in use stay in memory.") },
			{ TEXT("mesh.cpu-access"), ERuleScope::Asset, TEXT("assets"), ERuleTest::Flag, EAuditSeverity::Warn, 0, 0, TEXT("set_mesh_cpu_access"), TEXT("false"),
				TEXT("Disable mesh CPU access"), TEXT("Allow CPU Access enabled"),
				TEXT("Allow CPU Access keeps a CPU copy of the mesh (double memory); disable it unless code reads the vertices at runtime.") },
			{ TEXT("audio.force-inline"), ERuleScope::Asset, TEXT("assets"), ERuleTest::Above, EAuditSeverity::Warn, 1000000, 0, TEXT("set_audio_loading_behavior"), TEXT("retain_on_load"),
				TEXT("Audio: avoid Force Inline"), TEXT("Force Inline, source {0} KB"),
				TEXT("Long sounds should not be forced inline; use Retain on Load so the audio is streamed from disk.") },
		};
		return Rules;
	}

	const FRuleSpec* FindRule(const FString& Id)
	{
		return GetAuditRules().FindByPredicate([&Id](const FRuleSpec& Rule) { return FCString::Strcmp(Rule.Id, *Id) == 0; });
	}

	EAuditSeverity EvaluateRule(const FRuleSpec& Rule, int64 Value)
	{
		switch (Rule.Test)
		{
		case ERuleTest::Flag: return Value != 0 ? Rule.Severity : EAuditSeverity::None;
		case ERuleTest::Above: return Value > Rule.WarnThreshold ? Rule.Severity : EAuditSeverity::None;
		default: return Classify(Value, Rule.WarnThreshold, Rule.CriticalThreshold);
		}
	}

	bool IsPowerOfTwo(int32 N)
	{
		return N > 0 && (N & (N - 1)) == 0;
	}

	FString FormatThousands(int64 Value)
	{
		const FString Digits = FString::Printf(TEXT("%llu"), Value < 0 ? 0 - uint64(Value) : uint64(Value));
		FString Out = Value < 0 ? TEXT("-") : TEXT("");
		for (int32 At = 0; At < Digits.Len(); ++At)
		{
			if (At > 0 && (Digits.Len() - At) % 3 == 0)
			{
				Out += TEXT(",");
			}
			Out.AppendChar(Digits[At]);
		}
		return Out;
	}

	FString FormatRuleEvidence(const FRuleSpec& Rule, TConstArrayView<FString> Args)
	{
		FString Out;
		for (const TCHAR* At = Rule.EvidenceFormat; *At != 0;)
		{
			if (*At == TEXT('{'))
			{
				const TCHAR* End = At + 1;
				int64 Index = 0;
				while (*End >= TEXT('0') && *End <= TEXT('9'))
				{
					Index = FMath::Min<int64>(Index * 10 + (*End - TEXT('0')), int64(MAX_int32) + 1);
					++End;
				}
				if (End != At + 1 && *End == TEXT('}'))
				{
					Out += Index < Args.Num() ? Args[int32(Index)] : FString();
					At = End + 1;
					continue;
				}
			}
			Out.AppendChar(*At++);
		}
		return Out;
	}

	FAuditFinding MakeFinding(const FRuleSpec& Rule, EAuditSeverity Severity, const FString& Target, TConstArrayView<FString> EvidenceArgs)
	{
		FAuditFinding Out;
		Out.Id = Rule.Id;
		Out.Severity = AuditSeverityName(Severity);
		Out.Category = Rule.Category;
		Out.Target = Target;
		Out.Evidence = FormatRuleEvidence(Rule, EvidenceArgs);
		Out.Recommendation = Rule.Recommendation;
		Out.FixType = Rule.FixType;
		Out.FixValue = Rule.FixValue;
		return Out;
	}
}
