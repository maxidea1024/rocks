#pragma once

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorMesh/MeshEditorExtension.h>

namespace rocks::editor {

class MeshEditorHost;

// 스킨 메시 편집기의 확장 등록이다(MeshEditorModuleApi::RegisterSkeletalExtension).
struct MeshEditorExtensionDesc {
    // 진단과 중복 확인에 쓰는 이름이다(등록부가 복사한다).
    StringView name{};
    // 창이 열릴 때마다 확장 하나를 만든다. 오류면 창이 확장 없이 열리고 Warning을 남긴다.
    Delegate<Result<UniquePtr<MeshEditorExtension>>(Allocator&, MeshEditorHost&)> make{};
    // 등록하는 모듈의 코드 lease다.
    ModuleLease lease{};
};

} // namespace rocks::editor
