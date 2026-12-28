#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/ParameterKey.h>
#include <Object/AssetId.h>

// 칠 layer weight를 읽는 셰이더에 필요한 파라미터의 이름과 키다(Docs/Design/Terrain 14.6.2절).
// 그래프에는 이 파라미터의 노드가 없다. 머티리얼 번역이 layer마다 만들고, 지형이 컴포넌트마다 값을
// 넣는다. 양쪽이 이 함수들로 같은 키를 얻는다.
//
// - weightmap: 텍스처 파라미터 `Weightmap<번호>`. 기본값은 모두 0인 EmptyWeightmapTextureId다.
// - layer mask: 벡터 파라미터 `LayerMask_<소문자 layer 이름>`. weight가 있는 채널만 1이다.
// - weightmap 좌표의 배치: 벡터 파라미터 WeightmapUvScaleBiasParameterName. 같은 이름의 정적
//   스위치를 켠 instance만 쓴다.
//
// 사용 예(컴포넌트 값 넣기):
//   String name(allocator);
//   material::ParameterKey key(allocator);
//   if (auto made = material::MakeLayerMaskParameterName("Grass", name); !made) { return made; }
//   material::MakeGeneratedParameterKey(name.View(), key);
//   parameters.SetVector(key, Vec4f{0.0f, 1.0f, 0.0f, 0.0f}); // G 채널
namespace rocks::material {

// 만들어진 파라미터의 소유 에셋 자리에 쓰는 상수다. 이 id를 가진 에셋은 없다.
inline constexpr AssetId GeneratedMaterialParameterOwner{
    Guid{0x524f434b47454e50ull, 0x0000000000000001ull}};

// 모든 채널이 0인 엔진 텍스처 `/Engine/Materials/T_EmptyWeightmap`이다. weightmap 파라미터의
// 기본값이라, 지형이 값을 넣기 전에는 모든 layer의 weight가 0이다.
inline constexpr AssetId EmptyWeightmapTextureId{
    Guid{0x5c1e0b0f7d5a4a36ull, 0x9a41c2f36be07d18ull}};

// 정규 좌표로 적힌 weightmap 좌표를 텍스처의 자리로 옮기는 파라미터의 이름이다(xy = scale, zw =
// bias, 기본값 (1, 1, 0, 0)). 같은 이름의 정적 스위치가 켜진 instance의 셰이더에만 있다. Polyte
// 지형 메시는 여러 component가 정규 좌표를 함께 쓰므로 필요하다(Docs/Design/Terrain 16.5절).
//
// 사용 예(instance에서 켜기):
//   material::StaticSwitchOverride enabled(allocator);
//   material::MakeGeneratedParameterKey(material::WeightmapUvScaleBiasParameterName, enabled.key);
//   enabled.value = true;
//   instance.staticSwitchOverrides.TryPushBack(Move(enabled));
inline constexpr StringView WeightmapUvScaleBiasParameterName = "TerrainWeightmapUvScaleBias";

// layer 이름을 비교용으로 접는다: ASCII 대문자를 소문자로 바꾼다(Name의 비교 규칙과 같다). 오류:
// 할당 실패.
ROCKS_MATERIALSCHEMA_API Result<void> FoldLayerName(StringView layerName, String& out) noexcept;

// weightmap 텍스처 파라미터의 이름이다. 오류: 할당 실패.
ROCKS_MATERIALSCHEMA_API Result<void> MakeWeightmapParameterName(uint32 weightmapIndex,
                                                                 String& out) noexcept;

// layer mask 벡터 파라미터의 이름이다. 대소문자만 다른 layer 이름은 같은 결과다. 오류: layerName이
// 비면 InvalidArgument, 할당 실패.
ROCKS_MATERIALSCHEMA_API Result<void> MakeLayerMaskParameterName(StringView layerName,
                                                                 String& out) noexcept;

// 만들어진 파라미터 이름의 고정 id다(같은 이름이면 언제나 같다).
ROCKS_MATERIALSCHEMA_API Guid GeneratedParameterId(StringView parameterName) noexcept;

// 그래프에 노드가 없는 정적 스위치의 id인지다. 노드가 없어도 번역이 읽는다.
ROCKS_MATERIALSCHEMA_API bool IsGeneratedStaticSwitch(Guid parameterId) noexcept;

// 만들어진 파라미터의 전역 키다.
ROCKS_MATERIALSCHEMA_API void MakeGeneratedParameterKey(StringView parameterName,
                                                        ParameterKey& out) noexcept;

} // namespace rocks::material
