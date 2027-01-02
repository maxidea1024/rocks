#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <SkeletonView/SkeletonItemRef.h>

namespace rocks::editor {

class SkeletonModel;

// Skeleton 트리 행의 키다(Docs/Design/MeshEditor 17.4절). 항목 번호는 모델을 다시 만들면 달라지므로
// 종류와 이름(더한 행은 번호)마다 바뀌지 않는 키를 준다. 그래서 펼침과 목록의 선택이 모델이 바뀐
// 뒤에도 남는다. 소유 스레드 전용이다.
//
// 사용 예:
//   ROCKS_RETURN_IF_ERROR(keys.Assign(model));
//   const uint32 item = keys.ItemOf(keys.KeyOf(3)); // 3
class ROCKS_SKELETONVIEW_API SkeletonTreeKeys final {
public:
    explicit SkeletonTreeKeys(Allocator& allocator) noexcept
        : serials_(allocator), keys_(allocator), items_(allocator) {
    }

    SkeletonTreeKeys(const SkeletonTreeKeys&) = delete;
    SkeletonTreeKeys& operator=(const SkeletonTreeKeys&) = delete;

    // model의 항목에 키를 준다. 앞에 본 이름은 앞의 키를 받는다. 오류: 할당 실패(어느 항목에도 키가
    // 없다).
    Result<void> Assign(const SkeletonModel& model) noexcept;

    // 항목의 키다. item은 Assign한 모델의 번호다. 그런 항목이 없거나 Assign이 실패했으면 0이고,
    // 0은 어느 항목의 키도 아니다.
    uint64 KeyOf(uint32 item) const noexcept {
        return item < keys_.Size() ? keys_[item] : 0;
    }

    // 키의 항목 번호다(지금 모델에 없으면 NoSkeletonItem).
    uint32 ItemOf(uint64 key) const noexcept;

private:
    Result<void> AssignAll(const SkeletonModel& model) noexcept;

    // 이름마다의 번호다. 창이 사는 동안 늘기만 한다.
    HashMap<Name, uint32> serials_;
    Array<uint64> keys_;
    HashMap<uint64, uint32> items_;
};

} // namespace rocks::editor
