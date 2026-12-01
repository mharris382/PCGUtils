// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Factories/PCGUtilsDynMeshVertexValueFactory.h"
#include "HAL/CriticalSection.h"

#include "PCGUtilsDynMeshVertexValueTestSource.generated.h"

/**
 * Test only: a vertex value source answering with a function of the vertex position, recording every vertex it was
 * asked about. Lets the PCGUtilsDynMesh tests drive the per-vertex modifier without the PCGUtilsPainter module (which
 * this module must not depend on). Never made by a node.
 */
UCLASS(Hidden, NotBlueprintType)
class UPCGUtilsDynMeshVertexValueTestSourceData : public UPCGUtilsDynMeshVertexValueFactoryData
{
	GENERATED_BODY()

public:
	/** Value at a vertex position. Unset: 1 everywhere. */
	TFunction<float(const FVector3d& Position)> ValueAt;
	/** Report no value (as a Painter colour result without the channel does) for every vertex. */
	bool bNoValue = false;

	/** Every vertex ID passed to Evaluate, across all evaluators made from this data. */
	TSharedRef<TArray<int32>> EvaluatedVertexIDs = MakeShared<TArray<int32>>();
	TSharedRef<int32> PrepareCount = MakeShared<int32>(0);
	TSharedRef<FCriticalSection> Lock = MakeShared<FCriticalSection>();

	virtual TSharedPtr<IPCGUtilsDynMeshVertexValueEvaluator> CreateVertexValueEvaluator(FPCGContext*) const override
	{
		class FTestEvaluator final : public IPCGUtilsDynMeshVertexValueEvaluator
		{
		public:
			explicit FTestEvaluator(const UPCGUtilsDynMeshVertexValueTestSourceData& InSource) : Source(InSource) {}

			virtual bool Prepare(const FPCGUtilsDynMeshVertexValueContext& InContext) override
			{
				Mesh = InContext.Mesh;
				FScopeLock ScopeLock(&Source.Lock.Get());
				++Source.PrepareCount.Get();
				return Mesh != nullptr;
			}

			virtual void Evaluate(TConstArrayView<int32> VertexIDs, EPCGUtilsDynMeshVertexValueChannel,
				TArrayView<float> OutValues, TArrayView<bool> OutHasValue) const override
			{
				{
					FScopeLock ScopeLock(&Source.Lock.Get());
					Source.EvaluatedVertexIDs->Append(VertexIDs.GetData(), VertexIDs.Num());
				}
				for (int32 Index = 0; Index < VertexIDs.Num(); ++Index)
				{
					OutHasValue[Index] = !Source.bNoValue;
					OutValues[Index] = Source.ValueAt ? Source.ValueAt(Mesh->GetVertex(VertexIDs[Index])) : 1.0f;
				}
			}

		private:
			const UPCGUtilsDynMeshVertexValueTestSourceData& Source;
			const UE::Geometry::FDynamicMesh3* Mesh = nullptr;
		};
		return MakeShared<FTestEvaluator>(*this);
	}
};
