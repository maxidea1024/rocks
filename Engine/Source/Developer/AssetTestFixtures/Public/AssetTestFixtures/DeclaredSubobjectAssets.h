#pragma once

#include <AssetRuntime/Package.h>
#include <AssetTestFixtures/TestAssets.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>

// 클래스가 선언한 하위 객체를 패키지에 저장하는 시험의 에셋이다(Docs/Design/AssetSystem 5.8절).
namespace rocks {

class SubobjectDefaultsContext;

} // namespace rocks

namespace rocks::asset_fixture {

// DeclaredAsset이 target에 주는 Soft 기본값의 대상이다(없는 에셋이다).
inline constexpr AssetId DeclaredSoftTarget{Guid{0x50F7DEF000000000ull, 0x2ull}};

// 선언된 하위 객체의 타입이다. soft는 의존 목록에 들어가는지, link는 형제를 다시 잇는지 본다.
ROCKS_CLASS()
struct DeclaredPart : Object {
    ROCKS_GENERATED_BODY()

    explicit DeclaredPart(Allocator& allocator) noexcept : soft(allocator) {
    }

    ROCKS_PROPERTY() int32 level = 0;
    ROCKS_PROPERTY() SoftObjectRef<Asset> soft;
    ROCKS_PROPERTY() ObjectRef<Object> link;
};

// 필드가 하나 더 있는 부품이다. 선언의 타입을 바꾼 클래스를 흉내 낼 때 쓴다.
ROCKS_CLASS()
struct DeclaredWidePart final : DeclaredPart {
    ROCKS_GENERATED_BODY()

    using DeclaredPart::DeclaredPart;

    ROCKS_PROPERTY() int32 width = 0;
};

// 하위 객체 셋을 선언한 에셋이다. InitSubobjectDefaults가 body에 11, arm에 22를 주고, target의 Soft
// 기본값을 그 타입의 것과 다른 DeclaredSoftTarget으로 바꾼다.
ROCKS_CLASS(SubobjectList = "declared")
struct DeclaredAsset final : Asset {
    ROCKS_GENERATED_BODY()

    explicit DeclaredAsset(Allocator& allocator) noexcept : declared(allocator) {
    }

    ROCKS_ASSETTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    ROCKS_PROPERTY() int32 level = 0;
    // 보통 하위 객체를 잇는다.
    ROCKS_PROPERTY() ObjectRef<Object> extra;
    ROCKS_PROPERTY() ObjectRefArray<Object> declared;
    ROCKS_PROPERTY(Subobject) ObjectRef<DeclaredPart> body;
    // 하위 객체의 이름은 필드 이름이 아니라 도구 이름 "hand"다.
    ROCKS_PROPERTY(Subobject, Name = "hand") ObjectRef<DeclaredPart> arm;
    ROCKS_PROPERTY(Subobject) ObjectRef<TestSoftDefaultPart> target;
};

// 하위 객체를 선언한 보통 하위 객체다. 에셋 안에 두면 소유 객체가 대표 에셋이 아니고, 다른 선언의
// 타입으로 쓰면 선언 안의 선언이 된다.
ROCKS_CLASS(SubobjectList = "declared")
struct DeclaredHolder final : Object {
    ROCKS_GENERATED_BODY()

    explicit DeclaredHolder(Allocator& allocator) noexcept : declared(allocator) {
    }

    ROCKS_PROPERTY() ObjectRefArray<Object> declared;
    ROCKS_PROPERTY(Subobject) ObjectRef<DeclaredPart> inner;
};

// 선언의 타입이 다시 선언을 가진 에셋이다. 저장하지 못한다.
ROCKS_CLASS(SubobjectList = "declared")
struct NestedDeclaredAsset final : Asset {
    ROCKS_GENERATED_BODY()

    explicit NestedDeclaredAsset(Allocator& allocator) noexcept : declared(allocator) {
    }

    ROCKS_PROPERTY() ObjectRefArray<Object> declared;
    ROCKS_PROPERTY(Subobject) ObjectRef<DeclaredHolder> holder;
};

} // namespace rocks::asset_fixture
