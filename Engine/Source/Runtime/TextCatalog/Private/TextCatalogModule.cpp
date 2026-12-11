#include <Core/Module/ModuleEntry.h>

// TextCatalog 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다 — 읽기는
// 부르는 쪽(TextService — Docs/Design/Localization 8.1절)이 한다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, TextCatalog)
