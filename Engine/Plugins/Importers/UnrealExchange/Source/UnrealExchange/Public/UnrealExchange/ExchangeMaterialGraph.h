#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/String.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeSnapshot.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>
#include <Texture/TextureEnums.h>
#include <UnrealExchange/ExchangeBundle.h>
#include <UnrealExchange/ExchangeMaterialSettings.h>
#include <UnrealExchange/ExchangeSettings.h>

// 머티리얼 그래프 순수 변환이다(Docs/Design/UnrealExchange 8.7절 14번 "UX4b1b 착수 세부" —
// UX4b1b1). Material 교환 에셋의 data.nodes·data.outputs로 NodeGraph 문서(domain Material, 주
// 그래프 하나)와 layout을 만든다: 카탈로그 UE 클래스 테이블로 노드를 찾고(등록·Implemented만 번역),
// 결정적 id, UE 속성 덤프 → 노드 속성 Record, 핀 맞추기(key → 표시 이름 → 별칭 → None 입력만
// 순서), 연결·ComponentMask·미연결 상수, 머티리얼 출력(SurfaceFromShadingModel·domain 변환·상수
// 노드), 같은 이름 파라미터의 parameterId·기본값 맞춤, 잠정 구조 도달 판정, 정규화·검증이다.
//
// 사용 예(UX4b1b2 머티리얼 임포터 안 — traits는 TranslateExchangeMaterialSettings 결과):
//   ExchangeMaterialGraphInput input;
//   input.asset = &asset;
//   input.traits = &material.traits;
//   input.nodeTypes = &nodeTypes;
//   input.catalog = &catalog;
//   input.registry = &context.Registry();
//   input.access = context.Access();
//   input.allocator = &allocator;
//   ExchangeMaterialFailure failure;
//   if (auto translated = TranslateExchangeMaterialGraph(input, material.graph, material.layout,
//                                                        warnings, failure);
//       !translated) {
//       return context.Fail(failure.code, translated.Error(), failure.detail);
//   }
namespace rocks {

// 함수 쪽 공유 파라미터 하나의 기본값이다(8.7절 14번 UX4b1b3b2 2). 임포터가 머티리얼 그래프의 함수
// 호출 노드마다 그 함수 닫힘을 UE 순회 순서(호출된 함수 먼저)로 돌아 준다.
struct ExchangeFunctionParameter {
    explicit ExchangeFunctionParameter(Allocator& allocator) noexcept : name(allocator) {
    }

    // 함수 호출 노드의 data.nodes 번호다.
    usize callNode = 0;
    material::MaterialParameterType type = material::MaterialParameterType::Scalar;
    String name;
    // 수 기본값(scalar 하나·vector 넷·static 0/1)과 에셋 기본값(텍스처)이다.
    double defaults[material::MaterialParameterComponents] = {0.0, 0.0, 0.0, 0.0};
    AssetId asset;
};

struct ExchangeMaterialGraphInput {
    // 머티리얼 교환 에셋(Ready — 문서를 읽은 것)이다.
    const ExchangeAsset* asset = nullptr;
    // 번역한 설정(domain·useMaterialAttributes — TranslateExchangeMaterialSettings 결과)이다.
    const material::MaterialTraitsDesc* traits = nullptr;
    // 노드 등록부(쿠킹과 같은 실제 등록부 — Material domain schema와 카탈로그가 등록된 것)다.
    const nodegraph::NodeTypeRegistry* nodeTypes = nullptr;
    const material::MaterialNodeCatalog* catalog = nullptr;
    // catalog를 만든 노드 스냅숏이다(번역 — 지형 14.6.1절). null이면 엔진 노드만 번역한다.
    const material::MaterialNodeSnapshot* nodes = nullptr;
    // 속성 ImportJson·Record 저장·Name pool의 문맥이다(nodeTypes와 같은 Name pool).
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
    // 객체 참조(텍스처 등 — objectPath → AssetId)다. null이면 참조는 모두 비운다.
    const OrderedMap<String, AssetId>* references = nullptr;
    // 임시 값·JSON 사본의 할당기다.
    Allocator* allocator = nullptr;
    // 번역 못 한 노드의 도달 판정 대상을 out에 채우는 함수와 그 상태다(8.7절 14번 UX4b1b4b 2 —
    // 엔진 형식 정의마다 MakeMaterialTranslationTarget). 판정이 필요할 때(번역 못 한 노드가 진짜
    // 출력 쪽으로 구조상 닿을 때)만 부른다 — 형식 정의 읽기 비용·실패가 판정이 없는 임포트에 걸리지
    // 않게. 판정이 필요한데 null이거나 대상을 하나도 채우지 않으면 InvalidArgument다.
    Result<void> (*loadTargets)(void* state,
                                Array<material::MaterialTranslationTarget>& out) noexcept = nullptr;
    void* targetState = nullptr;
    // 프로젝트 Substrate다(기록 옵션 substrate — 8.8절 8번 1). 참이고 FrontMaterial이 이어져 있으면
    // Substrate 모드다.
    bool substrate = false;
    // 정해진 모드를 돌려받는 곳이다(선택 — 임포터가 Substrate 모드면 ShadingModel 설정을 되돌린다,
    // 8.8절 8번 4). 번역이 모드를 정한 뒤 쓴다.
    bool* substrateMode = nullptr;
    // 함수 그래프면 참이다(domain MaterialFunction, data.outputs 없음, 출력 노드·Substrate 모드
    // 없음, 번역 못 한 노드는 구조 도달로 판정 — 8.7절 14번 UX4b1b3a 3).
    bool function = false;
    // 파라미터 노드에 shared 참을 쓴다(일반 용도 함수 — UX4b1b3a 3).
    bool sharedParameters = false;
    // 함수 쪽 공유 파라미터 기본값이다(UE 순회 순서 — UX4b1b3b2 2). 같은 이름·종류의 머티리얼
    // 파라미터 그룹의 UE 첫 값과 ParameterDefaultConflict 경고에 쓴다.
    Span<const ExchangeFunctionParameter> functionParameters{};
};

// 노드 경고의 detail이 노드 번호가 아닌 경우다(임포터가 만든 노드·출력 칸).
inline constexpr uint64 ExchangeMaterialGraphOutputDetail = NumericLimits<uint32>::Max();

// input.asset의 그래프를 document·layout에 쓰고(둘 다 비우고 새로 만든다) 경고를 warnings 뒤에
// 더한다(detail = data.nodes 번호, key = UE 키나 클래스 — 정적 수명이 아닌 key는 input.asset 문서를
// 가리킨다).
//
// 경고: 노드 속성의 Rocks에 없는 키·받지 못한 값과 받지 못한 설정 ShadingModel·출력 칸
// UnsupportedSetting, 번역 못 한 노드마다 UntranslatedMaterialNode(key = 클래스 — 닿지 않으면
// 뺀다), 같은 이름 파라미터의 기본값 차이 ParameterDefaultConflict, parameterId를 바꾼 경우
// ParameterIdCollision.
//
// 오류(failure.code·detail): 호출 계약(입력 없음·머티리얼이 아님) InvalidSource / InvalidArgument,
// 덤프 형식 위반(배열·이름·연결 대상·짝 없는 연결 입력·출력 수) CorruptBundle / CorruptData(detail
// = 노드 번호, 출력 칸이면 ExchangeMaterialGraphOutputDetail), 닿는 번역 못 한 노드
// UntranslatedMaterialNode / Unsupported(detail = 닿은 수), 같은 이름·다른 종류 파라미터
// ParameterKindConflict / Unsupported(detail = 노드 번호), FrontMaterial 연결 UnsupportedSetting /
// Unsupported(detail = ExchangeMaterialGraphOutputDetail), DefaultLit이 아닌 속성 집합
// UnsupportedSetting / Unsupported(detail = 설정 테이블의 ShadingModel 행), 그래프 검증 위반(변환
// 결함) InvalidSource / InvalidArgument(detail = 첫 GI 번호), 등록부·Record·이름 pool·할당 오류는
// 그 오류(코드 None). 실패하면 출력은 정해지지 않는다.
ROCKS_UNREALEXCHANGE_API Result<void> TranslateExchangeMaterialGraph(
    const ExchangeMaterialGraphInput& input, nodegraph::GraphDocument& document,
    nodegraph::GraphDocumentLayout& layout, Array<ExchangeSettingWarning>& warnings,
    ExchangeMaterialFailure& failure) noexcept;

// 결과 3번 그래프다(Docs/Design/UnrealExchange 8.9절 10번 UX6b1 3): 엔진 기본 머티리얼 material을
// 받는 Material.MaterialSample(역할 id "default") → Material.Output.Surface 하나를
// document·layout에 쓴다(노드 id는 input.asset objectPath의 결정적 id). 오류: 입력 null·material
// null InvalidArgument (failure.code InvalidSource), 문서 검증 위반 InvalidSource /
// InvalidArgument(detail = 첫 GI 번호), 할당 실패.
ROCKS_UNREALEXCHANGE_API Result<void> TranslateExchangeDefaultMaterialGraph(
    const ExchangeMaterialGraphInput& input, AssetId material, nodegraph::GraphDocument& document,
    nodegraph::GraphDocumentLayout& layout, ExchangeMaterialFailure& failure) noexcept;

// 결과 2번의 구운 속성 수와 순서다(8.9절 1번 — UE MP_ 이름에서 접두를 뗀 것, baked.properties 순).
inline constexpr usize ExchangeBakedPropertyCount = 9;
inline constexpr StringView ExchangeBakedPropertyNames[ExchangeBakedPropertyCount] = {
    "BaseColor",     "Normal",  "Metallic",    "Roughness",       "Specular",
    "EmissiveColor", "Opacity", "OpacityMask", "AmbientOcclusion"};

// 구운 속성 하나의 보조 텍스처다(8.9절 10번 UX6b2 2 — Output "Baked_<속성>"의 asset id와 SRGB).
struct ExchangeBakedTexture {
    AssetId asset;
    bool srgb = false;
};

// 구운 속성 property(ExchangeBakedPropertyNames 번호)의 고정 parameterId다(UX6b2 3 — SHA-256
// ("UnrealExchange", "baked:", 속성), owner와 상관없다). 인스턴스 임포터가 부모 닫힘에서 이 id로
// 결과 2번 부모를 안다(UX6b2 7). 범위 밖은 null Guid다.
ROCKS_UNREALEXCHANGE_API Guid ExchangeBakedParameterId(usize property) noexcept;

// 구운 속성 property의 보조 텍스처 압축 설정이다(UX6b2 2 — Normal Normalmap, EmissiveColor HDR,
// BaseColor Default, 나머지 Grayscale). 범위 밖은 Default다.
ROCKS_UNREALEXCHANGE_API TextureCompressionSettings
ExchangeBakedCompression(usize property) noexcept;

// 결과 2번 그래프다(UX6b2 3): textures(ExchangeBakedPropertyNames 순 9개)를 기본값으로 갖는
// Material.TextureSampleParameter2D(역할 id "baked:<속성>", 이름 Baked<속성>, 고정 parameterId,
// V10 samplerType) → Material.SurfaceFromShadingModel(override = input.traits shadingModel —
// 임포터가 UX6b2 4로 먼저 정한다)·Material.Output을 document·layout에 쓴다. 오류: 입력 null·텍스처
// 수가 9가 아님·asset null InvalidArgument(failure.code InvalidSource), 이름 없는 shading model
// InvalidArgument, 문서 검증 위반 InvalidSource / InvalidArgument(detail = 첫 GI 번호), 할당 실패.
ROCKS_UNREALEXCHANGE_API Result<void> TranslateExchangeBakedMaterialGraph(
    const ExchangeMaterialGraphInput& input, Span<const ExchangeBakedTexture> textures,
    nodegraph::GraphDocument& document, nodegraph::GraphDocumentLayout& layout,
    ExchangeMaterialFailure& failure) noexcept;

} // namespace rocks
