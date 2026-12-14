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

    // 장면을 만들고 단계를 실행한다. 지원하지 않는 마디·단계·배율이면 이유를 로그에 남기고
    // InvalidArgument다(조용히 건너뛰지 않는다).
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

private:
    Result<void> Build() noexcept;
    Result<void> RunStep(const StepDesc& step) noexcept;
    Result<void> Draw() noexcept;
    Result<void> RecordState() noexcept;
    Result<void> RecordLayout() noexcept;
    uint16 IndexOf(const Element* element) const noexcept;

    Allocator& allocator_;
    const SceneDesc& scene_;
    ParityRecorder recorder_;
    Application app_;
    Array<SharedPtr<Element>> elements_;
    Array<LayoutLine> layout_;
    Array<UserLine> users_;
};

} // namespace rocks::ui::ue_parity
