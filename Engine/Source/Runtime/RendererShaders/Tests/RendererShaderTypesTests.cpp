#include "../../../Developer/ShaderCompiler/Tests/ShaderManagerTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialRuntime/MaterialFormatTier.h>
#include <MaterialSchema/MaterialContextFeature.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialVirtualTextureOutput.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Platform/File.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/RoughRefractionShaderTypes.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>
#include <RendererShaders/VolumeLightmapShaderTypes.h>
#include <ShaderCompiler/ShaderCompileManager.h>
#include <ShaderCompiler/ShaderCompileOptions.h>
#include <ShaderCompiler/ShaderPreprocessor.h>
#include <ShaderCompilerCommon/ShaderFormatDefinition.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderLibraryContents.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <string.h>

// RS0a1 완료 기준 시험이다(Docs/Design/Renderer 21.11절): 렌더러 셰이더 타입·정점 입력 타입 등록과
// 엔진 열거, 머티리얼 pass 타입의 traits 거르기 테이블(21.4절), 네 머티리얼 pass 타입과 세 엔진
// 타입의 형식별 컴파일(실제 ShaderCompileWorker). 컴파일 시험의 머티리얼 원문은 생성 원문
// 계약(MaterialSystem 7.3·7.7절)대로 만든 시험 원문이고, 문맥 값 테이블의 VIEW·VERTEX·PRIMITIVE
// 값을 전부 부른다(테이블에 값이 늘면 인자 테이블에 없어 시험이 실패한다 — 공급 함수 99개가 모두
// 컴파일되는지 본다). GLES는 정점 출력의 `invariant gl_Position`을, Vulkan은 SPIR-V Position의
// Invariant 장식을 확인한다(21.3절 위치 불변).
using namespace rocks;

namespace renderer_shader_types_tests_file {

namespace shader = rocks::shader;
namespace manager_test = rocks::shader_manager_test;
using material::MaterialCapabilityTier;
using material::MaterialContextFeature;
using material::MaterialContextValue;
using material::MaterialContextValueForm;
using material::MaterialShaderTraits;
using material::TranslucencyLightingMode;

namespace {

// 열거 조합 수가 기대와 다를 때 타입별 조합 수를 찍는다(어느 타입이 늘거나 줄었는지 보인다).
void PrintRendererShaderCombinationCounts(
    const char* label, const Array<shader::ShaderLibraryCombination>& combinations) noexcept {
    for (usize index = 0; index < combinations.Size(); ++index) {
        const shader::ShaderTypeDesc* type = combinations[index].type;
        bool first = true;
        for (usize earlier = 0; earlier < index; ++earlier) {
            first = first && combinations[earlier].type != type;
        }

        if (!first) {
            continue;
        }

        usize count = 0;
        for (const shader::ShaderLibraryCombination& combination : combinations) {
            count += combination.type == type ? 1 : 0;
        }

        fprintf(stderr, "%s %.*s %zu\n", label, static_cast<int>(type->name.ByteCount()),
                type->name.Data(), count);
    }
}

// 실제 형식 정의(Engine/Config/ShaderFormats)의 사실이다.
shader::ShaderFormatFacts FormatFacts(StringView id) noexcept {
    shader::ShaderFormatDefinition definition;
    const shader::ShaderFormatStatus loaded =
        shader::LoadShaderFormatDefinition(shader::ShaderFormatDirectory, id, definition);
    CHECK(loaded);
    return shader::MakeShaderFormatFacts(definition);
}

const shader::ShaderTypeDesc* FindType(StringView name) noexcept {
    for (const shader::ShaderTypeDesc* type : render::RendererShaderTypes()) {
        if (type->name == name) {
            return type;
        }
    }

    return nullptr;
}

Array<uint8> TraitsBytes(const MaterialShaderTraits& traits) noexcept {
    Array<uint8> bytes(manager_test::TestAllocator());
    CHECK(material::WriteMaterialShaderTraits(traits, bytes));
    return bytes;
}

uint32 Bit(ShadingModel model) noexcept {
    return 1u << static_cast<uint32>(model);
}

} // namespace

TEST(RendererShaders_RegistersTypesAndEnumeratesEngineTypes) {
    const Span<const shader::ShaderTypeDesc* const> types = render::RendererShaderTypes();
    const Span<const shader::ShaderVertexInputType> inputs = render::RendererVertexInputTypes();
    // rect light atlas 채우기·필터 PS 둘(32.14.5절 RS9e2c — 두 경로)과 광원 profile atlas 채우기 PS
    // 하나(32.14.6절 RS9e3), 광원 함수 atlas slot PS(32.14.7절 RS9e4), SSR PS·SSR 시간 필터
    // PS(34.2절 RS10b·RS10c)가 더해졌다. morph gather CS(38.5c절 RS12c)가 더해졌다.
    // 단순 요소 VS·PS(39.5a절 RS13a)가 더해졌다. 볼륨 안개 CS 셋(40.5b절 VF2)이 더해졌다.
    // DefaultLit 전용 Deferred 조명 PS(43.5b절 BW2)·그림자 캐시 복사 PS(43.5c절 BW3a)가 더해졌다.
    // 편집 Wireframe 엔진 VS·PS와 WPO 머티리얼 VS·PS(42.5c절 RN6c)가 더해졌다. 광선 축 PS
    // 다섯(40.5g절 LS1b)·광선 축 TAA CS(40.5h절 LS1c)가 더해졌다.
    // 볼륨 머티리얼 voxel화 VS·PS(40.5i절 VF5)가 더해졌다. 볼륨 구름 추적(머티리얼)·1/2 깊이·합성
    // PS(44.5b절 VC2)가 더해졌다. 볼륨 구름 재구성 PS(44.5c절 VC3)가 더해졌다. 천 변형 CS(38.5e절
    // RS12e)가 더해졌다. 볼륨 구름 합성 표본별 판(44.5f절 VC6g)이 더해졌다. 구름 위 고품질 공중
    // 원근·안개 PS(44.5f절 VC6h1)가 더해졌다. 볼륨 구름 재구성 PS 안개 판(44.5f절 VC6h3)이
    // 더해졌다. 반투명 holdout 초기화·합성 PS와 MSAA 판(46.7절 HO4)이 더해졌다. 분리 반투명 합성
    // alpha 통과 PS와 MSAA 판(46.8절 HO5)이 더해졌다. 볼륨 구름 추적 CS(머티리얼 — 44.5g절
    // VC8a)가 더해졌다. min/max 깊이 추적 CS(머티리얼)·깊이 min/max PS 둘·min/max 재구성 PS
    // 둘·min/max 합성 PS와 표본별 판(44.5g절 VC8c)이 더해졌다. 한 표본 합성 PS와 표본별 판·Mode 2
    // 재구성 PS와 안개 판(44.5g절 VC8e1)이 더해졌다. 빈 공간 건너뛰기 CS(44.5h절 VC7a)가 더해졌다.
    // 이종 볼륨 단일 산란 CS(머티리얼)·합성 PS(47.5b절 HV2)·조명 캐시 CS(머티리얼 — 47.5c절 HV3)가
    // 더해졌다. 이종 볼륨 holdout 합성 PS·업샘플 CS·필터 CS(47.5d절 HV5)가 더해졌다. 이종 볼륨 Beer
    // 그림자 맵 CS(머티리얼 — 47.5e절 HV6a)가 더해졌다. 편집 hit proxy VS·PS·선택 PS(엔진·머티리얼
    // 판)·picking 모음 CS·선택 외곽선 PS(49장 SP-RN2)가 더해졌다. 이종 볼륨 굽기 CS(머티리얼)·
    // preshaded 조명 캐시·단일 산란 CS(47.5f절 HV7a)가 더해졌다. 이종 볼륨 격자 래스터
    // CS(머티리얼)· 격자 만들기 엔진 CS 넷·격자 그림자 맵 엔진 CS(47.5f절 HV7b1)가 더해졌다.
    // majorant 격자 엔진 CS 셋·격자 디버그 보기 엔진 CS(47.5f절 HV7b2)가 더해졌다. sparse volume
    // texture tile 올리기·page table 갱신 엔진 CS(48.8절 SVT2)가 더해졌다. SVT 표본 대조 엔진
    // CS(48.10절 SVT4b)가 더해졌다. FSR 업스케일러 엔진 CS 열(50.6절 UP2b)이 더해졌다. 노출
    // readback 판 CS(51.4.1절 PP1a)·Basic 노출 CS(51.4.2절 PP1b2)·지역 노출 grid·log 휘도
    // CS(51.4.3절 PP1c1)가 더해졌다. exposure fusion setup·섞기 CS(51.4.4절 PP1d)가 더해졌다.
    // canvas 글자 PS(51.4.5절 PP1e1)가 더해졌다. 지역 노출 가시화·칸 섞기 PS(51.4.5절 PP1e2)가
    // 더해졌다. HDR 가시화 PS·histogram 축소 CS(51.4.5절 PP1e3)가 더해졌다. illuminance 계 stamp
    // PS 둘(51.4.5절 PP1e4)이 더해졌다. 반투명 조명 볼륨 clear·표본 대조 CS(52.5절 TLV1)와 광원
    // 주입 CS(52.6절 TLV2)가 더해졌다. 공간 필터 CS(52.9절 TLV4a)가 더해졌다. ambient cubemap 주입
    // CS·합성 PS(52.9절 TLV4b)가 더해졌다. temporal CS(52.10절 TLV5a)가 더해졌다. voxel 표지
    // pass 타입 VS·PS(머티리얼 — 52.11절 TLV5b2)와 표지 소비 CS 넷(52.11절 TLV5b3)이 더해졌다.
    // 볼륨 조명 투명 pass VS·PS(머티리얼 — 52.12절 TLV6a)가 더해졌다. 반투명 그림자 깊이 VS·PS
    // (머티리얼 — 52.12절 TLV6c2)가 더해졌다. voxel 구 시각화 VS·PS(52.12절 TLV7a)가 더해졌다.
    // 셰이더 print 타입 일곱(TLV7b1)과 볼륨 debug CS 둘(TLV7b2)이 더해졌다.
    // illuminance 노출 CS 둘(PP1f4)이 더해졌다. DOF setup·flatten·dilate·축소 둘 CS(51.5.5절
    // PP2a1)가 더해졌다. DOF 입력 시간 필터 CS(51.5.6절 PP2a2)가 더해졌다. DOF 조리개 모양
    // LUT·gather·postfilter CS(51.5.7절 PP2b)가 더해졌다. DOF 밝은 점 고르기·묶기 CS와 흩뿌리기
    // VS·PS(51.5.8절 PP2c)가 더해졌다. DOF 합치기 CS(51.5.9절 PP2d)가 더해졌다. DOF 가시화 PS
    // (PP2f), motion blur 타입 여섯(51.6절 PP3b)과 움직임 가시화 PS 둘(PP3d·PP3e), 렌즈·필름 타입
    // 일곱(51.7절 PP4), ACES 출력 변환 LUT CS 둘(51.8절 PP5a), custom stencil 복사 PS(51.9.5절
    // PP6b)와 후처리 머티리얼 PS·입력 복사 PS(51.9.6절 PP6c)가 더해졌다.
    // 볼륨 라이트맵 올리기·옮기기·색인 CS(30.6.10절
    // RS7e4)가 더해졌다. 정적 AO PS와 reflection capture 밝기 CS(30.6.8절 RS7e3)가 더해졌다. 편집
    // Lightmap Density 엔진 VS·PS와 머티리얼 VS·PS(Ignis 14.19.3절)가 더해졌다. sky 조도 행 옮기기
    // CS(30.6.12절)가 더해졌다.
    // 거친 굴절 타입 다섯(53.10절 FU10)과 sprite 입자 voxel화 VS·PS(53.13d절 FU13d)가 더해졌다.
    // temporal super resolution CS 여덟(54.2절 TS2·54.5절 TS4b)이 더해졌다.
    // 장면 거리장 CS 셋(37.5b절 RD2a)과 전역 거리장 CS 열하나(37.5c절 RD2b)가 더해졌다.
    // Radia surface cache 직접광 CS 열(37.5h절 RD4a)이 더해졌다.
    // Radia 화면 probe CS 일곱(37.5m절 RD6a)과 셋(RD6b)이 더해졌다.
    // Radia 간접광 볼륨 CS 다섯(37.5p절 RD9a)이 더해졌다.
    // Polyte culling CS 다섯(Polyte 5.4.3절 PY5)과 래스터 타입 다섯(5.5절 PY6a)이 더해졌다.
    // Polyte 셰이딩 준비 타입 다섯(6.2.2절 PY7b)과 Overdraw·Fallback 타입 넷(6.5절 PY10b)이
    // 더해졌다. 단순 요소 묶음의 깊이 pass PS(39.5f절)가 더해졌다.
    // 광선 축 미리 흐림 PS와 voxel AO 키우기 CS(36.7.6절 VC8d)가 더해졌다.
    // 지형 voxel화 CS(머티리얼 — 45.2.12절 TNR1d3c)가 더해졌다.
    // Radia의 하드웨어 광선 추적 CS 둘(RayScene 5.3절 RT4)과 움직이는 표면의 정점 CS(RayScene
    // 4.7절 RT5a), 광선 추적 그림자 CS(RayScene 7장 RT6a)와 그 잡음을 없애는 CS 다섯(7.5절
    // RT6b), 마스크의 불투명도 CS(8.2절 RT7a), 히트를 모으고 표면을 구하고 그리는 CS 여섯(8.3절
    // RT7b), 히트를 비추는 CS(8.4절 RT7c), 튕긴 광선을 쏘는 CS(8.4.7절 RT7e), 선형
    // 깊이를 적는 CS(9.2.4절 RT9a), 광선 추적 GI의 CS 다섯(9.3절 RT9b), 경로 추적의 CS 넷과 PS
    // 하나(10장 PT1), 히트에 데칼을 쌓는 CS 둘(10.15절 PT2c), 경로가 지나는 구름의 CS 셋(머티리얼
    // — 13.9절 PT5c), 광선 위의 광원을 고르는 CS(13.10절 PT5d), 지형을 전역
    // 거리장에 합치는 CS 셋(37.5s절 RD2d1), 미는 표면을 나누는 CS 여섯(Polyte 9.4절)이 더해졌다.
    // 지형 grass map VS·PS(Renderer 55.7절)와 볼륨 라이트맵·보기 모드의 타입 열셋(30.6.10절 RS7e4,
    // Ignis 14.19절)이 더해졌다.
    // render target에 머티리얼을 그리는 VS·PS(RenderTargetTexture 7.3절)가 더해졌다.
    // 가상 텍스처의 페이지 테이블을 고치는 VS·PS(VirtualTexture 4.2절)와 페이지를 그리는
    // VS·PS(머티리얼 — 6.3절), 압축과 정리 CS(6.5절)가 더해졌다.
    // voxel cluster를 그리는 타입 열(Polyte 10.6절 PY14c–PY14e)이 더해졌다.
    // 가상 그림자의 페이지 관리 CS 아홉(VirtualShadows 3장 VS2)이 더해졌다.
    // 화면 화소의 페이지 요청 CS(3.4절)가 더해졌다.
    // 가상 그림자에 Polyte를 그리는 VS·PS 넷(5.4절)과 두 층을 합치는 CS(3.6절)가 더해졌다.
    // 가상 그림자에 보통 메시를 그리는 CS 셋과 VS·PS(5.5절)가 더해졌다.
    // 프레임 생성의 보간 CS 열하나(57.5절 FG2)와 optical flow CS 일곱(57.5절 FG1b)이 더해졌다.
    // Polyte로 그린 표면이 광선 추적 장면의 표면과 어긋난 거리를 구하는 CS(RayScene 개정 212)가
    // 더해졌다.
    // 표면의 물리 재질을 읽는 VS·PS(MaterialSystem 21.6절)가 더해졌다.
    // 가상 그림자의 페이지를 버리는 CS(VirtualShadows 9.3절)가 더해졌다.
    // 가상 그림자의 목록이 넘친 것을 적는 CS와 다시 그릴 페이지를 정하는 CS(VirtualShadows 9.6절)가
    // 더해졌다.
    // 가상 그림자의 화면 마스크를 만드는 CS 둘(VirtualShadows 10장)이 더해졌다.
    // 가상 그림자의 HZB를 만들 페이지를 고르는 CS와 만드는 CS(VirtualShadows 11장)가 더해졌다.
    // Polyte의 작은 삼각형을 가상 그림자에 채우는 CS(VirtualShadows 12장)가 더해졌다.
    // 가상 그림자의 상태를 화면에 보이는 CS(VirtualShadows 13.6절)가 더해졌다.
    // 목록이 넘친 patch를 다시 나눌 줄을 정하는 CS(Polyte 9.4절)가 더해졌다.
    // patch의 나누기를 세는 CS(Polyte 9.4절)가 더해졌다.
    // 표면을 미는 머티리얼을 compute로 그리는 CS 둘(머티리얼)과 patch를 나누고 모으는 CS 다섯
    // (Polyte 13.4절)이 더해졌다.
    // 같은 머티리얼을 가상 그림자에 compute로 그리는 CS 둘(Polyte 13.4.3절)이 더해졌다.
    REQUIRE(types.Size() == 607);
    CHECK(FindType("GlobalDistanceFieldTerrainPagesCompute") != nullptr);
    CHECK(FindType("GlobalDistanceFieldTerrainCompositeCompute") != nullptr);
    CHECK(FindType("GlobalDistanceFieldTerrainObjectsCompute") != nullptr);
    CHECK(FindType("RadiaSceneDepthCompute") != nullptr);
    // 광선을 추적하지 못하는 형식은 광선 추적 GI와 경로 추적의 셰이더를 굽지 않는다.
    const StringView rayTraced[] = {"RayTracedGiRaysCompute",
                                    "RayTracedGiTemporalCompute",
                                    "RayTracedGiSpatialCompute",
                                    "RayTracedGiIntegrateCompute",
                                    "RayTracedGiFilterCompute",
                                    "PathTracingCameraRaysCompute",
                                    "PathTracingTraceCompute",
                                    "PathTracingSegmentLightsCompute",
                                    "PathTracingShadeCompute",
                                    "PathTracingAccumulateCompute",
                                    "PathTracingCompositePixel",
                                    "PathTracingStartMediumTraceCompute",
                                    "PathTracingStartMediumGatherCompute",
                                    "PathTracingSkyTableCompute",
                                    "PathTracingStatsReduceCompute",
                                    "PathTracingCloudMapCompute",
                                    "PathTracingCloudWalkCompute",
                                    "PathTracingCloudShadowCompute"};
    for (const StringView name : rayTraced) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        CHECK((type->requiredFeatures & shader::ShaderFeatureRayQuery) != 0);
    }

    // Polyte의 자원을 읽는 그림자 CS는 Polyte를 쿠킹하는 형식에만 있다.
    const shader::ShaderTypeDesc* surfaceError = FindType("RayShadowSurfaceErrorCompute");
    const shader::ShaderTypeDesc* polyteArguments = FindType("PolyteRasterArgsCompute");
    REQUIRE(surfaceError != nullptr && polyteArguments != nullptr);
    CHECK((surfaceError->requiredFeatures & shader::ShaderFeatureRayQuery) != 0);
    CHECK(surfaceError->shouldCompile != nullptr &&
          surfaceError->shouldCompile == polyteArguments->shouldCompile);

    // 히트를 비추는 CS는 한 번 튕기는 것과 여러 번 튕기는 것 둘이다.
    const shader::ShaderTypeDesc* hitLighting = FindType("RadiaRayHitLightingCompute");
    REQUIRE(hitLighting != nullptr && FindType("RadiaRayBounceTraceCompute") != nullptr);
    CHECK(hitLighting->permutation.dimensions.Size() == 1);
    // 굽기 CS는 형식 퍼뮤테이션 셋(R16Float·R11G11B10Float·RGBA16Float)인 머티리얼 타입이고,
    // preshaded CS 둘은 단일 산란 layout을 쓰는 엔진 타입이다.
    const shader::ShaderTypeDesc* bake = FindType("HeterogeneousVolumeBakeMaterialCompute");
    REQUIRE(bake != nullptr);
    CHECK(bake->permutation.dimensions.Size() == 1);
    CHECK((bake->flags & shader::ShaderTypeMaterialShader) != 0);
    const shader::ShaderTypeDesc* preshadedScatter =
        FindType("HeterogeneousVolumePreshadedSingleScatteringCompute");
    const shader::ShaderTypeDesc* preshadedCache =
        FindType("HeterogeneousVolumePreshadedLightingCacheCompute");
    REQUIRE(preshadedScatter != nullptr);
    REQUIRE(preshadedCache != nullptr);
    CHECK(preshadedScatter->owner == shader::ShaderTypeOwner::Engine);
    CHECK((preshadedScatter->flags & shader::ShaderTypeMaterialShader) == 0);
    CHECK(preshadedScatter->parameterLayouts.Size() == 6);
    CHECK(preshadedCache->parameterLayouts.Size() == 6);
    // StaticMesh·SkinnedMesh(38.5a절 RS12a)·SkinnedMeshMorph(38.5c절
    // RS12c)·SkinnedMeshCloth(38.5e절 RS12e)·Terrain(45.2.8절 TNR1b2)·PlumeSprite(53.13절
    // FU13)·PlumeRibbon(53.13b절 FU13b)·PlumeMesh(53.13c절 FU13c)·Polyte(Polyte
    // 6.2.3절)·SplineMesh(56.5절)·RenderTargetQuad(RenderTargetTexture 7.3절)다.
    REQUIRE(inputs.Size() == 11);

    // 정점 입력 id는 머티리얼 사용 대상 이름의 해시다(21.5절 — 변환 테이블이 없다).
    CHECK(inputs[0].id == shader::ShaderTypeNameHash(material::StaticMeshVertexInputName));
    CHECK(inputs[0].id == render::StaticMeshVertexInputName.hash);
    CHECK(inputs[1].id == shader::ShaderTypeNameHash(material::SkinnedMeshVertexInputName));
    CHECK(inputs[1].id == render::SkinnedMeshVertexInputName.hash);
    CHECK(inputs[2].id == shader::ShaderTypeNameHash(material::SkinnedMeshMorphVertexInputName));
    CHECK(inputs[2].id == render::SkinnedMeshMorphVertexInputName.hash);
    CHECK(inputs[3].id == shader::ShaderTypeNameHash(material::SkinnedMeshClothVertexInputName));
    CHECK(inputs[3].id == render::SkinnedMeshClothVertexInputName.hash);
    CHECK(inputs[4].id == shader::ShaderTypeNameHash(material::TerrainVertexInputName));
    CHECK(inputs[4].id == render::TerrainVertexInputName.hash);
    CHECK(inputs[4].sourcePath == StringView("/Engine/Private/VertexInput/TerrainVertexInput.rsh"));
    CHECK(
        inputs[0].usedWithMaterials && inputs[1].usedWithMaterials && inputs[2].usedWithMaterials &&
        inputs[3].usedWithMaterials && inputs[4].usedWithMaterials && inputs[5].usedWithMaterials &&
        inputs[6].usedWithMaterials && inputs[7].usedWithMaterials && inputs[8].usedWithMaterials &&
        inputs[9].usedWithMaterials && inputs[10].usedWithMaterials);
    CHECK(inputs[5].id == shader::ShaderTypeNameHash(material::PlumeSpriteVertexInputName));
    CHECK(inputs[5].id == render::PlumeSpriteVertexInputName.hash);
    CHECK(inputs[5].sourcePath ==
          StringView("/Engine/Private/VertexInput/PlumeSpriteVertexInput.rsh"));
    CHECK(inputs[6].id == shader::ShaderTypeNameHash(material::PlumeRibbonVertexInputName));
    CHECK(inputs[6].id == render::PlumeRibbonVertexInputName.hash);
    CHECK(inputs[6].sourcePath ==
          StringView("/Engine/Private/VertexInput/PlumeRibbonVertexInput.rsh"));
    CHECK(inputs[7].id == shader::ShaderTypeNameHash(material::PlumeMeshVertexInputName));
    CHECK(inputs[7].id == render::PlumeMeshVertexInputName.hash);
    CHECK(inputs[7].sourcePath ==
          StringView("/Engine/Private/VertexInput/PlumeMeshVertexInput.rsh"));
    CHECK(inputs[8].id == shader::ShaderTypeNameHash(material::PolyteVertexInputName));
    CHECK(inputs[8].id == render::PolyteVertexInputName.hash);
    CHECK(inputs[8].sourcePath == StringView("/Engine/Private/VertexInput/PolyteVertexInput.rsh"));
    CHECK(inputs[9].id == shader::ShaderTypeNameHash(material::SplineMeshVertexInputName));
    CHECK(inputs[9].id == render::SplineMeshVertexInputName.hash);
    CHECK(inputs[9].sourcePath ==
          StringView("/Engine/Private/VertexInput/SplineMeshVertexInput.rsh"));
    CHECK(inputs[10].id == shader::ShaderTypeNameHash(material::RenderTargetQuadVertexInputName));
    CHECK(inputs[10].id == render::RenderTargetQuadVertexInputName.hash);
    CHECK(inputs[10].sourcePath ==
          StringView("/Engine/Private/VertexInput/RenderTargetQuadVertexInput.rsh"));
    // morph gather CS는 퍼뮤테이션 없는 엔진 compute 타입이다.
    const shader::ShaderTypeDesc* morphGather = FindType("MorphGatherCompute");
    REQUIRE(morphGather != nullptr);
    CHECK(morphGather->stage == shader::ShaderStageCompute &&
          morphGather->permutation.dimensions.Size() == 0 &&
          morphGather->parameterLayouts.Size() == 1);
    // 천 변형 CS도 퍼뮤테이션 없는 엔진 compute 타입이다.
    const shader::ShaderTypeDesc* clothDeform = FindType("ClothDeformCompute");
    REQUIRE(clothDeform != nullptr);
    CHECK(clothDeform->stage == shader::ShaderStageCompute &&
          clothDeform->permutation.dimensions.Size() == 0 &&
          clothDeform->parameterLayouts.Size() == 1);
    // min/max 깊이 추적 CS(44.5g절 VC8c)는 추적 CS와 원문·단계·요구 기능·거르기·layout이 같고
    // 진입점만 다르다.
    const shader::ShaderTypeDesc* cloudCompute = FindType("VolumetricCloudTraceCompute");
    const shader::ShaderTypeDesc* cloudMinMax = FindType("VolumetricCloudTraceMinMaxCompute");
    REQUIRE(cloudCompute != nullptr);
    REQUIRE(cloudMinMax != nullptr);
    CHECK(cloudMinMax->stage == shader::ShaderStageCompute &&
          cloudMinMax->sourcePath == cloudCompute->sourcePath &&
          cloudMinMax->entryPoint == StringView("VolumetricCloudTraceMinMaxCompute") &&
          cloudMinMax->requiredFeatures == cloudCompute->requiredFeatures &&
          cloudMinMax->flags == cloudCompute->flags &&
          cloudMinMax->materialShouldCompile == cloudCompute->materialShouldCompile &&
          cloudMinMax->parameterLayouts.Size() == cloudCompute->parameterLayouts.Size());
    // 빈 공간 건너뛰기 CS(44.5h절 VC7a)도 같다.
    const shader::ShaderTypeDesc* cloudSkipping =
        FindType("VolumetricCloudEmptySpaceSkippingCompute");
    REQUIRE(cloudSkipping != nullptr);
    CHECK(cloudSkipping->stage == shader::ShaderStageCompute &&
          cloudSkipping->sourcePath == cloudCompute->sourcePath &&
          cloudSkipping->entryPoint == StringView("VolumetricCloudEmptySpaceSkippingCompute") &&
          cloudSkipping->requiredFeatures == cloudCompute->requiredFeatures &&
          cloudSkipping->flags == cloudCompute->flags &&
          cloudSkipping->materialShouldCompile == cloudCompute->materialShouldCompile &&
          cloudSkipping->parameterLayouts.Size() == cloudCompute->parameterLayouts.Size());
    // local 광원(44.5h절 VC7b)은 추적 CS 두 타입의 Bool 차원 하나이고 빈 공간 건너뛰기 CS는 없다.
    for (const shader::ShaderTypeDesc* traced : {cloudCompute, cloudMinMax}) {
        REQUIRE(traced->permutation.dimensions.Size() == 1);
        CHECK(traced->permutation.dimensions[0].kind == shader::ShaderPermutationKind::Bool &&
              traced->permutation.dimensions[0].defineName ==
                  StringView(render::VolumetricCloudTraceLocalLightsDefine));
    }

    CHECK(cloudSkipping->permutation.dimensions.Size() == 0 &&
          render::VolumetricCloudTraceLocalLightsPermutation == 1u);
    // min/max 엔진 PS는 같은 원문의 다른 진입점이고, 합성 표본별 판은 MSAA 퍼뮤테이션이다.
    const char* const cloudMinMaxPixels[] = {
        "VolumetricCloudDepthMinMaxPixel",       "VolumetricCloudDepthMinMaxReducePixel",
        "VolumetricCloudComposeMinMaxPixel",     "VolumetricCloudComposeMinMaxMsaaPixel",
        "VolumetricCloudReconstructMinMaxPixel", "VolumetricCloudReconstructMinMaxFogPixel",
        "VolumetricCloudComposeNearestPixel",    "VolumetricCloudComposeNearestMsaaPixel",
        "VolumetricCloudReconstructFullPixel",   "VolumetricCloudReconstructFullFogPixel",
        "VolumetricCloudComposeHoldoutPixel",    "VolumetricCloudComposeHoldoutMsaaPixel"};
    for (const char* name : cloudMinMaxPixels) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        CHECK(type->stage == shader::ShaderStagePixel && type->entryPoint == StringView(name));
    }

    const shader::ShaderTypeDesc* composeMinMaxMsaa =
        FindType("VolumetricCloudComposeMinMaxMsaaPixel");
    const shader::ShaderTypeDesc* composeMsaa = FindType("VolumetricCloudComposeMsaaPixel");
    REQUIRE(composeMinMaxMsaa != nullptr);
    REQUIRE(composeMsaa != nullptr);
    CHECK(composeMinMaxMsaa->permutation.dimensions.Size() ==
              composeMsaa->permutation.dimensions.Size() &&
          composeMinMaxMsaa->requiredFeatures == composeMsaa->requiredFeatures);
    const shader::ShaderTypeDesc* composeNearestMsaa =
        FindType("VolumetricCloudComposeNearestMsaaPixel");
    REQUIRE(composeNearestMsaa != nullptr);
    CHECK(composeNearestMsaa->permutation.dimensions.Size() ==
              composeMsaa->permutation.dimensions.Size() &&
          composeNearestMsaa->requiredFeatures == composeMsaa->requiredFeatures &&
          composeNearestMsaa->sourcePath == composeMsaa->sourcePath);
    const shader::ShaderTypeDesc* composeHoldoutMsaa =
        FindType("VolumetricCloudComposeHoldoutMsaaPixel");
    REQUIRE(composeHoldoutMsaa != nullptr);
    CHECK(composeHoldoutMsaa->permutation.dimensions.Size() ==
              composeMsaa->permutation.dimensions.Size() &&
          composeHoldoutMsaa->requiredFeatures == composeMsaa->requiredFeatures &&
          composeHoldoutMsaa->sourcePath == composeMsaa->sourcePath);

    const StringView materialTypes[] = {"DepthPassVertex",     "DepthPassPixel",
                                        "ForwardOpaqueVertex", "ForwardOpaquePixel",
                                        "GBufferVertex",       "GBufferPixel"};
    // 렌더 경로 조건(25.2절): base pass는 경로마다, depth pass와 엔진 타입은 경로와 무관하다.
    const struct {
        const char* name;
        uint32 renderPaths;
    } pathTypes[] = {{"DepthPassVertex", 0},
                     {"DepthPassPixel", 0},
                     {"VelocityMaterialVertex", 0},
                     {"VelocityMaterialPixel", 0},
                     {"ForwardOpaqueVertex", shader::ShaderRenderPathForwardPlus},
                     {"ForwardOpaquePixel", shader::ShaderRenderPathForwardPlus},
                     {"GBufferVertex", shader::ShaderRenderPathDeferred},
                     {"GBufferPixel", shader::ShaderRenderPathDeferred},
                     {"LayeredGBufferVertex", shader::ShaderRenderPathDeferredLayered},
                     {"LayeredGBufferPixel", shader::ShaderRenderPathDeferredLayered}};
    for (const auto& expected : pathTypes) {
        const shader::ShaderTypeDesc* type = FindType(expected.name);
        REQUIRE(type != nullptr);
        CHECK(type->renderPaths == expected.renderPaths);
    }

    // 엔진 타입은 Deferred 조명 PS(25.4절 RS2b)·재합성 PS(32.6.13절)와 화면 AO CS(30.4절 RS7c1 SSAO
    // 둘·RS7c3 GTAO 넷 — View·pass 상수·AO 자원, 퍼뮤테이션 없음)만 경로 조건이 있다.
    const shader::ShaderTypeDesc* deferredLighting = FindType("DeferredLightingPixel");
    // DefaultLit 전용 조명 PS(43.5b절 BW2)는 조명 PS와 같은 경로·퍼뮤테이션이다.
    const shader::ShaderTypeDesc* defaultLitLighting = FindType("DeferredDefaultLitPixel");
    REQUIRE(defaultLitLighting != nullptr);
    CHECK(defaultLitLighting->renderPaths == shader::DeferredShaderRenderPaths);
    CHECK(defaultLitLighting->permutation.dimensions.Size() ==
          deferredLighting->permutation.dimensions.Size());
    // Toon 픽셀의 조명·반사 PS(ToonShading 6.5절)도 같은 경로이고 퍼뮤테이션이 뒤에 하나씩 더 있다.
    const char* const toonLighting[] = {"DeferredToonLightingPixel",
                                        "ReflectionEnvironmentToonPixel"};
    const StringView toonDefines[] = {"TOON_UNIFIED_DIFFUSE", "TOON_REFLECTION_QUANTIZATION"};
    for (usize index = 0; index < 2; ++index) {
        const shader::ShaderTypeDesc* type = FindType(toonLighting[index]);
        REQUIRE(type != nullptr);
        CHECK(type->renderPaths == shader::DeferredShaderRenderPaths);
        CHECK(type->parameterLayouts.Size() == deferredLighting->parameterLayouts.Size());
        REQUIRE(type->permutation.dimensions.Size() ==
                deferredLighting->permutation.dimensions.Size() + 1);
        CHECK(type->permutation.dimensions[0].defineName ==
              deferredLighting->permutation.dimensions[0].defineName);
        CHECK(type->permutation.dimensions[1].defineName ==
              deferredLighting->permutation.dimensions[1].defineName);
        CHECK(type->permutation.dimensions[2].kind == shader::ShaderPermutationKind::Bool);
        CHECK(type->permutation.dimensions[2].defineName == toonDefines[index]);
        CHECK(!type->permutation.dimensions[2].developmentOnly);
    }

    CHECK(render::DeferredToonUnifiedDiffuse == 4);
    CHECK(render::ReflectionEnvironmentToonQuantization == 4);

    // 반사 합성 PS(34.2절 RS10a)는 조명 PS와 같은 경로·퍼뮤테이션이다.
    const shader::ShaderTypeDesc* reflectionEnvironment = FindType("ReflectionEnvironmentPixel");
    // SSR PS(34.2절 RS10b)는 Deferred 전용, 품질 퍼뮤테이션 넷이다.
    const shader::ShaderTypeDesc* screenSpaceReflections = FindType("ScreenSpaceReflectionsPixel");
    REQUIRE(screenSpaceReflections != nullptr);
    CHECK(screenSpaceReflections->renderPaths == shader::DeferredShaderRenderPaths);
    // SSR 시간 필터 PS(34.2절 RS10c)도 Deferred 전용, 퍼뮤테이션 없음이다.
    const shader::ShaderTypeDesc* ssrTemporal = FindType("ScreenSpaceReflectionsTemporalPixel");
    REQUIRE(ssrTemporal != nullptr);
    CHECK(ssrTemporal->renderPaths == shader::DeferredShaderRenderPaths);
    CHECK(ssrTemporal->permutation.dimensions.Size() == 0);
    REQUIRE(reflectionEnvironment != nullptr);
    CHECK(reflectionEnvironment->renderPaths == shader::DeferredShaderRenderPaths);
    CHECK(reflectionEnvironment->permutation.dimensions.Size() == 2);
    REQUIRE(deferredLighting != nullptr);
    CHECK(deferredLighting->renderPaths == shader::DeferredShaderRenderPaths);
    CHECK(deferredLighting->stage == shader::ShaderStagePixel && deferredLighting->flags == 0);
    // View·DeferredLighting·SkyLight·CloudShadowSampling(44.5d절 VC4b3 — 표면 구름 그림자)이다.
    CHECK(deferredLighting->parameterLayouts.Size() == 4);
    // ClearCoat 아래 법선·Eye 홍채 법선 Bool 차원 둘이다(32.4절 RS9a2·32.10.4절 RS9b5b — 모든 값
    // 출시, 퍼뮤테이션 id 비트 1·2).
    REQUIRE(deferredLighting->permutation.dimensions.Size() == 2);
    CHECK(deferredLighting->permutation.dimensions[0].kind == shader::ShaderPermutationKind::Bool &&
          deferredLighting->permutation.dimensions[0].defineName ==
              StringView("CLEAR_COAT_BOTTOM_NORMAL") &&
          !deferredLighting->permutation.dimensions[0].developmentOnly);
    CHECK(deferredLighting->permutation.dimensions[1].kind == shader::ShaderPermutationKind::Bool &&
          deferredLighting->permutation.dimensions[1].defineName == StringView("IRIS_NORMAL") &&
          !deferredLighting->permutation.dimensions[1].developmentOnly);
    CHECK(render::DeferredLightingClearCoatBottomNormal == 1);
    CHECK(render::DeferredLightingIrisNormal == 2);
    // 다층 표면 화소 데이터 해독 PS(LayeredSurface 8.7절 — DeferredLayered만, 자원 하나, 퍼뮤테이션
    // 셋)다.
    const shader::ShaderTypeDesc* layeredResolve = FindType("LayeredGBufferResolvePixel");
    REQUIRE(layeredResolve != nullptr);
    CHECK(layeredResolve->renderPaths == shader::ShaderRenderPathDeferredLayered);
    CHECK(layeredResolve->requiredFeatures == shader::ShaderFeatureAdaptiveSurface);
    CHECK(layeredResolve->stage == shader::ShaderStagePixel && layeredResolve->flags == 0);
    CHECK(layeredResolve->parameterLayouts.Size() == 1);
    REQUIRE(layeredResolve->permutation.dimensions.Size() == 3);
    CHECK(layeredResolve->permutation.dimensions[2].defineName ==
          StringView("LAYERED_RESOLVE_TARGETS"));
    CHECK(render::LayeredGBufferResolveCustomData == 4);
    CHECK(render::LayeredGBufferResolveStaticShadow == 8);
    // 여러 겹 화소의 조명 PS 둘(8.7절)은 GBuffer 조명과 자원·퍼뮤테이션이 같고 draw 상수가 더 있다.
    for (const StringView name :
         {StringView("LayeredClosureLightingPixel"), StringView("LayeredClosureReflectionPixel")}) {
        const shader::ShaderTypeDesc* closure = FindType(name);
        REQUIRE(closure != nullptr);
        CHECK(closure->renderPaths == shader::ShaderRenderPathDeferredLayered);
        CHECK(closure->requiredFeatures == shader::ShaderFeatureAdaptiveSurface);
        CHECK(closure->entryPoint == name);
        CHECK(closure->sourcePath != deferredLighting->sourcePath);
        CHECK(closure->parameterLayouts.Size() == deferredLighting->parameterLayouts.Size() + 1);
        CHECK(closure->permutation.dimensions.Size() == 2);
    }

    // 겉층의 거친 굴절을 흐리는 PS(11.2절)다.
    const shader::ShaderTypeDesc* roughLayer = FindType("LayeredRoughRefractionPixel");
    REQUIRE(roughLayer != nullptr);
    CHECK(roughLayer->renderPaths == shader::ShaderRenderPathDeferredLayered);
    CHECK(roughLayer->requiredFeatures == shader::ShaderFeatureAdaptiveSurface);
    CHECK(roughLayer->stage == shader::ShaderStagePixel);
    CHECK(roughLayer->parameterLayouts.Size() == 3);
    CHECK(roughLayer->permutation.dimensions.Size() == 0);

    // closure 하나를 Radia의 GBuffer 칸으로 옮기는 PS(14.2절)다.
    const shader::ShaderTypeDesc* radiaSurface = FindType("LayeredRadiaSurfacePixel");
    REQUIRE(radiaSurface != nullptr);
    CHECK(radiaSurface->renderPaths == shader::ShaderRenderPathDeferredLayered);
    CHECK(radiaSurface->requiredFeatures == shader::ShaderFeatureAdaptiveSurface);
    CHECK(radiaSurface->stage == shader::ShaderStagePixel && radiaSurface->flags == 0);
    CHECK(radiaSurface->parameterLayouts.Size() == 2);
    REQUIRE(radiaSurface->permutation.dimensions.Size() == 1);
    CHECK(radiaSurface->permutation.dimensions[0].defineName ==
          StringView("LAYERED_RADIA_CUSTOM_DATA"));

    // 표면 저장 시각화 PS(13.4절)다. 두 저장이 같은 셰이더를 쓴다.
    const shader::ShaderTypeDesc* visualizeLayers = FindType("LayeredVisualizePixel");
    REQUIRE(visualizeLayers != nullptr);
    CHECK(visualizeLayers->renderPaths == shader::DeferredShaderRenderPaths);
    CHECK(visualizeLayers->requiredFeatures == 0);
    CHECK(visualizeLayers->stage == shader::ShaderStagePixel && visualizeLayers->flags == 0);
    CHECK(visualizeLayers->parameterLayouts.Size() == 2);
    CHECK(visualizeLayers->permutation.dimensions.Size() == 0);

    // SubsurfaceProfile 재합성 PS(32.6.13절 RS9b2b, 산란 모드 32.8.5절 RS9b3c — 파라미터 셋(View·
    // SubsurfaceRecombine 상수·자원), 퍼뮤테이션 없음 — 모드는 draw 상수)다.
    const shader::ShaderTypeDesc* recombine = FindType("SubsurfaceRecombinePixel");
    REQUIRE(recombine != nullptr);
    CHECK(recombine->renderPaths == shader::DeferredShaderRenderPaths);
    CHECK(recombine->stage == shader::ShaderStagePixel && recombine->flags == 0);
    CHECK(recombine->parameterLayouts.Size() == 3);
    CHECK(recombine->permutation.dimensions.Size() == 0);
    // SingleLayerWater 합성 PS(32.13절 RS9d3c — View·합성 자원·SkyLight 파라미터 셋, 퍼뮤테이션
    // 없음)다.
    const shader::ShaderTypeDesc* waterComposite = FindType("SingleLayerWaterCompositePixel");
    REQUIRE(waterComposite != nullptr);
    CHECK(waterComposite->renderPaths == shader::DeferredShaderRenderPaths);
    CHECK(waterComposite->stage == shader::ShaderStagePixel && waterComposite->flags == 0);
    CHECK(waterComposite->parameterLayouts.Size() == 3);
    CHECK(waterComposite->permutation.dimensions.Size() == 0);
    // 화면 AO CS 여섯, 산란 타일 분류 CS 둘(32.8.3절 RS9b3a)과 setup·분리형 CS 둘(32.8.4절
    // RS9b3b)이다 — 모두 Deferred 전용 compute, 퍼뮤테이션 없음, 파라미터 셋(View·상수·자원)이다.
    const StringView ambientOcclusionTypes[] = {"AmbientOcclusionSetupCompute",
                                                "AmbientOcclusionCompute",
                                                "GtaoCombinedCompute",
                                                "GtaoSpatialFilterCompute",
                                                "GtaoTemporalFilterCompute",
                                                "GtaoUpsampleCompute",
                                                "SubsurfaceTileMarkCompute",
                                                "SubsurfaceTileListCompute",
                                                "SubsurfaceSetupCompute",
                                                "SubsurfaceSeparableCompute",
                                                "SubsurfaceTileTypeListCompute",
                                                "SubsurfaceBurleySetupCompute",
                                                "SubsurfaceBurleyProfileIdClearCompute",
                                                "SubsurfaceBurleyMipCompute",
                                                "SubsurfaceBurleySampleCompute",
                                                "SubsurfaceBurleyVarianceCompute"};
    const auto deferredOnly = [&](const shader::ShaderTypeDesc* type) noexcept {
        if (type == deferredLighting || type == defaultLitLighting ||
            type == reflectionEnvironment || type == screenSpaceReflections ||
            type == ssrTemporal || type == recombine || type == waterComposite) {
            return true;
        }

        // Toon 조명과 반사 합성(ToonShading 4장)도 GBuffer를 읽는다.
        if (type->name == StringView("DeferredToonLightingPixel") ||
            type->name == StringView("ReflectionEnvironmentToonPixel")) {
            return true;
        }

        // 반투명 조명 볼륨 CS 셋(52.5절·52.6절 — Deferred view만 볼륨을 만든다)이다.
        if (type->name == StringView("TranslucencyLightingVolumeClearCompute") ||
            type->name == StringView("TranslucencyLightingVolumeProbeCompute") ||
            type->name == StringView("TranslucencyLightingVolumeInjectCompute") ||
            type->name == StringView("TranslucencyLightingVolumeFilterCompute") ||
            type->name == StringView("TranslucencyLightingVolumeTemporalCompute") ||
            type->name == StringView("TranslucencyLightingVolumeAmbientCubemapCompute") ||
            type->name == StringView("TranslucencyVolumeMarkDilateCompute") ||
            type->name == StringView("TranslucencyVolumeMarkGatherCompute") ||
            type->name == StringView("TranslucencyVolumeMarkIndirectArgsCompute") ||
            type->name == StringView("TranslucencyVolumeMarkCopyCompute") ||
            type->name == StringView("TranslucencyLightingVolumeVisualizeVertex") ||
            type->name == StringView("TranslucencyLightingVolumeVisualizePixel") ||
            type->name == StringView("TranslucencyVolumeFrustumCullCompute") ||
            type->name == StringView("TranslucencyLightingVolumeDebugCompute") ||
            type->name == StringView("ExposureIlluminanceCompute") ||
            type->name == StringView("AmbientCubemapCompositePixel") ||
            type->name == StringView("StaticAmbientOcclusionPixel") ||
            type->name == StringView("LayeredGBufferResolvePixel") ||
            type->name == StringView("LayeredClosureLightingPixel") ||
            type->name == StringView("LayeredClosureReflectionPixel") ||
            type->name == StringView("LayeredRoughRefractionPixel") ||
            type->name == StringView("LayeredRadiaSurfacePixel") ||
            type->name == StringView("LayeredVisualizePixel")) {
            return true;
        }

        for (const StringView name : ambientOcclusionTypes) {
            if (type->name == name) {
                return true;
            }
        }

        return false;
    };
    // 하늘·안개·굴절 적용 표본별 PS와 장면 색 복사 MSAA 판은 Forward+만이다(31.9절 RS8b1·28.7절
    // RS5f — Deferred view는 1표본).
    const auto forwardPlusOnly = [&](const shader::ShaderTypeDesc* type) noexcept {
        return type->name == StringView("HeightFogMsaaPixel") ||
               type->name == StringView("SkyAtmosphereMsaaPixel") ||
               type->name == StringView("DistortionApplyMsaaPixel") ||
               type->name == StringView("RoughRefractionApplyMsaaPixel") ||
               type->name == StringView("SceneColorCopyMsaaPixel") ||
               type->name == StringView("TranslucencyComposeMsaaPixel") ||
               type->name == StringView("TranslucencyComposePassthroughMsaaPixel") ||
               type->name == StringView("TranslucentHoldoutInitMsaaPixel") ||
               type->name == StringView("TranslucentHoldoutComposeMsaaPixel") ||
               type->name == StringView("VolumetricCloudComposeMsaaPixel") ||
               type->name == StringView("VolumetricCloudComposeMinMaxMsaaPixel") ||
               type->name == StringView("VolumetricCloudComposeNearestMsaaPixel") ||
               type->name == StringView("VolumetricCloudComposeHoldoutMsaaPixel");
    };
    // 장면 색 복사 PS(28.7절 RS5f): 파라미터 하나(자원), 1표본은 퍼뮤테이션 없음, MSAA 판은
    // MSAA_SAMPLE_COUNT 하나이고 픽셀 빈도라 요구 기능이 없다.
    const shader::ShaderTypeDesc* sceneColorCopy = FindType("SceneColorCopyPixel");
    const shader::ShaderTypeDesc* sceneColorCopyMsaa = FindType("SceneColorCopyMsaaPixel");
    REQUIRE(sceneColorCopy != nullptr);
    REQUIRE(sceneColorCopyMsaa != nullptr);
    CHECK(sceneColorCopy->stage == shader::ShaderStagePixel && sceneColorCopy->flags == 0);
    CHECK(sceneColorCopy->parameterLayouts.Size() == 1 &&
          sceneColorCopy->permutation.dimensions.Size() == 0);
    CHECK(sceneColorCopyMsaa->parameterLayouts.Size() == 1);
    REQUIRE(sceneColorCopyMsaa->permutation.dimensions.Size() == 1);
    CHECK(sceneColorCopyMsaa->permutation.dimensions[0].defineName ==
          StringView("MSAA_SAMPLE_COUNT"));
    CHECK(sceneColorCopyMsaa->requiredFeatures == 0);
    // custom stencil 복사 PS(51.9.5절 PP6b)는 파라미터 하나, 퍼뮤테이션 없음이다.
    const shader::ShaderTypeDesc* customStencilCopy = FindType("CustomStencilCopyPixel");
    REQUIRE(customStencilCopy != nullptr);
    CHECK(customStencilCopy->stage == shader::ShaderStagePixel && customStencilCopy->flags == 0);
    CHECK(customStencilCopy->parameterLayouts.Size() == 1 &&
          customStencilCopy->permutation.dimensions.Size() == 0);
    // motion vector offset 합치기 PS(54.7절 TS5b)도 같다.
    const shader::ShaderTypeDesc* motionVectorOffset = FindType("MotionVectorOffsetPixel");
    REQUIRE(motionVectorOffset != nullptr);
    CHECK(motionVectorOffset->stage == shader::ShaderStagePixel && motionVectorOffset->flags == 0);
    CHECK(motionVectorOffset->parameterLayouts.Size() == 1 &&
          motionVectorOffset->permutation.dimensions.Size() == 0);
    for (const StringView name : ambientOcclusionTypes) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        CHECK(type->renderPaths == shader::DeferredShaderRenderPaths);
        CHECK(type->stage == shader::ShaderStageCompute && type->flags == 0);
        CHECK(type->permutation.dimensions.Size() == 0);
        CHECK(type->parameterLayouts.Size() == 3);
    }

    for (const shader::ShaderTypeDesc* type : types) {
        if ((type->flags & shader::ShaderTypeMaterialShader) == 0 && !deferredOnly(type)) {
            CHECK(type->renderPaths ==
                  (forwardPlusOnly(type) ? shader::ShaderRenderPathForwardPlus : 0u));
        }
    }

    const StringView engineTypes[] = {"DepthPositionOnlyVertex", "VelocityPositionOnlyVertex",
                                      "VelocityPositionOnlyPixel"};
    // 그림자 depth(26.6절 RS3b): 머티리얼 둘·엔진 메시 pass 둘, 파라미터는 메시 pass 넷 +
    // ShadowDepth다. 머티리얼 둘은 가상 그림자의 풀(VirtualShadows 5.6절)도 묶는다.
    const StringView shadowMaterialTypes[] = {"ShadowDepthVertex", "ShadowDepthPixel"};
    const StringView shadowEngineTypes[] = {"ShadowDepthPositionOnlyVertex",
                                            "ShadowDepthLinearPixel"};
    for (const StringView name : shadowMaterialTypes) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        CHECK(type->flags ==
              (shader::ShaderTypeMaterialShader | shader::ShaderTypeVertexInputAxis));
        CHECK(type->materialShouldCompile != nullptr && type->parameterLayouts.Size() == 6 &&
              type->renderPaths == 0);
    }

    for (const StringView name : shadowEngineTypes) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        CHECK(type->flags == shader::ShaderTypeVertexInputAxis && type->shouldCompile != nullptr);
        CHECK(type->parameterLayouts.Size() == 5 && type->renderPaths == 0);
    }

    // HZB 생성 CS(22.9.1절)는 정점 입력 축이 없는 엔진 compute 타입이고 퍼뮤테이션 HZB_FORMAT은
    // GLES에서 R32f만 남긴다.
    const shader::ShaderTypeDesc* hzb = FindType("HzbBuildCompute");
    REQUIRE(hzb != nullptr);
    CHECK(hzb->stage == shader::ShaderStageCompute && hzb->flags == 0);
    CHECK(hzb->permutation.dimensions.Size() == 1);
    REQUIRE(hzb->shouldCompile != nullptr);
    for (const StringView name : materialTypes) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        CHECK(type->flags ==
              (shader::ShaderTypeMaterialShader | shader::ShaderTypeVertexInputAxis));
        CHECK(type->materialShouldCompile != nullptr);
        CHECK(type->shouldCompile == nullptr);
        // View·Scene·MeshPass·MeshDraw·SkyLight·SkyAtmosphere·ForwardScreenSpaceReflections(34.2절
        // RS10d)·VirtualTextureFeedback(VirtualTexture 7.8절)이다. GBuffer와 velocity 타입은 Polyte
        // 표면 자원도 있다(Polyte 6.2.3절).
        const bool surface = name == StringView("GBufferVertex") ||
                             name == StringView("GBufferPixel") ||
                             name == StringView("VelocityMaterialVertex") ||
                             name == StringView("VelocityMaterialPixel");
        CHECK(type->parameterLayouts.Size() == (surface ? 9u : 8u));
    }

    for (const StringView name : engineTypes) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        CHECK(type->flags == shader::ShaderTypeVertexInputAxis);
        CHECK(type->shouldCompile != nullptr);
        // 엔진 mesh pass 타입도 같은 MeshPassLayouts(여덟)다.
        CHECK(type->parameterLayouts.Size() == 8);
    }

    // 등록부가 받는다(이름·해시·마커·레이아웃 검증).
    shader::ShaderTypeRegistry registry(manager_test::TestAllocator());
    REQUIRE(registry.Register(types));
    REQUIRE(registry.RegisterVertexInputTypes(inputs));
    REQUIRE(registry.Freeze());

    // light grid CS 다섯(24.4절 RS1c2, 53.4절)과 인스턴스 culling CS 넷(27.6절 RS4b)은 퍼뮤테이션
    // 없는 엔진 compute 타입이다.
    const StringView lightGridTypes[] = {
        "LightGridFeedbackCompute",  "LightGridCountCompute",    "LightGridScanGroupCompute",
        "LightGridScanAddCompute",   "LightGridWriteCompute",    "InstanceOcclusionCullCompute",
        "InstanceListSelectCompute", "InstanceListWriteCompute", "IndirectArgsBuildCompute"};
    for (const StringView name : lightGridTypes) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        CHECK(type->stage == shader::ShaderStageCompute && type->flags == 0);
        CHECK(type->permutation.dimensions.Size() == 0);
        CHECK(type->parameterLayouts.Size() == 1);
    }

    // 엔진 열거에는 엔진 메시 타입 셋 × StaticMesh, HZB CS의 퍼뮤테이션(D3D12 둘, GLES는 R32f
    // 하나), light grid CS 다섯, 인스턴스 culling CS 넷, height fog PS 하나가 나온다(머티리얼
    // 타입은 묶음마다 — SSD88). FSR CS 열(50.6절 UP2b — accumulate는 선명화 퍼뮤테이션 둘)은
    // GLES에서 빠진다. 이종 볼륨 엔진 타입(47.5절 — 합성 PS 둘·업샘플·필터·majorant 셋·디버그 CS는
    // 모든 형식, preshaded 둘·AVSM 셋·격자 만들기 넷·격자 그림자 맵은 typed UAV load라 GLES에서
    // 빠진다)과 SVT CS(48.8절 — tile 올리기는 형식 퍼뮤테이션 열하나, GLES는 3.2 core image 형식
    // 넷, page table·표본 대조 CS 하나씩)는 형식마다 수가 다르다.
    const struct {
        const char* format;
        usize hzbPermutations;
        usize fsrCombinations;
        // 프레임 생성의 보간 CS 열하나와 optical flow CS 일곱(57.5절 — GLES에서 빠진다)이다.
        usize frameGenerationCombinations;
        // temporal super resolution CS(54.2절 TS2, 54.5절 TS4b — GLES에서 빠진다)다.
        usize superResolutionCombinations;
        // Radia(37장)와 거리장(37.5a–c절) 타입이다. OpenGL에는 없다.
        usize radiaCombinations;
        // 하드웨어 광선 추적 장면·그림자·path tracing(RayScene)의 엔진 CS와 PS다. 광선 추적을 쓰는
        // 형식에만 있다.
        usize rayTracingCombinations;
        usize distanceFieldCombinations;
        // Polyte 타입이다. 64 bit 저장 이미지가 있는 형식에만 있다(Polyte 5.5절). voxel을 그리는
        // 타입은 열이고(10.6절), patch를 나누는 CS 다섯은 wave 32를 고정하는 형식에만 있다(13.4절).
        usize polyteCombinations;
        // 가상 그림자의 CS 열아홉, Polyte를 풀에 그리는 VS·PS 넷과 CS 하나, Polyte culling CS 셋과
        // patch를 나누는 CS의 가상 그림자 판, 보통 메시의 CS 셋, 메시 정점 입력 다섯과 지형의
        // VS·PS다(VirtualShadows 3·5장). Polyte와 같은 형식에만 있다.
        usize virtualShadowCombinations;
        usize heterogeneousVolumeCombinations;
        usize sparseVolumeTextureCombinations;
        // illuminance 계 stamp PS(51.4.5절 PP1e4 — GBuffer D 판은 색 대상 다섯이라 GLES에서
        // 빠진다)다.
        usize illuminanceMeterStampCombinations;
        // 다층 표면(LayeredSurface 8.7절)의 해독 PS 열둘과 조명·반사 PS 둘씩, 거친 굴절 PS 하나,
        // Radia 표면 PS 둘이다. adaptiveSurface가 있는 형식에만 있다.
        usize layeredSurfaceCombinations;
        // reflection capture 밝기 CS(30.6.8절 RS7e3)와 볼륨 라이트맵 올리기·옮기기·색인
        // CS(30.6.10절 RS7e4)다. GLES는 올리기와 옮기기가 퍼뮤테이션 하나씩이다.
        usize bakedLightingCombinations;
        // 가상 텍스처의 페이지를 압축하는 CS(BC 일곱, D3D가 아니면 ETC 일곱도)와 정리하는 CS
        // 넷(VirtualTexture 6.5절)이다. 픽셀 저장 이미지가 있는 형식에만 있다.
        usize virtualTexturePageCombinations;
    } enumerations[] = {{"D3D12_SM6", 2, 11, 18, 37, 80, 33, 23, 54, 43, 18, 13, 2, 19, 6, 11},
                        {"GLES31_PC", 1, 0, 0, 0, 0, 0, 0, 0, 0, 8, 6, 1, 0, 4, 18}};
    for (const auto& expected : enumerations) {
        const shader::ShaderFormatFacts facts = FormatFacts(expected.format);
        Array<shader::ShaderLibraryCombination> combinations(manager_test::TestAllocator());
        REQUIRE(shader::EnumerateShaderLibraryCombinations(
            registry.Types(), registry.VertexInputTypes(), facts, shader::ShaderLibraryKind::Engine,
            false, combinations));
        constexpr usize LightGridTypeCount = 5;
        constexpr usize InstanceCullTypeCount = 4;
        constexpr usize HeightFogTypeCount = 1;
        // 굴절 적용 PS와 합성판(28.4.1절 RS5c2)이다.
        constexpr usize DistortionApplyTypeCount = 2;
        // sky atmosphere LUT CS 다섯(28.5절 RS5d2, 먼 하늘빛 LUT 28.8절 RS5g)과 하늘 pass PS
        // 하나다.
        constexpr usize SkyAtmosphereTypeCount = 6;
        // 후처리 사슬 CS 여덟(histogram·노출·CombineLUT·bloom 둘·TAA 둘·TAA 뒤 AfterMotionBlur
        // 합성 — 28.4.2절 RS5c3)과 PS 셋(tone map·FXAA·spatial upscale)이다(29장 RS6a–d).
        // 광선 축 TAA CS 하나(40.5h절 LS1c), 노출 readback 판 CS 하나(51.4.1절 PP1a)와 Basic 노출
        // CS 하나(51.4.2절 PP1b2)와 지역 노출 grid·log 휘도 CS 둘(51.4.3절 PP1c1)을 더한다.
        // exposure fusion setup·섞기 CS 둘(51.4.4절 PP1d), canvas 글자 PS 하나(51.4.5절 PP1e1)와
        // 지역 노출 가시화·칸 섞기 PS 둘(51.4.5절 PP1e2)과 HDR 가시화 PS·histogram 축소
        // CS(51.4.5절 PP1e3)를 더한다. illuminance 노출 축소 휘도 CS와 histogram 진단 출력 판
        // (51.4.6절 PP1f4), DOF 가시화 PS(51.5.11절 PP2f)와 움직임 가시화 PS 둘(51.6.8절 PP3d·
        // PP3e), ACES 출력 변환 LUT CS 둘(51.8절 PP5a), 색 보정 가시화 CS 둘(51.8.7절 PP5b),
        // 후처리 머티리얼 자리의 복사 PS(51.9.6절 PP6c), SMAA PS 셋(53.8절 FU8)을 더한다.
        constexpr usize PostChainTypeCount = 36;
        // custom stencil 복사 PS(51.9.5절 PP6b)다.
        constexpr usize CustomStencilCopyTypeCount = 1;
        // motion vector offset 합치기 PS(54.7절 TS5b)다.
        constexpr usize MotionVectorOffsetTypeCount = 1;
        // 셰이더 print 타입 일곱(52.12절 TLV7b1 — 모든 경로)이다.
        constexpr usize DebugPrintTypeCount = 7;
        // DOF CS(51.5.5절 PP2a1): setup 다섯, flatten 하나, dilate 셋, 이웃 비교용 축소 둘, 밉 넷,
        // 입력 시간 필터 여덟(51.5.6절 PP2a2), 조리개 모양 LUT 하나, gather 스물여섯(구멍 메움은
        // 조리개 모양이 없다), postfilter 넷(51.5.7절 PP2b), 밝은 점 고르기 둘,
        // 묶기 하나, 흩뿌리기 VS 둘과 PS 여덟(51.5.8·51.5.10절), 합치기 서른여덟(품질 0은
        // 여섯, 1·2는 열여섯씩 — 51.5.9절 PP2d) 퍼뮤테이션이다.
        constexpr usize DepthOfFieldTypeCount = 105;
        // motion blur(51.6.5절 PP3b): velocity 펴기 CS 하나, 타일 범위·넓히기 CS와 필터 CS가 방향
        // 수 둘씩, 타일 그리기 VS·PS 하나씩이다.
        constexpr usize MotionBlurTypeCount = 9;
        // 렌즈·필름(51.7절 PP4): film grain 합 CS, lens flare 그리기 VS·PS와 합치기 CS,
        // 렌즈 왜곡 LUT·hit proxy·장면 색 옮기기 CS와 왜곡 PS다.
        constexpr usize LensTypeCount = 8;
        // convolution bloom CS(51.8.11절 PP5c): 커널 재기·줄이기 일곱, 커널 필터 둘, 커널 크기
        // 맞춤과 배율 하나씩, FFT 넷 × 줄 길이 둘이다.
        constexpr usize ConvolutionBloomTypeCount = 19;
        // sky light capture CS 넷(30.2절 RS7a1), 반사 capture face·복사 CS 둘(30.3절 RS7b)과 지정
        // cube 복사 CS 하나(RS7b5b), 조도 행 옮기기 CS 하나(30.6.12절)다.
        constexpr usize SkyLightCaptureTypeCount = 8;
        // deferred decal VS 하나(30.5절 개정 136 — 두 경로, 정점 입력 축 없음)다. decal PS는
        // 머티리얼 타입이라 엔진 열거에 없다.
        constexpr usize DecalVertexTypeCount = 1;
        // 장면 색 복사 PS 하나(28.7절 RS5f)다.
        constexpr usize SceneColorCopyTypeCount = 1;
        // 분리 반투명 합성 PS 하나(28.4.2절 RS5c3)와 alpha 통과 판(46.8절 HO5)이다.
        constexpr usize TranslucencyComposeTypeCount = 2;
        // 반투명 holdout 초기화·합성 PS 둘(46.7절 HO4)이다.
        constexpr usize TranslucentHoldoutTypeCount = 2;
        // 하늘·안개·굴절 적용·거친 굴절 적용 표본별 PS 넷, 장면 색 복사 MSAA 판 하나, 분리 반투명
        // 합성 MSAA 판 둘(alpha 통과 — HO5), 볼륨 구름 합성 MSAA 판
        // 넷(기본·MinMax·Nearest·Holdout)과 반투명 holdout MSAA 판 둘(HO4) × 표본 수 퍼뮤테이션
        // 둘(31.9절 RS8b1·28.7절 RS5f·28.4.2절 RS5c3·44.5f절 VC6g·46장 — 기본 경로 Forward+)이다.
        constexpr usize MsaaPassCombinationCount = 13 * 2;
        // rect light 텍스처 atlas 채움·축소 PS 둘(32.14절 RS9e2c)이다.
        constexpr usize RectLightAtlasTypeCount = 2;
        // 광원, toon, specular profile atlas의 채우기 PS 하나씩이다.
        constexpr usize ProfileAtlasTypeCount = 3;
        // VoxelConeTracing voxel화 CS 둘(36.5절 VC2b)과 voxel AO CS(36.4a절 VC3b — 모든 경로)다.
        // 6방향 축소 CS(36.6d절 BW5d), voxel AO 키우기 CS(36.7.6절 VC8d), 지형 voxel화 CS(45.2.12절
        // TNR1d3c)를 더한다.
        constexpr usize VoxelizeTypeCount = 9;
        // 위치 전용 depth 하나 + 그림자 엔진 메시 타입 둘 + Wireframe 엔진 타입 둘(42.5c절 RN6c) ×
        // 그리는 정점 입력 여섯(StaticMesh·SkinnedMesh — 38.5a절 RS12a, SkinnedMeshMorph — 38.5c절
        // RS12c, SkinnedMeshCloth — 38.5e절 RS12e, Terrain — 45.2.8절 TNR1b2, SplineMesh
        // — 56.5절)과 velocity 엔진 타입 둘 × 메시 정점 입력 다섯(지형은 velocity pass에 없다
        // — 45.2.6절)이다. hit proxy VS·PS와 선택 깊이 PS(49장 SP-RN2)도 그리는 정점 입력마다다.
        constexpr usize DrawnEngineMeshTypeCount = 8;
        constexpr usize DrawnVertexInputCount = 6;
        constexpr usize VelocityTypeCount = 2;
        constexpr usize MeshVertexInputCount = 5;
        // morph gather CS(38.5c절 RS12c)와 천 변형 CS(38.5e절 RS12e — 모두 모든 경로)다.
        constexpr usize MorphGatherTypeCount = 2;
        // 볼륨 안개 CS 셋(40.5b절 VF2 — 모든 경로)이다.
        constexpr usize VolumetricFogTypeCount = 4;
        // 단순 요소 VS 하나, PS 퍼뮤테이션 여섯(출력 부호화 둘·hit proxy 하나 × sprite — 39.5a절
        // RS13a·39.5c절 RS13c·49.8절 SP-RN2c), 합성 PS 퍼뮤테이션 넷(sprite × 그룹
        // 깊이)과 그룹 깊이 pass의 빈 PS 하나(39.5f절, 모든 경로)다.
        constexpr usize SimpleElementTypeCount = 12;
        // 그림자 캐시 복사 PS 하나(43.5c절 BW3a — 모든 경로)다.
        constexpr usize ShadowCacheCopyTypeCount = 1;
        // 광선 축 PS 다섯(40.5g절 LS1b — 모든 경로)과 미리 흐림 PS 하나다.
        constexpr usize LightShaftTypeCount = 6;
        // 볼륨 머티리얼 voxel화 엔진 VS 하나(40.5i절 VF5 — PS는 머티리얼 타입이라 엔진 열거에
        // 없다)다.
        constexpr usize VolumetricFogVoxelizeTypeCount = 1;
        // 볼륨 구름 1/2 깊이·합성 PS 둘(44.5b절 VC2 — 추적 PS는 머티리얼 타입), 재구성 PS(44.5c절
        // VC3)와 그림자 맵 CS 둘(44.5d절 VC4 — 그림자 추적 PS는 머티리얼 타입), sky AO 원뿔 필터
        // CS(44.5e절 VC5b), 구름 위 고품질 공중 원근·안개 PS 둘(44.5f절 VC6h1), 재구성 PS 안개
        // 판(44.5f절 VC6h3)이다. min·max 깊이 PS 둘·MinMax 합성·재구성 셋, Nearest·Holdout 합성
        // 둘과 전체 해상도 재구성 둘(44.5g절 VC7·VC8)을 더한다.
        constexpr usize VolumetricCloudTypeCount = 18;
        // 하늘 capture 구름 합성 PS 하나(44.5f절 VC6d1 — 모든 경로)다.
        constexpr usize SkyCloudComposeTypeCount = 1;
        // 거친 굴절 CS 둘과 적용 PS 둘(53.10절 FU10 — 표본별 판은 MSAA 판 수에 든다)이다.
        constexpr usize RoughRefractionTypeCount = 4;
        // 편집 picking 모음 CS 단계 일곱과 선택 외곽선 PS 하나(49장 SP-RN2)다.
        constexpr usize EditorPickTypeCount = 8;
        // 가상 텍스처의 페이지 테이블을 고치는 VS·PS(VirtualTexture 4.2절 — 모든 경로)다.
        constexpr usize VirtualTexturePageTableTypeCount = 2;
        const usize expectedCount =
            VirtualTexturePageTableTypeCount + expected.virtualTexturePageCombinations +
            DrawnEngineMeshTypeCount * DrawnVertexInputCount +
            VelocityTypeCount * MeshVertexInputCount + MorphGatherTypeCount +
            VolumetricFogTypeCount + SimpleElementTypeCount + ShadowCacheCopyTypeCount +
            expected.hzbPermutations + LightGridTypeCount + InstanceCullTypeCount +
            HeightFogTypeCount + DistortionApplyTypeCount + RoughRefractionTypeCount +
            SkyAtmosphereTypeCount + PostChainTypeCount + SkyLightCaptureTypeCount +
            DecalVertexTypeCount + SceneColorCopyTypeCount + TranslucencyComposeTypeCount +
            TranslucentHoldoutTypeCount + MsaaPassCombinationCount + RectLightAtlasTypeCount +
            ProfileAtlasTypeCount + VoxelizeTypeCount + LightShaftTypeCount +
            VolumetricFogVoxelizeTypeCount + VolumetricCloudTypeCount + expected.fsrCombinations +
            expected.frameGenerationCombinations + expected.superResolutionCombinations +
            expected.radiaCombinations + expected.distanceFieldCombinations +
            expected.polyteCombinations + expected.virtualShadowCombinations +
            SkyCloudComposeTypeCount + EditorPickTypeCount + expected.bakedLightingCombinations +
            DebugPrintTypeCount + DepthOfFieldTypeCount + MotionBlurTypeCount + LensTypeCount +
            ConvolutionBloomTypeCount + CustomStencilCopyTypeCount + MotionVectorOffsetTypeCount +
            expected.heterogeneousVolumeCombinations + expected.sparseVolumeTextureCombinations +
            expected.illuminanceMeterStampCombinations + expected.rayTracingCombinations;
        if (combinations.Size() != expectedCount) {
            PrintRendererShaderCombinationCounts(expected.format, combinations);
        }

        CHECK(combinations.Size() == expectedCount);
        usize hzbCombinations = 0;
        for (const shader::ShaderLibraryCombination& combination : combinations) {
            CHECK((combination.type->flags & shader::ShaderTypeMaterialShader) == 0);
            if (combination.type == hzb) {
                ++hzbCombinations;
                CHECK(combination.vertexInputType == shader::NoVertexInputType);
            } else if ((combination.type->flags & shader::ShaderTypeVertexInputAxis) == 0) {
                CHECK(combination.vertexInputType == shader::NoVertexInputType);
            } else {
                CHECK(combination.vertexInputType == render::StaticMeshVertexInputName.hash ||
                      combination.vertexInputType == render::SkinnedMeshVertexInputName.hash ||
                      combination.vertexInputType == render::SkinnedMeshMorphVertexInputName.hash ||
                      combination.vertexInputType == render::SkinnedMeshClothVertexInputName.hash ||
                      combination.vertexInputType == render::SplineMeshVertexInputName.hash ||
                      combination.vertexInputType == render::TerrainVertexInputName.hash);
                const bool velocity = combination.type == FindType("VelocityPositionOnlyVertex") ||
                                      combination.type == FindType("VelocityPositionOnlyPixel");
                CHECK(!(velocity &&
                        combination.vertexInputType == render::TerrainVertexInputName.hash));
            }
        }

        CHECK(hzbCombinations == expected.hzbPermutations);
        // 두 경로를 쿠킹하면 Deferred 조명 PS 퍼뮤테이션 넷(ClearCoat 아래 법선·Eye 홍채 법선
        // — 32.4절 RS9a2·32.10.4절 RS9b5b), SubsurfaceProfile 재합성 PS 하나(32.6.13절 RS9b2b),
        // 화면 AO CS 여섯, 산란 타일 분류 CS 둘(32.8.3절 RS9b3a)과 setup·분리형 CS 둘(32.8.4절
        // RS9b3b), SingleLayerWater 합성 PS 하나(32.13절 RS9d3c), 반사 합성 PS 퍼뮤테이션 넷(34.2절
        // RS10a), SSR PS 품질 넷(34.2절 RS10b)·SSR 시간 필터 PS 하나(RS10c), DefaultLit 전용 조명
        // PS 하나(43.5b절 BW2), 반투명 조명 볼륨 clear·표본 대조 CS 둘(52.5절 TLV1)과
        // 광원 주입 CS 하나(52.6절 TLV2), 공간 필터 CS 하나(52.9절 TLV4a), ambient cubemap 주입 CS
        // 하나와 합성 PS 퍼뮤테이션 넷(52.9절 TLV4b), temporal CS 하나(52.10절 TLV5a)가
        // 더해진다(정점 입력 축 없음). 표지 소비(52.11절 TLV5b3)가 주입·필터·temporal CS를 Bool
        // 퍼뮤테이션 둘로 늘리고(+3) 표지 CS 넷(dilate·gather·간접 인자·표지 밖 복사)을 더한다.
        // voxel 구 시각화 VS·PS(52.12절 TLV7a), 볼륨 debug CS 둘(TLV7b2)과 illuminance 노출 계산
        // CS 퍼뮤테이션 넷(51.4.6절 PP1f4), Toon 조명·반사 합성 PS 퍼뮤테이션 둘씩, 표면 저장
        // 시각화 PS 하나(LayeredSurface 13.4절), 정적 AO PS(30.6.8절 RS7e3)와 다층 표면 PS를
        // 더한다. 결과가 같은 퍼뮤테이션은 세지 않는다(DeferredLightingPermutationMask).
        shader::ShaderFormatFacts bothPaths = facts;
        bothPaths.renderPaths = shader::AllShaderRenderPaths;
        Array<shader::ShaderLibraryCombination> withDeferred(manager_test::TestAllocator());
        REQUIRE(shader::EnumerateShaderLibraryCombinations(
            registry.Types(), registry.VertexInputTypes(), bothPaths,
            shader::ShaderLibraryKind::Engine, false, withDeferred));
        const usize deferredOnlyCount = 63 + expected.layeredSurfaceCombinations;
        if (withDeferred.Size() != combinations.Size() + deferredOnlyCount) {
            PrintRendererShaderCombinationCounts("both paths", withDeferred);
        }

        CHECK(withDeferred.Size() == combinations.Size() + deferredOnlyCount);
    }

    // 엔진 메시 타입은 메시 정점 입력(StaticMesh·SkinnedMesh — 38.5a절 RS12a, SkinnedMeshMorph —
    // 38.5c절 RS12c, SkinnedMeshCloth — 38.5e절 RS12e, SplineMesh — 56.5절)을 컴파일하고 다른 정점
    // 입력 타입은 빠진다.
    // Terrain(45.2.8절 TNR1b2)은 위치 전용 depth·그림자·Wireframe만 받고 velocity는 받지 않는다.
    const shader::ShaderFormatFacts d3d12 = FormatFacts("D3D12_SM6");
    for (const StringView name : engineTypes) {
        const shader::ShaderTypeDesc* type = FindType(name);
        CHECK(type->shouldCompile(render::StaticMeshVertexInputName.hash, 0, d3d12));
        CHECK(type->shouldCompile(render::SkinnedMeshVertexInputName.hash, 0, d3d12));
        CHECK(type->shouldCompile(render::SkinnedMeshMorphVertexInputName.hash, 0, d3d12));
        CHECK(type->shouldCompile(render::SkinnedMeshClothVertexInputName.hash, 0, d3d12));
        CHECK(type->shouldCompile(render::SplineMeshVertexInputName.hash, 0, d3d12));
        CHECK(!type->shouldCompile(shader::ShaderTypeNameHash("ParticleSprite"), 0, d3d12));
        const bool velocity = name != StringView("DepthPositionOnlyVertex");
        CHECK(type->shouldCompile(render::TerrainVertexInputName.hash, 0, d3d12) == !velocity);
        // 입자는 위치 전용 셰이더가 없다(53.13절 FU13).
        CHECK(!type->shouldCompile(render::PlumeSpriteVertexInputName.hash, 0, d3d12));
        CHECK(!type->shouldCompile(render::PlumeRibbonVertexInputName.hash, 0, d3d12));
        CHECK(!type->shouldCompile(render::PlumeMeshVertexInputName.hash, 0, d3d12));
    }

    const StringView terrainEngineTypes[] = {"ShadowDepthPositionOnlyVertex",
                                             "ShadowDepthLinearPixel", "WireframeVertex",
                                             "WireframePixel"};
    for (const StringView name : terrainEngineTypes) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        CHECK(type->shouldCompile(render::TerrainVertexInputName.hash, 0, d3d12));
        CHECK(!type->shouldCompile(render::PlumeSpriteVertexInputName.hash, 0, d3d12));
        CHECK(!type->shouldCompile(render::PlumeRibbonVertexInputName.hash, 0, d3d12));
        CHECK(!type->shouldCompile(render::PlumeMeshVertexInputName.hash, 0, d3d12));
    }
}

TEST(RendererShaders_SampleRatePassTypes) {
    // 하늘·안개·굴절 적용·분리 반투명 합성(28.4.2절 RS5c3) 표본별 PS(Renderer 31.9절 RS8b1): 1표본
    // 판과 같은 원문, 진입점
    // …MsaaPixel, 퍼뮤테이션 MSAA_SAMPLE_COUNT {4, 2}(RenderBase MSAA resolve와 같은 번호), 요구
    // 기능 sampleRateShading, 정점 입력 축 없음, 렌더 경로 Forward+만(Deferred는 1표본), 파라미터는
    // 1표본 판과 수가 같다.
    const struct {
        const char* msaa;
        const char* single;
        shader::ShaderTypeName name;
    } pairs[] = {
        {"HeightFogMsaaPixel", "HeightFogPixel", render::HeightFogMsaaPixelType},
        {"SkyAtmosphereMsaaPixel", "SkyAtmospherePixel", render::SkyAtmosphereMsaaPixelType},
        {"DistortionApplyMsaaPixel", "DistortionApplyPixel", render::DistortionApplyMsaaPixelType},
        {"RoughRefractionApplyMsaaPixel", "RoughRefractionApplyPixel",
         render::RoughRefractionApplyMsaaPixelType},
        {"TranslucencyComposeMsaaPixel", "TranslucencyComposePixel",
         render::TranslucencyComposeMsaaPixelType},
        {"TranslucencyComposePassthroughMsaaPixel", "TranslucencyComposePassthroughPixel",
         render::TranslucencyComposePassthroughMsaaPixelType},
        {"TranslucentHoldoutInitMsaaPixel", "TranslucentHoldoutInitPixel",
         render::TranslucentHoldoutInitMsaaPixelType},
        {"TranslucentHoldoutComposeMsaaPixel", "TranslucentHoldoutComposePixel",
         render::TranslucentHoldoutComposeMsaaPixelType},
        {"VolumetricCloudComposeMsaaPixel", "VolumetricCloudComposePixel",
         render::VolumetricCloudComposeMsaaPixelType}};
    for (const auto& pair : pairs) {
        const shader::ShaderTypeDesc* msaa = FindType(pair.msaa);
        const shader::ShaderTypeDesc* single = FindType(pair.single);
        REQUIRE(msaa != nullptr && single != nullptr);
        CHECK(msaa->nameHash == pair.name.hash);
        CHECK(msaa->stage == shader::ShaderStagePixel && msaa->flags == 0);
        CHECK(msaa->renderPaths == shader::ShaderRenderPathForwardPlus &&
              msaa->owner == shader::ShaderTypeOwner::Engine);
        CHECK(single->renderPaths == 0);
        CHECK(msaa->entryPoint == StringView(pair.msaa));
        CHECK(msaa->sourcePath == single->sourcePath);
        CHECK(msaa->requiredFeatures == shader::ShaderFeatureSampleRateShading);
        CHECK(single->requiredFeatures == 0);
        CHECK(msaa->parameterLayouts.Size() == single->parameterLayouts.Size());
        REQUIRE(msaa->permutation.dimensions.Size() == 1);
        auto domain = shader::ValidateShaderPermutationDomain(msaa->permutation);
        REQUIRE(domain);
        CHECK(domain.Value() == render::MsaaShaderSampleCountCount);
        const uint32 sampleCounts[] = {2, 4};
        for (const uint32 samples : sampleCounts) {
            CHECK(shader::ShaderPermutationValueId(msaa->permutation.dimensions[0],
                                                   static_cast<int32>(samples))
                      .Value() == render::MsaaSampleCountPermutation(samples));
        }
    }

    // 형식에 sampleRateShading이 없으면 엔진 열거에서 빠진다(1표본 판은 남는다).
    shader::ShaderTypeRegistry registry(manager_test::TestAllocator());
    REQUIRE(registry.Register(render::RendererShaderTypes()));
    REQUIRE(registry.RegisterVertexInputTypes(render::RendererVertexInputTypes()));
    REQUIRE(registry.Freeze());
    shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
    REQUIRE((facts.features & shader::ShaderFeatureSampleRateShading) != 0);
    Array<shader::ShaderLibraryCombination> with(manager_test::TestAllocator());
    REQUIRE(shader::EnumerateShaderLibraryCombinations(
        registry.Types(), registry.VertexInputTypes(), facts, shader::ShaderLibraryKind::Engine,
        false, with));
    facts.features &= ~shader::ShaderFeatureSampleRateShading;
    Array<shader::ShaderLibraryCombination> without(manager_test::TestAllocator());
    REQUIRE(shader::EnumerateShaderLibraryCombinations(
        registry.Types(), registry.VertexInputTypes(), facts, shader::ShaderLibraryKind::Engine,
        false, without));
    // 하늘·안개·굴절 적용·거친 굴절 적용·분리 반투명 합성 둘·볼륨 구름 합성
    // 넷(기본·MinMax·Nearest·Holdout)·반투명 holdout 둘이다(장면 색 복사 MSAA 판은 요구 기능이 없어
    // 남는다). 다른 기능(compute·typed UAV load)을 요구하는 타입은 그대로 남는다.
    constexpr usize MsaaPassCombinationCount = 12 * 2;
    CHECK(with.Size() == without.Size() + MsaaPassCombinationCount);
    for (const shader::ShaderLibraryCombination& combination : without) {
        CHECK((combination.type->requiredFeatures & shader::ShaderFeatureSampleRateShading) == 0);
    }

    // Deferred 경로만 쿠킹하면 기능이 있어도 표본별 PS가 빠진다.
    facts.features |= shader::ShaderFeatureSampleRateShading;
    facts.renderPaths = shader::ShaderRenderPathDeferred;
    Array<shader::ShaderLibraryCombination> deferred(manager_test::TestAllocator());
    REQUIRE(shader::EnumerateShaderLibraryCombinations(
        registry.Types(), registry.VertexInputTypes(), facts, shader::ShaderLibraryKind::Engine,
        false, deferred));
    for (const shader::ShaderLibraryCombination& combination : deferred) {
        CHECK((combination.type->requiredFeatures & shader::ShaderFeatureSampleRateShading) == 0);
    }
}

// 볼륨 라이트맵을 쓰는 CS는 ambient 형식마다 하나다(30.6.10절 RS7e4). GLES는 RGBA16F만 컴파일한다.
TEST(RendererShaders_VolumeLightmapAmbientFormats) {
    constexpr uint32 Packed = static_cast<uint32>(render::VolumeLightmapAmbientFormat::R11g11b10f);
    constexpr uint32 Half = static_cast<uint32>(render::VolumeLightmapAmbientFormat::Rgba16f);
    const shader::ShaderFormatFacts d3d12 = FormatFacts("D3D12_SM6");
    const shader::ShaderFormatFacts gles = FormatFacts("GLES31_PC");
    for (const char* name : {"VolumeLightmapUploadCompute", "VolumeLightmapCopyCompute"}) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        CHECK(type->permutation.dimensions.Size() == 1);
        CHECK(type->shouldCompile(shader::NoVertexInputType, Packed, d3d12));
        CHECK(type->shouldCompile(shader::NoVertexInputType, Half, d3d12));
        CHECK(!type->shouldCompile(shader::NoVertexInputType, Packed, gles));
        CHECK(type->shouldCompile(shader::NoVertexInputType, Half, gles));
    }

    const shader::ShaderTypeDesc* indirection = FindType("VolumeLightmapIndirectionCompute");
    REQUIRE(indirection != nullptr);
    CHECK(indirection->permutation.dimensions.IsEmpty());
}

TEST(RendererShaders_MaterialCapabilityTier) {
    // 실제 형식 정의의 등급이다(셰이더 시스템 12.1절 개정 73 — DXC 셰이더 모델과 따로다).
    using material::MaterialCapabilityTierOf;
    CHECK(MaterialCapabilityTierOf(FormatFacts("D3D12_SM6")) == MaterialCapabilityTier::Sm6);
    CHECK(MaterialCapabilityTierOf(FormatFacts("D3D11_SM5")) == MaterialCapabilityTier::Sm5);
    // VULKAN_SM5·METAL_SM5는 DXC 6_0으로 컴파일하지만 UE처럼 SM5 등급이다.
    CHECK(FormatFacts("VULKAN_SM5").shaderModel.major == 6);
    CHECK(MaterialCapabilityTierOf(FormatFacts("VULKAN_SM5")) == MaterialCapabilityTier::Sm5);
    CHECK(MaterialCapabilityTierOf(FormatFacts("METAL_SM5")) == MaterialCapabilityTier::Sm5);
    // GLES31_PC는 Pc와 Mobile 둘 다지만 Mobile 등급이다(21.4절).
    CHECK(MaterialCapabilityTierOf(FormatFacts("GLES31_PC")) == MaterialCapabilityTier::Mobile);
    CHECK(MaterialCapabilityTierOf(FormatFacts("GLES31_ANDROID")) ==
          MaterialCapabilityTier::Mobile);
}

// 반투명·물 pass 타입은 CloudShadowSampling을 읽는다(44.5d절 VC4b3b — 정점 구름 그림자): 반투명은
// 메시 pass 넷·Fog·SkyAtmosphere·SkyLight 뒤, 물은 메시 pass 일곱 뒤 마지막 레이아웃이다.
// 볼륨 조명 투명 pass(52.12절 TLV6a)는 투명 pass 레이아웃 여덟 뒤 TranslucencyLightingVolume을
// 읽고, Deferred 경로만, 엔트리는 투명 pass와 같은 이름(원문만 다르다)이다.
TEST(RendererShaders_TranslucentVolumePassLayouts) {
    const StringView names[] = {"TranslucentVolumeVertex", "TranslucentVolumePixel"};
    const StringView entries[] = {"TranslucentVertex", "TranslucentPixel"};
    for (usize index = 0; index < 2; ++index) {
        const shader::ShaderTypeDesc* type = FindType(names[index]);
        const shader::ShaderTypeDesc* forward = FindType(entries[index]);
        REQUIRE(type != nullptr && forward != nullptr);
        CHECK(type->entryPoint == entries[index]);
        CHECK(type->sourcePath == StringView("/Engine/Private/BasePass/TranslucentVolumePass.rsf"));
        CHECK(type->renderPaths == shader::DeferredShaderRenderPaths);
        CHECK(type->stage == forward->stage);
        CHECK((type->flags & shader::ShaderTypeMaterialShader) != 0);
        REQUIRE(type->parameterLayouts.Size() == 10);
        CHECK(type->parameterLayouts[9].name == StringView("VirtualTextureFeedback"));
        for (usize layout = 0; layout < 8; ++layout) {
            CHECK(type->parameterLayouts[layout].name == forward->parameterLayouts[layout].name);
        }

        CHECK(type->parameterLayouts[8].name == StringView("TranslucencyLightingVolume"));
    }
}

// 반투명 그림자 깊이 pass(52.12절 TLV6c2)는 메시 pass 넷 + TranslucentShadowDepth를 읽고 경로를
// 가리지 않으며 투명 블렌드 머티리얼만 컴파일한다.
TEST(RendererShaders_TranslucentShadowDepthPassLayouts) {
    const StringView names[] = {"TranslucentShadowDepthVertex", "TranslucentShadowDepthPixel"};
    for (const StringView name : names) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        CHECK(type->entryPoint == name);
        CHECK(type->sourcePath == StringView("/Engine/Private/Shadow/TranslucentShadowDepth.rsf"));
        CHECK(type->renderPaths == 0);
        CHECK((type->flags & shader::ShaderTypeMaterialShader) != 0);
        REQUIRE(type->parameterLayouts.Size() == 5);
        CHECK(type->parameterLayouts[4].name == StringView("TranslucentShadowDepth"));
    }
}

TEST(RendererShaders_TranslucentAndWaterReadCloudShadowSampling) {
    const StringView translucentTypes[] = {"TranslucentVertex", "TranslucentPixel"};
    const StringView waterTypes[] = {"SingleLayerWaterVertex", "SingleLayerWaterForwardPixel",
                                     "SingleLayerWaterGBufferPixel"};
    for (const StringView name : translucentTypes) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        REQUIRE(type->parameterLayouts.Size() == 9);
        CHECK(type->parameterLayouts[8].name == StringView("VirtualTextureFeedback"));
        CHECK(type->parameterLayouts[7].name == StringView("CloudShadowSampling"));
    }

    for (const StringView name : waterTypes) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        REQUIRE(type->parameterLayouts.Size() == 9);
        CHECK(type->parameterLayouts[8].name == StringView("VirtualTextureFeedback"));
        CHECK(type->parameterLayouts[7].name == StringView("CloudShadowSampling"));
    }
}

// 편집 Lightmap Density 타입(Ignis 14.19.3절)은 개발용 목록에만 들고, 진단 버퍼가 없는 형식에서도
// 컴파일한다. 머티리얼 타입은 불투명 갈래의 마스크나 WPO 머티리얼만이다. 엔진 타입은 그리는 정점
// 입력(메시 다섯, 지형)만이고, 정점이 view마다 다른 입자는 늘 머티리얼 타입으로 그린다. Polyte와
// render target의 사각형은 이 pass가 없다.
TEST(RendererShaders_LightmapDensityTypes) {
    constexpr uint64 Bundle = 7;
    constexpr usize StageCount = 2;
    constexpr usize DrawnInputCount = 6;
    constexpr usize ParticleInputCount = 3;
    constexpr usize MaterialInputCount = DrawnInputCount + ParticleInputCount;
    constexpr usize OtherInputCount = 2;
    REQUIRE(render::RendererVertexInputTypes().Size() == MaterialInputCount + OtherInputCount);
    const auto isDensity = [](const shader::ShaderTypeDesc& type) noexcept {
        return type.name.StartsWith("LightmapDensity");
    };
    MaterialShaderTraits plain(manager_test::TestAllocator());
    plain.shadingModels = Bit(ShadingModel::DefaultLit);
    MaterialShaderTraits masked(manager_test::TestAllocator());
    masked.shadingModels = Bit(ShadingModel::DefaultLit);
    masked.blendMode = BlendMode::Masked;
    masked.usesOpacityMask = true;
    MaterialShaderTraits moved(manager_test::TestAllocator());
    moved.shadingModels = Bit(ShadingModel::DefaultLit);
    moved.usesWpo = true;
    MaterialShaderTraits translucent(manager_test::TestAllocator());
    translucent.shadingModels = Bit(ShadingModel::DefaultLit);
    translucent.blendMode = BlendMode::Translucent;
    translucent.usesWpo = true;
    const struct {
        const MaterialShaderTraits* traits;
        usize count;
    } materials[] = {{&plain, StageCount * ParticleInputCount},
                     {&masked, StageCount * MaterialInputCount},
                     {&moved, StageCount * MaterialInputCount},
                     {&translucent, 0}};
    for (const bool hasDebugBuffer : {true, false}) {
        shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
        if (!hasDebugBuffer) {
            facts.features &= ~static_cast<uint32>(shader::ShaderFeatureDebugPixelUav);
        }

        for (const bool development : {true, false}) {
            const auto count = [&](const Array<shader::ShaderLibraryCombination>& plans) noexcept {
                usize found = 0;
                for (const shader::ShaderLibraryCombination& plan : plans) {
                    if (isDensity(*plan.type)) {
                        ++found;
                        CHECK(plan.developmentOnly);
                        CHECK(shader::ShaderLibraryCombinationFeatures(plan) == 0u);
                    }
                }

                return found;
            };
            Array<shader::ShaderLibraryCombination> engine(manager_test::TestAllocator());
            REQUIRE(shader::EnumerateShaderLibraryCombinations(
                render::RendererShaderTypes(), render::RendererVertexInputTypes(), facts,
                shader::ShaderLibraryKind::Engine, development, engine));
            CHECK(count(engine) == (development ? StageCount * DrawnInputCount : 0u));
            for (const auto& material : materials) {
                const Array<uint8> bytes = TraitsBytes(*material.traits);
                Array<shader::ShaderLibraryCombination> plans(manager_test::TestAllocator());
                REQUIRE(shader::EnumerateMaterialShaderCombinations(
                    render::RendererShaderTypes(), render::RendererVertexInputTypes(), facts,
                    bytes.View(), Bundle, development, plans));
                CHECK(count(plans) == (development ? material.count : 0u));
            }
        }
    }

    // 진단 버퍼를 쓰는 개발용 타입은 PS만 그 기능을 요구한다.
    const shader::ShaderTypeDesc* const wireframe = FindType("WireframePixel");
    const shader::ShaderTypeDesc* const density = FindType("LightmapDensityPixel");
    const shader::ShaderTypeDesc* const vertex = FindType("WireframeVertex");
    REQUIRE((wireframe != nullptr && density != nullptr && vertex != nullptr));
    CHECK(shader::ShaderUsesDebugBuffer(*wireframe, true));
    CHECK(!shader::ShaderUsesDebugBuffer(*wireframe, false));
    CHECK(!shader::ShaderUsesDebugBuffer(*vertex, true));
    CHECK(!shader::ShaderUsesDebugBuffer(*density, true));
}

// grass map 셰이더는 GrassWeight 출력이 있는 Surface 머티리얼의 Terrain 정점 입력에만 있다.
TEST(RendererShaders_TerrainGrassNeedsTheOutput) {
    for (const bool grass : {false, true}) {
        MaterialShaderTraits traits(manager_test::TestAllocator());
        traits.shadingModels = Bit(ShadingModel::DefaultLit);
        traits.usesTerrainGrass = grass;
        const Array<uint8> bytes = TraitsBytes(traits);
        for (const StringView format : {StringView("D3D12_SM6"), StringView("D3D11_SM5"),
                                        StringView("VULKAN_SM5"), StringView("GLES31_PC")}) {
            Array<shader::ShaderLibraryCombination> plans(manager_test::TestAllocator());
            REQUIRE(shader::EnumerateMaterialShaderCombinations(
                render::RendererShaderTypes(), render::RendererVertexInputTypes(),
                FormatFacts(format), bytes.View(), 7, false, plans));
            usize terrain = 0;
            usize other = 0;
            for (const shader::ShaderLibraryCombination& plan : plans) {
                if (plan.type->nameHash != render::TerrainGrassVertexType.hash &&
                    plan.type->nameHash != render::TerrainGrassPixelType.hash) {
                    continue;
                }

                const bool isTerrain = plan.vertexInputType == render::TerrainVertexInputName.hash;
                terrain += isTerrain ? 1u : 0u;
                other += isTerrain ? 0u : 1u;
            }

            CHECK(terrain == (grass ? 2u : 0u) && other == 0);
        }
    }
}

// 표면 물리 재질 셰이더는 그 출력이 있는 Surface 머티리얼에, 메시 정점 입력마다 있다. 엔진 기본
// 머티리얼에는 없다.
TEST(RendererShaders_SurfaceMaterialTraceNeedsTheOutput) {
    const uint64 meshInputs[] = {
        render::StaticMeshVertexInputName.hash, render::SkinnedMeshVertexInputName.hash,
        render::SkinnedMeshMorphVertexInputName.hash, render::SkinnedMeshClothVertexInputName.hash,
        render::SplineMeshVertexInputName.hash};
    constexpr usize StagesPerInput = 2;
    constexpr usize MeshInputCount = sizeof(meshInputs) / sizeof(meshInputs[0]);
    struct Case {
        bool traced;
        bool engineDefault;
        usize expected;
    };
    const Case cases[] = {
        {false, false, 0}, {true, false, StagesPerInput * MeshInputCount}, {false, true, 0}};
    for (const Case& test : cases) {
        MaterialShaderTraits traits(manager_test::TestAllocator());
        traits.shadingModels = Bit(ShadingModel::DefaultLit);
        traits.usesSurfaceMaterialTrace = test.traced;
        traits.engineDefaultMaterial = test.engineDefault;
        const Array<uint8> bytes = TraitsBytes(traits);
        for (const StringView format : {StringView("D3D12_SM6"), StringView("D3D11_SM5"),
                                        StringView("VULKAN_SM5"), StringView("GLES31_PC")}) {
            Array<shader::ShaderLibraryCombination> plans(manager_test::TestAllocator());
            REQUIRE(shader::EnumerateMaterialShaderCombinations(
                render::RendererShaderTypes(), render::RendererVertexInputTypes(),
                FormatFacts(format), bytes.View(), 7, false, plans));
            usize mesh = 0;
            usize other = 0;
            for (const shader::ShaderLibraryCombination& plan : plans) {
                if (plan.type->nameHash != render::SurfaceMaterialTraceVertexType.hash &&
                    plan.type->nameHash != render::SurfaceMaterialTracePixelType.hash) {
                    continue;
                }

                bool isMesh = false;
                for (const uint64 input : meshInputs) {
                    isMesh = isMesh || plan.vertexInputType == input;
                }

                mesh += isMesh ? 1u : 0u;
                other += isMesh ? 0u : 1u;
            }

            CHECK(mesh == test.expected && other == 0);
        }
    }
}

// 가상 텍스처의 페이지를 그리는 셰이더(VirtualTexture 6.3절)는 RuntimeVirtualTextureOutput 노드에
// 연결한 출력이 있는 Surface 머티리얼에만, 정적 메시와 스플라인 메시와 지형 정점 입력에만 있다.
// PS는 머티리얼이 내는 출력을 적는 퍼뮤테이션만 있다. 엔진 기본 머티리얼은 여섯을 다 갖는다.
TEST(RendererShaders_VirtualTexturePagesFollowTheOutputs) {
    using material::MaterialVirtualTextureOutput;
    using material::VirtualTextureOutputBit;
    using render::RuntimeVirtualTexturePassOutput;
    const auto permutation = [](RuntimeVirtualTexturePassOutput output) noexcept {
        return 1u << static_cast<uint32>(output);
    };
    const uint32 color = permutation(RuntimeVirtualTexturePassOutput::BaseColor);
    const uint32 rough = permutation(RuntimeVirtualTexturePassOutput::BaseColorNormalRoughness);
    const uint32 specular = permutation(RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular);
    const uint32 mask4 = permutation(RuntimeVirtualTexturePassOutput::Mask4);
    const uint32 height = permutation(RuntimeVirtualTexturePassOutput::WorldHeight);
    const uint32 displacement = permutation(RuntimeVirtualTexturePassOutput::Displacement);
    const uint8 colorBit = VirtualTextureOutputBit(MaterialVirtualTextureOutput::BaseColor);
    const uint8 heightBit = VirtualTextureOutputBit(MaterialVirtualTextureOutput::WorldHeight);
    struct Case {
        uint8 outputs;
        MaterialDomain domain;
        bool engineDefault;
        // PS가 있는 퍼뮤테이션의 bit다. 0이면 VS도 없다.
        uint32 permutations;
    };
    const Case cases[] = {{0, MaterialDomain::Surface, false, 0},
                          {colorBit, MaterialDomain::Surface, false, color | rough | specular},
                          {VirtualTextureOutputBit(MaterialVirtualTextureOutput::Normal),
                           MaterialDomain::Surface, false, rough | specular},
                          {VirtualTextureOutputBit(MaterialVirtualTextureOutput::Roughness),
                           MaterialDomain::Surface, false, rough | specular},
                          {VirtualTextureOutputBit(MaterialVirtualTextureOutput::Specular),
                           MaterialDomain::Surface, false, specular},
                          {VirtualTextureOutputBit(MaterialVirtualTextureOutput::Mask),
                           MaterialDomain::Surface, false, specular},
                          {VirtualTextureOutputBit(MaterialVirtualTextureOutput::Mask4),
                           MaterialDomain::Surface, false, mask4},
                          {heightBit, MaterialDomain::Surface, false, height},
                          {VirtualTextureOutputBit(MaterialVirtualTextureOutput::Displacement),
                           MaterialDomain::Surface, false, displacement},
                          {static_cast<uint8>(colorBit | heightBit), MaterialDomain::Surface, false,
                           color | rough | specular | height},
                          {colorBit, MaterialDomain::DeferredDecal, false, 0},
                          {0, MaterialDomain::Surface, true,
                           color | rough | specular | mask4 | height | displacement}};
    for (const Case& expected : cases) {
        MaterialShaderTraits traits(manager_test::TestAllocator());
        traits.domain = expected.domain;
        traits.shadingModels = Bit(ShadingModel::DefaultLit);
        traits.virtualTextureOutputs = expected.outputs;
        traits.engineDefaultMaterial = expected.engineDefault;
        const Array<uint8> bytes = TraitsBytes(traits);
        for (const StringView format :
             {StringView("D3D12_SM6"), StringView("D3D11_SM5"), StringView("VULKAN_SM5"),
              StringView("METAL_SM5"), StringView("GLES31_PC"), StringView("GLES31_ANDROID")}) {
            const shader::ShaderFormatFacts facts = FormatFacts(format);
            Array<shader::ShaderLibraryCombination> plans(manager_test::TestAllocator());
            REQUIRE(shader::EnumerateMaterialShaderCombinations(
                render::RendererShaderTypes(), render::RendererVertexInputTypes(), facts,
                bytes.View(), 7, false, plans));
            const bool available = (facts.features & shader::ShaderFeaturePixelStorage) != 0;
            for (const shader::ShaderVertexInputType& input : render::RendererVertexInputTypes()) {
                const bool drawn =
                    available && (input.id == render::StaticMeshVertexInputName.hash ||
                                  input.id == render::SplineMeshVertexInputName.hash ||
                                  input.id == render::TerrainVertexInputName.hash);
                usize vertices = 0;
                uint32 pixels = 0;
                usize pixelCount = 0;
                for (const shader::ShaderLibraryCombination& plan : plans) {
                    if (plan.vertexInputType != input.id) {
                        continue;
                    }

                    vertices += plan.type->nameHash == render::RuntimeVirtualTextureVertexType.hash
                                    ? 1u
                                    : 0u;
                    if (plan.type->nameHash == render::RuntimeVirtualTexturePixelType.hash) {
                        pixels |= 1u << plan.permutationId;
                        ++pixelCount;
                    }
                }

                CHECK(vertices == (drawn && expected.permutations != 0 ? 1u : 0u));
                CHECK(pixels == (drawn ? expected.permutations : 0u));
                usize expectedPixels = 0;
                for (uint32 bits = pixels; bits != 0; bits &= bits - 1) {
                    ++expectedPixels;
                }

                CHECK(pixelCount == expectedPixels);
            }
        }
    }

    // 종류마다의 PS와 정리 단계다.
    CHECK(render::RuntimeVirtualTexturePassOutputOf(VirtualTextureContent::BaseColor) ==
          RuntimeVirtualTexturePassOutput::BaseColor);
    CHECK(render::RuntimeVirtualTexturePassOutputOf(
              VirtualTextureContent::BaseColorNormalRoughness) ==
          RuntimeVirtualTexturePassOutput::BaseColorNormalRoughness);
    for (const VirtualTextureContent content :
         {VirtualTextureContent::BaseColorNormalSpecular,
          VirtualTextureContent::BaseColorNormalSpecularYCoCg,
          VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg}) {
        CHECK(render::RuntimeVirtualTexturePassOutputOf(content) ==
              RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular);
        CHECK(render::RuntimeVirtualTextureNeedsPacking(content));
    }

    CHECK(render::RuntimeVirtualTexturePassOutputOf(VirtualTextureContent::WorldHeight) ==
          RuntimeVirtualTexturePassOutput::WorldHeight);
    CHECK(render::RuntimeVirtualTexturePassOutputOf(VirtualTextureContent::Displacement) ==
          RuntimeVirtualTexturePassOutput::Displacement);
    CHECK(render::RuntimeVirtualTextureNeedsPacking(VirtualTextureContent::Mask4));
    for (const VirtualTextureContent content :
         {VirtualTextureContent::BaseColor, VirtualTextureContent::BaseColorNormalRoughness,
          VirtualTextureContent::WorldHeight, VirtualTextureContent::Displacement}) {
        CHECK(!render::RuntimeVirtualTextureNeedsPacking(content));
    }
}

// 압축 CS는 높이가 아닌 종류마다 BC와 ETC 둘이고, 정리 CS는 채널을 묶는 종류에만 있다(6.5절). 번호
// 함수가 차원의 값과 맞는지도 본다.
TEST(RendererShaders_VirtualTexturePageComputePermutations) {
    const shader::ShaderTypeDesc* compress =
        FindType(render::RuntimeVirtualTextureCompressComputeType.name);
    const shader::ShaderTypeDesc* pack =
        FindType(render::RuntimeVirtualTexturePackComputeType.name);
    REQUIRE(compress != nullptr && pack != nullptr);
    const shader::ShaderFormatFacts facts = FormatFacts("VULKAN_SM5");
    auto compressCount = shader::ValidateShaderPermutationDomain(compress->permutation);
    auto packCount = shader::ValidateShaderPermutationDomain(pack->permutation);
    REQUIRE(compressCount && packCount);
    CHECK(compressCount.Value() == 2 * render::VirtualTextureContentCount);
    CHECK(packCount.Value() == render::VirtualTextureContentCount);
    for (uint32 index = 0; index < render::VirtualTextureContentCount; ++index) {
        const VirtualTextureContent content = static_cast<VirtualTextureContent>(index);
        for (const bool isEtc : {false, true}) {
            const uint32 id = render::RuntimeVirtualTextureCompressPermutation(content, isEtc);
            uint32 values[2] = {};
            REQUIRE(
                shader::DecodeShaderPermutation(compress->permutation, id, Span<uint32>(values)));
            auto contentValue = shader::ShaderPermutationDefineValue(
                compress->permutation.dimensions[0], values[0]);
            auto etcValue = shader::ShaderPermutationDefineValue(
                compress->permutation.dimensions[1], values[1]);
            REQUIRE(contentValue && etcValue);
            CHECK(contentValue.Value() == static_cast<int32>(index));
            CHECK(etcValue.Value() == (isEtc ? 1 : 0));
            CHECK(compress->shouldCompile(shader::NoVertexInputType, id, facts) ==
                  (content != VirtualTextureContent::WorldHeight));
            // D3D에는 ETC 텍스처가 없다.
            for (const StringView format : {StringView("D3D12_SM6"), StringView("D3D11_SM5")}) {
                CHECK(compress->shouldCompile(shader::NoVertexInputType, id, FormatFacts(format)) ==
                      (content != VirtualTextureContent::WorldHeight && !isEtc));
            }
        }

        CHECK(pack->shouldCompile(shader::NoVertexInputType, index, facts) ==
              render::RuntimeVirtualTextureNeedsPacking(content));
    }

    for (const shader::ShaderTypeDesc* type : {compress, pack}) {
        CHECK((type->requiredFeatures & shader::ShaderFeaturePixelStorage) != 0);
        CHECK(type->stage == shader::ShaderStageCompute);
    }
}

// render target에 그리는 셰이더는 Surface 머티리얼의 RenderTargetQuad 정점 입력에만 있고, 그
// 입력에는 다른 pass가 없다. 블렌드는 가리지 않는다. 엔진 기본 머티리얼에는 없다.
TEST(RendererShaders_RenderTargetQuadPairsOnlyWithItsInput) {
    struct Case {
        MaterialDomain domain;
        BlendMode blendMode;
        bool engineDefault;
        usize count;
    };
    const Case cases[] = {
        {MaterialDomain::Surface, BlendMode::Opaque, false, 2},
        {MaterialDomain::Surface, BlendMode::Masked, false, 2},
        {MaterialDomain::Surface, BlendMode::Translucent, false, 2},
        {MaterialDomain::Surface, BlendMode::Additive, false, 2},
        {MaterialDomain::Surface, BlendMode::Modulate, false, 2},
        {MaterialDomain::Surface, BlendMode::AlphaComposite, false, 2},
        {MaterialDomain::Surface, BlendMode::AlphaHoldout, false, 2},
        {MaterialDomain::Surface, BlendMode::TranslucentColoredTransmittance, false, 2},
        {MaterialDomain::Surface, BlendMode::Opaque, true, 0},
        {MaterialDomain::UserInterface, BlendMode::Translucent, false, 0},
        {MaterialDomain::PostProcess, BlendMode::Opaque, false, 0},
        {MaterialDomain::DeferredDecal, BlendMode::Translucent, false, 0},
        {MaterialDomain::Volume, BlendMode::Additive, false, 0}};
    for (const Case& expected : cases) {
        MaterialShaderTraits traits(manager_test::TestAllocator());
        traits.domain = expected.domain;
        traits.blendMode = expected.blendMode;
        traits.shadingModels = Bit(ShadingModel::DefaultLit);
        traits.engineDefaultMaterial = expected.engineDefault;
        const Array<uint8> bytes = TraitsBytes(traits);
        for (const StringView format :
             {StringView("D3D12_SM6"), StringView("D3D11_SM5"), StringView("VULKAN_SM5"),
              StringView("METAL_SM5"), StringView("GLES31_PC")}) {
            Array<shader::ShaderLibraryCombination> plans(manager_test::TestAllocator());
            REQUIRE(shader::EnumerateMaterialShaderCombinations(
                render::RendererShaderTypes(), render::RendererVertexInputTypes(),
                FormatFacts(format), bytes.View(), 7, false, plans));
            usize paired = 0;
            usize mixed = 0;
            for (const shader::ShaderLibraryCombination& plan : plans) {
                const bool quadType =
                    plan.type->nameHash == render::RenderTargetQuadVertexType.hash ||
                    plan.type->nameHash == render::RenderTargetQuadPixelType.hash;
                const bool quadInput =
                    plan.vertexInputType == render::RenderTargetQuadVertexInputName.hash;
                paired += quadType && quadInput ? 1u : 0u;
                mixed += quadType != quadInput ? 1u : 0u;
            }

            CHECK(paired == expected.count && mixed == 0);
        }
    }
}

// 엔진 기본 머티리얼은 머티리얼 pass마다, 그 타입을 거르지 않는 정점 입력마다 셰이더를 갖는다
// (쿠킹의 완결 검사 DefaultMaterialComplete와 같은 조건이다).
TEST(RendererShaders_EngineDefaultMaterialIsComplete) {
    MaterialShaderTraits traits(manager_test::TestAllocator());
    traits.shadingModels = Bit(ShadingModel::DefaultLit);
    traits.engineDefaultMaterial = true;
    const Array<uint8> bytes = TraitsBytes(traits);
    for (const StringView format :
         {StringView("D3D12_SM6"), StringView("D3D11_SM5"), StringView("VULKAN_SM5"),
          StringView("METAL_SM5"), StringView("GLES31_PC")}) {
        shader::ShaderFormatFacts facts = FormatFacts(format);
        facts.renderPaths = shader::ShaderRenderPathsForFormat(
            shader::ShaderRenderPathForwardPlus | shader::ShaderRenderPathDeferred, facts.features);
        for (const shader::ShaderTypeDesc* type : render::RendererShaderTypes()) {
            constexpr uint32 Skipped =
                shader::ShaderTypeDevelopmentOnly | shader::ShaderTypeDomainSpecific;
            if ((type->flags & shader::ShaderTypeMaterialShader) == 0 ||
                (type->flags & Skipped) != 0 ||
                (type->flags & shader::ShaderTypeVertexInputAxis) == 0 ||
                !shader::ShaderTypeAvailableInFormat(*type, facts)) {
                continue;
            }

            for (const shader::ShaderVertexInputType& input : render::RendererVertexInputTypes()) {
                if (!input.usedWithMaterials ||
                    (input.shouldCompile != nullptr && !input.shouldCompile(*type, 0, facts))) {
                    continue;
                }

                const bool compiled = type->materialShouldCompile == nullptr ||
                                      type->materialShouldCompile(bytes.View(), input.id, 0, facts);
                CHECK(compiled);
                if (!compiled) {
                    printf("%.*s has no shader for %.*s\n",
                           static_cast<int>(type->name.ByteCount()), type->name.Data(),
                           static_cast<int>(input.name.ByteCount()), input.name.Data());
                }
            }
        }
    }

    const shader::ShaderTypeDesc* velocity = FindType("VelocityMaterialVertex");
    REQUIRE(velocity != nullptr);
    shader::ShaderFormatFacts deferred = FormatFacts("D3D12_SM6");
    deferred.renderPaths = shader::ShaderRenderPathDeferred;
    for (const shader::ShaderVertexInputType& input : render::RendererVertexInputTypes()) {
        CHECK((input.shouldCompile != nullptr && !input.shouldCompile(*velocity, 0, deferred)) ==
              (input.name == StringView("Terrain") ||
               input.id == render::RenderTargetQuadVertexInputName.hash));
    }
}

// 움직이는 표면의 정점 CS는 WPO를 쓰는 Surface 머티리얼과 엔진 기본 머티리얼만, 메시와 지형 정점
// 입력마다, 광선 추적을 쓰는 형식에서만 컴파일한다(Docs/Design/RayScene 4.7절).
TEST(RendererShaders_RayVertexDeformCompilesForMovingMeshes) {
    const shader::ShaderTypeDesc* type = FindType(render::RayVertexDeformComputeType.name);
    REQUIRE(type != nullptr);
    CHECK(type->stage == shader::ShaderStageCompute);
    MaterialShaderTraits still(manager_test::TestAllocator());
    still.shadingModels = Bit(ShadingModel::DefaultLit);
    MaterialShaderTraits waving(manager_test::TestAllocator());
    waving.shadingModels = Bit(ShadingModel::DefaultLit);
    waving.usesWpo = true;
    MaterialShaderTraits decal(manager_test::TestAllocator());
    decal.domain = MaterialDomain::DeferredDecal;
    decal.usesWpo = true;
    for (const StringView format : {StringView("D3D12_SM6"), StringView("VULKAN_SM5"),
                                    StringView("D3D11_SM5"), StringView("GLES31_PC")}) {
        const shader::ShaderFormatFacts facts = FormatFacts(format);
        const bool rays = (facts.features & shader::ShaderFeatureRayQuery) != 0;
        CHECK(rays == (format == StringView("D3D12_SM6") || format == StringView("VULKAN_SM5")));
        CHECK(shader::ShaderTypeAvailableInFormat(*type, facts) == rays);
    }

    const shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
    usize inputs = 0;
    for (const shader::ShaderVertexInputType& input : render::RendererVertexInputTypes()) {
        const bool mesh = input.id == render::StaticMeshVertexInputName.hash ||
                          input.id == render::SkinnedMeshVertexInputName.hash ||
                          input.id == render::SkinnedMeshMorphVertexInputName.hash ||
                          input.id == render::SkinnedMeshClothVertexInputName.hash ||
                          input.id == render::SplineMeshVertexInputName.hash ||
                          input.id == render::TerrainVertexInputName.hash;
        const auto compiles = [&](const MaterialShaderTraits& traits) noexcept {
            const Array<uint8> bytes = TraitsBytes(traits);
            return input.shouldCompile(*type, 0, facts) &&
                   type->materialShouldCompile(bytes.View(), input.id, 0, facts);
        };
        inputs += mesh ? 1u : 0u;
        CHECK(compiles(waving) == mesh);
        CHECK(!compiles(still) && !compiles(decal));
    }

    CHECK(inputs == 6);
}

// 불투명도 CS는 불투명도 마스크를 쓰는 Surface 머티리얼과, 히트의 머티리얼을 쿠킹하면 Additive가
// 아닌 반투명 머티리얼을 정적 메시와 지형 정점 입력으로, 광선 추적을 쓰는 형식에서만 컴파일한다
// (Docs/Design/RayScene 8.2.3절과 10.13.4절).
TEST(RendererShaders_RayOpacityCompilesForSeeThroughMaterials) {
    const shader::ShaderTypeDesc* type = FindType(render::RayOpacityComputeType.name);
    REQUIRE(type != nullptr);
    CHECK(type->stage == shader::ShaderStageCompute);
    MaterialShaderTraits solid(manager_test::TestAllocator());
    solid.shadingModels = Bit(ShadingModel::DefaultLit);
    MaterialShaderTraits masked(manager_test::TestAllocator());
    masked.shadingModels = Bit(ShadingModel::DefaultLit);
    masked.blendMode = BlendMode::Masked;
    masked.usesOpacityMask = true;
    MaterialShaderTraits decal(manager_test::TestAllocator());
    decal.domain = MaterialDomain::DeferredDecal;
    decal.usesOpacityMask = true;
    for (const StringView format : {StringView("D3D12_SM6"), StringView("VULKAN_SM5"),
                                    StringView("D3D11_SM5"), StringView("GLES31_PC")}) {
        const shader::ShaderFormatFacts facts = FormatFacts(format);
        CHECK(shader::ShaderTypeAvailableInFormat(*type, facts) ==
              ((facts.features & shader::ShaderFeatureRayQuery) != 0));
    }

    MaterialShaderTraits translucent(manager_test::TestAllocator());
    translucent.shadingModels = Bit(ShadingModel::DefaultLit);
    translucent.blendMode = BlendMode::Translucent;
    MaterialShaderTraits additive(manager_test::TestAllocator());
    additive.shadingModels = Bit(ShadingModel::DefaultLit);
    additive.blendMode = BlendMode::Additive;
    for (const bool hitMaterials : {false, true}) {
        shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
        facts.rayHitMaterials = hitMaterials;
        for (const shader::ShaderVertexInputType& input : render::RendererVertexInputTypes()) {
            const auto compiles = [&](const MaterialShaderTraits& traits) noexcept {
                const Array<uint8> bytes = TraitsBytes(traits);
                return (input.shouldCompile == nullptr || input.shouldCompile(*type, 0, facts)) &&
                       type->materialShouldCompile(bytes.View(), input.id, 0, facts);
            };
            const bool supported = input.id == render::StaticMeshVertexInputName.hash ||
                                   input.id == render::TerrainVertexInputName.hash;
            CHECK(compiles(masked) == supported);
            CHECK(compiles(translucent) == (supported && hitMaterials));
            CHECK(!compiles(solid) && !compiles(decal) && !compiles(additive));
        }
    }
}

// 히트에 데칼을 쌓는 CS는 프로젝트가 켠 쿠킹의 DeferredDecal 머티리얼 가운데 표면이나 자체발광을
// 쓰는 것만, 광선 추적을 쓰는 형식에서만 컴파일한다(Docs/Design/RayScene 10.15.3절).
TEST(RendererShaders_RayDecalCompilesWhenTheProjectAsks) {
    const shader::ShaderTypeDesc* type = FindType(render::RayDecalSurfaceComputeType.name);
    REQUIRE(type != nullptr);
    CHECK(type->stage == shader::ShaderStageCompute && type->renderPaths == 0);
    CHECK(type->flags == (shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific));
    for (const StringView format : {StringView("D3D12_SM6"), StringView("VULKAN_SM5"),
                                    StringView("D3D11_SM5"), StringView("GLES31_PC")}) {
        const shader::ShaderFormatFacts facts = FormatFacts(format);
        CHECK(shader::ShaderTypeAvailableInFormat(*type, facts) ==
              ((facts.features & shader::ShaderFeatureRayQuery) != 0));
    }

    for (const bool asked : {false, true}) {
        shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
        facts.rayHitMaterials = asked;
        const auto compiles = [&](MaterialDomain domain, uint8 writes) noexcept {
            MaterialShaderTraits traits(manager_test::TestAllocator());
            traits.domain = domain;
            traits.blendMode = BlendMode::Translucent;
            traits.shadingModels = Bit(ShadingModel::DefaultLit);
            traits.decalWrites = writes;
            const Array<uint8> bytes = TraitsBytes(traits);
            return type->materialShouldCompile(bytes.View(), shader::NoVertexInputType, 0, facts);
        };
        for (const uint8 writes :
             {material::MaterialDecalWriteBaseColor, material::MaterialDecalWriteNormal,
              material::MaterialDecalWriteRoughness, material::MaterialDecalWriteEmissive}) {
            CHECK(compiles(MaterialDomain::DeferredDecal, writes) == asked);
            CHECK(!compiles(MaterialDomain::Surface, writes));
        }

        CHECK(!compiles(MaterialDomain::DeferredDecal, 0));
        CHECK(
            !compiles(MaterialDomain::DeferredDecal, material::MaterialDecalWriteAmbientOcclusion));
    }
}

// 히트의 표면 CS는 프로젝트가 켠 쿠킹의 Surface 머티리얼(하늘은 빼고)을 메시와 지형 정점
// 입력마다, 광선 추적을 쓰는 형식에서만 컴파일한다(Docs/Design/RayScene 8.3.4절).
TEST(RendererShaders_RayHitSurfaceCompilesWhenTheProjectAsks) {
    const shader::ShaderTypeDesc* type = FindType(render::RayHitSurfaceComputeType.name);
    REQUIRE(type != nullptr);
    CHECK(type->stage == shader::ShaderStageCompute);
    MaterialShaderTraits solid(manager_test::TestAllocator());
    solid.shadingModels = Bit(ShadingModel::DefaultLit);
    MaterialShaderTraits masked(manager_test::TestAllocator());
    masked.shadingModels = Bit(ShadingModel::DefaultLit);
    masked.blendMode = BlendMode::Masked;
    masked.usesOpacityMask = true;
    MaterialShaderTraits translucent(manager_test::TestAllocator());
    translucent.shadingModels = Bit(ShadingModel::DefaultLit);
    translucent.blendMode = BlendMode::TranslucentColoredTransmittance;
    MaterialShaderTraits sky(manager_test::TestAllocator());
    sky.shadingModels = Bit(ShadingModel::Unlit);
    sky.isSky = true;
    MaterialShaderTraits fallback(manager_test::TestAllocator());
    fallback.shadingModels = Bit(ShadingModel::DefaultLit);
    fallback.engineDefaultMaterial = true;
    MaterialShaderTraits water(manager_test::TestAllocator());
    water.shadingModels = Bit(ShadingModel::SingleLayerWater);
    for (const StringView format : {StringView("D3D12_SM6"), StringView("VULKAN_SM5"),
                                    StringView("D3D11_SM5"), StringView("GLES31_PC")}) {
        const shader::ShaderFormatFacts facts = FormatFacts(format);
        CHECK(shader::ShaderTypeAvailableInFormat(*type, facts) ==
              ((facts.features & shader::ShaderFeatureRayQuery) != 0));
    }

    for (const bool asked : {false, true}) {
        shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
        CHECK(!facts.rayHitMaterials);
        facts.rayHitMaterials = asked;
        usize inputs = 0;
        for (const shader::ShaderVertexInputType& input : render::RendererVertexInputTypes()) {
            const bool mesh = input.id == render::StaticMeshVertexInputName.hash ||
                              input.id == render::SkinnedMeshVertexInputName.hash ||
                              input.id == render::SkinnedMeshMorphVertexInputName.hash ||
                              input.id == render::SkinnedMeshClothVertexInputName.hash ||
                              input.id == render::SplineMeshVertexInputName.hash ||
                              input.id == render::TerrainVertexInputName.hash;
            const auto compiles = [&](const MaterialShaderTraits& traits) noexcept {
                const Array<uint8> bytes = TraitsBytes(traits);
                return (input.shouldCompile == nullptr || input.shouldCompile(*type, 0, facts)) &&
                       type->materialShouldCompile(bytes.View(), input.id, 0, facts);
            };
            inputs += mesh ? 1u : 0u;
            CHECK(compiles(solid) == (asked && mesh));
            CHECK(compiles(masked) == (asked && mesh));
            CHECK(compiles(fallback) == (asked && mesh));
            CHECK(compiles(translucent) == (asked && mesh));
            CHECK(compiles(water) == (asked && mesh));
            CHECK(!compiles(sky));
        }

        CHECK(inputs == 6);
    }
}

// Polyte 정점 입력은 base pass 넷, 머티리얼 래스터 둘과 그 compute 둘, 머티리얼 velocity 둘,
// 머티리얼 그림자 둘, custom depth·집기·선택 넷, Radia 카드 둘만, 64 bit 이미지가 있는 형식의
// Deferred 경로에서만 컴파일한다(Polyte 6.2.3절).
TEST(RendererShaders_PolyteVertexInputCompilesTheGBufferPasses) {
    const shader::ShaderVertexInputType& polyte = render::RendererVertexInputTypes()[8];
    REQUIRE(polyte.id == render::PolyteVertexInputName.hash && polyte.shouldCompile != nullptr);
    for (const StringView format : {StringView("D3D12_SM6"), StringView("VULKAN_SM5"),
                                    StringView("D3D11_SM5"), StringView("METAL_SM5")}) {
        shader::ShaderFormatFacts facts = FormatFacts(format);
        facts.renderPaths = shader::ShaderRenderPathDeferred;
        const bool supported =
            format == StringView("D3D12_SM6") || format == StringView("VULKAN_SM5");
        usize compiled = 0;
        for (const shader::ShaderTypeDesc* type : render::RendererShaderTypes()) {
            if ((type->flags & shader::ShaderTypeVertexInputAxis) != 0 &&
                polyte.shouldCompile(*type, 0, facts)) {
                ++compiled;
                // 표면을 되찾는 자원을 선언해야 리플렉션 대조가 그 멤버를 찾는다.
                const bool raster = type->nameHash == render::PolyteMaterialRasterVertexType.hash ||
                                    type->nameHash == render::PolyteMaterialRasterPixelType.hash;
                const bool shadow = type->nameHash == render::PolyteShadowMaterialVertexType.hash ||
                                    type->nameHash == render::PolyteShadowMaterialPixelType.hash;
                const bool view =
                    type->nameHash == render::PolyteViewDepthMaterialVertexType.hash ||
                    type->nameHash == render::PolyteViewDepthMaterialPixelType.hash ||
                    type->nameHash == render::PolyteHitProxyMaterialPixelType.hash ||
                    type->nameHash == render::PolyteEditorSelectionMaterialPixelType.hash ||
                    type->nameHash == render::PolyteRadiaCardVertexType.hash ||
                    type->nameHash == render::PolyteRadiaCardPixelType.hash;
                const bool compute =
                    type->nameHash == render::PolyteMaterialRasterClusterComputeType.hash ||
                    type->nameHash == render::PolyteMaterialRasterPatchComputeType.hash;
                const bool shadowCompute =
                    type->nameHash == render::PolyteShadowMaterialClusterComputeType.hash ||
                    type->nameHash == render::PolyteShadowMaterialPatchComputeType.hash;
                const StringView resources =
                    raster           ? StringView("PolyteMaterialRasterResources")
                    : compute        ? StringView("PolyteMaterialComputeResources")
                    : shadowCompute  ? StringView("PolyteShadowMaterialComputeResources")
                    : shadow || view ? StringView("PolyteClusterListResources")
                                     : StringView("PolyteSurfaceResources");
                usize found = 0;
                for (const shader::ShaderParameterLayout& layout : type->parameterLayouts) {
                    found += layout.name == resources ? 1u : 0u;
                }

                CHECK(found == 1);
            }
        }

        CHECK(compiled == (supported ? 20u : 0u));
        facts.renderPaths = shader::ShaderRenderPathForwardPlus;
        CHECK(!polyte.shouldCompile(*FindType("GBufferPixel"), 0, facts));
    }
}

// 머티리얼이 깊이나 velocity를 정할 때만 그 pass의 Polyte 판이 더해진다(Polyte 5.7절과 6.1.2절).
TEST(RendererShaders_PolytePassesFollowTheTraits) {
    struct Case {
        bool wpo = false;
        bool pdo = false;
        bool mask = false;
        bool responsive = false;
        bool motionOffset = false;
        bool displacement = false;
        usize raster = 0;
        usize velocity = 0;
        usize shadow = 0;
        usize compute = 0;
        usize shadowCompute = 0;
    };

    const Case cases[] = {{},
                          {.wpo = true, .raster = 2, .velocity = 2, .shadow = 2},
                          {.pdo = true, .raster = 2, .velocity = 2},
                          {.mask = true, .raster = 2, .shadow = 2},
                          {.responsive = true, .velocity = 2},
                          {.motionOffset = true, .velocity = 2},
                          {.displacement = true,
                           .raster = 2,
                           .velocity = 2,
                           .shadow = 2,
                           .compute = 2,
                           .shadowCompute = 2},
                          {.mask = true,
                           .displacement = true,
                           .raster = 2,
                           .velocity = 2,
                           .shadow = 2,
                           .compute = 2,
                           .shadowCompute = 2}};
    for (const bool engineDefault : {false, true}) {
        for (const Case& value : cases) {
            MaterialShaderTraits traits(manager_test::TestAllocator());
            traits.shadingModels = Bit(ShadingModel::DefaultLit);
            traits.engineDefaultMaterial = engineDefault;
            traits.usesWpo = value.wpo;
            traits.usesPdo = value.pdo;
            traits.usesOpacityMask = value.mask;
            traits.blendMode = value.mask ? BlendMode::Masked : BlendMode::Opaque;
            traits.usesTemporalResponsiveness = value.responsive;
            traits.usesMotionVectorOffset = value.motionOffset;
            traits.usesDisplacement = value.displacement;
            const Array<uint8> bytes = TraitsBytes(traits);
            for (const uint32 paths :
                 {shader::ShaderRenderPathForwardPlus, shader::ShaderRenderPathDeferred}) {
                shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
                facts.renderPaths = paths;
                Array<shader::ShaderLibraryCombination> plans(manager_test::TestAllocator());
                REQUIRE(shader::EnumerateMaterialShaderCombinations(
                    render::RendererShaderTypes(), render::RendererVertexInputTypes(), facts,
                    bytes.View(), 7, false, plans));
                usize raster = 0;
                usize velocity = 0;
                usize shadow = 0;
                usize viewDepth = 0;
                usize compute = 0;
                usize shadowCompute = 0;
                for (const shader::ShaderLibraryCombination& plan : plans) {
                    if (plan.vertexInputType != render::PolyteVertexInputName.hash) {
                        continue;
                    }

                    const uint64 type = plan.type->nameHash;
                    raster += type == render::PolyteMaterialRasterVertexType.hash ||
                                      type == render::PolyteMaterialRasterPixelType.hash
                                  ? 1u
                                  : 0u;
                    compute += type == render::PolyteMaterialRasterClusterComputeType.hash ||
                                       type == render::PolyteMaterialRasterPatchComputeType.hash
                                   ? 1u
                                   : 0u;
                    shadowCompute +=
                        type == render::PolyteShadowMaterialClusterComputeType.hash ||
                                type == render::PolyteShadowMaterialPatchComputeType.hash
                            ? 1u
                            : 0u;
                    velocity += type == render::VelocityMaterialVertexType.hash ||
                                        type == render::VelocityMaterialPixelType.hash
                                    ? 1u
                                    : 0u;
                    shadow += type == render::PolyteShadowMaterialVertexType.hash ||
                                      type == render::PolyteShadowMaterialPixelType.hash
                                  ? 1u
                                  : 0u;
                    viewDepth += type == render::PolyteViewDepthMaterialVertexType.hash ||
                                         type == render::PolyteViewDepthMaterialPixelType.hash ||
                                         type == render::PolyteHitProxyMaterialPixelType.hash ||
                                         type == render::PolyteEditorSelectionMaterialPixelType.hash
                                     ? 1u
                                     : 0u;
                }

                const bool deferred = paths == shader::ShaderRenderPathDeferred;
                CHECK(raster == (deferred ? value.raster : 0u));
                // 표면을 미는 머티리얼만 compute로도 그린다(13.4절).
                CHECK(compute == (deferred ? value.compute : 0u));
                CHECK(shadowCompute == (deferred ? value.shadowCompute : 0u));
                // 엔진 기본 머티리얼은 velocity를 늘 컴파일한다(Polyte 6.2.5절).
                CHECK(velocity == (deferred ? (engineDefault ? 2u : value.velocity) : 0u));
                CHECK(shadow == (deferred ? value.shadow : 0u));
                // 깊이를 정하는 머티리얼이면 넷 모두다(5.8.3절).
                CHECK(viewDepth == raster * 2);
            }
        }
    }
}

// 가상 그림자의 풀에 쓰는 형식에서만 그림자 픽셀 셰이더가 저장 이미지 기능을 바란다. 다른 형식에
// 바라면 그 기능이 없는 장치에서 atlas 그림자까지 잃는다(Docs/Design/VirtualShadows 5.6절).
TEST(RendererShaders_ShadowMaterialStorage) {
    struct Shader {
        const shader::ShaderTypeName& vertex;
        const shader::ShaderTypeName& pixel;
        uint64 vertexInput = 0;
    };
    struct Case {
        StringView format;
        bool pool = false;
    };
    const Shader shaders[] = {{render::PolyteShadowMaterialVertexType,
                               render::PolyteShadowMaterialPixelType,
                               render::PolyteVertexInputName.hash},
                              {render::ShadowDepthVertexType, render::ShadowDepthPixelType,
                               render::StaticMeshVertexInputName.hash}};
    const Case cases[] = {{"D3D12_SM6", true},  {"VULKAN_SM5", true}, {"D3D11_SM5", false},
                          {"METAL_SM5", false}, {"GLES31_PC", false}, {"GLES31_ANDROID", false}};
    for (const Shader& each : shaders) {
        const shader::ShaderTypeDesc* const vertex = FindType(each.vertex.name);
        const shader::ShaderTypeDesc* const pixel = FindType(each.pixel.name);
        REQUIRE(vertex != nullptr && pixel != nullptr);
        CHECK(vertex->materialFeatures == nullptr);
        REQUIRE(pixel->materialFeatures != nullptr);
        for (const Case& expected : cases) {
            const uint32 features =
                pixel->materialFeatures({}, each.vertexInput, 0, FormatFacts(expected.format));
            CHECK(features == (expected.pool ? shader::ShaderFeaturePixelStorage : 0u));
        }
    }
}

// 가상 그림자의 엔진 그림자 셰이더는 메시와 지형의 정점 입력마다, 풀이 있는 형식에만 있다
// (Docs/Design/VirtualShadows 5.5절). 입자는 머티리얼의 셰이더로 그린다.
TEST(RendererShaders_VirtualShadowDepthFilter) {
    const shader::ShaderTypeDesc* const types[] = {
        FindType(render::VirtualShadowDepthVertexType.name),
        FindType(render::VirtualShadowDepthPixelType.name)};
    const uint64 meshes[] = {
        render::StaticMeshVertexInputName.hash,       render::SkinnedMeshVertexInputName.hash,
        render::SkinnedMeshMorphVertexInputName.hash, render::SkinnedMeshClothVertexInputName.hash,
        render::SplineMeshVertexInputName.hash,       render::TerrainVertexInputName.hash};
    const uint64 others[] = {render::PolyteVertexInputName.hash};
    for (const shader::ShaderTypeDesc* const type : types) {
        REQUIRE(type != nullptr && type->shouldCompile != nullptr);
        for (const uint64 mesh : meshes) {
            CHECK(type->shouldCompile(mesh, 0, FormatFacts("D3D12_SM6")));
            CHECK(type->shouldCompile(mesh, 0, FormatFacts("VULKAN_SM5")));
            CHECK(!type->shouldCompile(mesh, 0, FormatFacts("D3D11_SM5")));
            CHECK(!type->shouldCompile(mesh, 0, FormatFacts("GLES31_PC")));
        }

        for (const uint64 other : others) {
            CHECK(!type->shouldCompile(other, 0, FormatFacts("D3D12_SM6")));
        }
    }

    CHECK(types[0]->requiredFeatures == 0);
    CHECK(types[1]->requiredFeatures == shader::ShaderFeaturePixelStorage);
}

// 거르기 테이블이다(21.4절): traits 조합 × 형식 등급마다 네 타입의 컴파일 여부가 스펙 식과 같다.
// 라이트맵·볼륨 정책 퍼뮤테이션(Docs/Design/Renderer 30.6.4절 RS7e1·30.6.10절 RS7e4c)은 정적 조명을
// 쿠킹하는 형식, 조명을 받는 불투명·Masked 표면에서만 컴파일한다. 라이트맵은 StaticMesh와
// SplineMesh(56장), Polyte(30.8.3절 RS7e6)만, 볼륨은 지형(30.7.7절 RS7e5d), 입자, Polyte(30.7.13절
// RS7e5f)까지 모두 받는다. Polyte의 정책은 GBuffer pass에만 있다. 지형의 Forward+는 화소 텍스처가
// 16장인 형식에서 정책이 없다(30.7.9절 RL18). 정책 없음은 설정과 상관없이 그대로다.
TEST(RendererShaders_StaticLightingPolicyFilter) {
    constexpr uint32 None = static_cast<uint32>(render::StaticLightingPolicy::None);
    constexpr uint32 Lightmap = static_cast<uint32>(render::StaticLightingPolicy::Lightmap);
    constexpr uint32 Volume = static_cast<uint32>(render::StaticLightingPolicy::Volume);
    const uint64 staticMesh = render::StaticMeshVertexInputName.hash;
    shader::ShaderFormatFacts format = FormatFacts("D3D12_SM6");
    format.renderPaths = shader::AllShaderRenderPaths;
    format.staticLighting = true;
    shader::ShaderFormatFacts disallowed = format;
    disallowed.staticLighting = false;

    MaterialShaderTraits lit(manager_test::TestAllocator());
    lit.shadingModels = Bit(ShadingModel::DefaultLit);
    MaterialShaderTraits masked(manager_test::TestAllocator());
    masked.shadingModels = Bit(ShadingModel::DefaultLit);
    masked.blendMode = BlendMode::Masked;
    masked.usesOpacityMask = true;
    MaterialShaderTraits unlit(manager_test::TestAllocator());
    unlit.shadingModels = Bit(ShadingModel::Unlit);
    MaterialShaderTraits translucent(manager_test::TestAllocator());
    translucent.shadingModels = Bit(ShadingModel::DefaultLit);
    translucent.blendMode = BlendMode::Translucent;
    MaterialShaderTraits sky(manager_test::TestAllocator());
    sky.shadingModels = Bit(ShadingModel::DefaultLit);
    sky.isSky = true;
    MaterialShaderTraits engineDefault(manager_test::TestAllocator());
    engineDefault.shadingModels = Bit(ShadingModel::DefaultLit);
    engineDefault.engineDefaultMaterial = true;
    const Array<uint8> litBytes = TraitsBytes(lit);
    const Array<uint8> maskedBytes = TraitsBytes(masked);
    const Array<uint8> unlitBytes = TraitsBytes(unlit);
    const Array<uint8> translucentBytes = TraitsBytes(translucent);
    const Array<uint8> skyBytes = TraitsBytes(sky);
    const Array<uint8> engineDefaultBytes = TraitsBytes(engineDefault);
    for (const char* name : {"ForwardOpaqueVertex", "ForwardOpaquePixel", "GBufferVertex",
                             "GBufferPixel", "LayeredGBufferVertex", "LayeredGBufferPixel"}) {
        const shader::ShaderTypeDesc* type = FindType(name);
        REQUIRE(type != nullptr);
        // 픽셀 쪽은 피드백 차원이 뒤에 하나 더 있다(VirtualTexture 7.8절).
        const bool pixel = StringView(name).EndsWith("Pixel");
        REQUIRE(type->permutation.dimensions.Size() == (pixel ? 2u : 1u));
        CHECK(type->permutation.dimensions[0].kind == shader::ShaderPermutationKind::Enum);
        CHECK(type->permutation.dimensions[0].defineName == "STATIC_LIGHTING_POLICY");
        const auto compiles = [&](const Array<uint8>& traits, uint64 vertexInput,
                                  uint32 permutation,
                                  const shader::ShaderFormatFacts& facts) noexcept {
            return type->materialShouldCompile(traits.View(), vertexInput, permutation, facts);
        };
        CHECK(compiles(unlitBytes, staticMesh, None, format));
        CHECK(compiles(litBytes, staticMesh, None, disallowed));
        CHECK(compiles(litBytes, render::SplineMeshVertexInputName.hash, None, format));
        for (const uint64 mesh : {staticMesh, render::SplineMeshVertexInputName.hash}) {
            for (const uint32 policy : {Lightmap, Volume}) {
                CHECK(compiles(litBytes, mesh, policy, format));
                CHECK(compiles(maskedBytes, mesh, policy, format));
                CHECK(!compiles(unlitBytes, mesh, policy, format));
                CHECK(!compiles(translucentBytes, mesh, policy, format));
                CHECK(!compiles(skyBytes, mesh, policy, format));
                CHECK(!compiles(litBytes, mesh, policy, disallowed));
            }
        }

        const uint64 terrain = render::TerrainVertexInputName.hash;
        const bool isForward = StringView(name).StartsWith("Forward");
        CHECK(compiles(litBytes, terrain, None, format));
        CHECK(!compiles(litBytes, terrain, Lightmap, format));
        CHECK(compiles(litBytes, terrain, Volume, format));
        CHECK(compiles(maskedBytes, terrain, Volume, format));
        CHECK(!compiles(maskedBytes, terrain, Lightmap, format));
        CHECK(compiles(engineDefaultBytes, terrain, Volume, format));
        CHECK(!compiles(engineDefaultBytes, terrain, Lightmap, format));
        CHECK(!compiles(skyBytes, terrain, Volume, format));
        CHECK(!compiles(unlitBytes, terrain, Volume, format));
        CHECK(!compiles(litBytes, terrain, Volume, disallowed));
        struct FormatRow {
            const char* id;
            bool isLimited;
        };
        const FormatRow formats[] = {{"D3D11_SM5", false}, {"GLES31_PC", true}};
        for (const FormatRow& row : formats) {
            shader::ShaderFormatFacts other = FormatFacts(row.id);
            other.renderPaths = shader::AllShaderRenderPaths;
            other.staticLighting = true;
            CHECK(compiles(litBytes, terrain, None, other));
            CHECK(compiles(litBytes, terrain, Volume, other) == (!row.isLimited || !isForward));
            CHECK(compiles(litBytes, staticMesh, Volume, other));
            CHECK(compiles(litBytes, render::PlumeSpriteVertexInputName.hash, Volume, other));
        }

        for (const uint64 volumeOnly :
             {render::SkinnedMeshVertexInputName.hash, render::SkinnedMeshMorphVertexInputName.hash,
              render::SkinnedMeshClothVertexInputName.hash, render::PlumeSpriteVertexInputName.hash,
              render::PlumeRibbonVertexInputName.hash, render::PlumeMeshVertexInputName.hash}) {
            CHECK(compiles(litBytes, volumeOnly, None, format));
            CHECK(!compiles(litBytes, volumeOnly, Lightmap, format));
            CHECK(compiles(litBytes, volumeOnly, Volume, format));
            CHECK(!compiles(unlitBytes, volumeOnly, Volume, format));
            CHECK(!compiles(litBytes, volumeOnly, Volume, disallowed));
        }

        const uint64 polyte = render::PolyteVertexInputName.hash;
        CHECK(compiles(litBytes, polyte, None, format));
        for (const uint32 policy : {Lightmap, Volume}) {
            CHECK(compiles(litBytes, polyte, policy, format) == !isForward);
            CHECK(compiles(engineDefaultBytes, polyte, policy, format) == !isForward);
            CHECK(!compiles(unlitBytes, polyte, policy, format));
            CHECK(!compiles(litBytes, polyte, policy, disallowed));
        }
    }
}

// 투명·볼륨 조명 투명·물 pass도 같은 정책을 갖는다(30.7절 RS7e5b). TranslucentPass는 화소 텍스처가
// 16장인 형식에서 정책을 컴파일하지 않는다(30.7.9절 RL18).
TEST(RendererShaders_StaticLightingPolicyFilterForTranslucentAndWater) {
    constexpr uint32 None = static_cast<uint32>(render::StaticLightingPolicy::None);
    constexpr uint32 Lightmap = static_cast<uint32>(render::StaticLightingPolicy::Lightmap);
    constexpr uint32 Volume = static_cast<uint32>(render::StaticLightingPolicy::Volume);
    const uint64 staticMesh = render::StaticMeshVertexInputName.hash;

    MaterialShaderTraits opaque(manager_test::TestAllocator());
    opaque.shadingModels = Bit(ShadingModel::DefaultLit);
    opaque.engineDefaultMaterial = true;
    MaterialShaderTraits surface(manager_test::TestAllocator());
    surface.shadingModels = Bit(ShadingModel::DefaultLit);
    surface.blendMode = BlendMode::Translucent;
    surface.translucencyLightingMode = TranslucencyLightingMode::SurfacePerPixelLighting;
    MaterialShaderTraits volumetric(manager_test::TestAllocator());
    volumetric.shadingModels = Bit(ShadingModel::DefaultLit);
    volumetric.blendMode = BlendMode::Translucent;
    volumetric.translucencyLightingMode = TranslucencyLightingMode::VolumetricDirectional;
    MaterialShaderTraits unlit(manager_test::TestAllocator());
    unlit.shadingModels = Bit(ShadingModel::Unlit);
    unlit.blendMode = BlendMode::Translucent;
    MaterialShaderTraits water(manager_test::TestAllocator());
    water.shadingModels = Bit(ShadingModel::SingleLayerWater);
    const Array<uint8> opaqueBytes = TraitsBytes(opaque);
    const Array<uint8> surfaceBytes = TraitsBytes(surface);
    const Array<uint8> volumetricBytes = TraitsBytes(volumetric);
    const Array<uint8> unlitBytes = TraitsBytes(unlit);
    const Array<uint8> waterBytes = TraitsBytes(water);

    struct Row {
        const char* type;
        const Array<uint8>& lit;
        // 텍스처가 16장인 형식에서도 정책을 갖는가다.
        bool fitsLimitedFormat;
    };

    const Row rows[] = {
        {"TranslucentVertex", surfaceBytes, false},
        {"TranslucentPixel", surfaceBytes, false},
        {"TranslucentVertex", volumetricBytes, false},
        {"TranslucentPixel", volumetricBytes, false},
        {"TranslucentVolumeVertex", volumetricBytes, true},
        {"TranslucentVolumePixel", volumetricBytes, true},
        {"SingleLayerWaterVertex", waterBytes, true},
        {"SingleLayerWaterForwardPixel", waterBytes, true},
        {"SingleLayerWaterGBufferPixel", waterBytes, true},
    };
    for (const StringView id : {StringView("D3D12_SM6"), StringView("VULKAN_SM5"),
                                StringView("D3D11_SM5"), StringView("GLES31_PC")}) {
        shader::ShaderFormatFacts format = FormatFacts(id);
        format.renderPaths = shader::AllShaderRenderPaths;
        format.staticLighting = true;
        shader::ShaderFormatFacts disallowed = format;
        disallowed.staticLighting = false;
        const bool isLimited = id == StringView("GLES31_PC");
        CHECK(render::StaticLightingPassFitsFormat(render::StaticLightingPass::Translucent,
                                                   staticMesh, format) == !isLimited);
        const uint64 terrain = render::TerrainVertexInputName.hash;
        CHECK(render::StaticLightingPassFitsFormat(render::StaticLightingPass::ForwardOpaque,
                                                   terrain, format) == !isLimited);
        CHECK(render::StaticLightingPassFitsFormat(render::StaticLightingPass::ForwardOpaque,
                                                   staticMesh, format));
        CHECK(render::StaticLightingPassFitsFormat(render::StaticLightingPass::GBuffer, terrain,
                                                   format));
        for (const Row& row : rows) {
            const shader::ShaderTypeDesc* type = FindType(row.type);
            REQUIRE(type != nullptr);
            // 픽셀 쪽은 피드백 차원이 뒤에 하나 더 있다(VirtualTexture 7.8절).
            REQUIRE(type->permutation.dimensions.Size() ==
                    (StringView(row.type).EndsWith("Pixel") ? 2u : 1u));
            CHECK(type->permutation.dimensions[0].defineName == "STATIC_LIGHTING_POLICY");
            const auto compiles = [&](const Array<uint8>& traits, uint64 vertexInput,
                                      uint32 permutation,
                                      const shader::ShaderFormatFacts& facts) noexcept {
                return type->materialShouldCompile(traits.View(), vertexInput, permutation, facts);
            };
            const bool fits = row.fitsLimitedFormat || !isLimited;
            for (const uint64 mesh : {staticMesh, render::SplineMeshVertexInputName.hash}) {
                CHECK(compiles(row.lit, mesh, None, format));
                CHECK(compiles(row.lit, mesh, None, disallowed));
                CHECK(compiles(row.lit, mesh, Lightmap, format) == fits);
                CHECK(compiles(row.lit, mesh, Volume, format) == fits);
                CHECK(!compiles(row.lit, mesh, Lightmap, disallowed));
                CHECK(!compiles(unlitBytes, mesh, Lightmap, format));
            }

            for (const uint64 volumeOnly :
                 {render::SkinnedMeshVertexInputName.hash, render::PlumeSpriteVertexInputName.hash,
                  render::PlumeRibbonVertexInputName.hash, render::PlumeMeshVertexInputName.hash}) {
                CHECK(compiles(row.lit, volumeOnly, Volume, format) == fits);
                CHECK(!compiles(row.lit, volumeOnly, Lightmap, format));
            }

            for (const uint32 policy : {Lightmap, Volume}) {
                CHECK(!compiles(row.lit, staticMesh, policy, disallowed));
                CHECK(!compiles(unlitBytes, staticMesh, policy, format));
                // 엔진 기본 머티리얼도 불투명이므로 이 pass들의 정책을 만들지 않는다.
                CHECK(!compiles(opaqueBytes, staticMesh, policy, format));
                // 지형과 Polyte는 불투명 pass에서만 정책을 갖는다.
                CHECK(!compiles(row.lit, render::TerrainVertexInputName.hash, policy, format));
                CHECK(!compiles(row.lit, render::PolyteVertexInputName.hash, policy, format));
            }
        }
    }
}

// 피드백을 적는 퍼뮤테이션(VirtualTexture 7.8절)은 가상 텍스처를 읽는 머티리얼과 픽셀 단계의 저장
// 이미지가 있는 형식에만 있고, 그쪽만 그 기능을 요구한다. 적지 않는 쪽은 어디서나 그대로다.
TEST(RendererShaders_VirtualTextureFeedbackPermutations) {
    shader::ShaderFormatFacts format = FormatFacts("D3D12_SM6");
    format.renderPaths = shader::AllShaderRenderPaths;
    format.staticLighting = true;
    REQUIRE((format.features & shader::ShaderFeaturePixelStorage) != 0);
    shader::ShaderFormatFacts noStorage = format;
    noStorage.features &= ~shader::ShaderFeaturePixelStorage;

    MaterialShaderTraits surface(manager_test::TestAllocator());
    surface.shadingModels = Bit(ShadingModel::DefaultLit);
    MaterialShaderTraits translucent(manager_test::TestAllocator());
    translucent.shadingModels = Bit(ShadingModel::DefaultLit);
    translucent.blendMode = BlendMode::Translucent;
    MaterialShaderTraits volumeLit(manager_test::TestAllocator());
    volumeLit.shadingModels = Bit(ShadingModel::DefaultLit);
    volumeLit.blendMode = BlendMode::Translucent;
    volumeLit.translucencyLightingMode = material::TranslucencyLightingMode::VolumetricDirectional;
    MaterialShaderTraits water(manager_test::TestAllocator());
    water.shadingModels = Bit(ShadingModel::SingleLayerWater);
    MaterialShaderTraits decal(manager_test::TestAllocator());
    decal.domain = MaterialDomain::DeferredDecal;
    decal.shadingModels = Bit(ShadingModel::DefaultLit);
    decal.blendMode = BlendMode::Translucent;
    decal.decalWrites = material::MaterialDecalWriteBaseColor;
    struct Case {
        const char* type;
        MaterialShaderTraits* traits;
        uint64 vertexInput;
        uint32 policies;
    };
    const uint64 mesh = render::StaticMeshVertexInputName.hash;
    const uint32 Policies = render::StaticLightingPolicyCount;
    const Case cases[] = {{"ForwardOpaquePixel", &surface, mesh, Policies},
                          {"GBufferPixel", &surface, mesh, Policies},
                          {"LayeredGBufferPixel", &surface, mesh, Policies},
                          {"RadiaCardCapturePixel", &surface, mesh, 1},
                          {"PolyteRadiaCardPixel", &surface, render::PolyteVertexInputName.hash, 1},
                          {"TranslucentPixel", &translucent, mesh, Policies},
                          {"TranslucentVolumePixel", &volumeLit, mesh, Policies},
                          {"SingleLayerWaterForwardPixel", &water, mesh, Policies},
                          {"SingleLayerWaterGBufferPixel", &water, mesh, Policies},
                          {"DBufferDecalPixel", &decal, shader::NoVertexInputType, 1},
                          {"DeferredDecalPixel", &decal, shader::NoVertexInputType, 1}};
    for (const Case& item : cases) {
        const shader::ShaderTypeDesc* type = FindType(item.type);
        REQUIRE(type != nullptr && type->materialFeatures != nullptr);
        const usize dimensions = type->permutation.dimensions.Size();
        REQUIRE(dimensions == (item.policies == Policies ? 2u : 1u));
        CHECK(type->permutation.dimensions[dimensions - 1].defineName ==
              "VIRTUAL_TEXTURE_FEEDBACK");
        item.traits->usesVirtualTexture = false;
        const Array<uint8> plain = TraitsBytes(*item.traits);
        item.traits->usesVirtualTexture = true;
        const Array<uint8> reads = TraitsBytes(*item.traits);
        for (uint32 policy = 0; policy < item.policies; ++policy) {
            const uint32 writes = item.policies + policy;
            const auto compiles = [&](const Array<uint8>& traits, uint32 permutation,
                                      const shader::ShaderFormatFacts& facts) noexcept {
                return type->materialShouldCompile(traits.View(), item.vertexInput, permutation,
                                                   facts);
            };
            CHECK(compiles(plain, policy, format));
            CHECK(!compiles(plain, writes, format));
            CHECK(compiles(reads, policy, format));
            CHECK(compiles(reads, writes, format));
            CHECK(!compiles(reads, writes, noStorage));
            CHECK(type->materialFeatures(reads.View(), item.vertexInput, policy, format) == 0);
            CHECK(type->materialFeatures(reads.View(), item.vertexInput, writes, format) ==
                  shader::ShaderFeaturePixelStorage);
        }
    }
}

TEST(RendererShaders_MaterialFilterTable) {
    const shader::ShaderTypeDesc* depthVertex = FindType("DepthPassVertex");
    const shader::ShaderTypeDesc* depthPixel = FindType("DepthPassPixel");
    const shader::ShaderTypeDesc* velocityVertex = FindType("VelocityMaterialVertex");
    const shader::ShaderTypeDesc* velocityPixel = FindType("VelocityMaterialPixel");
    REQUIRE(velocityVertex != nullptr && velocityPixel != nullptr);
    const shader::ShaderTypeDesc* forwardVertex = FindType("ForwardOpaqueVertex");
    const shader::ShaderTypeDesc* forwardPixel = FindType("ForwardOpaquePixel");
    const shader::ShaderTypeDesc* gbufferVertex = FindType("GBufferVertex");
    const shader::ShaderTypeDesc* gbufferPixel = FindType("GBufferPixel");
    const shader::ShaderTypeDesc* shadowVertex = FindType("ShadowDepthVertex");
    const shader::ShaderTypeDesc* shadowPixel = FindType("ShadowDepthPixel");
    const shader::ShaderTypeDesc* translucentVertex = FindType("TranslucentVertex");
    const shader::ShaderTypeDesc* translucentPixel = FindType("TranslucentPixel");
    const shader::ShaderTypeDesc* translucentVolumeVertex = FindType("TranslucentVolumeVertex");
    const shader::ShaderTypeDesc* translucentVolumePixel = FindType("TranslucentVolumePixel");
    const shader::ShaderTypeDesc* distortionVertex = FindType("DistortionVertex");
    const shader::ShaderTypeDesc* distortionPixel = FindType("DistortionPixel");
    const shader::ShaderTypeDesc* waterVertex = FindType("SingleLayerWaterVertex");
    const shader::ShaderTypeDesc* waterForwardPixel = FindType("SingleLayerWaterForwardPixel");
    const shader::ShaderTypeDesc* waterGBufferPixel = FindType("SingleLayerWaterGBufferPixel");
    REQUIRE(depthVertex && depthPixel && forwardVertex && forwardPixel && gbufferVertex &&
            gbufferPixel && shadowVertex && shadowPixel && translucentVertex && translucentPixel &&
            translucentVolumeVertex && translucentVolumePixel && distortionVertex &&
            distortionPixel && waterVertex && waterForwardPixel && waterGBufferPixel);

    const shader::ShaderFormatFacts formats[] = {
        FormatFacts("D3D12_SM6"), FormatFacts("D3D11_SM5"), FormatFacts("VULKAN_SM5"),
        FormatFacts("METAL_SM5"), FormatFacts("GLES31_PC")};
    const MaterialDomain domains[] = {MaterialDomain::Surface, MaterialDomain::PostProcess,
                                      MaterialDomain::DeferredDecal};
    const BlendMode blends[] = {BlendMode::Opaque, BlendMode::Masked, BlendMode::Translucent,
                                BlendMode::Additive};
    // RS1d(24.5절)부터 Unlit·DefaultLit, RS9a1(32.3절)부터 GBuffer D 모델(RS9b5a Eye·RS9c
    // Hair까지), RS9d3a(32.13절)부터 SingleLayerWater를 지원한다. 단일 모델 SingleLayerWater는 물
    // pass 타입만 갖는다(섞인 집합은 머티리얼 규칙이 막고 렌더러는 불투명으로 본다). GBuffer D
    // 모델은 MRT 4 형식(GLES)에서 GBuffer 타입을 컴파일하지 않는다.
    const uint32 shadingModels[] = {0u,
                                    Bit(ShadingModel::Unlit),
                                    Bit(ShadingModel::DefaultLit),
                                    Bit(ShadingModel::Unlit) | Bit(ShadingModel::DefaultLit),
                                    Bit(ShadingModel::Subsurface),
                                    Bit(ShadingModel::DefaultLit) | Bit(ShadingModel::Subsurface),
                                    Bit(ShadingModel::ClearCoat) | Bit(ShadingModel::Cloth) |
                                        Bit(ShadingModel::TwoSidedFoliage),
                                    Bit(ShadingModel::Hair),
                                    Bit(ShadingModel::Toon),
                                    Bit(ShadingModel::SingleLayerWater),
                                    Bit(ShadingModel::DefaultLit) |
                                        Bit(ShadingModel::SingleLayerWater)};
    const uint32 supportedModels = Bit(ShadingModel::Unlit) | Bit(ShadingModel::DefaultLit) |
                                   Bit(ShadingModel::Subsurface) | Bit(ShadingModel::ClearCoat) |
                                   Bit(ShadingModel::TwoSidedFoliage) | Bit(ShadingModel::Cloth) |
                                   Bit(ShadingModel::Hair) | Bit(ShadingModel::Toon) |
                                   Bit(ShadingModel::SingleLayerWater);
    const uint32 customDataModels =
        supportedModels & ~(Bit(ShadingModel::Unlit) | Bit(ShadingModel::DefaultLit) |
                            Bit(ShadingModel::SingleLayerWater));
    const MaterialCapabilityTier tiers[] = {
        MaterialCapabilityTier::Mobile, MaterialCapabilityTier::Sm5, MaterialCapabilityTier::Sm6};
    const uint64 staticMesh = render::StaticMeshVertexInputName.hash;
    // 메시가 아닌 정점 입력(이름만 — 등록되지 않은 타입)은 늘 빠지고 SkinnedMesh는 StaticMesh와
    // 같다(38.5a절 RS12a).
    const uint64 otherInput = shader::ShaderTypeNameHash("ParticleSprite");
    const uint64 skinnedMesh = render::SkinnedMeshVertexInputName.hash;
    const uint64 morphMesh = render::SkinnedMeshMorphVertexInputName.hash;
    const uint64 clothMesh = render::SkinnedMeshClothVertexInputName.hash;
    const uint64 splineMesh = render::SplineMeshVertexInputName.hash;
    // Terrain(45.2.8절 TNR1b2)도 머티리얼 pass에서 StaticMesh와 같다(사용 대상이 거른다).
    const uint64 terrain = render::TerrainVertexInputName.hash;
    usize checked = 0;
    for (const shader::ShaderFormatFacts& facts : formats) {
        const MaterialCapabilityTier formatTier = material::MaterialCapabilityTierOf(facts);
        for (const MaterialDomain domain : domains) {
            for (const BlendMode blend : blends) {
                for (const uint32 models : shadingModels) {
                    for (const MaterialCapabilityTier tier : tiers) {
                        // Surface가 아닌 영역은 flags와 무관하게 메시 pass 타입이 없으므로 두 끝만
                        // 본다.
                        const uint32 flagStep = domain == MaterialDomain::Surface ? 1u : 63u;
                        for (uint32 flags = 0; flags < 64; flags += flagStep) {
                            MaterialShaderTraits traits(manager_test::TestAllocator());
                            traits.domain = domain;
                            traits.blendMode = blend;
                            traits.shadingModels = models;
                            traits.minimumTier = tier;
                            traits.usesWpo = (flags & 1u) != 0;
                            traits.usesPdo = (flags & 2u) != 0;
                            traits.usesOpacityMask = (flags & 4u) != 0;
                            traits.engineDefaultMaterial = (flags & 8u) != 0;
                            traits.usesDistortion = (flags & 16u) != 0;
                            traits.translucentCustomDepthWrites = (flags & 32u) != 0;
                            // 반투명 velocity와 temporal 반응성(54.6절)도 flags로 돌린다.
                            traits.writesVelocity = (flags & 2u) != 0;
                            traits.usesTemporalResponsiveness = (flags & 16u) != 0;
                            // motion vector offset(54.7절)도 돌린다.
                            traits.usesMotionVectorOffset = (flags & 8u) != 0;
                            // 반투명 조명 방식 여섯을 flags로 돌린다(52.12절 TLV6a).
                            traits.translucencyLightingMode =
                                static_cast<TranslucencyLightingMode>(flags % 6u);
                            const Array<uint8> bytes = TraitsBytes(traits);

                            // 스펙 식(21.4절·28.3절 — 투명 블렌드는 투명 pass 타입만)이다.
                            const bool translucent =
                                blend == BlendMode::Translucent || blend == BlendMode::Additive;
                            const bool supported =
                                domain == MaterialDomain::Surface &&
                                (blend == BlendMode::Opaque || blend == BlendMode::Masked ||
                                 translucent) &&
                                models != 0 && (models & ~supportedModels) == 0 &&
                                static_cast<uint8>(formatTier) >= static_cast<uint8>(tier);
                            const bool defaultMaterial = traits.engineDefaultMaterial;
                            // 물 머티리얼(32.13절 RS9d3a — 불투명·Masked, 단일
                            // SingleLayerWater)이다.
                            const bool water = supported && !translucent &&
                                               models == Bit(ShadingModel::SingleLayerWater);
                            const bool opaque =
                                supported && (defaultMaterial || (!translucent && !water));
                            // depth 타입은 물도 포함하고, 반투명은 custom depth 쓰기를 켰을 때만
                            // 늘 머티리얼 셰이더다(51.9.5절 PP6b).
                            const bool translucentDepth =
                                translucent && traits.translucentCustomDepthWrites;
                            const bool expectDepthVertex =
                                supported && (defaultMaterial || translucentDepth ||
                                              (!translucent && (traits.usesWpo || traits.usesPdo ||
                                                                traits.usesOpacityMask)));
                            const bool expectDepthPixel =
                                supported &&
                                (defaultMaterial || translucentDepth ||
                                 (!translucent && (traits.usesOpacityMask || traits.usesPdo)));
                            for (const shader::ShaderTypeDesc* waterType :
                                 {waterVertex, waterForwardPixel, waterGBufferPixel}) {
                                CHECK(waterType->materialShouldCompile(bytes.View(), staticMesh, 0,
                                                                       facts) == water);
                            }

                            material::MaterialShaderTraitsFixed fixed;
                            usize consumed = 0;
                            REQUIRE(material::ReadMaterialShaderTraitsFixed(bytes.View(), fixed,
                                                                            consumed));
                            // decal은 블렌드·shading model과 무관하게 지원하지만 메시 pass
                            // 타입(아래 — supported 식)은 Surface 영역만이다(30.5절 개정 133).
                            // 광원 함수(32.14.7절 RS9e4 — emissive만 쓴다)와 후처리
                            // 머티리얼(51.9.6절 PP6c — 섞기는 pass가 정한다)도 같다.
                            const bool otherDomainSupported =
                                (domain == MaterialDomain::DeferredDecal ||
                                 domain == MaterialDomain::LightFunction ||
                                 domain == MaterialDomain::PostProcess) &&
                                static_cast<uint8>(formatTier) >= static_cast<uint8>(tier);
                            CHECK(render::RendererSupportsMaterial(fixed, facts) ==
                                  (supported || otherDomainSupported));
                            // prepass 판정은 Surface 영역에서만 부른다(물·반투명 없음).
                            if (domain == MaterialDomain::Surface) {
                                CHECK(
                                    render::DepthPassVertexNeeded(fixed) ==
                                    (!translucent &&
                                     models != Bit(ShadingModel::SingleLayerWater) &&
                                     (traits.usesWpo || traits.usesPdo || traits.usesOpacityMask)));
                            }

                            CHECK(depthVertex->materialShouldCompile(bytes.View(), staticMesh, 0,
                                                                     facts) == expectDepthVertex);
                            CHECK(depthPixel->materialShouldCompile(bytes.View(), staticMesh, 0,
                                                                    facts) == expectDepthPixel);
                            // 머티리얼 velocity는 prepass의 머티리얼 depth 조건에 temporal
                            // 반응성을 더하고, 반투명은 켰을 때만이다. 지형 정점 입력에는
                            // 없다(53.5절 FU5·54.6절 TS5a).
                            const bool expectVelocity =
                                supported &&
                                (defaultMaterial ||
                                 (translucent ? traits.writesVelocity
                                              : !water && (traits.usesWpo || traits.usesPdo ||
                                                           traits.usesOpacityMask ||
                                                           traits.usesTemporalResponsiveness ||
                                                           traits.usesMotionVectorOffset)));
                            if (domain == MaterialDomain::Surface) {
                                CHECK(render::TranslucentVelocityPassNeeded(fixed) ==
                                      (translucent && traits.writesVelocity));
                                CHECK(render::VelocityMaterialNeeded(fixed) ==
                                      (render::TranslucentVelocityPassNeeded(fixed) ||
                                       render::OpaqueMaterialVelocityNeeded(fixed)));
                                CHECK(render::MotionVectorOffsetPassNeeded(fixed) ==
                                      (traits.usesMotionVectorOffset && !translucent &&
                                       models != Bit(ShadingModel::SingleLayerWater) &&
                                       !render::SkyPassNeeded(fixed)));
                            }

                            for (const shader::ShaderTypeDesc* velocity :
                                 {velocityVertex, velocityPixel}) {
                                CHECK(velocity->materialShouldCompile(bytes.View(), staticMesh, 0,
                                                                      facts) == expectVelocity);
                                CHECK(!velocity->materialShouldCompile(
                                    bytes.View(), render::TerrainVertexInputName.hash, 0, facts));
                            }

                            // 변위 머티리얼은 Polyte에서만 정점을 움직인다.
                            material::MaterialShaderTraitsFixed displacing = fixed;
                            displacing.usesDisplacement = true;
                            const material::MaterialShaderTraitsFixed plain =
                                render::MaterialTraitsForVertexInput(displacing, staticMesh);
                            CHECK(!plain.usesDisplacement && plain.usesWpo == fixed.usesWpo &&
                                  plain.usesPdo == fixed.usesPdo);
                            const material::MaterialShaderTraitsFixed diced =
                                render::MaterialTraitsForVertexInput(
                                    displacing, render::PolyteVertexInputName.hash);
                            CHECK(diced.usesDisplacement && diced.usesWpo && !diced.usesPdo);
                            const material::MaterialShaderTraitsFixed undiced =
                                render::MaterialTraitsForVertexInput(
                                    fixed, render::PolyteVertexInputName.hash);
                            CHECK(undiced.usesWpo == fixed.usesWpo &&
                                  undiced.usesPdo == fixed.usesPdo);

                            // 입자는 WPO 머티리얼처럼 고른다(53.13절 FU13).
                            CHECK(render::MaterialTraitsForVertexInput(fixed, staticMesh).usesWpo ==
                                  fixed.usesWpo);
                            for (const uint64 particle : {render::PlumeSpriteVertexInputName.hash,
                                                          render::PlumeRibbonVertexInputName.hash,
                                                          render::PlumeMeshVertexInputName.hash}) {
                                const material::MaterialShaderTraitsFixed particleTraits =
                                    render::MaterialTraitsForVertexInput(fixed, particle);
                                CHECK(particleTraits.usesWpo);
                                CHECK(depthVertex->materialShouldCompile(bytes.View(), particle, 0,
                                                                         facts) ==
                                      (supported &&
                                       (defaultMaterial ||
                                        render::CustomDepthMaterialNeeded(particleTraits))));
                                CHECK(depthPixel->materialShouldCompile(bytes.View(), particle, 0,
                                                                        facts) == expectDepthPixel);
                                CHECK(velocityVertex->materialShouldCompile(bytes.View(), particle,
                                                                            0, facts) ==
                                      (supported &&
                                       (defaultMaterial ||
                                        (translucent ? traits.writesVelocity : !water))));
                            }

                            CHECK(forwardVertex->materialShouldCompile(bytes.View(), staticMesh, 0,
                                                                       facts) == opaque);
                            CHECK(forwardPixel->materialShouldCompile(bytes.View(), staticMesh, 0,
                                                                      facts) == opaque);
                            // 투명 pass는 투명 블렌드와 엔진 기본 머티리얼이다(28.3절).
                            CHECK(translucentVertex->materialShouldCompile(bytes.View(), staticMesh,
                                                                           0, facts) ==
                                  (supported && (defaultMaterial || translucent)));
                            CHECK(translucentPixel->materialShouldCompile(bytes.View(), staticMesh,
                                                                          0, facts) ==
                                  (supported && (defaultMaterial || translucent)));
                            // 볼륨 조명 투명 pass는 볼륨 방식(Surface ForwardShading 밖 다섯 —
                            // 52.12절 TLV6a·TLV6b1) 투명 머티리얼과 엔진 기본 머티리얼이다.
                            const bool volumeMode =
                                traits.translucencyLightingMode !=
                                TranslucencyLightingMode::SurfacePerPixelLighting;
                            const bool expectVolume =
                                supported && (defaultMaterial || (translucent && volumeMode));
                            CHECK(translucentVolumeVertex->materialShouldCompile(
                                      bytes.View(), staticMesh, 0, facts) == expectVolume);
                            CHECK(translucentVolumePixel->materialShouldCompile(
                                      bytes.View(), staticMesh, 0, facts) == expectVolume);
                            CHECK(render::TranslucentVolumePassNeeded(fixed) ==
                                  (translucent && volumeMode));
                            // 굴절 누적은 굴절 투명 머티리얼과 엔진 기본 머티리얼이다(28.4절).
                            const bool expectDistortion =
                                supported &&
                                (defaultMaterial || (translucent && traits.usesDistortion));
                            CHECK(distortionVertex->materialShouldCompile(
                                      bytes.View(), staticMesh, 0, facts) == expectDistortion);
                            CHECK(distortionPixel->materialShouldCompile(
                                      bytes.View(), staticMesh, 0, facts) == expectDistortion);
                            // GBuffer 거르기는 ForwardOpaque에 형식 조건을 더한다(경로 조건은 desc
                            // — 25.3절, D 모델은 MRT 5 형식만 — 32.3절 RS9a1).
                            const bool gbufferFits =
                                (models & customDataModels) == 0 || facts.limits.renderTargets >= 5;
                            CHECK(gbufferVertex->materialShouldCompile(bytes.View(), staticMesh, 0,
                                                                       facts) ==
                                  (opaque && gbufferFits));
                            CHECK(gbufferPixel->materialShouldCompile(bytes.View(), staticMesh, 0,
                                                                      facts) ==
                                  (opaque && gbufferFits));
                            CHECK(render::GBufferPassFitsFormat(fixed, facts) == gbufferFits);
                            // 그림자 depth는 WPO·PDO·마스크(UE MaterialModifiesMeshPosition·
                            // WritesEveryPixel)와 엔진 기본 머티리얼이다(26.5절).
                            const bool expectShadow =
                                supported && (defaultMaterial ||
                                              (!translucent && (traits.usesWpo || traits.usesPdo ||
                                                                traits.usesOpacityMask)));
                            CHECK(shadowVertex->materialShouldCompile(bytes.View(), staticMesh, 0,
                                                                      facts) == expectShadow);
                            CHECK(shadowPixel->materialShouldCompile(bytes.View(), staticMesh, 0,
                                                                     facts) == expectShadow);
                            // 메시가 아닌 정점 입력은 늘 빠지고 SkinnedMesh는 StaticMesh와 같다.
                            CHECK(!forwardVertex->materialShouldCompile(bytes.View(), otherInput, 0,
                                                                        facts));
                            CHECK(forwardVertex->materialShouldCompile(bytes.View(), skinnedMesh, 0,
                                                                       facts) == opaque);
                            CHECK(forwardVertex->materialShouldCompile(bytes.View(), morphMesh, 0,
                                                                       facts) == opaque);
                            CHECK(forwardVertex->materialShouldCompile(bytes.View(), clothMesh, 0,
                                                                       facts) == opaque);
                            CHECK(forwardVertex->materialShouldCompile(bytes.View(), splineMesh, 0,
                                                                       facts) == opaque);
                            CHECK(shadowVertex->materialShouldCompile(bytes.View(), splineMesh, 0,
                                                                      facts) == expectShadow);
                            CHECK(forwardVertex->materialShouldCompile(bytes.View(), terrain, 0,
                                                                       facts) == opaque);
                            ++checked;
                        }
                    }
                }
            }
        }
    }

    // 형식 5 × 블렌드 4 × 모델 11 × 등급 3 × (Surface의 flags 64 + 나머지 두 영역의 flags 2씩)이다.
    CHECK(checked == 5u * 4u * 11u * 3u * (64u + 2u * 2u));
    // 형식 조건의 두 갈래가 모두 테이블에 있다: GLES는 MRT 4(D 모델 GBuffer 없음), 나머지는 MRT 8.
    CHECK(formats[4].limits.renderTargets < render::GBufferPassTargetsWithCustomData &&
          formats[0].limits.renderTargets >= render::GBufferPassTargetsWithCustomData);

    // 손상 바이트(잘림·뒤에 남는 byte)는 false다(계약 위반 — Log Error).
    MaterialShaderTraits supported(manager_test::TestAllocator());
    supported.shadingModels = Bit(ShadingModel::Unlit);
    const Array<uint8> bytes = TraitsBytes(supported);
    REQUIRE(bytes.Size() > 1);
    CHECK(forwardPixel->materialShouldCompile(bytes.View(), staticMesh, 0, formats[0]));
    CHECK(!forwardPixel->materialShouldCompile(bytes.View().Left(bytes.Size() - 1), staticMesh, 0,
                                               formats[0]));
    Array<uint8> trailing(manager_test::TestAllocator());
    REQUIRE(trailing.TryAppend(bytes.View()));
    REQUIRE(trailing.TryPushBack(0));
    CHECK(!forwardPixel->materialShouldCompile(trailing.View(), staticMesh, 0, formats[0]));
}

// 쿠킹 렌더 경로 집합(형식 사실 renderPaths — 25.2절)이 base pass 타입을 고른다: ForwardPlus면
// ForwardOpaque 둘, Deferred면 GBuffer 둘, 둘 다면 넷이고 depth pass는 경로와 무관하게 traits가
// 정한다. 경로와 무관한 voxel 재질 둘(36.4b절 VC4a — 불투명·마스크)이 더해진다. 엔진 기본
// 머티리얼은 집합 안 경로의 타입 전부(투명 둘·Wireframe 머티리얼 둘·hit proxy 머티리얼 셋 포함 —
// 28.3절, 42.5c절, 49장 SP-RN2)다.
// ShaderTypeAvailableInFormat이 같은 판정이다.
TEST(RendererShaders_RenderPathsSelectBasePassTypes) {
    MaterialShaderTraits unlit(manager_test::TestAllocator());
    unlit.shadingModels = Bit(ShadingModel::Unlit);
    MaterialShaderTraits engineDefault(manager_test::TestAllocator());
    engineDefault.shadingModels = Bit(ShadingModel::DefaultLit);
    engineDefault.engineDefaultMaterial = true;
    const Array<uint8> unlitBytes = TraitsBytes(unlit);
    const Array<uint8> defaultBytes = TraitsBytes(engineDefault);

    const struct {
        uint32 renderPaths;
        const char* unlitTypes[8];
        usize unlitCount;
        usize defaultCount;
        usize polyteCount;
    } cases[] = {
        {shader::ShaderRenderPathForwardPlus,
         {"ForwardOpaqueVertex", "ForwardOpaquePixel", "VoxelMaterialVertex", "VoxelMaterialPixel"},
         4,
         19,
         0},
        // Deferred는 voxel 표지 pass VS·PS(52.11절 TLV5b2)와 볼륨 조명 투명 pass VS·PS(52.12절
        // TLV6a)를 더한다(둘 다 Deferred만). 경로와 무관한 반투명 그림자 깊이 VS·PS(52.12절
        // TLV6c2)는 셋 모두에 더해진다.
        {shader::ShaderRenderPathDeferred,
         {"GBufferVertex", "GBufferPixel", "VoxelMaterialVertex", "VoxelMaterialPixel"},
         4,
         25,
         4},
        // 앞층 반사의 표면 VS·PS(37.5r절)도 Deferred만이다.
        // DeferredLayered(LayeredSurface 8.4절)는 GBuffer 둘을 다층 표면 둘로 바꾼다.
        {shader::ShaderRenderPathDeferredLayered,
         {"LayeredGBufferVertex", "LayeredGBufferPixel", "VoxelMaterialVertex",
          "VoxelMaterialPixel"},
         4,
         25,
         4},
        {shader::ShaderRenderPathForwardPlus | shader::ShaderRenderPathDeferred,
         {"ForwardOpaqueVertex", "ForwardOpaquePixel", "GBufferVertex", "GBufferPixel",
          "VoxelMaterialVertex", "VoxelMaterialPixel"},
         6,
         27,
         4},
        {shader::AllShaderRenderPaths,
         {"ForwardOpaqueVertex", "ForwardOpaquePixel", "GBufferVertex", "GBufferPixel",
          "LayeredGBufferVertex", "LayeredGBufferPixel", "VoxelMaterialVertex",
          "VoxelMaterialPixel"},
         8,
         29,
         6}};
    // 메시 정점 입력마다 같은 조합이고, 카드 캡처 VS·PS(37.5g절)는 StaticMesh와
    // 지형에만 있다.
    const auto countOf = [](Span<const shader::ShaderLibraryCombination> plans,
                            shader::VertexInputTypeId input) noexcept {
        usize count = 0;
        for (const shader::ShaderLibraryCombination& plan : plans) {
            count += plan.vertexInputType == input ? 1u : 0u;
        }

        return count;
    };
    constexpr usize CardCaptureTypes = 2;
    // 스플라인 메시는 재질 voxel화 VS·PS도 없다(56.7절).
    constexpr usize VoxelMaterialTypes = 2;
    // 엔진 기본 머티리얼의 velocity VS·PS는 지형 정점 입력에 없다(53.5절 FU5).
    constexpr usize DefaultVelocityTypes = 2;
    // 엔진 기본 머티리얼은 움직이는 표면의 정점 CS(RayScene 4.7절)도 메시와 지형 정점 입력마다
    // 갖는다.
    constexpr usize DefaultRayDeformTypes = 1;
    // 마스크의 불투명도 CS(RayScene 8.2절)는 StaticMesh와 지형 정점 입력에만 있다.
    constexpr usize DefaultRayOpacityTypes = 1;
    // grass map VS·PS(55.7절)는 지형 정점 입력에만 있다.
    constexpr usize DefaultTerrainGrassTypes = 2;
    // 가상 텍스처의 페이지를 그리는 VS와 PS 여섯(VirtualTexture 6.3절)은 정적 메시, 스플라인 메시,
    // 지형 정점 입력에만 있다.
    constexpr usize DefaultVirtualTextureTypes = 7;
    constexpr uint64 Bundle = 7;
    for (const auto& expected : cases) {
        shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
        facts.renderPaths = expected.renderPaths;
        Array<shader::ShaderLibraryCombination> plans(manager_test::TestAllocator());
        REQUIRE(shader::EnumerateMaterialShaderCombinations(
            render::RendererShaderTypes(), render::RendererVertexInputTypes(), facts,
            unlitBytes.View(), Bundle, false, plans));
        REQUIRE(countOf(plans.View(), render::StaticMeshVertexInputName.hash) ==
                expected.unlitCount + CardCaptureTypes);
        REQUIRE(countOf(plans.View(), render::SkinnedMeshVertexInputName.hash) ==
                expected.unlitCount);
        CHECK(countOf(plans.View(), render::SplineMeshVertexInputName.hash) ==
              expected.unlitCount - VoxelMaterialTypes);
        CHECK(countOf(plans.View(), render::PolyteVertexInputName.hash) == expected.polyteCount);
        for (usize index = 0; index < expected.unlitCount; ++index) {
            bool found = false;
            for (const shader::ShaderLibraryCombination& plan : plans) {
                found = found || plan.type->name == StringView(expected.unlitTypes[index]);
            }

            CHECK(found);
        }

        for (const shader::ShaderLibraryCombination& plan : plans) {
            const bool cardCapture = plan.type->name == StringView("RadiaCardCaptureVertex") ||
                                     plan.type->name == StringView("RadiaCardCapturePixel");
            const bool cardInput = plan.vertexInputType == render::StaticMeshVertexInputName.hash ||
                                   plan.vertexInputType == render::TerrainVertexInputName.hash;
            CHECK(!cardCapture || cardInput);
            const bool voxelized = plan.type->name == StringView("VoxelMaterialVertex") ||
                                   plan.type->name == StringView("VoxelMaterialPixel");
            CHECK(!voxelized || plan.vertexInputType != render::SplineMeshVertexInputName.hash);
        }

        Array<shader::ShaderLibraryCombination> defaults(manager_test::TestAllocator());
        REQUIRE(shader::EnumerateMaterialShaderCombinations(
            render::RendererShaderTypes(), render::RendererVertexInputTypes(), facts,
            defaultBytes.View(), Bundle, false, defaults));
        CHECK(countOf(defaults.View(), render::StaticMeshVertexInputName.hash) ==
              expected.defaultCount + DefaultVelocityTypes + DefaultRayDeformTypes +
                  DefaultRayOpacityTypes + CardCaptureTypes + DefaultVirtualTextureTypes);
        CHECK(countOf(defaults.View(), render::SkinnedMeshVertexInputName.hash) ==
              expected.defaultCount + DefaultVelocityTypes + DefaultRayDeformTypes);
        CHECK(countOf(defaults.View(), render::TerrainVertexInputName.hash) ==
              expected.defaultCount + DefaultRayDeformTypes + DefaultRayOpacityTypes +
                  CardCaptureTypes + DefaultTerrainGrassTypes + DefaultVirtualTextureTypes);
        CHECK(countOf(defaults.View(), render::SplineMeshVertexInputName.hash) ==
              expected.defaultCount + DefaultVelocityTypes + DefaultRayDeformTypes +
                  DefaultVirtualTextureTypes - VoxelMaterialTypes);
        CHECK(countOf(defaults.View(), render::PolyteVertexInputName.hash) ==
              expected.polyteCount + (expected.polyteCount != 0 ? DefaultVelocityTypes : 0));
        for (const shader::ShaderLibraryCombination& plan : defaults) {
            CHECK(shader::ShaderTypeAvailableInFormat(*plan.type, facts));
        }
    }

    // 경로와 무관한 타입(depth pass)은 어느 집합에서나 쓰인다.
    shader::ShaderFormatFacts deferred = FormatFacts("D3D12_SM6");
    deferred.renderPaths = shader::ShaderRenderPathDeferred;
    CHECK(shader::ShaderTypeAvailableInFormat(*FindType("DepthPassVertex"), deferred));
    CHECK(!shader::ShaderTypeAvailableInFormat(*FindType("ForwardOpaquePixel"), deferred));
    CHECK(shader::ShaderTypeAvailableInFormat(*FindType("GBufferPixel"), deferred));
    CHECK(!shader::ShaderTypeAvailableInFormat(*FindType("LayeredGBufferPixel"), deferred));

    // 다층 표면 base pass는 경로와 함께 형식 기능 둘(PS는 저장 이미지까지)을 요구한다.
    shader::ShaderFormatFacts layered = FormatFacts("D3D12_SM6");
    layered.renderPaths = shader::ShaderRenderPathDeferredLayered;
    CHECK(shader::ShaderTypeAvailableInFormat(*FindType("LayeredGBufferPixel"), layered));
    layered.features &= ~static_cast<uint32>(shader::ShaderFeaturePixelStorage);
    CHECK(!shader::ShaderTypeAvailableInFormat(*FindType("LayeredGBufferPixel"), layered));
    CHECK(shader::ShaderTypeAvailableInFormat(*FindType("LayeredGBufferVertex"), layered));
    layered.features &= ~static_cast<uint32>(shader::ShaderFeatureAdaptiveSurface);
    CHECK(!shader::ShaderTypeAvailableInFormat(*FindType("LayeredGBufferVertex"), layered));
}

namespace {

// 컴파일 시험 머티리얼의 변형이다(시험 원문 정의).
struct MaterialVariant {
    const char* name;
    bool masked;
    bool twoSided;
    bool wpo;
    bool pdo;
    uint32 texCoords;
    uint32 interpolants;
    // masked coverage(SV_Coverage 출력 — Renderer 31.10절 RS8c1)다.
    bool alphaToCoverage = false;
    // Forward+ screen-space 반사 설정(FORWARD_SCREEN_SPACE_REFLECTIONS 1 — Renderer 34.2절
    // RS10d)이다.
    bool forwardScreenSpaceReflections = false;
    // RuntimeVirtualTextureOutput 노드의 출력 함수 아홉이다(VirtualTexture 6.3절).
    bool virtualTextureOutputs = false;
    // Polyte가 표면을 밀어낸다(Docs/Design/Polyte 9장). 이 변형은 정점 입력 Polyte로만 컴파일한다.
    bool displacement = false;
};

constexpr MaterialVariant Variants[] = {
    {"OpaqueUnlit", false, false, false, false, 0, 0},
    {"MaskedTwoSidedUvInterpolants", true, true, false, false, 8, 4},
    {"WpoPdoOddUv", false, false, true, true, 3, 1},
    {"MaskedWpoPdo", true, true, true, true, 1, 0},
    // coverage와 PDO SV_Depth를 함께 낸다.
    {"MaskedCoveragePdo", true, false, false, true, 1, 0, true},
    {"OpaqueForwardSsr", false, false, false, false, 1, 0, false, true},
    {"MaskedVirtualTexture", true, false, true, false, 1, 0, false, false, true},
    {"DisplacedMaskedUv", true, true, false, true, 3, 1, false, false, false, true}};

// 함수형 값의 시험 인자다(테이블의 모든 인자 있는 함수 — 없으면 시험 실패).
struct ArgumentRule {
    const char* name;
    const char* arguments;
};

constexpr ArgumentRule ArgumentRules[] = {
    {"TexCoord", "0u"},
    {"PeriodicWorldOrigin", "float3(1024.0, 2048.0, 4096.0)"},
    {"PeriodicWorldOriginPow2", "float3(1024.0, 2048.0, 4096.0)"},
    {"PostProcessVolumeFlagTest", "3u"},
    {"DepthOfFieldFunction", "100.0, 0u"},
    {"PerInstanceCustomData", "0u, 0.5"},
    {"PerInstanceCustomData3Vector", "0u, float3(0.5, 0.5, 0.5)"},
    // 마지막 값과, 두 원소에 걸치면서 끝을 넘는 번호다(Docs/Design/Renderer 58.5절).
    {"CustomPrimitiveData1", "35u"},
    {"CustomPrimitiveData4", "33u"},
    {"TransformWorldPositionToLocal",
     "MakeMaterialDouble3(float3(1.0, 0.0, 0.0), float3(4.0, 5.0, 6.0))"},
    {"TransformWorldPositionToInstance",
     "MakeMaterialDouble3(float3(1.0, 0.0, 0.0), float3(4.0, 5.0, 6.0))"}};

constexpr char Float3Argument[] = "float3(1.0, 2.0, 3.0)";

bool IsSuppliedFeature(MaterialContextFeature feature) noexcept {
    return feature == MaterialContextFeature::View || feature == MaterialContextFeature::Vertex ||
           feature == MaterialContextFeature::Primitive;
}

// 값의 인자 글이다. 모르는 인자 있는 함수면 false다.
bool ArgumentsOf(const MaterialContextValue& value, StringView& out) noexcept {
    for (const ArgumentRule& rule : ArgumentRules) {
        if (value.name == StringView(rule.name)) {
            out = StringView(rule.arguments);
            return true;
        }
    }

    // 나머지 인자 하나 함수는 공간 변환(위치·벡터 float3)이다.
    if (value.argumentCount == 1 &&
        value.name.StartsWith("Transform", StringComparison::CaseSensitive)) {
        out = StringView(Float3Argument);
        return true;
    }

    return value.argumentCount == 0;
}

// 값 하나를 부르는 식을 붙인다(previous면 이전 프레임 판).
bool AppendCall(StringBuilder<>& out, const MaterialContextValue& value, bool previous) noexcept {
    StringView arguments;
    if (!ArgumentsOf(value, arguments)) {
        printf("no test arguments for context value %.*s\n",
               static_cast<int>(value.name.ByteCount()), value.name.Data());
        return false;
    }

    out << "    total += MaterialTestReduce(MaterialContext" << (previous ? "Previous" : "")
        << value.name << "(c";
    if (value.argumentCount != 0) {
        out << ", " << arguments;
    }

    out << "));\n";
    return true;
}

// 생성 원문 계약(MaterialSystem 7.3·7.7절 — 골든 MaterialSource_DefaultSurface와 같은
// 정의·함수)대로 시험 원문을 만든다. 정점 함수는 정점 단계 값 전부, 이전 정점 함수는 이전 프레임 값
// 전부, 표면 함수는 픽셀 단계 값 전부를 부른다.
bool BuildMaterialSource(const MaterialVariant& variant, String& out) noexcept {
    StringBuilder<> text(manager_test::TestAllocator());
    text << "// Renderer RS0a1 test material (generated-source contract, MaterialSystem 7.3).\n"
         << "#pragma once\n\n"
         << "#define MATERIAL_DOMAIN_SURFACE 1\n#define MATERIAL_DOMAIN_DEFERRED_DECAL 0\n"
         << "#define MATERIAL_DOMAIN_LIGHT_FUNCTION 0\n#define MATERIAL_DOMAIN_VOLUME 0\n"
         << "#define MATERIAL_DOMAIN_POST_PROCESS 0\n#define MATERIAL_DOMAIN_USER_INTERFACE 0\n"
         << "#define MATERIAL_BLEND_OPAQUE " << (variant.masked ? 0 : 1) << "\n"
         << "#define MATERIAL_BLEND_MASKED " << (variant.masked ? 1 : 0) << "\n"
         << "#define MATERIAL_BLEND_TRANSLUCENT 0\n#define MATERIAL_BLEND_ADDITIVE 0\n"
         << "#define MATERIAL_BLEND_MODULATE 0\n#define MATERIAL_BLEND_ALPHA_COMPOSITE 0\n"
         << "#define MATERIAL_BLEND_ALPHA_HOLDOUT 0\n#define "
            "MATERIAL_BLEND_TRANSLUCENT_COLORED_TRANSMITTANCE 0\n"
         << "#define MATERIAL_TWO_SIDED " << (variant.twoSided ? 1 : 0) << "\n"
         << "#define MATERIAL_USES_WPO " << (variant.wpo ? 1 : 0) << "\n"
         << "#define MATERIAL_USES_PREVIOUS_WPO " << (variant.wpo ? 1 : 0) << "\n"
         << "#define MATERIAL_ALWAYS_EVALUATE_WPO 0\n"
         << "#define MATERIAL_USES_PIXEL_DEPTH_OFFSET " << (variant.pdo ? 1 : 0) << "\n"
         << "#define MATERIAL_USES_OPACITY_MASK " << (variant.masked ? 1 : 0) << "\n"
         << "#define MATERIAL_USE_ALPHA_TO_COVERAGE " << (variant.alphaToCoverage ? 1 : 0) << "\n"
         << "#define FORWARD_SCREEN_SPACE_REFLECTIONS "
         << (variant.forwardScreenSpaceReflections ? 1 : 0) << "\n"
         << "#define MATERIAL_SHADING_MODELS 1u\n#define MATERIAL_SINGLE_SHADING_MODEL 0\n"
         << "#define MATERIAL_NUM_TEXCOORDS " << variant.texCoords << "\n"
         << "#define MATERIAL_NUM_INTERPOLANT_VECTORS " << variant.interpolants << "\n"
         << "#define MATERIAL_NUM_CUSTOMIZED_UVS " << variant.texCoords << "\n"
         << "#define MATERIAL_OPACITY_MASK_CLIP 0.3333\n";
    for (const char* entry :
         {"VERTEX", "VERTEX_PREVIOUS", "SURFACE", "OPACITY_MASK", "PIXEL_DEPTH_OFFSET"}) {
        for (const char* feature : {"VIEW", "VERTEX", "PRIMITIVE"}) {
            text << "#define MATERIAL_" << entry << "_USES_" << feature << " 1\n";
        }
    }

    // 생성기처럼 변위를 쓰는 머티리얼에만 정의한다.
    if (variant.displacement) {
        text << "#define MATERIAL_USES_DISPLACEMENT 1\n";
    }

    text << "#define MATERIAL_NUM_CONSTANT_VECTORS 0\n#define MATERIAL_NUM_COLLECTIONS 0\n"
         << "#define MATERIAL_NUM_TEXTURES 0\n\n";
    // 값 타입마다 float4로 줄이는 시험 보조다.
    text << "float4 MaterialTestReduce(float v) { return float4(v, v, v, v); }\n"
         << "float4 MaterialTestReduce(float2 v) { return float4(v, v); }\n"
         << "float4 MaterialTestReduce(float3 v) { return float4(v, 1.0); }\n"
         << "float4 MaterialTestReduce(float4 v) { return v; }\n"
         << "float4 MaterialTestReduce(uint v) { return float4((float)v, 0.0, 0.0, 0.0); }\n"
         << "float4 MaterialTestReduce(bool v) { return float4(v ? 1.0 : 0.0, 0.0, 0.0, 0.0); }\n"
         << "float4 MaterialTestReduce(float3x3 v) { return float4(v[0] + v[1] + v[2], 1.0); }\n"
         << "float4 MaterialTestReduce(float4x4 v) { return v[0] + v[1] + v[2] + v[3]; }\n"
         << "float4 MaterialTestReduce(MaterialDouble3 v) { return float4(MaterialDoubleDemote(v), "
            "1.0); }\n\n";

    for (const bool previous : {false, true}) {
        text << "void EvaluateMaterialVertex" << (previous ? "Previous" : "")
             << "(in MaterialVertexInputs c, inout MaterialVertexResult r) {\n"
             << "    float4 total = float4(0.0, 0.0, 0.0, 0.0);\n";
        for (const MaterialContextValue& value : material::MaterialContextValues()) {
            if (!IsSuppliedFeature(value.feature) ||
                (value.stages & material::MaterialVertexStage) == 0 ||
                (previous && !value.hasPrevious)) {
                continue;
            }

            if (!AppendCall(text, value, previous)) {
                return false;
            }
        }

        text << "    r.worldPositionOffset = "
             << (variant.wpo ? "total.xyz * 1.0e-6" : "float3(0.0, 0.0, 0.0)") << ";\n";
        if (!previous) {
            for (uint32 index = 0; index < variant.texCoords; ++index) {
                text << "    r.customizedUvs[" << index << "] = MaterialContextTexCoord(c, "
                     << index << "u) + total.xy * 1.0e-6;\n";
            }

            for (uint32 index = 0; index < variant.interpolants; ++index) {
                text << "    r.interpolants[" << index << "] = total * " << (index + 1) << ".0;\n";
            }
        }

        text << "}\n\n";
    }

    text << "float3 EvaluateMaterialNormal(in MaterialInputs c) {\n"
         << "    return normalize(MaterialContextVertexNormal(c));\n}\n\n"
         << "float4 MaterialTestPixelTotal(in MaterialInputs c) {\n"
         << "    float4 total = float4(0.0, 0.0, 0.0, 0.0);\n";
    for (const MaterialContextValue& value : material::MaterialContextValues()) {
        if (IsSuppliedFeature(value.feature) &&
            (value.stages & material::MaterialPixelStage) != 0 && !AppendCall(text, value, false)) {
            return false;
        }
    }

    for (uint32 index = 0; index < variant.interpolants; ++index) {
        text << "    total += c.interpolants[" << index << "];\n";
    }

    for (uint32 index = 1; index < variant.texCoords; ++index) {
        text << "    total.xy += MaterialContextTexCoord(c, " << index << "u);\n";
    }

    text << "    return total;\n}\n\n"
         << "SurfaceAttributes EvaluateMaterialSurface(in MaterialInputs c) {\n"
         << "    SurfaceAttributes s = DefaultSurfaceAttributes();\n"
         << "    s.emissive = MaterialTestPixelTotal(c).xyz;\n"
         << "    s.shadingModel = 0u;\n    return s;\n}\n\n"
         << "float EvaluateMaterialOpacity(in MaterialInputs c) {\n    return 1.0;\n}\n\n"
         << "float EvaluateMaterialOpacityMask(in MaterialInputs c) {\n"
         << "    return " << (variant.masked ? "MaterialTestPixelTotal(c).x" : "1.0") << ";\n}\n\n"
         << "float EvaluateMaterialPixelDepthOffset(in MaterialInputs c) {\n"
         << "    return " << (variant.pdo ? "MaterialTestPixelTotal(c).y" : "0.0") << ";\n}\n\n"
         << "float4 EvaluateMaterialPreview(in MaterialInputs c) {\n"
         << "    return float4(0.0, 0.0, 0.0, 0.0);\n}\n";
    if (variant.virtualTextureOutputs) {
        text << "\n#define MATERIAL_CUSTOM_OUTPUT_VIRTUALTEXTUREOUTPUT 9\n";
        for (uint32 index = 0; index < 9; ++index) {
            text << "#define MATERIAL_HAS_CUSTOM_OUTPUT_VIRTUALTEXTUREOUTPUT" << index << " 1\n"
                 << "float4 EvaluateMaterialCustomOutput_VirtualTextureOutput" << index
                 << "(in MaterialInputs c) {\n"
                 << "    return MaterialContextRuntimeVirtualTextureCustomData(c) +\n"
                 << "           MaterialContextRuntimeVirtualTextureOutputLevel(c) +\n"
                 << "           MaterialContextRuntimeVirtualTextureMaxLevel(c) +\n"
                 << "           float4(MaterialContextRuntimeVirtualTextureOutputDerivative(c), "
                 << index << ".0, 1.0);\n}\n";
        }
    }

    if (variant.displacement) {
        // 텍스처의 기울기를 구하는 생성 소스처럼 이웃 두 자리의 UV도 읽는다. 변위를 평가하지 않는
        // pass에는 이웃이 없다.
        text << "\nfloat EvaluateMaterialDisplacement(in MaterialInputs c) {\n"
             << "    float2 uv = MaterialContextTexCoord(c, 0u);\n"
             << "#if MATERIAL_ANALYTIC_DERIVATIVES || MATERIAL_DISPLACEMENT_DERIVATIVES\n"
             << "    uv += MaterialContextTexCoord(MaterialNeighborX, 1u) - "
                "MaterialContextTexCoord(MaterialNeighborY, 1u);\n"
             << "#endif\n    return frac(uv.x + uv.y);\n}\n";
    }

    if (!text.Status()) {
        return false;
    }

    return out.TryAssign(text.View()).IsOk();
}

// SPIR-V에 OpDecorate <id> Invariant(word 수 3, opcode 71, 장식 18)가 있는가.
bool HasSpirvInvariant(Span<const uint8> bytes) noexcept {
    constexpr uint32 DecorateInvariantHead = (3u << 16) | 71u;
    constexpr uint32 DecorationInvariant = 18u;
    const usize words = bytes.Size() / sizeof(uint32);
    for (usize at = 0; at + 2 < words; ++at) {
        uint32 head = 0;
        uint32 decoration = 0;
        memcpy(&head, bytes.Data() + at * sizeof(uint32), sizeof(uint32));
        memcpy(&decoration, bytes.Data() + (at + 2) * sizeof(uint32), sizeof(uint32));
        if (head == DecorateInvariantHead && decoration == DecorationInvariant) {
            return true;
        }
    }

    return false;
}

bool Contains(Span<const uint8> bytes, const char* needle) noexcept {
    const usize length = strlen(needle);
    for (usize at = 0; at + length <= bytes.Size(); ++at) {
        if (memcmp(bytes.Data() + at, needle, length) == 0) {
            return true;
        }
    }

    return false;
}

// 생성 머티리얼 원문의 가상 경로다(그 안의 경고는 생성기 몫 — 머티리얼 job은 경고를 오류로 하지
// 않는다).
constexpr char GeneratedMaterialPath[] = "/Engine/Generated/Material.rsh";

// 진단의 줄마다 "warning"이 있으면 그 줄이 생성 머티리얼 원문 위치인가. 아니면(렌더러
// pass·공급·정점 입력 원문의 경고) false다.
bool WarningsOnlyInGeneratedMaterial(StringView diagnostics) noexcept {
    usize begin = 0;
    while (begin < diagnostics.ByteCount()) {
        usize end = begin;
        while (end < diagnostics.ByteCount() && diagnostics.Data()[end] != '\n') {
            ++end;
        }

        const StringView line(diagnostics.Data() + begin, end - begin);
        const Span<const uint8> bytes(reinterpret_cast<const uint8*>(line.Data()),
                                      line.ByteCount());
        if (Contains(bytes, "warning") && !Contains(bytes, GeneratedMaterialPath)) {
            return false;
        }

        begin = end + 1;
    }

    return true;
}

// 머티리얼 생성기의 골든 원문이다(실제 번역 결과 — MaterialCompiler 시험이 생성기와 대조한다).
// 저장소 뿌리 기준 경로다(시험은 저장소 뿌리에서 돈다).
constexpr const char* GoldenMaterials[] = {
    "Engine/Source/Developer/MaterialCompiler/Tests/Golden/MaterialSource_Context.txt",
    "Engine/Source/Developer/MaterialCompiler/Tests/Golden/MaterialSource_DefaultSurface.txt",
    "Engine/Source/Developer/MaterialCompiler/Tests/Golden/MaterialSource_Math.txt",
    "Engine/Source/Developer/MaterialCompiler/Tests/Golden/MaterialSource_Parameters.txt"};

// 골든 파일 최대 크기다.
constexpr uint64 MaxGoldenBytes = 1024u * 1024u;

bool ReadGolden(const char* path, String& out) noexcept {
    Array<uint8> bytes(manager_test::TestAllocator());
    bool existed = false;
    if (!ReadWholeFile(platform::PhysicalFileSystem(), StringView(path), MaxGoldenBytes, bytes,
                       existed)
             .IsOk() ||
        !existed) {
        return false;
    }

    return out.TryAssign(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()))
        .IsOk();
}

struct JobInfo {
    const char* material;
    const shader::ShaderTypeDesc* type;
};

// 머티리얼 pass 타입(시험 머티리얼 변형과 생성기 골든 원문마다)과 세 엔진 타입을 형식 하나로
// 컴파일한다. 형식마다 시험이 따로라 나란히 돌릴 수 있다. 머티리얼 job은 쿠킹과 같은
// 옵션이다(경고는 오류가 아니라 진단 — 셰이더 시스템 SSD79). 대신 생성 머티리얼 원문 밖의 경고가
// 없어야 한다(렌더러 pass·공급·정점 입력 원문의 경고를 잡는다). 이 호스트가 만들지 못하는
// 형식(Metal)과 D3D11 대체 경로의 invariant는 이 시험이 보지 못한다(Mac·SH5).
void CompileMeshPassTypes(StringView formatId) noexcept {
    Allocator& allocator = manager_test::TestAllocator();
    Array<UniquePtr<String>> sources(allocator);
    Array<const char*> sourceNames(allocator);
    // 소스마다 변위 머티리얼인가다.
    Array<bool> displaced(allocator);
    for (const MaterialVariant& variant : Variants) {
        auto source = UniquePtr<String>::TryMake(allocator, allocator);
        REQUIRE(source);
        REQUIRE(BuildMaterialSource(variant, *source.Value()));
        REQUIRE(sources.TryPushBack(Move(source.Value())));
        REQUIRE(sourceNames.TryPushBack(variant.name));
        REQUIRE(displaced.TryPushBack(variant.displacement));
    }

    for (const char* golden : GoldenMaterials) {
        auto source = UniquePtr<String>::TryMake(allocator, allocator);
        REQUIRE(source);
        REQUIRE(ReadGolden(golden, *source.Value()));
        REQUIRE(sources.TryPushBack(Move(source.Value())));
        REQUIRE(sourceNames.TryPushBack(golden));
        REQUIRE(displaced.TryPushBack(false));
    }

    char worker[manager_test::ManagerPathBytes];
    if (!manager_test::WorkerExecutable(worker)) {
        printf("[SKIP] RendererShaders_CompilesMeshPassTypes: ShaderCompileWorker is neither next "
               "to the "
               "test executable nor in the ShaderCompileWorker target output\n");
        return;
    }

    shader_source_test::Fixture work;
    REQUIRE(work.Make("renderershaders"));
    if (!manager_test::ToolsReady(worker, work)) {
        printf("[SKIP] RendererShaders_CompilesMeshPassTypes: shader tool store is not "
               "bootstrapped\n");
        return;
    }

    shader::ShaderSourceTree tree(allocator);
    REQUIRE(shader_source_test::MountRepositoryEngineShaders(tree));
    manager_test::KeyEnv keys;
    REQUIRE(keys.registered);

    Array<UniquePtr<shader::ShaderFormatSnapshot>> snapshots(allocator);
    auto loaded = UniquePtr<shader::ShaderFormatSnapshot>::TryMake(allocator, allocator);
    REQUIRE(loaded);
    REQUIRE(
        shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, formatId, *loaded.Value()));
    REQUIRE(snapshots.TryPushBack(Move(loaded.Value())));

    // 첫째 정점 입력(StaticMesh)과 Terrain(45.2.8절 TNR1b2 — 정점 입력 축 타입 중 그 입력을 받는
    // 타입)으로 컴파일한다.
    const shader::ShaderVertexInputType& terrainInput = render::RendererVertexInputTypes()[4];
    REQUIRE(terrainInput.id == render::TerrainVertexInputName.hash);
    // 변위 머티리얼은 Polyte로만 컴파일한다. 다른 정점 입력은 변위를 평가하지 않는다.
    const shader::ShaderVertexInputType& polyteInput = render::RendererVertexInputTypes()[8];
    REQUIRE(polyteInput.id == render::PolyteVertexInputName.hash);
    // 정점 입력 축과 퍼뮤테이션을 함께 가진 머티리얼 타입(정적 조명 정책)은 pass마다 받는
    // 머티리얼이 쓰는 조합만 쿠킹된다. 조명을 받는 불투명·투명(표면 조명·볼륨 조명)·물이 그 pass를
    // 모두 덮는다.
    MaterialShaderTraits litTraits(allocator);
    litTraits.shadingModels = Bit(ShadingModel::DefaultLit);
    // 가상 텍스처의 페이지를 그리는 PS 여섯을 다 컴파일한다.
    litTraits.virtualTextureOutputs = 0xff;
    MaterialShaderTraits translucentTraits(allocator);
    translucentTraits.shadingModels = Bit(ShadingModel::DefaultLit);
    translucentTraits.blendMode = BlendMode::Translucent;
    MaterialShaderTraits translucentVolumeTraits(allocator);
    translucentVolumeTraits.shadingModels = Bit(ShadingModel::DefaultLit);
    translucentVolumeTraits.blendMode = BlendMode::Translucent;
    translucentVolumeTraits.translucencyLightingMode =
        TranslucencyLightingMode::VolumetricDirectional;
    MaterialShaderTraits waterTraits(allocator);
    waterTraits.shadingModels = Bit(ShadingModel::SingleLayerWater);
    const Array<uint8> policyMaterials[] = {TraitsBytes(litTraits), TraitsBytes(translucentTraits),
                                            TraitsBytes(translucentVolumeTraits),
                                            TraitsBytes(waterTraits)};
    const auto fitsVertexInput = [&](const shader::ShaderTypeDesc& type,
                                     const shader::ShaderVertexInputType& input, uint32 permutation,
                                     const shader::ShaderFormatFacts& facts) noexcept {
        if (input.shouldCompile != nullptr && !input.shouldCompile(type, permutation, facts)) {
            return false;
        }

        if (type.shouldCompile != nullptr && !type.shouldCompile(input.id, permutation, facts)) {
            return false;
        }

        if (permutation == 0 || type.materialShouldCompile == nullptr) {
            return true;
        }

        for (const Array<uint8>& material : policyMaterials) {
            if (type.materialShouldCompile(material.View(), input.id, permutation, facts)) {
                return true;
            }
        }

        return false;
    };
    // 조합이 요구하는 기능이다. 그림자의 픽셀 셰이더처럼 형식에 따라 더 요구하는 것도 쿠킹처럼
    // 넣는다.
    const auto featuresOf = [](const shader::ShaderTypeDesc& type, shader::VertexInputTypeId input,
                               uint32 permutation,
                               const shader::ShaderFormatFacts& facts) noexcept {
        return type.requiredFeatures | (type.materialFeatures != nullptr
                                            ? type.materialFeatures({}, input, permutation, facts)
                                            : 0u);
    };
    Array<shader::ShaderCompileJob> jobs(allocator);
    Array<JobInfo> infos(allocator);
    Array<usize> formatBegins(allocator);
    // 변위 머티리얼로 만든 job의 수다.
    usize displacedJobs = 0;
    // 퍼뮤테이션 정의다(job이 끝날 때까지 산다 — 차원 하나·정수 값, 엔진 compute 타입 HZB_FORMAT).
    struct PermutationDefine {
        char value[16] = {};
        shader::ShaderDefine define;
    };

    Array<UniquePtr<PermutationDefine>> defines(allocator);
    Array<UniquePtr<Array<shader::ShaderDefine>>> defineLists(allocator);
    for (const UniquePtr<shader::ShaderFormatSnapshot>& snapshot : snapshots) {
        REQUIRE(formatBegins.TryPushBack(jobs.Size()));
        shader::ShaderFormatFacts facts = shader::MakeShaderFormatFacts(snapshot->definition);
        facts.renderPaths =
            shader::ShaderRenderPathsForFormat(shader::AllShaderRenderPaths, facts.features);
        // 프로젝트가 정적 조명을 쓰는 쿠킹이다(정책 퍼뮤테이션까지 컴파일한다).
        facts.staticLighting = true;
        // 히트의 표면 CS도 컴파일한다(RayScene 8.3.4절).
        facts.rayHitMaterials = true;
        for (const shader::ShaderTypeDesc* type : render::RendererShaderTypes()) {
            // 쿠킹과 같이 형식에 없는 기능을 요구하는 타입은 job을 만들지 않는다(typed UAV load —
            // 구름 추적·이종 볼륨 CS는 D3D12만).
            if ((type->requiredFeatures & ~facts.features) != 0) {
                continue;
            }

            const bool materialType = (type->flags & shader::ShaderTypeMaterialShader) != 0;
            const usize materialCount = materialType ? sources.Size() : 1;
            // 퍼뮤테이션이 있는 타입은 형식의 거르기(shouldCompile)를 지난 퍼뮤테이션마다 job이다
            // (쿠킹과 같다 — GLES의 HZB는 R32f만). 머티리얼 타입이면 머티리얼마다다(구름 추적 CS의
            // local 광원 퍼뮤테이션).
            const auto permutationCount =
                shader::ValidateShaderPermutationDomain(type->permutation);
            REQUIRE(permutationCount);
            const bool vertexInputAxis = (type->flags & shader::ShaderTypeVertexInputAxis) != 0;
            // 이 타입을 받는 첫 정점 입력으로 컴파일한다(Polyte 전용 pass는 Polyte, sprite 입자
            // voxel화는 PlumeSprite). 이 형식에서 받는 것이 없으면 쿠킹도 하지 않는다.
            const shader::ShaderVertexInputType* mainInputType = nullptr;
            for (const shader::ShaderVertexInputType& input : render::RendererVertexInputTypes()) {
                if (mainInputType == nullptr && (!materialType || input.shouldCompile == nullptr ||
                                                 input.shouldCompile(*type, 0, facts))) {
                    mainInputType = &input;
                }
            }

            if (vertexInputAxis && mainInputType == nullptr) {
                continue;
            }

            if (type->permutation.dimensions.Size() == 1) {
                const shader::ShaderPermutationDimension& dimension =
                    type->permutation.dimensions[0];
                for (uint32 permutation = 0; permutation < permutationCount.Value();
                     ++permutation) {
                    if (!vertexInputAxis && type->shouldCompile != nullptr &&
                        !type->shouldCompile(shader::NoVertexInputType, permutation, facts)) {
                        continue;
                    }

                    auto made = UniquePtr<PermutationDefine>::TryMake(allocator);
                    REQUIRE(made);
                    auto value = shader::ShaderPermutationDefineValue(dimension, permutation);
                    REQUIRE(value);
                    (void)snprintf(made.Value()->value, sizeof(made.Value()->value), "%d",
                                   value.Value());
                    made.Value()->define =
                        shader::ShaderDefine{dimension.defineName, StringView(made.Value()->value)};
                    for (usize index = 0; index < materialCount; ++index) {
                        shader::ShaderCompileJob job;
                        job.format = snapshot.Get();
                        job.entryPath = type->sourcePath;
                        job.entryPoint = type->entryPoint;
                        job.stage = type->stage;
                        job.options = shader::DefaultShaderCompileOptions(snapshot->definition);
                        job.parameterLayouts = type->parameterLayouts;
                        job.requiredFeatures = featuresOf(
                            *type, vertexInputAxis ? mainInputType->id : shader::NoVertexInputType,
                            permutation, facts);
                        job.defines = Span<const shader::ShaderDefine>(&made.Value()->define, 1);
                        if (materialType) {
                            job.materialSource = sources[index]->View();
                            job.options.warningsAsErrors = false;
                        }

                        const JobInfo info{materialType ? sourceNames[index] : "", type};
                        if (materialType && displaced[index]) {
                            if (vertexInputAxis &&
                                fitsVertexInput(*type, polyteInput, permutation, facts)) {
                                job.vertexInputSource = polyteInput.sourcePath;
                                REQUIRE(jobs.TryPushBack(job));
                                REQUIRE(infos.TryPushBack(info));
                                ++displacedJobs;
                            }

                            continue;
                        }

                        if (!vertexInputAxis) {
                            REQUIRE(jobs.TryPushBack(job));
                            REQUIRE(infos.TryPushBack(info));
                            continue;
                        }

                        for (const shader::ShaderVertexInputType* input :
                             {mainInputType, &terrainInput}) {
                            const bool repeated =
                                input == &terrainInput && mainInputType == &terrainInput;
                            if (repeated || !fitsVertexInput(*type, *input, permutation, facts)) {
                                continue;
                            }

                            job.vertexInputSource = input->sourcePath;
                            REQUIRE(jobs.TryPushBack(job));
                            REQUIRE(infos.TryPushBack(info));
                        }
                    }

                    REQUIRE(defines.TryPushBack(Move(made.Value())));
                }

                continue;
            }

            const shader::VertexInputTypeId mainInput =
                vertexInputAxis ? mainInputType->id : shader::NoVertexInputType;
            // 차원이 둘 이상이면 거르기를 지난 첫 퍼뮤테이션만 컴파일한다(전부는 쿠킹이 본다). 가상
            // 텍스처의 압축 CS는 종류와 블록 형식마다 식이 다르고, 메시 pass의 PS는 정적 조명
            // 정책마다 달라 모두 컴파일한다.
            const bool meshPassMaterial = materialType && vertexInputAxis;
            const bool everyPermutation =
                meshPassMaterial ||
                type->nameHash == render::RuntimeVirtualTextureCompressComputeType.hash;
            for (uint32 permutation = 0; permutation < permutationCount.Value(); ++permutation) {
                if (type->shouldCompile != nullptr &&
                    !type->shouldCompile(mainInput, permutation, facts)) {
                    continue;
                }

                if (meshPassMaterial &&
                    !fitsVertexInput(*type, *mainInputType, permutation, facts)) {
                    continue;
                }

                const usize dimensionCount = type->permutation.dimensions.Size();
                auto permutationDefines =
                    UniquePtr<Array<shader::ShaderDefine>>::TryMake(allocator, allocator);
                REQUIRE(permutationDefines);
                uint32 valueIds[8] = {};
                REQUIRE(dimensionCount <= 8);
                REQUIRE(shader::DecodeShaderPermutation(type->permutation, permutation,
                                                        Span<uint32>(valueIds, dimensionCount)));
                for (usize at = 0; at < dimensionCount; ++at) {
                    const shader::ShaderPermutationDimension& dimension =
                        type->permutation.dimensions[at];
                    auto made = UniquePtr<PermutationDefine>::TryMake(allocator);
                    REQUIRE(made);
                    auto value = shader::ShaderPermutationDefineValue(dimension, valueIds[at]);
                    REQUIRE(value);
                    (void)snprintf(made.Value()->value, sizeof(made.Value()->value), "%d",
                                   value.Value());
                    REQUIRE(permutationDefines.Value()->TryPushBack(shader::ShaderDefine{
                        dimension.defineName, StringView(made.Value()->value)}));
                    REQUIRE(defines.TryPushBack(Move(made.Value())));
                }

                for (usize index = 0; index < materialCount; ++index) {
                    shader::ShaderCompileJob job;
                    job.defines = permutationDefines.Value()->View();
                    job.format = snapshot.Get();
                    job.entryPath = type->sourcePath;
                    job.entryPoint = type->entryPoint;
                    job.stage = type->stage;
                    job.options = shader::DefaultShaderCompileOptions(snapshot->definition);
                    job.parameterLayouts = type->parameterLayouts;
                    job.requiredFeatures = featuresOf(*type, mainInput, permutation, facts);
                    if (mainInputType != nullptr) {
                        job.vertexInputSource = mainInputType->sourcePath;
                    }

                    if (materialType) {
                        job.materialSource = sources[index]->View();
                        // 머티리얼 job 정책(SSD79): 경고는 진단이다. 아래에서 진단이 없음을
                        // 단언한다.
                        job.options.warningsAsErrors = false;
                    }

                    if (materialType && displaced[index]) {
                        if (vertexInputAxis &&
                            fitsVertexInput(*type, polyteInput, permutation, facts)) {
                            job.vertexInputSource = polyteInput.sourcePath;
                            REQUIRE(jobs.TryPushBack(job));
                            REQUIRE(infos.TryPushBack(JobInfo{sourceNames[index], type}));
                            ++displacedJobs;
                        }

                        continue;
                    }

                    REQUIRE(jobs.TryPushBack(job));
                    REQUIRE(
                        infos.TryPushBack(JobInfo{materialType ? sourceNames[index] : "", type}));
                    const bool terrainEngineType =
                        !materialType && type->shouldCompile != nullptr &&
                        type->shouldCompile(terrainInput.id, permutation, facts);
                    // 머티리얼 velocity는 지형 정점 입력에 없다(53.5절 FU5).
                    const bool terrainMaterialType =
                        materialType && fitsVertexInput(*type, terrainInput, permutation, facts);
                    if (vertexInputAxis && mainInput != terrainInput.id &&
                        (terrainMaterialType || terrainEngineType)) {
                        job.vertexInputSource = terrainInput.sourcePath;
                        REQUIRE(jobs.TryPushBack(job));
                        REQUIRE(infos.TryPushBack(
                            JobInfo{materialType ? sourceNames[index] : "Terrain", type}));
                    }
                }

                REQUIRE(defineLists.TryPushBack(Move(permutationDefines.Value())));
                if (!everyPermutation) {
                    break;
                }
            }
        }

        // Polyte를 그리는 형식이면 변위의 정점 단계 셋(래스터, 그림자, 깊이 목록)이 빠지지 않아야
        // 한다.
        const shader::ShaderTypeDesc* raster = FindType("PolyteMaterialRasterVertex");
        REQUIRE(raster != nullptr);
        CHECK((displacedJobs >= 3) == polyteInput.shouldCompile(*raster, 0, facts));
    }

    REQUIRE(formatBegins.TryPushBack(jobs.Size()));
    shader::ShaderCompileManagerConfig config;
    char workRoot[manager_test::ManagerPathBytes];
    REQUIRE(snprintf(workRoot, sizeof(workRoot), "%s/Work", work.Path()) > 0);
    config.allocator = &allocator;
    config.tree = &tree;
    config.reflection = keys.Reflection();
    config.workerExecutable = StringView(worker);
    config.workRoot = StringView(workRoot);
    shader::ShaderCompileManager manager(config);
    REQUIRE(manager.Start());
    Array<shader::ShaderCompileJobResult> results(allocator);
    REQUIRE(manager.Compile(jobs.View(), results));
    REQUIRE(results.Size() == jobs.Size());

    for (usize format = 0; format < snapshots.Size(); ++format) {
        const StringView id = formatId;
        const usize begin = formatBegins[format];
        const usize end = formatBegins[format + 1];
        if (snapshots[format]->definition.stages == 0) {
            printf("[SKIP] RendererShaders_CompilesMeshPassTypes %.*s: placeholder format without "
                   "stages\n",
                   static_cast<int>(id.ByteCount()), id.Data());
            continue;
        }

        const bool gles = snapshots[format]->definition.backend == shader::ShaderBackend::OpenGL;
        const bool vulkan = snapshots[format]->definition.backend == shader::ShaderBackend::Vulkan;
        usize compiled = 0;
        usize skipped = 0;
        usize invariantMissing = 0;
        const char* reason = "";
        for (usize index = begin; index < end; ++index) {
            const shader::ShaderCompileJobResult& result = results[index];
            const JobInfo& info = infos[index];
            if (result.status == shader::ShaderCompileStatus::Success) {
                ++compiled;
                // 경고는 생성 머티리얼 원문 안에서만 허용한다(너겟 적중 job은 진단이 비어 있다 —
                // 처음 컴파일한 결과가 본다). 생성 원문 경고는 찍기만 한다(생성기 몫).
                if (!result.diagnostics.IsEmpty()) {
                    fprintf(stderr, "%.*s %s %.*s: warnings\n%.*s\n",
                            static_cast<int>(id.ByteCount()), id.Data(), info.material,
                            static_cast<int>(info.type->name.ByteCount()), info.type->name.Data(),
                            static_cast<int>(result.diagnostics.ByteCount()),
                            result.diagnostics.Data());
                }

                CHECK(WarningsOnlyInGeneratedMaterial(result.diagnostics.View()));
                // 위치 불변: GLES 정점 출력은 invariant gl_Position이어야 한다(21.3절).
                if (gles && info.type->stage == shader::ShaderStageVertex &&
                    !Contains(result.values.code.View(), "invariant gl_Position")) {
                    ++invariantMissing;
                    fprintf(stderr, "%.*s %s %.*s: no invariant gl_Position in the GLSL output\n",
                            static_cast<int>(id.ByteCount()), id.Data(), info.material,
                            static_cast<int>(info.type->name.ByteCount()), info.type->name.Data());
                }

                // Vulkan SPIR-V 정점 출력은 Position에 Invariant 장식이 있어야 한다(셰이더
                // 시스템 7.2절 8항).
                if (vulkan && info.type->stage == shader::ShaderStageVertex &&
                    !HasSpirvInvariant(result.values.code.View())) {
                    ++invariantMissing;
                    fprintf(stderr,
                            "%.*s %s %.*s: no Invariant Position decoration in the SPIR-V\n",
                            static_cast<int>(id.ByteCount()), id.Data(), info.material,
                            static_cast<int>(info.type->name.ByteCount()), info.type->name.Data());
                }

                continue;
            }

            if (result.status == shader::ShaderCompileStatus::UnsupportedCapability) {
                ++skipped;
                reason = shader::ShaderCompileStatusName(result.status);
                continue;
            }

            fprintf(stderr, "%.*s %s %.*s: %s\n%.*s\n", static_cast<int>(id.ByteCount()), id.Data(),
                    info.material, static_cast<int>(info.type->name.ByteCount()),
                    info.type->name.Data(), shader::ShaderCompileStatusName(result.status),
                    static_cast<int>(result.diagnostics.ByteCount()), result.diagnostics.Data());
            CHECK(result.status == shader::ShaderCompileStatus::Success);
        }

        if (skipped == end - begin) {
            printf("[SKIP] RendererShaders_CompilesMeshPassTypes %.*s: this host cannot build the "
                   "format "
                   "(%s)\n",
                   static_cast<int>(id.ByteCount()), id.Data(), reason);
            continue;
        }

        CHECK(skipped == 0);
        CHECK(invariantMissing == 0);
        printf("  RendererShaders_CompilesMeshPassTypes %.*s: %zu jobs compiled\n",
               static_cast<int>(id.ByteCount()), id.Data(), compiled);
    }
}

} // namespace

TEST(RendererShaders_CompilesMeshPassTypesD3D12Sm6) {
    CompileMeshPassTypes("D3D12_SM6");
}

TEST(RendererShaders_CompilesMeshPassTypesD3D11Sm5) {
    CompileMeshPassTypes("D3D11_SM5");
}

TEST(RendererShaders_CompilesMeshPassTypesVulkanSm5) {
    CompileMeshPassTypes("VULKAN_SM5");
}

TEST(RendererShaders_CompilesMeshPassTypesVulkanAndroid) {
    CompileMeshPassTypes("VULKAN_ANDROID");
}

TEST(RendererShaders_CompilesMeshPassTypesGles31Pc) {
    CompileMeshPassTypes("GLES31_PC");
}

TEST(RendererShaders_CompilesMeshPassTypesGles31Android) {
    CompileMeshPassTypes("GLES31_ANDROID");
}

TEST(RendererShaders_CompilesMeshPassTypesMetal) {
    CompileMeshPassTypes("METAL_SM5");
    CompileMeshPassTypes("METAL_IOS");
    CompileMeshPassTypes("METAL_IOS_SIM");
}

// 형식을 더하면 위의 시험도 더한다.
static_assert(sizeof(manager_test::ShaderFormatIds) / sizeof(manager_test::ShaderFormatIds[0]) ==
              9);

// 광원 함수 atlas slot 타입(32.14.7절 RS9e4): LightFunction 영역 전용 머티리얼 PS(정점 입력 축
// 없음, ShaderTypeDomainSpecific, 경로 무관)이고 atlas 호환 머티리얼만 컴파일한다.
TEST(RendererShaders_LightFunctionAtlasType) {
    const shader::ShaderTypeDesc* type = FindType("LightFunctionAtlasPixel");
    REQUIRE(type != nullptr);
    CHECK(type->stage == shader::ShaderStagePixel);
    CHECK(type->flags == (shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific));
    CHECK(type->renderPaths == 0);
    const shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
    const auto compiles = [&](MaterialDomain domain, bool compatible) noexcept {
        MaterialShaderTraits traits(manager_test::TestAllocator());
        traits.domain = domain;
        traits.lightFunctionAtlasCompatible = compatible;
        const Array<uint8> bytes = TraitsBytes(traits);
        return type->materialShouldCompile(bytes.View(), shader::NoVertexInputType, 0, facts);
    };
    CHECK(compiles(MaterialDomain::LightFunction, true));
    CHECK(!compiles(MaterialDomain::LightFunction, false));
    CHECK(!compiles(MaterialDomain::Surface, true));
    CHECK(!compiles(MaterialDomain::DeferredDecal, true));
}

// sprite 입자의 Volume 머티리얼 타입(53.13d절 FU13d): Volume 영역 전용이고 정점 입력 PlumeSprite만
// 컴파일한다. 파라미터는 상자용 PS와 같다.
TEST(RendererShaders_VolumetricFogVoxelizeSpriteTypes) {
    const shader::ShaderTypeDesc* const box = FindType("VolumetricFogVoxelizePixel");
    REQUIRE(box != nullptr);
    const shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
    MaterialShaderTraits volume(manager_test::TestAllocator());
    volume.domain = MaterialDomain::Volume;
    volume.blendMode = BlendMode::Additive;
    const Array<uint8> volumeBytes = TraitsBytes(volume);
    const Array<uint8> surfaceBytes =
        TraitsBytes(MaterialShaderTraits(manager_test::TestAllocator()));
    const struct {
        const char* name;
        uint32 stage;
    } expected[] = {{"VolumetricFogVoxelizeSpriteVertex", shader::ShaderStageVertex},
                    {"VolumetricFogVoxelizeSpritePixel", shader::ShaderStagePixel}};
    for (const auto& item : expected) {
        const shader::ShaderTypeDesc* const type = FindType(item.name);
        REQUIRE(type != nullptr);
        CHECK(type->stage == item.stage && type->renderPaths == 0);
        CHECK(type->flags == (shader::ShaderTypeMaterialShader | shader::ShaderTypeVertexInputAxis |
                              shader::ShaderTypeDomainSpecific));
        CHECK(type->parameterLayouts.Data() == box->parameterLayouts.Data());
        CHECK(type->parameterLayouts.Size() == box->parameterLayouts.Size());
        for (const shader::ShaderVertexInputType& input : render::RendererVertexInputTypes()) {
            const bool sprite = input.id == render::PlumeSpriteVertexInputName.hash;
            CHECK(type->materialShouldCompile(volumeBytes.View(), input.id, 0, facts) == sprite);
            CHECK(!type->materialShouldCompile(surfaceBytes.View(), input.id, 0, facts));
        }
    }
}

// 후처리 머티리얼 타입(51.9.6절 PP6c): PostProcess 영역 전용 머티리얼 PS(정점 입력 축 없음, 경로
// 무관)이고 블렌드와 상관없이 컴파일한다. 다른 영역과 엔진 기본 머티리얼은 빠진다. 입력 복사 PS는
// 엔진 타입이다.
TEST(RendererShaders_PostMaterialType) {
    const shader::ShaderTypeDesc* type = FindType("PostMaterialPixel");
    REQUIRE(type != nullptr);
    CHECK(type->stage == shader::ShaderStagePixel);
    CHECK(type->flags == (shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific));
    CHECK(type->renderPaths == 0);
    CHECK(type->parameterLayouts.Size() == 5);
    const shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
    const auto compiles = [&](MaterialDomain domain, BlendMode blend) noexcept {
        MaterialShaderTraits traits(manager_test::TestAllocator());
        traits.domain = domain;
        traits.blendMode = blend;
        const Array<uint8> bytes = TraitsBytes(traits);
        return type->materialShouldCompile(bytes.View(), shader::NoVertexInputType, 0, facts);
    };
    const BlendMode blends[] = {BlendMode::Opaque,      BlendMode::Masked,
                                BlendMode::Additive,    BlendMode::Translucent,
                                BlendMode::Modulate,    BlendMode::AlphaComposite,
                                BlendMode::AlphaHoldout};
    for (const BlendMode blend : blends) {
        CHECK(compiles(MaterialDomain::PostProcess, blend));
        CHECK(!compiles(MaterialDomain::Surface, blend));
        CHECK(!compiles(MaterialDomain::DeferredDecal, blend));
        CHECK(!compiles(MaterialDomain::Volume, blend));
    }

    material::MaterialShaderTraitsFixed traits;
    traits.domain = MaterialDomain::PostProcess;
    traits.blendMode = BlendMode::Modulate;
    CHECK(render::PostMaterialPassNeeded(traits));
    CHECK(render::RendererSupportsMaterial(traits, facts));
    const shader::ShaderTypeDesc* copy = FindType("PostMaterialCopyPixel");
    REQUIRE(copy != nullptr);
    CHECK(copy->stage == shader::ShaderStagePixel && copy->flags == 0);
    CHECK(copy->parameterLayouts.Size() == 1 && copy->permutation.dimensions.Size() == 0);
}

// deferred decal 타입(30.5절 개정 136): PS 넷은 DeferredDecal 영역 전용 머티리얼 타입(정점 입력 축
// 없음, ShaderTypeDomainSpecific)이고 경로가 정해져 있다. 거르기는 stage 판정 그대로이고
// Surface·엔진 기본 머티리얼은 빠진다. VS는 엔진 타입이다.
TEST(RendererShaders_DecalTypes) {
    const struct {
        const char* name;
        uint32 renderPaths;
        bool (*needed)(const material::MaterialShaderTraitsFixed&);
    } pixels[] = {
        {"DeferredDecalPixel", shader::ShaderRenderPathDeferred, &render::DeferredDecalPassNeeded},
        {"DBufferDecalPixel", shader::DBufferShaderRenderPaths, &render::DBufferDecalPassNeeded},
        {"DeferredDecalEmissivePixel", shader::DBufferShaderRenderPaths,
         &render::DecalEmissivePassNeeded},
        {"DeferredDecalAmbientOcclusionPixel", shader::DeferredShaderRenderPaths,
         &render::DecalAmbientOcclusionPassNeeded},
    };
    const shader::ShaderFormatFacts facts = FormatFacts("D3D12_SM6");
    for (const auto& item : pixels) {
        const shader::ShaderTypeDesc* type = FindType(item.name);
        REQUIRE(type != nullptr);
        CHECK(type->stage == shader::ShaderStagePixel);
        CHECK(type->flags == (shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific));
        CHECK(type->renderPaths == item.renderPaths);
        for (uint32 writes = 0; writes <= material::MaterialDecalWriteMask; ++writes) {
            const BlendMode blends[] = {BlendMode::Translucent, BlendMode::AlphaComposite,
                                        BlendMode::Modulate, BlendMode::Opaque};
            for (const BlendMode blend : blends) {
                MaterialShaderTraits traits(manager_test::TestAllocator());
                traits.domain = MaterialDomain::DeferredDecal;
                traits.blendMode = blend;
                traits.decalWrites = static_cast<uint8>(writes);
                const Array<uint8> bytes = TraitsBytes(traits);
                material::MaterialShaderTraitsFixed fixed;
                usize consumed = 0;
                REQUIRE(material::ReadMaterialShaderTraitsFixed(bytes.View(), fixed, consumed));
                CHECK(type->materialShouldCompile(bytes.View(), shader::NoVertexInputType, 0,
                                                  facts) == item.needed(fixed));
            }
        }

        // Surface 머티리얼과 엔진 기본(Surface) 머티리얼은 decal 타입을 컴파일하지 않는다.
        MaterialShaderTraits surface(manager_test::TestAllocator());
        surface.shadingModels = Bit(ShadingModel::DefaultLit);
        surface.decalWrites = material::MaterialDecalWriteMask;
        surface.engineDefaultMaterial = true;
        const Array<uint8> surfaceBytes = TraitsBytes(surface);
        CHECK(
            !type->materialShouldCompile(surfaceBytes.View(), shader::NoVertexInputType, 0, facts));
    }

    // 쓰는 것: emissive만이면 Deferred GBuffer와 Forward+ Emissive, AlphaComposite 법선만이면 없다.
    material::MaterialShaderTraitsFixed emissive;
    emissive.domain = MaterialDomain::DeferredDecal;
    emissive.decalWrites = material::MaterialDecalWriteEmissive;
    CHECK(render::DeferredDecalPassNeeded(emissive) && !render::DBufferDecalPassNeeded(emissive) &&
          render::DecalEmissivePassNeeded(emissive));
    material::MaterialShaderTraitsFixed compositeNormal;
    compositeNormal.domain = MaterialDomain::DeferredDecal;
    compositeNormal.blendMode = BlendMode::AlphaComposite;
    compositeNormal.decalWrites = material::MaterialDecalWriteNormal;
    CHECK(!render::DeferredDecalPassNeeded(compositeNormal) &&
          !render::DBufferDecalPassNeeded(compositeNormal));

    const shader::ShaderTypeDesc* vertex = FindType("DeferredDecalVertex");
    REQUIRE(vertex != nullptr);
    CHECK(vertex->stage == shader::ShaderStageVertex && vertex->flags == 0 &&
          vertex->renderPaths == 0);
}

// 메시 pass 파라미터가 머티리얼 noise LUT 시스템 텍스처 둘과 짝 샘플러를 낸다(Renderer 21.13절 —
// MaterialPassSupply.rsh가 이 HLSL 이름을 쓴다).
TEST(RendererShaders_MeshPassSystemTextures) {
    const shader::ShaderParameterLayout& layout =
        shader::ShaderParameterLayoutOf<render::MeshPassParameters>();
    struct Expected {
        const char* name;
        const char* sampler;
        shader::ShaderResourceShape shape;
    };
    const Expected expected[] = {
        {"systemTextures_perlinNoiseGradient", "systemTextures_perlinNoiseGradientSampler",
         shader::ShaderResourceShape::Texture2D},
        {"systemTextures_perlinNoise3D", "systemTextures_perlinNoise3DSampler",
         shader::ShaderResourceShape::Texture3D}};
    for (const Expected& entry : expected) {
        const shader::ShaderParameterResource* found = nullptr;
        for (const shader::ShaderParameterResource& resource : layout.resources) {
            if (resource.name == StringView(entry.name)) {
                found = &resource;
            }
        }

        CHECK(found != nullptr);
        if (found != nullptr) {
            CHECK(found->samplerName == StringView(entry.sampler));
            CHECK(found->shape == entry.shape);
        }
    }
}

// 결과가 같은 퍼뮤테이션은 컴파일하지 않고, 렌더러가 찾는 id는 늘 남긴 퍼뮤테이션이다(ShaderSystem
// 16.7절 SSD112). 찾는 id는 OpenDeferredLighting과 같은 함수로 만든다.
TEST(RendererShaders_LightingPermutationsKeepOnlyDistinctResults) {
    struct Expected {
        shader::ShaderTypeName type;
        // 그 타입에만 있는 비트다(없으면 0).
        uint32 typeBit;
        uint32 kept;
    };

    const Expected expectations[] = {
        {render::DeferredLightingPixelType, 0, 4},
        {render::ReflectionEnvironmentPixelType, 0, 4},
        {render::DeferredDefaultLitPixelType, 0, 1},
        {render::DeferredToonLightingPixelType, render::DeferredToonUnifiedDiffuse, 2},
        {render::ReflectionEnvironmentToonPixelType, render::ReflectionEnvironmentToonQuantization,
         2},
        {render::LayeredClosureLightingPixelType, 0, 2},
        {render::LayeredClosureReflectionPixelType, 0, 2}};
    const shader::ShaderFormatFacts format;
    for (const Expected& expected : expectations) {
        const shader::ShaderTypeDesc* type = FindType(expected.type.name);
        REQUIRE(type != nullptr);
        const auto compiles = [&](uint32 id) noexcept {
            return type->shouldCompile == nullptr ||
                   type->shouldCompile(shader::NoVertexInputType, id, format);
        };
        const uint32 count = 1u << type->permutation.dimensions.Size();
        uint32 kept = 0;
        for (uint32 id = 0; id < count; ++id) {
            kept += compiles(id) ? 1u : 0u;
        }

        CHECK(kept == expected.kept);
        // 설정 네 조합과 타입 비트 둘의 어느 요청도 컴파일한 id로 간다. 뜻 있는 비트는 그대로다.
        const uint32 mask = render::DeferredLightingPermutationMask(expected.type);
        for (uint32 id = 0; id < count; ++id) {
            CHECK(compiles(id & mask));
            CHECK((id & mask & expected.typeBit) == (id & expected.typeBit));
        }
    }
}

} // namespace renderer_shader_types_tests_file
