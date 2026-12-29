#pragma once

#include <Animation/AnimationAttributeBlendMode.h>
#include <AnimationRuntime/Attributes/AnimationAttributeKey.h>
#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <Base/Types.h>
#include <ControlRig/RigAttributeAccess.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

namespace rocks {

class AnimationAttributeBlendModeTable;

// rig의 노드가 읽고 쓰는 pose의 속성이다(Docs/Design/ControlRig 17.7절). 쓴 것은 작업 사본에 두고
// Finish에서 낸다. 이벤트가 도중에 멈추면 Finish를 부르지 않으므로 입력이 그대로 남는다.
//
// 사용 예:
//   attributes.Begin(channels.attributes, modes);
//   input.attributes = &attributes;
//   ... rig의 이벤트를 실행한다 ...
//   if (auto written = attributes.Finish(bones, weight); !written) { ... }
class ControlRigAttributes final : public RigAttributeAccess {
public:
    explicit ControlRigAttributes(Allocator& allocator) noexcept
        : allocator_(&allocator), work_(allocator), previous_(allocator) {
    }

    // pose는 입력이고 Finish가 결과로 바꾼다. 두 인자는 Finish가 끝나거나 다시 Begin을 부를 때까지
    // 유효해야 하고, 그동안 pose를 바꾸지 않는다. modes가 nullptr이면 쓰는 속성은 모두 Blend다.
    void Begin(AnimationAttributeSet& pose, const AnimationAttributeBlendModeTable* modes) noexcept;

    // 쓴 속성을 weight만큼 입력과 섞어 pose에 낸다. 쓰지 않은 속성은 bit까지 그대로다. bones에
    // 없는 본에 쓴 것은 버린다. bones는 오름차순이고 weight는 0보다 크다. 오류: 할당 실패. 그때
    // pose는 그대로다.
    Result<void> Finish(Span<const uint16> bones, float weight) noexcept;

    bool Read(uint32 bone, Name name, const RigValueSlot& value) const noexcept override;
    bool ReadText(uint32 bone, Name name, StringView& text) const noexcept override;
    Result<void> Write(uint32 bone, Name name, const RigValueView& value) noexcept override;
    Result<void> WriteText(uint32 bone, Name name, StringView text) noexcept override;

private:
    const AnimationAttributeSet& Current() const noexcept {
        return hasWork_ ? work_ : *pose_;
    }

    Result<void> Set(uint32 bone, Name name, const AnimationAttributeValue& value) noexcept;

    Allocator* allocator_;
    AnimationAttributeSet* pose_ = nullptr;
    const AnimationAttributeBlendModeTable* modes_ = nullptr;
    // 처음 쓸 때 입력을 옮긴다. hasWork_일 때만 뜻이 있다.
    AnimationAttributeSet work_;
    // 앞에 쓴 실행의 작업 사본이다. 프레임마다 같은 글을 쓰는 rig가 할당하지 않게 한다.
    AnimationAttributeSet previous_;
    bool hasWork_ = false;
};

} // namespace rocks
