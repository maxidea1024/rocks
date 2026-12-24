#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeBindingSource.h>

namespace rocks {

// 렌더러가 읽는 값 하나의 binding이다(UE FNiagaraVariableAttributeBinding — Docs/Design/Plume/
// 10-Renderers/10.12-Pu6SpriteRenderer.ko.md 10.12.2·10.12.3절).
// - rootName: 쓰는 사람이 고른 이름이다. 암시 이름공간(Particles·이미터)은 떼어 둔다(예:
//   "Position"). 비면 묶지 않음이고 렌더러는 기본값을 읽는다.
// - type: 타입 등록표 이름이다(예: "position"·"vec2"·"color").
// - source: 이름이 어느 이름공간에서 왔는가다.
// UE가 함께 저장하는 풀이 캐시(ParamMapVariable·DataSetName 등)는 두지 않는다 — 쓰는 쪽이
// PlumeResolveBinding으로 계산한다(PUD197). 이름이 String인 것은 렌더러 생성자가 기본 이름을 넣기
// 때문이다(Name은 Registry 이름 pool이 있어야 만든다 — PUD205).
//
// 사용 예:
//   PlumeAttributeBinding binding(allocator);
//   PlumeSetBindingName(binding, "Particles.Color", PlumeRendererSourceMode::Particles, "Fire");
//   // binding.rootName == "Color", binding.source == ImplicitFromSource
//
// 수명: 문자열은 allocator에서 빌린다(allocator가 binding보다 오래 살아야 한다).
ROCKS_STRUCT()
struct ROCKS_PLUME_API PlumeAttributeBinding {
    ROCKS_GENERATED_BODY()

    explicit PlumeAttributeBinding(Allocator& allocator) noexcept
        : rootName(allocator), type(allocator) {
    }

    // 기본 binding을 만든다(렌더러 생성자 — UE GetAttributeDefaultBinding). 할당 실패는 Fatal이다
    // (생성자는 실패를 돌려줄 수 없고 빈 이름은 "묶지 않음"이라 조용한 대체가 된다).
    PlumeAttributeBinding(Allocator& allocator, StringView root, StringView typeName) noexcept;

    ROCKS_PROPERTY() String rootName;
    ROCKS_PROPERTY() String type;
    ROCKS_PROPERTY() PlumeBindingSource source = PlumeBindingSource::ImplicitFromSource;
};

} // namespace rocks
