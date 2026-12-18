#include <Core/Module/ModuleEntry.h>

// 재사용 viewport 모듈이다(Docs/Design/RocksStrata 37.11절 1). 셸에 등록할 확장이 없어 기본 모듈
// 객체다 — 레벨 viewport 패널은 LevelEditor가 등록한다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorViewport)
