// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "OverrideGraphs.h"
#include "UObject/ObjectMacros.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/PCGMetadataCommon.h"
#include "PCGUtilsComponentData.generated.h"

// USTRUCT(BlueprintType)
// struct PCGKITCHEN_API FPCGEffectorData
// {
// 	GENERATED_BODY()
// 	
// 	float EffectorFalloff = 1.0f;
// 	float EffectorDistance = 1000.0f;
// 	
// };

/**
 * 
 */
USTRUCT(BlueprintType)
struct PCGKITCHEN_API FPathComponentData
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PCG")
	FPCGOverrideGraph ProcessPathGraph;

	/** Optional authored path label, independent of the component's object name and GroupID. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PCG")
	FName PathName = NAME_None;
	
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PCG", meta = (DisplayName = "PathGroup", ToolTip = "General Purpose path ID. intended use case is to make it easy to union grouped path into single path"))
	int32 GroupID = 0;
	


	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category= "PCG", meta = (InlineEditConditionToggle))
	bool bSetPathDensity = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category= "PCG", meta = (EditCondition="bSetPathDensity", UIMin=0, UIMax=1))
	float PathDensity = 1.0f;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category= "PCG", meta = (InlineEditConditionToggle))
	bool bSetPathColor = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category= "PCG", meta = (EditCondition="bSetPathColor"))
	FLinearColor PathColor = FLinearColor(1.0f, 1.0f, 1.0f);
	
	
	//TODO: use bool flag for gizmo drawing purposes
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category= "PCG", meta = (InlineEditConditionToggle))
	bool bHasPathHeight = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PCG" , meta = (DisplayName= "PathHeight",EditCondition="bHasPathHeight"))
	float Height = 0.0f;
	
	//TODO: use bool flag for gizmo drawing purposes
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category= "PCG", meta = (InlineEditConditionToggle))
	bool bHasPathWidth = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PCG" , meta = (DisplayName= "PathWidth",EditCondition="bHasPathWidth"))
	float PathWidth = 0.0f;
	
	
	float GetPathDensity() const { return bSetPathDensity ? PathDensity : 1.0f; }
	FLinearColor GetPathColor() const { return bSetPathColor ? PathColor : FLinearColor::White; }
	
};


USTRUCT(BlueprintType)
struct PCGKITCHEN_API FGetPathElementSettingsConfiguration
{
	GENERATED_BODY()

	/** Write the authored PathName as an optional Name attribute in @Data. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bExtractPathName = false;

	/** Name of the optional @Data Name attribute containing the authored path label. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition="bExtractPathName", EditConditionHides))
	FName PathNameAttributeName = TEXT("PathName");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (InlineEditConditionToggle))
	bool bExtractProcessPathGraph = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (EditCondition = "bExtractProcessPathGraph"))
	FString ProcessPathGraphAttributeName = TEXT("ProcessPathGraph");


	
		
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(InlineEditConditionToggle))
	bool bExtractGroup = true;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(EditCondition = "bExtractGroup"))
	FString GroupAttributeName = TEXT("PathGroup");
	
	
	
	
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(InlineEditConditionToggle))
	bool bExtractDensity = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(EditCondition = "bExtractDensity"))
	FString PathDensityAttributeName = TEXT("PathDensity");
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(InlineEditConditionToggle))
	bool bExtractColor = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(EditCondition = "bExtractColor"))
	FString ColorAttributeName = TEXT("PathColor");

	
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (InlineEditConditionToggle))
	bool bExtractHeight = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (EditCondition = "bExtractHeight"))
	FString HeightAttributeName = TEXT("PathHeight");
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (InlineEditConditionToggle))
	bool bExtractWidth = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (EditCondition = "bExtractWidth"))
	FString WidthAttributeName = TEXT("PathWidth");
};


/**
 * Every field's Category is the struct's own name on purpose. When a component shows this struct with
 * ShowOnlyInnerProperties, the Details panel puts a field whose category equals the struct name under the owning
 * property's category, so the fields appear under the component's own header (Marker) instead of a second one.
 */
USTRUCT(BlueprintType)
struct PCGKITCHEN_API FPointComponentData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PointComponentData")
	FPCGOverrideGraph ProcessPointGraph;

	/** Optional authored marker label, shared by the points supplied by this component. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PointComponentData")
	FName MarkerName = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PointComponentData", meta = (DisplayName = "GroupID", ToolTip = "General Purpose path ID. intended use case is to make it easy to union grouped path into single path"))
	int32 GroupID = 0;



	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PointComponentData", meta = (InlineEditConditionToggle))
	bool bSetPointDensity = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PointComponentData", meta = (EditCondition="bSetPointDensity", UIMin=0, UIMax=1))
	float PointDensity = 1.0f;

	/** Controls the size of the full-density core inside the point bounds. Lower values produce softer edges. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PointComponentData",
		meta=(ClampMin="0.0", ClampMax="1.0", UIMin="0.0", UIMax="1.0"))
	float Steepness = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PointComponentData", meta = (InlineEditConditionToggle))
	bool bSetPointColor = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PointComponentData", meta = (EditCondition="bSetPointColor"))
	FLinearColor PointColor = FLinearColor(1.0f, 1.0f, 1.0f);
	
	
	//UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PCG", meta = (DisplayName = "Point Falloff", ToolTip = "General Purpose falloff value. intended for cases where the marker has an influence radius"))
	//float PointFalloff = 0.0f;
	
	float GetPointDensity() const { return bSetPointDensity ? PointDensity : 1.0f; }
	FLinearColor GetPointColor() const { return bSetPointColor ? PointColor : FLinearColor::White; }
};

USTRUCT(BlueprintType)
struct PCGKITCHEN_API FGetPointElementSettingsConfiguration
{
	GENERATED_BODY()

	/** Write the authored MarkerName as an optional Name attribute in the selected Attribute Domain. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bExtractMarkerName = false;

	/** Name of the optional Name attribute containing the authored marker label, shared by its output points. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition="bExtractMarkerName", EditConditionHides))
	FName MarkerNameAttributeName = TEXT("MarkerName");

	/** Domain used for per-point attributes. Process Point Graph is always written to @Data. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(ValidEnumValues="Data, Elements"))
	EPCGUtilsMetadataDomain AttributeDomain = EPCGUtilsMetadataDomain::Elements;

	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (InlineEditConditionToggle))
	bool bExtractProcessPointGraph = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (EditCondition = "bExtractProcessPointGraph"))
	FString ProcessPointGraphAttributeName = TEXT("PointOverride");
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(InlineEditConditionToggle))
	bool bExtractGroup = true;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(EditCondition = "bExtractGroup"))
	FString GroupAttributeName = TEXT("GroupID");
	
	//UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(InlineEditConditionToggle))
	//bool bExtractFalloff = false;
	//
	//UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(EditCondition = "bExtractFalloff"))
	//FString FalloffAttributeName = TEXT("PointFalloff");
};

USTRUCT(BlueprintType)
struct PCGKITCHEN_API FGetComponentDataSettings
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output")
	bool bOutputActorReference = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (EditCondition = "bOutputActorReference", EditConditionHides))
	FString ActorReferenceAttributeName = TEXT("ActorReference");
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output")
	bool bOutputComponentReference = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (EditCondition = "bOutputComponentReference", EditConditionHides))
	FString ComponentReferenceAttributeName = TEXT("ComponentReference");
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (DisplayName = "Output Component Relative Transform"))
	bool bOutputComponentTransform = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta = (EditCondition = "bOutputComponentTransform", EditConditionHides))
	FString RelativeTransformAttributeName = TEXT("RelativeTransform");

	/**
	 * Don't log the warnings the components' modifier stacks report while this node reads them (a Mirror path end
	 * that is farther than Merge Distance from its plane, for example). The data is the same either way. Errors are
	 * still logged. Used by the Get nodes that run modifier stacks (Get PCG Path Data, Get Shape Path Data, Get PCG
	 * Spline Data, Get Marker Data, Get PCG Point Data); the other nodes that share these settings ignore it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category="Settings")
	bool bSuppressWarnings = false;
};



UCLASS()
class PCGKITCHEN_API UPCGUtilPathDataLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	static void GetPathDataFromSettings(UPCGMetadata* Meta, const FGetPathElementSettingsConfiguration* Settings, const FPathComponentData* Data);
	static void GetComponentDataFromSettings(UPCGMetadata* Meta, const FGetComponentDataSettings* Settings, USceneComponent* Data);
	
	static void GetPointDataFromSettings(UPCGMetadata* Meta, const FGetPointElementSettingsConfiguration* Settings, const FPointComponentData* Data, const FPCGMetadataDomainID Domain = PCGMetadataDomainID::Data, const int64 Key = -1);
//	static bool AssignGroupIDAttribute(UPCGMetadata* Meta, FName AttributeName, const FPathComponentData* Data);
//	static bool AssignPathHeightAttribute(UPCGMetadata* Meta, FName AttributeName, const FPathComponentData* Data);
//	static bool AssignProcessPathGraphAttribute(UPCGMetadata* Meta, FName AttributeName, const FPathComponentData* Data);
//	static bool AssignPathColorAttribute(UPCGMetadata* Meta, FName AttributeName, const FPathComponentData* Data, FLinearColor DefaultColor = FLinearColor::White, bool bAlwaysCreateAttribute = false);
//	static bool AssignPathDensityAttribute(UPCGMetadata* Meta, FName AttributeName, const FPathComponentData* Data, float DefaultDensity = 1.0f, bool bAlwaysCreateAttribute = false);
};
