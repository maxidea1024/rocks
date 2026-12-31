#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

namespace rocks {

class ModuleLoader;

} // namespace rocks

namespace sandbox {

// 창 없이 그래픽 backend를 검사한다. D3D12·D3D11(각각 하드웨어·WARP)과 OpenGL에서 offscreen 렌더
// 타깃에 내장 삼각형·텍스처 사각형을 그리고 readback 픽셀(꼭짓점 색·UV 방향), 두 backend의 결과
// 일치, 검증 계층 오류 0을 확인한다. 사용할 수 없는 backend는 NOT RUN으로 보고한다. 실패가 하나라도
// 있으면 1을 반환한다. gpuValidation이 참이면 D3D12 장치를 GPU 기반 검증으로 만든다(아주 느리다,
// placed 자원·상태 추적 진단용, Sandbox --self-test --gpu-validation). 장치마다 엔진 셰이더 SL0 GPU
// probe(EngineShaderSelfTest)도 돌리고 끝에 장치 사이 대조를 찍는다. engineShadersOnly가 참이면
// 장치마다 엔진 셰이더 probe만 돈다(Sandbox --engine-shader-self-test — 반복 검증용). scope가
// CookedShaders면 장치마다 쿠킹 엔진 셰이더 화면 검사만 돈다.
// self-test 범위다.
enum class GraphicsSelfTestScope : rocks::uint8 {
    // 모든 검사(장치마다 쿠킹 엔진 셰이더 화면 검사 포함 — 엔진 쿠킹 결과가 없으면 그 검사는 NOT
    // RUN).
    All,
    // 엔진 셰이더 probe만(Sandbox --engine-shader-self-test).
    EngineShaders,
    // 쿠킹 엔진 셰이더 라이브러리 화면 검사만(Sandbox --cooked-shader-self-test,
    // ShaderSystem 16.1절 SSD48 — 공급자가 없는 Release에서도 돈다).
    CookedShaders,
    // 쿠킹 텍스처 장면 대조만(Sandbox --texture-self-test, RenderBase 18.5절 7항 — 메모리 플랫폼
    // 데이터 장면과 시험 콘텐츠 쿠킹 장면).
    Textures,
    // 감시 재컴파일만(Sandbox --shader-reload-self-test, ShaderSystem 16.3절 SSD78).
    ShaderReload,
    // 렌더러 pass만(Sandbox --renderer-self-test, Renderer 22.9.2절 — RS0a2d).
    Renderer
};

// 다음 RunGraphicsSelfTest가 장치 하나만 돌게 한다(Sandbox --self-test-device=<이름>, Renderer
// 22.11절). token은 장치 이름의 소문자·공백 '-' 표기(d3d12, d3d12-warp, d3d11, d3d11-warp,
// opengl-es, opengl-es-on-gl-core, vulkan, vulkan-software, metal)다. 그 장치만 만들고 장치 사이
// 대조·생성 실패 probe는 건너뛴다. 모르는 이름이면 false이고 고른 장치는 그대로다.
bool SelectGraphicsSelfTestDevice(rocks::StringView token) noexcept;

// 창을 여는 검사가 이 backend로 돌아도 되는가다(엔진 호스트 검사의 자식 실행, Renderer 22.11절).
// graphics는 `--graphics=<이름>`의 이름(d3d12, d3d12-warp, d3d11, vulkan, opengl, metal)이다.
// 장치를 고르지 않았으면 늘 참이고, 골랐으면 그 장치의 이름만 참이다. 창이 없는 장치(d3d11-warp,
// vulkan-software, opengl-es-on-gl-core)를 고르면 모두 거짓이다.
bool SelfTestRunsScreenGraphics(rocks::StringView graphics) noexcept;

int RunGraphicsSelfTest(rocks::Allocator& allocator, rocks::ModuleLoader& modules,
                        bool gpuValidation,
                        GraphicsSelfTestScope scope = GraphicsSelfTestScope::All) noexcept;

} // namespace sandbox
