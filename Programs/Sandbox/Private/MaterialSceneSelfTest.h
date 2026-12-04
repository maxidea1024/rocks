#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace rocks {

class ModuleLoader;

} // namespace rocks

// 렌더러 RS0b3 self-test 4부다(Docs/Design/Renderer 23.5절 RS0b3c).
namespace sandbox {

// 시험 콘텐츠 쿠킹(Programs/Sandbox/TestContent — `asset-cook --profile=<host>`)의 시험 머티리얼
// 8종과 텍스처를 엔진 에셋 런타임으로 읽고(LoadBlocking), 같은 쿠킹의 엔진·Project 셰이더 집합으로
// 렌더 lane 없이 장면 D를 그린다(Renderer·RendererGpu, base pass·머티리얼 depth). 확인:
// - 장면 색 = CPU 참조(광선·내장 메시 삼각형 교차, 머티리얼 식 — 상수·텍스처 point 표본·마스크
//   clip·WPO 이동, 단면·양면, 공유 샘플러 wrap·clamp(UV 타일링 2), 경계 제외 — 보이는 영역마다
//   안쪽 대조 픽셀 하한, 경계 픽셀 어긋남 비율 상한).
// - 머티리얼 없는 section은 엔진 기본 머티리얼(M_DefaultSurface — 첫 packet의
//   engineDefaultMaterial)의 월드 격자 두 색으로 그려진다(23.6절 RS0b5).
// - depth prepass 켬·끔의 깊이가 bit 단위로 같고 장면 색이 같다(위치 불변 — 21.3절).
// - 한 그래프에 장면 둘을 기록하는 동안 뒷 장면 packet이 머티리얼 텍스처를 바꿔도 앞 장면이 옛
//   텍스처로 그려지고(머티리얼 GPU 자원 놓기 지연 — 23.5절 개정 33), 다음 프레임은 새 텍스처로
//   그려진다(텍스처 교체가 revision을 올린다).
// - 검증 오류 0.
// 장치 backend가 쿠킹에 없으면(Windows 쿠킹의 OpenGL ES) NOT RUN이다. 쿠킹이 없어도 NOT RUN이다.
// 실패 수를 돌려준다(진단은 stdout).
rocks::uint32 RunMaterialSceneChecks(const char* name, rocks::graphics::Device& device,
                                     rocks::Allocator& allocator,
                                     rocks::ModuleLoader& modules) noexcept;

} // namespace sandbox
