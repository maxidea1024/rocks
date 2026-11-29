#pragma once

#include <Base/Types.h>
#include <Graphics/PipelineState.h>
#include <RenderData/RenderIds.h>

// 그리기 항목 키다(Docs/Design/Renderer 22.3절, 4.2절). 인스턴스마다 pass별로 추가·행렬식 부호가
// 바뀔 때만 다시 만든다(캐시). 프레임마다 묶음은 가시 목록과 이 키로 만든다(22.7절). RS0a2의 키는
// (pass, 메시, 컬 방향)이고 머티리얼이 오면 셰이더 집합·상태 묶음이 더해진다(RS0b).
namespace rocks::render {

// 렌더러 메시 pass다(RS0a2 — 위치 전용 두 pass).
enum class MeshPass : uint8 {
    DepthPrepass = 0,
    Velocity = 1
};

inline constexpr uint32 MeshPassCount = 2;

struct DrawItemKey {
    MeshPass pass = MeshPass::DepthPrepass;
    RenderMeshId mesh;
    // 물체 행렬식이 음수면 Front다(ShaderSystem 7.2절 8항 — 감김이 뒤집힌다).
    graphics::CullMode cull = graphics::CullMode::Back;

    bool operator==(const DrawItemKey&) const noexcept = default;
};

} // namespace rocks::render
