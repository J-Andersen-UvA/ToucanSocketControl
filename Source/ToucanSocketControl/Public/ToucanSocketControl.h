#pragma once

#include "Modules/ModuleManager.h"

class FToucanSocketControlModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
