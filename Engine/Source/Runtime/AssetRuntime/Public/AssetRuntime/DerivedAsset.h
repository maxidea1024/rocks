#pragma once

#include <AssetRuntime/DerivedAssetRecipe.h>
#include <AssetRuntime/DerivedAssetRecipeView.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

// 파생 에셋의 레시피와 저장 태그다(Docs/Design/AssetSystem/24-DerivedAssets.ko.md 24.1·24.2절).
// 파생 에셋은 다른 에셋 하나와 짧은 값에서 정해지는, 파일이 없는 에셋이다. 쿠커와 에디터 소스가
// 레시피에서 메모리에 만든다. 패키지는 쓰는 레시피를 태그로 내고, 파생 id는 저장하지 않고
// 레시피에서 계산한다(복제한 패키지의 태그는 사본 원본을 가리키므로 id도 따라 바뀐다).
//
// 사용 예:
//   DerivedAssetRecipeView recipe{"TerrainMaterial", material, "0:grass,1:rock"};
//   auto id = DerivedAssetId(recipe);           // 어디서 계산해도 같은 값
//   if (auto added = sink.AddDerivedAsset(recipe); !added) { ... }   // AssetTagSink
//
// 스레드: 상태가 없는 함수라 어디서나 부른다.
namespace rocks {

// 태그 키의 접두사다(뒤에 생성기 이름이 온다).
inline constexpr StringView DerivedAssetTagPrefix = "DerivedAsset.";
// 태그 값에서 원본 id와 값을 나누는 글자다.
inline constexpr char DerivedAssetTagSeparator = '|';
// 생성기 이름의 byte 상한이다.
inline constexpr usize MaxDerivedAssetGeneratorBytes = 64;

// name이 생성기 이름으로 쓸 수 있는 글인가다(ASCII 영문·숫자, 1–MaxDerivedAssetGeneratorBytes
// byte).
ROCKS_ASSETRUNTIME_API bool IsDerivedAssetGeneratorName(StringView name) noexcept;

// 레시피가 규칙(DerivedAssetRecipeView.h)을 지키는지 본다. 오류: 어기면 InvalidArgument.
ROCKS_ASSETRUNTIME_API Result<void>
CheckDerivedAssetRecipe(const DerivedAssetRecipeView& recipe) noexcept;

// 레시피의 에셋 id다. 생성기 이름·원본·값에서만 정해진다. 오류: CheckDerivedAssetRecipe의 오류.
ROCKS_ASSETRUNTIME_API Result<AssetId>
DerivedAssetId(const DerivedAssetRecipeView& recipe) noexcept;

// 태그 키가 파생 에셋 태그의 것인가다(접두사만 본다).
ROCKS_ASSETRUNTIME_API bool IsDerivedAssetTagKey(StringView key) noexcept;

// 레시피의 저장 태그를 key와 value에 쓴다. AssetTagSink::AddDerivedAsset과 레벨 노드 태그가 같은
// 글을 쓰게 한 곳에 둔다. 오류: CheckDerivedAssetRecipe의 오류, 할당 실패.
ROCKS_ASSETRUNTIME_API Result<void> WriteDerivedAssetTag(const DerivedAssetRecipeView& recipe,
                                                         StringBuilderBase& key,
                                                         StringBuilderBase& value) noexcept;

// 저장 태그 (key, value)가 레시피면 out에 읽고 참, 파생 에셋 태그가 아니면(접두사가 다름) 거짓이다.
// 오류: 접두사는 맞는데 레시피가 아니면(생성기 이름·원본 id·구분 글자) CorruptData, 할당 실패.
ROCKS_ASSETRUNTIME_API Result<bool> ReadDerivedAssetTag(StringView key, StringView value,
                                                        DerivedAssetRecipe& out) noexcept;

} // namespace rocks
