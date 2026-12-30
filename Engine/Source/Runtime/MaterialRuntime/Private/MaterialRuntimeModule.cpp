#include <Core/Module/ModuleEntry.h>

// MaterialRuntime 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 리플렉션 타입이 없고 시작할
// 일이 없다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, MaterialRuntime)
