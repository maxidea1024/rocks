#pragma once

#include <Object/ObjectHandle.h>

// 회수 관찰자다(Docs/Design/ReclaimObserver.ko.md — UE FUObjectDeleteListener 대응). Registry가
// 표지한 객체(ObjectRegistry::WatchReclaim)를 회수하기 직전에 정확히 한 번 부른다. 쓰는 곳은 실행
// host(Sparks ScriptRuntime)다: 객체 밖에 둔 상태(스크립트 instance·연결 기록)를, 객체가 정상 종료
// 없이 GC로 회수될 때도 떼어 낸다.
namespace rocks {

class Object;
class ObjectRegistry;

// 사용 예:
//   class ScriptReclaim final : public ReclaimObserver {
//   public:
//       void OnObjectReclaimed(ObjectHandle handle, Object& object) noexcept override {
//           instances.DetachIfPresent(handle);
//       }
//   };
//
//   ScriptReclaim observer;
//   registry.SetReclaimObserver(access, &observer); // 표지보다 먼저
//   registry.WatchReclaim(access, actor);            // instance를 붙일 때
//   ...
//   registry.UnwatchReclaim(access, actor);          // 정상 Detach 뒤
//   registry.SetReclaimObserver(access, nullptr);    // 표지가 모두 풀린 뒤(아니면 Busy)
class ROCKS_OBJECTRUNTIME_API ReclaimObserver {
public:
    ReclaimObserver(const ReclaimObserver&) = delete;
    ReclaimObserver& operator=(const ReclaimObserver&) = delete;

    // 표지한 객체 하나를 회수하기 직전에 부른다(RO-D4·RO-D5). Registry 잠금 밖이고 회수를 부른
    // 스레드(소유 스레드 — Registry 소멸 때는 그 스레드)다. handle은 원래 세대 그대로이며 이미 살아
    // 있지 않다(그 handle로 하는 Registry 호출은 StaleHandle·Destroyed). object는 소멸 전이라
    // 필드를 읽을 수 있다. 다른 살아 있는 객체의 읽기·쓰기·통지 구독
    // 해제·WatchReclaim·UnwatchReclaim은 되고(종료 중의 WatchReclaim은 ShuttingDown), Collect·
    // DrainRetired는 Busy다. 같은 회수 묶음의 다른 객체도 UnwatchReclaim으로 떼면 그 콜백은 오지
    // 않는다. 실패를 돌려주지 않는다 — 원인은 관찰자가 로그로 남긴다.
    virtual void OnObjectReclaimed(ObjectHandle handle, Object& object) noexcept = 0;

protected:
    ReclaimObserver() noexcept = default;
    // Registry에 붙은 채 소멸하면 Fatal이다(RO-D1 — Shutdown의 회수가 해제된 관찰자를 부르게 된다).
    // 파생의 소멸자가 먼저 돌므로 파생은 소멸 전에 떼야 한다(SetReclaimObserver(access, nullptr)).
    ~ReclaimObserver();

private:
    friend class ObjectRegistry;

    // 붙은 Registry다(SetReclaimObserver·Registry 소멸자가 정한다).
    ObjectRegistry* registry_ = nullptr;
};

} // namespace rocks
