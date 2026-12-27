#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Material/MaterialDraftDefault.h>
#include <Object/AssetId.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::editor {

class ShellSceneRendering;

// 값을 보이는 곳이다. 셸에서는 레벨과 같은 머티리얼 캐시이고, 시험은 대역을 준다.
struct MaterialDraftTarget {
    // 에셋의 수 기본값을 모두 바꾼다(ShellSceneRendering::SetDraftDefaults).
    Delegate<Result<void>(AssetId, Span<const MaterialDraftDefault>)> set{};
    // 값을 더 주지 않는다(ShellSceneRendering::ReleaseDraftDefaults).
    Delegate<void(AssetId)> release{};
};

// scenes가 null이면 빈 대상이다. scenes는 대상보다 오래 산다.
MaterialDraftTarget MakeShellDraftTarget(ShellSceneRendering* scenes) noexcept;

// 편집한 수 파라미터의 기본값을 Apply 전에도 레벨에 보인다(Docs/Design/MaterialEditor 15.9절
// MED116 — UE FMaterialEditor::OnNumericParameterDefaultChanged). 그래프의 다른 변경은 Apply해야
// 보인다. 값을 끄는 동안에도 따라간다.
//
// 사용 예(머티리얼 창):
//   values.Start(asset, catalog, MakeShellDraftTarget(scenes), document.Revision());
//   if (values.HasWork(document.Revision(), dragging)) {
//       values.Update(view, document.Revision(), dragging);   // 프레임마다
//   }
//   values.Stop(&view);   // 창을 닫을 때
class MaterialDraftValues {
public:
    explicit MaterialDraftValues(Allocator& allocator) noexcept
        : allocator_(allocator), drafts_(allocator) {
    }

    ~MaterialDraftValues() noexcept {
        Stop(nullptr);
    }

    MaterialDraftValues(const MaterialDraftValues&) = delete;
    MaterialDraftValues& operator=(const MaterialDraftValues&) = delete;

    // asset(머티리얼이나 함수)의 지금 문서(revision)는 이미 보이는 상태다. catalog는 이 객체보다
    // 오래 산다. 빈 target이면 아무것도 하지 않는다.
    void Start(AssetId asset, const material::MaterialNodeCatalog& catalog,
               MaterialDraftTarget&& target, uint64 revision) noexcept;

    // 다시 보일 것이 있는가다. 끄는 동안에는 문서 번호가 그대로라 늘 참이다. 끌기를 취소해도 문서
    // 번호가 그대로라, 끌기가 끝난 뒤에도 한 번 참이다.
    bool HasWork(uint64 revision, bool isDragging) const noexcept {
        return target_.set.IsBound() && (isDragging || checksAfterDrag_ || revision != revision_);
    }

    // view의 값을 보인다. 실패는 로그로 남긴다.
    void Update(const nodegraph::GraphReadView& view, uint64 revision, bool isDragging) noexcept;
    // 읽을 수 없는 문서(revision)를 건너뛴다. 문서가 바뀌면 다시 본다.
    void Skip(uint64 revision) noexcept;

    // 값을 더 주지 않는다. view는 창이 닫힐 때의 문서다: 적용했으면 적용한 값, 버렸으면 되돌린
    // 값이라 그대로 남는다. 읽을 수 없으면(null) 저장된 값으로 돌아간다. 두 번째는 무동작이다.
    void Stop(const nodegraph::GraphReadView* view) noexcept;

private:
    // view의 수 기본값을 drafts_에 모은다. 오류: 할당 실패.
    Result<void> Collect(const nodegraph::GraphReadView& view) noexcept;
    void Send() noexcept;

    Allocator& allocator_;
    MaterialDraftTarget target_;
    const material::MaterialNodeCatalog* catalog_ = nullptr;
    // 보낼 값이다(다시 쓴다).
    Array<MaterialDraftDefault> drafts_;
    AssetId asset_{};
    uint64 revision_ = 0;
    // 끄는 값을 보냈다.
    bool checksAfterDrag_ = false;
    // 한 번이라도 보냈다.
    bool isSent_ = false;
    // 같은 실패를 프레임마다 남기지 않는다.
    bool isFailing_ = false;
};

} // namespace rocks::editor
