#include <Core/Module/ModuleEntry.h>

// ScriptStreaming 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). bridge는 ScriptSession
// 소유자가 만든다(Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.3절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ScriptStreaming)
