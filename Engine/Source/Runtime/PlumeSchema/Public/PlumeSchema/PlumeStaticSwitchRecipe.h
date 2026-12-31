#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <PlumeSchema/PlumeStaticSwitchValue.h>

// static bool 머티리얼 파생 에셋의 레시피 값이다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.5절). 시스템 저장 태그 hook(PlumeSchema)이 쓰고, 생성기와
// 시스템 쿠킹 처리기(PlumeCook)가 읽는다.
//
// 값은 `<정점 입력>|<이름>=<0|1>;<이름>=<0|1>...`이다. 목록은 비지 않고 이름 byte 순이며 ASCII
// 대소문자를 접어 같은 이름이 없다(머티리얼 매개변수 이름은 UE FName처럼 대소문자를 가리지
// 않는다). 이름은 비지 않은 유효한 UTF-8이고 `;`·`=`·`|`·제어 문자(U+0000–U+001F, U+007F)를
// 갖지 않는다(PlumeStaticSwitchNameValid). 정점 입력도 같은 규칙의 이름이다.
//
// 사용 예:
//   Array<PlumeStaticSwitchValue> values(allocator);   // binding 차례로 담는다
//   if (auto made = PlumeCanonicalizeStaticSwitches(values); !made) { return made; }
//   String value(allocator);
//   if (auto encoded = EncodePlumeStaticSwitchRecipe("PlumeSprite", values.View(), value);
//       !encoded) { return encoded; }
//   sink.AddDerivedAsset({PlumeStaticSwitchGeneratorName, material, value.View()});
//
// 스레드: 상태가 없는 함수라 어디서나 부른다.
namespace rocks {

// 생성기 이름이다(DerivedAssetRecipeView::generator).
inline constexpr StringView PlumeStaticSwitchGeneratorName = "PlumeStaticSwitchMaterial";

// name이 레시피 이름으로 쓸 수 있는 글인가다(위 규칙).
ROCKS_PLUMESCHEMA_API bool PlumeStaticSwitchNameValid(StringView name) noexcept;

// binding 차례로 담은 values를 정규 목록으로 바꾼다: 같은 이름(ASCII 대소문자 무시)은 나중 것만 그
// 글 그대로 남기고(UE와 같다) 이름 byte 순으로 둔다. 오류: 쓸 수 없는 이름 InvalidArgument(values는
// 그대로), 할당 실패.
ROCKS_PLUMESCHEMA_API Result<void>
PlumeCanonicalizeStaticSwitches(Array<PlumeStaticSwitchValue>& values) noexcept;

// 정점 입력과 정규 목록으로 레시피 값을 out에 쓴다(out을 먼저 비운다). 오류: 정점 입력이나 이름을
// 쓸 수 없음, 목록이 비었거나 정규가 아님 InvalidArgument, 할당 실패.
ROCKS_PLUMESCHEMA_API Result<void>
EncodePlumeStaticSwitchRecipe(StringView vertexInput, Span<const PlumeStaticSwitchValue> canonical,
                              String& out) noexcept;

// 레시피 값 text를 읽는다. vertexInput은 text를 빌린다. out은 먼저 비운다. 오류: 정규형이 아님
// (구분 글자, 빈 목록, 이름 규칙, 순서·중복, 0·1이 아닌 값) InvalidArgument, 할당 실패.
ROCKS_PLUMESCHEMA_API Result<void>
DecodePlumeStaticSwitchRecipe(StringView text, StringView& vertexInput,
                              Array<PlumeStaticSwitchValue>& out) noexcept;

} // namespace rocks
