#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeParameterCollectionInstance.h>
#include <Plume/PlumeStoredParameter.h>

namespace rocks {

// 매개변수 컬렉션 자산이다(Docs/Design/Plume/04-AssetModel.ko.md 4.7절, UE
// UNiagaraParameterCollection). 스크립트는 "NPC.<collectionNamespace>.<이름>"으로 읽는다. 머티리얼
// 컬렉션 연결(sourceMaterialCollection)의 타입은 연결을 구현하는 PU11에서 좁힌다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_PLUME_API PlumeParameterCollection final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeParameterCollection(Allocator& allocator) noexcept
        : parameters(allocator), parameterObjects(allocator), sourceMaterialCollection(allocator) {
    }

    ROCKS_PROPERTY() Name collectionNamespace;
    ROCKS_PROPERTY() Array<PlumeStoredParameter> parameters;
    ROCKS_PROPERTY() ObjectRefArray<Object> parameterObjects;
    ROCKS_PROPERTY() SoftObjectRef<Asset> sourceMaterialCollection;
    // 월드가 쓰는 기본 인스턴스(이 컬렉션 패키지의 하위 객체)다.
    ROCKS_PROPERTY() ObjectRef<PlumeParameterCollectionInstance> defaultInstance;
};

} // namespace rocks
