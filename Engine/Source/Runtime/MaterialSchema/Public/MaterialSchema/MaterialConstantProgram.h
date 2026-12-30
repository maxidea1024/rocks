#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

// 상수 식 프로그램의 형식 계약이다(Docs/Design/MaterialSystem 9.4절, 12.8절 MS3d2). 컴파일러 상수
// 빌더와 실행 시 평가기가 같은 값을 쓴다(실행 시 평가는 컴파일러 형을 보지 않는다).
//
// 즉시값 규칙(MaterialConstantInstruction::immediates):
// - Constant: 성분마다 비트 패턴(Float 32 bit, Double 64 bit).
// - Swizzle: [0]에 성분 번호를 MaterialConstantSwizzleBits씩(성분 0이 하위).
// - Parameter·Texture: [MaterialConstantTableImmediate]이 artifact 파라미터 번호(번역 파라미터 표
//   순 — MaterialArtifact::parameters가 Material::parameters 번호로 잇는다)·artifact 텍스처 slot
//   번호다. [0]·[1]·[2]는 번역의 정체·종류 값이라 평가가 쓰지 않는다.
// - TextureSize: [0]이 MaterialTextureSizeLogical(크기) 또는 MaterialTextureSizeTexel(1/크기)다.
// - SubsurfaceProfile: [MaterialConstantTableImmediate]이 artifact 주인의 profile 번호(루트
//   subsurfaceProfiles ++ 사슬 layerSubsurfaceProfiles — Renderer 32.6.5절) 또는
//   DefaultSubsurfaceProfileReference(머티리얼에 profile이 없다 — 평가가 기본 행을 쓴다)다.
//   [0]·[1]·[2]는 0이다.
// - ToonProfile: [MaterialConstantTableImmediate]이 artifact 주인의 toon profile 번호(루트
//   toonProfiles ++ 사슬 layerToonProfiles — ToonShading 4.2절) 또는
//   DefaultToonProfileReference(노드에 profile이 없다 — 평가가 기본 행 0을 쓴다)다.
//   [0]·[1]·[2]는 0이다.
// - SpecularProfile: ToonProfile과 같고 번호는 specular profile 번호(루트 specularProfiles ++ 사슬
//   layerSpecularProfiles — LayeredSurface 12.3절) 또는 DefaultSpecularProfileReference다.
// - 그 밖의 연산은 0이다. operandCount 밖 피연산자 칸은 0이다.
namespace rocks::material {

// 프로그램 명령 형식 버전이다(바꾸면 올린다 — 번역 너겟 키).
inline constexpr uint32 MaterialConstantProgramVersion = 4;
// Parameter·Texture 명령이 표 번호를 담는 즉시값 칸이다.
inline constexpr usize MaterialConstantTableImmediate = 3;
// SubsurfaceProfile 명령의 "기본 profile" 번호다(머티리얼에 profile이 하나도 없다 —
// Renderer 32.6.5절).
inline constexpr uint64 DefaultSubsurfaceProfileReference = NumericLimits<uint32>::Max();
// SubsurfaceProfile 값 = 행 / 이 값이다(UE GetSubsurfaceProfileId — GBuffer 8 bit 칸, 행 최대 255).
inline constexpr float SubsurfaceProfileRowDivisor = 255.0f;
// ToonProfile 명령의 "profile 없음" 번호다. 값은 기본 행(0)이다. UE처럼 인스턴스 덮어쓰기도 이
// 명령에는 걸리지 않는다(ToonShading 4.2절).
inline constexpr uint64 DefaultToonProfileReference = NumericLimits<uint32>::Max();
// ToonProfile 값 = 행 / 이 값이다(GBuffer 8 bit 칸, 행 최대 255).
inline constexpr float ToonProfileRowDivisor = 255.0f;
// SpecularProfile 명령의 "profile 없음" 번호다. 값은 기본 행(0 — 흰색)이고 인스턴스 덮어쓰기가
// 걸리지 않는다(LayeredSurface 12.3절).
inline constexpr uint64 DefaultSpecularProfileReference = NumericLimits<uint32>::Max();
// SpecularProfile 값 = 행 / 이 값이다(행 최대 255).
inline constexpr float SpecularProfileRowDivisor = 255.0f;
// Swizzle 성분 번호 하나의 bit 수다.
inline constexpr uint32 MaterialConstantSwizzleBits = 2;
// TextureSize 모드다.
inline constexpr uint64 MaterialTextureSizeLogical = 0;
inline constexpr uint64 MaterialTextureSizeTexel = 1;
// Double 값(LWC) tile 한 칸의 크기(cm)다(DoubleTile·DoubleOffset 칸 — MaterialDouble.rsh
// MaterialDoubleTileSize, UE UE_LWC_RENDER_TILE_SIZE,
// Core/Public/Misc/LargeWorldRenderPosition.h:14).
inline constexpr double MaterialDoubleTileSize = 2097152.0;

} // namespace rocks::material
