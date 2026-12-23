#include <Core/Module/ModuleEntry.h>

// Entry point of the FoundationTemplateServerLaunch module (ROCKS_IMPLEMENT_MODULE,
// Docs/Design/ModuleLoader section 3.2). Every C++ module implements one, the executable module
// too.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, FoundationTemplateServerLaunch)
