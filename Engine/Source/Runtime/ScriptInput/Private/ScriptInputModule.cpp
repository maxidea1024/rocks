#include <Core/Module/ModuleEntry.h>

// ScriptInput 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다 — bridge는
// ScriptSession 소유자가 만든다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.5절 c2-D5).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ScriptInput)
