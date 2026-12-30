#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeLibraryParameter.h>

namespace rocks {

// 매개변수 라이브러리 자산이다(Docs/Design/Plume/04-AssetModel.ko.md 4.8절, UE
// UNiagaraParameterDefinitions). 편집 데이터 전용이라 쿠킹하지 않는다(구독 관계는 편집기가 쓴다).
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeParameterLibrary final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeParameterLibrary(Allocator& allocator) noexcept : parameters(allocator) {
    }

    ROCKS_PROPERTY() Array<PlumeLibraryParameter> parameters;
    // 매개변수 추가 메뉴 맨 위에 올린다.
    ROCKS_PROPERTY() bool promoteToTopInAddMenus = false;
    ROCKS_PROPERTY() int32 menuSortOrder = 100;
};

} // namespace rocks
