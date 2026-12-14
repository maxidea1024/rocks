#include <Core/Module/ModuleEntry.h>

// ScriptAudio 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다 — bridge는
// ScriptSession 소유자가 만든다(Docs/Design/ScriptRuntime/26-EI5f.ko.md 30.1절 f-D6).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ScriptAudio)
