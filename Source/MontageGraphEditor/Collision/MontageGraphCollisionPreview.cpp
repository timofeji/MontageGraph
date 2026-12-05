// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "MontageGraphEditor.h"

#include "Animation/AnimMontage.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "Collision/CollisionShapeEditMode.h"
#include "Tracks/MontageTrack_CollisionCache.h"
#include "DetailLayoutBuilder.h"
#include "DopeSheet/DopeSheetController.h"
#include "DopeSheet/Tracks/DopeSheetTrackBase.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "IPersonaPreviewScene.h"
#include "IPersonaToolkit.h"
#include "IPersonaViewport.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/Collision/MGCollisionBody.h"
#include "MontageGraph/Collision/MGCollisionBodyProvider.h"
#include "MontageGraph/Collision/MGCollisionDebugComponent.h"
#include "MontageGraph/Collision/MGStrikeKinematics.h"
#include "Styling/AppStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FMontageGraphAssetEditor"

void FMontageGraphEditor::ReleaseCollisionEditMode()
{
	FEditorViewportClient* ViewportClient = GetViewportClient();
	FEditorModeTools*      Tools          = ViewportClient ? ViewportClient->GetModeTools() : nullptr;
	if (!Tools)
	{
		return;
	}

	const FEditorModeID Mode = FCollisionShapeEditMode::EM_MontageCollisionShape;
	if (FEdMode* Active = Tools->GetActiveMode(Mode))
	{
		static_cast<FCollisionShapeEditMode*>(Active)->SetEditor(nullptr);
	}
	if (Tools->IsModeActive(Mode))
	{
		Tools->DeactivateMode(Mode);
	}
}

// ─────────────────────────────────────────────────────────────────────────────
//  Collision preview
//
//  The selected node's collision windows, drawn by the same renderer and in the same vocabulary as the
//  game's MontageGraph.ShowCollisionTracers (MGCollisionDebug), so a body looks the same here as in PIE:
//
//    shaded volume    the body at the playhead, exactly where the animation has the socket
//    surface + edges  what it swept since the window opened, fading with animation time behind the playhead
//    dotted paths     where it goes before the window closes, and an outline where it closes
//
//  Colour is state: amber a window the playhead is inside, cyan the window being edited, magenta a window
//  naming a body the preview weapon lacks (in game it sweeps its own shape).  Samples are taken exactly
//  where the bake takes them (UMotionTrackCollisionSegment::ForEachSampleRun).
// ─────────────────────────────────────────────────────────────────────────────

namespace MGCollisionPreview
{
	/** A body at one mount pose: the composition the sweep uses (MGStrike::BodyWorld). */
	FTransform BodyPose(const FMGCollisionBody& Body, const FTransform& Mount)
	{
		FVector Location;
		FQuat   Rotation;
		float   Scale;
		MGStrike::BodyWorld(Mount, Body, Location, Rotation, Scale);
		return FTransform(Rotation, Location, FVector(Scale));
	}

	/**
	 * How far along a ray it first touches Shape, grown by a couple of centimetres so a blade seen edge-on
	 * can still be clicked.  Spheres and capsules answer with their closest approach rather than their
	 * entry point, which only ever decides between two bodies the ray passes through.
	 */
	bool RayHitDistance(const FCollisionShape& Shape, const FVector& Location, const FQuat& Rotation,
	                    const FVector& Origin, const FVector& Direction, double& OutDistance)
	{
		constexpr double Slop  = 2.0;
		constexpr double Reach = 1.0e6;

		const FVector O = Rotation.UnrotateVector(Origin - Location);
		const FVector D = Rotation.UnrotateVector(Direction).GetSafeNormal();
		if (D.IsZero())
		{
			return false;
		}

		switch (Shape.ShapeType)
		{
		case ECollisionShape::Box:
		{
			// Slabs, in the box's own frame.
			const FVector Extent = Shape.GetExtent() + FVector(Slop);
			double Near = -Reach;
			double Far  =  Reach;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (FMath::Abs(D[Axis]) < UE_SMALL_NUMBER)
				{
					if (FMath::Abs(O[Axis]) > Extent[Axis])
					{
						return false;
					}
					continue;
				}

				double T0 = (-Extent[Axis] - O[Axis]) / D[Axis];
				double T1 = ( Extent[Axis] - O[Axis]) / D[Axis];
				if (T0 > T1)
				{
					Swap(T0, T1);
				}
				Near = FMath::Max(Near, T0);
				Far  = FMath::Min(Far, T1);
				if (Near > Far)
				{
					return false;
				}
			}
			if (Far < 0.0)
			{
				return false;
			}
			OutDistance = FMath::Max(Near, 0.0);
			return true;
		}

		case ECollisionShape::Sphere:
		case ECollisionShape::Capsule:
		{
			const bool   bCapsule = Shape.ShapeType == ECollisionShape::Capsule;
			const double Radius   = bCapsule ? Shape.GetCapsuleRadius() : Shape.GetSphereRadius();
			const double Half     = bCapsule ? FMath::Max(Shape.GetCapsuleHalfHeight() - Radius, 0.0) : 0.0;

			FVector OnRay, OnAxis;
			FMath::SegmentDistToSegmentSafe(O, O + D * Reach, FVector(0.0, 0.0, -Half), FVector(0.0, 0.0, Half), OnRay, OnAxis);
			if (FVector::DistSquared(OnRay, OnAxis) > FMath::Square(Radius + Slop))
			{
				return false;
			}
			OutDistance = (OnRay - O).Size();
			return true;
		}

		default:
			return false;
		}
	}
}

UMGCollisionDebugComponent* FMontageGraphEditor::GetCollisionDebugComponent()
{
	const TSharedRef<IPersonaPreviewScene> PreviewScene = GetPersonaToolkit()->GetPreviewScene();
	UWorld* World        = PreviewScene->GetWorld();
	AActor* PreviewActor = PreviewScene->GetActor();
	if (!World || !PreviewActor)
	{
		return nullptr;
	}

	// Owned by the preview actor, as the gizmo proxy is.  Persona's preview scene hosts components only as
	// that actor's (its AddComponent asserts Component->GetOwner() == Actor), and the actor is rebuilt when
	// the preview mesh changes — taking this component with it, which is how a stale one is spotted here.
	if (!CollisionDebugComponent || !CollisionDebugComponent->IsRegistered() || CollisionDebugComponent->GetOwner() != PreviewActor)
	{
		if (CollisionDebugComponent && CollisionDebugComponent->IsRegistered())
		{
			CollisionDebugComponent->DestroyComponent();
		}
		CollisionDebugComponent = NewObject<UMGCollisionDebugComponent>(PreviewActor, NAME_None, RF_Transient);
		CollisionDebugComponent->RegisterComponentWithWorld(World);
	}
	return CollisionDebugComponent;
}

void FMontageGraphEditor::GatherCollisionFocus(TSet<const UMotionTrackCollisionSegment*>& OutFocus) const
{
	OutFocus.Reset();
	for (const TWeakObjectPtr<UMotionTrackCollisionSegment>& Window : SelectedCollisionWindows)
	{
		if (const UMotionTrackCollisionSegment* Selected = Window.Get())
		{
			OutFocus.Add(Selected);
		}
	}

	if (!TimelineController.IsValid())
	{
		return;
	}

	const auto AddTrack = [&OutFocus](const UDopeSheetTrackBase* Track, auto&& Self) -> void
	{
		if (!Track)
		{
			return;
		}
		for (const UDopeSheetTrackSegment* Segment : Track->Segments)
		{
			if (const UMotionTrackCollisionSegment* Window = Cast<UMotionTrackCollisionSegment>(Segment))
			{
				OutFocus.Add(Window);
			}
		}
		for (const UDopeSheetTrackBase* SubTrack : Track->SubTracks)
		{
			Self(SubTrack, Self);
		}
	};
	for (const TWeakObjectPtr<UDopeSheetTrackBase>& Track : TimelineController->SelectedTracks)
	{
		AddTrack(Track.Get(), AddTrack);
	}
}

void FMontageGraphEditor::SyncCollisionEditMode(const bool bWanted)
{
	FEditorViewportClient* ViewportClient = GetViewportClient();
	FEditorModeTools*      Tools          = ViewportClient ? ViewportClient->GetModeTools() : nullptr;
	if (!Tools)
	{
		return;
	}

	const FEditorModeID Mode = FCollisionShapeEditMode::EM_MontageCollisionShape;
	if (bWanted && !Tools->IsModeActive(Mode))
	{
		Tools->ActivateMode(Mode);
		ViewportClient->ShowWidget(true);
		ViewportClient->EngineShowFlags.SetModeWidgets(true);
	}
	else if (!bWanted && Tools->IsModeActive(Mode))
	{
		Tools->DeactivateMode(Mode);
	}

	if (FEdMode* Active = Tools->GetActiveMode(Mode))
	{
		static_cast<FCollisionShapeEditMode*>(Active)->SetEditor(this);
	}
}

bool FMontageGraphEditor::DrawCollisionPreview()
{
	// The toggle shows every window at the playhead; a selection shows itself either way.
	TSet<const UMotionTrackCollisionSegment*> Focus;
	GatherCollisionFocus(Focus);
	const bool bVisible = bShowCollisionShapes || !Focus.IsEmpty();

	SyncCollisionEditMode(bVisible);
	CollisionPickTargets.Reset();

	if (!bVisible && !CollisionDebugComponent)
	{
		return false; // never shown: nothing to clear
	}

	UMGCollisionDebugComponent* Debug = GetCollisionDebugComponent();
	if (!Debug)
	{
		return false;
	}

	if (bVisible)
	{
		PaintCollisionPreview(CollisionDebugDraw.Frame(), Focus);
	}
	CollisionDebugDraw.Flush(*Debug, 0.0);

	// Drawn live (the provider's bodies can change in another editor), and the tick that clears it redraws too.
	const bool bRedraw = bVisible || bCollisionOverlayShown;
	bCollisionOverlayShown = bVisible;
	return bRedraw;
}

bool FMontageGraphEditor::HandleCollisionClick(const FViewportClick& Click)
{
	if (Click.GetKey() != EKeys::LeftMouseButton || !TimelineController.IsValid())
	{
		return false;
	}

	// Bodies where they are now win over the samples along an arc, then the nearest along the ray.
	const FCollisionPickTarget* Best = nullptr;
	double BestDistance = 0.0;
	for (const bool bPrimaryPass : { true, false })
	{
		for (const FCollisionPickTarget& Target : CollisionPickTargets)
		{
			double Distance = 0.0;
			if (Target.bPrimary == bPrimaryPass
				&& MGCollisionPreview::RayHitDistance(Target.Shape, Target.Location, Target.Rotation,
					Click.GetOrigin(), Click.GetDirection(), Distance)
				&& (!Best || Distance < BestDistance))
			{
				Best         = &Target;
				BestDistance = Distance;
			}
		}
		if (Best)
		{
			break;
		}
	}

	const UMotionTrackCollisionSegment* Window = Best ? Best->Window.Get() : nullptr;
	return Window && TimelineController->SelectSegment(Window);
}

const TArray<FMGStrikeSample>& FMontageGraphEditor::GetWindowSamples(const UMotionTrackCollisionSegment& Window,
	const UAnimMontage& Montage, const USkeletalMesh* Mesh)
{
	// Everything the samples depend on that can change while the editor is open.
	uint32 Key = GetTypeHash(Window.StartTime);
	Key = HashCombine(Key, GetTypeHash(Window.EndTime));
	Key = HashCombine(Key, GetTypeHash(Window.SocketToSample));
	Key = HashCombine(Key, GetTypeHash(Window.SlotName));
	Key = HashCombine(Key, PointerHash(&Montage));
	Key = HashCombine(Key, PointerHash(Mesh));
	Key = HashCombine(Key, GetTypeHash(Montage.GetPlayLength()));

	FCachedWindowSamples& Cached = CollisionSampleCache.FindOrAdd(&Window);
	if (Cached.Key != Key || Cached.Samples.IsEmpty())
	{
		Cached.Key = Key;
		Window.BuildSamples(Montage, Mesh, Cached.Samples);
	}
	return Cached.Samples;
}

void FMontageGraphEditor::PaintCollisionPreview(FMGCollisionDebugFrame& Out, const TSet<const UMotionTrackCollisionSegment*>& Focus)
{
	using namespace MGCollisionDebug;
	using MGCollisionPreview::BodyPose;

	USkeletalMeshComponent* MeshComp = GetPersonaToolkit()->GetPreviewMeshComponent();
	const USkeletalMesh*    Mesh     = MeshComp ? MeshComp->GetSkeletalMeshAsset() : nullptr;
	if (!MeshComp || !SelectedMontageNode.IsValid() || !GraphBeingEdited || !SelectedMontage)
	{
		return;
	}

	const double PlayHeadTime = TimelineController.IsValid() ? TimelineController->GetPlayHeadTime() : 0.0;
	const float  TrailSeconds = FMath::Max(CollisionVisSettings.TrailSeconds, KINDA_SMALL_NUMBER);
	const FMGCollisionDebugStyle Style = CollisionVisSettings.ToStyle();

	// What the graph is being previewed swinging.  Read every tick, deliberately: a designer editing a weapon's
	// physics asset sees every attack of the graph re-sweep with it, live.  Resolved by the rule the game uses
	// (MGCollision::GatherMatchingBodies), falling back to the preview mesh's own bodies on the mount.
	UObject* const ProviderObject = GraphBeingEdited->PreviewBodyProvider.LoadSynchronous();
	const IMGCollisionBodyProvider* Provider = Cast<IMGCollisionBodyProvider>(ProviderObject);
	TArray<FMGNamedCollisionBody> PreviewBodies;
	if (Provider)
	{
		Provider->GetCollisionBodies(PreviewBodies);
	}

	// The bake's own frame: the preview mesh where it stands, no posture.
	FMGStrikeFrame Frame;
	Frame.ComponentToWorld = MeshComp->GetComponentTransform();

	TArray<UMotionTrackCollisionSegment*> Windows;
	const auto CollectWindows = [&Windows](UDopeSheetTrackBase* Track, auto&& Self) -> void
	{
		if (!Track)
		{
			return;
		}
		for (UDopeSheetTrackSegment* Segment : Track->Segments)
		{
			if (UMotionTrackCollisionSegment* Window = Cast<UMotionTrackCollisionSegment>(Segment))
			{
				Windows.Add(Window);
			}
		}
		for (UDopeSheetTrackBase* SubTrack : Track->SubTracks)
		{
			Self(SubTrack, Self);
		}
	};
	for (UDopeSheetTrackBase* Track : SelectedMontageNode->MontageTracks)
	{
		CollectWindows(Track, CollectWindows);
	}

	const auto AddPickTarget = [this](const UMotionTrackCollisionSegment* Window, const FCollisionShape& Shape,
	                                  const FTransform& Pose, const bool bPrimary)
	{
		CollisionPickTargets.Add({ Window, Shape, Pose.GetLocation(), Pose.GetRotation(), bPrimary });
	};

	FMGResolvedBodyArray          Bodies;
	TArray<FMGNamedCollisionBody> SelfBodies;
	TArray<FTransform>            Mounts;
	TArray<FVector>               Locations;
	TArray<FQuat>                 Rotations;

	for (const UMotionTrackCollisionSegment* Window : Windows)
	{
		const bool bFocused = Focus.Contains(Window);
		const bool bLive    = PlayHeadTime >= Window->StartTime && PlayHeadTime <= Window->EndTime;
		if (!bFocused && !(bShowCollisionShapes && bLive))
		{
			continue;
		}

		const TArray<FMGStrikeSample>& Samples = GetWindowSamples(*Window, *SelectedMontage, Mesh);
		if (Samples.Num() < 2)
		{
			if (Style.bLabels)
			{
				AddLabel(Out, MeshComp->GetComponentLocation(), FString::Printf(TEXT("'%s' cannot be sampled on this mesh"),
					*Window->SocketToSample.ToString()), Tone(EMGCollisionTone::Warning));
			}
			continue;
		}

		SelfBodies.Reset();
		if (Mesh)
		{
			MGCollision::GatherSelfBodies(*Mesh, MeshComp->GetPhysicsAsset(), Window->SocketToSample, SelfBodies);
		}
		MGCollision::GatherMatchingBodies(PreviewBodies, Window->BodyTag, SelfBodies, Bodies);

		// Named a body the preview weapon has not got: in game the fighter's own bodies on the mount answer.
		const bool bMissed = Provider && Window->BodyTag.IsValid() && (Bodies.IsEmpty() || Bodies[0].bIsFallback);
		const EMGCollisionTone WindowTone = bMissed ? EMGCollisionTone::Warning
			: bFocused ? EMGCollisionTone::Selected : EMGCollisionTone::Live;

		Mounts.Reset();
		int32 LastSwept = INDEX_NONE;
		for (int32 Index = 0; Index < Samples.Num(); ++Index)
		{
			Mounts.Add(MGStrike::MountWorld(Samples[Index], Frame));
			if (Samples[Index].Time <= PlayHeadTime)
			{
				LastSwept = Index;
			}
		}

		// The baked pose at the playhead, and the pose the preview mesh is actually rendering there.  They are
		// the same animation through two paths; when they disagree the bake is wrong, and this says by how much.
		const float      ClampedHead = FMath::Clamp(static_cast<float>(PlayHeadTime), Samples[0].Time, Samples.Last().Time);
		const int32      Bracket     = UCollisionTracerBank::FindSampleAtOrBefore(Samples, ClampedHead);
		const FTransform BakedNow    = MGStrike::MountWorld(
			MGStrike::Interpolate(Samples[Bracket], Samples[FMath::Min(Bracket + 1, Samples.Num() - 1)], ClampedHead), Frame);

		if (bLive)
		{
			const FTransform Rendered = MeshComp->GetSocketTransform(Window->SocketToSample);
			const float      Drift    = static_cast<float>(FVector::Dist(Rendered.GetLocation(), BakedNow.GetLocation()));
			const float      Turn     = FMath::RadiansToDegrees(static_cast<float>(Rendered.GetRotation().AngularDistance(BakedNow.GetRotation())));
			const bool       bDrifted = Drift > 1.f || Turn > 2.f;
			AddOutline(Out, FCollisionShape::MakeSphere(2.f), Rendered.GetLocation(), Rendered.GetRotation(),
				Tone(bDrifted ? EMGCollisionTone::Warning : EMGCollisionTone::Probe, 0.9f), Style.OutlineThickness);
			if (bDrifted && Style.bLabels)
			{
				AddLabel(Out, Rendered.GetLocation(), FString::Printf(TEXT("rendered %s is %.1f cm / %.1f deg off the bake"),
					*Window->SocketToSample.ToString(), Drift, Turn), Tone(EMGCollisionTone::Warning));
			}
		}

		for (const FMGResolvedBody& Resolved : Bodies)
		{
			const FTransform      Now   = BodyPose(Resolved.Body, BakedNow);
			const FCollisionShape Shape = Resolved.Body.MakeCollisionShape(static_cast<float>(Now.GetScale3D().X));

			if (!bLive)
			{
				// Selected, playhead outside the window: its whole arc, faintly, and where its bodies are now.
				for (int32 Index = 1; Index < Mounts.Num(); ++Index)
				{
					const FTransform A = BodyPose(Resolved.Body, Mounts[Index - 1]);
					const FTransform B = BodyPose(Resolved.Body, Mounts[Index]);
					AddSweep(Out, Shape, A.GetLocation(), A.GetRotation(), B.GetLocation(), B.GetRotation(),
						Tone(WindowTone, 0.4f), Style);
					AddPickTarget(Window, Shape, B, /*bPrimary=*/false);
				}
				AddOutline(Out, Shape, Now.GetLocation(), Now.GetRotation(), Tone(WindowTone, 0.8f), Style.OutlineThickness);
				AddPickTarget(Window, Shape, Now, /*bPrimary=*/true);
				if (Style.bLabels)
				{
					AddLabel(Out, Now.GetLocation(), DescribeBody(Resolved.Tag, Resolved.bIsFallback), Tone(WindowTone, 0.8f));
				}
				continue;
			}

			// What it swept since the window opened, fading behind the playhead, then the partial step to now:
			// exactly the polyline the sweep runs.
			for (int32 Index = 1; Index <= LastSwept; ++Index)
			{
				const float Fade = 1.f - static_cast<float>(PlayHeadTime - Samples[Index].Time) / TrailSeconds;
				if (Fade > 0.f)
				{
					const FTransform A = BodyPose(Resolved.Body, Mounts[Index - 1]);
					const FTransform B = BodyPose(Resolved.Body, Mounts[Index]);
					AddSweep(Out, Shape, A.GetLocation(), A.GetRotation(), B.GetLocation(), B.GetRotation(),
						Tone(WindowTone, Fade), Style);
				}
			}
			if (Mounts.IsValidIndex(LastSwept))
			{
				const FTransform A = BodyPose(Resolved.Body, Mounts[LastSwept]);
				AddSweep(Out, Shape, A.GetLocation(), A.GetRotation(), Now.GetLocation(), Now.GetRotation(), Tone(WindowTone), Style);
			}

			AddVolume(Out, Shape, Now.GetLocation(), Now.GetRotation(), Tone(WindowTone), Style);
			AddPickTarget(Window, Shape, Now, /*bPrimary=*/true);
			for (const FTransform& Mount : Mounts)
			{
				AddPickTarget(Window, Shape, BodyPose(Resolved.Body, Mount), /*bPrimary=*/false);
			}

			if (Style.bForecast)
			{
				Locations.Reset();
				Rotations.Reset();
				Locations.Add(Now.GetLocation());
				Rotations.Add(Now.GetRotation());
				for (int32 Index = LastSwept + 1; Index < Mounts.Num(); ++Index)
				{
					const FTransform Pose = BodyPose(Resolved.Body, Mounts[Index]);
					Locations.Add(Pose.GetLocation());
					Rotations.Add(Pose.GetRotation());
				}
				AddForecast(Out, Shape, Locations, Rotations, Tone(EMGCollisionTone::Pending), Style);
			}

			if (Style.bLabels)
			{
				FString Text = DescribeBody(Resolved.Tag, Resolved.bIsFallback);
				if (bMissed)
				{
					Text += FString::Printf(TEXT(" - not on %s"), *GetNameSafe(ProviderObject));
				}
				AddLabel(Out, Now.GetLocation(), MoveTemp(Text), Tone(WindowTone));
			}
		}
	}
}

TSharedRef<SWidget> FMontageGraphEditor::BuildCollisionVisSettingsMenu()
{
	const FSlateFontInfo Font = IDetailLayoutBuilder::GetDetailFont();

	const auto Row = [&Font](const FText& Label, const TSharedRef<SWidget>& Value) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			.Padding(0, 0, 12, 0)
			[
				SNew(STextBlock).Text(Label).Font(Font)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(90.f)[ Value ]
			];
	};

	const auto Spin = [this](float FCollisionVisSettings::* Field, const float Min, const float Max, const float Delta) -> TSharedRef<SWidget>
	{
		return SNew(SSpinBox<float>)
			.MinValue(Min)
			.MaxValue(Max)
			.Delta(Delta)
			.Value_Lambda([this, Field]() { return CollisionVisSettings.*Field; })
			.OnValueChanged_Lambda([this, Field](const float Value) { CollisionVisSettings.*Field = Value; });
	};

	const auto Check = [this, &Font](const FText& Label, bool FCollisionVisSettings::* Field) -> TSharedRef<SWidget>
	{
		return SNew(SCheckBox)
			.IsChecked_Lambda([this, Field]() { return (CollisionVisSettings.*Field) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, Field](const ECheckBoxState State) { CollisionVisSettings.*Field = State == ECheckBoxState::Checked; })
			[
				SNew(STextBlock).Text(Label).Font(Font)
			];
	};

	// The legend.  The colours are fixed — the same in game — so they are explained, not offered.
	const auto Swatch = [&Font](const EMGCollisionTone Tone, const FText& Meaning) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0, 0, 8, 0)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
				.BorderBackgroundColor(MGCollisionDebug::GetToneColor(Tone))
				.Padding(0)
				[
					SNew(SBox).WidthOverride(14.f).HeightOverride(14.f)
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(Meaning).Font(Font).AutoWrapText(true)
			];
	};

	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		.Padding(8)
		[
			SNew(SBox)
			.WidthOverride(300.f)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
				[
					Row(LOCTEXT("TrailLabel", "Trail (seconds)"), Spin(&FCollisionVisSettings::TrailSeconds, 0.f, 2.f, 0.05f))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
				[
					Row(LOCTEXT("FillOpacityLabel", "Fill Opacity"), Spin(&FCollisionVisSettings::FillOpacity, 0.f, 1.f, 0.02f))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
				[
					Row(LOCTEXT("LineThicknessLabel", "Line Thickness"), Spin(&FCollisionVisSettings::LineThickness, 0.f, 5.f, 0.25f))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					Check(LOCTEXT("ForecastLabel", "Show where the window goes next"), &FCollisionVisSettings::bShowForecast)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
				[
					Check(LOCTEXT("LabelsLabel", "Name each body"), &FCollisionVisSettings::bShowLabels)
				]

				+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 6)
				[
					SNew(SSeparator)
				]

				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(STextBlock).Text(LOCTEXT("LegendLabel", "Colour is state, the same as in game")).Font(Font)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 2)
				[
					Swatch(EMGCollisionTone::Live, LOCTEXT("LegendLive", "A window the playhead is inside"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 2)
				[
					Swatch(EMGCollisionTone::Selected, LOCTEXT("LegendSelected", "The window being edited"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 2)
				[
					Swatch(EMGCollisionTone::Warning, LOCTEXT("LegendWarning", "Names a body the preview weapon lacks: sweeps its own shape"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 2)
				[
					Swatch(EMGCollisionTone::Pending, LOCTEXT("LegendPending", "Where the window goes next"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 8)
				[
					Swatch(EMGCollisionTone::Hit, LOCTEXT("LegendHit", "In game: the sweep hit something"))
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Right)
				[
					SNew(SButton)
					.Text(LOCTEXT("ResetDefaults", "Reset to Defaults"))
					.OnClicked_Lambda([this]() -> FReply
					{
						CollisionVisSettings = FCollisionVisSettings();
						return FReply::Handled();
					})
				]
			]
		];
}

#undef  LOCTEXT_NAMESPACE
