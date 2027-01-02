#pragma once

#include <Core/Module/ModuleImplementation.h>

namespace rocks::editor {

class MeshToolRegistry;

// MeshModelingTools 모듈의 공개 이음이다(Docs/Design/MeshModeling 2.2절). 도구를 더하는 모듈과
// 도구를 보이는 창이 로더의 Find로 얻는다. 셸 UI 스레드 전용이다.
//
// 사용 예:
//   auto* tools =
//       context.Loader().Find<MeshModelingToolsModuleApi>(MeshModelingToolsModuleApi::ModuleName);
//   auto token = tools->Tools().Register({...});
class MeshModelingToolsModuleApi : public ModuleImplementation {
public:
    static constexpr const char* ModuleName = "MeshModelingTools";

    // 모든 창이 나눠 쓰는 도구 목록이다. 이 모듈이 내려갈 때까지 산다.
    virtual MeshToolRegistry& Tools() noexcept = 0;
};

} // namespace rocks::editor
