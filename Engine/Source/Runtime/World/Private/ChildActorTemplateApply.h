#pragma once

#include <Core/Containers/Array.h>
#include <Object/ConstructionContext.h>
#include <Object/TypeLease.h>
#include <World/ChildActorTemplatePart.h>

namespace rocks {

class World;
struct SpawnParams;

// 템플릿의 값을 자식 Actor가 공개되기 전에 쓴다(Docs/Design/EngineRuntime 47.12절). Build가 값을
// 대상 클래스의 Record로 바꿔 두고, 스폰이 트랜잭션 안에서 Prepare를 부른다.
//
// 사용 예:
//   ChildActorTemplateApply apply(allocator);
//   if (auto built = apply.Build(world, type, parts); !built) { ... }
//   apply.AddTo(params);
//   auto spawned = world.SpawnActorDeferred(type.Id(), params);   // apply는 그때까지 산다
class ChildActorTemplateApply {
public:
    explicit ChildActorTemplateApply(Allocator& allocator) noexcept
        : allocator_(allocator), records_(allocator), tickObjects_(allocator) {
    }

    // parts를 type 클래스의 Actor에 쓸 수 있게 준비한다. 클래스에 없거나 형식이 달라진 값은 빼고
    // Warning 하나를 남긴다. 오류: 할당 실패, 값을 Record로 쓰지 못한 오류.
    Result<void> Build(World& world, const TypeLease& type,
                       Span<const ChildActorTemplatePart> parts) noexcept;

    // 쓸 값이 있으면 params에 콜백을 단다.
    void AddTo(SpawnParams& params) noexcept;

private:
    struct ObjectRecord {
        explicit ObjectRecord(Allocator& allocator) noexcept : bytes(allocator) {
        }

        // 선언 subobject 표의 순번이다. Actor면 IndexNone이다.
        usize subobject = IndexNone;
        bool setsTick = false;
        Array<uint8> bytes;
    };

    static Result<void> Prepare(ConstructionContext& transaction, ObjectHandle actor,
                                Span<const ObjectHandle> subobjects, void* user) noexcept;
    static bool SetsTickSettings(ObjectHandle object, void* user) noexcept;

    Allocator& allocator_;
    Array<ObjectRecord> records_;
    // tickSettings를 받은 staged 객체다.
    Array<ObjectHandle> tickObjects_;
};

} // namespace rocks
