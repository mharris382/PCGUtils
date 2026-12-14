// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

#include "PCGUtilsDynMeshSpace.generated.h"

/**
 * The space a DynMesh setting (a direction, a projection, a gradient frame) is expressed in. DynMesh geometry is
 * target-actor local by default; World goes through the PCG target actor's transform. The owning setting's tooltip
 * says what is measured in it. Saved by name: new values may be added, existing names must stay.
 *
 * Not to be confused with EPCGUtilsDynMeshBuilderSpace (where a Builder places its mesh) or
 * EPCGUtilsDynMeshTransformSpace (the frame of a mesh transform).
 */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshSpace : uint8
{
	MeshLocal UMETA(DisplayName="DynMesh Local", ToolTip="The DynMesh's own coordinates (the module default: target-actor local)."),
	World UMETA(DisplayName="World", ToolTip="World coordinates, converted to and from the DynMesh's coordinates through the PCG target actor's transform.")
};
