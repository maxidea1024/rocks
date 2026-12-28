#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// layer info 에셋의 이름을 색인 태그로 내는 hook이다(Docs/Design/Terrain 8.10.4절 — UE 에셋
// 레지스트리의 LayerName 태그). 편집기가 에셋을 열지 않고 같은 이름의 layer info를 찾는다.
//
// 스레드: 등록은 hook 테이블 소유 스레드다.
namespace rocks {

// 태그의 키다. 값은 TerrainLayerInfo::layerName의 글자다. 이름이 없는 layer info는 내지 않는다.
// 이름은 ASCII 대소문자를 가리지 않으므로 값도 그렇게 비교한다(EqualsIgnoringAsciiCase).
inline constexpr StringView TerrainLayerInfoNameTag("layerName");

// TerrainLayerInfo의 태그 hook을 table에 등록하고 등록 handle을 tokens 끝에 더한다. handle은
// 테이블을 쓰는 동안 쥔다.
//
// 사용 예(제품 hook 묶음):
//   if (auto layers = RegisterTerrainLayerInfoTags(table, tokens); !layers) { return layers; }
//
// 오류: AssetTypeHookTable::Register의 오류(같은 테이블에 두 번 AlreadyExists 등), 할당 실패.
ROCKS_TERRAINTOOLS_API Result<void>
RegisterTerrainLayerInfoTags(AssetTypeHookTable& table,
                             Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
