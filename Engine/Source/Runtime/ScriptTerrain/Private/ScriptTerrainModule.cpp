#include <Core/Module/ModuleEntry.h>

// ScriptTerrain 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). bridge는 ScriptSession 소유자가
// 만든다(Docs/Design/Terrain 18.8절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ScriptTerrain)
