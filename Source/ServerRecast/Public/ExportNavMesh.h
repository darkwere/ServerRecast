// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "NavMesh/RecastNavMeshGenerator.h"

struct FServerRecastGeometryCache
{

	struct FHeader
	{
		FNavigationRelevantData::FCollisionDataHeader Validation;

		int32 NumVerts;
		int32 NumFaces;
		struct FWalkableSlopeOverride SlopeOverride;

		static uint32 StaticMagicNumber;
	};

	FHeader Header;

	/** recast coords of vertices (size: NumVerts * 3) */
	float* Verts;

	/** vert indices for triangles (size: NumFaces * 3) */
	int32* Indices;

	FServerRecastGeometryCache() {}
	FServerRecastGeometryCache(const uint8* Memory);
};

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
	/** Writes <BasePath>.obj and <BasePath>.gset for the navmesh built by Generator. */
	static bool ExportNavigationData(const FRecastNavMeshGenerator& Generator, const FString& BasePath, FString& OutError);

	/** UE world position (cm) to export space (m). */
	static FVector UnrealToExport(const FVector& UnrealPoint);

	/** Recast space position (cm), as stored in the navigation collision cache, to export space (m). */
	static FVector RecastToExport(const float* RecastPoint);

	static void GrowConvexHull(const float ExpandBy, const TArray<FVector>& Verts, TArray<FVector>& OutResult);
};
