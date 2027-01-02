#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/NativeClass.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 지울 안쪽 객체 하나와 그것을 담던 자리다. field는 holder의 최상위 필드 id다.
struct InlineObjectRemoval {
    ObjectHandle object{};
    ObjectHandle holder{};
    Guid field{};
};

// 문서가 속성 안의 객체(ROCKS_PROPERTY(Instanced))를 만들고 지우는 방법이다(Docs/Design/
// RocksStrata/64-InlineObjects.ko.md 64.3절). EditDocument::InlineObjects가 준다. 편집 명령이 열린
// Transaction 안에서 부르고, 참조를 쓰는 일은 명령이 한다. 모두 실행 취소로 되돌아간다. 소유 스레드
// 전용이다.
//
// 사용 예(명령 안에서):
//   auto made = document.InlineObjects()->Create(target, fieldId, type, "HealModifier_0");
//   if (!made) { return made.Error(); }
//   // 같은 Transaction에서 made.Value()를 필드에 쓴다.
class InlineObjectEdits {
public:
    virtual ~InlineObjectEdits() = default;

    // outer 안에 name으로 type 객체를 만든다. field는 그 객체를 담을 outer의 최상위 필드 id다.
    // 등록한 초기화 함수(InlineObjectInitializers)를 부른 뒤 돌려준다. 오류: 만들 수 없는 타입이나
    // 자리, 이미 쓰는 이름 AlreadyExists, 초기화 함수의 오류, 할당 실패. 실패하면 객체는 남지
    // 않는다.
    virtual Result<ObjectHandle> Create(ObjectHandle outer, Guid field, TypeId type,
                                        StringView name) noexcept = 0;

    // source와 그 안의 객체를 같은 Outer 안에 name으로 복제한다. 사본 안끼리의 참조는 사본을,
    // 밖을 가리키는 참조는 그대로 가리킨다. field와 초기화 함수, 오류는 Create와 같다.
    virtual Result<ObjectHandle> Duplicate(ObjectHandle source, Guid field,
                                           StringView name) noexcept = 0;

    // objects와 그 안의 객체를 지운다. 밖에서 강하게 가리키는 것이 하나라도 있으면 아무것도 지우지
    // 않고 Unsupported다. 그 밖의 오류: 기록할 수 없는 때, 할당 실패.
    virtual Result<void> Destroy(Span<const InlineObjectRemoval> objects) noexcept = 0;
};

} // namespace rocks::editor
