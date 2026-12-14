#pragma once

#include "CoreMinimal.h"
#include "Components/SplineMeshComponent.h"
#include "GeometryScript/MeshBooleanFunctions.h"
#include "PCGSettings.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGUtilsSettingsBase.h"
#include "PCGSplineToDynamicMesh.generated.h"

class UStaticMesh;

/** Bakes a spline mesh for every segment of each input PCG spline. */
UCLASS(BlueprintType, ClassGroup = (Procedural), Category="PCGUtils|DynMesh", meta=(Keywords="DynMesh mesh spline from to convert"))
class PCGUTILSDYNMESH_API UPCGSplineToDynamicMeshSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshCreation);
	}
	virtual FName GetDefaultNodeName() const override { return TEXT("SplineMeshToDynMesh"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title;	}
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	TObjectPtr<UStaticMesh> StaticMesh;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bUseDataAttributeStaticMesh;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, EditCondition = "bUseDataAttributeStaticMesh", EditConditionHides, ToolTip="Allows spline input to provide static mesh as attribute, Must be a Data domain static mesh attribute.  If attribute is not found, the constant static mesh will be used"))
	FName StaticMeshAttributeName = FName(TEXT("@Data.Mesh"));
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, EditCondition = "bUseDataAttributeStaticMesh", EditConditionHides))
	bool bWarnIfAttributeMissing = true;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	TEnumAsByte<ESplineMeshAxis::Type> ForwardAxis = ESplineMeshAxis::X;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	FVector SplineUpDirection = FVector::UpVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bSmoothInterpRollScale = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0", UIMin = "0"))
	int32 RenderLODIndex = 0;

	/** Multiplier applied to the PCG spline's endpoint tangents before deformation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	float TangentScale = 1.0f;

	/**
	 * Converts the generated world-space mesh into the PCG target actor's local space after spline deformation.
	 * Enable this when the resulting Dynamic Mesh or baked Static Mesh will be attached to that actor.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output", meta = (PCG_Overridable))
	bool bConvertWorldToActorLocal = true;

	/** Boolean-union all segment meshes belonging to an input spline into one output mesh. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output", meta = (PCG_Overridable))
	bool bUnionSegments = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output", meta = (PCG_Overridable, EditCondition = "bUnionSegments", EditConditionHides, ShowOnlyInnerProperties))
	FGeometryScriptMeshBooleanOptions UnionOptions;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGUTILSDYNMESH_API FPCGSplineToDynamicMeshElement : public IPCGElement
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
