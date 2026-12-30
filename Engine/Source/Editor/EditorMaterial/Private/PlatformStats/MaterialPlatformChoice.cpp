#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformChoice.h"

#include "../MaterialNameList.h"
#include "MaterialPlatforms.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorMaterial/MaterialPlatformStatsSettings.generated.h>

namespace rocks::editor {

namespace {

constexpr StringView ShownFormatsTarget = "Editor.MaterialPlatformStats.shownFormats";
constexpr StringView HiddenFormatsTarget = "Editor.MaterialPlatformStats.hiddenFormats";
constexpr StringView DerivedInstancesTarget = "Editor.MaterialPlatformStats.derivedInstances";

// 설정 파일에 적는 이름이다(없는 값이면 비었다).
StringView NameOf(MaterialDerivedInstanceStats value) noexcept {
    switch (value) {
    case MaterialDerivedInstanceStats::Ignore:
        return "Ignore";
    case MaterialDerivedInstanceStats::Compile:
        return "Compile";
    case MaterialDerivedInstanceStats::Show:
        return "Show";
    }

    return {};
}

// 품질마다의 설정 필드다.
struct PlatformQualityField {
    material::MaterialQualityLevel quality;
    bool MaterialPlatformStatsSettings::* value;
    StringView target;
};

constexpr PlatformQualityField PlatformQualityFields[] = {
    {material::MaterialQualityLevel::Low, &MaterialPlatformStatsSettings::lowQuality,
     "Editor.MaterialPlatformStats.lowQuality"},
    {material::MaterialQualityLevel::Medium, &MaterialPlatformStatsSettings::mediumQuality,
     "Editor.MaterialPlatformStats.mediumQuality"},
    {material::MaterialQualityLevel::High, &MaterialPlatformStatsSettings::highQuality,
     "Editor.MaterialPlatformStats.highQuality"},
    {material::MaterialQualityLevel::Epic, &MaterialPlatformStatsSettings::epicQuality,
     "Editor.MaterialPlatformStats.epicQuality"},
};

const PlatformQualityField* FindQualityField(material::MaterialQualityLevel quality) noexcept {
    for (const PlatformQualityField& field : PlatformQualityFields) {
        if (field.quality == quality) {
            return &field;
        }
    }

    return nullptr;
}

} // namespace

bool MaterialPlatformChoice::IsShown(const MaterialPlatform& platform) const noexcept {
    if (!platform.canCompile) {
        return false;
    }

    const StringView id = platform.facts.FormatId();
    return platform.isShownByDefault ? !ContainsMaterialName(Values().hiddenFormats.View(), id)
                                     : ContainsMaterialName(Values().shownFormats.View(), id);
}

Result<void> MaterialPlatformChoice::Show(const MaterialPlatform& platform, bool isShown) noexcept {
    const StringView id = platform.facts.FormatId();
    if (!platform.canCompile) {
        Log::Error(LogEditorMaterial,
                   "The shader format {Format} cannot be compiled on this computer, so its stats "
                   "cannot be shown",
                   id);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (IsShown(platform) == isShown) {
        return Result<void>::Success();
    }

    const bool isHiddenList = platform.isShownByDefault;
    Array<String> next(allocator_);
    StringBuilder<> text(allocator_);
    if (auto made = ToggleMaterialName(isHiddenList ? Values().hiddenFormats.View()
                                                    : Values().shownFormats.View(),
                                       id, isShown != isHiddenList, next, text);
        !made) {
        Log::Error(LogEditorMaterial, "The shown shader formats could not be changed ({Error})",
                   ErrorCodeName(made.Error()));
        return made;
    }

    Result<void> written = Result<void>::Success();
    if (IsSaved()) {
        written =
            writer_.Write(isHiddenList ? HiddenFormatsTarget : ShownFormatsTarget, text.View());
    } else {
        (isHiddenList ? Unsaved().hiddenFormats : Unsaved().shownFormats) = Move(next);
    }

    // 파일에 쓰지 못해도 이번 실행의 값은 바뀌었을 수 있다. 그러면 열린 화면도 따라간다.
    if (IsShown(platform) == isShown) {
        ++revision_;
    }

    return written;
}

bool MaterialPlatformChoice::IsShown(material::MaterialQualityLevel quality) const noexcept {
    const PlatformQualityField* field = FindQualityField(quality);
    return field != nullptr && Values().*(field->value);
}

Result<void> MaterialPlatformChoice::Show(material::MaterialQualityLevel quality,
                                          bool isShown) noexcept {
    const PlatformQualityField* field = FindQualityField(quality);
    if (field == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsShown(quality) == isShown) {
        return Result<void>::Success();
    }

    Result<void> written = Result<void>::Success();
    if (IsSaved()) {
        written = writer_.Write(field->target, isShown ? "true" : "false");
    } else {
        Unsaved().*(field->value) = isShown;
    }

    if (IsShown(quality) == isShown) {
        ++revision_;
    }

    return written;
}

Result<void>
MaterialPlatformChoice::SetDerivedInstances(MaterialDerivedInstanceStats value) noexcept {
    const StringView name = NameOf(value);
    if (name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (DerivedInstances() == value) {
        return Result<void>::Success();
    }

    Result<void> written = Result<void>::Success();
    if (IsSaved()) {
        written = writer_.Write(DerivedInstancesTarget, name);
    } else {
        Unsaved().derivedInstances = value;
    }

    if (DerivedInstances() == value) {
        ++revision_;
    }

    return written;
}

Result<void> MaterialPlatformChoice::Attach(config::ConfigContext& config,
                                            platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<MaterialPlatformStatsSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    if (attached_ == nullptr) {
        attached_ = static_cast<const MaterialPlatformStatsSettings*>(value.Value());
        ++revision_;
    }

    return Result<void>::Success();
}

void MaterialPlatformChoice::BeginTrial() noexcept {
    const MaterialPlatformStatsSettings initial(allocator_);
    trial_.shownFormats.Clear();
    trial_.hiddenFormats.Clear();
    for (const PlatformQualityField& field : PlatformQualityFields) {
        trial_.*(field.value) = initial.*(field.value);
    }

    trial_.derivedInstances = initial.derivedInstances;

    isTrial_ = true;
    ++revision_;
}

void MaterialPlatformChoice::EndTrial() noexcept {
    if (isTrial_) {
        isTrial_ = false;
        ++revision_;
    }
}

void MaterialPlatformChoice::Detach() noexcept {
    if (attached_ != nullptr) {
        for (const PlatformQualityField& field : PlatformQualityFields) {
            own_.*(field.value) = attached_->*(field.value);
        }

        own_.derivedInstances = attached_->derivedInstances;

        Result<void> kept = CopyMaterialNames(attached_->shownFormats.View(), own_.shownFormats);
        if (kept) {
            kept = CopyMaterialNames(attached_->hiddenFormats.View(), own_.hiddenFormats);
        }

        if (!kept) {
            Log::Warning(LogEditorMaterial,
                         "The shown shader formats could not be kept after the settings were "
                         "released ({Error})",
                         ErrorCodeName(kept.Error()));
        }
    }

    writer_.Detach();
    attached_ = nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
