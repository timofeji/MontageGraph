// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Tracks/DopeSheetTrackViewModel.h"
#include "Widgets/SCompoundWidget.h"

class FDopeSheetTrackViewModel;
class SDopeSheetTrackSection;

class SDopeSheetTrackSection_SizeHandle ;

UENUM()
enum class EDopeSheetTrackSectionHandleType : uint8
{
	/** Setup Event */
	Start,

	/** Update Event */
	End,

	/** None - invalid */
	None UMETA(Hidden),
};



class MONTAGEGRAPHEDITOR_API SDopeSheetTrackSection_SizeHandle : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDopeSheetTrackSection_SizeHandle)
		{
		}

	SLATE_END_ARGS()


	virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;

	virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	virtual void Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetSectionViewModel> InSectionModel, EDopeSheetTrackSectionHandleType InType);
		

	bool                                   bIsDragged = false;

private:
	TSharedPtr<FDopeSheetSectionViewModel> SectionModel;
	const FSlateBrush*                     ResizeHandleBrush         = nullptr;
	const FSlateBrush*                     ResizeHandleBrush_Hovered = nullptr;
	EDopeSheetTrackSectionHandleType       HandleType                = EDopeSheetTrackSectionHandleType::None;
	bool                                   bIsHovered = false;
};


struct FDopeSheetSectionDragDrop_Resize : public FDragDropOperation
{
	DRAG_DROP_OPERATOR_TYPE(FDopeSheetSectionDragDrop , FDragDropOperation);
	
	virtual void Construct() override;

	virtual void OnDrop( bool bDropWasHandled, const FPointerEvent& MouseEvent ) override;

	virtual void OnDragged( const class FDragDropEvent& DragDropEvent ) override;

	static TSharedRef<FDopeSheetSectionDragDrop_Resize> New(
		TSharedPtr<SDopeSheetTrackSection_SizeHandle> SectionWidget,
		TSharedPtr<FDopeSheetSectionViewModel>&       InSectionModel,
		const FVector2D&                              CursorPosition,
		const EDopeSheetTrackSectionHandleType        HandleType);
		

	/** Gets the widget that will serve as the decorator unless overridden. If you do not override, you will have no decorator */
	virtual TSharedPtr<SWidget> GetDefaultDecorator() const override;

	friend class SDopeSheetTrack;
	friend class SDopeSheetSection;

protected:
	TWeakPtr<SDopeSheetTrackSection_SizeHandle >     HandleWidget;
	TWeakPtr<FDopeSheetSectionViewModel> SectionModel;
	FVector2D                            StartingScreenPos = FVector2D::ZeroVector;
	EDopeSheetTrackSectionHandleType     HandleType        = EDopeSheetTrackSectionHandleType::None;


	FString DecoratorString;

	double     InitialTime = 0.0;

};

/**
 * 
 */
class MONTAGEGRAPHEDITOR_API SDopeSheetTrackSection : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDopeSheetTrackSection)
		{
		}

	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetTrackViewModel> TrackModel, int SegmentIndex);


	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

protected:
	bool bIsHovered = false;
	TSharedPtr<FDopeSheetSectionViewModel>  SectionModel;

private:
	FLinearColor SequenceSectionColor = FLinearColor::White;

	const FSlateBrush* SectionBodyBrush            = nullptr;
	const FSlateBrush* SectionBodyBrush_Hovered    = nullptr;
	const FSlateBrush* SectionBorderBrush          = nullptr;
	const FSlateBrush* SectionBorderBrush_Selected = nullptr;
	
};
