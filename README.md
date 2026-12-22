# ServerRecast

Unreal Engine editor plugin for navmesh export.

## Versions

| Unreal Engine | Branch or tag |
| --- | --- |
| 5.9 | `master`, tag `UE5.9` |
| 5.8 | tag `UE5.8` |
| 4.27 | tag `UE4.27` |
| 4.21 | tag `UE4.21` |
| 4.18 | tag `UE4.18` |

This README is for Unreal Engine 5.9. Tested with UE 5.9.0 and Visual Studio 2026 (MSVC 14.50).
For another engine version clone its tag, for example `git clone --branch UE4.27 https://github.com/darkwere/ServerRecast.git`,
and follow the README in it.

The plugin exports the navigation geometry of the open level together with the level's navmesh settings,
and opens RecastDemo from the recastnavigation submodule. RecastDemo builds the navmesh with the same settings
as Unreal Engine and saves it to a file that Detour can load, for example on a game server.
RecastDemo is used as is: recastnavigation needs no changes.

## Installation

You need git and Visual Studio 2026 or 2022 with the Desktop development with C++ workload.
Unreal Engine 5.9 needs version 17.14 or newer of Visual Studio 2022.

1. Clone the plugin into your project's Plugins folder:

       git clone https://github.com/darkwere/ServerRecast.git "<Your project folder>\Plugins\ServerRecast"

   Or put a downloaded ServerRecast folder into `<Your project folder>\Plugins`.
2. Run `Setup.bat` in the ServerRecast folder (double-click it or run it at the command prompt).
   It gets recastnavigation, downloads premake and SDL2, and builds RecastDemo: see [Setup script](#setup-script).
   To do the same by hand, see [Building RecastDemo](#building-recastdemo).
3. Open the project in Unreal Engine 5.9. For a C++ project the editor offers to build the plugin, or build the project's Editor target in Visual Studio.
   For a Blueprint-only project, build the plugin with the setup script, with the editor closed:

       Setup.bat -Project "<Your project folder>\<Your project>.uproject"

## Usage

1. Open the level in Unreal Engine.
2. Put Navmesh Bounds Volume into the level.
3. Resize Navmesh Bounds Volume to fill all the necessary space in the level. You can check it by pressing 'P' key.
4. If needed, change the navmesh settings in the level's RecastNavMesh actor or in Project Settings > Navigation Mesh.
   In Unreal Engine 5, cell size, cell height and max step height are set per navmesh resolution (NavMesh Resolution Params):
   the plugin exports the Default resolution.
5. Press ServerRecast button in the level editor toolbar, next to the Play buttons, or choose Window > ServerRecast
   (they appear there if you install the plugin successfully).
   The plugin writes two files to `recastnavigation\RecastDemo\Bin\Meshes`:
   - `<YOUR_LEVEL_NAME>.obj` - the geometry;
   - `<YOUR_LEVEL_NAME>.gset` - the geometry set: the .obj file, the navmesh settings, the navmesh bounds and the obstacles.
6. RecastDemo program will show up.
7. Select the type of sample (Solo Mesh or Tile Mesh).
8. Select input mesh `<YOUR_LEVEL_NAME>.gset`.
   Select the .gset, not the .obj: with the .obj RecastDemo uses its own default settings.
   The settings panel now shows the level's settings in meters, for example Cell Size 0.19, Height 1.44, Radius 0.35.
   Leave the sliders as they are, unless you want different settings.
9. Press Build button.
10. Press Save after Build is finished.
11. `solo_navmesh.bin` or `all_tiles_navmesh.bin` (depends on selected sample) in `recastnavigation\RecastDemo\Bin` is your Navmesh file, now you can use it.

## What is exported

- Navigation geometry from the level's navigation octree inside the navmesh bounds: static meshes, instanced static meshes
  (each instance with its own transform) and BSP geometry.
- Obstacles: navigation area modifiers whose area class is NavArea_Null (or derived from it) and whose shape is convex,
  for example Nav Modifier Volumes. They become RecastDemo convex volumes with up to 12 points.
  Other area classes, other shapes and Nav Link Proxies are not exported. The Output Log shows a warning with the number of skipped modifiers.
- Navmesh settings of the level's RecastNavMesh: cell size, cell height and max step height of the Default resolution,
  agent height, radius and max slope, min region area, merge region size, max simplification error, max verts per poly,
  detail sampling, region partitioning (Watershed or Monotone; Chunky is exported as Monotone) and tile size.
  The values are written so that RecastDemo rounds them to the same voxel counts as Unreal Engine.
  For example, Max Climb is 0.401 m for a max step height of 35 cm: both give 4 voxels of 10 cm.

The end of the .obj file also lists the settings in Unreal Engine units (`rd_` lines) for reference. RecastDemo does not read them.

## Unreal Engine 5 levels

The plugin exports what the editor has in its navigation octree. After the export it shows a notification, and writes
to the Output Log, when something is not exported the way Unreal Engine builds it:

- World Partition: only the regions loaded in the editor are exported. Load all the regions the navmesh needs first.
- Lazy geometry gathering: objects that gather their navigation geometry lazily, for example a Landscape, are not exported.
  Set the Landscape's Navigation Geometry Gathering Mode, or Project Settings > Navigation System > Data Gathering Mode, to Instant.
- Navmesh resolutions: RecastDemo builds every tile with the cell size of the Default resolution,
  also where navigation modifiers ask Unreal Engine for a Low or High resolution.

Unreal Engine 5 uses double precision coordinates, RecastDemo and Detour use float. Far from the world origin
(tens of kilometers) the navmesh loses precision.

## Coordinates

The .obj, the .gset and the saved navmesh use the same space, in meters:

    x = UE.Y / 100,  y = UE.Z / 100 (up),  z = UE.X / 100

Convert positions the same way when you query the navmesh with Detour.

Like the Unreal Engine navmesh, the result can have small separate areas, for example on top of boxes
or inside closed meshes that are taller than the agent: Recast cannot tell the inside of a mesh from the outside.

## Setup script

`Setup.bat` runs `Setup.ps1` with Windows PowerShell. In PowerShell you can also run `.\Setup.ps1` with the same options
(if the execution policy blocks the script, use `Setup.bat`). The script:

1. Gets recastnavigation: `git submodule update --init --remote`, or `git clone` when the plugin folder is not a git clone.
2. Downloads premake 5.0.0-beta8 and the SDL2 2.32.10 development package for Visual C++ from GitHub,
   checks their SHA-256 and puts them into `recastnavigation\RecastDemo` as [Building RecastDemo](#building-recastdemo) describes.
3. Generates the solution with premake for the newest Visual Studio, 2026 or 2022, and builds RecastDemo Release x64.

Steps that are already done are skipped, so the script can be run again. recastnavigation itself is not changed.

Options:

- `-Project "<Your project folder>\<Your project>.uproject"`: also builds the plugin for the project with Unreal Engine 5.9
  (the project's own editor target for a C++ project, UnrealEditor for a Blueprint-only project).
  The plugin must be in the project's Plugins folder. The engine is found from the project's engine association;
  `-EngineDir "<Unreal Engine folder>"` chooses it.
- `-VisualStudio 2022` or `-VisualStudio 2026`: uses this Visual Studio version instead of the newest one.
- `-RunTests`: runs the recastnavigation tests after the build.

## Building RecastDemo

These are the steps the setup script runs, for building RecastDemo by hand.
For Windows and Visual Studio 2026 or 2022. The steps follow `recastnavigation\Docs\_2_BuildingAndIntegrating.md` and the recastnavigation GitHub Actions build.

1. Download premake 5.0.0-beta8 (`premake-5.0.0-beta8-windows.zip`) from https://github.com/premake/premake-core/releases
   and put `premake5.exe` into `recastnavigation\RecastDemo` folder.
   Use beta8, as recastnavigation does: with premake 5.0.0 the post-build step fails with MSB3073 (`{COPY}` is not translated).
2. Download the SDL2 development package for Visual C++, `SDL2-devel-2.32.10-VC.zip`, from https://github.com/libsdl-org/SDL/releases
   (not the source code zip). Extract it into `recastnavigation\RecastDemo\Contrib` folder and rename `SDL2-2.32.10` folder to `SDL`,
   so that `recastnavigation\RecastDemo\Contrib\SDL\lib\x64` exists.
3. Run `premake5.exe vs2026` at the command prompt in `recastnavigation\RecastDemo` folder
   (for Visual Studio 2022 run `premake5.exe vs2022`).
4. Open `recastnavigation.slnx` at `recastnavigation\RecastDemo\Build\vs2026` folder with Visual Studio 2026
   (for Visual Studio 2022 open `recastnavigation.sln` at `Build\vs2022`), select Release and x64, and build solution.
5. Check `RecastDemo.exe` at `recastnavigation\RecastDemo\Bin` folder, run and test it with built-in meshes.

To update recastnavigation to its latest version, run `git submodule update --remote`, then run `Setup.bat` again
(or run premake again and rebuild RecastDemo).
