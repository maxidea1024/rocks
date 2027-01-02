#pragma once

#include <AssetRuntime/Package.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefMap.h>
#include <Object/ObjectRefs.h>

// 속성 안에 객체를 만드는 편집 에셋이다(Docs/Design/RocksStrata/64-InlineObjects.ko.md — 만들기,
// 복제, 끊긴 객체 지우기 시험).
namespace rocks::asset_fixture {

// 안쪽 객체의 기반이다. child는 자기 안에 다시 객체를 만들고, sibling은 다른 객체를 강하게
// 가리킨다.
ROCKS_CLASS(Abstract)
struct InlinePart : Object {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) int32 level = 0;
    ROCKS_PROPERTY(Edit, Instanced) ObjectRef<InlinePart> child;
    ROCKS_PROPERTY(Edit) ObjectRef<InlinePart> sibling;
};

ROCKS_CLASS()
struct InlineHealPart : InlinePart {
    ROCKS_GENERATED_BODY()
};

// InlineHealPart의 파생이다(초기화 함수가 기반부터 도는지 본다).
ROCKS_CLASS()
struct InlineStrongHealPart final : InlineHealPart {
    ROCKS_GENERATED_BODY()
};

ROCKS_CLASS()
struct InlineDamagePart final : InlinePart {
    ROCKS_GENERATED_BODY()
};

// 고르기 목록에 나오지 않는 클래스다.
ROCKS_CLASS(HiddenInPicker)
struct InlineHiddenPart final : InlinePart {
    ROCKS_GENERATED_BODY()
};

// InlineDamagePart 안에만 만들 수 있는 클래스다.
ROCKS_CLASS(Within = "rocks::asset_fixture::InlineDamagePart")
struct InlineNestedPart final : InlinePart {
    ROCKS_GENERATED_BODY()
};

// 안쪽 객체를 담는 struct다.
ROCKS_STRUCT()
struct InlineSlot {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) int32 weight = 0;
    ROCKS_PROPERTY(Edit, Instanced) ObjectRef<InlinePart> part;
};

// 안쪽 객체를 여러 모양으로 담는 에셋이다.
ROCKS_CLASS()
struct InlineOwnerAsset final : Asset {
    ROCKS_GENERATED_BODY()

    explicit InlineOwnerAsset(Allocator& allocator) noexcept : parts(allocator), named(allocator) {
    }

    ROCKS_PROPERTY(Edit, Instanced) ObjectRef<InlinePart> part;
    ROCKS_PROPERTY(Edit, Instanced, NoClear) ObjectRef<InlinePart> kept;
    ROCKS_PROPERTY(Edit, Instanced, ExcludedTypes = "rocks::asset_fixture::InlineDamagePart")
    ObjectRef<InlinePart> heal;
    ROCKS_PROPERTY(Edit, Instanced) ObjectRefArray<InlinePart> parts;
    ROCKS_PROPERTY(Edit, Instanced) ObjectRefMap<int32, InlinePart> named;
    ROCKS_PROPERTY(Edit) InlineSlot slot;
    ROCKS_PROPERTY(Edit, Instanced) ObjectRef<InlinePart> pair[2];
    // 만들지 않고 고르는 참조다.
    ROCKS_PROPERTY(Edit) ObjectRef<InlinePart> chosen;
};

} // namespace rocks::asset_fixture
