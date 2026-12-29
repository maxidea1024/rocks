#pragma once

#include "RigModuleNotice.h"

#include <Base/Types.h>
#include <ControlRig/ControlRigBones.h>
#include <ControlRig/ControlRigData.h>
#include <ControlRig/RigConnections.h>
#include <ControlRig/RigEvent.h>
#include <ControlRig/RigExecuteInput.h>
#include <ControlRig/RigExecuteResult.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigNodeFailure.h>
#include <ControlRig/RigProgramRunner.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

// 인스턴스 하나에서 조립 rig의 모듈들을 돈다(Docs/Design/ControlRig 18.7절). 모듈마다 실행기와
// 커넥터가 이은 것을 갖는다. 보통 rig면 비어 있다. 모듈의 번호는 ControlRigData::modules의 것이다.
class RigModuleRuns {
public:
    static constexpr uint32 NoModule = RigHierarchy::NoModule;

    explicit RigModuleRuns(Allocator& allocator) noexcept
        : allocator_(allocator), runs_(allocator), notices_(allocator) {
    }

    RigModuleRuns(const RigModuleRuns&) = delete;
    RigModuleRuns& operator=(const RigModuleRuns&) = delete;

    // 넷 모두 이것보다 오래 살고 옮기지 않아야 한다. base는 조립 rig 자신의 변수를 가진 실행기다.
    // 한 번만 부른다. 오류: OutOfMemory.
    Result<void> Create(const ControlRigData& rig, RigHierarchy& hierarchy, RigProgramRunner& base,
                        RigProgramRunner::Memory& memory) noexcept;

    bool IsEmpty() const noexcept {
        return runs_.IsEmpty();
    }

    uint32 Count() const noexcept {
        return static_cast<uint32>(runs_.Size());
    }

    RigProgramRunner& Runner(uint32 module) noexcept {
        return runs_[module]->runner;
    }

    const RigConnections& Connections(uint32 module) const noexcept {
        return runs_[module]->connections;
    }

    // 이벤트를 가진 모듈이 있는지다.
    bool HasEvent(RigEvent event, Name name) const noexcept;

    // 만들기를 시작한다. 모든 모듈이 아직 이어지지 않은 것이 된다. 상태와 오류의 기록도 비운다.
    void BeginConstruction() noexcept;

    // 이벤트 하나를 모든 모듈에서 차례로 돈다. 만들기 이벤트면 그 모듈의 커넥터를 잇고 에셋의
    // 요소를 먼저 넣는다. 받는 변수는 이벤트가 없는 모듈까지 옮긴다.
    //
    // input.maxInstructions는 밖에서 부른 실행 하나의 한도이고, result.instructionCount가 이미 쓴
    // 수다. 돈 것을 result에 더한다. 한도에 걸려 멈추면 그 모듈의 번호이고, 아니면 NoModule이다.
    // 만들기는 메모리가 모자라도 멈춘다(result.isOutOfMemory). 앞의 count개 모듈만 돈다.
    // only가 있으면 그 모듈의 그래프만 돌고, 변수는 똑같이 옮긴다.
    uint32 Execute(RigEvent event, Name name, const RigExecuteInput& input, uint32 count,
                   RigExecuteResult& result, uint32 only = NoModule) noexcept;

    // module의 Connect를 돈다. 이 모듈의 constructing(만들기 이벤트) 바로 앞까지 만든 채여야 한다.
    // 값은 Execute와 같다.
    uint32 Connect(uint32 module, RigEvent constructing, const RigExecuteInput& input,
                   RigExecuteResult& result) noexcept;

    // 만들기가 끝난 뒤에 부른다. bones는 메시의 뼈대이고 없으면 nullptr이다.
    void EndConstruction(const ControlRigBones* bones) noexcept;

    void InterruptState() noexcept;
    void ResetState() noexcept;

    // 변수를 기본값에 모듈 목록의 values를 얹은 값으로 되돌린다. 오류: OutOfMemory. 그때 앞의
    // 변수만 되돌아갔을 수 있다.
    Result<void> ResetVariables() noexcept;

    // 같은 자료로 만든 source와 같게 한다. 계층은 옮기지 않는다. 오류: OutOfMemory.
    Result<void> CopyFrom(const RigModuleRuns& source) noexcept;

    // 앞에서 가져간 뒤 module에서 새로 난 오류다. 다음 실행까지 유효하다.
    Span<const RigNodeFailure> TakeFailures(uint32 module) noexcept;

    // 만든 뒤로 알릴 일이다. 되풀이해 만들어도 같은 일은 한 번만 있다.
    Span<const RigModuleNotice> Notices() const noexcept {
        return notices_.View();
    }

private:
    enum class State : uint8 {
        // 아직 만들지 않았거나 이을 것이 없어 돌지 않는다.
        Resting,
        // 요소를 넣었고 Construction을 돈다.
        Built,
        // 모든 이벤트를 돈다.
        Ready
    };

    struct Run {
        explicit Run(Allocator& allocator) noexcept : runner(allocator), connections(allocator) {
        }

        RigProgramRunner runner;
        RigConnections connections;
        // 가져간 오류의 수다.
        usize takenFailures = 0;
        State state = State::Resting;
    };

    // 오류: OutOfMemory. 값은 모듈이 event를 돌 수 있는지다.
    Result<bool> Prepare(uint32 module, RigEvent event) noexcept;
    // 꼭 이어야 하는 커넥터가 모두 이어졌는지다. 아니면 알린다.
    bool IsConnected(uint32 module, bool isAfterConstruction) noexcept;
    // 모듈의 요소를 넣을 자리가 있는지다. 아니면 알린다.
    bool HasRoom(uint32 module) noexcept;
    // 끌고 있는 컨트롤이 module의 것인지다.
    bool IsDragged(uint32 module, Span<const Name> controls) const noexcept;
    // 거짓이면 명령의 한도를 넘었다.
    bool ReceiveVariables(uint32 module, uint64 maxInstructions, RigExecuteResult& result) noexcept;
    // 변수에 모듈 목록의 values를 넣는다.
    Result<void> GiveValues(uint32 module) noexcept;
    void Note(const RigModuleNotice& notice) noexcept;

    Allocator& allocator_;
    const ControlRigData* rig_ = nullptr;
    RigHierarchy* hierarchy_ = nullptr;
    RigProgramRunner* base_ = nullptr;
    Array<UniquePtr<Run>> runs_;
    Array<RigModuleNotice> notices_;
};

} // namespace rocks
