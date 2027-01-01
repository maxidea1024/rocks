#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Platform/Sync.h>
#include <RenderBase/PipelineCreationRecord.h>
#include <RenderBase/PipelineCreationSettings.h>
#include <RenderBase/PipelineCreationStats.h>

namespace rocks::render {

// 장치 하나에서 파이프라인을 만든 기록이다(Docs/Design/PipelinePrewarm 4장 PPD9). 처음 그리는
// 파이프라인 때문에 렌더 lane이 얼마나 멈췄는지, 무엇이 멈추게 했는지 알려 준다.
//
// EngineRenderResources가 하나를 갖고 자기가 여는 셰이더 집합에 건다. 파이프라인을 만드는 코드는
// ShaderSet::PipelineLog()로 찾으므로 따로 연결할 것이 없다(PipelineCreationTimer).
//
// 사용 예(읽기):
//   const render::PipelineCreationStats stats = resources.PipelineLog().Stats();
//   if (stats.hitches != 0) { resources.PipelineLog().Report(); }
//
// 스레드: 모든 함수를 아무 스레드에서나 불러도 된다. 프레임 함수(BeginFrame·EndFrame)는 렌더 lane
// 하나만 부른다.
class ROCKS_RENDERBASE_API PipelineCreationLog final {
public:
    // 기록 전체를 남기는 가장 느린 것의 수다.
    static constexpr usize SlowestCount = 20;

    PipelineCreationLog() noexcept = default;
    PipelineCreationLog(const PipelineCreationLog&) = delete;
    PipelineCreationLog& operator=(const PipelineCreationLog&) = delete;

    // 설정을 바꾼다. report가 거짓에서 참으로 바뀌면 Report를 한 번 부른다. 렌더 lane이 프레임마다
    // 불러도 된다.
    void ApplySettings(const PipelineCreationSettings& settings) noexcept;

    // 만들기 하나를 더한다. record.frame은 지금 프레임으로 채운다. 미리 만든 것(Prewarm)은 다른
    // 스레드의 일이라 어느 프레임에도 넣지 않는다. 렌더 lane이 한도 이상 막혔으면
    // Warning을 남긴다(처음 8번은 모두, 그 뒤로는 60번에 한 번).
    void Add(const PipelineCreationRecord& record) noexcept;

    // 미리 만든 파이프라인을 처음 그리는 데 썼음을 알린다. 캐시가 렌더 lane에서 부른다.
    void NoteFirstUse() noexcept;

    // 렌더 lane이 프레임의 일을 시작하고 끝냈음을 알린다. 보통 PipelineCreationFrame이 부른다. 같은
    // 번호로 여러 번 열면 시간을 더하고, 다른 번호가 오면 앞 프레임을 통계에 넣는다. 안에 또 열면
    // 바깥 것만 잰다.
    void BeginFrame(uint64 frame) noexcept;
    void EndFrame(uint64 laneNanoseconds) noexcept;

    // 합계다. 프레임 칸에는 다음 프레임이 시작되어 닫힌 프레임만 들어 있다.
    PipelineCreationStats Stats() const noexcept;

    // 가장 느린 만들기를 드라이버 시간이 긴 차례로 out에 적고 그 수를 돌려준다(SlowestCount까지).
    usize Slowest(Span<PipelineCreationRecord> out) const noexcept;

    // 합계와 가장 느린 것을 Info로 적는다.
    void Report() const noexcept;
    // 합계 한 줄만 적는다. 만들거나 실패한 것이 없으면 적지 않는다.
    void ReportTotals() const noexcept;

    // 기록을 모두 지운다. 설정은 그대로다.
    void Clear() noexcept;

private:
    void CloseFrameLocked() noexcept;
    void KeepSlowestLocked(const PipelineCreationRecord& record) noexcept;

    mutable platform::Mutex gate_;
    PipelineCreationSettings settings_;
    PipelineCreationStats stats_;
    PipelineCreationRecord slowest_[SlowestCount];
    usize slowestCount_ = 0;
    // 아직 닫지 않은 프레임이다.
    uint64 frame_ = 0;
    uint64 frameNanoseconds_ = 0;
    uint64 frameBlocked_ = 0;
    uint32 frameRecords_ = 0;
    uint32 frameFirstUses_ = 0;
    uint32 depth_ = 0;
    bool hasFrame_ = false;
};

} // namespace rocks::render
