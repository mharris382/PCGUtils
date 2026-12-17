// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"

class UPCGData;
class UTexture2D;

/**
 * A texture copied to CPU memory as linear colours, with wrapped bilinear sampling.
 *
 * Immutable once filled, so one image may be sampled from several worker threads at once. Pixel (0, 0) is the
 * top-left texel and sits at UV (0.5 / Width, 0.5 / Height): UV (0, 0) is the top-left corner of the image, as in
 * Unreal materials. UVs outside 0..1 repeat.
 *
 * Fill it with PCGUtilsTextureImage::ReadPCGTextureData (a PCG texture pin) or ReadTexture2D (a texture asset), or
 * set the members directly (tests, generated images).
 */
struct PCGKITCHENDYNMESH_API FPCGUtilsTextureImage
{
	int32 Width = 0;
	int32 Height = 0;
	/** Row-major, Width * Height entries, row 0 at the top. */
	TArray<FLinearColor> Pixels;

	bool IsValid() const { return Width > 0 && Height > 0 && Pixels.Num() == Width * Height; }

	/** Texel at (X, Y), both wrapped into range. */
	FLinearColor GetPixelWrapped(int32 X, int32 Y) const;

	/** Bilinear sample with texel values at texel centres, wrapping across the edges (the image tiles). */
	FLinearColor SampleBilinearWrapped(const FVector2d& UV) const;
};

namespace PCGUtilsTextureImage
{
	/**
	 * Copies PCG texture data (Get Texture Data, render target data: any UPCGTexture2DSingleBaseData) to an image.
	 * Only the pixels are taken; the data's own transform, tiling, rotation and filter are ignored. Values are what
	 * PCG read back, which is not gamma-converted (an sRGB texture reads as its stored bytes / 255).
	 *
	 * PCG reads texture inputs back to the CPU before an element executes, so by the time a node calls this the
	 * readback has finished; if it failed there are no pixels and this returns false. Fails, with the exact reason
	 * in OutError, when the data is null, is not single 2D texture data (texture arrays, virtual textures), has
	 * zero resolution, or has no CPU pixels.
	 */
	PCGKITCHENDYNMESH_API bool ReadPCGTextureData(const UPCGData* Data, FPCGUtilsTextureImage& OutImage, FText& OutError);

	/**
	 * Copies a texture asset to an image through Modeling's AssetUtils::ReadTexture: in the editor it reads the
	 * texture's source data (exact, any compression); in a cooked game only uncompressed platform data can be read
	 * (Compression Settings: VectorDisplacementmap (RGBA8)). sRGB textures are converted to linear. Game thread only.
	 * Fails, with the reason in OutError, when the texture is null or cannot be read.
	 */
	PCGKITCHENDYNMESH_API bool ReadTexture2D(UTexture2D* Texture, FPCGUtilsTextureImage& OutImage, FText& OutError);
}
