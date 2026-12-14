#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Plume/PlumeValidationRule.h>

namespace rocks {

// 검증 규칙 집합 자산이다(Docs/Design/Plume/18-EditorTools.ko.md 18.9절, UE
// UNiagaraValidationRuleSet). 규칙 종류 struct는 PU23에서 더한다. 쿠킹하지 않는다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeValidationRuleSet final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeValidationRuleSet(Allocator& allocator) noexcept : rules(allocator) {
    }

    ROCKS_PROPERTY() Array<InstancedStruct<PlumeValidationRule>> rules;
};

} // namespace rocks
