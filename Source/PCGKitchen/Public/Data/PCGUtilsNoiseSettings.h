// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

#include "PCGUtilsNoiseSettings.generated.h"

/**
 * Blend mode for combining multiple noise operations
 */
UENUM(BlueprintType)
enum class EPCGUtilsNoiseBlendMode : uint8
{
	Blend UMETA(DisplayName = "Blend (Weighted Average)", ToolTip="Weighted average of all noise values"),
	Add UMETA(DisplayName = "Add", ToolTip="Add all noise values (clamped)"),
	Multiply UMETA(DisplayName = "Multiply", ToolTip="Multiply all noise values"),
	Min UMETA(DisplayName = "Min", ToolTip="Take minimum value"),
	Max UMETA(DisplayName = "Max", ToolTip="Take maximum value"),
	Subtract UMETA(DisplayName = "Subtract", ToolTip="Subtract subsequent values from first"),
	Screen UMETA(DisplayName = "Screen", ToolTip="Screen blend (1 - (1-a)*(1-b))"),
	Overlay UMETA(DisplayName = "Overlay", ToolTip="Overlay blend"),
	SoftLight UMETA(DisplayName = "Soft Light", ToolTip="Soft light blend"),
	First UMETA(DisplayName = "First Valid", ToolTip="Take the first non-zero value"),
};

/** The kinds of noise a noise setting can describe. */
UENUM(BlueprintType)
enum class EPCGUtilsNoiseFactoryType : uint8
{
	Perlin,
	FBM,
	Curl,
	Simplex,
	Value,
	White,
	Voronoi,
	Worley,
	Swiss,
	Marble,
	Gabor
};

/** What a Voronoi noise returns for a point. */
UENUM(BlueprintType)
enum class EPCGUtilsVoronoiOutputType : uint8
{
	CellValue UMETA(DisplayName = "Cell Value"),
	Distance UMETA(DisplayName = "Distance to Center"),
	EdgeDistance UMETA(DisplayName = "Edge Distance"),
	Crackle UMETA(DisplayName = "Crackle (F2-F1)")
};

/**
 * One noise, described by plain values: its type, shared settings, and the settings only that type uses.
 *
 * The plugin itself does not evaluate it. It is meant as a graph parameter: a graph reads the fields and builds whatever
 * noise it likes from them. The MakeNoise and MakeNoises sample graphs turn it into PCGEx noise nodes. There is
 * deliberately no PCGEx dependency here. The enum entries follow PCGEx's names and order.
 */
USTRUCT(BlueprintType)
struct PCGKITCHEN_API FPCGUtilsNoiseFactorySettings
{
	GENERATED_BODY()

	/** Which noise to make. Settings the chosen type does not use are hidden. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings")
	EPCGUtilsNoiseFactoryType NoiseType = EPCGUtilsNoiseFactoryType::Perlin;

	/** Scale of the noise on each axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (AllowPreserveRatio))
	FVector NoiseScale = FVector(1.0f, 1.0f, 1.0f);

	/** How much this noise counts when several are combined. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings|Blending")
	float BlendingWeight = 1.0f;

	/** How this noise is combined with others. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings|Blending")
	EPCGUtilsNoiseBlendMode BlendMode = EPCGUtilsNoiseBlendMode::Blend;

	/** Multiplies the output value, after contrast. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings|Blending")
	float Scale = 1.0f;

	/** 1 leaves the noise unchanged. Higher is more contrast, lower is less. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings")
	float Contrast = 1.0f;

	/** How quickly the noise varies over distance. Higher gives smaller features. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings")
	float Frequency = 0.01f;

	///--------------------------------------------
	///  Multiple Noises Settings

	/** How many layers of finer noise are added together. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType != EPCGUtilsNoiseFactoryType::Voronoi && NoiseType != EPCGUtilsNoiseFactoryType::White  && NoiseType != EPCGUtilsNoiseFactoryType::Worley&& NoiseType != EPCGUtilsNoiseFactoryType::Marble && NoiseType != EPCGUtilsNoiseFactoryType::Gabor", EditConditionHides, ClampMin =1,ClampMax=16))
	int32 Octaves = 1;

	/** How much the frequency grows with each octave. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType != EPCGUtilsNoiseFactoryType::Voronoi && NoiseType != EPCGUtilsNoiseFactoryType::White  && NoiseType != EPCGUtilsNoiseFactoryType::Worley&& NoiseType != EPCGUtilsNoiseFactoryType::Marble && NoiseType != EPCGUtilsNoiseFactoryType::Gabor", EditConditionHides))
	float Lacunarity = 2.0f;

	/** How much strength each octave keeps from the one before. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType != EPCGUtilsNoiseFactoryType::Voronoi && NoiseType != EPCGUtilsNoiseFactoryType::White  && NoiseType != EPCGUtilsNoiseFactoryType::Worley && NoiseType != EPCGUtilsNoiseFactoryType::Marble && NoiseType != EPCGUtilsNoiseFactoryType::Gabor", EditConditionHides, ClampMin =0.0,ClampMax=1.0))
	float Persistence = .5f;

	///--------------------------------------------
	///  Curl Noise Settings

	/** Step used to measure the slope the curl is computed from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Curl", EditConditionHides))
	float Epsilon = 0.001f;

	/** Strength of the curl. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Curl", EditConditionHides, ClampMin =0.0,ClampMax=10))
	float CurlScale = 1.0f;

	///--------------------------------------------
	///  Voronoi Noise Settings (also Worley)

	/** What each Voronoi cell returns. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Voronoi", EditConditionHides))
	EPCGUtilsVoronoiOutputType VoronoiOutputType = EPCGUtilsVoronoiOutputType::Distance;

	/** 0 places cells on a regular grid, 1 is fully random. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Voronoi || NoiseType == EPCGUtilsNoiseFactoryType::Worley ", EditConditionHides, ClampMin =0.0,ClampMax=1.0))
	float Jitter = 1.0f;

	/** Blends neighboring cells together. Only the Distance output uses it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Voronoi", EditConditionHides, ClampMin =0.0,ClampMax=1.0))
	float Smoothness = 0.0f;

	///--------------------------------------------
	/// Swiss Noise Settings

	/** How strongly slopes erode the noise. 0 is ordinary FBM. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Swiss", EditConditionHides, ClampMin =0.0,ClampMax=2.0))
	float ErosionStrength = 0.8f;

	/** How much slopes warp the noise. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Swiss", EditConditionHides, ClampMin =0.0,ClampMax=1.0))
	float WarpFactor = 0.15f;

	///--------------------------------------------
	/// Marble Noise Settings

	/** Direction of the veins: 0 = X, 1 = Y, 2 = Z, 3 = Radial. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Marble",EditConditionHides, ClampMin =0, ClampMax = 3))
	int32 MarbleDirection = 0;

	/** Frequency of the veins. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Marble",EditConditionHides,ClampMin =0.1, ClampMax = 20.0))
	float VeinFrequency = 5.0;

	/** How much turbulence distorts the veins. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Marble",EditConditionHides,ClampMin =0.0, ClampMax = 5.0))
	float TurbulenceStrength = 1.0f;

	/** How many layers of turbulence are added together. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Marble",EditConditionHides,ClampMin =1, ClampMax = 8))
	int32 TurbulenceOctaves = 4;

	/** Sharpness of the vein edges. Higher is sharper. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Marble",EditConditionHides,ClampMin =0.0, ClampMax = 8.0))
	float VeinSharpness = 1.0f;

	///--------------------------------------------
	/// Gabor Noise Settings
	/** Direction of the Gabor pattern. Its length does not matter. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Gabor",EditConditionHides))
	FVector Direction = FVector(1.0f, 0.0f, 0.0f);

	/** How directional the pattern is. Lower is more directional. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Gabor", EditConditionHides, ClampMin =0.0,ClampMax=10))
	float Bandwidth = 10.0f;

	/** How many impulses are placed in each cell. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Gabor", EditConditionHides, ClampMin =1, ClampMax=32))
	int32 ImpulsesPerCell = 8;

	/** Radius of each impulse. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Noise Settings", meta = (EditCondition="NoiseType == EPCGUtilsNoiseFactoryType::Gabor", EditConditionHides, ClampMin =0.5, ClampMax=4.0))
	float KernelRadius = 4.0;
};
