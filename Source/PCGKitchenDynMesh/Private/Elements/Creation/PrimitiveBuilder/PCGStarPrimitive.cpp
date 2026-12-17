// Copyright Max Harris

#include "Elements/Creation/PrimitiveBuilder/PCGStarPrimitive.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshTransforms.h"
#include "DynamicMeshEditor.h"
#include "PCGUtilsCustomVersion.h"
#include "UDynamicMesh.h"

namespace PCGUtilsStarPrimitive
{
	using namespace UE::Geometry;

	FVector2d FStarGenerator::OutlinePoint(int32 Index) const
	{
		const double Angle = FMath::DegreesToRadians(RotationDegrees) + UE_DOUBLE_PI * Index / Points;
		const double Radius = (Index % 2 == 0) ? OuterRadius : InnerRadius;
		return FVector2d(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
	}

	FMeshShapeGenerator& FStarGenerator::Generate()
	{
		// Triangle winding: GeometryCore's normal is (C - A) x (B - A) (left-handed), so a fan seen from +Z runs
		// clockwise in XY to face +Z. The outline runs counter-clockwise (increasing angle).
		const int32 Outline = 2 * Points;
		const bool bFlat = Height <= 0.0;
		const int32 Rings = bFlat ? 1 : HeightSteps + 2;
		const int32 NumVertices = Rings * Outline + (bFlat ? 1 : 2);
		const int32 NumWallTriangles = bFlat ? 0 : 2 * Outline * (Rings - 1);
		const int32 NumCapTriangles = Outline * (bFlat ? 1 : 2);
		const int32 NumWallElements = bFlat ? 0 : 2 * Outline * Rings;
		const int32 NumCapElements = (Outline + 1) * (bFlat ? 1 : 2);
		SetBufferSizes(NumVertices, NumWallTriangles + NumCapTriangles, NumWallElements + NumCapElements, NumWallElements + NumCapElements);

		TArray<FVector2d> Ring;
		TArray<double> PerimeterAt;
		double Perimeter = 0.0;
		for (int32 Index = 0; Index < Outline; ++Index)
		{
			Ring.Add(OutlinePoint(Index));
		}
		for (int32 Index = 0; Index <= Outline; ++Index)
		{
			PerimeterAt.Add(Perimeter);
			Perimeter += FVector2d::Distance(Ring[Index % Outline], Ring[(Index + 1) % Outline]);
		}
		Perimeter = PerimeterAt[Outline];

		auto RingVertex = [Outline](int32 RingIndex, int32 Index) { return RingIndex * Outline + (Index % Outline); };
		for (int32 RingIndex = 0; RingIndex < Rings; ++RingIndex)
		{
			const double Z = bFlat ? 0.0 : Height * RingIndex / (Rings - 1);
			for (int32 Index = 0; Index < Outline; ++Index)
			{
				SetVertex(RingVertex(RingIndex, Index), FVector3d(Ring[Index].X, Ring[Index].Y, Z));
			}
		}
		const int32 TopCentre = Rings * Outline;
		const int32 BottomCentre = TopCentre + 1;
		SetVertex(TopCentre, FVector3d(0, 0, bFlat ? 0.0 : Height));
		if (!bFlat)
		{
			SetVertex(BottomCentre, FVector3d::Zero());
		}

		int32 Triangle = 0;
		int32 Element = 0;
		// Groups are numbered in the order their faces are made, from 1: walls first (one per column, or one per quad
		// with Per Quad), then the top and bottom caps. Realising a Builder renumbers groups in that same order, so a
		// Builder chain and a realised mesh carry the same IDs. The legacy shared wall group keeps the old layout:
		// every wall group 0, caps 1 and 2.
		int32 NextGroup = 1;
		if (!bFlat)
		{
			// Walls: column Index runs from outline vertex Index to Index + 1. Each column is flat, so it has one normal;
			// every ring holds a left and a right element for it, so tips and notches keep hard edges.
			for (int32 Index = 0; Index < Outline; ++Index)
			{
				const FVector2d Edge = Ring[(Index + 1) % Outline] - Ring[Index];
				const FVector3f Normal = FVector3f(static_cast<float>(Edge.Y), static_cast<float>(-Edge.X), 0.0f).GetSafeNormal();
				const float U0 = static_cast<float>(PerimeterAt[Index] / Perimeter);
				const float U1 = static_cast<float>(PerimeterAt[Index + 1] / Perimeter);
				const int32 ColumnStart = Element;
				const int32 ColumnGroup = (bPolygroupPerQuad || bSharedWallGroup) ? 0 : NextGroup++;
				for (int32 RingIndex = 0; RingIndex < Rings; ++RingIndex)
				{
					const float V = static_cast<float>(RingIndex) / (Rings - 1);
					SetUV(Element, FVector2f(U0, V), RingVertex(RingIndex, Index));
					SetNormal(Element, Normal, RingVertex(RingIndex, Index));
					++Element;
					SetUV(Element, FVector2f(U1, V), RingVertex(RingIndex, Index + 1));
					SetNormal(Element, Normal, RingVertex(RingIndex, Index + 1));
					++Element;
				}
				for (int32 RingIndex = 0; RingIndex + 1 < Rings; ++RingIndex)
				{
					const int32 LoA = RingVertex(RingIndex, Index), LoB = RingVertex(RingIndex, Index + 1);
					const int32 HiA = RingVertex(RingIndex + 1, Index), HiB = RingVertex(RingIndex + 1, Index + 1);
					const int32 ELoA = ColumnStart + 2 * RingIndex, ELoB = ELoA + 1, EHiA = ELoA + 2, EHiB = ELoA + 3;
					const int32 Group = bPolygroupPerQuad ? NextGroup++ : ColumnGroup;
					SetTriangle(Triangle, LoA, HiA, LoB);
					SetTriangleUVs(Triangle, ELoA, EHiA, ELoB);
					SetTriangleNormals(Triangle, ELoA, EHiA, ELoB);
					SetTrianglePolygon(Triangle, Group);
					++Triangle;
					SetTriangle(Triangle, LoB, HiA, HiB);
					SetTriangleUVs(Triangle, ELoB, EHiA, EHiB);
					SetTriangleNormals(Triangle, ELoB, EHiA, EHiB);
					SetTrianglePolygon(Triangle, Group);
					++Triangle;
				}
			}
		}

		// Caps: a fan from the centre vertex. UVs are planar, the outer radius mapped to the unit square's edges.
		auto AddCap = [&](bool bTop)
		{
			const int32 RingIndex = bTop ? Rings - 1 : 0;
			const int32 Centre = bTop ? TopCentre : BottomCentre;
			const FVector3f Normal(0.0f, 0.0f, bTop ? 1.0f : -1.0f);
			const double UVScale = 0.5 / FMath::Max(OuterRadius, InnerRadius);
			const int32 CentreElement = Element;
			SetUV(Element, FVector2f(0.5f, 0.5f), Centre);
			SetNormal(Element, Normal, Centre);
			++Element;
			const int32 FirstOutline = Element;
			for (int32 Index = 0; Index < Outline; ++Index)
			{
				// Mirror U on the bottom so its texture reads the right way round from below.
				const float U = static_cast<float>(0.5 + (bTop ? 1.0 : -1.0) * Ring[Index].X * UVScale);
				SetUV(Element, FVector2f(U, static_cast<float>(0.5 + Ring[Index].Y * UVScale)), RingVertex(RingIndex, Index));
				SetNormal(Element, Normal, RingVertex(RingIndex, Index));
				++Element;
			}
			const int32 Group = NextGroup++;
			for (int32 Index = 0; Index < Outline; ++Index)
			{
				const int32 A = RingVertex(RingIndex, Index), B = RingVertex(RingIndex, Index + 1);
				const int32 EA = FirstOutline + Index, EB = FirstOutline + (Index + 1) % Outline;
				if (bTop)
				{
					SetTriangle(Triangle, Centre, B, A);
					SetTriangleUVs(Triangle, CentreElement, EB, EA);
					SetTriangleNormals(Triangle, CentreElement, EB, EA);
				}
				else
				{
					SetTriangle(Triangle, Centre, A, B);
					SetTriangleUVs(Triangle, CentreElement, EA, EB);
					SetTriangleNormals(Triangle, CentreElement, EA, EB);
				}
				SetTrianglePolygon(Triangle, Group);
				++Triangle;
			}
		};
		AddCap(/*bTop=*/true);
		if (!bFlat)
		{
			AddCap(/*bTop=*/false);
		}
		return *this;
	}
}

void UPCGCreatePrimitiveStarSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	Super::Serialize(Ar);
}

void UPCGCreatePrimitiveStarSettings::PostLoad()
{
	Super::PostLoad();
	if (!HasAnyFlags(RF_ClassDefaultObject) &&
		GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::StarWallColumnGroups)
	{
		bLegacySharedWallGroup = true;
	}
}

void UPCGCreatePrimitiveStarSettings::AppendPrimitive(UDynamicMesh* TargetMesh, const FTransform& Transform) const
{
	using namespace UE::Geometry;
	if (!TargetMesh)
	{
		return;
	}
	PCGUtilsStarPrimitive::FStarGenerator Generator;
	Generator.Points = FMath::Max(3, Points);
	Generator.OuterRadius = FMath::Max<double>(FMathf::ZeroTolerance, OuterRadius);
	Generator.InnerRadius = FMath::Max<double>(FMathf::ZeroTolerance, InnerRadius);
	Generator.Height = FMath::Max(0.0, static_cast<double>(Height));
	Generator.HeightSteps = FMath::Max(0, HeightSteps);
	Generator.RotationDegrees = Rotation;
	Generator.bPolygroupPerQuad = PrimitiveOptions.PolygroupMode == EGeometryScriptPrimitivePolygroupMode::PerQuad;
	Generator.bSharedWallGroup = bLegacySharedWallGroup;
	Generator.Generate();

	// The same steps as Geometry Script's AppendPrimitive / ApplyPrimitiveOptionsToMesh (MeshPrimitiveFunctions.cpp),
	// which is file-static there: origin shift, transform, polygroup mode, flip, material ID, then append.
	FDynamicMesh3 Mesh(&Generator);
	if (Origin == EGeometryScriptPrimitiveOriginMode::Center && Generator.Height > 0.0)
	{
		MeshTransforms::Translate(Mesh, FVector3d(0, 0, -0.5 * Generator.Height));
	}
	MeshTransforms::ApplyTransform(Mesh, (FTransformSRT3d)Transform, true);
	if (PrimitiveOptions.PolygroupMode == EGeometryScriptPrimitivePolygroupMode::SingleGroup)
	{
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			Mesh.SetTriangleGroup(TriangleID, 0);
		}
	}
	if (PrimitiveOptions.bFlipOrientation)
	{
		Mesh.ReverseOrientation(true);
		if (Mesh.HasAttributes())
		{
			FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals();
			for (const int32 ElementID : Normals->ElementIndicesItr())
			{
				Normals->SetElement(ElementID, -Normals->GetElement(ElementID));
			}
		}
	}
	if (PrimitiveOptions.MaterialID > 0)
	{
		Mesh.EnableAttributes();
		Mesh.Attributes()->EnableMaterialID();
		FDynamicMeshMaterialAttribute* MaterialIDs = Mesh.Attributes()->GetMaterialID();
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			MaterialIDs->SetValue(TriangleID, PrimitiveOptions.MaterialID);
		}
	}
	TargetMesh->EditMesh([&Mesh](FDynamicMesh3& EditMesh)
	{
		if (EditMesh.TriangleCount() == 0 && EditMesh.VertexCount() == 0)
		{
			EditMesh = MoveTemp(Mesh);
		}
		else
		{
			FMeshIndexMappings Mappings;
			FDynamicMeshEditor(&EditMesh).AppendMesh(&Mesh, Mappings);
		}
	}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
}
