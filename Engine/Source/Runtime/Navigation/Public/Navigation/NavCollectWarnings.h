#pragma once

#include <Core/Containers/HashSet.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// navigation 수집 Warning을 남긴 대상(컴포넌트) 집합이다(Docs/Design/Navigation 4.10절 NV4a3b —
// 증분 빌드는 같은 대상을 자주 다시 모으므로 대상마다 처음 한 번만 남긴다). CollectNavElements에
// 넘기면 그 수집의 대상별 Warning을 거른다. 집합은 NavigationAllocator를 쓴다.
//
// 사용 예:
//   NavCollectWarnings warnings;
//   (void)CollectNavElements(world, physics, areas, handles, geometry, &warnings);
//
// 스레드: 한 스레드 전용이다(수집과 같은 게임 스레드).
class ROCKS_NAVIGATION_API NavCollectWarnings {
public:
    NavCollectWarnings() noexcept;

    // target의 Warning을 남길지다: 처음이면 기록하고 참, 이미 남겼으면 거짓이다. 기록에 실패하면
    // (할당 실패) 참이다(Warning을 잃지 않는다 — 다음에도 남을 수 있다).
    bool MarkWarned(ObjectHandle target) noexcept;

    // target의 Warning을 이미 남겼는지다.
    bool HasWarned(ObjectHandle target) const noexcept;

    // 기록을 모두 지운다(World가 바뀔 때).
    void Clear() noexcept;

private:
    HashSet<ObjectHandle> warned_;
};

} // namespace rocks
