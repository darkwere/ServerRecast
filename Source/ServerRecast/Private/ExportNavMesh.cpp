// Fill out your copyright notice in the Description page of Project Settings.
#include "ExportNavMesh.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationSystem.h"
#include "NavigationOctree.h"
#include "NavAreas/NavArea_Null.h"
#include "AI/NavigationModifier.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Templates/UniquePtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogServerRecast, Log, All);

namespace
{
	/** RecastDemo's limit for the points of a convex volume (MAX_CONVEXVOL_PTS in InputGeom.h). */
	constexpr int32 DemoMaxConvexVolumePoints = 12;

	/** RecastDemo's SamplePartitionType values. */
	constexpr int32 DemoPartitionWatershed = 0;
	constexpr int32 DemoPartitionMonotone = 1;

	/** Recast's null area: a convex volume with it makes its contents not walkable. */
	constexpr int32 DemoNullArea = 0;

	struct FExportConvexVolume
	{
		TArray<FVector> Points;
		float MinY = 0.f;
		float MaxY = 0.f;
		int32 Area = DemoNullArea;
	};

	/** Distance kept from a rounding boundary, in voxels: more than float error and the 6 decimals of the .gset. */
	constexpr float DemoVoxelMargin = 0.01f;

	/**
	 * RecastDemo converts its settings from meters back to voxels, rounding up (agent height, radius)
	 * or down (max climb, edge length). Returns a value in meters that gives TargetVoxels there,
	 * at least DemoVoxelMargin away from the rounding boundary. UE's own value is kept when it already is.
	 * UE rounds the max climb up, so for example a 35 cm climb with 10 cm cells is 4 voxels in UE
	 * and is written as 0.401 m.
	 */
	float DemoValue(float UnrealValueCm, int32 TargetVoxels, float CellCm, bool bDemoRoundsUp)
	{
		const float Low = bDemoRoundsUp ? TargetVoxels - 1 + DemoVoxelMargin : TargetVoxels + DemoVoxelMargin;
		const float High = bDemoRoundsUp ? TargetVoxels - DemoVoxelMargin : TargetVoxels + 1 - DemoVoxelMargin;
		const float Voxels = FMath::Clamp(UnrealValueCm / CellCm, Low, High);
		return Voxels * CellCm / 100.f;
	}

	/** RecastDemo squares the region sizes and truncates them to get the region areas in voxels. */
	float DemoRegionSize(int32 AreaVoxels)
	{
		return AreaVoxels > 0 ? FMath::Sqrt(AreaVoxels + 0.5f) : 0.f;
	}

	int32 DemoPartition(int32 UnrealPartition)
	{
		// RecastDemo has no chunky monotone partitioning, plain monotone is the closest
		return UnrealPartition == RC_REGION_WATERSHED ? DemoPartitionWatershed : DemoPartitionMonotone;
	}

	void AppendGeometry(const FServerRecastGeometryCache& Cache, const FTransform* InstanceTransform, TArray<FVector>& Verts, TArray<int32>& Indices)
	{
		const int32 Base = Verts.Num();
		Verts.Reserve(Base + Cache.Header.NumVerts);
		for (int32 i = 0; i < Cache.Header.NumVerts; ++i)
		{
			const FVector::FReal* RecastVert = &Cache.Verts[i * 3];
			if (InstanceTransform)
			{
				// Instanced meshes cache local coordinates (in Recast axes), placed by each instance transform
				const FVector WorldPos = InstanceTransform->TransformPosition(Recast2UnrealPoint(RecastVert));
				Verts.Add(FExportNavMesh::UnrealToExport(WorldPos));
			}
			else
			{
				// Everything else caches world coordinates (in Recast axes)
				Verts.Add(FExportNavMesh::RecastToExport(RecastVert));
			}
		}

		// Export space is a mirror image of Recast space, so the triangles are reversed to keep them
		// facing up. A mirroring instance transform turns them over once more.
		const bool bReverse = !(InstanceTransform && InstanceTransform->GetDeterminant() < 0.f);
		Indices.Reserve(Indices.Num() + Cache.Header.NumFaces * 3);
		for (int32 Face = 0; Face < Cache.Header.NumFaces; ++Face)
		{
			const int32* Tri = &Cache.Indices[Face * 3];
			if (bReverse)
			{
				Indices.Add(Base + Tri[2]);
				Indices.Add(Base + Tri[1]);
				Indices.Add(Base + Tri[0]);
			}
			else
			{
				Indices.Add(Base + Tri[0]);
				Indices.Add(Base + Tri[1]);
				Indices.Add(Base + Tri[2]);
			}
		}
	}

	bool WriteObj(const FString& Path, const TArray<FVector>& Verts, const TArray<int32>& Indices, const FString& Footer)
	{
		TUniquePtr<FArchive> Ar(IFileManager::Get().CreateFileWriter(*Path));
		if (!Ar)
		{
			return false;
		}

		auto WriteLine = [&Ar](const FString& Line)
		{
			FTCHARToUTF8 Utf8(*Line);
			Ar->Serialize((void*)Utf8.Get(), Utf8.Length());
		};

		for (const FVector& V : Verts)
		{
			WriteLine(FString::Printf(TEXT("v %f %f %f\n"), V.X, V.Y, V.Z));
		}
		for (int32 i = 0; i + 2 < Indices.Num(); i += 3)
		{
			WriteLine(FString::Printf(TEXT("f %d %d %d\n"), Indices[i] + 1, Indices[i + 1] + 1, Indices[i + 2] + 1));
		}
		WriteLine(Footer);
		return Ar->Close();
	}

	/** The settings block of UE's own navigation export: UE units (cm) and Recast axes. */
	FString UnrealSettingsFooter(const FRecastBuildConfig& Config, const FBox& TotalBounds)
	{
		FString Footer = TEXT("\n# UE navmesh settings in UE units (cm, Recast axes), as written by UE's navigation export.\n");
		Footer += TEXT("# RecastDemo does not read them: choose the .gset file with the same name for these settings in RecastDemo units.\n");

		const FBox Box = Unreal2RecastBox(TotalBounds);
		Footer += FString::Printf(TEXT("rd_bbox %7.7f %7.7f %7.7f %7.7f %7.7f %7.7f\n"),
			Box.Min.X, Box.Min.Y, Box.Min.Z, Box.Max.X, Box.Max.Y, Box.Max.Z);
		Footer += FString::Printf(TEXT("# AgentHeight\nrd_agh %5.5f\n"), Config.AgentHeight);
		Footer += FString::Printf(TEXT("# AgentRadius\nrd_agr %5.5f\n"), Config.AgentRadius);
		Footer += FString::Printf(TEXT("# Cell Size\nrd_cs %5.5f\n"), Config.cs);
		Footer += FString::Printf(TEXT("# Cell Height\nrd_ch %5.5f\n"), Config.ch);
		Footer += FString::Printf(TEXT("# Agent max climb\nrd_amc %d\n"), (int32)Config.AgentMaxClimb);
		Footer += FString::Printf(TEXT("# Agent max slope\nrd_ams %5.5f\n"), Config.walkableSlopeAngle);
		Footer += FString::Printf(TEXT("# Region min size\nrd_rmis %d\n"), (uint32)FMath::Sqrt((float)Config.minRegionArea));
		Footer += FString::Printf(TEXT("# Region merge size\nrd_rmas %d\n"), (uint32)FMath::Sqrt((float)Config.mergeRegionArea));
		Footer += FString::Printf(TEXT("# Max edge len\nrd_mel %d\n"), Config.maxEdgeLen);
		Footer += FString::Printf(TEXT("# Perform Voxel Filtering\nrd_pvf %d\n"), Config.bPerformVoxelFiltering);
		Footer += FString::Printf(TEXT("# Generate Detailed Mesh\nrd_gdm %d\n"), Config.bGenerateDetailedMesh);
		Footer += FString::Printf(TEXT("# MaxPolysPerTile\nrd_mppt %d\n"), Config.MaxPolysPerTile);
		Footer += FString::Printf(TEXT("# maxVertsPerPoly\nrd_mvpp %d\n"), Config.maxVertsPerPoly);
		Footer += FString::Printf(TEXT("# Tile size\nrd_ts %d\n\n"), Config.tileSize);
		return Footer;
	}

	/** RecastDemo's geometry set: the mesh, the build settings in meters and the obstacle volumes. */
	FString MakeGeomSet(const FString& ObjPathForDemo, const FRecastBuildConfig& Config, const FBox& TotalBounds, const TArray<FExportConvexVolume>& Volumes)
	{
		const int32 HeightVoxels = FMath::CeilToInt(Config.AgentHeight / Config.ch);
		const float AgentHeight = DemoValue(Config.AgentHeight, HeightVoxels, Config.ch, true);
		const float AgentRadius = DemoValue(Config.AgentRadius, Config.walkableRadius, Config.cs, true);
		const float AgentMaxClimb = DemoValue(Config.AgentMaxClimb, Config.walkableClimb, Config.ch, false);
		const float EdgeMaxLen = DemoValue(Config.maxEdgeLen * Config.cs, Config.maxEdgeLen, Config.cs, false);

		const FVector A = FExportNavMesh::UnrealToExport(TotalBounds.Min);
		const FVector B = FExportNavMesh::UnrealToExport(TotalBounds.Max);
		const FVector BMin = A.ComponentMin(B);
		const FVector BMax = A.ComponentMax(B);

		FString Gset = TEXT("# ServerRecast export. In RecastDemo choose this file as Input Mesh to build with the UE navmesh settings.\n");
		Gset += FString::Printf(TEXT("f %s\n"), *ObjPathForDemo);

		// cellSize cellHeight agentHeight agentRadius agentMaxClimb agentMaxSlope regionMinSize regionMergeSize
		// edgeMaxLen edgeMaxError vertsPerPoly detailSampleDist detailSampleMaxError partitionType bmin bmax tileSize
		Gset += FString::Printf(TEXT("s %f %f %f %f %f %f %f %f %f %f %d %f %f %d %f %f %f %f %f %f %f\n"),
			Config.cs / 100.f,
			Config.ch / 100.f,
			AgentHeight,
			AgentRadius,
			AgentMaxClimb,
			Config.walkableSlopeAngle,
			DemoRegionSize(Config.minRegionArea),
			DemoRegionSize(Config.mergeRegionArea),
			EdgeMaxLen,
			Config.maxSimplificationError,
			Config.maxVertsPerPoly,
			Config.detailSampleDist / Config.cs,		// RecastDemo: in cells
			Config.detailSampleMaxError / Config.ch,	// RecastDemo: in cell heights
			DemoPartition(Config.TileCachePartitionType),
			BMin.X, BMin.Y, BMin.Z,
			BMax.X, BMax.Y, BMax.Z,
			(float)Config.tileSize);

		for (const FExportConvexVolume& Volume : Volumes)
		{
			Gset += FString::Printf(TEXT("v %d %d %f %f\n"), Volume.Points.Num(), Volume.Area, Volume.MinY, Volume.MaxY);
			for (const FVector& P : Volume.Points)
			{
				Gset += FString::Printf(TEXT("%f %f %f\n"), P.X, P.Y, P.Z);
			}
		}
		return Gset;
	}
}

FVector FExportNavMesh::UnrealToExport(const FVector& UnrealPoint)
{
	return FVector(UnrealPoint.Y, UnrealPoint.Z, UnrealPoint.X) / 100.f;
}

FVector FExportNavMesh::RecastToExport(const FVector::FReal* RecastPoint)
{
	return UnrealToExport(Recast2UnrealPoint(RecastPoint));
}

bool FExportNavMesh::ExportNavigationData(const FRecastNavMeshGenerator& Generator, const FString& BasePath, FString& OutError, FString& OutWarnings)
{
	const ARecastNavMesh* NavData = Generator.GetOwner();
	UWorld* World = NavData ? NavData->GetWorld() : nullptr;
	const UNavigationSystemV1* NavSys = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
	const FNavigationOctree* NavOctree = NavSys ? NavSys->GetNavOctree() : nullptr;
	if (NavOctree == nullptr)
	{
		OutError = TEXT("The navigation system of the level has no navigation octree.");
		return false;
	}

	const FBox TotalBounds = Generator.GetTotalBounds();
	if (!TotalBounds.IsValid)
	{
		OutError = TEXT("The level has no Nav Mesh Bounds Volume.");
		return false;
	}

	const double StartExportTime = FPlatformTime::Seconds();

	TArray<FVector> Verts;
	TArray<int32> Indices;
	TArray<FExportConvexVolume> Volumes;
	int32 SkippedAreas = 0;
	int32 LazyGeometryElements = 0;
	int32 ResolutionModifiers = 0;

	auto AddObstacleVolume = [&](const FConvexNavAreaData& Convex)
	{
		// RecastDemo marks volumes after shrinking the walkable area by the agent radius, as UE's export expects
		TArray<FVector> Grown;
		GrowConvexHull(NavData->AgentRadius, Convex.Points, Grown);
		if (Grown.Num() < 3 || Grown.Num() > DemoMaxConvexVolumePoints)
		{
			++SkippedAreas;
			return;
		}

		FExportConvexVolume& Volume = Volumes.AddDefaulted_GetRef();
		for (const FVector& Point : Grown)
		{
			Volume.Points.Add(UnrealToExport(Point));
		}
		Volume.MinY = (Convex.MinZ - Generator.GetConfig().ch) / 100.f;
		Volume.MaxY = (Convex.MaxZ + Generator.GetConfig().ch) / 100.f;
		Volume.Area = DemoNullArea;
	};

	NavOctree->FindElementsWithBoundsTest(TotalBounds, [&](const FNavigationOctreeElement& Element)
	{
		// Geometry gathered lazily (for example a Landscape) is not in the octree until a navmesh tile build asks for it
		if (Element.Data->IsPendingLazyGeometryGathering())
		{
			++LazyGeometryElements;
		}

		// Tiles touched by these modifiers are built with another cell size than the one the .gset holds
		const ENavigationDataResolution Resolution = Element.Data->Modifiers.GetNavMeshResolution();
		if (Resolution != ENavigationDataResolution::Invalid && Resolution != ENavigationDataResolution::Default)
		{
			++ResolutionModifiers;
		}

		const bool bExportGeometry = Element.Data->HasGeometry() && Element.ShouldUseGeometry(NavData->GetConfig());

		TArray<FTransform> InstanceTransforms;
		Element.Data->NavDataPerInstanceTransformDelegate.ExecuteIfBound(Element.Bounds.GetBox(), InstanceTransforms);

		if (bExportGeometry && Element.Data->CollisionData.Num())
		{
			const FServerRecastGeometryCache Cache(Element.Data->CollisionData.GetData());
			if (InstanceTransforms.Num() == 0)
			{
				AppendGeometry(Cache, nullptr, Verts, Indices);
			}
			for (const FTransform& InstanceTransform : InstanceTransforms)
			{
				AppendGeometry(Cache, &InstanceTransform, Verts, Indices);
			}
		}
		else
		{
			for (const FAreaNavModifier& AreaMod : Element.Data->Modifiers.GetAreas())
			{
				// RecastDemo has its own area types, so only obstacles (NavArea_Null) are exported
				const ENavigationShapeType::Type ShapeType = AreaMod.GetShapeType();
				const UClass* AreaClass = AreaMod.GetAreaClass();
				const bool bObstacle = AreaClass && AreaClass->IsChildOf(UNavArea_Null::StaticClass());
				if (!bObstacle || (ShapeType != ENavigationShapeType::Convex && ShapeType != ENavigationShapeType::InstancedConvex))
				{
					++SkippedAreas;
					continue;
				}

				FConvexNavAreaData Convex;
				if (ShapeType == ENavigationShapeType::Convex)
				{
					AreaMod.GetConvex(Convex);
					AddObstacleVolume(Convex);
				}
				else
				{
					for (const FTransform& InstanceTransform : InstanceTransforms)
					{
						AreaMod.GetPerInstanceConvex(InstanceTransform, Convex);
						AddObstacleVolume(Convex);
					}
				}
			}
		}
	});

	// Static navigable geometry of the levels (BSP): a triangle soup in UE world space
	for (int32 LevelIndex = 0; LevelIndex < World->GetNumLevels(); ++LevelIndex)
	{
		const ULevel* const Level = World->GetLevel(LevelIndex);
		const TArray<FVector>* LevelGeom = Level ? Level->GetStaticNavigableGeometry() : nullptr;
		if (LevelGeom == nullptr)
		{
			continue;
		}

		for (int32 i = 0; i + 2 < LevelGeom->Num(); i += 3)
		{
			// UE gives these triangles to Recast as (v2, v1, v0); export space is mirrored, so (v0, v1, v2) faces up
			const int32 Base = Verts.Num();
			Verts.Add(UnrealToExport((*LevelGeom)[i]));
			Verts.Add(UnrealToExport((*LevelGeom)[i + 1]));
			Verts.Add(UnrealToExport((*LevelGeom)[i + 2]));
			Indices.Add(Base);
			Indices.Add(Base + 1);
			Indices.Add(Base + 2);
		}
	}

	TArray<FString> Warnings;
	if (LazyGeometryElements > 0)
	{
		Warnings.Add(FString::Printf(TEXT("%d objects gather their navigation geometry lazily and were not exported. ")
			TEXT("Set Navigation Geometry Gathering Mode of the Landscape, or Project Settings > Navigation System > Data Gathering Mode, to Instant."),
			LazyGeometryElements));
	}
	if (ResolutionModifiers > 0)
	{
		Warnings.Add(FString::Printf(TEXT("%d navigation modifiers ask for a Low or High navmesh resolution. ")
			TEXT("RecastDemo builds every tile with the cell size of the Default resolution."), ResolutionModifiers));
	}
	if (World->IsPartitionedWorld())
	{
		Warnings.Add(TEXT("The level uses World Partition: only the regions loaded in the editor were exported."));
	}
	if (SkippedAreas > 0)
	{
		Warnings.Add(FString::Printf(TEXT("Skipped %d navigation area modifiers: only convex NavArea_Null obstacles with up to %d points are exported."),
			SkippedAreas, DemoMaxConvexVolumePoints));
	}
	for (const FString& Warning : Warnings)
	{
		UE_LOG(LogServerRecast, Warning, TEXT("%s"), *Warning);
	}
	OutWarnings = FString::Join(Warnings, TEXT("\n"));

	if (Indices.Num() == 0)
	{
		OutError = TEXT("No navigation geometry was found inside the Nav Mesh Bounds Volume.");
		if (!OutWarnings.IsEmpty())
		{
			OutError += TEXT("\n\n") + OutWarnings;
		}
		return false;
	}

	const FRecastBuildConfig& Config = Generator.GetConfig();
	const FString ObjPath = BasePath + TEXT(".obj");
	const FString GsetPath = BasePath + TEXT(".gset");

	if (!WriteObj(ObjPath, Verts, Indices, UnrealSettingsFooter(Config, TotalBounds)))
	{
		OutError = FString::Printf(TEXT("Could not write %s"), *ObjPath);
		return false;
	}

	// RecastDemo opens the .gset from its Meshes folder and resolves the mesh path from its working folder (Bin)
	const FString ObjPathForDemo = FPaths::GetCleanFilename(FPaths::GetPath(ObjPath)) / FPaths::GetCleanFilename(ObjPath);
	const FString Gset = MakeGeomSet(ObjPathForDemo, Config, TotalBounds, Volumes);
	if (!FFileHelper::SaveStringToFile(Gset, *GsetPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("Could not write %s"), *GsetPath);
		return false;
	}

	UE_LOG(LogServerRecast, Log, TEXT("Exported %d vertices, %d triangles and %d obstacle volumes to %s (.obj, .gset) in %.3f s"),
		Verts.Num(), Indices.Num() / 3, Volumes.Num(), *BasePath, FPlatformTime::Seconds() - StartExportTime);
	return true;
}

void FExportNavMesh::GrowConvexHull(const float ExpandBy, const TArray<FVector>& Verts, TArray<FVector>& OutResult)
{
	if (Verts.Num() < 3)
	{
		return;
	}

	struct FSimpleLine
	{
		FVector P1, P2;

		FSimpleLine() {}

		FSimpleLine(FVector Point1, FVector Point2)
			: P1(Point1), P2(Point2)
		{

		}
		static FVector Intersection(const FSimpleLine& Line1, const FSimpleLine& Line2)
		{
			const float A1 = Line1.P2.X - Line1.P1.X;
			const float B1 = Line2.P1.X - Line2.P2.X;
			const float C1 = Line2.P1.X - Line1.P1.X;

			const float A2 = Line1.P2.Y - Line1.P1.Y;
			const float B2 = Line2.P1.Y - Line2.P2.Y;
			const float C2 = Line2.P1.Y - Line1.P1.Y;

			const float Denominator = A2*B1 - A1*B2;
			if (Denominator != 0)
			{
				const float t = (B1*C2 - B2*C1) / Denominator;
				return Line1.P1 + t * (Line1.P2 - Line1.P1);
			}

			return FVector::ZeroVector;
		}
	};

	TArray<FVector> AllVerts(Verts);
	AllVerts.Add(Verts[0]);
	AllVerts.Add(Verts[1]);

	const int32 VertsCount = AllVerts.Num();
	const FQuat Rotation90(FVector(0, 0, 1), FMath::DegreesToRadians(90));

	float RotationAngle = MAX_FLT;
	for (int32 Index = 0; Index < VertsCount - 2; ++Index)
	{
		const FVector& V1 = AllVerts[Index + 0];
		const FVector& V2 = AllVerts[Index + 1];
		const FVector& V3 = AllVerts[Index + 2];

		const FVector V01 = (V1 - V2).GetSafeNormal();
		const FVector V12 = (V2 - V3).GetSafeNormal();
		const FVector NV1 = Rotation90.RotateVector(V01);
		const float d = FVector::DotProduct(NV1, V12);

		if (d < 0)
		{
			// CW
			RotationAngle = -90;
			break;
		}
		else if (d > 0)
		{
			//CCW
			RotationAngle = 90;
			break;
		}
	}

	// check if we detected CW or CCW direction
	if (RotationAngle >= BIG_NUMBER)
	{
		return;
	}

	const float ExpansionThreshold = 2 * ExpandBy;
	const float ExpansionThresholdSQ = ExpansionThreshold * ExpansionThreshold;
	const FQuat Rotation(FVector(0, 0, 1), FMath::DegreesToRadians(RotationAngle));
	FSimpleLine PreviousLine;
	OutResult.Reserve(Verts.Num());
	for (int32 Index = 0; Index < VertsCount - 2; ++Index)
	{
		const FVector& V1 = AllVerts[Index + 0];
		const FVector& V2 = AllVerts[Index + 1];
		const FVector& V3 = AllVerts[Index + 2];

		FSimpleLine Line1;
		if (Index > 0)
		{
			Line1 = PreviousLine;
		}
		else
		{
			const FVector V01 = (V1 - V2).GetSafeNormal();
			const FVector N1 = Rotation.RotateVector(V01).GetSafeNormal();
			const FVector MoveDir1 = N1 * ExpandBy;
			Line1 = FSimpleLine(V1 + MoveDir1, V2 + MoveDir1);
		}

		const FVector V12 = (V2 - V3).GetSafeNormal();
		const FVector N2 = Rotation.RotateVector(V12).GetSafeNormal();
		const FVector MoveDir2 = N2 * ExpandBy;
		const FSimpleLine Line2(V2 + MoveDir2, V3 + MoveDir2);

		const FVector NewPoint = FSimpleLine::Intersection(Line1, Line2);
		if (NewPoint == FVector::ZeroVector)
		{
			// both lines are parallel so just move our point by expansion distance
			OutResult.Add(V2 + MoveDir2);
		}
		else
		{
			const FVector VectorToNewPoint = NewPoint - V2;
			const float DistToNewVector = VectorToNewPoint.SizeSquared2D();
			if (DistToNewVector > ExpansionThresholdSQ)
			{
				//clamp our point to not move to far from original location
				const FVector HelpPos = V2 + VectorToNewPoint.GetSafeNormal2D() * ExpandBy * 1.4142;
				OutResult.Add(HelpPos);
			}
			else
			{
				OutResult.Add(NewPoint);
			}
		}

		PreviousLine = Line2;
	}
}
