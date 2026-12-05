// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MGCollisionDebugComponent.h"

#include "Debug/DebugDrawService.h"
#include "DynamicMeshBuilder.h"
#include "Engine/Canvas.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshElementCollector.h"
#include "MontageGraph/MontageGraphTypes.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneView.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MGCollisionDebugComponent)

namespace MGCollisionDebugRender
{
	/** Translucent, unlit, depth test off: rim and key light in the material, dimmed where something hides it. */
	static const TCHAR* VolumeMaterialPath = TEXT("/MontageGraph/Debug/M_MGCollisionVolume.M_MGCollisionVolume");

	/** How strongly a line still shows through whatever stands in front of it.  The material's x-ray matches. */
	constexpr float XRayLineOpacity = 0.3f;
}

#if UE_ENABLE_DEBUG_DRAWING

namespace
{
	/**
	 * Triangulates solids and surfaces into one FDynamicMeshBuilder, relative to an origin so the vertex
	 * floats stay precise far from the world origin.
	 *
	 * Winding is decided per triangle against an outward hint rather than trusted from the loops that emit
	 * them, so a shape can never render inside-out under back-face culling.  The engine's convention
	 * (GetBoxMesh): a front face's (B-A)x(C-A) points AWAY from its outward normal.
	 */
	class FVolumeTriangulator
	{
	public:
		FVolumeTriangulator(FDynamicMeshBuilder& InBuilder, const FVector& InOrigin)
			: Builder(InBuilder), Origin(InOrigin)
		{
		}

		bool HasTriangles() const { return NumTriangles > 0; }

		void AddSolid(const FMGCollisionDebugFrame::FSolid& Solid)
		{
			const FColor Color = ToVertexColor(Solid.Color);
			switch (Solid.Shape.ShapeType)
			{
			case ECollisionShape::Box:
				AddBox(Solid.Location, Solid.Rotation, Solid.Shape.GetExtent(), Color);
				break;
			case ECollisionShape::Sphere:
				AddCapsule(Solid.Location, Solid.Rotation, Solid.Shape.GetSphereRadius(), 0.0, Color);
				break;
			case ECollisionShape::Capsule:
				AddCapsule(Solid.Location, Solid.Rotation, Solid.Shape.GetCapsuleRadius(),
					FMath::Max(Solid.Shape.GetCapsuleHalfHeight() - Solid.Shape.GetCapsuleRadius(), 0.0), Color);
				break;
			default:
				break;
			}
		}

		/** Both faces, each lit from its own side. */
		void AddSurface(const FMGCollisionDebugFrame::FTriangle& Triangle)
		{
			const FVector Normal = FVector::CrossProduct(Triangle.B - Triangle.A, Triangle.C - Triangle.A).GetSafeNormal();
			if (Normal.IsZero())
			{
				return;
			}

			const FColor Color = ToVertexColor(Triangle.Color);
			for (const FVector& Side : { Normal, -Normal })
			{
				const int32 A = AddVertex(Triangle.A, Side, Color);
				const int32 B = AddVertex(Triangle.B, Side, Color);
				const int32 C = AddVertex(Triangle.C, Side, Color);
				AddTriangle(A, B, C, Side);
			}
		}

	private:
		FDynamicMeshBuilder& Builder;
		FVector              Origin;
		TArray<FVector>      Positions;   // world space, for the winding test
		int32                NumTriangles = 0;

		/**
		 * The material reads RGB as sRGB and alpha as-is: eight bits of LINEAR colour would crush every dark
		 * channel (amber's blue is 5/255 in linear) into visible banding.
		 */
		static FColor ToVertexColor(const FLinearColor& Color)
		{
			return Color.GetClamped().ToFColor(true);
		}

		int32 AddVertex(const FVector& Position, const FVector& Normal, const FColor& Color)
		{
			FVector TangentX, TangentY;
			Normal.FindBestAxisVectors(TangentX, TangentY);
			Positions.Add(Position);
			return Builder.AddVertex(FVector3f(Position - Origin), FVector2f::ZeroVector,
				FVector3f(TangentX), FVector3f(TangentY), FVector3f(Normal), Color);
		}

		void AddTriangle(const int32 A, int32 B, int32 C, const FVector& Outward)
		{
			const FVector Cross = FVector::CrossProduct(Positions[B] - Positions[A], Positions[C] - Positions[A]);
			if (Cross.SizeSquared() < UE_SMALL_NUMBER)
			{
				return; // a pole's collapsed quad
			}
			if ((Cross | Outward) > 0.0)
			{
				Swap(B, C);
			}
			Builder.AddTriangle(A, B, C);
			++NumTriangles;
		}

		void AddBox(const FVector& Center, const FQuat& Rotation, const FVector& Extent, const FColor& Color)
		{
			// Flat-shaded: each face its own four vertices, so the key light reads the box's planes.
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				for (const double Sign : { 1.0, -1.0 })
				{
					FVector Normal = FVector::ZeroVector;
					Normal[Axis] = Sign;
					const int32 U = (Axis + 1) % 3;
					const int32 V = (Axis + 2) % 3;

					int32 Corner[4];
					for (int32 Index = 0; Index < 4; ++Index)
					{
						FVector Local = Normal * Extent[Axis];
						Local[U] = (Index == 0 || Index == 3) ? -Extent[U] : Extent[U];
						Local[V] = (Index < 2) ? -Extent[V] : Extent[V];
						Corner[Index] = AddVertex(Center + Rotation.RotateVector(Local), Rotation.RotateVector(Normal), Color);
					}

					const FVector Outward = Rotation.RotateVector(Normal);
					AddTriangle(Corner[0], Corner[1], Corner[2], Outward);
					AddTriangle(Corner[0], Corner[2], Corner[3], Outward);
				}
			}
		}

		/** A sphere split at its equator and pulled apart by 2*CylinderHalf.  CylinderHalf 0 is a sphere. */
		void AddCapsule(const FVector& Center, const FQuat& Rotation, const double Radius, const double CylinderHalf,
		                const FColor& Color)
		{
			constexpr int32 Sides     = 24;
			constexpr int32 HalfRings = 8;

			// Pole to equator on top, equator to pole below: the equator appears twice, once per cap, and
			// the band between those two copies is the cylinder.
			TArray<int32, TInlineAllocator<2 * (HalfRings + 1)>> RingStarts;
			for (int32 Cap = 0; Cap < 2; ++Cap)
			{
				const double ZOffset = Cap == 0 ? CylinderHalf : -CylinderHalf;
				for (int32 Ring = 0; Ring <= HalfRings; ++Ring)
				{
					const double Latitude = Cap == 0
						? UE_HALF_PI * (1.0 - static_cast<double>(Ring) / HalfRings)
						: -UE_HALF_PI * static_cast<double>(Ring) / HalfRings;

					RingStarts.Add(Positions.Num());
					for (int32 Side = 0; Side <= Sides; ++Side)
					{
						const double Longitude = UE_TWO_PI * Side / Sides;
						const FVector Normal(FMath::Cos(Latitude) * FMath::Cos(Longitude),
						                     FMath::Cos(Latitude) * FMath::Sin(Longitude),
						                     FMath::Sin(Latitude));
						const FVector Local = Normal * Radius + FVector(0.0, 0.0, ZOffset);
						AddVertex(Center + Rotation.RotateVector(Local), Rotation.RotateVector(Normal), Color);
					}
				}
			}

			for (int32 Ring = 0; Ring + 1 < RingStarts.Num(); ++Ring)
			{
				for (int32 Side = 0; Side < Sides; ++Side)
				{
					const int32 A = RingStarts[Ring] + Side;
					const int32 B = RingStarts[Ring] + Side + 1;
					const int32 C = RingStarts[Ring + 1] + Side + 1;
					const int32 D = RingStarts[Ring + 1] + Side;

					// Outward from the axis, which is right for the caps and the band alike.
					const FVector QuadCenter = (Positions[A] + Positions[B] + Positions[C] + Positions[D]) * 0.25;
					const FVector Axial = Rotation.GetAxisZ() * FMath::Clamp(
						(QuadCenter - Center) | Rotation.GetAxisZ(), -CylinderHalf, CylinderHalf);
					const FVector Outward = QuadCenter - (Center + Axial);

					AddTriangle(A, B, C, Outward);
					AddTriangle(A, C, D, Outward);
				}
			}
		}
	};

	class FMGCollisionDebugSceneProxy final : public FPrimitiveSceneProxy
	{
	public:
		FMGCollisionDebugSceneProxy(const UMGCollisionDebugComponent* Component, const FMGCollisionDebugFrame& InFrame)
			: FPrimitiveSceneProxy(Component)
			, Frame(InFrame)
		{
			if (UMaterialInterface* Material = Component->GetVolumeMaterial())
			{
				MaterialProxy     = Material->GetRenderProxy();
				MaterialRelevance = Material->GetRelevance_Concurrent(GetScene().GetShaderPlatform());
			}
			bWillEverBeLit = false;
		}

		virtual SIZE_T GetTypeHash() const override
		{
			static size_t UniquePointer;
			return reinterpret_cast<size_t>(&UniquePointer);
		}

		virtual uint32 GetMemoryFootprint() const override
		{
			return static_cast<uint32>(sizeof(*this)) + GetAllocatedSize();
		}

		void SetFrame_RenderThread(FMGCollisionDebugFrame&& InFrame)
		{
			Frame = MoveTemp(InFrame);
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily,
		                                    const uint32 VisibilityMap, FMeshElementCollector& Collector) const override
		{
			const bool bHasVolumes = MaterialProxy && (!Frame.Solids.IsEmpty() || !Frame.Triangles.IsEmpty());

			for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
			{
				if (!(VisibilityMap & (1 << ViewIndex)))
				{
					continue;
				}

				if (bHasVolumes)
				{
					const FVector Origin = !Frame.Solids.IsEmpty() ? Frame.Solids[0].Location : Frame.Triangles[0].A;

					FDynamicMeshBuilder Builder(Views[ViewIndex]->GetFeatureLevel());
					FVolumeTriangulator Triangulator(Builder, Origin);
					for (const FMGCollisionDebugFrame::FTriangle& Triangle : Frame.Triangles)
					{
						Triangulator.AddSurface(Triangle);
					}
					// Solids after surfaces: a body draws over the trail it is leaving.
					for (const FMGCollisionDebugFrame::FSolid& Solid : Frame.Solids)
					{
						Triangulator.AddSolid(Solid);
					}

					if (Triangulator.HasTriangles())
					{
						Builder.GetMesh(FTranslationMatrix(Origin), MaterialProxy, SDPG_World,
							/*bDisableBackfaceCulling=*/false, /*bReceivesDecals=*/false, ViewIndex, Collector);
					}
				}

				// The debug PDI, which is what the world's line batchers draw through.
				FPrimitiveDrawInterface* PDI = Collector.GetDebugPDI(ViewIndex);
				for (const FMGCollisionDebugFrame::FLine& Line : Frame.Lines)
				{
					PDI->DrawTranslucentLine(Line.Start, Line.End, Line.Color, SDPG_World, Line.Thickness, 0.f, true);

					FLinearColor Through = Line.Color;
					Through.A *= MGCollisionDebugRender::XRayLineOpacity;
					PDI->DrawTranslucentLine(Line.Start, Line.End, Through, SDPG_Foreground, Line.Thickness, 0.f, true);
				}
			}
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Result;
			Result.bDrawRelevance     = IsShown(View);
			Result.bDynamicRelevance  = true;
			Result.bShadowRelevance   = false;
			Result.bRenderInMainPass  = true;
			MaterialRelevance.SetPrimitiveViewRelevance(Result);

			// Lines are translucent whether or not there is a material.
			Result.bNormalTranslucency    = true;
			Result.bSeparateTranslucency  = true;
			return Result;
		}

		uint32 GetAllocatedSize() const
		{
			return static_cast<uint32>(FPrimitiveSceneProxy::GetAllocatedSize()
				+ Frame.Solids.GetAllocatedSize() + Frame.Lines.GetAllocatedSize()
				+ Frame.Triangles.GetAllocatedSize() + Frame.Labels.GetAllocatedSize());
		}

	private:
		FMGCollisionDebugFrame      Frame;
		const FMaterialRenderProxy* MaterialProxy = nullptr;
		FMaterialRelevance          MaterialRelevance;
	};
}

#endif // UE_ENABLE_DEBUG_DRAWING

UMGCollisionDebugComponent::UMGCollisionDebugComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
	Mobility = EComponentMobility::Movable;

	SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	SetGenerateOverlapEvents(false);
	CastShadow      = false;
	bSelectable     = false;
	bReceivesDecals = false;
	bUseAsOccluder  = false;
}

void UMGCollisionDebugComponent::OnRegister()
{
	Super::OnRegister();

#if UE_ENABLE_DEBUG_DRAWING
	if (!VolumeMaterial)
	{
		VolumeMaterial = LoadObject<UMaterialInterface>(nullptr, MGCollisionDebugRender::VolumeMaterialPath,
			nullptr, LOAD_NoWarn | LOAD_Quiet);

		static bool bWarned = false;
		if (!VolumeMaterial && !bWarned)
		{
			bWarned = true;
			UE_LOG(LogMontageGraph, Warning,
				TEXT("Collision debug: %s is missing (not cooked?) — drawing outlines only."),
				MGCollisionDebugRender::VolumeMaterialPath);
		}
	}

	GameLabelsHandle = UDebugDrawService::Register(TEXT("Game"),
		FDebugDrawDelegate::CreateUObject(this, &UMGCollisionDebugComponent::DrawLabels, false));
	EditorLabelsHandle = UDebugDrawService::Register(TEXT("Editor"),
		FDebugDrawDelegate::CreateUObject(this, &UMGCollisionDebugComponent::DrawLabels, true));
#endif
}

void UMGCollisionDebugComponent::OnUnregister()
{
#if UE_ENABLE_DEBUG_DRAWING
	UDebugDrawService::Unregister(GameLabelsHandle);
	UDebugDrawService::Unregister(EditorLabelsHandle);
	GameLabelsHandle.Reset();
	EditorLabelsHandle.Reset();
#endif

	Super::OnUnregister();
}

void UMGCollisionDebugComponent::Submit(const FMGCollisionDebugFrame& InFrame)
{
	if (InFrame.IsEmpty() && Frame.IsEmpty())
	{
		return;
	}

	Frame.Reset();
	Frame.Append(InFrame);
	bFrameDirty = true;
	MarkRenderDynamicDataDirty();
}

FPrimitiveSceneProxy* UMGCollisionDebugComponent::CreateSceneProxy()
{
#if UE_ENABLE_DEBUG_DRAWING
	bFrameDirty = false;
	return new FMGCollisionDebugSceneProxy(this, Frame);
#else
	return nullptr;
#endif
}

void UMGCollisionDebugComponent::SendRenderDynamicData_Concurrent()
{
	Super::SendRenderDynamicData_Concurrent();

#if UE_ENABLE_DEBUG_DRAWING
	if (SceneProxy && bFrameDirty)
	{
		bFrameDirty = false;
		FMGCollisionDebugSceneProxy* Proxy = static_cast<FMGCollisionDebugSceneProxy*>(SceneProxy);
		ENQUEUE_RENDER_COMMAND(MGCollisionDebugFrame)(
			[Proxy, NewFrame = Frame](FRHICommandListImmediate&) mutable
			{
				Proxy->SetFrame_RenderThread(MoveTemp(NewFrame));
			});
	}
#endif
}

FBoxSphereBounds UMGCollisionDebugComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	// Everywhere, like the line batchers: what it draws moves every frame and must never be culled.
	return FBoxSphereBounds(FVector::ZeroVector, FVector(HALF_WORLD_MAX), HALF_WORLD_MAX);
}

void UMGCollisionDebugComponent::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	if (VolumeMaterial)
	{
		OutMaterials.Add(VolumeMaterial);
	}
}

void UMGCollisionDebugComponent::DrawLabels(UCanvas* Canvas, APlayerController* PlayerController, const bool bEditorPass)
{
#if UE_ENABLE_DEBUG_DRAWING
	if (!Canvas || !Canvas->SceneView || Frame.Labels.IsEmpty())
	{
		return;
	}

	// The service is global: every viewport of every world calls every delegate.  Draw only into views of
	// this component's world, and only once per viewport — one showing both Game and Editor (simulate)
	// draws from the Game pass.
	const FSceneViewFamily* Family = Canvas->SceneView->Family;
	if (!Family || !Family->Scene || Family->Scene->GetWorld() != GetWorld()
		|| (bEditorPass && Family->EngineShowFlags.Game))
	{
		return;
	}

	UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
	if (!Font)
	{
		return;
	}

	const FFontRenderInfo RenderInfo = Canvas->CreateFontRenderInfo(/*bClipText=*/true, /*bEnableShadow=*/true);
	for (const FMGCollisionDebugFrame::FLabel& Label : Frame.Labels)
	{
		const FVector Screen = Canvas->Project(Label.Location);
		if (Screen.Z <= 0.0)
		{
			continue; // behind the camera
		}

		float Width = 0.f;
		float Height = 0.f;
		Canvas->TextSize(Font, Label.Text, Width, Height);
		Canvas->SetDrawColor(Label.Color.GetClamped().ToFColor(true));
		Canvas->DrawText(Font, Label.Text, Screen.X - Width * 0.5f, Screen.Y - Height - 6.f, 1.f, 1.f, RenderInfo);
	}
#endif
}
