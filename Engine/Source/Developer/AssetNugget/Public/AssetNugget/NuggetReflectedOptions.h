#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

class NuggetReferenceWriter;

// WriteReflected가 대상을 읽는 방식이다(Docs/Design/AssetSystem 9.1절 결정 2).
//
// 사용 예(에셋 객체의 키 — 다른 필드에서 계산한 테이블을 뺀다):
//   static constexpr StringView Computed[] = {"layerTextures", "layerCollections"};
//   PackageReferenceWriter references(registry, access);
//   auto written = WriteReflected(writer, target, {Computed, &references});
struct NuggetReflectedOptions {
    // 키에 넣지 않는 최상위 필드의 도구 이름이다. 다른 필드에서 계산한 값만 뺀다: 결과를 바꾸는
    // 필드를 빼면 옛 결과가 남는다. 겹치지 않아야 하고 대상에 없는 이름은 InvalidArgument다.
    Span<const StringView> skippedFields;
    // 객체 참조를 쓰는 쪽이다. 없으면 객체 참조 필드는 Unsupported다. 있으면 null 참조는 None이다.
    NuggetReferenceWriter* references = nullptr;
};

} // namespace rocks
