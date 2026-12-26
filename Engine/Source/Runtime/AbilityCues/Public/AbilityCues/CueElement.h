#pragma once

#include <AbilityCues/CueCondition.h>
#include <AbilityCues/CuePlacement.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

class CueDataReader;
class CueRuntimeElement;

// 연출 에셋의 항목 하나다(Docs/Design/Abilities 8.4절). 이펙트 하나, 소리 하나가 항목이다. 상속해
// 새 종류를 더한다. 에셋에 저장하는 값만 갖고, 내는 일은 실행 객체(CueRuntimeElement)가 한다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class FlashElement final : public CueElement {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit FlashElement(Allocator& allocator) noexcept : CueElement(allocator) {}
//       Result<UniquePtr<CueRuntimeElement>>
//       CreateRuntimeElement(CueDataReader& reader) const noexcept override {
//           return reader.MakeElement<FlashRuntime>(brightness);
//       }
//       ROCKS_PROPERTY(Edit, Category = "Flash") float brightness = 1.0f;
//   };
ROCKS_CLASS(Abstract)
class ROCKS_ABILITYCUES_API CueElement : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit CueElement(Allocator& allocator) noexcept;
    ~CueElement() noexcept;

    // 실행 객체를 만든다. 쿠킹 검사와 실행 사본 만들기가 부른다. 값이 틀렸으면 reader의 Reject로
    // 알린다. 그때는 무엇을 돌려줘도 되고, null이어도 된다. 알리지 않고 null을 돌려주면 그것도
    // 잘못이다. 오류: 할당 실패처럼 만들기를 그만두어야 하는 것.
    virtual Result<UniquePtr<CueRuntimeElement>>
    CreateRuntimeElement(CueDataReader& reader) const noexcept = 0;

    // 켜면 에셋의 조건 대신 이 항목의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool overrideCondition = false;
    ROCKS_PROPERTY(Edit, Category = "Condition") CueCondition condition;
    // 켜면 에셋의 자리 대신 이 항목의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Placement") bool overridePlacement = false;
    ROCKS_PROPERTY(Edit, Category = "Placement") CuePlacement placement {};
};

} // namespace rocks
