// Copyright Max Harris

#include "Target/PCGUtilsPainterTarget.h"

#include "PCGUtilsPainter.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/PCGUtilsDynMeshAttributeHelpers.h"
#include "Target/PCGUtilsPainterPreparedOperation.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsPainterTarget"

namespace PCGUtilsPainterTargetPrivate
{
	using namespace UE::Geometry;

	/**
	 * Evaluates the Painter at every corner of VertexID and writes the colour elements there. Corners that shared an
	 * element and now differ get elements of their own, so no triangle's colour bleeds into the next. With
	 * SelectedTriangleIDs only the corners in those triangles are evaluated; the others keep the colour they have.
	 */
	void PaintVertexCorners(const FPCGUtilsPainterPreparedOperation& Prepared, const FDynamicMesh3& Mesh,
		FDynamicMeshColorOverlay& Overlay, int32 VertexID, const TSet<int32>* SelectedTriangleIDs, bool bCanSplit,
		TFunctionRef<void(const FPCGUtilsDynMeshPainterValue& Value, FVector4f& InOutColor)> Resolve)
	{
		struct FCorner { int32 TriangleID; int32 Corner; int32 OldElement; FVector4f Color; };
		TArray<FCorner, TInlineAllocator<16>> Corners;
		bool bAnySelected = false;
		// A Painter that does not use the triangle gives every corner of the vertex the same value.
		TOptional<FPCGUtilsDynMeshPainterValue> VertexValue;
		const bool bUsesTriangles = Prepared.UsesTriangles();
		Mesh.EnumerateVertexTriangles(VertexID, [&](int32 TriangleID)
		{
			if (!Overlay.IsSetTriangle(TriangleID)) { return; }
			const int32 Corner = Mesh.GetTriangle(TriangleID).IndexOf(VertexID);
			const int32 Element = Overlay.GetTriangle(TriangleID)[Corner];
			FVector4f Color = Overlay.GetElement(Element);
			if (!SelectedTriangleIDs || SelectedTriangleIDs->Contains(TriangleID))
			{
				if (!bUsesTriangles && !VertexValue) { VertexValue = Prepared.Evaluate(VertexID); }
				Resolve(bUsesTriangles ? Prepared.Evaluate(VertexID, TriangleID) : *VertexValue, Color);
				bAnySelected = true;
			}
			Corners.Add({ TriangleID, Corner, Element, Color });
		});

		if (!bAnySelected) { return; }

		// One entry per different result of each old element. The first keeps the element, the others get new ones.
		struct FWritten { int32 OldElement; int32 Element; FVector4f Color; bool bMixed; };
		TArray<FWritten, TInlineAllocator<8>> Written;
		for (const FCorner& Corner : Corners)
		{
			FWritten* First = Written.FindByPredicate([&Corner](const FWritten& Entry) { return Entry.OldElement == Corner.OldElement; });
			const FWritten* Same = Written.FindByPredicate([&Corner](const FWritten& Entry)
			{
				return Entry.OldElement == Corner.OldElement && Entry.Color == Corner.Color;
			});
			if (!First)
			{
				Written.Add({ Corner.OldElement, Corner.OldElement, Corner.Color, false });
				continue;
			}
			if (!Same && !bCanSplit)
			{
				First->bMixed = true;
				continue;
			}
			const int32 Element = Same ? Same->Element : Overlay.AppendElement(Corner.Color);
			if (!Same) { Written.Add({ Corner.OldElement, Element, Corner.Color, false }); }
			if (Element != Corner.OldElement)
			{
				FIndex3i Elements = Overlay.GetTriangle(Corner.TriangleID);
				Elements[Corner.Corner] = Element;
				Overlay.SetTriangle(Corner.TriangleID, Elements);
			}
		}

		for (const FWritten& Entry : Written)
		{
			FVector4f Color = Entry.Color;
			if (Entry.bMixed)
			{
				// One element for corners that disagree: it takes the vertex's own value.
				Color = Overlay.GetElement(Entry.OldElement);
				Resolve(Prepared.Evaluate(VertexID), Color);
			}
			Overlay.SetElement(Entry.Element, Color);
		}
	}

	/** Creates and prepares Painter's operation against Target's canonical mesh. Null after logging why not. */
	TUniquePtr<FPCGUtilsPainterPreparedOperation> PrepareForTarget(
		FPCGUtilsPainterTarget& Target, const UPCGUtilsDynMeshPainterFactoryData* Painter, FPCGContext* Context)
	{
		if (!Painter)
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("NoPainter", "Painter execution was given no Painter."), Context);
			return nullptr;
		}

		FDynamicMesh3* Mesh = Target.IsValid() ? Target.GetCanonicalMesh() : nullptr;
		if (!Mesh)
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("NoCanonicalMesh", "Painter execution has no canonical mesh for its target."), Context);
			return nullptr;
		}

		// One context construction for every target type: the canonical mesh is always available, and so is a
		// UPCGDynamicMeshData view of it. `bIsNativeDynMeshTarget` is the only thing that varies — Painter by
		// Vertex ID rejects a target where it is false. The lifecycle (create, Initialize, Prepare) and the shared
		// sample definition live in FPCGUtilsPainterPreparedOperation, which the DynMesh vertex value modifier uses too.
		TUniquePtr<FPCGUtilsPainterPreparedOperation> Prepared = MakeUnique<FPCGUtilsPainterPreparedOperation>(
			Target.GetCanonicalMeshData(), *Mesh, Target.GetLocalToWorld(),
			Target.GetDataSetIndex(), Target.GetDataSetCount(), Target.IsNativeDynMeshTarget());
		if (!Prepared->Prepare(Painter, Context))
		{
			return nullptr;
		}
		return Prepared;
	}
}

namespace PCGUtilsPainter
{
	bool EvaluatePainterGraph(
		FPCGUtilsPainterTarget& Target,
		const UPCGUtilsDynMeshPainterFactoryData* Painter,
		const TSet<int32>* SelectedVertexIDs,
		FPCGContext* Context,
		TFunctionRef<void(int32 VertexID, const FPCGUtilsDynMeshPainterValue& Value)> OnValue)
	{
		const TUniquePtr<FPCGUtilsPainterPreparedOperation> Prepared =
			PCGUtilsPainterTargetPrivate::PrepareForTarget(Target, Painter, Context);
		if (!Prepared)
		{
			return false;
		}

		for (const int32 VertexID : Target.GetCanonicalMesh()->VertexIndicesItr())
		{
			if (SelectedVertexIDs && !SelectedVertexIDs->Contains(VertexID))
			{
				continue;
			}
			OnValue(VertexID, Prepared->Evaluate(VertexID));
		}

		return true;
	}

	bool EvaluatePainterGraphOntoTarget(
		FPCGUtilsPainterTarget& Target,
		const FPCGUtilsPainterGraphEvaluation& Evaluation,
		FPCGContext* Context)
	{
		using namespace UE::Geometry;

		// The overlay is ensured before the Painter initializes, as it always was. A missing Painter or mesh is
		// reported by PrepareForTarget below.
		FDynamicMesh3* Mesh = Target.IsValid() ? Target.GetCanonicalMesh() : nullptr;
		FDynamicMeshColorOverlay* ColorOverlay = nullptr;
		if (Mesh && Evaluation.Painter)
		{
			ColorOverlay = PCGUtilsDynMeshAttributeHelpers::EnsurePrimaryColorOverlay(*Mesh, Evaluation.ConstantBaseColor);
			if (!ColorOverlay)
			{
				PCGLog::LogErrorOnGraph(
					LOCTEXT("NoColorOverlay", "Painter execution could not initialize the primary color overlay."), Context);
				return false;
			}
		}

		const TUniquePtr<FPCGUtilsPainterPreparedOperation> Prepared =
			PCGUtilsPainterTargetPrivate::PrepareForTarget(Target, Evaluation.Painter, Context);
		if (!Prepared)
		{
			return false;
		}

		// Each seam element starts from its own colour, so channels that are not written keep their seams.
		const bool bKeepExisting = Evaluation.BaseColorSource == EPCGUtilsPainterBaseColorSource::CanonicalExisting;
		auto Resolve = [&](const FPCGUtilsDynMeshPainterValue& Value, FVector4f& Color)
		{
			if (!bKeepExisting) { Color = Evaluation.ConstantBaseColor; }
			PCGUtilsDynMeshPainters::ResolveValueToColor(Value, Evaluation.WriteChannels, Color);
		};

		const bool bPerCorner = Evaluation.SelectedTriangleIDs || Prepared->UsesTriangles();
		for (const int32 VertexID : Mesh->VertexIndicesItr())
		{
			if (Evaluation.SelectedVertexIDs && !Evaluation.SelectedVertexIDs->Contains(VertexID))
			{
				continue;
			}
			if (bPerCorner)
			{
				PCGUtilsPainterTargetPrivate::PaintVertexCorners(
					*Prepared, *Mesh, *ColorOverlay, VertexID, Evaluation.SelectedTriangleIDs, Target.CanSplitColorElements(), Resolve);
				continue;
			}
			const FPCGUtilsDynMeshPainterValue Value = Prepared->Evaluate(VertexID);
			PCGUtilsDynMeshAttributeHelpers::ModifyVertexColor(*Mesh, *ColorOverlay, VertexID,
				[&](FVector4f& Color) { Resolve(Value, Color); });
		}
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
