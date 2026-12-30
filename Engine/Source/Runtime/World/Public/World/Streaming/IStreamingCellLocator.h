#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 자리에서 스트리밍 셀을 찾는 쪽이다. WorldStreamingSubsystem이 구현하고
// World::SetStreamingCellLocator로 단다. 쓰는 쪽은 World::AppendStreamingCellLevels를 부른다.
// World의 게임 스레드에서 불린다.
class IStreamingCellLocator {
public:
    // place의 발밑에 있을 수 있는 셀 가운데 지금 올라 있는 것의 Level을 out 끝에 더한다. place는
    // 유한하다. 오류는 할당 실패뿐이고, 그때는 더한 것을 모두 뺀다.
    virtual Result<void> AppendCellLevelsAt(const Vec3d& place,
                                            Array<ObjectHandle>& out) const noexcept = 0;

protected:
    ~IStreamingCellLocator() = default;
};

} // namespace rocks
