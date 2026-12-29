#pragma once

#include <Audio/ControlModulationMath.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>

namespace rocks::editor {

struct ControlPatchInputState;

// patch 입력의 제목이다(Docs/Design/AudioSystem 3.65.4·3.66.3절): "{버스}: {가로} to {세로}". 외부
// 곡선을 쓰면 그 이름을 붙인다.
Text ControlPatchTitle(const ControlPatchInputState& state) noexcept;

// 제목과 판독이 따르는 이름과 매개변수를 기억해, 바뀐 프레임에만 글자를 다시 만들게 한다. 곡선
// 차트와 곡선 편집기가 함께 쓴다.
//
// 사용 예:
//   auto changed = caption.Update(state);
//   if (changed && changed.Value()) { (void)chart->SetTitle(ControlPatchTitle(state)); }
class ControlPatchCaption final {
public:
    explicit ControlPatchCaption(Allocator& allocator) noexcept;

    // state를 기억한다. 앞과 다르면 참이다. 오류: 할당 실패(앞 값을 둔다).
    Result<bool> Update(const ControlPatchInputState& state) noexcept;
    // 제목을 보이지 못했다. 다음 Update가 참이다.
    void Forget() noexcept;

    // 축의 매개변수다. 없으면 null이고, 그때는 정규화 값만 보인다.
    const audio::ControlParameterValues* Input() const noexcept {
        return input_ ? &input_.Value() : nullptr;
    }

    const audio::ControlParameterValues* Output() const noexcept {
        return output_ ? &output_.Value() : nullptr;
    }

private:
    String key_;
    String next_;
    Optional<audio::ControlParameterValues> input_;
    Optional<audio::ControlParameterValues> output_;
    bool known_ = false;
};

} // namespace rocks::editor
