#pragma once

#include "ParityProbe.h"

#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui::ue_parity {

// 장면 표 하나를 Element 트리로 만들고 단계를 실행한다(47.3절 — UE 덤프의 FParityScene과 같은
// 순서). Execute 뒤 Layout·Records·Users가 관찰값이다.
class UeParityScene {
public:
    UeParityScene(Allocator& allocator, const SceneDesc& scene) noexcept;
    ~UeParityScene() noexcept;

    UeParityScene(const UeParityScene&) = delete;
    UeParityScene& operator=(const UeParityScene&) = delete;

    // 장면을 만들고 단계를 실행한다. 지원하지 않는 마디·단계이거나 배치가 안정되지 않으면 이유를
    // 로그에 남기고 InvalidArgument다(조용히 건너뛰지 않는다).
    Result<void> Execute() noexcept;

    Span<const LayoutLine> Layout() const noexcept {
        return layout_.View();
    }

    Span<const RecordLine> Records() const noexcept {
        return recorder_.Lines();
    }

    // 단계마다 사용자 수만큼의 capture·초점 줄이다.
    Span<const UserLine> Users() const noexcept {
        return users_.View();
    }

    // 단계마다 열린 Menu 마디다(없으면 NoIndex).
    Span<const uint16> Menus() const noexcept {
        return menus_.View();
    }

private:
    Result<void> Build() noexcept;
    Result<SharedPtr<Element>> MakeNode(const NodeDesc& node, uint16 index) noexcept;
    Result<void> AttachNode(const NodeDesc& node, uint16 index,
                            const SharedPtr<Element>& element) noexcept;
    // index 마디가 Menu의 둘째 자식(메뉴 내용)인지다(47.3.4절).
    bool IsMenuContent(uint16 index) const noexcept;
    Result<void> RunStep(const StepDesc& step) noexcept;
    Result<void> RouteKey(const StepDesc& step) noexcept;
    Result<void> AddPreprocessor(const StepDesc& step) noexcept;
    Result<void> Draw() noexcept;
    // 배치 걸음 결과가 두 번 연달아 같을 때까지 그린다(47.3절). 끝나면 layout_이 마지막 걸음이다.
    Result<void> DrawUntilStable() noexcept;
    Result<void> RecordState() noexcept;
    // 접히지 않은 마디의 기하를 layout_ 뒤에 붙인다(47.3절 배치 걸음).
    Result<void> WalkLayout() noexcept;
    uint16 IndexOf(const Element* element) const noexcept;
    // 마디 navigation identity·규칙·Custom 처리기를 정한다(47.3.5절).
    Result<void> ApplyNavigation() noexcept;
    // id가 같은 장면 마디 번호다. 없으면 NoIndex다.
    uint16 FindNode(StringView id) const noexcept;

    Allocator& allocator_;
    const SceneDesc& scene_;
    ParityRecorder recorder_;
    Application app_;
    Array<SharedPtr<Element>> elements_;
    Array<LayoutLine> layout_;
    Array<UserLine> users_;
    Array<uint16> menus_;
    // 지금 창 DPI다(setDpi 단계가 바꾼다).
    float dpi_ = 1;
};

} // namespace rocks::ui::ue_parity
