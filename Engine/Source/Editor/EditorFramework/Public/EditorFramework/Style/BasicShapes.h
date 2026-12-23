#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>

namespace rocks::editor {

// 기본 도형 하나다. 글과 경로는 상수다.
struct BasicShape {
    // 메시 에셋의 논리 경로다(`/Engine/BasicShapes/Cube`).
    StringView path;
    // 클래스 아이콘 표의 도형 이름이고(ClassIcons::KeyOf) 놓은 것 이름의 바탕이다.
    StringView name;
    TextLiteral label;
};

// 엔진 기본 도형 표다(Docs/Design/RocksStrata STD230·47.6.1절 6 — UE Shapes 분류와 컴포넌트
// 더하기의 Basic Shapes). 레벨 배치 목록은 StaticMeshActor로, Inspector의 컴포넌트 더하기는
// StaticMeshComponent로 놓는다. 순서는 UE와 같다(Cube·Sphere·Cylinder·Cone·Plane).
//
// 사용 예:
//   for (const BasicShape& shape : BasicShapes::All()) { addRow(Text(shape.label)); }
class ROCKS_EDITORFRAMEWORK_API BasicShapes final {
public:
    static Span<const BasicShape> All() noexcept;
    // path의 도형이다(없으면 null).
    static const BasicShape* Find(StringView path) noexcept;
};

} // namespace rocks::editor
