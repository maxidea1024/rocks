#include <Core/Module/ModuleEntry.h>

// UiConversationSample 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 모듈이 시작될 때 기본
// 구현이 리플렉션 타입(대본 에셋·ViewModel·화면·엔트리)을 등록한다(Docs/Design/UiToolkit/
// 53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.5절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, UiConversationSample)
