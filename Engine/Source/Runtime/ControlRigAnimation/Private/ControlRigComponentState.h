#pragma once

#include "ControlRigDebugRecorder.h"
#include "ControlRigInputWriter.h"
#include "ControlRigLinkTable.h"
#include "ControlRigMeshRows.h"
#include "ControlRigReferenceMesh.h"
#include "ControlRigTickOrder.h"

#include <Base/Types.h>
#include <ControlRig/ControlRigInstance.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// 한 프레임의 어디인지다(Docs/Design/ControlRig 12.3절). 밖에서 부른 함수가 해도 되는 일을 정한다.
enum class ControlRigRunPhase : uint8 {
    Idle,
    BeforeConstruction,
    AfterConstruction,
    BeforeSolve,
    AfterSolve,
    // 알리는 중이 아니거나 출력을 쓰는 중이다.
    Working
};

// 출력을 쓸 차례다.
struct ControlRigOutputOrder {
    uint32 link = 0;
    // 부착 조상의 수다. 인스턴스는 모든 컴포넌트보다 뒤다.
    uint32 depth = 0;
};

// ControlRigComponent의 실행 상태다.
struct ControlRigComponentState {
    explicit ControlRigComponentState(Allocator& allocator) noexcept
        : rig(allocator), links(allocator), meshes(allocator), reference(allocator),
          order(allocator), inputs(allocator), outputs(allocator), inputComponents(allocator),
          outputComponents(allocator), posedMeshes(allocator), readers(allocator),
          curves(allocator), recorder(allocator) {
    }

    ControlRigInstance rig;
    ControlRigLinkTable links;
    // 스켈레탈 메시와 주고받는 본과 커브다.
    ControlRigMeshRows meshes;
    ControlRigReferenceMesh reference;
    ControlRigTickOrder order;

    ControlRigRunPhase phase = ControlRigRunPhase::Idle;
    // data_가 바뀌었다. 돌기 전에 연결한다.
    bool needsBind = false;
    // links_가 바뀌었다. 표를 처음부터 다시 만든다.
    bool needsLinks = true;
    // meshLinks_가 바뀌었다.
    bool needsMeshLinks = true;
    // 도는 중에 만들기를 요청했다. 다음 프레임에 한다.
    bool wantsConstruction = false;
    // 입력이 그대로여도 다음에는 풀어야 한다(12.5절).
    bool needsSolve = true;
    // 계층에 온전히 푼 결과가 있다.
    bool isSolved = false;
    // 쉬지 못하는 rig라고 알렸다. 다시 연결하면 지운다.
    bool hasReportedNoRest = false;
    // 마지막으로 풀 때의 이 컴포넌트의 자리다.
    Transform3d solvedPlace;
    // 돌 수 없던 프레임이 있었다.
    bool isInterrupted = true;
    // 도는 중에 rig를 놓았거나 등록을 풀었거나 잇기를 바꿨다. 남은 일을 하지 않는다.
    bool isStopped = false;
    // 메모리가 모자라 돌지 못했다고 알렸다. 다시 돌면 지운다.
    bool hasReportedMemory = false;

    // 이번 실행에서 앞의 그림을 지웠다.
    bool isRecording = false;
    // recorder에 마지막 풀이가 그린 것이 있다. 그리지 않은 것도 있는 것이다.
    bool isRecorded = false;
    // 마지막 풀이에서 난 노드의 오류의 수다.
    uint32 failureCount = 0;

    // 아래는 작업 버퍼다.
    Array<ControlRigElementInput> inputs;
    Array<ControlRigOutputOrder> outputs;
    Array<ObjectHandle> inputComponents;
    Array<ObjectHandle> outputComponents;
    Array<ObjectHandle> posedMeshes;
    Array<ObjectHandle> readers;
    Array<ControlRigCurveInput> curves;

    ControlRigDebugRecorder recorder;
};

} // namespace rocks::detail
