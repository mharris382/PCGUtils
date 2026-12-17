// Copyright Max Harris

#include "ComponentsEditor/PCGPathVisualizerLibrary.h"

#include "Components/PCGPathProviderComponent.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "GameFramework/Actor.h"
#include "SceneManagement.h"

IMPLEMENT_HIT_PROXY(HPCGPathProviderProxy, HComponentVisProxy)

namespace PCGPathVisualizerLibrary
{
	bool ShouldDraw(const USceneComponent* Component)
	{
		if (!Component || !Component->IsVisibleInEditor())
		{
			return false;
		}
		const AActor* Owner = Component->GetOwner();
		return !Owner || !Owner->IsHiddenEd();
	}

	void DrawPolyline(FPrimitiveDrawInterface* PDI, const FTransform& ToWorld, TConstArrayView<FVector> Points, bool bClosed,
		const FLinearColor& Color, float Thickness, uint8 DepthPriority)
	{
		const int32 Num = Points.Num();
		if (Num < 2)
		{
			return;
		}
		const int32 SegmentCount = bClosed ? Num : Num - 1;
		FVector Previous = ToWorld.TransformPosition(Points[0]);
		for (int32 Index = 0; Index < SegmentCount; ++Index)
		{
			const FVector Next = ToWorld.TransformPosition(Points[(Index + 1) % Num]);
			PDI->DrawLine(Previous, Next, Color, DepthPriority, Thickness);
			Previous = Next;
		}
	}

	void DrawPoints(FPrimitiveDrawInterface* PDI, const FTransform& ToWorld, TConstArrayView<FVector> Points, const FLinearColor& Color, float Size,
		uint8 DepthPriority)
	{
		for (const FVector& Point : Points)
		{
			PDI->DrawPoint(ToWorld.TransformPosition(Point), Color, Size, DepthPriority);
		}
	}

	void SelectComponentFromClick(UActorComponent* Component, const FViewportClick& Click)
	{
		if (!GEditor || !Component)
		{
			return;
		}
		const bool bAddToSelection = Click.IsControlDown() || Click.IsShiftDown();
		const bool bToggleSelection = Click.IsControlDown();
		const bool bShouldSelect = !(bToggleSelection && Component->IsSelectedInEditor());

		if (!bAddToSelection)
		{
			GEditor->SelectNone(/*bNoteSelectionChange=*/false, /*bDeselectBSPSurfs=*/true, /*WarnAboutManyActors=*/false);
		}
		if (bShouldSelect)
		{
			if (AActor* Owner = Component->GetOwner())
			{
				GEditor->SelectActor(Owner, /*bInSelected=*/true, /*bNotify=*/false, /*bSelectEvenIfHidden=*/true);
			}
		}
		GEditor->SelectComponent(Component, bShouldSelect, /*bNotify=*/false, /*bSelectEvenIfHidden=*/false);
		GEditor->NoteSelectionChange();
	}
}

void FPCGPathProviderComponentVisualizer::DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI)
{
	const UPCGPathProviderComponent* PathComponent = Cast<UPCGPathProviderComponent>(Component);
	if (!PathComponent || !PCGPathVisualizerLibrary::ShouldDraw(PathComponent))
	{
		return;
	}

	TArray<FPCGPathVisualization> Polylines;
	PathComponent->GetPathVisualization(Polylines);
	if (Polylines.IsEmpty())
	{
		return;
	}

	const FTransform& ToWorld = PathComponent->GetComponentTransform();
	const bool bSelected = PathComponent->IsSelectedInEditor();
	const float PathThickness = bSelected ? 2.0f : 0.0f;
	constexpr float PointSize = 8.0f;

	// Every line and dot carries the proxy, so clicking anywhere on the drawing selects the component.
	PDI->SetHitProxy(new HPCGPathProviderProxy(PathComponent));
	for (const FPCGPathVisualization& Polyline : Polylines)
	{
		const bool bFrame = Polyline.Role == EPCGPathVisualizationRole::Frame;
		PCGPathVisualizerLibrary::DrawPolyline(PDI, ToWorld, Polyline.Points, Polyline.bClosed, PathComponent->GetEditorColor(Polyline.Role),
			bFrame ? 0.0f : PathThickness, bFrame ? SDPG_World : SDPG_Foreground);
		if (Polyline.bAlwaysDrawPoints || (!bFrame && PathComponent->ShouldDrawPoints()))
		{
			PCGPathVisualizerLibrary::DrawPoints(PDI, ToWorld, Polyline.Points, PathComponent->EditorPointColor, PointSize, SDPG_Foreground);
		}
	}
	PDI->SetHitProxy(nullptr);
}

bool FPCGPathProviderComponentVisualizer::VisProxyHandleClick(FEditorViewportClient* InViewportClient, HComponentVisProxy* VisProxy,
	const FViewportClick& Click)
{
	if (!VisProxy || !VisProxy->IsA(HPCGPathProviderProxy::StaticGetType()))
	{
		return false;
	}
	UPCGPathProviderComponent* Component = const_cast<UPCGPathProviderComponent*>(Cast<UPCGPathProviderComponent>(VisProxy->Component.Get()));
	if (!Component)
	{
		return false;
	}
	EditedComponent = Component;
	PCGPathVisualizerLibrary::SelectComponentFromClick(Component, Click);
	return true;
}

void FPCGPathProviderComponentVisualizer::EndEditing()
{
	EditedComponent.Reset();
}

UActorComponent* FPCGPathProviderComponentVisualizer::GetEditedComponent() const
{
	return EditedComponent.Get();
}
