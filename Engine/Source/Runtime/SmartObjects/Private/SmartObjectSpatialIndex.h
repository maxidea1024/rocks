#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <SpatialIndex/LooseOctree.h>

namespace rocks {

// 객체의 월드 상자로 후보를 찾는 색인이다(SMOD6). 값은 객체의 저장소 자리 번호다.
//
// 스레드: World의 게임 스레드 전용이다.
class SmartObjectSpatialIndex {
public:
    explicit SmartObjectSpatialIndex(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    // 객체를 넣기 전에 한 번 부른다. 오류: LooseOctree::TryCreate의 오류.
    Result<void> Initialize() noexcept;

    // local을 transform으로 옮긴 상자로 넣는다. 오류: InvalidArgument(상자가 유한하지 않다), 할당
    // 실패.
    Result<spatial::SpatialProxyHandle> Add(uint32 object, const Box<double>& local,
                                            const Transform& transform) noexcept;
    Result<void> Move(spatial::SpatialProxyHandle proxy, const Box<double>& local,
                      const Transform& transform) noexcept;
    void Remove(spatial::SpatialProxyHandle proxy) noexcept;

    // box와 상자가 겹치는 객체의 자리 번호를 out 뒤에 더한다. 순서는 정하지 않는다.
    Result<void> Find(const Box<double>& box, Array<uint32>& out) const noexcept;

    void Maintain() noexcept;

private:
    Allocator& allocator_;
    Optional<spatial::LooseOctree> octree_;
};

} // namespace rocks
