#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatforms.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <MaterialCook/MaterialCookTarget.h>

namespace rocks::editor {

namespace {

// 엔진이 아는 형식의 이름이다. 형식 정의 파일에는 사람이 읽을 이름이 없다.
struct KnownMaterialPlatform {
    StringView formatId;
    MaterialPlatformCategory category;
    TextLiteral label;
    TextLiteral description;
};

constexpr KnownMaterialPlatform KnownMaterialPlatforms[] = {
    {"D3D11_SM5", MaterialPlatformCategory::Desktop,
     Loc("MaterialEditor.PlatformStats.D3D11Sm5", "DirectX SM5"),
     Loc("MaterialEditor.PlatformStats.D3D11Sm5Description", "Desktop, DirectX, Shader Model 5")},
    {"D3D12_SM6", MaterialPlatformCategory::Desktop,
     Loc("MaterialEditor.PlatformStats.D3D12Sm6", "DirectX SM6"),
     Loc("MaterialEditor.PlatformStats.D3D12Sm6Description", "Desktop, DirectX, Shader Model 6")},
    {"VULKAN_SM5", MaterialPlatformCategory::Desktop,
     Loc("MaterialEditor.PlatformStats.VulkanSm5", "Vulkan SM5"),
     Loc("MaterialEditor.PlatformStats.VulkanSm5Description", "Desktop, Vulkan, Shader Model 5")},
    {"METAL_SM5", MaterialPlatformCategory::Desktop,
     Loc("MaterialEditor.PlatformStats.MetalSm5", "Metal SM5"),
     Loc("MaterialEditor.PlatformStats.MetalSm5Description", "macOS, Metal, Shader Model 5")},
    {"GLES31_PC", MaterialPlatformCategory::Desktop,
     Loc("MaterialEditor.PlatformStats.GlesPc", "GLES Mobile"),
     Loc("MaterialEditor.PlatformStats.GlesPcDescription", "Desktop, OpenGL ES 3.1, Mobile")},
    {"GLES31_ANDROID", MaterialPlatformCategory::Android,
     Loc("MaterialEditor.PlatformStats.GlesAndroid", "Android GLES Mobile"),
     Loc("MaterialEditor.PlatformStats.GlesAndroidDescription", "Android, OpenGL ES 3.1, Mobile")},
    {"VULKAN_ANDROID", MaterialPlatformCategory::Android,
     Loc("MaterialEditor.PlatformStats.VulkanAndroid", "Android Vulkan Mobile"),
     Loc("MaterialEditor.PlatformStats.VulkanAndroidDescription", "Android, Vulkan, Mobile")},
    {"METAL_IOS", MaterialPlatformCategory::Ios,
     Loc("MaterialEditor.PlatformStats.MetalIos", "iOS Metal Mobile"),
     Loc("MaterialEditor.PlatformStats.MetalIosDescription", "iOS, Metal, Mobile")},
    {"METAL_IOS_SIM", MaterialPlatformCategory::Ios,
     Loc("MaterialEditor.PlatformStats.MetalIosSimulator", "iOS Simulator Metal Mobile"),
     Loc("MaterialEditor.PlatformStats.MetalIosSimulatorDescription",
         "iOS Simulator, Metal, Mobile")},
};

const KnownMaterialPlatform* FindKnownMaterialPlatform(StringView id) noexcept {
    for (const KnownMaterialPlatform& known : KnownMaterialPlatforms) {
        if (known.formatId == id) {
            return &known;
        }
    }

    return nullptr;
}

// 표에 없는 형식의 갈래다(프로젝트나 플러그인이 더한 형식).
MaterialPlatformCategory GuessMaterialPlatformCategory(
    const shader::ShaderFormatFacts& facts) noexcept {
    if ((facts.platformClasses & shader::ShaderPlatformClassConsole) != 0) {
        return MaterialPlatformCategory::Console;
    }

    if ((facts.platformClasses & shader::ShaderPlatformClassPc) != 0) {
        return MaterialPlatformCategory::Desktop;
    }

    return facts.backend == shader::ShaderBackend::Metal ? MaterialPlatformCategory::Ios
                                                         : MaterialPlatformCategory::Android;
}

bool ContainsFormatId(Span<const String> ids, StringView id) noexcept {
    for (const String& item : ids) {
        if (item.View() == id) {
            return true;
        }
    }

    return false;
}

// 데스크톱에서도 도는 모바일 형식인가다. UE도 에디터의 RHI와 함께 모바일 미리보기 형식을 보인다.
bool IsDesktopMobileFormat(const shader::ShaderFormatFacts& facts) noexcept {
    constexpr uint32 Both = shader::ShaderPlatformClassMobile | shader::ShaderPlatformClassPc;
    return (facts.platformClasses & Both) == Both;
}

} // namespace

material::MaterialTranslationTarget
MaterialPlatforms::TargetOf(const MaterialPlatform& platform,
                            material::MaterialQualityLevel quality) const noexcept {
    return MakeMaterialCookTarget(quality, platform.facts, shaderSettings, renderPaths);
}

Result<SharedPtr<const MaterialPlatforms>>
MakeMaterialPlatforms(Allocator& allocator, const MaterialPlatformsDesc& desc) noexcept {
    using Made = Result<SharedPtr<const MaterialPlatforms>>;
    if (desc.shaderSettings == nullptr || desc.renderPaths == 0) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<MaterialPlatforms>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    MaterialPlatforms& platforms = *made.Value();
    platforms.shaderSettings = *desc.shaderSettings;
    platforms.renderPaths = desc.renderPaths;
    const auto add = [&](const shader::ShaderFormatFacts& facts,
                         MaterialPlatformCategory category) noexcept {
        const bool canCompile = ContainsFormatId(desc.compilable, facts.FormatId());
        return platforms.items.TryPushBack(
            {.facts = facts,
             .category = category,
             .canCompile = canCompile,
             .isShownByDefault = canCompile && (facts.FormatId() == desc.drawnFormat ||
                                                IsDesktopMobileFormat(facts))});
    };
    for (usize number = 0; number < MaterialPlatformCategoryCount; ++number) {
        const auto category = static_cast<MaterialPlatformCategory>(number);
        for (const KnownMaterialPlatform& known : KnownMaterialPlatforms) {
            for (const shader::ShaderFormatFacts& facts : desc.formats) {
                if (known.category != category || !(facts.FormatId() == known.formatId)) {
                    continue;
                }

                if (auto added = add(facts, category); !added) {
                    return Made::Failure(added.Error());
                }
            }
        }

        for (const shader::ShaderFormatFacts& facts : desc.formats) {
            if (FindKnownMaterialPlatform(facts.FormatId()) != nullptr ||
                GuessMaterialPlatformCategory(facts) != category) {
                continue;
            }

            if (auto added = add(facts, category); !added) {
                return Made::Failure(added.Error());
            }
        }
    }

    return Made::Success(SharedPtr<const MaterialPlatforms>(Move(made.Value())));
}

Text MaterialPlatformLabel(const MaterialPlatform& platform) noexcept {
    const KnownMaterialPlatform* known = FindKnownMaterialPlatform(platform.facts.FormatId());
    return known != nullptr ? Text(known->label) : Text::FromValue(platform.facts.FormatId());
}

Text MaterialPlatformDescription(const MaterialPlatform& platform) noexcept {
    const KnownMaterialPlatform* known = FindKnownMaterialPlatform(platform.facts.FormatId());
    return known != nullptr ? Text(known->description) : Text::FromValue(platform.facts.FormatId());
}

Text MaterialPlatformCategoryLabel(MaterialPlatformCategory category) noexcept {
    switch (category) {
    case MaterialPlatformCategory::Android:
        return Text(Loc("MaterialEditor.PlatformStats.Android", "Android"));
    case MaterialPlatformCategory::Ios:
        return Text(Loc("MaterialEditor.PlatformStats.Ios", "iOS"));
    case MaterialPlatformCategory::Console:
        return Text(Loc("MaterialEditor.PlatformStats.Console", "Console"));
    case MaterialPlatformCategory::Desktop:
        break;
    }

    return Text(Loc("MaterialEditor.PlatformStats.Desktop", "Desktop"));
}

ui::ThemeSlot MaterialPlatformCategoryColor(MaterialPlatformCategory category) noexcept {
    switch (category) {
    case MaterialPlatformCategory::Android:
        return ui::ThemeSlot::AccentGreen;
    case MaterialPlatformCategory::Ios:
        return ui::ThemeSlot::AccentYellow;
    case MaterialPlatformCategory::Console:
        return ui::ThemeSlot::AccentPurple;
    case MaterialPlatformCategory::Desktop:
        break;
    }

    return ui::ThemeSlot::AccentBlue;
}

Text MaterialPlatformQualityLabel(material::MaterialQualityLevel quality) noexcept {
    using material::MaterialQualityLevel;
    switch (quality) {
    case MaterialQualityLevel::Low:
        return Text(Loc("MaterialEditor.PlatformStats.LowQuality", "Low Quality"));
    case MaterialQualityLevel::Medium:
        return Text(Loc("MaterialEditor.PlatformStats.MediumQuality", "Medium Quality"));
    case MaterialQualityLevel::Epic:
        return Text(Loc("MaterialEditor.PlatformStats.EpicQuality", "Epic Quality"));
    case MaterialQualityLevel::High:
    case MaterialQualityLevel::None:
        break;
    }

    return Text(Loc("MaterialEditor.PlatformStats.HighQuality", "High Quality"));
}

ui::ThemeSlot MaterialPlatformQualityColor(material::MaterialQualityLevel quality) noexcept {
    using material::MaterialQualityLevel;
    switch (quality) {
    case MaterialQualityLevel::Low:
        return ui::ThemeSlot::AccentGreen;
    case MaterialQualityLevel::Medium:
        return ui::ThemeSlot::Warning;
    case MaterialQualityLevel::Epic:
        return ui::ThemeSlot::Error;
    case MaterialQualityLevel::High:
    case MaterialQualityLevel::None:
        break;
    }

    return ui::ThemeSlot::AccentOrange;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
