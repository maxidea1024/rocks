#pragma once

#include <Core/Text/StringView.h>

// 머티리얼 함수의 색인 태그다(Docs/Design/MaterialEditor 9.2절 MEN2b). 저장할 때 MaterialFunction
// 태그 hook이 남기고, 편집기가 함수를 열지 않고 Palette와 노드 메뉴, 호출 노드의 제목을 채울 때
// 읽는다. 노출 이름(Caption)과 쓰임(Usage)은 모든 함수에 있고, 나머지는 라이브러리에 드러낸 함수
// (exposeToLibrary가 켜지고 usage가 General)에만 있다.
//
// 사용 예(색인에서 드러낸 함수 찾기):
//   for (const PackageTag& tag : entry.tags) {
//       if (tag.key.View() == MaterialFunctionLibraryTagKey) { ... }
//   }
namespace rocks {

// 드러낸 함수의 표시다.
inline constexpr StringView MaterialFunctionLibraryTagKey = "MaterialFunction.Library";
inline constexpr StringView MaterialFunctionLibraryTagValue = "1";
// 라이브러리 분류다(분류마다 하나, 분류가 없으면 태그도 없다).
inline constexpr StringView MaterialFunctionCategoryTagKey = "MaterialFunction.Category";
// 호출 노드에 보일 이름이다(비었으면 태그도 없다 — 에셋 이름을 쓴다).
inline constexpr StringView MaterialFunctionCaptionTagKey = "MaterialFunction.Caption";
// 함수의 쓰임이다(레이어 자리에 고를 수 있는 함수를 가린다). 일반 함수에는 태그가 없다.
inline constexpr StringView MaterialFunctionUsageTagKey = "MaterialFunction.Usage";
inline constexpr StringView MaterialFunctionLayerUsageTagValue = "Layer";
inline constexpr StringView MaterialFunctionBlendUsageTagValue = "LayerBlend";
inline constexpr StringView MaterialFunctionDescriptionTagKey = "MaterialFunction.Description";
// 입력의 핀 타입 이름이다(MaterialPinTypeName — 타입마다 하나).
inline constexpr StringView MaterialFunctionInputTagKey = "MaterialFunction.Input";
// 출력이 있으면 핀 타입 이름 "Any"다(출력의 타입은 번역 때 정해진다).
inline constexpr StringView MaterialFunctionOutputTagKey = "MaterialFunction.Output";

} // namespace rocks
