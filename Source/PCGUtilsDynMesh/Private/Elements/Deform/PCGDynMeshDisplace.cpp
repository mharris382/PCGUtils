// Copyright Max Harris

#include "Elements/Deform/PCGDynMeshDisplace.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGTextureData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Engine/Texture2D.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Spatial/PointHashGrid3.h"
#include "Types/PCGUtilsTextureImage.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshDisplace"

const FName UPCGDynMeshDisplaceSettings::TexturePinLabel = TEXT("Texture");

namespace PCGDynMeshDisplaceInternal
{
	/** Number of realized (non-Builder) inputs on the main pin: the indices textures pair with. */
	int32 CountDisplaceConcreteInputs(FPCGContext* Context, FName MainPin)
	{
		int32 Count = 0;
		for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(MainPin))
		{
			Count += (!Input.Data || !Input.Data->IsA<UPCGUtilsDynMeshBuilderFactoryData>()) ? 1 : 0;
		}
		return Count;
	}

	/** Averages the elements of one overlay at a vertex. False when the vertex has none. */
	template <typename OverlayType, typename ValueType>
	bool AverageDisplaceVertexElements(const OverlayType& Overlay, int32 VertexID, TArray<int>& Scratch, ValueType& OutValue)
	{
		Scratch.Reset();
		Overlay.GetVertexElements(VertexID, Scratch);
		if (Scratch.IsEmpty())
		{
			return false;
		}
		ValueType Sum = ValueType(Overlay.GetElement(Scratch[0]));
		for (int32 Index = 1; Index < Scratch.Num(); ++Index)
		{
			Sum += ValueType(Overlay.GetElement(Scratch[Index]));
		}
		OutValue = Sum / static_cast<float>(Scratch.Num());
		return true;
	}
}

UPCGDynMeshDisplaceSettings::UPCGDynMeshDisplaceSettings()
	: Magnitude(10.0, TEXT("DisplaceMagnitude"))
{
}

#if WITH_EDITOR
FText UPCGDynMeshDisplaceSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "DynMesh | Displace");
}

FText UPCGDynMeshDisplaceSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Moves vertices by a texture value: (value - Center) x Magnitude, along the vertex normal or a fixed direction, "
		"scaled per axis by Axis Scale. Vertex Scale can vary Magnitude per vertex from a vertex colour channel or a Painter. The texture comes from the "
		"Texture pin (one for all meshes, or one per mesh) or a texture asset, and is mapped by the mesh UVs, a triplanar "
		"projection (like World Aligned Texture) or one planar projection. With a Selection or Selector, only selected "
		"vertices move. Topology is kept.");
}

EPCGChangeType UPCGDynMeshDisplaceSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshDisplaceSettings, TextureSource))
	{
		// Adds or removes the Texture pin.
		ChangeType |= EPCGChangeType::Structural;
	}
	if (PCGUtilsDynMeshVertexScale::IsPinChange(PropertyChangedEvent, GET_MEMBER_NAME_CHECKED(UPCGDynMeshDisplaceSettings, VertexScale)))
	{
		// Adds or removes the Painter pin.
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

FString UPCGDynMeshDisplaceSettings::GetAdditionalTitleInformation() const
{
	switch (Mapping)
	{
	case EPCGUtilsDynMeshDisplaceMapping::Triplanar:
		return TEXT("Triplanar");
	case EPCGUtilsDynMeshDisplaceMapping::Planar:
		return FString::Printf(TEXT("Planar %s"), *UEnum::GetDisplayValueAsText(PlanarAxis).ToString());
	default:
		return FString();
	}
}

TArray<FPCGPinProperties> UPCGDynMeshDisplaceSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	if (TextureSource == EPCGUtilsDynMeshDisplaceTextureSource::Pin)
	{
		// Mutated data first, then this required dependency, then the optional Selector (base pins: In, Selector).
		FPCGPinProperties TexturePin(TexturePinLabel, FPCGDataTypeIdentifier(EPCGDataType::BaseTexture),
			/*bAllowMultipleConnections*/ true, /*bAllowMultipleData*/ true,
			LOCTEXT("TexturePinTooltip",
				"Texture 2D or render target data (Get Texture Data). One texture displaces every mesh; N textures pair with N meshes by index."));
		Pins.Insert(MoveTemp(TexturePin), FMath::Min(1, Pins.Num()));
	}
	// Optional, so after the Selector.
	PCGUtilsDynMeshVertexScale::AddPainterPin(Pins, VertexScale);
	return Pins;
}

FPCGElementPtr UPCGDynMeshDisplaceSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshDisplaceElement>();
}

bool UPCGDynMeshDisplaceSettings::GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const
{
	OutElementType = UE::Geometry::EGeometryElementType::Vertex;
	return true;
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGDynMeshDisplaceSettings::CreateProcessOperation(FPCGContext* InContext) const
{
	using namespace PCGDynMeshDisplaceInternal;
	check(InContext);

	// Settings invariants, each on its own.
	const bool bProjected = Mapping != EPCGUtilsDynMeshDisplaceMapping::MeshUVs;
	if (bProjected)
	{
		const TCHAR* AxisNames[] = {TEXT("X"), TEXT("Y"), TEXT("Z")};
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (FMath::IsNearlyZero(TileSize[Axis]))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ZeroTileSize",
					"Tile Size.{0} is {1}; every Tile Size component must be non-zero for projected mapping."),
					FText::FromString(AxisNames[Axis]), FText::AsNumber(TileSize[Axis])), InContext);
				return nullptr;
			}
		}
	}
	if (Mapping == EPCGUtilsDynMeshDisplaceMapping::Triplanar && BlendSharpness <= 0.0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("BadSharpness", "Blend Sharpness is {0}; it must be above 0."),
			FText::AsNumber(BlendSharpness)), InContext);
		return nullptr;
	}
	if (Mapping == EPCGUtilsDynMeshDisplaceMapping::MeshUVs && UVChannel < 0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NegativeUVChannel", "UV Channel is {0}; it must be 0 or more."),
			FText::AsNumber(UVChannel)), InContext);
		return nullptr;
	}
	if (DirectionMode == EPCGUtilsDynMeshDisplaceDirection::FixedDirection && Direction.IsNearlyZero())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ZeroDirection",
			"Direction is ({0}, {1}, {2}); Fixed Direction needs a non-zero vector."),
			FText::AsNumber(Direction.X), FText::AsNumber(Direction.Y), FText::AsNumber(Direction.Z)), InContext);
		return nullptr;
	}

	const int32 MeshCount = CountDisplaceConcreteInputs(InContext, GetMainInputPinLabel());

	TSharedPtr<FPCGUtilsDynMeshDisplaceOperation> Operation = MakeShared<FPCGUtilsDynMeshDisplaceOperation>();

	// Painter pin read and external curve loaded here, on the game thread; Execute only evaluates.
	if (!PCGUtilsDynMeshVertexScale::Resolve(InContext, VertexScale, Operation->VertexScale))
	{
		return nullptr;
	}

	// Textures are copied to CPU images here, on the game thread, once per node execution - never in Execute.
	if (TextureSource == EPCGUtilsDynMeshDisplaceTextureSource::Pin)
	{
		const TArray<FPCGTaggedData> Textures = InContext->InputData.GetInputsByPin(TexturePinLabel);
		if (Textures.IsEmpty())
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("NoTexture",
				"Texture: the Texture pin has no data. Connect Texture 2D data (Get Texture Data), or set Texture Source to Texture Asset."), InContext);
			return nullptr;
		}
		if (Textures.Num() != 1 && Textures.Num() != MeshCount)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TextureCountMismatch",
				"Texture: the Texture pin has {0} textures but the {1} pin has {2} meshes. Give one texture for every mesh, or exactly one per mesh."),
				FText::AsNumber(Textures.Num()), FText::FromName(GetMainInputPinLabel()), FText::AsNumber(MeshCount)), InContext);
			return nullptr;
		}
		for (int32 Index = 0; Index < Textures.Num(); ++Index)
		{
			TSharedPtr<FPCGUtilsTextureImage> Image = MakeShared<FPCGUtilsTextureImage>();
			FText Error;
			if (!PCGUtilsTextureImage::ReadPCGTextureData(Textures[Index].Data, *Image, Error))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TextureReadFailed", "Texture (texture {0}): {1}"),
					FText::AsNumber(Index), Error), InContext);
				return nullptr;
			}
			Operation->Images.Add(Image);
		}
	}
	else
	{
		if (TextureAsset.IsNull())
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("NoTextureAsset",
				"Texture Asset is not set; Texture Source is Texture Asset, so it is required."), InContext);
			return nullptr;
		}
		UTexture2D* Texture = TextureAsset.LoadSynchronous();
		if (!Texture)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TextureAssetLoadFailed", "Texture Asset '{0}' could not be loaded."),
				FText::FromString(TextureAsset.ToString())), InContext);
			return nullptr;
		}
		TSharedPtr<FPCGUtilsTextureImage> Image = MakeShared<FPCGUtilsTextureImage>();
		FText Error;
		if (!PCGUtilsTextureImage::ReadTexture2D(Texture, *Image, Error))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TextureAssetReadFailed", "Texture Asset: {0}"), Error), InContext);
			return nullptr;
		}
		Operation->Images.Add(Image);
	}

	Operation->Channel = Channel;
	Operation->Center = Center;
	Operation->Mapping = Mapping;
	Operation->UVChannel = UVChannel;
	Operation->UVScale = UVScale;
	Operation->Projection.Size = TileSize;
	Operation->Projection.Offset = UVOffset;
	Operation->Projection.Sharpness = BlendSharpness;
	Operation->PlanarAxis = PlanarAxis;
	Operation->MeshToProjection = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
		InContext, nullptr, ProjectionSpace == EPCGUtilsDynMeshDisplaceSpace::World);
	Operation->DirectionMode = DirectionMode;
	Operation->Direction = Direction.GetSafeNormal();
	Operation->Magnitude = Magnitude;
	Operation->AxisScale = AxisScale;
	Operation->bAverageCoincidentVertices = bAverageCoincidentVertices;
	Operation->CoincidentTolerance = CoincidentTolerance;
	Operation->bRecomputeNormals = bRecomputeNormals;
	Operation->SelectionBlend = SelectionBlend;
	return Operation;
}

float FPCGUtilsDynMeshDisplaceOperation::ChannelValue(const FLinearColor& Color, EPCGUtilsDynMeshDisplaceChannel InChannel)
{
	switch (InChannel)
	{
	case EPCGUtilsDynMeshDisplaceChannel::Green: return Color.G;
	case EPCGUtilsDynMeshDisplaceChannel::Blue: return Color.B;
	case EPCGUtilsDynMeshDisplaceChannel::Alpha: return Color.A;
	case EPCGUtilsDynMeshDisplaceChannel::Luminance: return 0.2126f * Color.R + 0.7152f * Color.G + 0.0722f * Color.B;
	case EPCGUtilsDynMeshDisplaceChannel::Red:
	default: return Color.R;
	}
}

bool FPCGUtilsDynMeshDisplaceOperation::Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation, FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	using namespace UE::Geometry;
	using namespace PCGDynMeshDisplaceInternal;

	// Vertices move; connectivity and therefore the selection survive.
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Preserve;

	const int32 ImageIndex = Images.Num() == 1 ? 0 : Invocation.InputIndex;
	if (!Images.IsValidIndex(ImageIndex) || !Images[ImageIndex] || !Images[ImageIndex]->IsValid())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoImageForInput",
			"Texture (input {0}): there is no texture for this input ({1} textures were read)."),
			FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Images.Num())), Invocation.Context);
		return false;
	}
	const FPCGUtilsTextureImage& Image = *Images[ImageIndex];

	double MagnitudeValue = Magnitude.Constant;
	if (!Magnitude.IsConstant())
	{
		const UPCGDynamicMeshData* Source = Invocation.SourceMeshData ? Invocation.SourceMeshData : Invocation.MeshData;
		FText Error;
		if (!Magnitude.TryReadDataValue(Source, MagnitudeValue, Error, LOCTEXT("MagnitudeLabel", "Magnitude"), Invocation.InputIndex))
		{
			PCGLog::LogErrorOnGraph(Error, Invocation.Context);
			return false;
		}
	}

	FPCGUtilsMeshTargetHandle Handle = FPCGUtilsMeshTargetFunctions::CreateTargetInPlace(Invocation, EPCGUtilsMeshTargetPreparation::FullMeshCopy);
	if (!Handle.IsValid())
	{
		return false;
	}

	if (!Handle.IsEmptySelectionNoOp())
	{
		// Per-vertex Magnitude, evaluated for the moved vertices only (the selection, or every vertex), on the still
		// unmoved working mesh. Unselected vertices are restored afterwards, so they never need a value.
		PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues Scales;
		if (VertexScale.IsEnabled())
		{
			const UE::Geometry::FDynamicMesh3& Unmoved = *Handle.GetTargetMesh()->GetMeshPtr();
			TArray<int32> SelectedVertices;
			if (Handle.IsSelection())
			{
				Handle.GetSelection().ProcessByVertexID(Unmoved, [&SelectedVertices](int32 VertexID) { SelectedVertices.Add(VertexID); }, false);
			}
			if (!PCGUtilsDynMeshVertexScale::EvaluateForInput(VertexScale, Invocation.Context, Invocation.MeshData, Unmoved,
				Invocation.InputIndex, Invocation.InputCount, Handle.IsSelection() ? &SelectedVertices : nullptr, Scales))
			{
				return false;
			}
		}

		bool bSucceeded = true;
		const bool bWholeMesh = !Handle.IsSelection();
		Handle.GetTargetMesh()->EditMesh([&](FDynamicMesh3& Mesh)
		{
			const FDynamicMeshAttributeSet* Attributes = Mesh.HasAttributes() ? Mesh.Attributes() : nullptr;
			const FDynamicMeshUVOverlay* UVs = nullptr;
			if (Mapping == EPCGUtilsDynMeshDisplaceMapping::MeshUVs)
			{
				const int32 LayerCount = Attributes ? Attributes->NumUVLayers() : 0;
				if (UVChannel >= LayerCount)
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MissingUVChannel",
						"UV Channel (input {0}): UV Channel is {1} but the mesh has {2} UV channels (valid: 0 to {3})."),
						FText::AsNumber(Invocation.InputIndex), FText::AsNumber(UVChannel), FText::AsNumber(LayerCount),
						FText::AsNumber(LayerCount - 1)), Invocation.Context);
					bSucceeded = false;
					return;
				}
				UVs = Attributes->GetUVLayer(UVChannel);
			}

			const FDynamicMeshNormalOverlay* NormalOverlay = Attributes ? Attributes->PrimaryNormals() : nullptr;
			const bool bIdentitySpace = MeshToProjection.Equals(FTransform::Identity);
			const int32 Axis = static_cast<int32>(PlanarAxis);
			auto SampleImage = [&Image](const FVector2d& UV) { return Image.SampleBilinearWrapped(UV); };

			// Everything is read from the unmoved mesh first, then applied.
			TArray<FVector3d> Offsets;
			Offsets.Init(FVector3d::Zero(), Mesh.MaxVertexID());
			int32 NoUVCount = 0;
			TArray<int> Scratch;
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				FVector3f OverlayNormal;
				FVector3d Normal;
				if (NormalOverlay && AverageDisplaceVertexElements(*NormalOverlay, VertexID, Scratch, OverlayNormal))
				{
					Normal = FVector3d(OverlayNormal);
				}
				else if (Mesh.HasVertexNormals())
				{
					Normal = FVector3d(Mesh.GetVertexNormal(VertexID));
				}
				else
				{
					Normal = FMeshNormals::ComputeVertexNormal(Mesh, VertexID);
				}
				Normal.Normalize();

				const FVector3d Position = Mesh.GetVertex(VertexID);
				const FVector3d ProjectedPosition = bIdentitySpace ? Position : MeshToProjection.TransformPosition(Position);
				const FVector3d ProjectedNormal = bIdentitySpace ? Normal
					: PCGUtilsDynMeshSpaceHelpers::TransformNormalToWorld(MeshToProjection, Normal).GetSafeNormal();

				float Value = 0.0f;
				switch (Mapping)
				{
				case EPCGUtilsDynMeshDisplaceMapping::MeshUVs:
				{
					Scratch.Reset();
					UVs->GetVertexElements(VertexID, Scratch);
					if (Scratch.IsEmpty())
					{
						++NoUVCount;
						continue;
					}
					// A seam vertex averages the samples at each of its UVs, as Geometry Script's displace does.
					for (const int ElementID : Scratch)
					{
						const FVector2d UV = FVector2d(UVs->GetElement(ElementID)) * UVScale + Projection.Offset;
						Value += ChannelValue(Image.SampleBilinearWrapped(UV), Channel);
					}
					Value /= static_cast<float>(Scratch.Num());
					break;
				}
				case EPCGUtilsDynMeshDisplaceMapping::Triplanar:
				{
					const FVector4f Sample = PCGUtilsTriplanar::Sample(ProjectedPosition, ProjectedNormal, Projection, SampleImage);
					Value = ChannelValue(FLinearColor(Sample), Channel);
					break;
				}
				case EPCGUtilsDynMeshDisplaceMapping::Planar:
				default:
				{
					const FVector4f Sample = PCGUtilsTriplanar::SamplePlanar(ProjectedPosition, Axis, Projection, SampleImage);
					Value = ChannelValue(FLinearColor(Sample), Channel);
					break;
				}
				}

				const double Amount = (static_cast<double>(Value) - Center) * Scales.Apply(VertexID, MagnitudeValue);
				const FVector3d MoveDirection = DirectionMode == EPCGUtilsDynMeshDisplaceDirection::FixedDirection ? Direction : ProjectedNormal;
				const FVector3d ProjectedOffset = MoveDirection * Amount * AxisScale;
				Offsets[VertexID] = bIdentitySpace ? ProjectedOffset : MeshToProjection.InverseTransformVector(ProjectedOffset);
			}

			if (NoUVCount > 0)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("VerticesWithoutUVs",
					"UV Channel (input {0}): {1} vertices have no UV in channel {2} and were not moved."),
					FText::AsNumber(Invocation.InputIndex), FText::AsNumber(NoUVCount), FText::AsNumber(UVChannel)), Invocation.Context);
			}

			if (bAverageCoincidentVertices)
			{
				const double Radius = FMath::Max(CoincidentTolerance, UE_DOUBLE_KINDA_SMALL_NUMBER);
				TPointHashGrid3d<int32> Grid(Radius * 2.0, INDEX_NONE);
				Grid.Reserve(Mesh.VertexCount());
				for (const int32 VertexID : Mesh.VertexIndicesItr())
				{
					Grid.InsertPointUnsafe(VertexID, Mesh.GetVertex(VertexID));
				}
				TArray<bool> Grouped;
				Grouped.Init(false, Mesh.MaxVertexID());
				TArray<int32> Group;
				for (const int32 VertexID : Mesh.VertexIndicesItr())
				{
					if (Grouped[VertexID])
					{
						continue;
					}
					const FVector3d Position = Mesh.GetVertex(VertexID);
					Group.Reset();
					Grid.FindPointsInBall(Position, Radius,
						[&Mesh, &Position](const int32& Other) { return FVector3d::DistSquared(Mesh.GetVertex(Other), Position); },
						Group, [&Grouped](const int32& Other) { return Grouped[Other]; });
					if (Group.Num() < 2)
					{
						Grouped[VertexID] = true;
						continue;
					}
					FVector3d Sum = FVector3d::Zero();
					for (const int32 Member : Group)
					{
						Sum += Offsets[Member];
					}
					const FVector3d Average = Sum / static_cast<double>(Group.Num());
					for (const int32 Member : Group)
					{
						Offsets[Member] = Average;
						Grouped[Member] = true;
					}
				}
			}

			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				Mesh.SetVertex(VertexID, Mesh.GetVertex(VertexID) + Offsets[VertexID]);
			}

			if (bRecomputeNormals && bWholeMesh)
			{
				if (NormalOverlay)
				{
					FMeshNormals::QuickRecomputeOverlayNormals(Mesh);
				}
				else if (Mesh.HasVertexNormals())
				{
					FMeshNormals::QuickComputeVertexNormals(Mesh);
				}
			}
		}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);

		if (!bSucceeded)
		{
			return false;
		}
	}

	// Composites straight back into Invocation.MeshData (CreateTargetInPlace adopted it): unselected vertices are restored.
	FPCGUtilsMeshTargetFunctions::RestoreVertexPositions(Handle, SelectionBlend);
	if (bRecomputeNormals)
	{
		// A no-op for a whole mesh, which was recomputed above.
		FPCGUtilsMeshTargetFunctions::RecomputeSelectionAffectedNormals(Handle);
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
