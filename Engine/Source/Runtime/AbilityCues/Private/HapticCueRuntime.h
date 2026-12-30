#pragma once

#include <AbilityCues/CueRuntimeElement.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks::detail {

// HapticCueElement의 실행 객체다.
class HapticCueRuntime final : public CueRuntimeElement {
public:
    HapticCueRuntime(AssetId effect, bool looping, String&& playbackTag,
                     Allocator& allocator) noexcept
        : effect_(effect), looping_(looping), playbackTag_(Move(playbackTag)),
          allocator_(&allocator) {
    }

    // 대상을 조종하는 플레이어가 이 컴퓨터에 없으면 아무것도 하지 않고 성공이다. 오류: 진동을 읽지
    // 못했으면 NotFound, 진동 커브의 잘못, 할당 실패.
    Result<void> Play(CuePlayContext& context) const noexcept override;

    bool NeedsPlace() const noexcept override {
        return false;
    }

private:
    AssetId effect_;
    bool looping_;
    String playbackTag_;
    Allocator* allocator_;
};

} // namespace rocks::detail
