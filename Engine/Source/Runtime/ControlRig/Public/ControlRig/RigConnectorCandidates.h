#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

// 커넥터 하나를 이을 수 있는 요소들이다(Docs/Design/ControlRig 18.8절). 편집기가 규칙을 지난 것을
// 넣어 ControlRigInstance::Connect에 주면, 모듈의 그래프가 후보를 빼거나 기본 대상을 고른다.
//
// 사용 예:
//   RigConnectorCandidates candidates(allocator);
//   candidates.Begin(connector);
//   for (uint32 element = 0; element < hierarchy.ElementCount(); ++element) {
//       if (auto added = candidates.Add(element); !added) { return added; }
//   }
//   const RigExecuteResult ran = rig.Connect(candidates, input);
class ROCKS_CONTROLRIG_API RigConnectorCandidates {
public:
    struct Candidate {
        // RigHierarchy의 요소다.
        uint32 element = 0;
        // 그래프가 적은, 이것을 뺀 까닭이다.
        Name message;
        bool isDiscarded = false;
        bool isDefault = false;
    };

    explicit RigConnectorCandidates(Allocator& allocator) noexcept;

    // 비우고 connector의 후보를 받는다. 모듈 rig 안의 짧은 이름이다.
    void Begin(Name connector) noexcept;

    // 요소의 번호가 커지는 차례로 넣는다(ROCKS_ASSERT). 오류: OutOfMemory.
    Result<void> Add(uint32 element) noexcept;

    Name Connector() const noexcept {
        return connector_;
    }

    // 뺀 것까지 모두다. 요소의 번호 차례다.
    Span<const Candidate> All() const noexcept {
        return candidates_.View();
    }

    // 빼지 않은 것의 수다.
    uint32 RemainingCount() const noexcept {
        return remainingCount_;
    }

    // 기본 대상인 요소다. 고른 차례다.
    Span<const uint32> Defaults() const noexcept {
        return defaults_.View();
    }

    // 후보를 뺀다. 기본 대상이었으면 그것도 아니게 된다. 거짓이면 남은 후보가 아니다.
    bool Discard(uint32 element, Name message) noexcept;

    void ClearDefaults() noexcept;

    // 기본 대상을 더한다. 이미 기본 대상이면 그대로다. 오류: NotFound(남은 후보가 아니다),
    // OutOfMemory.
    Result<void> AddDefault(uint32 element) noexcept;

private:
    // 남은 후보가 아니면 nullptr이다.
    Candidate* FindRemaining(uint32 element) noexcept;

    Name connector_;
    Array<Candidate> candidates_;
    Array<uint32> defaults_;
    uint32 remainingCount_ = 0;
};

} // namespace rocks
