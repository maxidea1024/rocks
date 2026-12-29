#pragma once

#include <AnimationGraph/AnimationReference.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

struct AnimationGraphTrace;

} // namespace rocks

namespace rocks::editor {

class AnimationGraphLiveNames;

// 없는 번호다.
inline constexpr uint32 NoAnimationGraphLiveIndex = NumericLimits<uint32>::Max();

// 관성 전이처럼 바로 끝난 전이를 강조하는 시간(초)이다.
inline constexpr double AnimationGraphEndedTransitionSeconds = 0.5;

// 도는 그래프 하나의 상태를 trace에서 옮겨 적은 것이다(Docs/Design/AnimationGraph 26.2절). trace의
// 포인터는 모은 자리에서만 쓸 수 있고, 화면은 다음 프레임에 이것을 본다. 번호는 그래프의 프로그램의
// 것이다. 문서의 노드와 잇는 일은 AnimationGraphLivePlan이 한다.
//
// 사용 예:
//   if (mesh.CollectAnimationTrace(role, trace)) { (void)frame.Read(trace, 0, names); }
struct AnimationGraphLiveFrame {
    // pose 노드 하나다.
    struct Pose {
        // 마지막 갱신에 돌았는지다. 아니면 나머지는 기본값이다.
        bool hasRun = false;
        // 주 그래프의 결과에서 차지하는 비율이다.
        float weight = 0.0f;
        // 자세 입력의 수와, 그 가운데 가중이 가장 큰 것이다. 입력이 둘 이상일 때만 채운다.
        uint32 inputCount = 0;
        uint32 topInput = NoAnimationGraphLiveIndex;
        float topInputWeight = 0.0f;
        // playbacks에서 가중이 가장 큰 재생이다. 재생하지 않으면 없다.
        uint32 playback = NoAnimationGraphLiveIndex;

        friend bool operator==(const Pose&, const Pose&) noexcept = default;
    };

    struct Playback {
        AnimationReferenceKind kind = AnimationReferenceKind::Clip;
        uint32 asset = 0;
        double position = 0.0;
        double length = 0.0;
        // 클립의 1초에 든 프레임 수다(ClipPlayback::sampleRate). 블렌드면 0이다.
        double frameRate = 0.0;
        float weight = 0.0f;
        // AnimationGraphLiveNames의 번호다. 혼자 갔으면 없다.
        uint32 syncGroup = NoAnimationGraphLiveIndex;
        bool leadsSync = false;
        bool followsComposition = false;
        Vec2d blendInput;
        Vec2d blendSmoothed;

        friend bool operator==(const Playback&, const Playback&) noexcept = default;
    };

    // 돈 상태 기계 하나다. state는 지금 상태나 분기점이다.
    struct Machine {
        uint32 machine = 0;
        uint32 state = 0;
        double seconds = 0.0;

        friend bool operator==(const Machine&, const Machine&) noexcept = default;
    };

    // 상태 기계 안에서 비율이 있는 상태 하나다.
    struct State {
        uint32 machine = 0;
        uint32 state = 0;
        float weight = 0.0f;

        friend bool operator==(const State&, const State&) noexcept = default;
    };

    // 강조할 전이 하나다. 상태 기계마다 같은 전이는 한 번만 있다. 섞기가 끝난 전이면 progress가
    // 없다.
    struct Transition {
        uint32 machine = 0;
        uint32 transition = 0;
        float level = 0.0f;
        Optional<float> progress;

        friend bool operator==(const Transition&, const Transition&) noexcept = default;
    };

    explicit AnimationGraphLiveFrame(Allocator& allocator) noexcept
        : poses(allocator), playbacks(allocator), machines(allocator), states(allocator),
          transitions(allocator) {
    }

    // trace.graphs[graph]를 옮겨 적는다. 갱신한 적이 없거나 마지막 갱신이 실패했거나 그런 그래프가
    // 없으면 비운다. 노드가 모두 돌지 않은 것과 구별한다. 배열은 다시 쓴다. 오류: 이름 읽기와
    // 할당의 오류. 실패하면 비운다.
    Result<void> Read(const AnimationGraphTrace& trace, uint32 graph,
                      AnimationGraphLiveNames& names) noexcept;

    void Clear() noexcept;

    friend bool operator==(const AnimationGraphLiveFrame&,
                           const AnimationGraphLiveFrame&) noexcept = default;

    // 보일 것이 있는지다. 거짓이면 나머지는 비어 있다.
    bool isValid = false;
    // 도는 프로그램이다.
    ContentHash program;
    // 도는 그래프의 경로다(AnimationTracedGraph::path). 그래프를 조작할 때 준다. 이름은 게임의
    // pool에 있으므로 글로 읽지 않는다.
    Name path;
    // 프로그램의 pose 노드 전부다.
    Array<Pose> poses;
    // 진행한 순서다.
    Array<Playback> playbacks;
    Array<Machine> machines;
    Array<State> states;
    Array<Transition> transitions;

private:
    Result<void> ReadPoses(const AnimationGraphTrace& trace, uint32 graph) noexcept;
    Result<void> ReadPlaybacks(const AnimationGraphTrace& trace, uint32 graph,
                               AnimationGraphLiveNames& names) noexcept;
    Result<void> ReadMachines(const AnimationGraphTrace& trace, uint32 graph) noexcept;
    // 같은 전이가 있으면 바꾼다.
    Result<void> ShowTransition(const Transition& shown) noexcept;
    bool HasTransition(uint32 machine, uint32 transition) const noexcept;
};

} // namespace rocks::editor
