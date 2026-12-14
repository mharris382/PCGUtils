// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshPathReader.h"

#include "Data/PCGBasePointData.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Data/PCGSplineData.h"
#include "Geometry/PCGUtilsDynMeshPathSweep.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshExtrudeAlongPath"

namespace PCGUtilsDynMeshPathReader
{
	FName StripDataPrefix(FName Name)
	{
		FString Text = Name.ToString();
		Text.RemoveFromStart(TEXT("@Data."), ESearchCase::IgnoreCase);
		return FName(Text);
	}

	static bool HasDataAttribute(const UPCGData* Data, FName Name)
	{
		const UPCGMetadata* Metadata = Data ? Data->ConstMetadata() : nullptr;
		const FPCGMetadataDomain* Domain = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		return Domain && Domain->HasAttribute(Name);
	}

	/**
	 * Reads an optional @Data Boolean. True and the value when present; OutError set when present but unreadable.
	 * Returns false (no error) when absent.
	 */
	bool ReadOptionalDataBool(const UPCGData* Data, FName AttributeName, bool& OutValue, FText& OutError)
	{
		const FName Name = StripDataPrefix(AttributeName);
		if (Name.IsNone() || !HasDataAttribute(Data, Name))
		{
			return false;
		}
		FPCGAttributePropertyInputSelector Selector;
		Selector.Update(TEXT("@Data.") + Name.ToString());
		if (!PCGUtilsInputShorthands::ReadDataDomainValue(Data, Selector, OutValue, OutError))
		{
			OutValue = false;
			return false;
		}
		return true;
	}

	/** Reads a required Vector point attribute, one value per point. */
	static bool ReadPointVectors(const UPCGBasePointData* Data, FName Name, const FText& SettingLabel, int32 PathIndex,
		TArray<FVector>& OutValues, FText& OutError)
	{
		const UPCGMetadata* Metadata = Data->ConstMetadata();
		const FPCGMetadataDomain* Domain = Metadata ? Metadata->GetConstMetadataDomain(Data->GetDefaultMetadataDomainID()) : nullptr;
		if (!Domain || !Domain->HasAttribute(Name))
		{
			OutError = FText::Format(LOCTEXT("TangentMissing",
				"Paths input {0}: point attribute '{1}' ({2}) was not found; it is required while Read Point Tangents is on."),
				FText::AsNumber(PathIndex), FText::FromName(Name), SettingLabel);
			return false;
		}
		FPCGAttributePropertyInputSelector Selector;
		Selector.Update(Name.ToString());
		const TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Data, Selector, /*bQuiet=*/true);
		const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Data, Selector);
		const EPCGMetadataTypes Type = Accessor ? static_cast<EPCGMetadataTypes>(Accessor->GetUnderlyingType()) : EPCGMetadataTypes::Unknown;
		if (!Accessor || !Keys || Type != EPCGMetadataTypes::Vector)
		{
			OutError = FText::Format(LOCTEXT("TangentWrongType",
				"Paths input {0}: point attribute '{1}' ({2}) is {3}; it must be a Vector."),
				FText::AsNumber(PathIndex), FText::FromName(Name), SettingLabel,
				StaticEnum<EPCGMetadataTypes>()->GetDisplayNameTextByValue(static_cast<int64>(Type)));
			return false;
		}
		OutValues.SetNum(Data->GetNumPoints());
		if (!Accessor->GetRange<FVector>(OutValues, 0, *Keys))
		{
			OutError = FText::Format(LOCTEXT("TangentUnreadable", "Paths input {0}: point attribute '{1}' ({2}) could not be read."),
				FText::AsNumber(PathIndex), FText::FromName(Name), SettingLabel);
			return false;
		}
		return true;
	}

	/** Reads a point-data path or a spline into actor-local path points. */
	bool ReadPath(const UPCGData* Data, const FOptions& Settings, const FTransform& ActorTransform,
		int32 PathIndex, PCGUtilsDynMeshPathSweep::FPath& OutPath, FText& OutError)
	{
		const FQuat ActorRotationInverse = ActorTransform.GetRotation().Inverse();
		if (const UPCGBasePointData* PointData = Cast<const UPCGBasePointData>(Data))
		{
			FText ReadError;
			if (!ReadOptionalDataBool(PointData, Settings.ClosedAttributeName, OutPath.bClosed, ReadError) && !ReadError.IsEmpty())
			{
				OutError = FText::Format(LOCTEXT("PathClosedUnreadable",
					"Paths input {0}: @Data.{1} (Path Closed Attribute Name) cannot be read as a Boolean: {2}"),
					FText::AsNumber(PathIndex), FText::FromName(StripDataPrefix(Settings.ClosedAttributeName)), ReadError);
				return false;
			}
			const TConstPCGValueRange<FTransform> Transforms = PointData->GetConstTransformValueRange();
			for (const FTransform& Transform : Transforms)
			{
				PCGUtilsDynMeshPathSweep::FPathPoint& Point = OutPath.Points.AddDefaulted_GetRef();
				Point.Position = ActorTransform.InverseTransformPosition(Transform.GetLocation());
				Point.Rotation = ActorRotationInverse * Transform.GetRotation();
				Point.Scale = FVector2D(Transform.GetScale3D().Y, Transform.GetScale3D().Z);
			}
			if (Settings.bReadPointTangents)
			{
				TArray<FVector> Arrive, Leave;
				if (!ReadPointVectors(PointData, Settings.ArriveTangentAttributeName, LOCTEXT("ArriveLabel", "Arrive Tangent Attribute Name"), PathIndex, Arrive, OutError)
					|| !ReadPointVectors(PointData, Settings.LeaveTangentAttributeName, LOCTEXT("LeaveLabel", "Leave Tangent Attribute Name"), PathIndex, Leave, OutError))
				{
					return false;
				}
				for (int32 Index = 0; Index < OutPath.Points.Num(); ++Index)
				{
					OutPath.Points[Index].ArriveTangent = ActorTransform.InverseTransformVector(Arrive[Index]);
					OutPath.Points[Index].LeaveTangent = ActorTransform.InverseTransformVector(Leave[Index]);
				}
			}
			else
			{
				PCGUtilsDynMeshPathSweep::DeriveTangents(OutPath);
			}
			return true;
		}

		if (const UPCGSplineData* SplineData = Cast<const UPCGSplineData>(Data))
		{
			const FPCGSplineStruct& Spline = SplineData->SplineStruct;
			const FTransform SplineTransform = Spline.GetTransform();
			OutPath.bClosed = SplineData->IsClosed();
			const int32 NumPoints = Spline.GetNumberOfPoints();
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				const float Key = static_cast<float>(Index);
				PCGUtilsDynMeshPathSweep::FPathPoint& Point = OutPath.Points.AddDefaulted_GetRef();
				Point.Position = ActorTransform.InverseTransformPosition(Spline.GetLocationAtSplineInputKey(Key, ESplineCoordinateSpace::World));
				Point.ArriveTangent = ActorTransform.InverseTransformVector(SplineTransform.TransformVector(Spline.GetArriveTangent(Index)));
				Point.LeaveTangent = ActorTransform.InverseTransformVector(SplineTransform.TransformVector(Spline.GetLeaveTangent(Index)));
				Point.Rotation = ActorRotationInverse * Spline.GetQuaternionAtSplineInputKey(Key, ESplineCoordinateSpace::World);
				const FVector Scale = Spline.GetScaleAtSplineInputKey(Key);
				Point.Scale = FVector2D(Scale.Y, Scale.Z);
			}
			// Linear and constant points ignore their stored tangents: give those segments straight-line tangents.
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				const EInterpCurveMode Mode = Spline.GetSplinePointType(Index);
				if (Mode != CIM_Linear && Mode != CIM_Constant)
				{
					continue;
				}
				if (Index < NumPoints - 1 || OutPath.bClosed)
				{
					const int32 Next = (Index + 1) % NumPoints;
					const FVector Chord = OutPath.Points[Next].Position - OutPath.Points[Index].Position;
					OutPath.Points[Index].LeaveTangent = Chord;
					OutPath.Points[Next].ArriveTangent = Chord;
				}
			}
			return true;
		}

		OutError = FText::Format(LOCTEXT("NotAPath", "Paths input {0} is neither point data nor spline data; it was skipped."),
			FText::AsNumber(PathIndex));
		return false;
	}
}

#undef LOCTEXT_NAMESPACE
