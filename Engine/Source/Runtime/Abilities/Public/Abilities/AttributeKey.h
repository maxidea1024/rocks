#pragma once

#include <Base/Guid.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 수치 하나를 가리키는 실행 값이다(UE FGameplayAttribute — Docs/Design/Abilities 2.1절). 필드의
// 안정 id 하나라, 파생 묶음에서도 같은 수치면 같은 값이다. 묶음의 수치를 이름으로 한 번 찾아 두고
// 쓴다. 에셋에는 AttributeRef를 적는다.
//
// 사용 예:
//   const AttributeKey health = AttributeKey::Of<HealthSet>("health");
//   const auto value = abilities.Attribute(health);
struct ROCKS_ABILITIES_API AttributeKey {
    Guid field;

    // schema의 수치 필드 가운데 이름이 name인 것이다. 이름은 필드의 도구 이름(없으면 필드
    // 이름)이고 ASCII 대소문자를 가리지 않는다. 그런 필드가 없거나 AttributeValue가 아니면
    // 비었다.
    static AttributeKey Find(const TypeSchema& schema, StringView name) noexcept;

    // field가 수치면 에셋에 적는 이름이고, 아니면 비었다. schema의 수치를 모두 볼 때 쓴다. 스키마가
    // 살아 있는 동안 유효하다.
    static StringView NameOf(const FieldSchema& field) noexcept;

    // 묶음 클래스 Set의 수치다. Set의 생성 헤더가 보여야 한다. 없는 이름이면 비었다.
    template <class Set>
    static AttributeKey Of(StringView name) noexcept {
        return Find(GeneratedType<Set>::Schema(), name);
    }

    constexpr bool IsValid() const noexcept {
        return field != Guid{};
    }

    friend constexpr bool operator==(const AttributeKey&, const AttributeKey&) noexcept = default;
};

template <>
struct Hash<AttributeKey> {
    uint64 operator()(const AttributeKey& key) const noexcept {
        return Hash<Guid>{}(key.field);
    }
};

} // namespace rocks
