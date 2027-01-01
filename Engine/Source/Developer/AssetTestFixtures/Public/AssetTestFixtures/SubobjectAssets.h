#pragma once

#include <Base/Compiler.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Meta/Annotations.h>
#include <Object/NativeEditData.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>

// 안에 객체를 두고 목록으로 잇는 편집 에셋이다(Docs/Design/RocksStrata/63-AssetSubobjects.ko.md
// 63.5절 — 에셋 안 객체의 기록 생성과 삭제 시험).
namespace rocks::asset_fixture {

// EditableSubobjectWithPart가 타입으로 선언한 하위 객체다. 만들 때 함께 생기고 따로 지울 수 없다.
ROCKS_CLASS()
struct EditableSubobjectPart final : Object {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) int32 level = 0;
};

// 에셋의 목록이 잇는 하위 객체다. link는 다른 에셋을 강하게, weak는 아무 객체를 약하게, sibling은
// 형제를 강하게 가리킨다. payload는 리플렉션 밖 데이터라 부가 byte hook이 쓰고 읽는다.
ROCKS_CLASS()
struct EditableSubobject : Object {
    ROCKS_GENERATED_BODY()

    explicit EditableSubobject(Allocator& allocator) noexcept : payload(allocator) {
    }

    ROCKS_PROPERTY(Edit) int32 level = 0;
    ROCKS_PROPERTY(Edit) ObjectRef<Asset> link;
    ROCKS_PROPERTY(Edit) WeakObjectRef<Object> weak;
    ROCKS_PROPERTY(Edit) ObjectRef<EditableSubobject> sibling;

    ROCKS_NATIVE() Array<uint8> payload;
    // 참이면 쓰기 hook이 실패한다(스냅샷 실패 시험).
    ROCKS_NATIVE() bool failsWrite = false;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
        return failsWrite ? Result<void>::Failure(ErrorCode::IoError) : out.Write(payload.View());
    }

    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept {
        payload.Clear();
        return payload.TryAppend(in.Bytes());
    }
#endif
};

// 타입이 선언한 하위 객체를 함께 갖는 하위 객체다. 패키지는 선언한 하위 객체를 아직 쓰지 못하므로
// (Docs/Design/RocksStrata/63-AssetSubobjects.ko.md 63.2절) 저장이 거부되는 것을 보는 시험 말고는
// 저장하지 않는다.
ROCKS_CLASS(SubobjectList = "declared")
struct EditableSubobjectWithPart final : EditableSubobject {
    ROCKS_GENERATED_BODY()

    explicit EditableSubobjectWithPart(Allocator& allocator) noexcept
        : EditableSubobject(allocator), declared(allocator) {
    }

    // 선언 subobject를 담는 소유 목록이다.
    ROCKS_PROPERTY() ObjectRefArray<EditableSubobjectPart> declared;
    ROCKS_PROPERTY(Subobject) ObjectRef<EditableSubobjectPart> part;
};

// 하위 객체를 목록으로 가진 에셋이다.
ROCKS_CLASS()
struct EditableOwnerAsset final : Asset {
    ROCKS_GENERATED_BODY()

    explicit EditableOwnerAsset(Allocator& allocator) noexcept : parts(allocator) {
    }

    ROCKS_PROPERTY(Edit) int32 level = 0;
    ROCKS_PROPERTY(Edit) ObjectRefArray<EditableSubobject> parts;
};

} // namespace rocks::asset_fixture
