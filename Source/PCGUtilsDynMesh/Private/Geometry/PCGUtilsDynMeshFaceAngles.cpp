// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshFaceAngles.h"

#include "DynamicMesh/DynamicMesh3.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshFaceAngles"

FPCGUtilsDynMeshDotComparison PCGUtilsDynMeshFaceAngles::MakeDefaultComparison()
{
	FPCGUtilsDynMeshDotComparison Result;
	Result.Domain = EPCGUtilsDynMeshAngularDomain::Degrees;
	Result.Comparison = EPCGUtilsDynMeshDistanceComparison::EqualOrSmaller;
	Result.bUnsignedComparison = true;
	Result.DegreesConstant = 45.0;
	Result.DotConstant = FMath::Cos(FMath::DegreesToRadians(45.0));
	Result.ThresholdAttribute.Update(TEXT("@Data.FaceAngleThreshold"));
	return Result;
}

bool PCGUtilsDynMeshFaceAngles::ResolveComparison(const FPCGUtilsDynMeshDotComparison& Comparison,
	const UPCGData* MeshData, double& OutThresholdDot, FText& OutError)
{
	const bool bDegrees = Comparison.Domain == EPCGUtilsDynMeshAngularDomain::Degrees;
	if (Comparison.ThresholdInput == EPCGUtilsDynMeshInputValueType::Constant)
	{
		const double Value = bDegrees ? Comparison.DegreesConstant : Comparison.DotConstant;
		const double Minimum = bDegrees ? 0.0 : -1.0, Maximum = bDegrees ? 180.0 : 1.0;
		if (!(Value >= Minimum && Value <= Maximum))
		{
			OutError = FText::Format(LOCTEXT("BadConstant", "Face Normal Comparison {0} constant is {1}; expected a finite value from {2} to {3}."),
				bDegrees ? LOCTEXT("Degrees", "Degrees") : LOCTEXT("Scalar", "Scalar"),
				FText::AsNumber(Value), FText::AsNumber(Minimum), FText::AsNumber(Maximum));
			return false;
		}
	}
	if (Comparison.Comparison == EPCGUtilsDynMeshDistanceComparison::NearlyEqual ||
		Comparison.Comparison == EPCGUtilsDynMeshDistanceComparison::NearlyNotEqual)
	{
		const double Tolerance = bDegrees ? Comparison.DegreesTolerance : Comparison.DotTolerance;
		const double Maximum = bDegrees ? 180.0 : 1.0;
		if (!(Tolerance >= 0.0 && Tolerance <= Maximum))
		{
			OutError = FText::Format(LOCTEXT("BadTolerance", "Face Normal Comparison tolerance is {0}; expected a finite value from 0 to {1}."),
				FText::AsNumber(Tolerance), FText::AsNumber(Maximum));
			return false;
		}
	}
	TArray<double> Thresholds;
	if (!Comparison.ResolveThresholds(MeshData, 1, Thresholds, OutError)) { return false; }
	OutThresholdDot = Thresholds[0];
	return true;
}

bool PCGUtilsDynMeshFaceAngles::TestEdge(const UE::Geometry::FDynamicMesh3& Mesh, int32 EdgeID,
	const FPCGUtilsDynMeshDotComparison& Comparison, double ThresholdDot)
{
	if (!Mesh.IsEdge(EdgeID)) { return false; }
	const UE::Geometry::FIndex2i Faces = Mesh.GetEdgeT(EdgeID);
	if (!Mesh.IsTriangle(Faces.A) || !Mesh.IsTriangle(Faces.B)) { return false; }
	const FVector3d A = Mesh.GetTriNormal(Faces.A), B = Mesh.GetTriNormal(Faces.B);
	if (A.SquaredLength() < 0.5 || B.SquaredLength() < 0.5) { return false; }
	return Comparison.Test(FMath::Clamp(A.Dot(B), -1.0, 1.0), ThresholdDot);
}

int32 PCGUtilsDynMeshFaceAngles::ClassifyFold(const UE::Geometry::FDynamicMesh3& Mesh, int32 EdgeID)
{
	if (!Mesh.IsEdge(EdgeID)) { return 0; }
	const UE::Geometry::FIndex2i Faces = Mesh.GetEdgeT(EdgeID);
	if (!Mesh.IsTriangle(Faces.A) || !Mesh.IsTriangle(Faces.B)) { return 0; }
	const UE::Geometry::FIndex2i EdgeV = Mesh.GetEdgeV(EdgeID);
	const UE::Geometry::FIndex3i TriB = Mesh.GetTriangle(Faces.B);
	int32 FarVertex = UE::Geometry::FDynamicMesh3::InvalidID;
	for (int32 Corner = 0; Corner < 3; ++Corner)
	{
		if (TriB[Corner] != EdgeV.A && TriB[Corner] != EdgeV.B) { FarVertex = TriB[Corner]; }
	}
	const FVector3d NormalA = Mesh.GetTriNormal(Faces.A);
	if (FarVertex == UE::Geometry::FDynamicMesh3::InvalidID || NormalA.SquaredLength() < 0.5) { return 0; }
	FVector3d ToFar = Mesh.GetVertex(FarVertex) - Mesh.GetVertex(EdgeV.A);
	if (!ToFar.Normalize()) { return 0; }
	// Relative tolerance: sin of the fold angle; ~1e-6 rad counts as flat.
	const double Side = NormalA.Dot(ToFar);
	return Side < -1e-6 ? 1 : (Side > 1e-6 ? -1 : 0);
}

#undef LOCTEXT_NAMESPACE
