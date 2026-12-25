#include "SettingsCatalog.h"

#include "SettingsEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Meta/EditorMetadata.h>
#include <Meta/TypeSchema.h>
#include <Object/EditorDisplayText.h>

namespace rocks::editor {

namespace {

constexpr StringView CatalogGameBranch = "Game";

// 두 절의 순서다: 컨테이너 → 범주 열쇠 → 표시 이름 원문(SourcePattern) → 섹션 이름(모두 byte 순 —
// 언어마다 순서가 바뀌지 않는다).
bool CatalogSectionBefore(const SettingsCatalogSection& left,
                          const SettingsCatalogSection& right) noexcept {
    if (left.container != right.container) {
        return left.container < right.container;
    }

    if (const int category = StringView::CompareBytes(left.category.View(), right.category.View());
        category != 0) {
        return category < 0;
    }

    if (const int name = StringView::CompareBytes(left.displayName.SourcePattern(),
                                                  right.displayName.SourcePattern());
        name != 0) {
        return name < 0;
    }

    return StringView::CompareBytes(left.section, right.section) < 0;
}

// 설정 화면에 보일 필드(노출 Edit·DisplayOnly, Event 아님)가 하나라도 있는지다(세부 1 개정 20).
bool CatalogHasShownField(const TypeSchema& schema) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.kind != FieldKind::Event && field.editor != nullptr &&
            field.editor->exposure != EditExposure::None) {
            return true;
        }
    }

    return false;
}

} // namespace

SettingsCatalog::SettingsCatalog(Allocator& allocator) noexcept
    : allocator_(allocator), sections_(allocator) {
}

SettingsContainer SettingsCatalog::ContainerOf(StringView branch) noexcept {
    return branch == SettingsEditorBranch ? SettingsContainer::EditorPreferences
                                          : SettingsContainer::ProjectSettings;
}

Result<SettingsContainer> SettingsCatalog::FindContainer(Allocator& allocator,
                                                         const config::ConfigContext& config,
                                                         TypeId type) noexcept {
    Array<config::SettingsTypeInfo> infos(allocator);
    if (auto listed = config.GetSettingsTypes(infos); !listed) {
        return Result<SettingsContainer>::Failure(listed.Error());
    }

    for (const config::SettingsTypeInfo& info : infos) {
        if (info.type == type) {
            return Result<SettingsContainer>::Success(ContainerOf(info.branch));
        }
    }

    return Result<SettingsContainer>::Failure(ErrorCode::NotFound);
}

StringView SettingsCatalog::DefaultCategory(StringView branch) noexcept {
    if (branch == SettingsEditorBranch) {
        return GeneralCategory;
    }

    if (branch == CatalogGameBranch) {
        return GameCategory;
    }

    for (const StringView builtIn : config::DefaultConfigBranches) {
        if (branch == builtIn) {
            return EngineCategory;
        }
    }

    // 플러그인 branch는 자기 이름이 범주다.
    return branch;
}

Result<void> SettingsCatalog::Build(const config::ConfigContext& config, TypeRegistry& types,
                                    const SettingsSections& overrides) noexcept {
    sections_.Clear();
    Array<config::SettingsTypeInfo> infos(allocator_);
    auto listed = config.GetSettingsTypes(infos);
    for (usize index = 0; listed && index < infos.Size(); ++index) {
        listed = AddSection(infos[index], types, overrides);
    }

    if (!listed) {
        sections_.Clear();
        return listed;
    }

    sections_.Sort(&CatalogSectionBefore);
    return Result<void>::Success();
}

const SettingsCatalogSection* SettingsCatalog::Find(TypeId type) const noexcept {
    for (const SettingsCatalogSection& section : sections_) {
        if (section.type == type) {
            return &section;
        }
    }

    return nullptr;
}

Result<void> SettingsCatalog::AddSection(const config::SettingsTypeInfo& info, TypeRegistry& types,
                                         const SettingsSections& overrides) noexcept {
    SettingsCatalogSection section{.type = info.type,
                                   .branch = info.branch,
                                   .section = info.section,
                                   .schema = info.schema,
                                   .container = ContainerOf(info.branch),
                                   .category = String(allocator_)};
    const SettingsSections::Entry* custom = overrides.Find(info.type);
    const bool customCategory = custom != nullptr && !custom->category.IsEmpty();
    auto filled = section.category.TryAssign(customCategory ? custom->category.View()
                                                            : DefaultCategory(info.branch));
    if (!filled) {
        return filled;
    }

    auto lease = types.AcquireValueType(info.type, TypeKind::Struct);
    section.available = lease.IsOk();
    if (!section.available) {
        Log::Warning(LogSettingsEditor,
                     "Settings section {Branch}.{Section} is not available: its type is not "
                     "registered for the settings screen ({Error})",
                     info.branch, info.section, ErrorCodeName(lease.Error()));
    }

    const TypeSchema* schema = section.available ? &lease.Value().Schema() : nullptr;
    // 노출 필드가 없는 struct(사용자 상태만 담는 설정 — 예 PlacementUserSettings)는 절을 만들지
    // 않는다. 형식이 없는 절은 필드를 알 수 없어 그대로 둔다(안내 글).
    if (schema != nullptr && !CatalogHasShownField(*schema)) {
        return Result<void>::Success();
    }

    // 이름·설명은 UE GetSectionText·GetSectionDescription(클래스 표시 이름·툴팁 Text)과 같다
    // (Docs/Design/Localization 6.2절 LZ5a3c).
    if (custom != nullptr && !custom->displayName.IsEmpty()) {
        section.displayName = custom->displayName.Clone();
    } else if (schema != nullptr) {
        auto shown = TypeDisplayName(*schema);
        if (!shown) {
            return Result<void>::Failure(shown.Error());
        }

        section.displayName = Move(shown.Value());
    } else {
        // 형식 등록부에 없는 절은 타입 메타데이터가 없다 — 섹션 이름 낱말 나눔을 값으로 보인다.
        String words(allocator_);
        if (auto split = DefaultDisplayName(info.section, words); !split) {
            return split;
        }

        section.displayName = Text::FromValue(words.View());
        if (!section.displayName.IsValid()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (custom != nullptr && !custom->description.IsEmpty()) {
        section.description = custom->description.Clone();
    } else if (schema != nullptr) {
        auto helped = TypeHelp(*schema);
        if (!helped) {
            return Result<void>::Failure(helped.Error());
        }

        section.description = Move(helped.Value());
    }

    return sections_.TryPushBack(Move(section));
}

} // namespace rocks::editor
