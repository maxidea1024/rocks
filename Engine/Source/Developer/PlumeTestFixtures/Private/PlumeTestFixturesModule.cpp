#include <Core/Module/ModuleEntry.h>

// PlumeTestFixtures 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시험이 자기 등록표를
// 만들어 쓴다(공용 allocator만 이 모듈에 있다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, PlumeTestFixtures)
