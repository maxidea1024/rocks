#include <Core/Module/ModuleEntry.h>

// PlatformWindowTestFixtures 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이
// 없다(시험이 드롭 대상 왕복 함수를 직접 부른다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, PlatformWindowTestFixtures)
