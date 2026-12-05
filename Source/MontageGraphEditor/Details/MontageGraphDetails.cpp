// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageGraphDetails.h"

#include <Graph/EdNodes/MGEdNode_Montage.h>
#include "DetailBuilderTypes.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailGroup.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "PersonaTabs.h"
#include "DopeSheet/Tracks/DopeSheetTrackBase.h"
#include "Graph/MontageEdGraph.h"
#include "MontageGraph/Nodes/MGNode_Montage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/STextComboBox.h"
#include "Widgets/Text/STextBlock.h"
#include "PropertyEditorModule.h"
#include "IDetailsView.h"

#define LOCTEXT_NAMESPACE "FMontageGraphDetails"

void FMontageGraphDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);

	if (Objects.Num() == 0)
	{
		return;
	}

	// Node Config first: it is the node's gameplay tuning, and the tracks below it are long.  Touched
	// before anything else so the category exists with this priority even on a node that has no
	// tracks to draw.
	IDetailCategoryBuilder& ConfigCategory = DetailBuilder.EditCategory(
		FName("NodeConfig"),
		LOCTEXT("NodeConfigCategory", "Node Config"),
		ECategoryPriority::Variable);
	ConfigCategory.SetSortOrder(0);

	if (UMGEdNode_Montage* MontageEdNode = Cast<UMGEdNode_Montage>(Objects[0]))
	{
		// Segments in authored order, remembering which track each came from — the track supplies the
		// grouping and the colour, so a segment is never shown detached from its track.
		TArray<UDopeSheetTrackBase*>                              OrderedTracks;
		TMap<UDopeSheetTrackBase*, TArray<UDopeSheetTrackSegment*>> TrackToSections;

		auto CollectSectionsRecursive = [&](UDopeSheetTrackBase* Track, auto&& CollectRef) -> void {
			if (!Track)
			{
				return;
			}

			for (UDopeSheetTrackSegment* Section : Track->Segments)
			{
				if (Section)
				{
					if (!TrackToSections.Contains(Track))
					{
						OrderedTracks.Add(Track);
					}
					TrackToSections.FindOrAdd(Track).Add(Section);
				}
			}
			for (UDopeSheetTrackBase* SubTrack : Track->SubTracks)
			{
				CollectRef(SubTrack, CollectRef);
			}
		};

		for (UDopeSheetTrackBase* Track : MontageEdNode->MontageTracks)
		{
			CollectSectionsRecursive(Track, CollectSectionsRecursive);
		}

		// Create a collapsible section header
		IDetailCategoryBuilder& TracksCategory = DetailBuilder.EditCategory(
			FName("MontageTracks"),
			LOCTEXT("Montage Tracks", "Montage Tracks"),
			ECategoryPriority::Important);
		TracksCategory.SetSortOrder(1);

		TracksCategory.HeaderContent(
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.BorderBackgroundColor(FLinearColor(0.2f, 0.4f, 0.8f, 1.0f))
			.Padding(FMargin(0.0f, 8.0f))
			[
				SNew(STextBlock)
				.Margin(FMargin(16.0f, 0.0f))
				.Text(FText::FromString(MontageEdNode->MontageDisplayName))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 16))
				.ColorAndOpacity(FLinearColor::White)
				.Justification(ETextJustify::Left)
			]
		  , true);

		// One group per track, one collapsed subgroup per segment inside it.
		//
		// Tracks stay expanded so the node's shape is readable at a glance; segments start collapsed
		// because their properties are the bulk of the panel and you only ever edit one at a time.
		for (UDopeSheetTrackBase* Track : OrderedTracks)
		{
			const TArray<UDopeSheetTrackSegment*>& Sections = TrackToSections[Track];

			IDetailGroup& TrackGroup = TracksCategory.AddGroup(
				Track->GetFName(),
				Track->GetTrackName(),
				/*bForAdvanced=*/false,
				/*bStartExpanded=*/true);

			// Colour swatch ties the group back to the track's row in the dope sheet.
			TrackGroup.HeaderRow()
				.NameContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Fill)
					.Padding(0.0f, 0.0f, 6.0f, 0.0f)
					[
						SNew(SBox)
						.WidthOverride(4.0f)
						[
							SNew(SImage)
							.Image(FAppStyle::GetBrush("WhiteBrush"))
							.ColorAndOpacity(Track->GetTrackColor())
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(Track->GetTrackName())
						.Font(IDetailLayoutBuilder::GetDetailFontBold())
					]
				]
				.ValueContent()
				.HAlign(HAlign_Left)
				[
					SNew(STextBlock)
					.Text(FText::AsNumber(Sections.Num()))
					.ToolTipText(LOCTEXT("SegmentCount", "Number of segments on this track"))
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				];

			for (UDopeSheetTrackSegment* Section : Sections)
			{
				FString SectionName = Section->GetClass()->GetName();
				SectionName = SectionName.Replace(TEXT("MontageTrackSection_"), TEXT(""));

				IDetailGroup& SectionGroup = TrackGroup.AddGroup(
					Section->GetFName(),
					FText::FromString(SectionName),
					/*bInStartExpanded=*/false);

				SectionGroup.HeaderRow()
					.NameContent()
					[
						SNew(STextBlock)
						.Text(FText::FromString(SectionName))
						.ToolTipText(FText::FromString(Section->GetClass()->GetName()))
						.Font(IDetailLayoutBuilder::GetDetailFont())
					]
					.ValueContent()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Center)
					.MinDesiredWidth(22.0f)
					.MaxDesiredWidth(22.0f)
					[
						// SBox, not just an alignment: the value column hands its widget the full
						// column width, so an unconstrained SButton stretches across the whole row.
						SNew(SBox)
						.WidthOverride(22.0f)
						.HeightOverride(22.0f)
						[
							SNew(SButton)
							.ButtonStyle(FAppStyle::Get(), "SimpleButton")
							.ToolTipText(FText::Format(LOCTEXT("DeleteSegmentFmt", "Delete {0}"), FText::FromString(SectionName)))
							.ContentPadding(FMargin(2.0f))
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							.OnClicked_Lambda([Section, Track]() -> FReply {
								const FScopedTransaction Transaction(NSLOCTEXT("MontageNodeDetails", "RemoveMontageTrackSection_Transaction",
									"Remove MontageTrack Section"));

								// No MarkAsGarbage: the undo puts this segment back, and a garbage-flagged
								// object in Segments is a crash waiting for the next GC.
								Track->Modify();
								Track->Segments.Remove(Section);
								Track->NotifyTrackPropertiesChanged();

								return FReply::Handled();
							})
							[
								SNew(SImage)
								.Image(FAppStyle::GetBrush("Icons.Delete"))
								.ColorAndOpacity(FSlateColor::UseForeground())
							]
						]
					];

				// Properties render inline in the outer panel rather than inside a nested IDetailsView.
				// The nested views each carried their own scrollbar and a fixed 100px floor, which is
				// what made a node with several segments unreadable.
				TArray<UObject*> SectionObjects;
				SectionObjects.Add(Section);

				for (TFieldIterator<FProperty> PropertyIt(Section->GetClass()); PropertyIt; ++PropertyIt)
				{
					if (!PropertyIt->HasAnyPropertyFlags(CPF_Edit) || PropertyIt->HasAnyPropertyFlags(CPF_DisableEditOnInstance))
					{
						continue;
					}

					SectionGroup.AddExternalObjectProperty(
						SectionObjects, PropertyIt->GetFName(), EPropertyLocation::Default, FAddPropertyParams());
				}
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
