// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "Tracks/MontageTrack_Sections.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimMontage.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "Graph/MontageEdGraph.h"
#include "Misc/AutomationTest.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/Nodes/MGNode_Montage.h"

namespace
{
	/** "Default@0.00>T3 T3@1.25>None": each section, where it starts, and what plays after it. */
	FString DescribeChain(TConstArrayView<FCompositeSection> Sections)
	{
		TArray<FString> Parts;
		for (const FCompositeSection& Section : Sections)
		{
			Parts.Add(FString::Printf(TEXT("%s@%.2f>%s"), *Section.SectionName.ToString(), Section.GetTime(),
				*Section.NextSectionName.ToString()));
		}
		return FString::Join(Parts, TEXT(" "));
	}

	/** The first section that ends its montage early: a None link on a section with another after it in time. */
	int32 FindEarlyEnd(TConstArrayView<FCompositeSection> Sections)
	{
		float LastTime = 0.f;
		for (const FCompositeSection& Section : Sections)
		{
			LastTime = FMath::Max(LastTime, Section.GetTime());
		}
		for (int32 Index = 0; Index < Sections.Num(); ++Index)
		{
			if (Sections[Index].NextSectionName.IsNone() && Sections[Index].GetTime() < LastTime)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	/** The sections track among Tracks or under them: the sequences track carries it as a sub-track. */
	const UMontageTrack_Sections* FindSectionsTrack(TConstArrayView<UDopeSheetTrackBase*> Tracks)
	{
		for (const UDopeSheetTrackBase* Track : Tracks)
		{
			if (const UMontageTrack_Sections* Sections = Cast<UMontageTrack_Sections>(Track))
			{
				return Sections;
			}
			if (const UMontageTrack_Sections* Sections = Track ? FindSectionsTrack(Track->SubTracks) : nullptr)
			{
				return Sections;
			}
		}
		return nullptr;
	}

	bool SameSections(TConstArrayView<FCompositeSection> A, TConstArrayView<FCompositeSection> B)
	{
		if (A.Num() != B.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < A.Num(); ++Index)
		{
			if (A[Index].SectionName != B[Index].SectionName || A[Index].NextSectionName != B[Index].NextSectionName
				|| !FMath::IsNearlyEqual(A[Index].GetTime(), B[Index].GetTime(), 1e-4f))
			{
				return false;
			}
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMontageGraphSectionsChainTest, "MontageGraph.Sections.Chain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMontageGraphSectionsChainTest::RunTest(const FString& Parameters)
{
	using MontageGraphSections::FMarker;
	const auto Chain = [](TConstArrayView<FMarker> Markers)
	{
		TArray<FCompositeSection> Sections;
		MontageGraphSections::BuildSections(Markers, Sections);
		return DescribeChain(Sections);
	};

	// A recovery marker after the swing: Default falls through to it, and the montage ends after it.
	TestEqual(TEXT("an unlinked marker"), Chain({ { TEXT("T3"), 1.25f, NAME_None } }), FString(TEXT("Default@0.00>T3 T3@1.25>None")));

	// Authored out of time order: sorted, each falling through to the next.
	TestEqual(TEXT("markers out of order"),
		Chain({ { TEXT("Winddown"), 3.f, NAME_None }, { TEXT("T3"), 1.f, NAME_None } }),
		FString(TEXT("Default@0.00>T3 T3@1.00>Winddown Winddown@3.00>None")));

	// A loop keeps its link, and the sections around it still chain.
	TestEqual(TEXT("a loop"),
		Chain({ { TEXT("start"), 0.f, NAME_None }, { TEXT("loop"), 0.5f, TEXT("loop") }, { TEXT("end"), 1.5f, NAME_None } }),
		FString(TEXT("Default@0.00>start start@0.00>loop loop@0.50>loop end@1.50>None")));

	// Any other authored link is kept as it is, a jump back included.
	TestEqual(TEXT("an authored jump"),
		Chain({ { TEXT("A"), 1.f, TEXT("Default") }, { TEXT("B"), 2.f, NAME_None } }),
		FString(TEXT("Default@0.00>A A@1.00>Default B@2.00>None")));

	// An authored Default is not doubled, and falls through like any other section.
	TestEqual(TEXT("an authored Default"),
		Chain({ { TEXT("Default"), 0.f, NAME_None }, { TEXT("Recovery"), 0.8f, NAME_None } }),
		FString(TEXT("Default@0.00>Recovery Recovery@0.80>None")));

	// No markers: one section, which ends the montage.
	TestEqual(TEXT("no markers"), Chain({}), FString(TEXT("Default@0.00>None")));

	TArray<FCompositeSection> Sections;
	MontageGraphSections::BuildSections({ { TEXT("start"), 0.f, NAME_None }, { TEXT("T3"), 1.25f, NAME_None } }, Sections);
	TestEqual(TEXT("no section of a built montage ends it early"), FindEarlyEnd(Sections), INDEX_NONE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMontageGraphSectionsGeneratedTest, "MontageGraph.Sections.GeneratedMontages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * Every montage node of every montage graph in the project: its generated montage's sections are the ones its sections
 * track builds (MontageGraphSections::BuildSections), and none ends the montage before its last section unless a link was
 * authored to.  A stale montage needs its node baked again.  Logs each chain of two or more sections (MGSECTIONS).
 */
bool FMontageGraphSectionsGeneratedTest::RunTest(const FString& Parameters)
{
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	Registry.SearchAllAssets(/*bSynchronousSearch=*/true);
	TArray<FAssetData> Graphs;
	Registry.GetAssetsByClass(UMontageGraph::StaticClass()->GetClassPathName(), Graphs);

	int32 NumMontages = 0;
	int32 NumChained  = 0;
	for (const FAssetData& Data : Graphs)
	{
		const UMontageGraph*   Graph   = Cast<UMontageGraph>(Data.GetAsset());
		const UMontageEdGraph* EdGraph = Graph ? Cast<UMontageEdGraph>(Graph->EditorGraph) : nullptr;
		if (!EdGraph)
		{
			continue;
		}
		for (const UEdGraphNode* Node : EdGraph->Nodes)
		{
			const UMGEdNode_Montage* MontageNode = Cast<UMGEdNode_Montage>(Node);
			const UMGNode_Montage*   Runtime     = MontageNode ? Cast<UMGNode_Montage>(MontageNode->RuntimeNode) : nullptr;
			const UAnimMontage*      Montage     = Runtime ? Runtime->BakedData.Montage.Get() : nullptr;
			if (!Montage)
			{
				continue;
			}
			++NumMontages;
			const TArray<FCompositeSection>& Sections = Montage->CompositeSections;
			const FString Name = Montage->GetPathName();
			if (Sections.Num() > 1)
			{
				++NumChained;
				AddInfo(FString::Printf(TEXT("MGSECTIONS %s len=%.2f: %s"), *Name, Montage->GetPlayLength(), *DescribeChain(Sections)));
			}

			const UMontageTrack_Sections* Track = FindSectionsTrack(MontageNode->MontageTracks);
			if (!Track)
			{
				const int32 Early = FindEarlyEnd(Sections);
				TestTrue(FString::Printf(TEXT("%s has no sections track; its section %s does not end it early"), *Name,
					Early == INDEX_NONE ? TEXT("-") : *Sections[Early].SectionName.ToString()), Early == INDEX_NONE);
				continue;
			}

			TArray<MontageGraphSections::FMarker> Markers;
			for (const UDopeSheetTrackSegment* Segment : Track->Segments)
			{
				if (const UMontageSectionsTrack_Marker* Marker = Cast<UMontageSectionsTrack_Marker>(Segment))
				{
					Markers.Add({ Marker->SectionName, static_cast<float>(Marker->StartTime), Marker->NextSectionName });
				}
			}
			TArray<FCompositeSection> Expected;
			MontageGraphSections::BuildSections(Markers, Expected);
			if (!SameSections(Sections, Expected))
			{
				AddError(FString::Printf(TEXT("%s is stale: it has %s, its sections track builds %s; bake the node again"), *Name,
					*DescribeChain(Sections), *DescribeChain(Expected)));
			}
		}
	}
	AddInfo(FString::Printf(TEXT("MGSECTIONS %d graph(s), %d montage(s), %d with two or more sections"), Graphs.Num(), NumMontages,
		NumChained));
	return true;
}

#endif
