#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct StreamingSource;

// 셀 스트리밍 소스를 내는 쪽이다(UE IWorldPartitionStreamingSourceProvider — Docs/Design/
// WorldStreaming 2.6.2절). World::AddStreamingSourceProvider로 등록하면 스트리밍 판정마다
// 불린다. World의 게임 스레드에서 불린다.
//
// 사용 예:
//   Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override {
//       StreamingSource source(out.GetAllocator());
//       source.location = position_;
//       return out.TryPushBack(Move(source));
//   }
ROCKS_INTERFACE(NativeOnly)
class ROCKS_WORLD_API IStreamingSourceProvider {
    ROCKS_GENERATED_BODY()

public:
    // 이번 프레임의 소스를 out 끝에 더한다. 낼 것이 없으면 아무것도 더하지 않고 성공이다. World
    // 구조(Spawn·파괴·제공자 등록)를 바꾸지 않는다. 오류(할당 실패)면 이번 판정을 건너뛴다.
    virtual Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept = 0;

    // 이 제공자를 가진 World 객체다(진단 이름). 객체가 끝나면 World가 제공자를 더 부르지 않는다.
    // World 객체가 아니면 null이다.
    virtual ObjectHandle StreamingSourceOwner() const noexcept = 0;

    // 플레이어가 보는 자리를 내는 제공자인지다(PlayerController). ReplacesPlayerViews인 제공자가
    // 있는 동안 World가 부르지 않는다.
    virtual bool IsPlayerView() const noexcept {
        return false;
    }

    // 참인 동안 이 제공자가 플레이어 제공자를 대신한다(Docs/Design/WorldStreaming WSD22 — UE는
    // Simulate 중에 PlayerController의 소스를 쓰지 않는다). 컴포넌트 같은 다른 제공자는 그대로다.
    // 편집기가 도는 게임을 제 카메라로 볼 때 쓴다. 소스를 모을 때마다 다시 묻는다.
    //
    // 사용 예:
    //   bool ReplacesPlayerViews() const noexcept override { return viewport_->IsEjected(); }
    virtual bool ReplacesPlayerViews() const noexcept {
        return false;
    }

protected:
    ~IStreamingSourceProvider() = default;
};

} // namespace rocks
