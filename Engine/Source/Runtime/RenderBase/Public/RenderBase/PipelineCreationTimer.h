#pragma once

#include <Base/Types.h>
#include <RenderBase/PipelineCreationRecord.h>
#include <RenderBase/ShaderSet.h>

namespace rocks::render {

class PipelineCreationLog;

// 파이프라인 하나를 만드는 시간을 재서 셰이더 집합의 기록에 남긴다(Docs/Design/PipelinePrewarm
// 4.1절). 집합에 기록이 걸려 있지 않으면 시간도 읽지 않는다. 파이프라인 캐시를 쓰면 캐시가 이미
// 재므로, 장치에 직접 만드는 코드만 쓴다.
//
// 기록은 객체가 사라질 때 남긴다. 잠금을 쥐고 만드는 코드는 잠금보다 먼저 선언해 잠금을 놓은 뒤에
// 적게 한다.
//
// 사용 예:
//   render::PipelineCreationTimer timer;
//   timer.Start(shaders, vertexEntry, &shaders, pixelEntry);   // 장치 셰이더를 만들기 전
//   auto pipeline = device.CreatePipeline(desc);
//   timer.Finish(pipeline.IsOk());
class ROCKS_RENDERBASE_API PipelineCreationTimer final {
public:
    PipelineCreationTimer() noexcept = default;
    // Start 뒤 Finish 없이 끝나면 실패로 적는다(장치 셰이더를 만들지 못하고 돌아온 경우).
    ~PipelineCreationTimer() noexcept;
    PipelineCreationTimer(const PipelineCreationTimer&) = delete;
    PipelineCreationTimer& operator=(const PipelineCreationTimer&) = delete;

    // 셰이더 이름, 머티리얼 묶음, 퍼뮤테이션을 record에 베낀다. entry는 VS나 CS의 항목 번호이고,
    // compute면 pixelSet이 null이다.
    static void Describe(const ShaderSet& set, uint32 entry, const ShaderSet* pixelSet,
                         uint32 pixelEntry, PipelineCreationRecord& record) noexcept;

    // 재기 시작한다. entry는 VS나 CS의 항목 번호이고, compute면 pixelSet이 null이다. 이름은 여기서
    // 베끼므로 집합은 이 호출 동안만 살아 있으면 된다.
    void Start(const ShaderSet& set, uint32 entry, const ShaderSet* pixelSet = nullptr,
               uint32 pixelEntry = NoShaderSetEntry) noexcept;

    // 재기를 마친다. created는 장치가 파이프라인을 만들었는가다.
    void Finish(bool created) noexcept;

private:
    PipelineCreationLog* log_ = nullptr;
    uint64 started_ = 0;
    bool finished_ = false;
    PipelineCreationRecord record_;
};

} // namespace rocks::render
