#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class MessageLogListing;

// 메시지 목록(MessageLogListView)이 보일 listing을 정하는 쪽이다. listing 하나만 보이는 화면은
// Listing과 Version만 구현한다.
//
// 사용 예:
//   class StatsSource final : public MessageLogListSource {
//       MessageLogListing* Listing() const noexcept override { return listing_; }
//       uint64 Version() const noexcept override { return 1; }
//   };
//
// 수명: 목록에 단 동안 산다(먼저 사라지면 SetSource(nullptr)로 뗀다). UI 스레드에서만 부른다.
class MessageLogListSource {
public:
    virtual ~MessageLogListSource() = default;

    // 보일 listing이다. 없으면 null이다.
    virtual MessageLogListing* Listing() const noexcept = 0;
    // 보일 listing이 바뀔 때마다 오르는 값이다(1부터 — listing의 내용은 listing의 Version이
    // 알린다). 0은 고른 것이 낡았다는 뜻이다. 목록은 Listing을 쓰지 않고 먼저 Update를 부른다.
    virtual uint64 Version() const noexcept = 0;

    // 낡은 고름을 다시 정한다. 목록이 다시 짓기 전에 부른다. 목록의 함수를 부르지 않는다.
    virtual void Update() noexcept {
    }
};

} // namespace rocks::editor
