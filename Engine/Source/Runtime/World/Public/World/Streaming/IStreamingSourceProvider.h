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

protected:
    ~IStreamingSourceProvider() = default;
};

} // namespace rocks
