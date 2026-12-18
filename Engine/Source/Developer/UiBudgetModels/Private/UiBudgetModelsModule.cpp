#include <Core/Module/ModuleEntry.h>

// UiBudgetModels 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 예산 장면이 타입을 자기
// registry에 등록한다(Docs/Design/UiToolkit 51.10절 UG6c 2항).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, UiBudgetModels)
