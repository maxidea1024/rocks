#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <UiCore/VectorImageKey.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

// 클래스 아이콘 표다(Docs/Design/RocksStrata 36.3절 4·47.4.1절 2 — UE FSlateIconFinder). 배치 목록·
// Outliner·Inspector 컴포넌트 트리가 같은 표를 쓴다. 그림은
// Engine/Content/Editor/Icons/ClassIcons의 SVG다. 광원·모양·메시 같은 컴포넌트는 그 Actor의 그림을
// 같이 쓴다.
//
// 행마다 찾는 화면은 ClassIconCache를 쓴다(타입마다 한 번만 사슬을 오른다).
//
// 사용 예:
//   auto name = ClassIcons::NameOf(types, ObjectTypeIdOf<PointLight>());   // "PointLight"
//   if (name) { icon = ClassIcons::KeyOf(name.Value()); }
class ROCKS_EDITORFRAMEWORK_API ClassIcons final {
public:
    // type의 아이콘 이름이다(자신부터 부모 사슬을 올라 표에서 처음 만나는 이름 — UE
    // FindIconForClass). 돌려준 글은 상수다. 사슬이 끝나도 없으면 "Actor"다(사슬이 상한보다 깊으면
    // Warning과 "Actor"). 오류: 등록부 오류(등록되지 않은 type NotFound).
    static Result<StringView> NameOf(TypeRegistry& types, TypeId type) noexcept;
    // NameOf가 돌려준 이름이나 기본 도형 이름(Cube 등)의 SVG 키다. 표에 없는 이름은 계약 위반이라
    // Error 뒤 Actor 아이콘이다.
    static ui::VectorImageKey KeyOf(StringView name) noexcept;
    // 찾지 못했을 때 보이는 아이콘이다(Actor).
    static ui::VectorImageKey Fallback() noexcept;
};

} // namespace rocks::editor
