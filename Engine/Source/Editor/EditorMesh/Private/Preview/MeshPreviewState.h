#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::editor {

// 메시 LOD 하나의 섹션 하나다.
struct MeshSectionRef {
    uint32 lod = 0;
    uint32 section = 0;

    bool operator==(const MeshSectionRef&) const noexcept = default;
};

// 메시 편집기 창 하나의 미리보기 값이다(Docs/Design/MeshEditor 13.2절 MXD32). Details의 LOD Picker,
// viewport 툴바의 LOD 메뉴, 미리보기 장면이 같은 값을 본다. 저장하지 않고 실행 취소 대상이 아니다.
//
// 표시 값은 넷이다: 강조한 섹션·격리한 섹션·강조한 슬롯·격리한 슬롯(13.1절 1 — UE
// UDebugSkelMeshComponent). 섹션 값과 슬롯 값은 함께 있지 않고, 강조와 격리가 함께 있으면 같은
// 섹션(슬롯)이다. 섹션 값은 그리는 LOD의 것만 남는다.
//
// 사용 예:
//   MeshPreviewState state(allocator);
//   auto handle = state.OnChanged().TryAddLambda([view]() noexcept { view->Refresh(); });
//   state.SetLod(1);                       // 듣는 쪽이 모두 다시 읽는다
//   state.SetLod(MeshPreviewState::AutoLod);
//   state.OnChanged().Remove(handle.Value());
//
// 수명: 창이 쥔다. 듣는 쪽은 창이 놓기 전에 등록을 푼다. UI 스레드 전용이다.
class MeshPreviewState final {
public:
    // 자동 LOD다(UE Auto — 화면 크기로 고른다).
    static constexpr int32 AutoLod = -1;

    explicit MeshPreviewState(Allocator& allocator) noexcept;

    MeshPreviewState(const MeshPreviewState&) = delete;
    MeshPreviewState& operator=(const MeshPreviewState&) = delete;

    // AutoLod 또는 LOD 번호다.
    int32 Lod() const noexcept {
        return lod_;
    }

    // LOD를 바꾸고 알린다(같으면 알리지 않는다). AutoLod보다 작은 값은 AutoLod다. 그리는 LOD가
    // 달라지면 섹션 강조·격리를 지운다. LOD 수는 부르는 쪽이 본다.
    void SetLod(int32 lod) noexcept;
    // LOD가 count개만 남았다. 고른 LOD가 없어졌으면 AutoLod로 돌아가고 알린다.
    void KeepLodBelow(uint32 count) noexcept;

    // 지금 그리는 LOD다. 자동은 LOD 0으로 본다(Details의 섹션 행과 같다).
    uint32 DrawnLod() const noexcept {
        return lod_ == AutoLod ? 0 : static_cast<uint32>(lod_);
    }

    // 강조·격리한 섹션이다(없으면 빈 값).
    const Optional<MeshSectionRef>& HighlightedSection() const noexcept {
        return marks_.highlightedSection;
    }

    const Optional<MeshSectionRef>& IsolatedSection() const noexcept {
        return marks_.isolatedSection;
    }

    // 강조·격리한 머티리얼 슬롯이다(없으면 빈 값).
    const Optional<uint32>& HighlightedSlot() const noexcept {
        return marks_.highlightedSlot;
    }

    const Optional<uint32>& IsolatedSlot() const noexcept {
        return marks_.isolatedSlot;
    }

    // 섹션을 강조하거나 격리한다. 슬롯 값을 지우고, 다른 섹션의 격리(강조)도 지운다. 그 섹션의
    // LOD를 그리고 있지 않으면 미리보기 LOD를 그 LOD로 바꾼다. 번호가 메시에 있는지는 부르는 쪽이
    // 본다.
    void HighlightSection(MeshSectionRef section) noexcept;
    void IsolateSection(MeshSectionRef section) noexcept;
    // 슬롯을 강조하거나 격리한다. 섹션 값을 지우고, 다른 슬롯의 격리(강조)도 지운다.
    void HighlightSlot(uint32 slot) noexcept;
    void IsolateSlot(uint32 slot) noexcept;

    // 강조(격리)만 지운다. 다른 값은 그대로다.
    void ClearHighlight() noexcept;
    void ClearIsolate() noexcept;
    // 넷을 모두 지운다.
    void ClearMarks() noexcept;

    // 메시가 바뀌었다. sectionCounts(LOD마다 섹션 수)·slotCount 밖을 가리키는 값을 지운다.
    void KeepMarksWithin(Span<const uint32> sectionCounts, uint32 slotCount) noexcept;

    // 값이 바뀔 때마다 부른다.
    MulticastDelegate<void()>& OnChanged() noexcept {
        return changed_;
    }

private:
    struct Marks {
        Optional<MeshSectionRef> highlightedSection;
        Optional<MeshSectionRef> isolatedSection;
        Optional<uint32> highlightedSlot;
        Optional<uint32> isolatedSlot;

        bool operator==(const Marks&) const noexcept = default;
    };

    // 두 값을 함께 바꾸고 달라졌으면 한 번 알린다.
    void Change(int32 lod, const Marks& marks) noexcept;
    // 미리보기 LOD를 lod로 그릴 값이다(이미 그리고 있으면 그대로).
    int32 LodToDraw(uint32 lod) const noexcept;

    int32 lod_ = AutoLod;
    Marks marks_{};
    MulticastDelegate<void()> changed_;
};

} // namespace rocks::editor
