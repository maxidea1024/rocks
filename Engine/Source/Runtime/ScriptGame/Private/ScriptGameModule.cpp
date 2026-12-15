#include <Core/Module/ModuleEntry.h>

// ScriptGame 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 프로그램 읽기(ScriptProgram)와
// session 소유 Engine Subsystem(EI6e3)은 호스트가 Engine 설정에 넣어 쓴다
// (Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D1).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ScriptGame)
