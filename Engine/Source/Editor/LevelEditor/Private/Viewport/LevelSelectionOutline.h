#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/Selection/SelectionListener.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class EditDocument;

// 컴포넌트 선택 표시를 받는 함수 꼴이다(비면 World의 RenderSceneSubsystem::SetEditorSelection —
// 시험이 가짜를 건다).
using LevelSelectionMarkSink = Delegate<void(ObjectHandle, EditorSelectionMark)>;

// 컴포넌트 하나의 선택 표시다.
struct LevelSelectionMark {
    ObjectHandle component{};
    EditorSelectionMark mark = EditorSelectionMark::None;
};

// 레벨 선택 외곽선 표시다(Docs/Design/RocksStrata 42.9절 5 — UE FEditorSelectionMeshProcessor:
// 선택된 actor의 모든 primitive가 부모 선택 색인 0). 문서 선택을 구독해 선택된 actor의 모든
// 컴포넌트에 Selected, 빠진 것에 None을 준다. 외곽선은 primitive에만 생기지만, 다른 컴포넌트도 고른
// 동안 자기 선(SceneComponent::AppendEditorSelectionLines — 소리의 감쇠 모양 등)이나 디버그 그림을
// 그린다. 컴포넌트를 골랐으면 고른 컴포넌트가 SelectedComponent이고 그 Actor의 나머지는 Subdued다
// (47장 47.4절 — UE GetStencilValue). 지난번에 표시한 컴포넌트 집합을 쥐어 차이만 보낸다. 문서
// revision이 오를 때도 다시 맞춘다(선택된 actor에
// 컴포넌트가 더해지거나 빠짐 — 표시는 subsystem이 컴포넌트 handle로 기억하므로 렌더 상태 다시
// 만들기에는 다시 보낼 것이 없다).
//
// 사용 예(레벨 viewport 패널 — 레벨이 바뀔 때):
//   (void)outline_.Bind(session_.GetWorld(), session_.Document());
//
// 셸 UI 스레드 전용이다. Bind한 World·문서는 다음 Bind까지 산다(레벨이 바뀌면 옛 문서는 이미
// 부서졌다 — Bind는 그 구독을 풀지 않고 잊는다). 부수기 전에 Unbind하지 않으면 소멸자가 한다.
class LevelSelectionOutline final : private SelectionListener, private DocumentListener {
public:
    explicit LevelSelectionOutline(Allocator& allocator) noexcept;
    ~LevelSelectionOutline() noexcept;

    LevelSelectionOutline(const LevelSelectionOutline&) = delete;
    LevelSelectionOutline& operator=(const LevelSelectionOutline&) = delete;

    // 대상(편집 World·그 문서)을 건다. 표시 집합을 비우고(옛 World의 표시는 렌더 장면과 함께
    // 사라졌다) 새 선택으로 맞춘다. 같은 문서를 다시 걸면 먼저 Unbind한다. 둘 중 하나가 null이면
    // 대상 없이 성공이다. 오류: 구독 할당 실패(구독 없이 남는다).
    Result<void> Bind(World* world, EditDocument* document) noexcept;

    // 구독을 풀고 표시한 컴포넌트를 모두 None으로 되돌린다.
    void Unbind() noexcept;

    void SetSink(LevelSelectionMarkSink&& sink) noexcept;

    // 표시나 Actor 임시 숨김이 바뀐 뒤 부른다(패널이 다시 그리기를 청한다 — Realtime이 꺼져도 다음
    // 프레임이 싣는다).
    void SetOnChanged(Delegate<void()>&& changed) noexcept;

    // 지금 선택으로 다시 맞춘다(차이만 보낸다).
    void Sync() noexcept;

    // 표시한 컴포넌트와 그 표시다(시험).
    Span<const LevelSelectionMark> Marked() const noexcept {
        return marked_.View();
    }

private:
    void OnSelectionChanged(const SelectionSet& selection,
                            const SelectionEvent& event) noexcept override;
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    void OnVisibilityChanged(const EditDocument& document) noexcept override;

    void Mark(ObjectHandle component, EditorSelectionMark mark) noexcept;
    // 선택된 actor의 컴포넌트를 모두 out에 모은다(실패는 Warning 뒤 거짓). 외곽선은 primitive에만
    // 생기지만, 고른 동안 선이나 디버그 그림을 그리는 컴포넌트도 표시를 읽는다.
    bool CollectDesired(Array<LevelSelectionMark>& out) noexcept;

    World* world_ = nullptr;
    EditDocument* document_ = nullptr;
    LevelSelectionMarkSink sink_;
    Delegate<void()> changed_;
    // 표시한 컴포넌트다(handle 순).
    Array<LevelSelectionMark> marked_;
    // Sync가 쓰는 칸이다(호출마다 다시 쓴다).
    Array<LevelSelectionMark> desired_;
    LevelSelectionView selected_;
    Array<ObjectHandle> components_;
    bool listening_ = false;
};

} // namespace rocks::editor
