// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "SDopeSheetOutliner.h"
#include "ITransportControl.h"
#include "MontageGraphEditorStyle.h"
#include "Framework/Commands/Commands.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SComboButton.h"


class FDopeSheetController;
class FDopeSheetTrackViewModel;


/** Dope sheet key bindings.  Registered once by the editor module, not per widget. */
class FDopeSheetCommands : public TCommands<FDopeSheetCommands>
{
public:
	FDopeSheetCommands()
		: TCommands<FDopeSheetCommands>(
			TEXT("MontageGraphDopeSheet"),
			NSLOCTEXT("Contexts", "MontageGraphDopeSheet", "Montage Graph Dope Sheet"),
			NAME_None, FMontageGraphEditorStyle::Get().GetStyleSetName()
		)
	{
	}

	virtual void RegisterCommands() override;

public:
	TSharedPtr<FUICommandInfo> TogglePlayback;
	TSharedPtr<FUICommandInfo> ResetView;

	TSharedPtr<FUICommandInfo> GoToStart;
	TSharedPtr<FUICommandInfo> GoToEnd;
	TSharedPtr<FUICommandInfo> StepFrameForward;
	TSharedPtr<FUICommandInfo> StepFrameBackward;
	
	TSharedPtr<FUICommandInfo> DeleteSelection;
	TSharedPtr<FUICommandInfo> KeySelection;
	TSharedPtr<FUICommandInfo> CopySelection;
	TSharedPtr<FUICommandInfo> PasteSelection;
};


class FDopeSheetFrameCellRenderer
{
	
public:
	FDopeSheetFrameCellRenderer();
	inline void Draw(FSlateWindowElementList&                OutDrawElements,
	            int32                                   LayerId,
	            const FGeometry&                        AllottedGeometry,
	            const TSharedPtr<FDopeSheetController>& Controller) const;
	
	void Update(const TSharedPtr<FDopeSheetController>& Controller, const FGeometry& Geometry);

private:
	const FSlateBrush* CellBrush;
	const FSlateBrush* CellBrush_Active;


	TArray<FVector2f> FrameGeometries;
	FLinearColor      LineColor;
};



class SDopeSheet : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDopeSheet)
	{
	}
	SLATE_END_ARGS()
	
	


	void           Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetController> InController);
	virtual int32  OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& MouseEvent) override;
	virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	void                             RebuildTracks();


protected:
	TSharedPtr<SVerticalBox> TrackVerticalBox;
	
private:
	TSharedPtr<FDopeSheetController> Controller;
	FDopeSheetFrameCellRenderer CellRenderer;

	
	const FSlateBrush* VoidBrush;
};


class SAnimDopeSheet : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAnimDopeSheet)
		{
		}
	SLATE_END_ARGS()


	void DeleteSelection();
	void KeySelection();

	void CopySelection();
	bool CanCopySelection() const;
	void PasteSelection();
	bool CanPasteSelection() const;

	void CreateDopeSheetCommands();

	void Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetController> InController);
	
	
	void OnOutlinerFilterTextChanged(const FText& Text);

	void RequestRefresh();
	
	void SetTracksSource( TArray<class UDopeSheetTrackBase*>& Array);

//////////////////////////////////////////////////////////////////
/// UI COMMANDS
//////////////////////////////////////////////////////////////////
	void TogglePlayback();
	
	void ResetView() const;
	

	void GoToStart();
	void GoToEnd();
	void StepFrame(int32 FrameDelta);

	/** Transport buttons: the same controller calls as the keyboard shortcuts. */
	FReply              OnTransportForwardPlay();
	FReply              OnTransportBackwardPlay();
	FReply              OnTransportForwardStep();
	FReply              OnTransportBackwardStep();
	FReply              OnTransportForwardEnd();
	FReply              OnTransportBackwardEnd();
	FReply              OnTransportToggleLooping();
	bool                IsTransportLooping() const;
	EPlaybackMode::Type GetTransportPlaybackMode() const;

protected:

	TSharedPtr<FUICommandList> DopeSheetActions;

	TSharedRef<SWidget> MakeCollectionsMenuContent();

	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	virtual bool   SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
//////////////////////////////////////////////////////////////////

	TSharedPtr<SDopeSheetOutliner> OutlinerWidget;
	TSharedPtr<SSearchBox>         OutlinerFilterBox;
	TSharedPtr<SComboButton>       CollectionsButton;
	TSharedPtr<SVerticalBox>       TrackVerticalBox;
	TSharedPtr<SDopeSheet>         DopeSheet;
	TSharedPtr<SScrollBox>         TimelineScrollBox;
	TSharedPtr<SWidget>            TransportControls;

	TSharedPtr<FDopeSheetController> Controller;

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

};


