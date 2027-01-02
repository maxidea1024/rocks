#pragma once

#include <Core/Module/ModuleImplementation.h>
#include <Core/Result.h>
#include <EditorMesh/MeshEditorExtensionDesc.h>
#include <EditorMesh/MeshEditorExtensionToken.h>

namespace rocks::editor {

// EditorMesh 모듈의 공개 이음이다(Docs/Design/MeshModeling 4.1절). 메시 편집기에 기능을 더하는
// 모듈이 로더의 Find로 얻는다. 셸 UI 스레드 전용이다.
//
// 사용 예(EditorMesh보다 뒤에 싣는 모듈의 Startup):
//   auto* meshes = context.Loader().Find<MeshEditorModuleApi>(MeshEditorModuleApi::ModuleName);
//   auto token = meshes->RegisterSkeletalExtension({.name = "MeshModeling",
//                                                   .make = ...,
//                                                   .lease = context.Lease()});
//   if (!token) { return Result<void>::Failure(token.Error()); }
//   extension_ = Move(token.Value());   // Shutdown: extension_.Reset();
class MeshEditorModuleApi : public ModuleImplementation {
public:
    static constexpr const char* ModuleName = "EditorMesh";

    // 스킨 메시 편집기에 확장을 더한다. 그 뒤에 여는 창부터 붙는다. 오류: 빈 이름이나 make
    // InvalidArgument, 같은 이름 AlreadyExists, 할당 실패.
    virtual Result<MeshEditorExtensionToken>
    RegisterSkeletalExtension(MeshEditorExtensionDesc&& desc) noexcept = 0;
};

} // namespace rocks::editor
