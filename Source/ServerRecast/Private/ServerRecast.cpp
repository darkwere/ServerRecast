// Copyright 1998-2017 Epic Games, Inc. All Rights Reserved.

#include "ServerRecast.h"
#include "ServerRecastStyle.h"
#include "ServerRecastCommands.h"
#include "Misc/MessageDialog.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

// Nav Data
#include "ExportNavMesh.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationSystem.h"

// Editor
#include "Editor.h"
#include "Engine/World.h"
#include "LevelEditor.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

static const FName ServerRecastTabName("ServerRecast");

#define LOCTEXT_NAMESPACE "FServerRecastModule"

void FServerRecastModule::StartupModule()
{
	// This code will execute after your module is loaded into memory; the exact timing is specified in the .uplugin file per-module
	
	FServerRecastStyle::Initialize();
	FServerRecastStyle::ReloadTextures();

	FServerRecastCommands::Register();
	
	PluginCommands = MakeShareable(new FUICommandList);

	PluginCommands->MapAction(
		FServerRecastCommands::Get().PluginAction,
		FExecuteAction::CreateRaw(this, &FServerRecastModule::PluginButtonClicked),
		FCanExecuteAction());
		
	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	
	{
		TSharedPtr<FExtender> MenuExtender = MakeShareable(new FExtender());
		MenuExtender->AddMenuExtension("WindowLayout", EExtensionHook::After, PluginCommands, FMenuExtensionDelegate::CreateRaw(this, &FServerRecastModule::AddMenuExtension));

		LevelEditorModule.GetMenuExtensibilityManager()->AddExtender(MenuExtender);
	}
	
	{
		TSharedPtr<FExtender> ToolbarExtender = MakeShareable(new FExtender);
		ToolbarExtender->AddToolBarExtension("Settings", EExtensionHook::After, PluginCommands, FToolBarExtensionDelegate::CreateRaw(this, &FServerRecastModule::AddToolbarExtension));
		
		LevelEditorModule.GetToolBarExtensibilityManager()->AddExtender(ToolbarExtender);
	}
}

void FServerRecastModule::ShutdownModule()
{
	// This function may be called during shutdown to clean up your module.  For modules that support dynamic reloading,
	// we call this function before unloading the module.
	FServerRecastStyle::Shutdown();

	FServerRecastCommands::Unregister();
}

void FServerRecastModule::PluginButtonClicked()
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	UNavigationSystemV1* NavSys = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
	ARecastNavMesh* NavMesh = NavSys ? Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate)) : nullptr;
	const FRecastNavMeshGenerator* Generator = NavMesh ? static_cast<const FRecastNavMeshGenerator*>(NavMesh->GetGenerator()) : nullptr;
	if (Generator == nullptr)
	{
		FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("NoNavMesh",
			"The level has no RecastNavMesh to export.\n\nPlace a Nav Mesh Bounds Volume around the playable area, wait for the navigation to build and try again."));
		return;
	}

	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ServerRecast"));
	const FString DemoBinDir = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("recastnavigation/RecastDemo/Bin"));
	const FString MeshesDir = DemoBinDir / TEXT("Meshes");
	const FString DemoExe = DemoBinDir / TEXT("RecastDemo.exe");
	const FString MapName = World->GetMapName();

	IFileManager::Get().MakeDirectory(*MeshesDir, true);

	FString Error;
	if (!FExportNavMesh::ExportNavigationData(*Generator, MeshesDir / MapName, Error))
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("ExportFailed", "ServerRecast could not export the navigation data.\n\n{0}"), FText::FromString(Error)));
		return;
	}

	if (!FPaths::FileExists(DemoExe))
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("NoRecastDemo",
			"Exported {0}.obj and {0}.gset to\n{1}\n\nRecastDemo.exe was not found there. Build RecastDemo as described in the ServerRecast README."),
			FText::FromString(MapName), FText::FromString(MeshesDir)));
		return;
	}

	// RecastDemo looks for its Meshes folder in its working folder
	FProcHandle Proc = FPlatformProcess::CreateProc(*DemoExe, TEXT(""), true, false, false, nullptr, 0, *DemoBinDir, nullptr);
	if (!Proc.IsValid())
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("LaunchFailed", "Exported {0}.gset, but RecastDemo could not be started:\n{1}"),
			FText::FromString(MapName), FText::FromString(DemoExe)));
		return;
	}
	FPlatformProcess::CloseProc(Proc);

	FNotificationInfo Info(FText::Format(LOCTEXT("Exported", "Exported {0}. In RecastDemo choose {0}.gset as Input Mesh to build with the UE navmesh settings."),
		FText::FromString(MapName)));
	Info.ExpireDuration = 8.f;
	FSlateNotificationManager::Get().AddNotification(Info);
}


void FServerRecastModule::AddMenuExtension(FMenuBuilder& Builder)
{
	Builder.AddMenuEntry(FServerRecastCommands::Get().PluginAction);
}

void FServerRecastModule::AddToolbarExtension(FToolBarBuilder& Builder)
{
	Builder.AddToolBarButton(FServerRecastCommands::Get().PluginAction);
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FServerRecastModule, ServerRecast)