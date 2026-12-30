#include <Core/Module/ModuleEntry.h>

// Sandbox 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 이 소스는 Sandbox·SandboxSource가
// 함께 컴파일하므로(Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md STD217) 이름 자리에
// 빌드가 넣은 ROCKS_MODULE_NAME을 쓴다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ROCKS_MODULE_NAME)
