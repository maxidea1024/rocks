#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 해석 이미터 템플릿 자산이다(Docs/Design/Plume/14-AnalyticEmitter.ko.md 14.2절, UE
// UNiagaraStatelessEmitterTemplate). 허용 모듈은 모듈 종류 이름이고 종류 표는 PU14에서 정한다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API AnalyticEmitterTemplate final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit AnalyticEmitterTemplate(Allocator& allocator) noexcept : allowedModules(allocator) {
    }

    ROCKS_PROPERTY() Array<Name> allowedModules;
};

} // namespace rocks
