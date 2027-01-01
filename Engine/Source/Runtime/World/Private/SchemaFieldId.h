#pragma once

#include <Meta/GeneratedType.h>
#include <Platform/Fatal.h>

namespace rocks {

// T 스키마에서 선언 이름이 name인 필드의 id다. 선언 이름은 C++ 멤버 이름이고, 지정자
// Name으로 준 도구 이름이 아니다(attachParent가 아니라 attachParent_). 통지 id가 없는
// 필드(EditorOnly 필드, struct 멤버)를 편집 hook이 알아볼 때 쓴다. 선형 탐색이므로 static으로 한
// 번만 부른다. 없는 이름은 코드 오류라 Fatal이다.
//
// 사용 예:
//   static const Guid field = SchemaFieldId<PrimitiveComponent>("lightBakeSettings_");
template <class T>
Guid SchemaFieldId(StringView name) noexcept {
    for (const FieldSchema& schema : GeneratedType<T>::Schema().fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == name) {
            return schema.id;
        }
    }

    platform::Fatal("The reflected type has no field with this name");
}

} // namespace rocks
