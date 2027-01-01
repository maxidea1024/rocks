#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RayOpacityCache.h>

namespace rocks::render {

struct ImportedBuffer;
struct RenderMesh;
struct SceneGpuFrame;

// 평가할 구간 하나를 이번 그래프에 넣으려 한 결과다.
enum class RayOpacityPlan : uint8 {
    Planned,
    // 아직 할 수 없다: 메시의 버퍼, 셰이더, 파이프라인이 준비되는 중이다.
    Waiting,
    // 기다려도 할 수 없다: 쓸 셰이더가 없거나 정점을 읽을 수 없다.
    Impossible
};

// 마스크 구획의 불투명도 테이블을 쓰는 쪽이다(Docs/Design/RayScene 8.2.3절). RaySceneGpu가
// 프레임마다 부르고, 머티리얼 셰이더를 아는 RendererGpu가 구현한다. 그래프 하나에 객체 하나를 쓴다.
//
// 사용 예:
//   cache.RefreshTextures([&](RenderMaterialId material) noexcept {
//       return evaluator.OpacityTextures(frame, material);
//   });
//   RayOpacityJob job;
//   while (cache.NextJob(capacity, job)) {
//       auto planned = evaluator.PlanOpacity(frame, job, mesh, imported);
//       if (planned.Value() == RayOpacityPlan::Planned) { cache.Accept(job); }
//   }
//   (void)evaluator.AddOpacityPass(frame, output, completed);
//
// 스레드: 렌더 lane 전용이다.
class RayOpacityEvaluator {
public:
    // 머티리얼이 읽는 텍스처들의 지문(TextureContents)에 지금 장면의 파라미터 컬렉션 값의 번호를
    // 섞은 것이다. 머티리얼이 준비되지 않았으면 0이다.
    virtual uint64 OpacityTextures(const SceneGpuFrame& frame,
                                   RenderMaterialId material) noexcept = 0;

    // job을 이번 그래프의 목록에 더한다. mesh는 job의 메시이고 지형이면 null이다. Planned가 아니면
    // 목록은 그대로다. 오류: 할당·그래프 실패(이번 프레임은 광선 추적 장면이 없다).
    virtual Result<RayOpacityPlan> PlanOpacity(const SceneGpuFrame& frame, const RayOpacityJob& job,
                                               const RenderMesh* mesh,
                                               Array<ImportedBuffer>& imported) noexcept = 0;

    // 더한 일들이 테이블을 쓰는 pass를 넣는다. output은 삼각형 테이블의 raw 쓰기 view다. 그래프를
    // 실행하면서 모두 썼으면 completed를 하나 올린다(원자 접근). 오류는 위와 같다.
    virtual Result<void> AddOpacityPass(const SceneGpuFrame& frame, GraphBufferView output,
                                        uint32& completed) noexcept = 0;

protected:
    ~RayOpacityEvaluator() = default;
};

} // namespace rocks::render
