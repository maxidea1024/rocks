#include <Core/Module/ModuleEntry.h>

// ScriptPrefab 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다 — bridge는
// ScriptSession 소유자가 만든다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.21절 b3-D1).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ScriptPrefab)
