#pragma once

#include <Base/Types.h>

namespace rocks::render {

class PipelineCache;
class ShaderSet;

// 셰이더 집합에 든 엔진과 플러그인의 compute 파이프라인을 미리 만들어 달라고 청한다
// (Docs/Design/PipelinePrewarm 5b장). compute 파이프라인은 셰이더 하나로 정해지므로 장면을 보지
// 않고도 만들 수 있다.
//
// 집합마다 한 번만 청한다. 집합이 바뀌면 새 집합으로 다시 청하고, 코드가 같은 것은 캐시에 적중한다.
// 설정이 꺼졌거나 장치가 미리 만들기를 하지 않으면 청한 것으로 치지 않아, 나중에 설정을 켜면 그때
// 청한다. 셰이더가 없거나 만들 수 없어도 그리기는 달라지지 않는다. 처음 쓸 때 만든다.
//
// 청하지 않는 것:
//   머티리얼의 셰이더(어느 머티리얼을 그릴지 모른다)
//   장치가 지원하지 않는 셰이더(ShaderSet::EntryFeaturesSupported)
//   개발 전용 퍼뮤테이션과 shader::ShaderTypeCreatedOnUse로 적은 타입(시험, 시각화)
//
// 사용 예(렌더 lane, 프레임 첫머리, 집합을 받아들이고 설정을 적용한 뒤):
//   EngineComputePrewarm prewarm_;
//   ...
//   prewarm_.Follow(cache, renderer.EngineShaders());
class ROCKS_RENDERBASE_API EngineComputePrewarm final {
public:
    EngineComputePrewarm() noexcept = default;

    // 이름 해시가 typeNameHash인 타입만 청한다. 파이프라인 몇 가지만 쓰는 캐시가 쓴다.
    explicit EngineComputePrewarm(uint64 typeNameHash) noexcept : onlyType_(typeNameHash) {
    }

    // shaders가 지난번과 다른 집합이면 청한다. null이거나 준비되지 않은 집합이면 아무 일도 하지
    // 않는다. 기다리지 않는다. cache를 소유한 스레드에서 부른다. shaders는 cache가
    // ReplaceSet이나 RetireSet으로 놓을 집합이어야 한다.
    void Follow(PipelineCache& cache, ShaderSet* shaders) noexcept;

    // 청한 집합을 잊는다. 캐시를 비우거나 다른 캐시로 바꾸면 부른다. 다음 Follow가 같은 집합이어도
    // 다시 청한다.
    void Reset() noexcept {
        epoch_ = 0;
        requested_ = 0;
    }

    // 마지막으로 청한 집합에서 청한 파이프라인의 수다.
    uint32 RequestedCount() const noexcept {
        return requested_;
    }

private:
    uint64 onlyType_ = 0;
    // 청한 집합의 epoch다. 0이면 아직 없다.
    uint64 epoch_ = 0;
    uint32 requested_ = 0;
};

} // namespace rocks::render
