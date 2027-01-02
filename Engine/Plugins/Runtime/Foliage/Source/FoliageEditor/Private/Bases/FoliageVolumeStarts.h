#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Search/FoliageRowKey.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// Transaction을 열 때 있던 식생 볼륨이다(Docs/Design/Foliage 13.9절). 닫을 때 지워진 볼륨을 찾아
// 그것이 심은 식생도 지우게 한다.
//
// 사용 예:
//   if (auto read = starts.Read(world); !read) { return; } // 열 때
//   auto found = starts.AppendGoneRows(world, touched, plan.goneVolumes); // 닫을 때
//
// 스레드: World의 게임 스레드 전용이다.
class FoliageVolumeStarts {
public:
    // 지금 있는 볼륨으로 바꾼다. 오류(비어 있다): 할당 실패.
    Result<void> Read(World& world) noexcept;

    void Clear() noexcept {
        starts_.Clear();
    }

    // 지워진 볼륨을 가리키는 칸의 볼륨 표의 줄을 out 뒤에 붙인다. touched는 Transaction이 건드린
    // 객체다. 거기 없는 것은 레벨을 내린 것이라 지운 것이 아니다. 같은 엔티티 번호로 다시 만든
    // 볼륨의 줄도 들지 않는다. 오류: 할당 실패.
    Result<void> AppendGoneRows(World& world, const HashSet<ObjectHandle>& touched,
                                Array<FoliageRowKey>& out) const noexcept;

private:
    struct Start {
        ObjectHandle volume;
        // World 안의 엔티티 번호다. 지운 뒤에는 읽을 수 없다.
        Guid entity{};
    };

    Array<Start> starts_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
