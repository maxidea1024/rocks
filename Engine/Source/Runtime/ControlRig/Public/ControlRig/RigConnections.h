#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigElementRef.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class RigHierarchy;

// 모듈 하나의 커넥터가 이은 요소들이다(Docs/Design/ControlRig 18.5절). 찾은 요소의 번호를
// 기억하므로 인스턴스마다 하나를 갖는다. RigExecuteInput::connections로 준다.
//
// 사용 예:
//   RigConnections connections(allocator);
//   const RigElementKey chest{RigElementKind::Socket, chestName};
//   if (auto added = connections.Add(rootName, Span<const RigElementKey>(&chest, 1)); !added) {
//       return added;
//   }
//   connections.Refresh(hierarchy);
class ROCKS_CONTROLRIG_API RigConnections {
public:
    explicit RigConnections(Allocator& allocator) noexcept;

    // targets는 전체 이름의 키다. isAfterConstruction이면 만들기가 끝난 뒤에만 이어져 있다. 오류:
    // InvalidArgument(빈 이름, 커넥터인 대상), AlreadyExists(이미 더한 커넥터), OutOfMemory.
    Result<void> Add(Name connector, Span<const RigElementKey> targets,
                     bool isAfterConstruction = false) noexcept;

    bool IsEmpty() const noexcept {
        return connections_.IsEmpty();
    }

    void Clear() noexcept;

    // 계층에서 번호를 다시 찾는다. 요소를 더하거나 뺀 뒤에 부른다. 부르지 않아도 답은 맞고 느릴
    // 뿐이다.
    void Refresh(const RigHierarchy& hierarchy) noexcept;

    // 만들기 이벤트를 도는 동안 거짓으로 둔다. 그동안 isAfterConstruction인 커넥터는 이은 것이 없는
    // 것과 같다. 처음에는 참이다.
    void SetConstructed(bool isConstructed) noexcept {
        isConstructed_ = isConstructed;
    }

    // 이었지만 만들기가 끝나지 않아 아직 읽을 수 없는 커넥터인지다.
    bool IsWaiting(Name connector) const noexcept;

    // connector가 이은 것이다. 없는 커넥터거나 아직 읽을 수 없으면 비어 있다. 계층에 없는 대상도
    // 들어 있다. 다음 Add까지 유효하다.
    Span<const RigElementRef> Targets(Name connector) const noexcept;

    // connector가 하나를 이었고 그 요소가 계층에 있으면 그 번호다. 아니면
    // RigHierarchy::NoElement다.
    uint32 Find(const RigHierarchy& hierarchy, Name connector) const noexcept;

    // source와 같게 한다. 자리가 남아 있으면 할당하지 않는다. 오류: OutOfMemory. 그때는 비어 있다.
    Result<void> CopyFrom(const RigConnections& source) noexcept;

private:
    struct Connection {
        Name connector;
        uint32 first = 0;
        uint32 count = 0;
        bool isAfterConstruction = false;
    };

    // 없으면 nullptr이다.
    const Connection* FindConnection(Name connector) const noexcept;

    // 커넥터는 모듈마다 몇 개뿐이라 차례로 찾는다.
    Array<Connection> connections_;
    Array<RigElementRef> targets_;
    bool isConstructed_ = true;
};

} // namespace rocks
