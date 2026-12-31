#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Result.h>
#include <RenderData/MaterialEnums.h>
#include <RenderData/RenderParticles.h>

#include "PlumeSpriteBatchInput.h"

namespace rocks {

class ParticleBuffer;
struct PlumeRuntimeSpriteRenderer;

// World 하나의 입자 프레임을 만든다(지금은 Sprite — 10.21절 PU7e3·e4가 Ribbon·Mesh를 더한다,
// Docs/Design/Plume/10-Renderers/ 10.18-Pu6cRenderData.ko.md 10.18.5절 — UE
// GenerateDynamicData·CreateViewUniformBuffer의 view와 무관한 값). Add로 효과마다 렌더러 묶음을
// 계획하고(건너뛰기 3–9 — 9는 머티리얼 준비 중, 덮어쓰기는 계획 때 푼다 — 10.18.6절), Write가 값
// 배열 크기를 한 번에 잡아 layout이 쓰는 열만 프레임 arena로 복사한다(PUD423).
//
// 사용 예:
//   builder.Clear();
//   for (each effect) { (void)builder.Add(input); }
//   if (auto written = builder.Write(arena, out); !written) { ... }
//
// 수명: 장면 표현이 가지고 프레임마다 다시 쓴다(계획 목록 용량을 다시 쓴다). Add가 받은 입력은
// Write까지 살아 있어야 한다. 스레드: 게임 lane 전용이다.
class PlumeParticleFrameBuilder {
public:
    explicit PlumeParticleFrameBuilder(Allocator& allocator) noexcept;

    void Clear() noexcept;

    // input의 렌더러마다 묶음을 계획한다(건너뛸 렌더러는 뺀다). 오류: OutOfMemory.
    Result<void> Add(const PlumeSpriteBatchInput& input) noexcept;

    // 렌더러 하나의 묶음을 계획한다(Add가 이미터를 본 뒤 부른다 — 건너뛰기 4·5·7·8·9는 여기서
    // 본다). input은 object·componentOrigin·buildSerial·scene·primitive·system만 쓴다. buffer는 그
    // 이미터의 현재 입자 버퍼, lwcTile은 인스턴스 LWC tile이다. state의 머티리얼 매개변수 번호를
    // 풀어 둔다. 시험이 이미터 없이 값 복사를 볼 때도 부른다. 오류: OutOfMemory.
    Result<void> AddRenderer(const PlumeSpriteBatchInput& input, PlumeRendererState& state,
                             const PlumeRuntimeSpriteRenderer& sprite, const ParticleBuffer* buffer,
                             bool localSpace, const Vec3& lwcTile) noexcept;

    // 계획한 묶음 수다.
    usize PlannedCount() const noexcept {
        return planned_.Size();
    }

    // 계획한 묶음의 값·덮어쓰기를 arena에 복사하고 out의 값·덮어쓰기·묶음 Span을 이번 것으로
    // 바꾼다(묶음이 없거나 실패하면 빈 Span). float·half·int 원소 수 가운데
    // 하나라도 limit(기본 uint32 최대 — 묶음 first*가 uint32)를 넘게 만드는 묶음부터는 빼고 Error
    // 한 번이다(장면 표현 수명 동안 — overflowReported). limit는 시험이 작은 상한을 볼 때만 바꾼다.
    // 오류: arena 할당 실패.
    Result<void> Write(FrameArena& arena, render::RenderParticleFrame& out, bool& overflowReported,
                       uint32 limit = NumericLimits<uint32>::Max()) noexcept;

private:
    // 계획한 묶음 하나다.
    struct Planned {
        // inputs_ 안 번호다(목록이 자라도 유효).
        uint32 input = 0;
        const PlumeRendererState* state = nullptr;
        const PlumeRuntimeSpriteRenderer* sprite = nullptr;
        const ParticleBuffer* buffer = nullptr;
        bool localSpace = false;
        Vec3 lwcTile{};
        // 묶음 머티리얼(null은 엔진 기본)과 실효 blend(hasBlend가 거짓이면 머티리얼 정보 없음),
        // overrides_ 안 덮어쓰기 구간이다.
        render::RenderMaterialId material;
        bool hasBlend = false;
        BlendMode blend = BlendMode::Opaque;
        uint32 firstOverride = 0;
        uint32 overrideCount = 0;
        // 이 묶음까지의 overrides_ 끝 번호다(Write의 덮어쓰기 복사 범위 — Mesh 묶음은
        // overrideCount가 0이고 덮어쓰기가 섹션 안에 있다, 10.21.2절).
        uint32 overridesEnd = 0;
        uint32 count = 0;
        uint32 floats = 0;
        uint32 halves = 0;
        uint32 ints = 0;
    };

    void Fill(const Planned& plan, render::RenderParticleBatch& batch, Span<float> values,
              Span<uint16> halves, Span<int32> ints, uint32 firstValue, uint32 firstHalf,
              uint32 firstInt) const noexcept;

    // input을 inputs_에 둔다(같은 input을 이미 두었으면 그 번호).
    Result<uint32> StoreInput(const PlumeSpriteBatchInput& input) noexcept;

    Array<Planned> planned_;
    Array<PlumeSpriteBatchInput> inputs_;
    // 이번 프레임 묶음들의 머티리얼 덮어쓰기다(계획 차례).
    Array<render::RenderParticleMaterialOverride> overrides_;
};

} // namespace rocks
