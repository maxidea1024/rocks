#include <Core/Module/ModuleEntry.h>

// DesktopDialogs 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다(대화상자는
// 부를 때 연다 — Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD55).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, DesktopDialogs)
