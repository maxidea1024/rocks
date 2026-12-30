#pragma once

#include <Abilities/TagEffectEntry.h>
#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>

namespace rocks {

// 태그를 받은 수만큼 효과를 거는 테이블이다(UE UGameplayTagReponseTable — Docs/Design/Abilities
// 5.7절). AbilitySystemComponent의 tagEffects로 고른다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API TagEffectTable final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit TagEffectTable(Allocator& allocator) noexcept : entries(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Tag Effects") ObjectRefArray<TagEffectEntry> entries;
};

} // namespace rocks
