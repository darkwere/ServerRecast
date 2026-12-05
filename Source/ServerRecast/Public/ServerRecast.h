// Copyright 1998-2017 Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class FUICommandList;


class FServerRecastModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	
	/** This function will be bound to Command. */
	void PluginButtonClicked();

	
private:

	/** Adds the ServerRecast button to the level editor toolbar and the Window menu. */
	void RegisterMenus();

private:
	TSharedPtr<FUICommandList> PluginCommands;
};