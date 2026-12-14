// Copyright Max Harris

#include "Elements/Deform/PCGTransformDynMesh.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGUtilsCustomVersion.h"
#include "PCGUtilsDynMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshTransformFunctions.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGTransformDynMesh"

namespace PCGTransformDynMeshPrivate
{
	/**
	 * Whether Frame.Inverse() * Local * Frame, composed as FTransforms, is exactly "apply Local in Frame". An FTransform
	 * scales along its own axes before it turns, so the product cannot hold a non-uniform scale along turned axes.
	 */
	bool TransformDynMeshComposesExactly(const FTransform& Frame, const FTransform& Local)
	{
		const bool bFrameScaleUniform = Frame.GetScale3D().AllComponentsEqual(UE_DOUBLE_SMALL_NUMBER);
		if (Frame.GetRotation().IsIdentity(UE_DOUBLE_SMALL_NUMBER))
		{
			return bFrameScaleUniform || Local.GetRotation().IsIdentity(UE_DOUBLE_SMALL_NUMBER);
		}
		return bFrameScaleUniform && Local.GetScale3D().AllComponentsEqual(UE_DOUBLE_SMALL_NUMBER);
	}

	/** Logs one error per non-finite axis of Value, naming the setting, the axis, the value and the input. */
	bool TransformDynMeshCheckFinite(const FVector& Value, const FText& SettingLabel, const TCHAR* const AxisNames[3],
		const FPCGUtilsDynMeshProcessInvocation& Invocation)
	{
		bool bFinite = true;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (!FMath::IsFinite(Value[Axis]))
			{
				PCGLog::LogErrorOnGraph(FText::Format(NSLOCTEXT("PCGTransformDynMesh", "ValueNotFinite",
					"Transform (input {0}): {1} {2} is {3}; it must be a finite number."),
					FText::AsNumber(Invocation.InputIndex), SettingLabel, FText::FromString(AxisNames[Axis]),
					FText::FromString(FString::SanitizeFloat(Value[Axis]))), Invocation.Context);
				bFinite = false;
			}
		}
		return bFinite;
	}
}

FPCGUtilsDynMeshTransformOperation::FPCGUtilsDynMeshTransformOperation()
	: Offset(FVector::ZeroVector, TEXT("TransformOffset"))
	, Rotation(FRotator::ZeroRotator, TEXT("TransformRotation"))
	, Scale(FVector::OneVector, TEXT("TransformScale"))
{
}

void FPCGUtilsDynMeshTransformOperation::SetConstantTransform(const FTransform& Transform)
{
	Offset.Input = EPCGUtilsInputValueType::Constant;
	Offset.Constant = Transform.GetTranslation();
	Rotation.Input = EPCGUtilsInputValueType::Constant;
	Rotation.Constant = Transform.GetRotation().Rotator();
	Scale.Input = EPCGUtilsInputValueType::Constant;
	Scale.Constant = Transform.GetScale3D();
}

void FPCGUtilsDynMeshTransformOperation::SetLegacySpace(const EPCGUtilsDynMeshTransformSpace Space)
{
	PivotAnchor = FVector(0.5);
	switch (Space)
	{
	case EPCGUtilsDynMeshTransformSpace::World:
		// Space's frame was the whole world -> mesh transform, composed into one FTransform.
		Pivot = EPCGUtilsDynMeshTransformPivot::WorldOrigin;
		Orientation = EPCGUtilsDynMeshTransformOrientation::World;
		bLegacySingleTransform = true;
		break;
	case EPCGUtilsDynMeshTransformSpace::BuilderLocal:
		// Space's frame was the Builder frame (the mesh's bounds centre, unturned, on realised data), composed likewise.
		Pivot = EPCGUtilsDynMeshTransformPivot::BuilderOrigin;
		Orientation = EPCGUtilsDynMeshTransformOrientation::BuilderLocal;
		bLegacySingleTransform = true;
		break;
	case EPCGUtilsDynMeshTransformSpace::DynMeshLocal:
		Pivot = EPCGUtilsDynMeshTransformPivot::MeshBounds;
		Orientation = EPCGUtilsDynMeshTransformOrientation::ActorLocal;
		bLegacySingleTransform = false;
		break;
	case EPCGUtilsDynMeshTransformSpace::ActorLocal:
	default:
		Pivot = EPCGUtilsDynMeshTransformPivot::ActorOrigin;
		Orientation = EPCGUtilsDynMeshTransformOrientation::ActorLocal;
		bLegacySingleTransform = false;
		break;
	}
}

FTransform FPCGUtilsDynMeshTransformOperation::BlendFromIdentity(const FTransform& InTransform, const double Weight)
{
	FQuat Rotation = InTransform.GetRotation().GetNormalized();
	if (Rotation.W < 0.0)
	{
		// The same rotation; this sign takes the shortest arc from identity.
		Rotation = -Rotation;
	}
	FVector Axis;
	double Angle = 0.0;
	Rotation.ToAxisAndAngle(Axis, Angle);
	const FQuat Blended = FMath::IsNearlyZero(Angle) ? FQuat::Identity : FQuat(Axis, Angle * Weight);
	return FTransform(Blended, InTransform.GetTranslation() * Weight,
		FVector::OneVector + (InTransform.GetScale3D() - FVector::OneVector) * Weight);
}

bool FPCGUtilsDynMeshTransformOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	using namespace UE::Geometry;
	using namespace PCGTransformDynMeshPrivate;

	if (!Invocation.MeshData)
	{
		return false;
	}
	UDynamicMesh* TargetMesh = Invocation.MeshData->GetMutableDynamicMesh();
	if (!TargetMesh)
	{
		return false;
	}

	// Transform never changes topology, so any selection that was valid on the way in is still valid on the
	// way out. Do not clear it merely because vertex positions moved.
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Preserve;

	// The operation is shared across inputs, so per-input values are resolved into locals. Each setting is read and
	// reported on its own, so a graph with two bad attributes names both.
	const UPCGDynamicMeshData* Source = Invocation.SourceMeshData ? Invocation.SourceMeshData : Invocation.MeshData;
	const FText OffsetLabel = LOCTEXT("OffsetLabel", "Offset");
	const FText RotationLabel = LOCTEXT("RotationLabel", "Rotation");
	const FText ScaleLabel = LOCTEXT("ScaleLabel", "Scale");
	FVector OffsetValue = FVector::ZeroVector;
	FRotator RotationValue = FRotator::ZeroRotator;
	FVector ScaleValue = FVector::OneVector;
	bool bValuesRead = true;
	FText Error;
	if (!Offset.TryReadDataValue(Source, OffsetValue, Error, OffsetLabel, Invocation.InputIndex))
	{
		PCGLog::LogErrorOnGraph(Error, Invocation.Context);
		bValuesRead = false;
	}
	if (!Rotation.TryReadDataValue(Source, RotationValue, Error, RotationLabel, Invocation.InputIndex))
	{
		PCGLog::LogErrorOnGraph(Error, Invocation.Context);
		bValuesRead = false;
	}
	if (!Scale.TryReadDataValue(Source, ScaleValue, Error, ScaleLabel, Invocation.InputIndex))
	{
		PCGLog::LogErrorOnGraph(Error, Invocation.Context);
		bValuesRead = false;
	}
	if (!bValuesRead)
	{
		return false;
	}

	static const TCHAR* const VectorAxes[3] = { TEXT("X"), TEXT("Y"), TEXT("Z") };
	static const TCHAR* const RotatorAxes[3] = { TEXT("Roll"), TEXT("Pitch"), TEXT("Yaw") };
	bool bFinite = TransformDynMeshCheckFinite(OffsetValue, OffsetLabel, VectorAxes, Invocation);
	bFinite &= TransformDynMeshCheckFinite(FVector(RotationValue.Roll, RotationValue.Pitch, RotationValue.Yaw), RotationLabel, RotatorAxes, Invocation);
	bFinite &= TransformDynMeshCheckFinite(ScaleValue, ScaleLabel, VectorAxes, Invocation);
	if (!bFinite)
	{
		return false;
	}

	// Scale, then Rotation, then Offset, all in the frame Pivot and Orientation resolve to.
	const FTransform Local(RotationValue, OffsetValue, ScaleValue);
	if (Local.Equals(FTransform::Identity))
	{
		return true;
	}

	const bool bWholeMesh = !Invocation.SelectionData;
	const FDynamicMesh3& Unmoved = *TargetMesh->GetMeshPtr();
	const FPCGUtilsDynMeshTransformTarget Target = bWholeMesh
		? PCGUtilsDynMeshInlineTransforms::TargetFromWholeMesh(Unmoved)
		: PCGUtilsDynMeshInlineTransforms::TargetFromSelection(Unmoved, Invocation.SelectionData->GetSelection());
	if (Target.Vertices.IsEmpty())
	{
		return true;
	}

	// Pivot and Orientation are resolved by the shared inline-transform resolver, which reads only these four fields.
	FPCGUtilsDynMeshInlineTransform FrameSettings;
	FrameSettings.bEnabled = true;
	FrameSettings.Pivot = Pivot;
	FrameSettings.PivotAnchor = PivotAnchor;
	FrameSettings.Orientation = Orientation;
	FrameSettings.TangentReference = TangentReference;
	FPCGUtilsDynMeshTransformFrames Frames;
	Frames.bHasBuilderFrame = Invocation.bHasBuilderFrame;
	Frames.BuilderFrame = Invocation.BuilderFrame;
	if (Pivot == EPCGUtilsDynMeshTransformPivot::WorldOrigin || Orientation == EPCGUtilsDynMeshTransformOrientation::World)
	{
		// Only resolved when used: it warns when the mesh has no target actor.
		Frames.ActorTransform = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
			Invocation.Context, Invocation.MeshData, /*bConvertToLocalSpace=*/true);
	}
	TArray<FPCGUtilsDynMeshTransformGroup> Groups;
	FString Note;
	PCGUtilsDynMeshInlineTransforms::ResolveGroups(Unmoved, Target, FrameSettings, Frames, Groups, &Note);
	if (!Note.IsEmpty())
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("FrameNote", "Transform (input {0}): {1}."),
			FText::AsNumber(Invocation.InputIndex), FText::FromString(Note)), Invocation.Context);
	}
	if (Groups.IsEmpty())
	{
		return true;
	}

	// One FTransform per group where that is exact (every frame that is not turned, and any frame with a uniform Scale),
	// or where the node was saved doing so. Otherwise each vertex goes into the frame, is transformed and comes back.
	const auto ComposesInFrame = [this, &Local](const FTransform& Frame)
	{
		return bLegacySingleTransform || TransformDynMeshComposesExactly(Frame, Local);
	};
	// UE composes left-to-right, so this reads in application order: into the frame, transform, back out.
	const auto ComposeInFrame = [](const FTransform& Frame, const FTransform& InLocal)
	{
		return Frame.Inverse() * InLocal * Frame;
	};

	const bool bWeighted = IsVertexScaleEnabled();
	const bool bSingleGroup = Groups.Num() == 1;
	if (bSingleGroup && bWholeMesh)
	{
		// The whole shape moved, so the Builder frame should move with it. Not for a weighted transform, where only part
		// of it reached most vertices. Where the composition is not exact this is the nearest single transform.
		if (!bWeighted)
		{
			OutOutcome.GeometryTransform = ComposeInFrame(Groups[0].Frame, Local);
		}
	}
	// Only part of the mesh moving, or each island moving on its own, says nothing about where the subtree as a whole
	// now sits - so the Builder frame is deliberately left where it is.

	if (!bWeighted && bSingleGroup && ComposesInFrame(Groups[0].Frame))
	{
		const FTransform EffectiveTransform = ComposeInFrame(Groups[0].Frame, Local);
		if (bWholeMesh)
		{
			UGeometryScriptLibrary_MeshTransformFunctions::TransformMesh(
				TargetMesh, EffectiveTransform, bFixOrientationForNegativeScale);
			return true;
		}

		FGeometryScriptMeshSelection Selection;
		Selection.SetSelection(Invocation.SelectionData->GetSelection());
		UGeometryScriptLibrary_MeshTransformFunctions::TransformMeshSelection(
			TargetMesh, Selection, EffectiveTransform);

		if (bRecomputeSelectionNormals)
		{
			TargetMesh->EditMesh([&Selection](FDynamicMesh3& Mesh)
			{
				if (!Mesh.HasAttributes() || !Mesh.Attributes()->PrimaryNormals())
				{
					return;
				}
				TSet<int32> AffectedTriangles;
				Selection.ProcessByVertexID(Mesh, [&Mesh, &AffectedTriangles](int32 VertexID)
				{
					for (const int32 TriangleID : Mesh.VtxTrianglesItr(VertexID)) { AffectedTriangles.Add(TriangleID); }
				}, false);
				FMeshNormals::RecomputeOverlayTriNormals(
					Mesh, AffectedTriangles.Array(), /*bAreaWeighted=*/true, /*bAngleWeighted=*/true);
			});
		}
		return true;
	}

	// Vertex by vertex: a per-vertex blend (Vertex Scale), several groups (Individual Origins, Individual Normals), or a
	// frame whose transform one FTransform cannot hold. Positions are set directly, so normals are recomputed.
	PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues Weights;
	if (bWeighted && !EvaluateVertexScale(Invocation, Unmoved, &Target.Vertices, Weights))
	{
		return false;
	}
	const bool bRecomputeNormals = bWholeMesh || bRecomputeSelectionNormals;
	// A mirroring Scale turns every triangle inside out, whichever frame it is in. A weighted one may not mirror every
	// vertex, so Fix Orientation does not apply there.
	const bool bReverseOrientation = bWholeMesh && !bWeighted && bFixOrientationForNegativeScale &&
		ScaleValue.X * ScaleValue.Y * ScaleValue.Z < 0.0;
	TargetMesh->EditMesh([&](FDynamicMesh3& Mesh)
	{
		TSet<int32> AffectedTriangles;
		for (const FPCGUtilsDynMeshTransformGroup& Group : Groups)
		{
			const FTransform& Frame = Group.Frame;
			const bool bCompose = ComposesInFrame(Frame);
			const FTransform Composed = bCompose && !bWeighted ? ComposeInFrame(Frame, Local) : FTransform::Identity;
			for (const int32 VertexID : Group.Vertices)
			{
				if (!Mesh.IsVertex(VertexID))
				{
					continue;
				}
				const double Weight = bWeighted ? Weights.Apply(VertexID, 1.0) : 1.0;
				if (Weight == 0.0)
				{
					continue;
				}
				// Blended in the frame, so the pivot is the node's resolved pivot for every weight.
				const FTransform VertexLocal = bWeighted ? BlendFromIdentity(Local, Weight) : Local;
				const FVector Position(Mesh.GetVertex(VertexID));
				FVector Moved;
				if (bCompose)
				{
					Moved = (bWeighted ? ComposeInFrame(Frame, VertexLocal) : Composed).TransformPosition(Position);
				}
				else
				{
					// One transform at a time, never composed: FTransform cannot hold the shear a non-uniform scale in a
					// turned frame needs.
					Moved = Frame.TransformPosition(VertexLocal.TransformPosition(Frame.InverseTransformPosition(Position)));
				}
				Mesh.SetVertex(VertexID, FVector3d(Moved));
				if (bRecomputeNormals && !bWholeMesh)
				{
					for (const int32 TriangleID : Mesh.VtxTrianglesItr(VertexID)) { AffectedTriangles.Add(TriangleID); }
				}
			}
		}
		if (bReverseOrientation)
		{
			Mesh.ReverseOrientation(/*bFlipNormals=*/true);
		}
		if (!bRecomputeNormals)
		{
			return;
		}
		if (Mesh.HasAttributes() && Mesh.Attributes()->PrimaryNormals())
		{
			if (bWholeMesh)
			{
				FMeshNormals::QuickRecomputeOverlayNormals(Mesh);
			}
			else
			{
				FMeshNormals::RecomputeOverlayTriNormals(Mesh, AffectedTriangles.Array(), /*bAreaWeighted=*/true, /*bAngleWeighted=*/true);
			}
		}
		else if (bWholeMesh && Mesh.HasVertexNormals())
		{
			FMeshNormals::QuickComputeVertexNormals(Mesh);
		}
	});
	return true;
}

UPCGTransformDynMeshSettings::UPCGTransformDynMeshSettings()
	: Offset(FVector::ZeroVector, TEXT("TransformOffset"))
	, Rotation(FRotator::ZeroRotator, TEXT("TransformRotation"))
	, Scale(FVector::OneVector, TEXT("TransformScale"))
{
}

#if WITH_EDITOR
FText UPCGTransformDynMeshSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "DynMesh | Transform");
}

FText UPCGTransformDynMeshSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Moves, turns and scales a DynMesh, or only the vertices covered by a DynMesh Selection or connected "
		"Selector. Offset, Rotation and Scale are each a constant or a value read per input from @Data, applied "
		"about Pivot along Orientation. Connect a DynMesh Builder instead and this node produces a Builder: the "
		"transform is recorded and applied per seed when the Builder is realized, and Builder Local Origin with "
		"Builder Local orientation then transforms each shape about its own placement pivot.");
}

EPCGChangeType UPCGTransformDynMeshSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	const FName Member = PropertyChangedEvent.GetMemberPropertyName();
	if (Member == GET_MEMBER_NAME_CHECKED(UPCGTransformDynMeshSettings, Offset)
		|| Member == GET_MEMBER_NAME_CHECKED(UPCGTransformDynMeshSettings, Rotation)
		|| Member == GET_MEMBER_NAME_CHECKED(UPCGTransformDynMeshSettings, Scale))
	{
		// Switching between Constant and @Data decides whether the main pin accepts Builders.
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

FText UPCGTransformDynMeshSettings::GetBuilderInputRejectionReason() const
{
	// The Vertex Scale Painter reason (from the base) ranks first, as it always did on this node.
	const FText VertexScaleReason = Super::GetBuilderInputRejectionReason();
	if (!VertexScaleReason.IsEmpty())
	{
		return VertexScaleReason;
	}
	// One reason per setting, so the message names the one to change.
	if (!Offset.IsConstant())
	{
		return LOCTEXT("BuilderRejectedOffset", "Transform reads Offset from @Data, and a Builder has no @Data until it is realized. Realize the Builder first, or set Offset to Constant.");
	}
	if (!Rotation.IsConstant())
	{
		return LOCTEXT("BuilderRejectedRotation", "Transform reads Rotation from @Data, and a Builder has no @Data until it is realized. Realize the Builder first, or set Rotation to Constant.");
	}
	if (!Scale.IsConstant())
	{
		return LOCTEXT("BuilderRejectedScale", "Transform reads Scale from @Data, and a Builder has no @Data until it is realized. Realize the Builder first, or set Scale to Constant.");
	}
	return FText::GetEmpty();
}

void UPCGTransformDynMeshSettings::PostLoad()
{
	Super::PostLoad();
	if (HasAnyFlags(RF_ClassDefaultObject) ||
		GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) >= FPCGUtilsCustomVersion::TransformDynMeshShorthands)
	{
		return;
	}
	ApplyLegacyTransformLoad(Transform_DEPRECATED, Space_DEPRECATED);
	UE_LOG(LogPCGUtilsDynMesh, Log,
		TEXT("Transform '%s': migrated Transform to Offset %s, Rotation %s, Scale %s (Constant) and Space %s to Pivot %s, Orientation %s%s."),
		*GetPathName(), *Offset.Constant.ToString(), *Rotation.Constant.ToString(), *Scale.Constant.ToString(),
		*UEnum::GetValueAsString(Space_DEPRECATED), *UEnum::GetValueAsString(Pivot), *UEnum::GetValueAsString(Orientation),
		bLegacySingleTransform ? TEXT(", Single Transform (Legacy) on") : TEXT(""));

	// The node is the settings' outer; its pins are serialized before any object in the package is post-loaded. Each
	// lost wire is reported on its own, with the pins that replace it.
	const UPCGNode* Node = Cast<UPCGNode>(GetOuter());
	if (Node && Node->IsInputPinConnected(FName(TEXT("Transform"))))
	{
		UE_LOG(LogPCGUtilsDynMesh, Warning,
			TEXT("Transform '%s': the Transform override pin was connected. One transform cannot feed three settings, so that wire is gone: connect Offset, Rotation and Scale instead."),
			*GetPathName());
	}
	if (Node && Node->IsInputPinConnected(FName(TEXT("Space"))))
	{
		UE_LOG(LogPCGUtilsDynMesh, Warning,
			TEXT("Transform '%s': the Space override pin was connected. Space is now Pivot and Orientation, so that wire is gone: connect Pivot and Orientation instead."),
			*GetPathName());
	}
}

void UPCGTransformDynMeshSettings::ApplyLegacyTransformLoad(const FTransform& InTransform, const EPCGUtilsDynMeshTransformSpace InSpace)
{
	// The mapping lives on the operation, which is also what C++ callers of the old Transform + Space use.
	FPCGUtilsDynMeshTransformOperation Legacy;
	Legacy.SetConstantTransform(InTransform);
	Legacy.SetLegacySpace(InSpace);
	Offset.Input = EPCGUtilsInputValueType::Constant;
	Offset.Constant = Legacy.Offset.Constant;
	Rotation.Input = EPCGUtilsInputValueType::Constant;
	Rotation.Constant = Legacy.Rotation.Constant;
	Scale.Input = EPCGUtilsInputValueType::Constant;
	Scale.Constant = Legacy.Scale.Constant;
	Pivot = Legacy.Pivot;
	PivotAnchor = Legacy.PivotAnchor;
	Orientation = Legacy.Orientation;
	bLegacySingleTransform = Legacy.bLegacySingleTransform;
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGTransformDynMeshSettings::CreateProcessOperation(
	FPCGContext* InContext) const
{
	// Every setting the algorithm needs is copied here, while this node is the one executing. Nothing about
	// the operation may be looked up again from whatever context later evaluates it. The shorthands are copied
	// whole: their values are read per mesh when the operation runs.
	TSharedPtr<FPCGUtilsDynMeshTransformOperation> Operation = MakeShared<FPCGUtilsDynMeshTransformOperation>();
	Operation->Offset = Offset;
	Operation->Rotation = Rotation;
	Operation->Scale = Scale;
	Operation->Pivot = Pivot;
	Operation->PivotAnchor = PivotAnchor;
	Operation->Orientation = Orientation;
	Operation->TangentReference = TangentReference;
	Operation->bLegacySingleTransform = bLegacySingleTransform;
	Operation->bFixOrientationForNegativeScale = bFixOrientationForNegativeScale;
	Operation->bRecomputeSelectionNormals = bRecomputeSelectionNormals;
	return Operation;
}

FPCGElementPtr UPCGTransformDynMeshSettings::CreateElement() const
{
	return MakeShared<FPCGTransformDynMeshElement>();
}

#undef LOCTEXT_NAMESPACE
