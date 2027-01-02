#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Material/ParameterCollection.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeParameterCollectionInstance.h>
#include <Plume/PlumeStoredParameter.h>

namespace rocks {

// 매개변수 컬렉션 자산이다(Docs/Design/Plume/04-AssetModel.ko.md 4.7절, UE
// UNiagaraParameterCollection). 스크립트는 "NPC.<collectionNamespace>.<이름>"으로 읽는다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_PLUME_API PlumeParameterCollection final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeParameterCollection(Allocator& allocator) noexcept
        : parameters(allocator), parameterObjects(allocator) {
    }

    ROCKS_PROPERTY() Name collectionNamespace;
    ROCKS_PROPERTY() Array<PlumeStoredParameter> parameters;
    ROCKS_PROPERTY() ObjectRefArray<Object> parameterObjects;
    // 값을 따라갈 머티리얼 파라미터 컬렉션이다(Hard — UE SourceMaterialCollection,
    // Docs/Design/Plume/ 12-GameplayIntegration/12.13-Pu11a3MaterialCollectionLink.ko.md). 그
    // scalar 이름 X는 Float 매개변수 "NPC.<ns>.X", vector는 Color 매개변수와 이어진다. World 값이
    // 머티리얼 월드 값을 따라가고, 이어진 이름의 Plume Set은 거절된다. 비면 연결이 없다.
    ROCKS_PROPERTY() ObjectRef<ParameterCollection> sourceMaterialCollection;
    // 월드가 쓰는 기본 인스턴스(이 컬렉션 패키지의 하위 객체)다.
    ROCKS_PROPERTY() ObjectRef<PlumeParameterCollectionInstance> defaultInstance;
};

} // namespace rocks
