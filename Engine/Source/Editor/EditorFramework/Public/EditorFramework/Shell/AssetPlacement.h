#pragma once

#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 에셋을 레벨 viewport에 끌어 놓을 때 만들 Actor다(Docs/Design/RocksStrata 42.10절 2 — UE
// UActorFactory).
//
// - actor: 만들 Actor 타입이다.
// - rootField: 그 Actor의 루트 컴포넌트에서 에셋 참조(SoftObjectRef)를 쓸 필드 이름이다. 등록한
//   모듈이 살아 있는 동안 유효한 글(문자열 상수)이어야 한다.
//
// 둘 다 비면 레벨에 놓을 수 없는 종류다.
//
// 사용 예(사운드 종류 등록):
//   desc.placement = {.actor = ObjectTypeIdOf<AmbientSound>(), .rootField = "sound"};
struct AssetPlacement {
    TypeId actor{};
    StringView rootField{};

    // 둘 다 정해졌는지다(놓을 수 있는 종류).
    bool IsSet() const noexcept {
        return actor != TypeId{} && !rootField.IsEmpty();
    }

    // 하나만 정해졌는지다(등록이 거절한다).
    bool IsPartial() const noexcept {
        return (actor != TypeId{}) != !rootField.IsEmpty();
    }
};

} // namespace rocks::editor
