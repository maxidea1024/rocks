#include <Core/Module/ModuleEntry.h>

// Tags 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다 — 사전은 Engine이
// 소유한다(Docs/Design/TagDictionary.ko.md 7절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Tags)
