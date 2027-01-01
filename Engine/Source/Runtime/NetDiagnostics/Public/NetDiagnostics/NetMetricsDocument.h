#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::net {

// 서버가 바뀔 때마다 통째로 다시 쓰는 파일 하나의 내용이다(Docs/Design/GameNetworking 7.58절).
// 게임 스레드가 값을 복사해 담고, 글은 지표를 쓰는 스레드가 만든다.
//
// 사용 예:
//   class LevelsDocument final : public NetMetricsDocument {
//   public:
//       Result<void> Write(StringBuilderBase& out) const noexcept override {
//           return WriteNetLevelRoster(roster, out);
//       }
//       NetLevelRoster roster;
//   };
//   auto made = UniquePtr<LevelsDocument>::TryMake(NetAllocator());
//   metrics.PostLevels(Move(made.Value()));
class NetMetricsDocument {
public:
    virtual ~NetMetricsDocument() noexcept = default;

    // 지표를 쓰는 스레드에서 부른다. 담아 둔 값만 읽는다. 쓰지 못했으면 다시 부른다. 오류:
    // OutOfMemory면 뒤에 다시 하고, 다른 오류면 이 내용을 버린다.
    virtual Result<void> Write(StringBuilderBase& out) const noexcept = 0;
};

} // namespace rocks::net
