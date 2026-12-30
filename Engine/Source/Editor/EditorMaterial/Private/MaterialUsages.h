#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>

// 사람이 고르는 머티리얼 사용 대상의 표다(Docs/Design/MaterialEditor 7.6절 MED121). 머티리얼 창과
// 인스턴스 창이 함께 쓴다. 쿠커가 정하는 정점 입력(Polyte)은 없다.
namespace rocks::editor {

struct MaterialUsage {
    // 정점 입력 이름이다(MaterialSchema/VertexInputUsage.h).
    StringView vertexInput;
    // 인스턴스 창의 이름이다("Skeletal Mesh").
    TextLiteral name;
    // 머티리얼 창의 이름이다("Used with Skeletal Mesh").
    TextLiteral usedWith;
    TextLiteral toolTip;
};

// 머티리얼 창에 보이는 차례다.
Span<const MaterialUsage> MaterialUsages() noexcept;

// 정점 입력 이름이 vertexInput인 줄이다. Name처럼 ASCII 대소문자를 가리지 않는다. 표에 없으면
// null이다.
const MaterialUsage* FindMaterialUsage(StringView vertexInput) noexcept;

} // namespace rocks::editor
