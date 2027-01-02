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
// 섹션(슬롯)이다. 섹션 값은 그리는 LOD의 것만 남는다. viewport에서 섹션을 누를 때만 슬롯 격리가
// 섹션 강조와 함께 남는다(PickSection).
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
    // held가 참을 돌려주는 동안 고른 LOD를 바꾸지 않는다(메시 도구가 켜진 동안 —
    // Docs/Design/MeshModeling 3.4절). 그리는 LOD를 바꿔야 하는 섹션 강조·격리도 하지 않는다.
    // 없어진 LOD를 놓는 KeepLodBelow와 SetMinimumLod는 막지 않는다. 비우면 늘 바꿀 수 있다. 묻는
    // 대상이 부서지기 전에 비운다.
    void SetLodHeld(Delegate<bool()>&& held) noexcept;

    // 지금 LOD를 바꿀 수 있는지다(메뉴와 콤보를 끄는 데 쓴다).
    bool CanChangeLod() const noexcept {
        return !held_.IsBound() || !held_.Execute();
    }

    // LOD가 count개만 남았다. 고른 LOD가 없어졌으면 AutoLod로 돌아가고 알린다.
    void KeepLodBelow(uint32 count) noexcept;

    // 미리보기가 그릴 수 있는 가장 낮은 LOD다(처음 0). 메시의 Minimum LOD 아래는 골라도 이 LOD로
    // 그린다(UE ComputeMinLOD). 미리보기가 메시를 읽을 때 준다. 그리는 LOD가 달라지면 섹션
    // 강조·격리를 지우고, 값이 바뀌면 알린다.
    void SetMinimumLod(uint32 lod) noexcept;

    uint32 MinimumLod() const noexcept {
        return minimumLod_;
    }

    // 자동일 때 화면 크기로 고른 LOD다(처음 0). 미리보기가 프레임마다 준다. 섹션 강조·격리는
    // 남긴다: 카메라를 멀리하는 동안 다른 LOD를 그리면 보이지 않다가 돌아오면 다시 보인다.
    void SetAutoLod(uint32 lod) noexcept {
        autoLod_ = lod;
    }

    // 지금 그리는 LOD다. 자동은 SetAutoLod가 준 LOD다.
    uint32 DrawnLod() const noexcept {
        return DrawnLodOf(lod_, minimumLod_);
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
    // 본다. MinimumLod() 아래 LOD의 섹션은 그릴 수 없으므로 아무것도 바꾸지 않는다.
    void HighlightSection(MeshSectionRef section) noexcept;
    void IsolateSection(MeshSectionRef section) noexcept;
    // viewport에서 누른 섹션을 강조한다. HighlightSection과 같지만 슬롯 격리를 남긴다: 누른
    // 섹션은 보이던 섹션이라 가려 둔 다른 섹션이 되돌아오면 안 된다(UE도 격리를 건드리지 않는다).
    void PickSection(MeshSectionRef section) noexcept;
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

    uint32 DrawnLodOf(int32 lod, uint32 minimum) const noexcept {
        const uint32 chosen = lod == AutoLod ? autoLod_ : static_cast<uint32>(lod);
        return chosen < minimum ? minimum : chosen;
    }

    // 그리는 LOD가 drawn이 되면 남을 표시다(다른 LOD의 섹션 값을 지운다).
    Marks MarksOnLod(uint32 drawn) const noexcept;
    // 값들을 함께 바꾸고 달라졌으면 한 번 알린다.
    void Change(int32 lod, const Marks& marks) noexcept;
    // 미리보기 LOD를 lod로 그릴 값이다(이미 그리고 있으면 그대로).
    int32 LodToDraw(uint32 lod) const noexcept;

    // section을 강조하려면 그리는 LOD를 바꿔야 하는데 막혀 있으면 참이다.
    bool IsHeldFrom(MeshSectionRef section) const noexcept;

    Delegate<bool()> held_{};
    int32 lod_ = AutoLod;
    uint32 minimumLod_ = 0;
    uint32 autoLod_ = 0;
    Marks marks_{};
    MulticastDelegate<void()> changed_;
};

} // namespace rocks::editor
