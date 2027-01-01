#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <Object/ObjectHandle.h>
#include <Meta/TypeSchema.h>

namespace rocks {

struct FoliageInstance;
class World;

// 획 동안 액터 식생을 보이는 일을 한다(Docs/Design/Foliage 9.9절). 새 식생은 저장하지 않는 미리보기
// Actor로 보이고 지운 식생의 Actor는 숨긴다. 진짜 Actor는 획이 끝날 때 한 번에 만들고 지운다.
class FoliageStrokeActors {
public:
    explicit FoliageStrokeActors(World& world) noexcept;
    ROCKS_FOLIAGETOOLS_API ~FoliageStrokeActors() noexcept;

    FoliageStrokeActors(const FoliageStrokeActors&) = delete;
    FoliageStrokeActors& operator=(const FoliageStrokeActors&) = delete;

    // cell의 묶음에 놓은 instances마다 type의 미리보기를 놓는다. 오류: 칸이 없음, 할당 실패,
    // Spawn의 오류. 놓다 실패하면 앞의 것은 남고 Restore가 없앤다.
    Result<void> Show(ObjectHandle cell, uint32 block, TypeId type,
                      Span<const FoliageInstance> instances) noexcept;

    // key의 미리보기를 place(월드)로 옮긴다. 없으면 아무 일도 하지 않는다. 오류: Actor를 옮기지
    // 못함.
    Result<void> Place(const FoliageInstanceKey& key, const Transform& place) noexcept;

    // key의 미리보기를 없앤다. 없으면 아무 일도 하지 않는다.
    void Drop(const FoliageInstanceKey& key) noexcept;

    // 지운 식생의 Actor를 숨긴다. 획이 끝날 때까지 Outliner에도 나오지 않는다. 사용자가 이미 숨긴
    // 것이면 그 사실을 기억한다. 오류: 할당 실패.
    Result<void> Hide(ObjectHandle actor) noexcept;

    // 미리보기를 모두 없애고 숨긴 것을 다시 보인다. 여러 번 불러도 된다.
    void Restore() noexcept;

private:
    struct Hidden {
        ObjectHandle actor;
        // 획 전부터 숨어 있었는지다.
        bool wasHidden = false;
    };

    World* world_;
    HashMap<FoliageInstanceKey, ObjectHandle> previews_{FoliageAllocator()};
    Array<Hidden> hidden_{FoliageAllocator()};
};

} // namespace rocks
