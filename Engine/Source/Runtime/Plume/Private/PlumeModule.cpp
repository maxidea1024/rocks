#include <Core/Module/ModuleEntry.h>

// Plume 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다(타입 등록표의 내장
// 타입은 상수 표다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Plume)
