#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class SubobjectDefaultsContext;

} // namespace rocks

// non-null Soft 기본값을 가진 선언 subobject의 시험 대상이다. 타입의 기본값과 소유 클래스가 정한
// 값이 다르고, EditorOnly 필드가 있어 에디터와 쿠킹 레코드의 목록도 다르다.
namespace rocks::reflection_fixture {

// 기본값은 target {0x5DEF, 0x10}, preview {0x5DEF, 0x11}이다.
ROCKS_CLASS()
class SubobjectSoftPart : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit SubobjectSoftPart(Allocator& allocator) noexcept
        : target(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          preview(allocator)
#endif
    {
        (void)target.TryAssign(AssetId{Guid{0x5DEF, 0x10}}, StringView());
#if ROCKS_WITH_EDITOR_DATA
        (void)preview.TryAssign(AssetId{Guid{0x5DEF, 0x11}}, StringView());
#endif
    }

    ROCKS_PROPERTY() SoftObjectRef<Object> target;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<Object> preview;
#endif
};

// 소유 클래스는 moved의 target을 {0x5DEF, 0x12}로 바꾸고, cleared의 target을 비운다. kept는 그대로
// 둔다.
ROCKS_CLASS(SubobjectList = "parts")
class SubobjectSoftOwner : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit SubobjectSoftOwner(Allocator& allocator) noexcept : parts(allocator) {
    }

    ROCKS_REFLECTIONTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    ROCKS_PROPERTY() ObjectRefArray<SubobjectSoftPart> parts;
    ROCKS_PROPERTY(Subobject) ObjectRef<SubobjectSoftPart> kept;
    ROCKS_PROPERTY(Subobject) ObjectRef<SubobjectSoftPart> moved;
    ROCKS_PROPERTY(Subobject) ObjectRef<SubobjectSoftPart> cleared;
};

} // namespace rocks::reflection_fixture
