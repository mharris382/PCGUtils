// Copyright Max Harris

#include "Elements/Creation/PCGDynMeshExtrudeAlongPath.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Data/PCGSplineData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Engine/StaticMesh.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshFactories.h"
#include "Geometry/PCGUtilsDynMeshPathSweep.h"
#include "GeometryScript/MeshAssetFunctions.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Geometry/PCGUtilsDynMeshPathReader.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "Selections/GeometrySelection.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDynMeshExtrudeAlongPath)

#define LOCTEXT_NAMESPACE "PCGDynMeshExtrudeAlongPath"

namespace
{
	FText ExtrudeAlongPathMessage(const FText& Body)
	{
		return FText::Format(LOCTEXT("MessagePrefix", "DynMesh | Extrude Along Path: {0}"), Body);
	}

	void ExtrudeAlongPathError(FPCGContext* Context, const FText& Body)
	{
		PCGLog::LogErrorOnGraph(ExtrudeAlongPathMessage(Body), Context);
	}

	FName ExtrudeAlongPathStripData(FName Name)
	{
		return PCGUtilsDynMeshPathReader::StripDataPrefix(Name);
	}

	bool ExtrudeAlongPathReadOptionalBool(const UPCGData* Data, FName AttributeName, bool& OutValue, FText& OutError)
	{
		return PCGUtilsDynMeshPathReader::ReadOptionalDataBool(Data, AttributeName, OutValue, OutError);
	}

	/** Reads a point-data path or a spline into actor-local path points (the shared reader, with this node's names). */
	bool ExtrudeAlongPathReadPath(const UPCGData* Data, const UPCGDynMeshExtrudeAlongPathSettings& Settings,
		const FTransform& ActorTransform, int32 PathIndex, PCGUtilsDynMeshPathSweep::FPath& OutPath, FText& OutError)
	{
		PCGUtilsDynMeshPathReader::FOptions Options;
		Options.ClosedAttributeName = Settings.PathClosedAttributeName;
		Options.bReadPointTangents = Settings.bReadPointTangents;
		Options.ArriveTangentAttributeName = Settings.ArriveTangentAttributeName;
		Options.LeaveTangentAttributeName = Settings.LeaveTangentAttributeName;
		return PCGUtilsDynMeshPathReader::ReadPath(Data, Options, ActorTransform, PathIndex, OutPath, OutError);
	}

	struct FExtrudeAlongPathMeshEntry
	{
		UE::Geometry::FDynamicMesh3 Mesh;
		TArray<UMaterialInterface*> Materials;
	};

	/** Loads a Static Mesh into a DynMesh, once per asset. */
	TSharedPtr<FExtrudeAlongPathMeshEntry> ExtrudeAlongPathLoadStaticMesh(FPCGContext* Context, const FSoftObjectPath& Path,
		int32 PathIndex, TMap<FSoftObjectPath, TSharedPtr<FExtrudeAlongPathMeshEntry>>& Cache, FText& OutError)
	{
		if (const TSharedPtr<FExtrudeAlongPathMeshEntry>* Existing = Cache.Find(Path))
		{
			return *Existing;
		}
		if (Path.IsNull())
		{
			OutError = FText::Format(LOCTEXT("NoStaticMesh",
				"Paths input {0}: Source is Mesh, the Builder pin is not connected and Static Mesh is not set."),
				FText::AsNumber(PathIndex));
			return nullptr;
		}
		UObject* Asset = Path.ResolveObject();
		if (!Asset)
		{
			Asset = Path.TryLoad();
		}
		if (!Asset)
		{
			OutError = FText::Format(LOCTEXT("StaticMeshNotLoaded", "Paths input {0}: Static Mesh '{1}' could not be loaded."),
				FText::AsNumber(PathIndex), FText::FromString(Path.ToString()));
			return nullptr;
		}
		UStaticMesh* StaticMesh = Cast<UStaticMesh>(Asset);
		if (!StaticMesh)
		{
			OutError = FText::Format(LOCTEXT("NotAStaticMesh", "Paths input {0}: Static Mesh '{1}' is a {2}, not a Static Mesh."),
				FText::AsNumber(PathIndex), FText::FromString(Path.ToString()), FText::FromName(Asset->GetClass()->GetFName()));
			return nullptr;
		}
		UDynamicMesh* Converted = PCGUtilsAsyncObjects::NewObject<UDynamicMesh>(Context);
		EGeometryScriptOutcomePins Outcome = EGeometryScriptOutcomePins::Failure;
		UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshFromStaticMeshV2(StaticMesh, Converted,
			FGeometryScriptCopyMeshFromAssetOptions{}, FGeometryScriptMeshReadLOD{}, Outcome, /*bUseSectionMaterials=*/false);
		if (Outcome != EGeometryScriptOutcomePins::Success)
		{
			OutError = FText::Format(LOCTEXT("StaticMeshNotRead", "Paths input {0}: Static Mesh '{1}' could not be read into a DynMesh."),
				FText::AsNumber(PathIndex), FText::FromString(Path.ToString()));
			return nullptr;
		}
		TSharedPtr<FExtrudeAlongPathMeshEntry> Entry = MakeShared<FExtrudeAlongPathMeshEntry>();
		Entry->Mesh = Converted->GetMeshRef();
		TArray<FName> SlotNames;
		UGeometryScriptLibrary_StaticMeshFunctions::GetMaterialListFromStaticMesh(StaticMesh, Entry->Materials, SlotNames);
		Cache.Add(Path, Entry);
		return Entry;
	}

	/** True when any colour differs from white (1, 1, 1, 1), the colour a point has until something sets it. */
	bool ExtrudeAlongPathHasColor(TConstArrayView<FVector4> Colors)
	{
		for (const FVector4& Color : Colors)
		{
			if (!Color.Equals(FVector4(1.0, 1.0, 1.0, 1.0), 1.e-4))
			{
				return true;
			}
		}
		return false;
	}

	/** The path's colour at a path key (point index plus the fraction to the next point). */
	FVector4 ExtrudeAlongPathColorAt(TConstArrayView<FVector4> PathColors, float Key, bool bClosed)
	{
		const int32 Num = PathColors.Num();
		if (Num == 0 || Key < 0.0f)
		{
			return FVector4(1.0, 1.0, 1.0, 1.0);
		}
		const int32 Floor = FMath::FloorToInt32(Key);
		const double Alpha = Key - Floor;
		const int32 A = bClosed ? Floor % Num : FMath::Clamp(Floor, 0, Num - 1);
		const int32 B = bClosed ? (Floor + 1) % Num : FMath::Clamp(Floor + 1, 0, Num - 1);
		return FMath::Lerp(PathColors[A], PathColors[B], Alpha);
	}

	/**
	 * Multiplies the mesh's vertex colours by the path's colour where each vertex sits along the path, and by the
	 * profile's colour for its profile point. A mesh without vertex colours gets them, starting from white.
	 */
	void ExtrudeAlongPathApplyColors(UE::Geometry::FDynamicMesh3& Mesh, TConstArrayView<float> VertexPathKeys,
		TConstArrayView<FVector4> PathColors, bool bPathClosed, TConstArrayView<FVector4> ProfileColors)
	{
		using namespace UE::Geometry;
		if (!Mesh.HasAttributes())
		{
			Mesh.EnableAttributes();
		}
		auto TintOf = [&](int32 VertexID) -> FVector4f
		{
			FVector4 Tint = ExtrudeAlongPathColorAt(PathColors, VertexPathKeys.IsValidIndex(VertexID) ? VertexPathKeys[VertexID] : -1.0f, bPathClosed);
			if (!ProfileColors.IsEmpty())
			{
				// A profile sweep appends its vertices ring by ring, one per profile point, starting at ID 0.
				Tint *= ProfileColors[VertexID % ProfileColors.Num()];
			}
			return FVector4f(Tint);
		};
		FDynamicMeshAttributeSet* Attributes = Mesh.Attributes();
		if (!Attributes->HasPrimaryColors())
		{
			Attributes->EnablePrimaryColors();
			FDynamicMeshColorOverlay* Colors = Attributes->PrimaryColors();
			TArray<int32> Elements;
			Elements.Init(INDEX_NONE, Mesh.MaxVertexID());
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				Elements[VertexID] = Colors->AppendElement(TintOf(VertexID));
			}
			for (const int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				const FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
				Colors->SetTriangle(TriangleID, FIndex3i(Elements[Triangle.A], Elements[Triangle.B], Elements[Triangle.C]));
			}
			return;
		}
		FDynamicMeshColorOverlay* Colors = Attributes->PrimaryColors();
		// A triangle of the source that had no colour is white there.
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (!Colors->IsSetTriangle(TriangleID))
			{
				const FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
				FIndex3i Elements;
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					Elements[Corner] = Colors->AppendElement(FVector4f(1.0f, 1.0f, 1.0f, 1.0f));
					Colors->SetParentVertex(Elements[Corner], Triangle[Corner]);
				}
				Colors->SetTriangle(TriangleID, Elements);
			}
		}
		for (const int32 ElementID : Colors->ElementIndicesItr())
		{
			Colors->SetElement(ElementID, Colors->GetElement(ElementID) * TintOf(Colors->GetParentVertex(ElementID)));
		}
	}

	/**
	 * Writes the region layer the Selection Outputs read: caps 1, side faces by segment (2 even, 3 odd, 4 the last segment
	 * of a closed path with an odd count, so every join between two segments is an interface between two values).
	 * A face's segment is read from its vertices' path keys.
	 */
	void ExtrudeAlongPathStampRegions(UE::Geometry::FDynamicMesh3& Mesh, FName LayerName, const PCGUtilsDynMeshPathSweep::FSweepResult& Result,
		int32 NumSegments, bool bClosed)
	{
		using namespace PCGDynMeshExtrudeAlongPathLayerValues;
		const TSet<int32> Caps(Result.CapTriangles);
		const bool bThirdValue = bClosed && NumSegments % 2 == 1;
		PCGUtilsDynMeshLayerRules::StampLayer(Mesh, LayerName, [&](int32 TriangleID)
		{
			if (Caps.Contains(TriangleID)) { return Cap; }
			const UE::Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
			double Keys[3];
			int32 NumKeys = 0;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const double Key = Result.VertexPathKeys.IsValidIndex(Triangle[Corner]) ? Result.VertexPathKeys[Triangle[Corner]] : -1.0;
				if (Key >= 0.0) { Keys[NumKeys++] = Key; }
			}
			if (NumKeys == 0 || NumSegments <= 0) { return 0; }
			if (bClosed)
			{
				// Point 0 is also the point count on a closed path, and the closing weld keeps either key. Fold every key
				// into [0, count), then unwrap a face that straddles point 0 so it lands on the last segment.
				double Min = TNumericLimits<double>::Max(), Max = TNumericLimits<double>::Lowest();
				for (int32 Index = 0; Index < NumKeys; ++Index)
				{
					if (Keys[Index] >= NumSegments) { Keys[Index] -= NumSegments; }
					Min = FMath::Min(Min, Keys[Index]);
					Max = FMath::Max(Max, Keys[Index]);
				}
				if (Max - Min > 0.5 * NumSegments)
				{
					for (int32 Index = 0; Index < NumKeys; ++Index) { if (Keys[Index] < 0.5 * NumSegments) { Keys[Index] += NumSegments; } }
				}
			}
			double Sum = 0.0;
			for (int32 Index = 0; Index < NumKeys; ++Index) { Sum += Keys[Index]; }
			const int32 Segment = FMath::Clamp(FMath::FloorToInt32(Sum / NumKeys), 0, NumSegments - 1);
			if (bThirdValue && Segment == NumSegments - 1) { return ClosingSegment; }
			return Segment % 2 == 0 ? EvenSegment : OddSegment;
		});
	}
}

UPCGDynMeshExtrudeAlongPathSettings::UPCGDynMeshExtrudeAlongPathSettings()
{
	// Paths are point data, whose default domain is the points: the attributes must name @Data explicitly.
	Width.Constant = 100.0;
	Width.Attribute.Update(TEXT("@Data.Width"));
	Height.Constant = 100.0;
	Height.Attribute.Update(TEXT("@Data.Height"));
	StaticMesh.Attribute.Update(TEXT("@Data.Mesh"));
}

#if WITH_EDITOR
FText UPCGDynMeshExtrudeAlongPathSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "DynMesh | Extrude Along Path");
}

FText UPCGDynMeshExtrudeAlongPathSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Sweeps a shape along each path or spline, one DynMesh per path. Profile: a 2D profile (Profile pin, YZ plane) "
		"placed at every point and bridged, like Blender's Curve to Mesh. Mesh: one copy of a mesh (Builder pin, or "
		"Static Mesh) per segment, stretched so its forward bounds span the segment, bent by the tangents, with the "
		"faces between segments removed and the copies welded. Width and Height size the cross-section; point scale "
		"multiplies them.");
}

EPCGChangeType UPCGDynMeshExtrudeAlongPathSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	const FName Name = PropertyChangedEvent.GetMemberPropertyName();
	if (Name == GET_MEMBER_NAME_CHECKED(UPCGDynMeshExtrudeAlongPathSettings, CapsOutput)
		|| Name == GET_MEMBER_NAME_CHECKED(UPCGDynMeshExtrudeAlongPathSettings, SidesOutput)
		|| Name == GET_MEMBER_NAME_CHECKED(UPCGDynMeshExtrudeAlongPathSettings, CapRimOutput)
		|| Name == GET_MEMBER_NAME_CHECKED(UPCGDynMeshExtrudeAlongPathSettings, SeamsOutput))
	{
		ChangeType |= EPCGChangeType::Structural;
	}
	if (Name == GET_MEMBER_NAME_CHECKED(UPCGDynMeshExtrudeAlongPathSettings, Source)
		|| Name == GET_MEMBER_NAME_CHECKED(UPCGDynMeshExtrudeAlongPathSettings, StaticMesh))
	{
		// Changes which of the Profile and Builder pins is required and which is unused, and the subtitle.
		ChangeType |= EPCGChangeType::Structural | EPCGChangeType::Cosmetic;
	}
	return ChangeType;
}

TArray<FPCGSettingsOverridableParam> UPCGDynMeshExtrudeAlongPathSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}
#endif

FString UPCGDynMeshExtrudeAlongPathSettings::GetAdditionalTitleInformation() const
{
	return Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh ? TEXT("Mesh") : TEXT("Profile");
}

void UPCGDynMeshExtrudeAlongPathSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	// Before the saved properties are read: older saves have no value for it. Only for real loads of saved data.
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() &&
		!Ar.HasAnyPortFlags(PPF_Duplicate | PPF_DuplicateForPIE) && !HasAnyFlags(RF_ClassDefaultObject) &&
		Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::BuildersPlaceFinishedMesh)
	{
		bRerunBuilderChain = true;
	}
	Super::Serialize(Ar);
}

void UPCGDynMeshExtrudeAlongPathSettings::PostLoad()
{
	Super::PostLoad();
	if (!HasAnyFlags(RF_ClassDefaultObject) && GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::ExtrudeAlongPathMitre)
	{
		ApplyLegacyLoadDefaults();
	}
	MigrateSelectionPins();
	MigrateLegacySpaceSwitch(bConvertWorldToActorLocal, /*bOldDefault=*/true);
}

void UPCGDynMeshExtrudeAlongPathSettings::MigrateSelectionPins()
{
	// Before the named outputs the Caps and Seams pins carried DynMesh Selection data; the same labels now carry bound
	// Selectors. Seams was a vertex selection, so it keeps the vertex domain.
	if (bOutputCaps)
	{
		CapsOutput.bEnabled = true;
		bOutputCaps = false;
	}
	if (bOutputSeams)
	{
		SeamsOutput.bEnabled = true;
		SeamsOutput.Domain = EPCGUtilsDynMeshSelectorDomain::Vertices;
		bOutputSeams = false;
	}
}

void UPCGDynMeshExtrudeAlongPathSettings::GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const
{
	using namespace PCGDynMeshExtrudeAlongPathLayerValues;
	auto Add = [&OutOutputs](FName Id, FName Label, const FText& Tooltip, const FPCGUtilsDynMeshSelectorOutputSettings& Row, FPCGUtilsDynMeshLayerRule Rule)
	{
		FPCGUtilsDynMeshSelectorOutputDeclaration& Output = OutOutputs.AddDefaulted_GetRef();
		Output.Id = Id;
		Output.PinLabel = Label;
		Output.Tooltip = Tooltip;
		Output.Settings = &Row;
		Output.Rule = MoveTemp(Rule);
	};
	Add(TEXT("Caps"), PCGDynMeshExtrudeAlongPathConstants::CapsPin,
		LOCTEXT("CapsOut", "Bound Selector: the end caps of each mesh. Faces natively. Nothing on a closed path or with Cap Ends off."),
		CapsOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ Cap }));
	Add(TEXT("Sides"), PCGDynMeshExtrudeAlongPathConstants::SidesPin,
		LOCTEXT("SidesOut", "Bound Selector: every swept face that is not a cap. Faces natively."),
		SidesOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ EvenSegment, OddSegment, ClosingSegment }));
	Add(TEXT("CapRim"), PCGDynMeshExtrudeAlongPathConstants::CapRimPin,
		LOCTEXT("CapRimOut", "Bound Selector: the edges where the caps meet the sides. Edges natively; vertices are their ends; faces those either side."),
		CapRimOutput, FPCGUtilsDynMeshLayerRule().AddInterface({ Cap }, { EvenSegment, OddSegment, ClosingSegment }));
	Add(TEXT("Seams"), PCGDynMeshExtrudeAlongPathConstants::SeamsPin,
		LOCTEXT("SeamsOut", "Bound Selector: the rings where two segments meet (a profile sweep's extra rings inside a segment are not seams). Edges natively; vertices are the ring vertices; faces those either side."),
		SeamsOutput, FPCGUtilsDynMeshLayerRule()
			.AddInterface({ EvenSegment }, { OddSegment })
			.AddInterface({ EvenSegment }, { ClosingSegment })
			.AddInterface({ OddSegment }, { ClosingSegment }));
}

TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> UPCGDynMeshExtrudeAlongPathSettings::GetEnabledSelectorOutputs() const
{
	TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
	GetSelectorOutputs(Declared);
	Declared.RemoveAll([](const FPCGUtilsDynMeshSelectorOutputDeclaration& Output) { return !Output.IsEnabled(); });
	return Declared;
}

FName UPCGDynMeshExtrudeAlongPathSettings::GetRegionLayerName() const
{
	if (!RegionLayerName.IsNone()) { return RegionLayerName; }
	const UPCGSettings* Owner = OriginalSettings ? OriginalSettings : this;
	return FName(*(TEXT("PCGUtils.Regions.") + Owner->GetPathName()));
}

void UPCGDynMeshExtrudeAlongPathSettings::ApplyLegacyLoadDefaults()
{
	// Saved before Corner Mode existed: the property was never written, so it would load as the new default (Mitre)
	// and change the mesh. Legacy is what that node produced.
	CornerMode = EPCGUtilsDynMeshExtrudeAlongPathCornerMode::Legacy;
}

bool UPCGDynMeshExtrudeAlongPathSettings::IsPinUsedByNodeExecution(const UPCGPin* InPin) const
{
	if (InPin && InPin->Properties.Label == PCGDynMeshExtrudeAlongPathConstants::ProfilePin)
	{
		return Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Profile;
	}
	if (InPin && InPin->Properties.Label == PCGDynMeshExtrudeAlongPathConstants::BuilderPin)
	{
		return Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh;
	}
	return Super::IsPinUsedByNodeExecution(InPin);
}

TArray<FPCGPinProperties> UPCGDynMeshExtrudeAlongPathSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGDynMeshExtrudeAlongPathConstants::PathsPin, EPCGDataType::Point | EPCGDataType::Spline, true, true,
		LOCTEXT("PathsTooltip", "Paths (point data, points in path order; @Data IsClosed marks a closed one) or splines. One mesh per path."))
		.SetRequiredPin();
	// Only the pin the current Source reads is required, so the node waits quietly until it is connected instead of
	// raising an error, and never waits for the pin it does not use.
	FPCGPinProperties& ProfileProperties = Pins.Emplace_GetRef(PCGDynMeshExtrudeAlongPathConstants::ProfilePin, EPCGDataType::Point, /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false,
		LOCTEXT("ProfileTooltip", "Profile source: one point data whose points' local Y and Z positions are the cross-section, in order. Their $Color tints the mesh. Required while Source is Profile."));
	if (Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Profile)
	{
		ProfileProperties.SetRequiredPin();
	}
	FPCGPinProperties& BuilderProperties = Pins.Emplace_GetRef(PCGDynMeshExtrudeAlongPathConstants::BuilderPin, FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false,
		LOCTEXT("BuilderTooltip", "Mesh source: realized once per segment, with the segment's length and Width x Height as its bounds. Takes priority over Static Mesh. Required while Source is Mesh and no Static Mesh is set."));
	if (Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh && StaticMesh.IsConstant() && StaticMesh.Constant.IsNull())
	{
		// With a Static Mesh (or one read per path from @Data) the Builder is optional.
		BuilderProperties.SetRequiredPin();
	}
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynMeshExtrudeAlongPathSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::DynamicMesh, true, true);
	TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
	GetSelectorOutputs(Declared);
	PCGUtilsDynMeshRegionLayers::AppendNamedOutputPins(Pins, Declared);
	return Pins;
}

FPCGElementPtr UPCGDynMeshExtrudeAlongPathSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshExtrudeAlongPathElement>();
}

bool FPCGDynMeshExtrudeAlongPathElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDynMeshExtrudeAlongPathElement::ExecuteInternal);
	check(Context);
	const UPCGDynMeshExtrudeAlongPathSettings* Settings = Context->GetInputSettings<UPCGDynMeshExtrudeAlongPathSettings>();
	check(Settings);
	const bool bProfileMode = Settings->Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Profile;

	// ── Settings checks, one condition each ───────────────────────────────────
	if (Settings->bReadPointTangents && Settings->ArriveTangentAttributeName.IsNone())
	{
		ExtrudeAlongPathError(Context, LOCTEXT("NoArriveName",
			"Read Point Tangents is on but Arrive Tangent Attribute Name is None; name a Vector point attribute or turn Read Point Tangents off."));
		return true;
	}
	if (Settings->bReadPointTangents && Settings->LeaveTangentAttributeName.IsNone())
	{
		ExtrudeAlongPathError(Context, LOCTEXT("NoLeaveName",
			"Read Point Tangents is on but Leave Tangent Attribute Name is None; name a Vector point attribute or turn Read Point Tangents off."));
		return true;
	}
	if (Settings->PlaneTolerance < 0.0)
	{
		ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("BadTolerance", "Plane Tolerance is {0}; it must be 0 or more."),
			FText::AsNumber(Settings->PlaneTolerance)));
		return true;
	}
	if (Settings->HardEdgeAngle < 0.0 || Settings->HardEdgeAngle > 180.0)
	{
		ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("BadAngle", "Hard Edge Angle is {0}; it must be from 0 to 180."),
			FText::AsNumber(Settings->HardEdgeAngle)));
		return true;
	}
	if (Settings->RingsPerSegment < 0)
	{
		ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("BadRings", "Rings Per Segment is {0}; it must be 0 or more."),
			FText::AsNumber(Settings->RingsPerSegment)));
		return true;
	}
	const bool bMitre = Settings->CornerMode == EPCGUtilsDynMeshExtrudeAlongPathCornerMode::Mitre;
	if (bMitre && !(Settings->MitreLimit >= 1.0))
	{
		ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("BadMitreLimit", "Mitre Limit is {0}; it must be 1 or more."),
			FText::AsNumber(Settings->MitreLimit)));
		return true;
	}
	if (bMitre && (Settings->SharpAngleThreshold < 0.0 || Settings->SharpAngleThreshold > 180.0))
	{
		ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("BadSharpAngle", "Sharp Angle Threshold is {0}; it must be from 0 to 180."),
			FText::AsNumber(Settings->SharpAngleThreshold)));
		return true;
	}

	// ── Profile ───────────────────────────────────────────────────────────────
	TArray<FVector2D> Profile;
	TArray<FVector4> ProfileColors;
	bool bProfileClosed = true;
	if (bProfileMode)
	{
		const TArray<FPCGTaggedData> ProfileInputs = Context->InputData.GetInputsByPin(PCGDynMeshExtrudeAlongPathConstants::ProfilePin);
		if (ProfileInputs.IsEmpty())
		{
			ExtrudeAlongPathError(Context, LOCTEXT("NoProfile",
				"Source is Profile but the Profile pin has no data; connect one point data whose points are the cross-section."));
			return true;
		}
		if (ProfileInputs.Num() > 1)
		{
			ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("ManyProfiles", "the Profile pin has {0} data; exactly 1 is allowed."),
				FText::AsNumber(ProfileInputs.Num())));
			return true;
		}
		const UPCGBasePointData* ProfileData = Cast<const UPCGBasePointData>(ProfileInputs[0].Data);
		if (!ProfileData)
		{
			ExtrudeAlongPathError(Context, LOCTEXT("ProfileNotPoints", "the Profile pin's data is not point data."));
			return true;
		}
		FText ReadError;
		if (!ExtrudeAlongPathReadOptionalBool(ProfileData, Settings->ProfileClosedAttributeName, bProfileClosed, ReadError))
		{
			if (!ReadError.IsEmpty())
			{
				ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("ProfileClosedUnreadable",
					"the profile's @Data.{0} (Profile Closed Attribute Name) cannot be read as a Boolean: {1}"),
					FText::FromName(ExtrudeAlongPathStripData(Settings->ProfileClosedAttributeName)), ReadError));
				return true;
			}
			bProfileClosed = true;
		}
		for (const FTransform& Transform : ProfileData->GetConstTransformValueRange())
		{
			Profile.Emplace(Transform.GetLocation().Y, Transform.GetLocation().Z);
		}
		if (Settings->bApplyPointColors)
		{
			for (const FVector4& Color : ProfileData->GetConstColorValueRange())
			{
				ProfileColors.Add(Color);
			}
			if (!ExtrudeAlongPathHasColor(ProfileColors))
			{
				ProfileColors.Reset();
			}
		}
		if (Profile.Num() < 2)
		{
			ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("ProfileTooShort", "the profile has {0} points; at least 2 are needed."),
				FText::AsNumber(Profile.Num())));
			return true;
		}
		if (bProfileClosed && Profile.Num() < 3)
		{
			ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("ClosedProfileTooShort",
				"the profile is closed and has {0} points; a closed profile needs at least 3. Mark it open with @Data.{1} = false."),
				FText::AsNumber(Profile.Num()), FText::FromName(ExtrudeAlongPathStripData(Settings->ProfileClosedAttributeName))));
			return true;
		}
		if (Settings->bCapEnds && !bProfileClosed && !Settings->bSuppressWarnings)
		{
			PCGLog::LogWarningOnGraph(ExtrudeAlongPathMessage(LOCTEXT("OpenProfileCaps",
				"Cap Ends is on but the profile is open, so the ends are left open.")), Context);
		}
	}

	// ── Builder ───────────────────────────────────────────────────────────────
	TSharedPtr<FPCGUtilsDynMeshBuilderOperation> BuilderOperation;
	if (!bProfileMode && !Context->InputData.GetInputsByPin(PCGDynMeshExtrudeAlongPathConstants::BuilderPin).IsEmpty())
	{
		TArray<TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData>> Builders;
		if (!PCGUtilsDynMeshFactories::GetInputFactories(Context, PCGDynMeshExtrudeAlongPathConstants::BuilderPin, Builders, PCGUtilsDynMeshFactories::GetBuilderFactoryTypes(), /*bRequired=*/false))
		{
			return true;
		}
		if (Builders.Num() != 1)
		{
			ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("BuilderCount", "the Builder pin has {0} Builders; exactly 1 is allowed."),
				FText::AsNumber(Builders.Num())));
			return true;
		}
		BuilderOperation = Settings->bRerunBuilderChain ? Builders[0]->CreateOperation(Context) : Builders[0]->CreatePlacementOperation(Context);
		if (!BuilderOperation)
		{
			ExtrudeAlongPathError(Context, LOCTEXT("BuilderOperationFailed", "the Builder could not be prepared."));
			return true;
		}
	}

	const FTransform ActorTransform = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
		Context, nullptr, Settings->bConvertWorldToLocal);

	TArray<FName> ExcludedAttributes;
	if (Settings->bWriteMeshID)
	{
		ExcludedAttributes.Add(Settings->Identity.MeshIDAttributeName);
		ExcludedAttributes.Add(Settings->Identity.OperationCountAttributeName);
	}

	TMap<FSoftObjectPath, TSharedPtr<FExtrudeAlongPathMeshEntry>> MeshCache;
	const TArray<FPCGTaggedData> PathInputs = Context->InputData.GetInputsByPin(PCGDynMeshExtrudeAlongPathConstants::PathsPin);
	// Named Selection Outputs read one region layer, written on each mesh only while an output is enabled.
	const TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> EnabledOutputs = Settings->GetEnabledSelectorOutputs();
	const FName RegionLayer = Settings->GetRegionLayerName();

	for (int32 PathIndex = 0; PathIndex < PathInputs.Num(); ++PathIndex)
	{
		const FPCGTaggedData& Input = PathInputs[PathIndex];

		PCGUtilsDynMeshPathSweep::FPath Path;
		FText Error;
		if (!ExtrudeAlongPathReadPath(Input.Data, *Settings, ActorTransform, PathIndex, Path, Error))
		{
			ExtrudeAlongPathError(Context, Error);
			continue;
		}
		if (Path.Points.Num() < 2)
		{
			ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("PathTooShort", "Paths input {0} has {1} points; at least 2 are needed."),
				FText::AsNumber(PathIndex), FText::AsNumber(Path.Points.Num())));
			continue;
		}
		if (Path.bClosed && Path.Points.Num() < 3)
		{
			ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("ClosedPathTooShort",
				"Paths input {0} is closed and has {1} points; a closed path needs at least 3."),
				FText::AsNumber(PathIndex), FText::AsNumber(Path.Points.Num())));
			continue;
		}

		double WidthValue = 0.0, HeightValue = 0.0;
		if (!Settings->Width.TryReadDataValue(Input.Data, WidthValue, Error, LOCTEXT("WidthLabel", "Width"), PathIndex))
		{
			ExtrudeAlongPathError(Context, Error);
			continue;
		}
		if (WidthValue <= 0.0)
		{
			ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("WidthZero", "Width (input {0}) is {1}; it must be greater than 0."),
				FText::AsNumber(PathIndex), FText::AsNumber(WidthValue)));
			continue;
		}
		if (!Settings->Height.TryReadDataValue(Input.Data, HeightValue, Error, LOCTEXT("HeightLabel", "Height"), PathIndex))
		{
			ExtrudeAlongPathError(Context, Error);
			continue;
		}
		if (HeightValue <= 0.0)
		{
			ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("HeightZero", "Height (input {0}) is {1}; it must be greater than 0."),
				FText::AsNumber(PathIndex), FText::AsNumber(HeightValue)));
			continue;
		}

		auto FillCommon = [&](PCGUtilsDynMeshPathSweep::FSweepOptions& Options)
		{
			switch (Settings->Orientation)
			{
			case EPCGUtilsDynMeshExtrudeAlongPathOrientation::PointRotation:
				Options.Orientation = PCGUtilsDynMeshPathSweep::EOrientation::PointRotation;
				break;
			case EPCGUtilsDynMeshExtrudeAlongPathOrientation::MinimumTwist:
				Options.Orientation = PCGUtilsDynMeshPathSweep::EOrientation::MinimumTwist;
				break;
			default:
				Options.Orientation = PCGUtilsDynMeshPathSweep::EOrientation::FollowPath;
				break;
			}
			Options.bUseTangents = Settings->bUseTangents;
			Options.bUsePointScale = Settings->bUsePointScale;
			Options.bFitToSize = Settings->Sizing == EPCGUtilsDynMeshExtrudeAlongPathSizing::FitToSize;
			// Keep Mesh Size leaves the cross-section at its own size: the sweep multiplies by these when it does not fit.
			Options.Width = Options.bFitToSize ? WidthValue : 1.0;
			Options.Height = Options.bFitToSize ? HeightValue : 1.0;
			Options.bCapEnds = Settings->bCapEnds;
			Options.bFlipNormals = Settings->bFlipNormals;
			Options.HardEdgeAngle = Settings->HardEdgeAngle;
			Options.CornerMode = bMitre ? PCGUtilsDynMeshPathSweep::ECornerMode::Mitre : PCGUtilsDynMeshPathSweep::ECornerMode::Legacy;
			Options.MitreLimit = Settings->MitreLimit;
			Options.SharpAngleThreshold = Settings->SharpAngleThreshold;
		};

		UE::Geometry::FDynamicMesh3 Mesh;
		PCGUtilsDynMeshPathSweep::FSweepResult Result;
		TArray<UMaterialInterface*> Materials;
		bool bBuilt = false;
		if (bProfileMode)
		{
			PCGUtilsDynMeshPathSweep::FProfileOptions Options;
			FillCommon(Options);
			Options.bProfileClosed = bProfileClosed;
			Options.RingsPerSegment = Settings->RingsPerSegment;
			Options.UVScale = Settings->UVScale;
			Options.MaterialID = Settings->MaterialID;
			Options.CapMaterialID = Settings->CapMaterialID;
			bBuilt = PCGUtilsDynMeshPathSweep::BuildProfileSweep(Path, Profile, Options, Mesh, Result, Error);
		}
		else
		{
			PCGUtilsDynMeshPathSweep::FMeshOptions Options;
			FillCommon(Options);
			Options.PlaneTolerance = Settings->PlaneTolerance;
			switch (Settings->ForwardAxis)
			{
			case EPCGUtilsAxis::Y: Options.ForwardAxis = PCGUtilsDynMeshPathSweep::EForwardAxis::Y; break;
			case EPCGUtilsAxis::Z: Options.ForwardAxis = PCGUtilsDynMeshPathSweep::EForwardAxis::Z; break;
			default: Options.ForwardAxis = PCGUtilsDynMeshPathSweep::EForwardAxis::X; break;
			}

			TArray<const UE::Geometry::FDynamicMesh3*> Sources;
			Sources.Init(nullptr, Path.NumSegments());
			bool bSourcesOk = true;
			if (BuilderOperation)
			{
				// One realization per segment: the Builder sees the segment's length and the cross-section as its bounds.
				for (int32 Segment = 0; Segment < Sources.Num() && bSourcesOk; ++Segment)
				{
					const FVector& Start = Path.Points[Segment].Position;
					const FVector& End = Path.Points[(Segment + 1) % Path.Points.Num()].Position;
					const double Length = FMath::Max(FVector::Distance(Start, End), UE_KINDA_SMALL_NUMBER);
					const FBox ForwardBounds(FVector(0.0, -0.5 * WidthValue, -0.5 * HeightValue), FVector(Length, 0.5 * WidthValue, 0.5 * HeightValue));
					FPCGUtilsDynMeshBuildContext BuildContext;
					BuildContext.Context = Context;
					BuildContext.SeedLocalBounds = FBox(ForceInit);
					BuildContext.SeedLocalBounds += PCGUtilsDynMeshPathSweep::FromForwardSpace(ForwardBounds.Min, Options.ForwardAxis);
					BuildContext.SeedLocalBounds += PCGUtilsDynMeshPathSweep::FromForwardSpace(ForwardBounds.Max, Options.ForwardAxis);
					BuildContext.SeedData = Cast<const UPCGBasePointData>(Input.Data);
					BuildContext.SeedIndex = Segment;
					FPCGUtilsDynMeshBuildResult BuildResult;
					if (!BuilderOperation->Build(BuildContext, BuildResult) || !BuildResult.IsValid())
					{
						ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("BuilderFailed",
							"Paths input {0}: the Builder produced no mesh for segment {1}."),
							FText::AsNumber(PathIndex), FText::AsNumber(Segment)));
						bSourcesOk = false;
						break;
					}
					Sources[Segment] = BuildResult.MeshData->GetDynamicMesh()->GetMeshPtr();
					if (Segment == 0)
					{
						for (UMaterialInterface* Material : BuildResult.MeshData->GetMaterials())
						{
							Materials.Add(Material);
						}
					}
				}
			}
			else
			{
				FSoftObjectPath MeshPath;
				if (!Settings->StaticMesh.TryReadDataValue(Input.Data, MeshPath, Error, LOCTEXT("StaticMeshLabel", "Static Mesh"), PathIndex))
				{
					ExtrudeAlongPathError(Context, Error);
					continue;
				}
				const TSharedPtr<FExtrudeAlongPathMeshEntry> Entry = ExtrudeAlongPathLoadStaticMesh(Context, MeshPath, PathIndex, MeshCache, Error);
				if (!Entry)
				{
					ExtrudeAlongPathError(Context, Error);
					continue;
				}
				for (const UE::Geometry::FDynamicMesh3*& Source : Sources)
				{
					Source = &Entry->Mesh;
				}
				Materials = Entry->Materials;
			}
			if (!bSourcesOk)
			{
				continue;
			}
			bBuilt = PCGUtilsDynMeshPathSweep::BuildMeshSweep(Path, [&Sources](int32 Segment) { return Sources[Segment]; }, Options, Mesh, Result, Error);
			if (bBuilt && Result.MismatchedSeams > 0 && !Settings->bSuppressWarnings)
			{
				PCGLog::LogWarningOnGraph(ExtrudeAlongPathMessage(FText::Format(LOCTEXT("SeamMismatch",
					"path {0}: the back of segment {1} has {2} vertex positions and the front of segment {3} has {4}, so they "
					"were merged by nearest position ({5} mismatched seams on this path). Give the mesh matching front and back "
					"vertices to weld them exactly."),
					FText::AsNumber(PathIndex), FText::AsNumber(Result.FirstMismatchSegment), FText::AsNumber(Result.FirstMismatchBackCount),
					FText::AsNumber((Result.FirstMismatchSegment + 1) % FMath::Max(1, Path.NumSegments())),
					FText::AsNumber(Result.FirstMismatchFrontCount), FText::AsNumber(Result.MismatchedSeams))), Context);
			}
		}
		if (!bBuilt)
		{
			ExtrudeAlongPathError(Context, FText::Format(LOCTEXT("SweepFailed", "Paths input {0}: {1}."), FText::AsNumber(PathIndex), Error));
			continue;
		}
		if (Result.ClampedCorners > 0 && !Settings->bSuppressWarnings)
		{
			// Warn, not refuse: the mesh is built, only thinner at those corners.
			PCGLog::LogWarningOnGraph(ExtrudeAlongPathMessage(FText::Format(LOCTEXT("MitreClamped",
				"Paths input {0}: the corner at point {1} needs a mitre ratio of {2}, more than Mitre Limit ({3}), so it was "
				"stretched by {3} only and is thinner than the legs there ({4} clamped corners on this path)."),
				FText::AsNumber(PathIndex), FText::AsNumber(Result.FirstClampedPoint), FText::AsNumber(Result.FirstClampedRatio),
				FText::AsNumber(Settings->MitreLimit), FText::AsNumber(Result.ClampedCorners))), Context);
		}

		if (Settings->bApplyPointColors)
		{
			TArray<FVector4> PathColors;
			if (const UPCGBasePointData* PathPointData = Cast<const UPCGBasePointData>(Input.Data))
			{
				for (const FVector4& Color : PathPointData->GetConstColorValueRange())
				{
					PathColors.Add(Color);
				}
				if (!ExtrudeAlongPathHasColor(PathColors))
				{
					PathColors.Reset();
				}
			}
			// All white leaves the mesh as it is: no colour layer is added for it.
			if (!PathColors.IsEmpty() || !ProfileColors.IsEmpty())
			{
				ExtrudeAlongPathApplyColors(Mesh, Result.VertexPathKeys, PathColors, Path.bClosed, ProfileColors);
			}
		}

		if (!EnabledOutputs.IsEmpty())
		{
			ExtrudeAlongPathStampRegions(Mesh, RegionLayer, Result, Path.NumSegments(), Path.bClosed);
		}

		// ── Output ────────────────────────────────────────────────────────────
		UPCGDynamicMeshData* OutputData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshData>(Context);
		OutputData->Initialize(MoveTemp(Mesh), Materials);
		if (FPCGMetadataDomain* OutputDomain = PCGUtilsDataDomain::GetMutableDataDomain(OutputData))
		{
			if (Settings->bCopyDataAttributes)
			{
				PCGUtilsDataDomain::CopyDataAttributes(Input.Data, *OutputDomain, ExcludedAttributes);
			}
		}
		if (Settings->bWriteMeshID)
		{
			// A new mesh: its own data's ID, and no topology operations yet.
			PCGUtilsDynMeshIdentity::Stamp(*OutputData, *OutputData, Settings->Identity, /*bTopologyChanged=*/false);
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	}

	// Named Selection Outputs: bound Selectors reading the region layer stamped on every mesh above.
	FString SourceNode;
#if WITH_EDITOR
	SourceNode = Settings->GetDefaultNodeTitle().ToString();
#else
	SourceNode = Settings->GetClass()->GetName();
#endif
	PCGUtilsDynMeshRegionLayers::EmitNamedOutputs(Context, EnabledOutputs, RegionLayer, SourceNode);

	return true;
}

#undef LOCTEXT_NAMESPACE
