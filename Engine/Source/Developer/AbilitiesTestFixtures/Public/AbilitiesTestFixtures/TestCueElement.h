#pragma once

#include <AbilityCues/CueElement.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks::abilities_fixture {

// 게임이 만든 연출 항목이다. 실행 객체는 아무것도 내지 않는다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestCueElement final : public CueElement {
    ROCKS_GENERATED_BODY()

public:
    explicit TestCueElement(Allocator& allocator) noexcept : CueElement(allocator) {
    }

    ~TestCueElement() noexcept;

    Result<UniquePtr<CueRuntimeElement>>
    CreateRuntimeElement(CueDataReader& reader) const noexcept override;

    // 음수면 항목이 스스로 잘못이라고 알린다.
    ROCKS_PROPERTY(Edit, Category = "Cue") float strength = 1.0f;
    // 끝나지 않는 연출이다. 켜 두는 목록이 아니면 항목이 스스로 잘못이라고 알린다.
    ROCKS_PROPERTY(Edit, Category = "Cue") bool endless = false;

    // 참이면 실행 객체 대신 빈 포인터를 돌려준다.
    ROCKS_NATIVE() bool makesNothing = false;
};

} // namespace rocks::abilities_fixture
