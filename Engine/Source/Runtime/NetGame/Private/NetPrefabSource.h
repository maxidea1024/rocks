#pragma once

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {
class PrefabArchetype;
class PrefabWorld;
} // namespace rocks

namespace rocks::net {

// 서버가 prefab으로 만든 Actor를 이쪽에서 만들 때 원형을 주는 곳이다(Docs/Design/GameNetworking
// 6.59절). 게임에서는 NetPrefabStore가 에셋을 읽어 주고, 시험은 만들어 둔 원형을 준다.
class NetPrefabSource {
public:
    // prefab의 원형이다. 처음 묻는 것이면 읽기 시작한다. 받는 객체마다, 수신 단계마다 부르므로
    // 답을 아는 것은 표에서 한 번 찾고 끝난다.
    //
    // 오류: 읽는 중이면 NotReady, 쓸 수 없는 에셋이면 NotFound(한 번 알렸다. 다시 물어도 같다),
    // 다음에 다시 하면 될 수 있으면 OutOfMemory나 Busy.
    virtual Result<SharedPtr<const PrefabArchetype>> Find(const Guid& prefab) noexcept = 0;

    // 원형을 만들 곳이다. Find가 성공했으면 null이 아니다.
    virtual PrefabWorld* Prefabs() const noexcept = 0;

protected:
    ~NetPrefabSource() = default;
};

} // namespace rocks::net
