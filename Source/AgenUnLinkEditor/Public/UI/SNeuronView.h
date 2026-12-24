#pragma once

#include "CoreMinimal.h"
#include "Neuron/GraphLayout.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

class SEditableTextBox;

namespace AgenUnLink
{
	/** What the overview shows besides the nodes. */
	struct FNeuronShow
	{
		bool bReferences = true;
		bool bShared = true;
		bool bSystems = true;
		bool bLabels = true;
		bool bLevels = true;
	};

	/** Paints a scene of the project graph. Drag to move, wheel to zoom, click to highlight, double-click to focus. */
	class AGENUNLINKEDITOR_API SNeuronCanvas : public SLeafWidget
	{
	public:
		DECLARE_DELEGATE_OneParam(FOnFocusNode, const FString& /*Id*/);
		SLATE_BEGIN_ARGS(SNeuronCanvas) {}
			SLATE_EVENT(FOnFocusNode, OnFocusNode)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		/** bFit: show all of it; else the view stays where it is. The selected node stays selected. */
		void SetScene(FGraphScene InScene, bool bFit);
		const FGraphScene& Scene() const { return Shown; }
		const FGraphCamera& Camera() const { return View; }
		/** The node that is highlighted with its neighbours; INDEX_NONE when there is none. */
		int32 Highlighted() const;
		void Select(const FString& Id);
		void SetShow(const FNeuronShow& InShow);
		const FNeuronShow& Show() const { return Shows; }

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
			int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
		virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(320, 240); }
		virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
		virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
		virtual FReply OnMouseButtonDoubleClick(const FGeometry& Geometry, const FPointerEvent& Event) override;
		virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
		virtual void OnMouseLeave(const FPointerEvent& Event) override;
		virtual FReply OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) override;
		virtual FCursorReply OnCursorQuery(const FGeometry& Geometry, const FPointerEvent& Event) const override;
		virtual void Tick(const FGeometry& Geometry, double, float) override;

	private:
		void Repaint() { Invalidate(EInvalidateWidgetReason::Paint); }
		int32 NodeUnder(const FGeometry& Geometry, const FPointerEvent& Event) const;
		FText HoverText() const;

		FOnFocusNode OnFocusNode;
		FGraphScene Shown;
		FGraphCamera View;
		FNeuronShow Shows;
		bool bFitNext = false;	// the size of the page is known when it is painted
		FString SelectedId;
		int32 Hovered = INDEX_NONE;
		bool bPressed = false;
		bool bDragged = false;
	};

	/** The Neuron page: the project as a map of its classes, Blueprints, levels and assets. */
	class AGENUNLINKEDITOR_API SNeuronView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SNeuronView) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		virtual ~SNeuronView() override;

		/** Shows the node that Entity means with its neighbours; says why when there is not exactly one. */
		void FocusOn(const FString& Entity);
		void SetFocused(bool bInFocused);
		void SetDepth(int32 InDepth);
		void ShowKind(EGraphNodeKind Kind, bool bShow);
		const SNeuronCanvas& Canvas() const { return *Page; }
		/** The line under the buttons. */
		FString InfoText() const;

	private:
		void Refresh(bool bFit);
		TSharedRef<SWidget> MakeToolbar();
		TSharedRef<SWidget> MakeFolderMenu();
		TSharedRef<SWidget> MakeToggle(const FString& Text, const FString& Hint, bool FNeuronShow::* Field);

		TSharedPtr<SNeuronCanvas> Page;
		TSharedPtr<SEditableTextBox> Search;
		bool bFocused = false;
		FString CenterId;
		int32 Depth = 1;
		uint32 KindMask = GraphAllKinds;
		int32 Unnamed = 0;
		int64 ShownBuild = 0;
		FString Message;	// why the last search found nothing
		FDelegateHandle ChangedHandle;
	};
}
