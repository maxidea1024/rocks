#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderMaterialDesc.h>
#include <Renderer/RendererGpu.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {
class ShaderSet;
class SharedConstantSlotTable;
} // namespace rocks::render

// 장면 TW(World 지형 — Docs/Design/Terrain 3.10.4절, Docs/Design/Renderer 45.4절 TNR1b4)이다.
// World에서 만든 지형을 병합·렌더 자료 처리·장면 연결까지 거쳐 그린다. 편집 데이터와
// TerrainTools(Developer)가 있어야 해서 SandboxSource만 컴파일한다(구현은
// Programs/Sandbox/EditorSource). Game 타깃 Sandbox는 이 함수를 부르지 않는다.
namespace sandbox {

// 장면 TW가 self-test에서 빌리는 값이다. 포인터는 모두 null이 아니고 RunTerrainWorldScene 동안
// 산다.
struct TerrainWorldSceneInput {
    // 장치 이름이다(글과 그림 파일 이름).
    const char* name = "";
    // 장면 이름이다(오류 글). 이 틀을 함께 쓰는 장면이 바꾼다.
    const char* scene = "TW";
    rocks::graphics::Device* device = nullptr;
    rocks::Allocator* allocator = nullptr;
    // Inline 렌더 lane이다(World heightmap을 만들고 놓는다 — 모든 handle이 이 lane 테이블에 있다).
    rocks::render::RenderLane* lane = nullptr;
    rocks::render::ShaderSet* engineShaders = nullptr;
    rocks::render::ShaderSet* projectShaders = nullptr;
    const rocks::render::SharedConstantSlotTable* slots = nullptr;
    // 내장 자원·쿠킹 설정 값을 채운 렌더러 자원 값이다.
    rocks::render::RendererGpuDesc gpuDesc;
    // 엔진 기본 머티리얼의 렌더 값이다(지형 머티리얼이 null이라 모두 이것으로 그린다).
    rocks::render::RenderMaterialDesc defaultMaterial;
    // 묶인 snapshot이 있는 설정 문맥이다(지형 LOD 콘솔 변수를 읽는다).
    rocks::config::ConfigContext* settings = nullptr;
    // 그림을 쓸 쿠킹 루트다(그 두 단계 위 폴더에 TerrainWorld_<장치>.png).
    rocks::StringView cookRoot;
    // retire한 handle이다(부르는 쪽이 장치가 끝난 뒤 테이블에서 뺀다).
    rocks::Array<rocks::render::RenderHandle>* removals = nullptr;
};

using TerrainWorldSceneCheck = void (*)(bool, const char*) noexcept;

// 실행 넷과 그림 하나를 그리고 대조한다: (a) World와 직접 packet의 깊이가 같고 지형 픽셀이 하한
// 이상, (b) LOD 0과 강제 LOD 2를 엇갈린 World 지형에 틈 픽셀 0, (c) 이웃을 모르는 직접 지형은 틈이
// 보임.
void RunTerrainWorldScene(const TerrainWorldSceneInput& input,
                          TerrainWorldSceneCheck check) noexcept;

} // namespace sandbox
