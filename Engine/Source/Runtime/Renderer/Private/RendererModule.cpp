#include <Core/Module/ModuleEntry.h>

// Renderer 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). RS0a2a는 시작할 일이 없다(RS0a2b가
// 공유 상수 slot 등록을 더한다 — Renderer 22.8절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Renderer)
