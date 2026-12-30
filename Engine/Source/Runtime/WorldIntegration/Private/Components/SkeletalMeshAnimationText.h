#pragma once

#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Components/SkeletalMeshAnimationDescription.h>
#include <WorldIntegration/Components/SkeletalMeshAnimationLine.h>

namespace rocks {

class AnimationGraphProgram;
class AssetManager;
class CurveSet;
class NamePool;
class SkeletalMeshAnimationCompositions;
class SkeletalMeshGraphPlayback;
struct AnimationGraphParameterValue;

// SkeletalMeshComponent::DescribeAnimation의 부분을 쓴다(Docs/Design/AnimationGraph 20.4절).
//
// 사용 예:
//   SkeletalMeshAnimationText text(out, names, manager, allocator);
//   if (auto wrote = text.AppendGraph(heading, playback, initial, parts); !wrote) { return wrote; }
//   if (auto wrote = text.AppendCompositions(compositions); !wrote) { return wrote; }
//   return text.Status();
class SkeletalMeshAnimationText {
public:
    using LineKind = SkeletalMeshAnimationLine::Kind;

    // 그래프 하나의 제목이다.
    struct GraphHeading {
        StringView title;
        AssetId asset;
        // 그래프의 경로다. 주 그래프면 비어 있다.
        StringView root;
        bool isLoading = false;
        // LOD 때문에 쉰다. 앞의 모습은 지금 것이 아니므로 부분을 쓰지 않는다.
        bool isSkipped = false;
    };

    // names, assets, lines는 nullptr일 수 있다. out과 함께 이 객체보다 오래 산다. lines에는 끝낸
    // 줄마다 out 안의 자리와 종류를 붙인다.
    SkeletalMeshAnimationText(StringBuilderBase& out, NamePool* names, const AssetManager* assets,
                              Allocator& allocator,
                              Array<SkeletalMeshAnimationLine>* lines) noexcept
        : out_(out), names_(names), assets_(assets), allocator_(allocator), trace_(allocator),
          lines_(lines), lineBegin_(out.ByteCount()) {
    }

    // 지금 줄을 끝낸다.
    void EndLine(LineKind kind = LineKind::Item) noexcept;
    // 글이나 줄의 목록을 잃은 첫 실패다.
    Result<void> Status() const noexcept;

    // 에셋의 경로다. 모르면 id다.
    void AppendAsset(AssetId asset) noexcept;
    // 제목과, parts에서 켠 것 가운데 그래프의 부분을 쓴다. playback은 nullptr일 수 있다. initial은
    // 컴포넌트에 저장한 시작 값이다. 오류: 할당 실패, 이름 pool의 오류.
    Result<void> AppendGraph(const GraphHeading& heading, const SkeletalMeshGraphPlayback* playback,
                             Span<const AnimationGraphParameterValue> initial,
                             const SkeletalMeshAnimationDescription& parts) noexcept;
    // 오류: 할당 실패.
    Result<void> AppendCompositions(const SkeletalMeshAnimationCompositions& compositions) noexcept;
    void AppendCurves(const CurveSet& curves) noexcept;

private:
    // 부분의 제목 줄이다.
    void AppendTitle(StringView title) noexcept;
    // pool의 글자다. 빈 이름이면 "None"이다.
    void AppendName(NamePool* names, Name name) noexcept;
    Result<void> AppendParameters(const SkeletalMeshGraphPlayback& playback,
                                  Span<const AnimationGraphParameterValue> initial,
                                  StringView root) noexcept;
    // program이 선언한 것을 path 아래의 것으로 쓴다. isFirst면 제목부터 쓴다.
    Result<void> AppendDeclared(const SkeletalMeshGraphPlayback& playback,
                                Span<const AnimationGraphParameterValue> initial,
                                const AnimationGraphProgram& program, Name path,
                                bool& isFirst) noexcept;
    void AppendLayers(const SkeletalMeshGraphPlayback& playback) noexcept;
    void AppendMachines() noexcept;
    // 상태 기계 machine의 전이 가운데 도는 것을 한 줄씩 쓴다. next는 trace_.transitions의 번호이고
    // 쓴 만큼 나아간다.
    void AppendTransitions(uint32 machine, NamePool& names, usize& next) noexcept;
    void AppendPlaybacks() noexcept;
    Result<void> AppendNodes() noexcept;
    void AppendNodeLabel(const AnimationTracedNode& traced) noexcept;

    // 나무에서 쓸 차례를 기다리는 노드다.
    struct PendingNode {
        uint32 graph = 0;
        uint32 node = 0;
        uint32 depth = 0;
    };

    // traced의 입력을 앞의 것이 먼저 나오게 pending에 넣는다.
    Result<void> PushInputs(const AnimationTracedNode& traced, uint32 depth,
                            Array<PendingNode>& pending) const noexcept;
    const AnimationGraphProgram& ProgramOf(uint32 graph) const noexcept;
    // graph의 node가 부른 그래프의 번호다. 없으면 NoTracedAnimationGraph다.
    uint32 FindCalled(uint32 graph, uint32 node) const noexcept;

    StringBuilderBase& out_;
    NamePool* names_;
    const AssetManager* assets_;
    Allocator& allocator_;
    AnimationGraphTrace trace_;
    Array<SkeletalMeshAnimationLine>* lines_;
    usize lineBegin_;
    bool losesLines_ = false;
};

} // namespace rocks
