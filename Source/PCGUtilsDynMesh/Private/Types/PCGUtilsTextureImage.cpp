// Copyright Max Harris

#include "Types/PCGUtilsTextureImage.h"

#include "AssetUtils/Texture2DUtil.h"
#include "Data/PCGTextureData.h"
#include "Engine/Texture2D.h"
#include "Image/ImageBuilder.h"

#define LOCTEXT_NAMESPACE "PCGUtilsTextureImage"

FLinearColor FPCGUtilsTextureImage::GetPixelWrapped(int32 X, int32 Y) const
{
	X = ((X % Width) + Width) % Width;
	Y = ((Y % Height) + Height) % Height;
	return Pixels[Y * Width + X];
}

FLinearColor FPCGUtilsTextureImage::SampleBilinearWrapped(const FVector2d& UV) const
{
	if (!IsValid())
	{
		return FLinearColor::Black;
	}
	// Texel values sit at texel centres, so shift by half a texel before splitting into cell and fraction.
	const double TexelX = (UV.X - FMath::Floor(UV.X)) * Width - 0.5;
	const double TexelY = (UV.Y - FMath::Floor(UV.Y)) * Height - 0.5;
	const int32 X0 = FMath::FloorToInt32(TexelX);
	const int32 Y0 = FMath::FloorToInt32(TexelY);
	const float FracX = static_cast<float>(TexelX - X0);
	const float FracY = static_cast<float>(TexelY - Y0);
	const FLinearColor C00 = GetPixelWrapped(X0, Y0);
	const FLinearColor C10 = GetPixelWrapped(X0 + 1, Y0);
	const FLinearColor C01 = GetPixelWrapped(X0, Y0 + 1);
	const FLinearColor C11 = GetPixelWrapped(X0 + 1, Y0 + 1);
	return FMath::Lerp(FMath::Lerp(C00, C10, FracX), FMath::Lerp(C01, C11, FracX), FracY);
}

namespace PCGUtilsTextureImage
{
	bool ReadPCGTextureData(const UPCGData* Data, FPCGUtilsTextureImage& OutImage, FText& OutError)
	{
		OutImage = FPCGUtilsTextureImage();
		if (!Data)
		{
			OutError = LOCTEXT("NoData", "no data was supplied.");
			return false;
		}
		const UPCGTexture2DSingleBaseData* TextureData = Cast<const UPCGTexture2DSingleBaseData>(Data);
		if (!TextureData)
		{
			OutError = FText::Format(LOCTEXT("NotSingleTexture",
				"the data is {0}, which is not single 2D texture data. Only Texture 2D and Render Target data can be read on the CPU here (texture arrays and virtual textures cannot)."),
				FText::FromString(Data->GetClass()->GetName()));
			return false;
		}
		const FIntPoint Resolution = TextureData->GetResolution();
		if (Resolution.X <= 0 || Resolution.Y <= 0)
		{
			OutError = FText::Format(LOCTEXT("ZeroResolution",
				"the texture data has a resolution of {0} x {1}; it holds no texture (an unset or failed Get Texture Data)."),
				FText::AsNumber(Resolution.X), FText::AsNumber(Resolution.Y));
			return false;
		}
		if (!TextureData->IsReadbackComplete())
		{
			OutError = LOCTEXT("ReadbackPending",
				"the texture's CPU readback has not finished. PCG normally completes it before a node runs; this input bypassed that step.");
			return false;
		}
		if (!TextureData->IsValid())
		{
			const UTexture* Texture = TextureData->GetTexture();
			OutError = FText::Format(LOCTEXT("NoPixels",
				"the readback of texture '{0}' ({1} x {2}) finished without CPU pixels, so it cannot be sampled. LogPCG has the engine's reason (often an unsupported pixel format)."),
				FText::FromString(Texture ? Texture->GetName() : FString(TEXT("<render target>"))),
				FText::AsNumber(Resolution.X), FText::AsNumber(Resolution.Y));
			return false;
		}

		// ColorData is protected, so read each texel at its centre through the public sampler: with the data's
		// Point or Bilinear filter, a texel-centre sample is exactly that texel.
		OutImage.Width = Resolution.X;
		OutImage.Height = Resolution.Y;
		OutImage.Pixels.SetNumUninitialized(Resolution.X * Resolution.Y);
		for (int32 Y = 0; Y < Resolution.Y; ++Y)
		{
			for (int32 X = 0; X < Resolution.X; ++X)
			{
				FVector4 Color(0, 0, 0, 0);
				float Density = 0.0f;
				// The return value also reports a zero-density sample as "rejected"; the colour is still written.
				TextureData->SamplePointLocal(FVector2D((X + 0.5) / Resolution.X, (Y + 0.5) / Resolution.Y), Color, Density);
				OutImage.Pixels[Y * Resolution.X + X] = FLinearColor(Color);
			}
		}
		return true;
	}

	bool ReadTexture2D(UTexture2D* Texture, FPCGUtilsTextureImage& OutImage, FText& OutError)
	{
		check(IsInGameThread());
		OutImage = FPCGUtilsTextureImage();
		if (!Texture)
		{
			OutError = LOCTEXT("NoTexture", "no texture was supplied.");
			return false;
		}
		// AssetUtils::ReadTexture dereferences the platform data without a check (5.8), and a texture that was
		// created in code and never built has none: refuse it here rather than crash.
		if (!Texture->GetPlatformData())
		{
			OutError = FText::Format(LOCTEXT("NoPlatformData",
				"texture '{0}' has no platform data (it was created but never built), so it cannot be read."),
				FText::FromString(Texture->GetPathName()));
			return false;
		}
		UE::Geometry::TImageBuilder<FVector4f> Image;
		if (!UE::AssetUtils::ReadTexture(Texture, Image, false))
		{
			OutError = FText::Format(LOCTEXT("ReadFailed",
				"texture '{0}' could not be read on the CPU. In the editor its source data must exist; in a cooked game its Compression Settings must be VectorDisplacementmap (RGBA8) so uncompressed platform data is kept."),
				FText::FromString(Texture->GetPathName()));
			return false;
		}
		const UE::Geometry::FImageDimensions Dimensions = Image.GetDimensions();
		OutImage.Width = Dimensions.GetWidth();
		OutImage.Height = Dimensions.GetHeight();
		if (OutImage.Width <= 0 || OutImage.Height <= 0)
		{
			OutError = FText::Format(LOCTEXT("EmptyTexture", "texture '{0}' read back as {1} x {2} pixels."),
				FText::FromString(Texture->GetPathName()), FText::AsNumber(OutImage.Width), FText::AsNumber(OutImage.Height));
			OutImage = FPCGUtilsTextureImage();
			return false;
		}
		const int64 Count = Dimensions.Num();
		OutImage.Pixels.SetNumUninitialized(static_cast<int32>(Count));
		for (int64 Index = 0; Index < Count; ++Index)
		{
			const FVector4f& Pixel = Image.GetPixel(Index);
			OutImage.Pixels[static_cast<int32>(Index)] = FLinearColor(Pixel.X, Pixel.Y, Pixel.Z, Pixel.W);
		}
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
