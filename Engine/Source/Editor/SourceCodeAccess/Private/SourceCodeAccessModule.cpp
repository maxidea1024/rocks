#include <Core/Module/ModuleEntry.h>

// SourceCodeAccess 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 편집기는 부를 때 찾고
// 띄운다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, SourceCodeAccess)
