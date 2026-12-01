#include <Core/Module/ModuleEntry.h>

// ContentHashing 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다(커널 자가
// 시험은 첫 사용 때 한다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ContentHashing)
