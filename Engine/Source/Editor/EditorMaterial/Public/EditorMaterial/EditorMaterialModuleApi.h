#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Module/ModuleImplementation.h>
#include <Core/Result.h>

namespace rocks::editor {

struct AssetEditorArgs;
class MaterialBakery;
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

    // args의 창이 머티리얼을 그림으로 굽는 것이다. 창마다 따로 만들고 창이 재료를 놓기 전에
    // Stop을 부른다. 오류: 이 실행은 셰이더를 컴파일하거나 그릴 수 없음 Unsupported, 노드 목록을
    // 만들지 못함, 할당 실패.
    virtual Result<SharedPtr<MaterialBakery>> MakeBakery(const AssetEditorArgs& args) noexcept = 0;
};

} // namespace rocks::editor
