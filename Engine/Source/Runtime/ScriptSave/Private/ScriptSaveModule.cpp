#include <Core/Module/ModuleEntry.h>

// ScriptSave 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). bridge는 ScriptSession 소유자가
// 만든다(Docs/Design/SaveGame.ko.md 8.3절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ScriptSave)
