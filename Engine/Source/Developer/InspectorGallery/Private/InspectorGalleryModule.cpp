#include <Core/Module/ModuleEntry.h>

// InspectorGallery 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다(갤러리
// 장면이 타입을 자기 registry에 등록한다 — Docs/Design/RocksStrata 29장 ST6e2).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, InspectorGallery)
