// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "Animation/MontageGraphAnimationModifiers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AnimationModifier.h"
#include "Editor.h"
#include "EdGraph/EdGraph.h"
#include "Engine/SkeletalMesh.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "IDetailCustomization.h"
#include "IDetailTreeNode.h"
#include "PropertyHandle.h"
#include "IPropertyRowGenerator.h"
#include "Misc/AutomationTest.h"
#include "PropertyEditorModule.h"
#include "ReferenceSkeleton.h"
#include "Slate/SMontageGraphAnimationModifiers.h"
#include "Tests/MontageGraphTestModifier.h"
#include "Tracks/MontageTrack_Sequences.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
	class FUncustomizedModifierDetails : public IDetailCustomization
	{
	public:
		virtual void CustomizeDetails(IDetailLayoutBuilder& Builder) override {}
	};

	TSharedPtr<IPropertyHandle> FindProperty(const TArray<TSharedRef<IDetailTreeNode>>& Nodes, FName Name)
	{
		for (const auto& Node : Nodes)
		{
			TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
			if (Handle.IsValid() && Handle->GetProperty() && Handle->GetProperty()->GetFName() == Name)
			{
				return Handle;
			}
			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node->GetChildren(Children, true);
			if (TSharedPtr<IPropertyHandle> Found = FindProperty(Children, Name)) { return Found; }
		}
		return nullptr;
	}

	void AddSegment(UDopeSheetTrackBase* Track, UAnimSequence* Sequence)
	{
		UMontageTrackAnimSegment* Segment = NewObject<UMontageTrackAnimSegment>(Track);
		Segment->AnimSequence = Sequence;
		Track->Segments.Add(Segment);
	}

	/** A skeleton with a single bone: all a sequence needs to be applied to, and nothing authored. */
	struct FTestSkeleton
	{
		TStrongObjectPtr<USkeleton> Skeleton;
		TStrongObjectPtr<USkeletalMesh> Mesh;

		FTestSkeleton()
		{
			Skeleton.Reset(NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient));
			Mesh.Reset(NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient));
			{
				FReferenceSkeletonModifier Modifier(Mesh->GetRefSkeleton(), Skeleton.Get());
				Modifier.Add(FMeshBoneInfo(TEXT("root"), TEXT("root"), INDEX_NONE), FTransform::Identity);
			}
			Mesh->SetSkeleton(Skeleton.Get());
			Skeleton->MergeAllBonesToBoneTree(Mesh.Get(), false);
		}
	};

	/** A one-bone, two-key sequence on a shared skeleton, built the way the engine's own tests build them. */
	TStrongObjectPtr<UAnimSequence> MakeSequence(USkeleton* Skeleton, const TCHAR* Name)
	{
		UAnimSequence* Sequence = NewObject<UAnimSequence>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAnimSequence::StaticClass(), Name), RF_Transactional);
		Sequence->SetSkeleton(Skeleton);

		const TArray<FVector3f> Positions = {FVector3f::ZeroVector, FVector3f::ZeroVector};
		const TArray<FQuat4f> Rotations = {FQuat4f::Identity, FQuat4f::Identity};
		const TArray<FVector3f> Scales = {FVector3f::OneVector, FVector3f::OneVector};
		IAnimationDataController& Controller = Sequence->GetController();
		Controller.OpenBracket(NSLOCTEXT("MontageGraphTests", "MakeSequence", "Create sequence"), false);
		Controller.InitializeModel();
		Controller.SetFrameRate(FFrameRate(30, 1), false);
		Controller.SetNumberOfFrames(1, false);
		Controller.AddBoneCurve(TEXT("root"), false);
		Controller.SetBoneTrackKeys(TEXT("root"), Positions, Rotations, Scales, false);
		Controller.NotifyPopulated();
		Controller.CloseBracket(false);
		return TStrongObjectPtr<UAnimSequence>(Sequence);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMontageGraphModifiersBulkTest, "MontageGraph.AnimationModifiers.BulkWorkflow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMontageGraphModifiersBulkTest::RunTest(const FString& Parameters)
{
	UClass* Class = UMontageGraphTestModifier::StaticClass();
	FTestSkeleton TestSkeleton;
	const TStrongObjectPtr<USkeleton>& Skeleton = TestSkeleton.Skeleton;
	TStrongObjectPtr<UAnimSequence> FreshA = MakeSequence(Skeleton.Get(), TEXT("MGModifierTestA"));
	TStrongObjectPtr<UAnimSequence> FreshB = MakeSequence(Skeleton.Get(), TEXT("MGModifierTestB"));
	TStrongObjectPtr<UAnimSequence> Unselected = MakeSequence(Skeleton.Get(), TEXT("MGModifierTestUnselected"));
	TStrongObjectPtr<UMGEdNode_Montage> NodeA(NewObject<UMGEdNode_Montage>());
	TStrongObjectPtr<UMGEdNode_Montage> NodeB(NewObject<UMGEdNode_Montage>());
	UMontageTrack_Sequences* TrackA = NewObject<UMontageTrack_Sequences>(NodeA.Get());
	UMontageTrack_Sequences* TrackB = NewObject<UMontageTrack_Sequences>(NodeB.Get());
	NodeA->MontageTracks.Add(TrackA);
	NodeB->MontageTracks.Add(TrackB);
	AddSegment(TrackA, FreshA.Get());
	AddSegment(TrackA, FreshA.Get());
	AddSegment(TrackA, nullptr);
	UMontageTrack_Sequences* Nested = NewObject<UMontageTrack_Sequences>(TrackB);
	TrackB->SubTracks.Add(Nested);
	AddSegment(Nested, FreshB.Get());
	AddSegment(Nested, FreshA.Get());
	Nested->SubTracks.Add(TrackB); // A malformed cycle must not hang collection.
	const TArray<UObject*> Nodes{NodeA.Get(), NodeB.Get(), NodeA.Get(), nullptr, Unselected.Get()};
	const TArray<UAnimSequence*> Sequences = UMontageGraphAnimationModifiers::CollectSequences(Nodes);
	TestEqual(TEXT("Shared, repeated, nested and empty segments produce two sequences"), Sequences.Num(), 2);
	TestFalse(TEXT("Non-node object excluded"), Sequences.Contains(Unselected.Get()));
	TestTrue(TEXT("Base modifier class rejected"), UMontageGraphAnimationModifiers::AddModifier(Sequences, UAnimationModifier::StaticClass()).IsEmpty());

	TArray<UAnimationModifier*> Initial = UMontageGraphAnimationModifiers::AddModifier({FreshA.Get()}, Class);
	if (!TestEqual(TEXT("Initial instance"), Initial.Num(), 1)) { return false; }
	FEnumProperty* Mode = FindFProperty<FEnumProperty>(Class, TEXT("Mode"));
	FArrayProperty* Names = FindFProperty<FArrayProperty>(Class, TEXT("Names"));
	if (!TestNotNull(TEXT("Mode enum"), Mode) || !TestNotNull(TEXT("Names array"), Names)) { return false; }
	const int64 Local = Mode->GetEnum()->GetValueByNameString(TEXT("Local"));
	Mode->GetUnderlyingProperty()->SetIntPropertyValue(Mode->ContainerPtrToValuePtr<void>(Initial[0]), Local);
	TSharedRef<SMontageGraphAnimationModifiers> Panel = SNew(SMontageGraphAnimationModifiers);
	Panel->SetSelectedNodes(Nodes);
	Panel->OnClassPicked(Class);
	TestEqual(TEXT("Panel binds two unique native instances"), Panel->ModifierDetails->GetSelectedObjects().Num(), 2);
	TestEqual(TEXT("Existing instance settings retained"), Mode->GetUnderlyingProperty()->GetSignedIntPropertyValue(Mode->ContainerPtrToValuePtr<void>(Initial[0])), Local);
	// The engine checks for unresolved pins after every undo and redo; assets still streaming in leave
	// some, which trips an ensure at random.
	FlushAsyncLoading();
	GEditor->UndoTransaction();
	TestEqual(TEXT("Undo removes newly added modifier"), UMontageGraphAnimationModifiers::GetModifiers({FreshB.Get()}, Class).Num(), 0);
	TestEqual(TEXT("Undo retains pre-existing modifier"), UMontageGraphAnimationModifiers::GetModifiers({FreshA.Get()}, Class).Num(), 1);
	GEditor->RedoTransaction();
	const TArray<UAnimationModifier*> Instances = UMontageGraphAnimationModifiers::GetModifiers(Sequences, Class);
	TestEqual(TEXT("Redo restores bulk addition"), Instances.Num(), 2);
	Panel->OnClassPicked(Class);
	TestEqual(TEXT("Adding same class twice is idempotent"), UMontageGraphAnimationModifiers::GetModifiers(Sequences, Class).Num(), 2);

	TArray<UObject*> Objects;
	for (const auto& Object : Panel->ModifierDetails->GetSelectedObjects()) { Objects.Add(Object.Get()); }
	FPropertyRowGeneratorArgs Args;
	TSharedRef<IPropertyRowGenerator> Rows = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreatePropertyRowGenerator(Args);
	Rows->RegisterInstancedCustomPropertyLayout(UAnimationModifier::StaticClass(), FOnGetDetailCustomizationInstance::CreateLambda([]()
	{
		return MakeShared<FUncustomizedModifierDetails>();
	}));
	Rows->OnRowsRefreshed().AddLambda([]() {});
	Rows->SetObjects(Objects);
	TSharedPtr<IPropertyHandle> ModeHandle = FindProperty(Rows->GetRootTreeNodes(), TEXT("Mode"));
	TSharedPtr<IPropertyHandle> NamesHandle = FindProperty(Rows->GetRootTreeNodes(), TEXT("Names"));
	if (!TestTrue(TEXT("Multi-edit scalar handle"), ModeHandle.IsValid()) || !TestTrue(TEXT("Multi-edit array handle"), NamesHandle.IsValid())) { return false; }
	TestTrue(TEXT("Bulk mode edit succeeds"), ModeHandle->SetValueFromFormattedString(TEXT("Local")) == FPropertyAccess::Success);
	const int32 OriginalNames = FScriptArrayHelper(Names, Names->ContainerPtrToValuePtr<void>(Instances[0])).Num();
	TestTrue(TEXT("Bulk array append succeeds"), NamesHandle->AsArray()->AddItem().GetAccessResult() == FPropertyAccess::Success);
	for (UAnimationModifier* Instance : Instances)
	{
		TestEqual(TEXT("Scalar updated on each instance"), Mode->GetUnderlyingProperty()->GetSignedIntPropertyValue(Mode->ContainerPtrToValuePtr<void>(Instance)), Local);
		TestEqual(TEXT("Array appended exactly once per instance"), FScriptArrayHelper(Names, Names->ContainerPtrToValuePtr<void>(Instance)).Num(), OriginalNames + 1);
	}
	GEditor->UndoTransaction();
	for (UAnimationModifier* Instance : Instances)
	{
		TestEqual(TEXT("Array edit undo"), FScriptArrayHelper(Names, Names->ContainerPtrToValuePtr<void>(Instance)).Num(), OriginalNames);
	}

	TStrongObjectPtr<UAnimSequence> ApplyA = MakeSequence(Skeleton.Get(), TEXT("MGModifierTestApplyA"));
	TStrongObjectPtr<UAnimSequence> ApplyB = MakeSequence(Skeleton.Get(), TEXT("MGModifierTestApplyB"));
	const TArray<UAnimSequence*> ApplySequences{ApplyA.Get(), ApplyB.Get(), ApplyA.Get(), nullptr};
	const TArray<UAnimationModifier*> ApplyInstances = UMontageGraphAnimationModifiers::AddModifier(ApplySequences, Class);
	FString Report;
	UMontageGraphTestModifier::Applied.Reset();
	TestEqual(TEXT("Apply each matching instance once"), UMontageGraphAnimationModifiers::ApplyModifiers(ApplySequences, Class, Report), ApplyInstances.Num());
	TestEqual(TEXT("One apply per unique sequence"), UMontageGraphTestModifier::Applied.Num(), 2);
	for (UAnimSequence* Sequence : {ApplyA.Get(), ApplyB.Get()})
	{
		const int32 Runs = UMontageGraphTestModifier::Applied.FilterByPredicate([Sequence](const TWeakObjectPtr<const UAnimSequence>& Applied)
		{
			return Applied.Get() == Sequence;
		}).Num();
		TestEqual(TEXT("Each sequence ran its modifier exactly once"), Runs, 1);
	}
	TestTrue(TEXT("Unselected sequence gets no modifier"), UMontageGraphAnimationModifiers::GetModifiers({Unselected.Get()}, Class).IsEmpty());
	Panel->SetSelectedNodes({});
	TestEqual(TEXT("Clearing graph selection clears modifier details"), Panel->ModifierDetails->GetSelectedObjects().Num(), 0);
	return true;
}

#endif
