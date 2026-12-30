#include <Core/Module/ModuleEntry.h>

// VdbCodec 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 등록할 것이 없다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, VdbCodec)
