#pragma once

#include <Core/Module/ModuleImplementation.h>

namespace rocks::editor {

class MaterialParameterEditor;

// EditorMaterial 모듈의 공개 이음이다(Docs/Design/MeshEditor 17.12절 MX9h3 5). 다른 Editor 모듈이
// 로더의 Find로 얻는다. UI 스레드 전용이다.
//
// 사용 예(이 모듈보다 뒤에 싣는 모듈의 Startup):
//   auto* materials =
//       context.Loader().Find<EditorMaterialModuleApi>(EditorMaterialModuleApi::ModuleName);
class EditorMaterialModuleApi : public ModuleImplementation {
public:
    static constexpr const char* ModuleName = "EditorMaterial";

    // 머티리얼의 파라미터를 화면 없이 고치는 것이다. 모듈이 내려갈 때까지 산다.
    virtual MaterialParameterEditor& ParameterEditor() noexcept = 0;
};

} // namespace rocks::editor
