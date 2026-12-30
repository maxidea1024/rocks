#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <WorldConditions/WorldConditionTemplate.h>

namespace rocks {

// 식 하나를 쓰는 곳 하나의 캐시와 조건 상태다(Docs/Design/SmartObject 2.5절).
// WorldConditionState가 강하게, WorldConditionInvalidator가 약하게 가리킨다. 힙에 있어 상태 객체를
// 옮겨도 주소가 같다.
class WorldConditionStateMemory {
public:
    struct Item {
        // 뒤집기를 적용한 캐시다. 없으면 다음 평가가 조건을 부른다.
        Optional<bool> cached;
        // Invalidate가 올린다. 평가하는 동안 바뀌었으면 그 답을 캐시하지 않는다.
        uint32 generation = 0;
    };

    WorldConditionStateMemory(Allocator& allocator,
                              SharedPtr<const WorldConditionTemplate> query) noexcept;
    ~WorldConditionStateMemory() noexcept;
    WorldConditionStateMemory(const WorldConditionStateMemory&) = delete;
    WorldConditionStateMemory& operator=(const WorldConditionStateMemory&) = delete;

    // 비지 않은 query의 memory를 만들고 조건 상태를 생성한다. 오류: 할당 실패.
    static Result<SharedPtr<WorldConditionStateMemory>>
    Make(SharedPtr<const WorldConditionTemplate> query, Allocator& allocator) noexcept;

    // 조건 index의 상태다. 상태가 없는 조건이면 nullptr이다.
    void* StateOf(usize index) noexcept;

    // 조건 index와 식 전체의 캐시를 지운다.
    void Invalidate(usize index) noexcept;
    // 모든 캐시를 지운다.
    void ClearCache() noexcept;

    const WorldConditionTemplate& Query() const noexcept {
        return *query_;
    }

    Array<Item> items;
    Optional<bool> cachedResult;
    // 어느 조건이든 무효화될 때 올린다.
    uint32 generation = 0;
    bool active = false;
    // 조건의 콜백을 부르는 중이다.
    bool calling = false;
    // 가진 상태가 없어졌다. 콜백을 부르는 쪽만 아직 쥐고 있다.
    bool released = false;

private:
    Allocator& allocator_;
    SharedPtr<const WorldConditionTemplate> query_;
    uint8* states_ = nullptr;
    bool constructed_ = false;
};

} // namespace rocks
