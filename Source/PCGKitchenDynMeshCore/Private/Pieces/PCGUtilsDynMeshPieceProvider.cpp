// Copyright Max Harris

#include "Pieces/PCGUtilsDynMeshPieceProvider.h"

#include "Misc/ScopeRWLock.h"

namespace PCGUtilsDynMeshPieceProviders
{
	namespace
	{
		FRWLock& GetLock()
		{
			static FRWLock Lock;
			return Lock;
		}

		TArray<const IPCGUtilsDynMeshPieceProvider*>& GetProviders()
		{
			static TArray<const IPCGUtilsDynMeshPieceProvider*> Providers;
			return Providers;
		}
	}

	void Register(const IPCGUtilsDynMeshPieceProvider* Provider)
	{
		if (Provider)
		{
			FWriteScopeLock Scope(GetLock());
			GetProviders().AddUnique(Provider);
		}
	}

	void Unregister(const IPCGUtilsDynMeshPieceProvider* Provider)
	{
		FWriteScopeLock Scope(GetLock());
		GetProviders().Remove(Provider);
	}

	const IPCGUtilsDynMeshPieceProvider* FindForData(const UPCGData* Data)
	{
		if (!Data) { return nullptr; }
		FReadScopeLock Scope(GetLock());
		for (const IPCGUtilsDynMeshPieceProvider* Provider : GetProviders())
		{
			if (Provider->HandlesData(Data)) { return Provider; }
		}
		return nullptr;
	}

	const IPCGUtilsDynMeshPieceProvider* FindForSelector(const UPCGData* Data)
	{
		if (!Data) { return nullptr; }
		FReadScopeLock Scope(GetLock());
		for (const IPCGUtilsDynMeshPieceProvider* Provider : GetProviders())
		{
			if (Provider->IsPieceSelector(Data)) { return Provider; }
		}
		return nullptr;
	}

	bool AddDataTypes(FPCGDataTypeIdentifier& InOutTypes)
	{
		FReadScopeLock Scope(GetLock());
		for (const IPCGUtilsDynMeshPieceProvider* Provider : GetProviders())
		{
			InOutTypes |= Provider->GetDataTypes();
		}
		return !GetProviders().IsEmpty();
	}

	bool AddPieceSelectorTypes(FPCGDataTypeIdentifier& InOutTypes)
	{
		FReadScopeLock Scope(GetLock());
		for (const IPCGUtilsDynMeshPieceProvider* Provider : GetProviders())
		{
			InOutTypes |= Provider->GetPieceSelectorTypes();
		}
		return !GetProviders().IsEmpty();
	}
}
