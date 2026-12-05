// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "NavMesh/RecastNavMeshGenerator.h"

// UE 5 exports the engine's reader of the navigation collision cache (vertices are FVector::FReal)
using FServerRecastGeometryCache = FRecastGeometryCache;

/**
 * Exports the navigation geometry of a level for RecastDemo:
 *  - <BasePath>.obj  - the geometry,
 *  - <BasePath>.gset - RecastDemo's geometry set: the .obj, UE's build settings, the navmesh bounds
 *                      and the obstacle volumes. RecastDemo applies these settings when the .gset is
 *                      chosen as the input mesh.
 *
 * Export space, used for the .obj, the .gset and the resulting navmesh:
 * x = UE.Y, y = UE.Z (up), z = UE.X, in meters.
 */
class SERVERRECAST_API FExportNavMesh
{
public:
	/**
	 * Writes <BasePath>.obj and <BasePath>.gset for the navmesh built by Generator.
	 * OutWarnings lists what could not be exported as UE builds it, one line each (also written to the log).
	 */
	static bool ExportNavigationData(const FRecastNavMeshGenerator& Generator, const FString& BasePath, FString& OutError, FString& OutWarnings);

	/** UE world position (cm) to export space (m). */
	static FVector UnrealToExport(const FVector& UnrealPoint);

	/** Recast space position (cm), as stored in the navigation collision cache, to export space (m). */
	static FVector RecastToExport(const FVector::FReal* RecastPoint);

	static void GrowConvexHull(const float ExpandBy, const TArray<FVector>& Verts, TArray<FVector>& OutResult);
};
