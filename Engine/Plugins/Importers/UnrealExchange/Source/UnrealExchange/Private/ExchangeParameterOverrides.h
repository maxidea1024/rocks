#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <UnrealExchange/ExchangeMaterialGraph.h>
#include <UnrealExchange/ExchangeSettings.h>

// 인스턴스 override 변환이다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b3b1 3–5·7). UE override는
// 파라미터 이름 하나이고, Rocks 키는 (parameterId, callPath)라 자리 모으기가 이름을 키 여러 개로
// 펼친다. 함수 인스턴스(UX4b1b3b1)와 머티리얼 인스턴스(UX4b2)가 같이 쓴다. UnrealExchange 모듈
// 안에서만 쓴다.
namespace rocks::exchange_detail {

// override가 걸릴 수 있는 파라미터 자리 하나다(UX4b1b3b1 4).
struct ParameterSite {
    explicit ParameterSite(Allocator& allocator) noexcept : name(allocator), callPath(allocator) {
    }

    material::MaterialParameterType type = material::MaterialParameterType::Scalar;
    String name;
    Guid parameterId;
    AssetId owner;
    Array<Guid> callPath;
};

// override 변환의 덤프 모양 오류 detail이다(배열 번호 << 32 | 원소 번호).
inline constexpr uint32 OverrideDetailShift = 32;

// 기반 함수(MaterialFunction, 또는 사슬 끝이 MaterialFunction인 함수 인스턴스) function의 닫힘에서
// 파라미터 자리를 모은다: 그 그래프의 파라미터 노드는 callPath 빈 것, 함수 호출을 따라 들어간
// 그래프는 호출 노드 id 사슬, shared 참은 빈 callPath(UX4b1b3b1 4). 같은 (종류, parameterId,
// callPath)는 한 번이다. 호출 깊이가 상한을 넘거나 순환이면 그 아래는 모으지 않고 경고
// UnsupportedSetting(detail = 깊이)다. 열지 못하는 호출 대상은 건너뛴다(그 함수 임포트·번역이
// 진단한다).
//
// 오류: function의 부모 사슬 끝이 MaterialFunction이 아니면(부모 없음 NotFound, 함수가 아님
// TypeMismatch) parentMissing 참으로 그 오류, 그 밖의 Registry 조회·할당 오류.
Result<void> CollectFunctionParameterSites(AssetImportContext& context,
                                           const material::MaterialNodeCatalog& catalog,
                                           ObjectHandle function, Array<ParameterSite>& out,
                                           Array<ExchangeSettingWarning>& warnings,
                                           bool& parentMissing) noexcept;

// 머티리얼(Material 또는 사슬 끝이 Material인 인스턴스) material의 닫힘에서 파라미터 자리를 모은다
// (UX4b2 3): 머티리얼 그래프의 파라미터는 owner = 머티리얼·빈 callPath, 함수 호출을 따라 들어간
// 그래프는 owner = 호출이 가리킨 에셋·호출 노드 id 사슬, shared 참은 빈 callPath. 오류는
// CollectFunctionParameterSites와 같다(사슬 끝이 Material이 아니면 parentMissing 참).
Result<void> CollectMaterialParameterSites(AssetImportContext& context,
                                           const material::MaterialNodeCatalog& catalog,
                                           ObjectHandle material, Array<ParameterSite>& out,
                                           Array<ExchangeSettingWarning>& warnings,
                                           bool& parentMissing) noexcept;

// 함수 호출 노드(callNode — data.nodes 번호)가 부르는 function의 닫힘에서 공유 파라미터 기본값을 UE
// 순회 순서(함수 그래프마다 호출된 함수 먼저, 다음 그 함수의 파라미터)로 out 끝에 더한다
// (UX4b1b3b2 2). 같은 함수 안 노드 순서는 Rocks 그래프의 정규 순서다(UE 식 배열 순서는 잃었다 —
// 같은 함수 안 같은 이름은 함수 임포트가 이미 맞췄다). 경고·오류는 CollectFunctionParameterSites와
// 같다.
Result<void> CollectFunctionDefaults(AssetImportContext& context,
                                     const material::MaterialNodeCatalog& catalog,
                                     ObjectHandle function, usize callNode,
                                     Array<ExchangeFunctionParameter>& out,
                                     Array<ExchangeSettingWarning>& warnings) noexcept;

// settings의 UE override 배열 11종을 writer의 열린 객체에 Rocks 필드 키·배열로 쓴다(덤프에 없는
// 배열은 빈 배열 — UX4b1b3b1 3·5). 원소는 sites의 같은 이름(대소문자 무시)·종류 자리마다 하나다.
// 경고: 레이어 association·Index가 -1이 아님 UnsupportedSetting, 대상 없는 에셋 값
// MissingUnrealDependency, 맞는 자리 없음 UnmatchedParameterOverride(detail = 배열 번호 << 32 |
// 원소 번호, key = 이름).
//
// 오류: 원소 모양이 다르면 CorruptData(corruptDetail = 배열 번호 << 32 | 원소 번호), writer·할당
// 오류.
//
// staticSwitches·staticMasks가 유효하면 static 원소를 settings 키 대신 그 배열에서 읽는다(머티리얼
// 인스턴스는 StaticParametersRuntime·EditorOnlyData 안에 있다 — UX4b2 3).
Result<void> WriteParameterOverrides(JsonValue settings, Span<const ParameterSite> sites,
                                     const OrderedMap<String, AssetId>& references,
                                     JsonWriter& writer, Array<ExchangeSettingWarning>& warnings,
                                     uint64& corruptDetail, JsonValue staticSwitches = {},
                                     JsonValue staticMasks = {}) noexcept;

// 결과 2번 인스턴스 override 하나다(8.9절 10번 UX6b2 7): 부모의 Baked 자리와 값 참조 텍스트(자기
// 보조 출력 key — ImportExchangeJson locals가 받는다).
struct BakedOverride {
    const ParameterSite* site = nullptr;
    StringView value;
};

// override 배열 11종을 writer의 열린 객체에 Rocks 필드 키·배열로 쓰되 textureOverrides에만
// overrides 원소를 쓴다(UX6b2 7 — UE override는 옮기지 않는다). 오류: site null InvalidArgument,
// writer·할당 오류.
Result<void> WriteBakedOverrides(Span<const BakedOverride> overrides,
                                 const OrderedMap<String, AssetId>& references, JsonWriter& writer,
                                 Array<ExchangeSettingWarning>& warnings) noexcept;

// UE override 배열 11종의 원소 수 합이다(static 위치는 WriteParameterOverrides와 같다 — 결과 2번이
// 버린 수의 Log에 쓴다).
usize CountParameterOverrides(JsonValue settings, JsonValue staticSwitches = {},
                              JsonValue staticMasks = {}) noexcept;

// UE override 배열 키인가(설정 행 표가 아닌 이 변환이 다루는 키).
bool IsParameterOverrideKey(StringView key) noexcept;

} // namespace rocks::exchange_detail
