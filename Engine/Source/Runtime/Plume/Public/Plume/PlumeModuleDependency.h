#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeModuleDependencyConstraint.h>
#include <Plume/PlumeModuleDependencyType.h>
#include <Plume/PlumeModuleDependencyUsage.h>

namespace rocks {

// 모듈이 요구하는 의존 하나다(UE FNiagaraModuleDependency). 스택이 "이 모듈 앞(뒤)에 id를 제공하는
// 모듈이 필요"를 문제로 보이고 고침을 낸다(16.6절).
ROCKS_STRUCT()
struct PlumeModuleDependency {
    ROCKS_GENERATED_BODY()

    explicit PlumeModuleDependency(Allocator& allocator) noexcept : requiredVersion(allocator) {
    }

    // 제공 모듈의 providedDependencies에 있는 id다.
    ROCKS_PROPERTY() Name id;
    ROCKS_PROPERTY() PlumeModuleDependencyType type = PlumeModuleDependencyType::PreDependency;
    ROCKS_PROPERTY()
    PlumeModuleDependencyConstraint scriptConstraint = PlumeModuleDependencyConstraint::SameScript;
    // 제공 모듈 버전 제약이다(UE RequiredVersion과 같은 문법: "1.2" 정확히, "1.2+" 이상,
    // "1.2-2.0" 범위). 비면 제약 없음이다.
    ROCKS_PROPERTY() String requiredVersion;
    // 이 의존을 평가하는 단계(PlumeModuleDependencyUsage bit)다. 기본은 네 단계 전부다.
    ROCKS_PROPERTY() uint32 evaluateUsageMask = PlumeModuleDependencyAllUsages;
    ROCKS_PROPERTY() Text description;
};

} // namespace rocks
