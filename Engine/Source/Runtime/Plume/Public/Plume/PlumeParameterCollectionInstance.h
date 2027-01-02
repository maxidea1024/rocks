#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeStoredParameter.h>

namespace rocks {

class PlumeParameterCollection;

// 매개변수 컬렉션의 값 override 자산이다(Docs/Design/Plume/04-AssetModel.ko.md 4.7절, UE
// UNiagaraParameterCollectionInstance). overrides에 없는 매개변수는 컬렉션 기본값이다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_PLUME_API PlumeParameterCollectionInstance final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeParameterCollectionInstance(Allocator& allocator) noexcept
        : overrides(allocator), overrideObjects(allocator) {
    }

    ROCKS_PROPERTY() ObjectRef<PlumeParameterCollection> collection;
    ROCKS_PROPERTY() Array<PlumeStoredParameter> overrides;
    ROCKS_PROPERTY() ObjectRefArray<Object> overrideObjects;
};

} // namespace rocks
