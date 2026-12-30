#pragma once

#include "ControlRigAttributes.h"
#include "ControlRigNodeSettings.h"
#include "ControlRigNodeShared.h"

#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <AnimationRuntime/CurveSet.h>
#include <Base/Types.h>
#include <ControlRig/ControlRigInstance.h>
#include <ControlRig/RigDebugOutput.h>
#include <ControlRig/RigPoseTransfer.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

// 노드의 갱신이 모은, 다음 실행에 줄 것이다(Docs/Design/ControlRig 11.8절).
struct ControlRigPending {
    double deltaSeconds = 0.0;
    double worldSeconds = 0.0;
    // 한동안 돌지 않았거나 순간 이동했다. 프레임을 잇는 상태를 처음부터 한다.
    bool isInterrupted = false;
    // 변수와 컨트롤까지 처음으로 되돌린다.
    bool isReset = false;
};

// 실행 한 번에 줄 것이다. 참조와 Span은 부르는 동안만 유효하다.
struct ControlRigRun {
    const ControlRigNodeSettings& settings;
    const ControlRigNodeShared& shared;
    // 가중을 뺀 핀의 값이다.
    Span<const AnimationValueSlot> pins;
    ControlRigPending pending;
    Transform3d rigToWorld;
    // pose에 값이 있는 본이다.
    Span<const uint16> bones;
    // 입력이고, 결과가 된다.
    Span<Transform3f> pose;
    CurveSet& curves;
    // 입력이고, 결과가 된다.
    AnimationAttributeSet& attributes;
    // rig가 쓴 속성을 섞는 방식이다. nullptr이면 모두 Blend다.
    const AnimationAttributeBlendModeTable* attributeModes = nullptr;
    // 거짓이면 curves를 읽지도 쓰지도 않는다.
    bool evaluatesCurves = true;
    float weight = 1.0f;
    // weight가 1보다 작을 때 쓰는 자리다. 크기는 pose와 같다.
    Span<Transform3f> work;
    RigDebugOutput* debug = nullptr;
    // World의 충돌을 묻는 상대다(17장).
    const CollisionQuery* collision = nullptr;
    // 쓸 수 없는 컨트롤의 핀을 로그에 적는다.
    bool reportsProblems = false;
};

struct ControlRigRunResult {
    // 입력을 그대로 둔 까닭이다(영어의 정적 글자). 결과를 썼으면 nullptr이다.
    const char* restReason = nullptr;
    uint32 failureCount = 0;
    uint32 changedBoneCount = 0;
    // 유한하지 않은 것을 버렸다.
    bool isRejected = false;
    // pending.isReset을 했거나 할 것이 없었다.
    bool isResetDone = true;
};

// rig 인스턴스 하나와 메시의 pose, 커브를 잇는다(Docs/Design/ControlRig 11.8절의 평가 3–9).
class ControlRigPlayer {
public:
    explicit ControlRigPlayer(Allocator& allocator) noexcept
        : rig_(allocator), transfer_(allocator), curves_(allocator), attributes_(allocator),
          builtPins_(allocator) {
    }

    // shared의 rig는 비어 있지 않아야 한다. 오류: OutOfMemory.
    Result<void> Bind(const ControlRigNodeSettings& settings,
                      const ControlRigNodeShared& shared) noexcept;

    // 오류: 속성이나 커브를 더할 메모리가 없음. 그 밖의 실패는 결과의 restReason이고 입력은
    // 그대로다.
    Result<ControlRigRunResult> Run(const ControlRigRun& run) noexcept;

    // 다음 Run의 결과가 source와 같게 한다. 오류: OutOfMemory. 그때는 다시 옮길 때까지 쓰지 않는다.
    Result<void> CopyFrom(const ControlRigPlayer& source) noexcept;

    ControlRigInstance& Rig() noexcept {
        return rig_;
    }

    const ControlRigInstance& Rig() const noexcept {
        return rig_;
    }

private:
    // rig의 커브 하나다.
    struct RigCurve {
        uint32 element = 0;
        Name name;
        // 입력에서 넣은 값이다.
        float given = 0.0f;
        bool isGiven = false;
    };

    // 거짓이면 유한하지 않은 핀이 있다. rebuildsRig인 변수가 바뀌었으면 만들기를 요청한다.
    bool SetVariables(const ControlRigRun& run) noexcept;
    void RequestRebuild(const ControlRigRun& run, const RigVariablePinSettings& pin) noexcept;
    // 만든 rig의 본과 커브를 찾는다. 오류: OutOfMemory.
    Result<void> FindElements(const ControlRigRun& run) noexcept;
    bool SetControls(const ControlRigRun& run) noexcept;
    void ReportControl(const RigControlPinSettings& control, ErrorCode error) const noexcept;
    void ReadCurves(const ControlRigRun& run) noexcept;
    Result<void> WriteCurves(const ControlRigRun& run, ControlRigRunResult& result) noexcept;
    void WritePose(const ControlRigRun& run, ControlRigRunResult& result) noexcept;

    ControlRigInstance rig_;
    RigPoseTransfer transfer_;
    // 아래는 이 번호의 만들기에 맞는다.
    uint64 serial_ = 0;
    Array<RigCurve> curves_;
    ControlRigAttributes attributes_;
    // 마지막으로 만들 때의 핀이다. rebuildsRig인 변수의 칸만 본다.
    Array<AnimationValueSlot> builtPins_;
    // 쓸 수 없다고 알린 컨트롤의 핀이다. settings.controls의 차례로 비트 하나씩이다.
    uint64 reportedControls_ = 0;
};

} // namespace rocks
