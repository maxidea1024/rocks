#pragma once

#include "../MeshSettingsServices.h"
#include "SkeletonState.h"
#include "SkeletonTreeTab.h"
#include "SkeletonViewOptions.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

struct SkinnedMeshShared;

namespace config {

class ConfigContext;

} // namespace config

} // namespace rocks

namespace rocks::editor {

class EditDocument;

// 스킨 메시 창의 스켈레톤 도구 묶음이다(Docs/Design/MeshEditor 17.3·17.4절): 상태, 보기 옵션,
// Skeleton Tree 탭. 창이 하나를 갖는다. UI 스레드 전용이다.
//
// 사용 예:
//   auto tools = UniquePtr<MeshSkeletonTools>::TryMake(allocator, allocator);
//   auto started = tools.Value()->Start({.document = document, .mesh = mesh, .shaper = shaper});
//   tools.Value()->ShowLod(loadedMesh, 0);   // 미리보기의 LOD가 바뀔 때마다
class MeshSkeletonTools final {
public:
    // document와 config, services는 Release까지 산다. config와 services가 없으면 보기 옵션을 고칠
    // 수 없다.
    struct StartArgs {
        EditDocument* document = nullptr;
        ObjectHandle mesh{};
        SharedPtr<ui::TextShaper> shaper{};
        config::ConfigContext* config = nullptr;
        MeshSettingsServices services{};
    };

    explicit MeshSkeletonTools(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ~MeshSkeletonTools() noexcept;

    MeshSkeletonTools(const MeshSkeletonTools&) = delete;
    MeshSkeletonTools& operator=(const MeshSkeletonTools&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 상태·탭의 오류.
    Result<void> Start(const StartArgs& args) noexcept;
    // 탭 내용, 상태 차례로 놓는다.
    void Release() noexcept;

    // 화면이 mesh의 LOD lod을 그린다. 그 LOD의 필요 본과 가중치 본을 상태에 넣는다. mesh의 이름은
    // 다른 pool의 것일 수 있어 글로 바꿔 찾고, 편집기가 모르는 이름은 뺀다. 실패는 Warning으로
    // 남긴다.
    void ShowLod(const SkinnedMeshShared& mesh, uint32 lod) noexcept;

    const SharedPtr<SkeletonState>& State() const noexcept {
        return state_;
    }

    // 탭과 viewport가 함께 쓰는 보기 옵션이다.
    const SharedPtr<SkeletonViewOptions>& Options() const noexcept {
        return options_;
    }

    const SharedPtr<SkeletonTreeTab>& Tab() const noexcept {
        return tab_;
    }

private:
    // mesh의 본 번호 bones의 이름을 문서의 pool 이름으로 out에 더한다.
    Result<void> AppendBoneNames(const SkinnedMeshShared& mesh, Span<const uint16> bones,
                                 Array<Name>& out) const noexcept;

    Allocator& allocator_;
    NamePool* names_ = nullptr;
    // 탭의 요소도 함께 쥔다.
    SharedPtr<SkeletonState> state_;
    SharedPtr<SkeletonViewOptions> options_;
    SharedPtr<SkeletonTreeTab> tab_;
};

} // namespace rocks::editor
