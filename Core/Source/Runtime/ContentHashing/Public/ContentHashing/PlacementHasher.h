#pragma once

#include <Base/Types.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Transform.h>

namespace rocks {

// 놓은 자리(위치·회전·크기)의 목록을 해시한다(Docs/Design/Ignis 14.8.12절). 인스턴스를 더하거나
// 빼거나 옮겼는지를 저장한 값과 견주는 데 쓴다. 수와 순서, 값이 모두 같아야 같은 해시다. −0은 +0과
// 같다. 회전은 준 성분 그대로다: 같은 회전이라도 부호가 다르면 다른 값이다.
//
// 사용 예:
//   PlacementHasher hasher;
//   for (const Transform& placed : transforms) { hasher.Add(placed); }
//   const ContentHash hash = hasher.Finish();
//
// 한 객체를 여러 스레드가 동시에 쓰지 않는다.
class ROCKS_CONTENTHASHING_API PlacementHasher {
public:
    PlacementHasher() noexcept : PlacementHasher(ContentHash{}) {
    }

    // base를 앞에 둔다. 다른 목록의 해시에 이 목록을 이을 때 쓴다.
    explicit PlacementHasher(const ContentHash& base) noexcept;

    void Add(const Transform& placed) noexcept {
        Add(placed.translation, placed.rotation, placed.scale);
    }

    // rotation은 단위 길이가 아니어도 된다.
    void Add(const Vec3d& position, const Quatd& rotation, const Vec3d& scale) noexcept;

    // 더한 것의 해시다. 한 번만 부른다.
    ContentHash Finish() noexcept;

private:
    // 자리 하나의 실수(double) 수다.
    static constexpr usize Reals = 10;
    // 모았다가 한꺼번에 해시하는 자리의 수다. 해시가 여러 덩이를 나란히 계산할 만큼 둔다.
    static constexpr usize BatchPlacements = 200;

    void Flush() noexcept;

    ContentHasher hasher_;
    uint8 pending_[BatchPlacements * Reals * sizeof(double)];
    usize pendingBytes_ = 0;
    uint64 count_ = 0;
};

} // namespace rocks
