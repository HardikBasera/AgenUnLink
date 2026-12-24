#include "UI/SNeuronView.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Neuron/GraphStore.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "UI/UiFont.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SInvalidationPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace AgenUnLink
{
	namespace
	{
		FText NeuText(const FString& Text) { return FText::FromString(Text); }

		/** A colour as it looks on the screen. */
		FLinearColor NeuColor(double R, double G, double B, double A = 1.0)
		{
			FLinearColor Color = FLinearColor(FColor(FMath::RoundToInt32(R * 255), FMath::RoundToInt32(G * 255), FMath::RoundToInt32(B * 255)));
			Color.A = A;
			return Color;
		}
		FLinearColor NeuAlpha(FLinearColor Color, double A)
		{
			Color.A = A;
			return Color;
		}

		FLinearColor NeuNodeColor(EGraphNodeKind Kind)
		{
			switch (Kind)
			{
			case EGraphNodeKind::Class: return NeuColor(0.42, 0.66, 0.86);
			case EGraphNodeKind::Blueprint: return NeuColor(0.47, 0.78, 0.59);
			case EGraphNodeKind::Level: return NeuColor(0.82, 0.64, 0.41);
			default: return NeuColor(0.59, 0.62, 0.66);
			}
		}
		FLinearColor NeuEdgeColor(EGraphRelation Relation)
		{
			switch (Relation)
			{
			case EGraphRelation::Inherits: return NeuColor(0.59, 0.77, 0.96, 0.9);
			case EGraphRelation::Implements: return NeuColor(0.50, 0.86, 0.86, 0.85);
			case EGraphRelation::HasField: return NeuColor(0.82, 0.80, 0.55, 0.8);
			case EGraphRelation::Component: return NeuColor(0.55, 0.86, 0.65, 0.85);
			case EGraphRelation::AssetRef: return NeuColor(0.59, 0.63, 0.70, 0.7);
			default: return NeuColor(0.55, 0.71, 0.61, 0.6);
			}
		}
		FLinearColor NeuTint(const FGraphScene::FOwner& Owner)
		{
			static const FLinearColor Levels[] = { NeuColor(0.59, 0.55, 0.84), NeuColor(0.84, 0.64, 0.41), NeuColor(0.45, 0.70, 0.60), NeuColor(0.80, 0.50, 0.55), NeuColor(0.50, 0.62, 0.82) };
			return Owner.IsLevel() ? Levels[Owner.Tint % UE_ARRAY_COUNT(Levels)] : Owner.Tint == FGraphScene::FOwner::SharedTint ? NeuColor(0.43, 0.80, 0.84) : NeuColor(0.55, 0.58, 0.62);
		}
		const TCHAR* NeuKindText(EGraphNodeKind Kind)
		{
			static const TCHAR* const Texts[] = { TEXT("C++"), TEXT("Blueprint"), TEXT("Level"), TEXT("Asset") };
			return Texts[int32(Kind)];
		}

		FVector2D NeuShape(EGraphNodeKind Kind, double Radius)
		{
			return FVector2D(GraphNodeReach(Kind, Radius, FVector2D(1, 0)), GraphNodeReach(Kind, Radius, FVector2D(0, 1)));
		}

		/** Paints into one widget. Filled shapes of a layer are one draw call; their edge fades over a pixel. */
		class FNeuronPainter
		{
		public:
			FNeuronPainter(FSlateWindowElementList& InOut, const FGeometry& InGeometry, int32 InLayer)
				: Out(InOut), Geometry(InGeometry), Transform(InGeometry.GetAccumulatedRenderTransform()), Layer(InLayer),
				Pixel(1.0 / FMath::Max(InGeometry.Scale, 0.01f)) {}

			void Fill(const FVector2D& Center, const FVector2D& Radii, int32 Sides, double Turn, const FLinearColor& Color)
			{
				const FColor Inside = Color.ToFColor(true);
				const FColor Outside(Inside.R, Inside.G, Inside.B, 0);
				const int32 First = Vertices.Num();
				Add(Center, Inside);
				for (int32 At = 0; At < Sides; ++At)
				{
					const double Angle = Turn + UE_DOUBLE_TWO_PI * At / Sides;
					const FVector2D Way(FMath::Cos(Angle), FMath::Sin(Angle));
					Add(Center + Way * FVector2D::Max(Radii - FVector2D(Pixel * 0.5), FVector2D::ZeroVector), Inside);
					Add(Center + Way * (Radii + FVector2D(Pixel * 0.5)), Outside);
					const int32 Here = First + 1 + 2 * At;
					const int32 Next = First + 1 + 2 * ((At + 1) % Sides);
					Indices.Append({ SlateIndex(First), SlateIndex(Here), SlateIndex(Next), SlateIndex(Here), SlateIndex(Here + 1), SlateIndex(Next + 1), SlateIndex(Here), SlateIndex(Next + 1), SlateIndex(Next) });
				}
			}
			void Circle(const FVector2D& Center, double Radius, const FLinearColor& Color)
			{
				Fill(Center, FVector2D(Radius), FMath::Clamp(FMath::RoundToInt32(Radius * 1.2), 8, 64), 0.0, Color);
			}
			void Triangle(const FVector2D& A, const FVector2D& B, const FVector2D& C, const FLinearColor& Color)
			{
				const int32 First = Vertices.Num();
				for (const FVector2D& Point : { A, B, C })
				{
					Indices.Add(SlateIndex(Vertices.Num()));
					Add(Point, Color.ToFColor(true));
				}
			}
			void Ring(const FVector2D& Center, const FVector2D& Radii, const FLinearColor& Color, float Width)
			{
				const int32 Sides = FMath::Clamp(FMath::RoundToInt32(Radii.X * 1.2), 12, 72);
				TArray<FVector2f> Points;
				for (int32 At = 0; At <= Sides; ++At)
				{
					const double Angle = UE_DOUBLE_TWO_PI * At / Sides;
					Points.Add(FVector2f(Center + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radii));
				}
				Line(MoveTemp(Points), Color, Width);
			}
			void Line(TArray<FVector2f> Points, const FLinearColor& Color, float Width)
			{
				FSlateDrawElement::MakeLines(Out, Layer, Geometry.ToPaintGeometry(), MoveTemp(Points), ESlateDrawEffect::None, Color, true, Width);
			}
			void Dots(const FVector2D& A, const FVector2D& B, const FLinearColor& Color)
			{
				const int32 Count = FMath::Clamp(FMath::RoundToInt32(FVector2D::Distance(A, B) / 7.0), 1, 300);
				for (int32 At = 0; At <= Count; ++At)
				{
					Fill(FMath::Lerp(A, B, double(At) / Count), FVector2D(1.3), 8, 0.0, Color);
				}
			}
			void Text(const FVector2D& At, const FString& String, const FSlateFontInfo& Font, const FLinearColor& Color)
			{
				FSlateDrawElement::MakeText(Out, Layer, Geometry.ToPaintGeometry(FVector2f(Geometry.GetLocalSize()), FSlateLayoutTransform(FVector2f(At))), String, Font, ESlateDrawEffect::None, Color);
			}
			void Box(const FVector2D& At, const FVector2D& Size, const FLinearColor& Color)
			{
				FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(FVector2f(Size), FSlateLayoutTransform(FVector2f(At))), FAppStyle::GetBrush("WhiteBrush"), ESlateDrawEffect::None, Color);
			}
			/** What follows is painted over what was painted. */
			void NextLayer()
			{
				if (Indices.Num() > 0)
				{
					FSlateDrawElement::MakeCustomVerts(Out, Layer, FSlateApplication::Get().GetRenderer()->GetResourceHandle(*FAppStyle::GetBrush("WhiteBrush")), Vertices, Indices, nullptr, 0, 0);
					Vertices.Reset();
					Indices.Reset();
				}
				++Layer;
			}
			int32 LastLayer() const { return Layer; }

		private:
			void Add(const FVector2D& Point, const FColor& Color)
			{
				Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(Point), FVector2f(0.5f, 0.5f), Color));
			}

			FSlateWindowElementList& Out;
			const FGeometry& Geometry;
			FSlateRenderTransform Transform;
			int32 Layer;
			double Pixel;
			TArray<FSlateVertex> Vertices;
			TArray<SlateIndex> Indices;
		};

		void NeuFillNode(FNeuronPainter& Painter, const FGraphScene::FNode& Node, const FVector2D& At, double Radius, const FLinearColor& Color)
		{
			const bool bAsset = Node.Node.Kind == EGraphNodeKind::Asset;
			Painter.Fill(At, NeuShape(Node.Node.Kind, Radius), bAsset ? 6 : FMath::Clamp(FMath::RoundToInt32(Radius * 1.5), 10, 48), bAsset ? UE_DOUBLE_PI / 6.0 : 0.0, Color);
		}
	}

	void SNeuronCanvas::Construct(const FArguments& InArgs)
	{
		OnFocusNode = InArgs._OnFocusNode;
		SetClipping(EWidgetClipping::ClipToBounds);
		SetToolTipText(TAttribute<FText>::CreateSP(this, &SNeuronCanvas::HoverText));
	}

	void SNeuronCanvas::SetScene(FGraphScene InScene, bool bFit)
	{
		Shown = MoveTemp(InScene);
		Hovered = INDEX_NONE;
		bFitNext |= bFit;
		Repaint();
	}

	void SNeuronCanvas::SetShow(const FNeuronShow& InShow)
	{
		Shows = InShow;
		Repaint();
	}

	void SNeuronCanvas::Select(const FString& Id)
	{
		SelectedId = Id;
		Repaint();
	}

	int32 SNeuronCanvas::Highlighted() const
	{
		if (Hovered != INDEX_NONE)
		{
			return Hovered;
		}
		return Shown.Find(SelectedId);
	}

	void SNeuronCanvas::Tick(const FGeometry& Geometry, double, float)
	{
		if (bFitNext && Geometry.GetLocalSize().X > 1.0)
		{
			bFitNext = false;
			View.Fit(Shown, Geometry.GetLocalSize());
			Repaint();
		}
	}

	int32 SNeuronCanvas::NodeUnder(const FGeometry& Geometry, const FPointerEvent& Event) const
	{
		return GraphNodeAt(Shown, View, Geometry.GetLocalSize(), Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()));
	}

	FText SNeuronCanvas::HoverText() const
	{
		if (!Shown.Nodes.IsValidIndex(Hovered))
		{
			return FText::GetEmpty();
		}
		const FGraphNode& Node = Shown.Nodes[Hovered].Node;
		FString Text = FString::Printf(TEXT("%s (%s)"), *Node.Name, NeuKindText(Node.Kind));
		if (!Node.Path.IsEmpty())
		{
			Text += TEXT("\n") + Node.Path;
		}
		Text += Node.LevelIds.IsEmpty() ? TEXT("\nin no level") : TEXT("\nin ") + FString::JoinBy(TArray<FString>(Node.LevelIds.GetData(), FMath::Min(Node.LevelIds.Num(), 5)), TEXT(", "), [](const FString& Id) { return FPaths::GetBaseFilename(Id); });
		return NeuText(Text + (Node.LevelIds.Num() > 5 ? TEXT(", ...") : TEXT("")));
	}

	FReply SNeuronCanvas::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		if (Event.GetEffectingButton() != EKeys::LeftMouseButton && Event.GetEffectingButton() != EKeys::MiddleMouseButton)
		{
			return FReply::Unhandled();
		}
		bPressed = true;
		bDragged = false;
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}

	FReply SNeuronCanvas::OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		if (!bPressed)
		{
			return FReply::Unhandled();
		}
		bPressed = false;
		if (!bDragged && Event.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			const int32 At = NodeUnder(Geometry, Event);
			Select(At != INDEX_NONE ? Shown.Nodes[At].Node.Id : FString());
		}
		return FReply::Handled().ReleaseMouseCapture();
	}

	FReply SNeuronCanvas::OnMouseButtonDoubleClick(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		const int32 At = NodeUnder(Geometry, Event);
		if (At == INDEX_NONE || Event.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return OnMouseButtonDown(Geometry, Event);
		}
		const FString Id = Shown.Nodes[At].Node.Id;	// the scene is another one afterwards
		OnFocusNode.ExecuteIfBound(Id);
		return FReply::Handled();
	}

	FReply SNeuronCanvas::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		if (bPressed && HasMouseCapture())
		{
			const FVector2D Way = Event.GetCursorDelta() / Geometry.Scale;
			bDragged |= !Way.IsNearlyZero();
			View.Pan += Way;
			Repaint();
			return FReply::Handled();
		}
		const int32 At = NodeUnder(Geometry, Event);
		if (At != Hovered)
		{
			Hovered = At;
			Repaint();
		}
		return FReply::Unhandled();
	}

	void SNeuronCanvas::OnMouseLeave(const FPointerEvent& Event)
	{
		if (Hovered != INDEX_NONE)
		{
			Hovered = INDEX_NONE;
			Repaint();
		}
	}

	FReply SNeuronCanvas::OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		View.ZoomAt(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()), Event.GetWheelDelta(), Geometry.GetLocalSize());
		Repaint();
		return FReply::Handled();
	}

	FCursorReply SNeuronCanvas::OnCursorQuery(const FGeometry& Geometry, const FPointerEvent& Event) const
	{
		return FCursorReply::Cursor(bPressed && bDragged ? EMouseCursor::GrabHandClosed : Hovered != INDEX_NONE ? EMouseCursor::Hand : EMouseCursor::Default);
	}

	int32 SNeuronCanvas::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
	{
		const FVector2D Size = AllottedGeometry.GetLocalSize();
		const FVector2D Origin = View.Origin(Size);
		const double Zoom = View.Zoom;
		const FLinearColor Accent = NeuColor(0.478, 0.824, 0.92);
		const FSlateFontInfo Small = UiFont("Regular", 8);
		const FSlateFontInfo Bold = UiFont("Bold", 8);
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const auto TextSize = [&Measure](const FString& Text, const FSlateFontInfo& Font) { return FVector2D(Measure->Measure(Text, Font)); };
		const auto IsSeen = [&Size](const FVector2D& At, double Radius) { return At.X + Radius >= 0 && At.Y + Radius >= 0 && At.X - Radius <= Size.X && At.Y - Radius <= Size.Y; };
		const bool bOverview = Shown.CenterId.IsEmpty();
		FNeuronPainter Painter(OutDrawElements, AllottedGeometry, LayerId);

		Painter.Box(FVector2D::ZeroVector, Size, NeuColor(0.055, 0.067, 0.086));
		Painter.NextLayer();
		if (const double Step = 46.0 * Zoom; Step >= 16.0)
		{
			const FLinearColor Grid = NeuColor(0.47, 0.67, 0.63, 0.05);
			for (double X = FMath::Fmod(Origin.X, Step); X < Size.X; X += Step)
			{
				Painter.Box(FVector2D(X, 0), FVector2D(1, Size.Y), Grid);
			}
			for (double Y = FMath::Fmod(Origin.Y, Step); Y < Size.Y; Y += Step)
			{
				Painter.Box(FVector2D(0, Y), FVector2D(Size.X, 1), Grid);
			}
		}
		Painter.NextLayer();

		TArray<FVector2D> Places;
		for (const FGraphScene::FNode& Node : Shown.Nodes)
		{
			Places.Add(Origin + Node.At * Zoom);
		}
		const int32 Focus = Highlighted();
		const int32 Strong = Focus != INDEX_NONE ? Focus : Shown.Find(Shown.CenterId);	// whose edges stand out
		TSet<int32> Lit;
		if (Focus != INDEX_NONE)
		{
			Lit.Add(Focus);
			for (const FGraphScene::FEdge& Edge : Shown.Edges)
			{
				if (Edge.From == Focus || Edge.To == Focus)
				{
					Lit.Add(Edge.From == Focus ? Edge.To : Edge.From);
				}
			}
		}
		const auto IsDim = [&](int32 At) { return Focus != INDEX_NONE && !Lit.Contains(At); };

		if (bOverview)
		{
			for (const FGraphScene::FLink& Link : Shown.Links)
			{
				const FGraphScene::FOwner& A = Shown.Owners[Link.A];
				const FGraphScene::FOwner& B = Shown.Owners[Link.B];
				const FVector2D Way = (B.Center - A.Center).GetSafeNormal();
				if (Shows.bLevels && !Way.IsZero())
				{
					const FVector2D Start = Origin + (A.Center + Way * A.Radius) * Zoom;
					const FVector2D End = Origin + (B.Center - Way * B.Radius) * Zoom;
					Painter.Dots(Start, End, NeuAlpha(Accent, 0.25));
				}
			}
			for (const FGraphScene::FOwner& Owner : Shown.Owners)
			{
				const FVector2D At = Origin + Owner.Center * Zoom;
				if ((Shows.bLevels || !Owner.IsLevel()) && IsSeen(At, Owner.Radius * Zoom))
				{
					for (int32 Ring = 5; Ring >= 1; --Ring)
					{
						Painter.Circle(At, Owner.Radius * Zoom * Ring / 5.0, NeuAlpha(NeuTint(Owner), Owner.IsLevel() ? 0.030 : 0.022));
					}
					Painter.Ring(At, FVector2D(Owner.Radius * Zoom), NeuAlpha(NeuTint(Owner), 0.30), 1.3f);
				}
			}
			Painter.NextLayer();
			for (const FGraphScene::FSystem& System : Shown.Systems)
			{
				const FVector2D At = Origin + System.Center * Zoom;
				if (Shows.bSystems && IsSeen(At, System.Radius * Zoom))
				{
					Painter.Ring(At, FVector2D(System.Radius * Zoom), NeuColor(0.7, 0.75, 0.78, 0.18), 1.0f);
				}
			}
			for (int32 At = 0; At < Shown.Nodes.Num() && Shows.bShared && Shows.bLevels; ++At)
			{
				const FGraphScene::FNode& Node = Shown.Nodes[At];
				if (!Node.Node.IsShared() || IsDim(At))
				{
					continue;
				}
				for (const FGraphScene::FOwner& Owner : Shown.Owners)
				{
					const FVector2D Way = (Owner.Center - Node.At).GetSafeNormal();
					if (Owner.IsLevel() && !Way.IsZero() && Node.Node.LevelIds.Contains(Owner.Id))
					{
						Painter.Dots(Places[At] + Way * Node.Radius * Zoom, Origin + (Owner.Center - Way * Owner.Radius) * Zoom, NeuAlpha(NeuTint(Owner), 0.5));
					}
				}
			}
			Painter.NextLayer();
		}

		const auto IsEdgeShown = [&](const FGraphScene::FEdge& Edge, bool bLit)
		{
			const FVector2D Middle = (Places[Edge.From] + Places[Edge.To]) * 0.5;
			return (Edge.Relation != EGraphRelation::References || Shows.bReferences || !bOverview || bLit)
				&& IsSeen(Middle, FVector2D::Distance(Places[Edge.From], Places[Edge.To]) * 0.5 + 30.0);
		};
		for (const FGraphScene::FEdge& Edge : Shown.Edges)
		{
			const bool bLit = Edge.From == Strong || Edge.To == Strong;
			const FVector2D& A = Places[Edge.From];
			const FVector2D& B = Places[Edge.To];
			const double Length = FVector2D::Distance(A, B);
			if (Length < 1.0 || !IsEdgeShown(Edge, bLit))
			{
				continue;
			}
			FLinearColor Color = NeuEdgeColor(Edge.Relation);
			Color.A = bLit ? 0.96f : Focus == INDEX_NONE ? Color.A : Color.A * (bOverview ? 0.08f : 0.35f);
			const FVector2D Bend = GraphEdgeBend(A, B);
			const int32 Parts = FMath::Clamp(FMath::RoundToInt32(Length / 12.0), 2, 14);
			TArray<FVector2f> Points;
			for (int32 Part = 0; Part <= Parts; ++Part)
			{
				const double T = double(Part) / Parts;
				Points.Add(FVector2f(A * FMath::Square(1.0 - T) + Bend * (2.0 * T * (1.0 - T)) + B * FMath::Square(T)));
			}
			Painter.Line(MoveTemp(Points), Color, bLit ? 2.6f : Focus == INDEX_NONE ? 1.4f : 1.1f);
		}
		Painter.NextLayer();

		if (Strong != INDEX_NONE)
		{
			const FGraphScene::FNode& Node = Shown.Nodes[Strong];
			const FLinearColor Color = Node.bHub ? Accent : NeuNodeColor(Node.Node.Kind);
			Painter.Circle(Places[Strong], Node.Radius * Zoom * 2.7, NeuAlpha(Color, 0.05));
			Painter.Circle(Places[Strong], Node.Radius * Zoom * 1.9, NeuAlpha(Color, 0.10));
		}
		for (int32 At = 0; At < Shown.Nodes.Num(); ++At)
		{
			const FGraphScene::FNode& Node = Shown.Nodes[At];
			if (IsSeen(Places[At], Node.Radius * Zoom * 1.5))
			{
				NeuFillNode(Painter, Node, Places[At], Node.Radius * Zoom, NeuAlpha(NeuNodeColor(Node.Node.Kind), IsDim(At) ? 0.15 : 1.0));
			}
		}
		Painter.NextLayer();
		for (int32 At = 0; At < Shown.Nodes.Num(); ++At)
		{
			const FGraphScene::FNode& Node = Shown.Nodes[At];
			const double Radius = Node.Radius * Zoom;
			if (IsDim(At) || !IsSeen(Places[At], Radius + 12.0))
			{
				continue;
			}
			const auto Ring = [&](double Extra, const FLinearColor& Color, float Width) { Painter.Ring(Places[At], NeuShape(Node.Node.Kind, Radius + Extra), Color, Width); };
			if (Node.Node.bIsSystemMain)
			{
				Ring(2.5, FLinearColor(1, 1, 1, 0.45f), 1.5f);
			}
			if (Node.bHub)
			{
				Ring(4.5, NeuAlpha(Accent, 0.85), 1.5f);
			}
			if (Node.Node.IsShared())
			{
				Ring(6.0, FLinearColor(1, 1, 1, 0.92f), 2.0f);
				Ring(9.0, FLinearColor(1, 1, 1, 0.30f), 1.0f);
			}
			if (At == Hovered || Node.Node.Id == SelectedId || Node.Node.Id == Shown.CenterId)
			{
				Ring(Node.bHub ? 10.0 : 7.0, Accent, 1.6f);
			}
		}
		for (const FGraphScene::FEdge& Edge : Shown.Edges)
		{
			const bool bLit = Edge.From == Strong || Edge.To == Strong;
			if (!IsEdgeShown(Edge, bLit) || (Focus != INDEX_NONE && !bLit && bOverview))
			{
				continue;
			}
			const FGraphScene::FNode& Target = Shown.Nodes[Edge.To];
			const FVector2D& End = Places[Edge.To];
			const FVector2D Way = (End - GraphEdgeBend(Places[Edge.From], End)).GetSafeNormal();
			const FVector2D Tip = End - Way * (GraphNodeReach(Target.Node.Kind, Target.Radius * Zoom, Way) + 1.5);
			const double Length = FMath::Max(2.5, 8.0 * Zoom);
			const FVector2D Side = FVector2D(-Way.Y, Way.X) * Length * 0.5;
			Painter.Triangle(Tip, Tip - Way * Length + Side, Tip - Way * Length - Side, bLit ? NeuAlpha(NeuEdgeColor(Edge.Relation), 0.97) : NeuEdgeColor(Edge.Relation));
		}
		Painter.NextLayer();

		if (bOverview)
		{
			const auto Centered = [&](const FVector2D& At, const FString& Text, const FSlateFontInfo& Font, const FLinearColor& Color)
			{
				const FVector2D Room = TextSize(Text, Font);
				Painter.Text(At - FVector2D(Room.X * 0.5, Room.Y), Text, Font, Color);
			};
			for (const FGraphScene::FOwner& Owner : Shown.Owners)
			{
				if (Shows.bLevels || !Owner.IsLevel())
				{
					Centered(Origin + (Owner.Center - FVector2D(0, Owner.Radius)) * Zoom - FVector2D(0, 3), Owner.Label, Bold, FLinearColor::White);
				}
			}
			for (const FGraphScene::FSystem& System : Shown.Systems)
			{
				if (Shows.bSystems && System.Radius * Zoom > 28.0)
				{
					Centered(Origin + (System.Center - FVector2D(0, System.Radius)) * Zoom - FVector2D(0, 1), System.Name, Small, NeuColor(0.72, 0.76, 0.80));
				}
			}
			for (const FGraphScene::FLink& Link : Shown.Links)
			{
				const FGraphScene::FOwner& A = Shown.Owners[Link.A];
				const FGraphScene::FOwner& B = Shown.Owners[Link.B];
				const FVector2D Way = (B.Center - A.Center).GetSafeNormal();
				if (Shows.bLevels)
				{
					Centered(Origin + (A.Center + Way * A.Radius + B.Center - Way * B.Radius) * 0.5 * Zoom, FString::Printf(TEXT("%d shared"), Link.Count), Small, NeuColor(0.72, 0.76, 0.80));
				}
			}
		}

		TArray<FGraphLabel> Labels;
		TArray<int32> LabelNodes;
		for (int32 At = 0; At < Shown.Nodes.Num(); ++At)
		{
			const FGraphScene::FNode& Node = Shown.Nodes[At];
			if (!IsSeen(Places[At], Node.Radius * Zoom))
			{
				continue;
			}
			const bool bMarked = At == Hovered || Node.Node.Id == SelectedId || Node.Node.Id == Shown.CenterId;
			const bool bLabel = !IsDim(At) && (Shows.bLabels || !bOverview || bMarked || Node.bHub || Node.Node.IsShared() || Node.Node.bIsSystemMain || Zoom >= 1.25);
			FGraphLabel& Label = Labels.AddDefaulted_GetRef();
			LabelNodes.Add(At);
			Label.Center = Places[At];
			Label.Radius = Node.Radius * Zoom;
			Label.Size = bLabel ? TextSize(Node.Node.Name, Node.bHub || Node.Node.bIsSystemMain ? Bold : Small) : FVector2D::ZeroVector;
			Label.Priority = bMarked ? 4 : Node.Node.IsShared() ? 3 : Node.Node.bIsSystemMain ? 2 : Node.bHub ? 1 : 0;
		}
		const TArray<TOptional<FVector2D>> LabelPlaces = PlaceGraphLabels(Labels);
		for (int32 At = 0; At < Labels.Num(); ++At)
		{
			if (LabelPlaces[At].IsSet())
			{
				const FGraphScene::FNode& Node = Shown.Nodes[LabelNodes[At]];
				const bool bStrong = Node.bHub || Node.Node.bIsSystemMain;
				Painter.Text(LabelPlaces[At].GetValue(), Node.Node.Name, bStrong ? Bold : Small, bStrong ? FLinearColor::White : NeuColor(0.79, 0.82, 0.85));
			}
		}
		Painter.NextLayer();

		const FVector2D Legend(8.0, Size.Y - 92.0);
		const FLinearColor LegendText = NeuColor(0.79, 0.82, 0.85);
		Painter.Box(Legend, FVector2D(190, 84), FLinearColor(0, 0, 0, 0.6f));
		Painter.NextLayer();
		Painter.Text(Legend + FVector2D(6, 3), TEXT("level > system > main node > parts"), Small, LegendText);
		const EGraphNodeKind Kinds[] = { EGraphNodeKind::Class, EGraphNodeKind::Blueprint, EGraphNodeKind::Asset };
		for (int32 At = 0; At < 3; ++At)
		{
			FGraphScene::FNode Sample;
			Sample.Node.Kind = Kinds[At];
			NeuFillNode(Painter, Sample, Legend + FVector2D(14, 26 + 15 * At), 5.0, NeuNodeColor(Kinds[At]));
			Painter.Text(Legend + FVector2D(28, 19 + 15 * At), NeuKindText(Kinds[At]), Small, LegendText);
		}
		Painter.Ring(Legend + FVector2D(14, 71), FVector2D(5.0), FLinearColor::White, 1.5f);
		Painter.Text(Legend + FVector2D(28, 64), TEXT("used by several levels"), Small, LegendText);
		Painter.NextLayer();
		return Painter.LastLayer();
	}

	void SNeuronView::Construct(const FArguments& InArgs)
	{
		const auto HasGraph = [] { return FGraphStore::Get().Graph() != nullptr; };
		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)[MakeToolbar()]
			+ SVerticalBox::Slot().AutoHeight().Padding(4, 0, 4, 4)
			[
				SNew(STextBlock).TextStyle(&UiTextStyle("SmallText")).ColorAndOpacity(FSlateColor::UseSubduedForeground()).AutoWrapText(true)
				.Text_Lambda([this] { return NeuText(InfoText()); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(4, 0, 4, 4)
			[
				SNew(SProgressBar).Percent_Lambda([] { return TOptional<float>(FGraphStore::Get().Fraction()); })
				.Visibility_Lambda([] { return FGraphStore::Get().IsBuilding() ? EVisibility::Visible : EVisibility::Collapsed; })
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					// The page is painted again only when it changes: a large project has thousands of lines.
					SNew(SInvalidationPanel).Visibility_Lambda([HasGraph] { return HasGraph() ? EVisibility::Visible : EVisibility::Collapsed; })
					[
						SAssignNew(Page, SNeuronCanvas).OnFocusNode_Lambda([this](const FString& Id) { FocusOn(Id); })
					]
				]
				+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					SNew(SVerticalBox).Visibility_Lambda([HasGraph] { return HasGraph() || FGraphStore::Get().IsBuilding() ? EVisibility::Collapsed : EVisibility::Visible; })
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(8)
					[
						SNew(STextBlock).AutoWrapText(true).Justification(ETextJustify::Center)
						.Text(NeuText(TEXT("There is no map of this project yet. It shows the classes, Blueprints, levels and assets, and how they are wired.")))
					]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
					[
						SNew(SButton).Text(NeuText(TEXT("Build the map"))).OnClicked_Lambda([] { FGraphStore::Get().RequestRebuild(); return FReply::Handled(); })
					]
				]
			]
		];
		ChangedHandle = FGraphStore::Get().OnChanged.AddLambda([this]
		{
			const FProjectGraph* const Graph = FGraphStore::Get().Graph();
			Refresh(Graph != nullptr && ShownBuild == 0);
		});
		Refresh(true);
	}

	SNeuronView::~SNeuronView()
	{
		FGraphStore::Get().OnChanged.Remove(ChangedHandle);
	}

	void SNeuronView::Refresh(bool bFit)
	{
		const FProjectGraph* const Graph = FGraphStore::Get().Graph();
		Unnamed = 0;
		ShownBuild = Graph != nullptr ? Graph->BuiltAtUnixMs : 0;
		if (Graph == nullptr)
		{
			Page->SetScene(FGraphScene(), true);
			return;
		}
		for (int32 At = 0; At < Graph->SystemNum(); ++At)
		{
			Unnamed += GraphNeedsName(Graph->SystemAt(At), FGraphStore::Get().Names()) ? 1 : 0;
		}
		const bool bHasCenter = bFocused && Graph->FindNode(CenterId) != nullptr;
		Page->SetScene(bHasCenter ? GraphFocusedScene(*Graph, CenterId, Depth, KindMask) : GraphOverviewScene(*Graph, KindMask), bFit);
	}

	void SNeuronView::FocusOn(const FString& Entity)
	{
		Message.Reset();
		const FProjectGraph* const Graph = FGraphStore::Get().Graph();
		if (Graph == nullptr || Entity.TrimStartAndEnd().IsEmpty())
		{
			return;
		}
		const TArray<const FGraphNode*> Found = GraphCandidates(*Graph, Entity, 6);
		if (Found.Num() != 1)
		{
			Message = Found.IsEmpty() ? FString::Printf(TEXT("Nothing is called '%s'"), *Entity)
				: FString::Printf(TEXT("'%s' fits several: "), *Entity) + FString::JoinBy(Found, TEXT(", "), [](const FGraphNode* Node) { return Node->Name; }) + (Found.Num() == 6 ? TEXT(", ...") : TEXT(""));
			return;
		}
		CenterId = Found[0]->Id;
		bFocused = true;
		Page->Select(FString());
		Refresh(true);
	}

	void SNeuronView::SetFocused(bool bInFocused)
	{
		if (bFocused != bInFocused)
		{
			bFocused = bInFocused;
			Message.Reset();
			Refresh(true);
		}
	}

	void SNeuronView::SetDepth(int32 InDepth)
	{
		Depth = FMath::Clamp(InDepth, 1, 4);
		Refresh(true);
	}

	void SNeuronView::ShowKind(EGraphNodeKind Kind, bool bShow)
	{
		KindMask = bShow ? KindMask | GraphKindBit(Kind) : KindMask & ~GraphKindBit(Kind);
		if (Kind == EGraphNodeKind::Level)
		{
			FNeuronShow Shows = Page->Show();
			Shows.bLevels = bShow;
			Page->SetShow(Shows);
		}
		Refresh(false);
	}

	FString SNeuronView::InfoText() const
	{
		FGraphStore& Store = FGraphStore::Get();
		const FProjectGraph* const Graph = Store.Graph();
		TArray<FString> Parts;
		if (Store.IsBuilding())
		{
			Parts.Add(FString(Store.Stage()) + TEXT("..."));
		}
		else if (Graph == nullptr)
		{
			Parts.Add(TEXT("No map yet"));
		}
		if (Graph != nullptr)
		{
			const FGraphScene& Scene = Page->Scene();
			Parts.Add(FString::Printf(TEXT("%d nodes, %d edges, %d systems"), Graph->NodeNum(), Graph->EdgeNum(), Graph->SystemNum()));
			Parts.Add(FString::Printf(TEXT("showing %d%s"), Scene.Nodes.Num(), Scene.bTruncated ? TEXT(" (there are more)") : TEXT("")));
			if (Unnamed > 0)
			{
				Parts.Add(FString::Printf(TEXT("%d systems without a name (ask your AI to name them)"), Unnamed));
			}
			if (Store.IsStale() && !Store.IsBuilding())
			{
				Parts.Add(TEXT("the project changed since: Rebuild"));
			}
			if (bFocused && Scene.CenterId.IsEmpty() && Message.IsEmpty())
			{
				Parts.Add(TEXT("double-click a node, or type a name and press Enter"));
			}
		}
		if (!Message.IsEmpty())
		{
			Parts.Add(Message);
		}
		return FString::Join(Parts, TEXT("  |  "));
	}

	TSharedRef<SWidget> SNeuronView::MakeToggle(const FString& Text, const FString& Hint, bool FNeuronShow::* Field)
	{
		return SNew(SCheckBox).Style(FAppStyle::Get(), "ToggleButtonCheckbox").ToolTipText(NeuText(Hint))
			.IsChecked_Lambda([this, Field] { return Page->Show().*Field ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, Field](ECheckBoxState State)
			{
				FNeuronShow Shows = Page->Show();
				Shows.*Field = State == ECheckBoxState::Checked;
				Page->SetShow(Shows);
			})
			[
				SNew(SBox).Padding(FMargin(6, 2))[SNew(STextBlock).Text(NeuText(Text))]
			];
	}

	TSharedRef<SWidget> SNeuronView::MakeToolbar()
	{
		const auto InMode = [this](bool bWanted) { return TAttribute<EVisibility>::CreateLambda([this, bWanted] { return bFocused == bWanted ? EVisibility::Visible : EVisibility::Collapsed; }); };
		const auto StepButton = [this](const TCHAR* Text, int32 Step)
		{
			return SNew(SButton).Text(NeuText(Text)).IsEnabled_Lambda([this, Step] { return Depth + Step >= 1 && Depth + Step <= 4; })
				.OnClicked_Lambda([this, Step] { SetDepth(Depth + Step); return FReply::Handled(); });
		};
		const TSharedRef<SHorizontalBox> Kinds = SNew(SHorizontalBox);
		for (const EGraphNodeKind Kind : { EGraphNodeKind::Class, EGraphNodeKind::Blueprint, EGraphNodeKind::Level, EGraphNodeKind::Asset })
		{
			Kinds->AddSlot().AutoWidth().Padding(0, 0, 2, 0)
			[
				SNew(SCheckBox).Style(FAppStyle::Get(), "ToggleButtonCheckbox").ToolTipText(NeuText(FString::Printf(TEXT("Show or hide: %s"), NeuKindText(Kind))))
				.IsChecked_Lambda([this, Kind] { return (KindMask & GraphKindBit(Kind)) != 0 ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this, Kind](ECheckBoxState State) { ShowKind(Kind, State == ECheckBoxState::Checked); })
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 2, 0, 2)
					[
						SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(0, 0, 0, 0.8f)).Padding(1.0f)
						[
							SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).BorderBackgroundColor(NeuNodeColor(Kind)).Padding(FMargin(5, 5))[SNullWidget::NullWidget]
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(5, 2, 6, 2)[SNew(STextBlock).Text(NeuText(NeuKindText(Kind)))]
				]
			];
		}
		const FMargin Gap(0, 0, 4, 2);
		return SNew(SWrapBox).UseAllottedSize(true)
			+ SWrapBox::Slot().Padding(Gap)
			[
				SNew(SComboButton).ToolTipText(NeuText(TEXT("Limit the map to some folders of the project."))).OnGetMenuContent_Lambda([this] { return MakeFolderMenu(); })
				.ButtonContent()[SNew(STextBlock).Text_Lambda([] { return NeuText(FGraphStore::Get().Folders().IsEmpty() ? TEXT("All folders") : FString::Printf(TEXT("%d folders"), FGraphStore::Get().Folders().Num())); })]
			]
			+ SWrapBox::Slot().Padding(Gap)
			[
				SNew(SSegmentedControl<bool>).Value_Lambda([this] { return bFocused; }).OnValueChanged_Lambda([this](bool bValue) { SetFocused(bValue); })
				+ SSegmentedControl<bool>::Slot(false).Text(NeuText(TEXT("Overview")))
				+ SSegmentedControl<bool>::Slot(true).Text(NeuText(TEXT("Focused")))
			]
			+ SWrapBox::Slot().Padding(Gap)
			[
				SNew(SHorizontalBox).Visibility(InMode(true))
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 2, 0)
				[
					SNew(SBox).WidthOverride(170.0f)
					[
						SAssignNew(Search, SEditableTextBox).HintText(NeuText(TEXT("Name or path"))).SelectAllTextWhenFocused(true)
						.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type How) { if (How == ETextCommit::OnEnter) { FocusOn(Text.ToString()); } })
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)[SNew(SButton).Text(NeuText(TEXT("Focus"))).OnClicked_Lambda([this] { FocusOn(Search->GetText().ToString()); return FReply::Handled(); })]
				+ SHorizontalBox::Slot().AutoWidth()[StepButton(TEXT("-"), -1)]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)[SNew(STextBlock).ToolTipText(NeuText(TEXT("How many steps away from the node in the middle."))).Text_Lambda([this] { return NeuText(FString::Printf(TEXT("Depth %d"), Depth)); })]
				+ SHorizontalBox::Slot().AutoWidth()[StepButton(TEXT("+"), 1)]
			]
			+ SWrapBox::Slot().Padding(Gap)
			[
				SNew(SHorizontalBox).Visibility(InMode(false))
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 2, 0)[MakeToggle(TEXT("Uses"), TEXT("Lines for code, Blueprints and levels that use a C++ class. When off, they show for the node under the mouse only."), &FNeuronShow::bReferences)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 2, 0)[MakeToggle(TEXT("Shared"), TEXT("Dotted lines from what several levels use to these levels."), &FNeuronShow::bShared)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 2, 0)[MakeToggle(TEXT("Systems"), TEXT("Rings and names of the systems."), &FNeuronShow::bSystems)]
				+ SHorizontalBox::Slot().AutoWidth()[MakeToggle(TEXT("Labels"), TEXT("Names of all nodes. When off, only those of important ones."), &FNeuronShow::bLabels)]
			]
			+ SWrapBox::Slot().Padding(Gap)[Kinds]
			+ SWrapBox::Slot().Padding(Gap)
			[
				SNew(SButton).Text(NeuText(TEXT("Rebuild"))).ToolTipText(NeuText(TEXT("Reads the project again, as it is saved on disk. You can go on working.")))
				.IsEnabled_Lambda([] { return !FGraphStore::Get().IsBuilding(); })
				.OnClicked_Lambda([] { FGraphStore::Get().RequestRebuild(); return FReply::Handled(); })
			];
	}

	TSharedRef<SWidget> SNeuronView::MakeFolderMenu()
	{
		TArray<FString> Folders;
		IAssetRegistry::GetChecked().GetSubPaths(TEXT("/Game"), Folders, false);
		Folders.RemoveAll([](const FString& Folder) { return Folder.Contains(TEXT("/__External")); });
		Folders.Sort();
		const TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
		const auto AddRow = [&List](const FString& Text, TFunction<bool()> IsOn, TFunction<void()> Click)
		{
			List->AddSlot().AutoHeight().Padding(6, 2)
			[
				SNew(SCheckBox).IsChecked_Lambda([IsOn] { return IsOn() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([Click](ECheckBoxState) { Click(); })[SNew(STextBlock).Text(NeuText(Text))]
			];
		};
		AddRow(TEXT("All folders"), [] { return FGraphStore::Get().Folders().IsEmpty(); }, [] { FGraphStore::Get().SetFolders({}); });
		for (const FString& Folder : Folders)
		{
			AddRow(Folder.RightChop(6), [Folder] { const TArray<FString>& Chosen = FGraphStore::Get().Folders(); return Chosen.IsEmpty() || Chosen.Contains(Folder); }, [Folder, Folders]
			{
				TArray<FString> Chosen = FGraphStore::Get().Folders();
				if (Chosen.IsEmpty())
				{
					Chosen = Folders;	// all of them, without this one
				}
				if (Chosen.Remove(Folder) == 0)
				{
					Chosen.Add(Folder);
				}
				Chosen.Sort();
				FGraphStore::Get().SetFolders(Chosen == Folders ? TArray<FString>() : Chosen);
			});
		}
		return SNew(SBox).MinDesiredWidth(200.0f).MaxDesiredHeight(360.0f)[SNew(SScrollBox) + SScrollBox::Slot()[List]];
	}
}
