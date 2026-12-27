#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TargetProfiles/TargetProfile.h>
#include <UiCore/ThemeColors.h>

// Platform Stats가 견주는 셰이더 형식과 품질의 이름, 갈래, 색이다(Docs/Design/MaterialEditor 14.6절
// MED93·MED99 — UE FMaterialStatsUtils의 플랫폼 표).
namespace rocks::editor {

// 차례가 메뉴와 열의 차례다.
enum class MaterialPlatformCategory : uint8 {
    Desktop,
    Android,
    Ios,
    Console
};

inline constexpr usize MaterialPlatformCategoryCount = 4;

// 품질의 열 차례다.
inline constexpr material::MaterialQualityLevel MaterialPlatformQualities[] = {
    material::MaterialQualityLevel::Low, material::MaterialQualityLevel::Medium,
    material::MaterialQualityLevel::High, material::MaterialQualityLevel::Epic};
inline constexpr usize MaterialPlatformQualityCount =
    sizeof(MaterialPlatformQualities) / sizeof(MaterialPlatformQualities[0]);

// 셰이더 형식 하나다.
struct MaterialPlatform {
    shader::ShaderFormatFacts facts;
    MaterialPlatformCategory category = MaterialPlatformCategory::Desktop;
    // 이 컴퓨터에서 컴파일할 수 있는가다.
    bool canCompile = false;
    // 사용자가 고르기 전에도 보이는가다.
    bool isShownByDefault = false;
};

// 형식 전부와 번역 대상을 만들 프로젝트 설정이다. 만든 뒤 바꾸지 않는다.
//
// 사용 예:
//   auto platforms = MakeMaterialPlatforms(allocator, {.formats = formats.View(),
//                                                      .compilable = compilable.View(),
//                                                      .drawnFormat = "D3D12_SM6",
//                                                      .shaderSettings = &profile.shaderSettings,
//                                                      .renderPaths = renderPaths});
//   for (const MaterialPlatform& platform : platforms.Value()->items) { ... }
struct MaterialPlatforms {
    explicit MaterialPlatforms(Allocator& allocator) noexcept : items(allocator) {
    }

    // 형식의 번역 대상이다(쿠킹과 같다).
    material::MaterialTranslationTarget
    TargetOf(const MaterialPlatform& platform,
             material::MaterialQualityLevel quality) const noexcept;

    // 갈래의 차례이고, 갈래 안은 이름 표의 차례다. 표에 없는 형식은 갈래의 끝이다.
    Array<MaterialPlatform> items;
    ShaderSettings shaderSettings;
    // ShaderRenderPathBits다.
    uint32 renderPaths = 0;
};

struct MaterialPlatformsDesc {
    Span<const shader::ShaderFormatFacts> formats;
    // 이 컴퓨터에서 컴파일할 수 있는 형식의 id다(LoadMaterialCookFormats).
    Span<const String> compilable;
    // 에디터의 렌더러가 쓰는 형식이다(비면 처음에 보일 데스크톱 형식이 없다).
    StringView drawnFormat;
    const ShaderSettings* shaderSettings = nullptr;
    uint32 renderPaths = 0;
};

// 오류: 설정이 없거나 렌더 경로가 0 InvalidArgument, 할당 실패.
Result<SharedPtr<const MaterialPlatforms>>
MakeMaterialPlatforms(Allocator& allocator, const MaterialPlatformsDesc& desc) noexcept;

// 표에 없는 형식은 id를 이름으로 쓴다.
Text MaterialPlatformLabel(const MaterialPlatform& platform) noexcept;
Text MaterialPlatformDescription(const MaterialPlatform& platform) noexcept;
Text MaterialPlatformCategoryLabel(MaterialPlatformCategory category) noexcept;
ui::ThemeSlot MaterialPlatformCategoryColor(MaterialPlatformCategory category) noexcept;

Text MaterialPlatformQualityLabel(material::MaterialQualityLevel quality) noexcept;
ui::ThemeSlot MaterialPlatformQualityColor(material::MaterialQualityLevel quality) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
