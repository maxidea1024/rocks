#include <Core/Module/ModuleEntry.h>

// 모듈 진입점이다. 모듈 수명 객체가 따로 필요 없는 모듈이다(Docs/Design/ModuleLoader 3.5절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, AnimationBudget)
