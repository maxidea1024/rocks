#include <Core/Module/ModuleEntry.h>

// UiInventorySample 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 모듈이 시작될 때 기본 구현이
// 리플렉션 타입(견본 ViewModel·화면·엔트리)을 등록한다. 에셋 명령은 이 모듈을 프로젝트가 켠
// 플러그인의 Runtime 모듈로 시작한다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.5절 6항 b).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, UiInventorySample)
