#include "AssetCultureGroups.h"
#include "EngineAssetsInternal.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ClassRef.h>
#include <Object/NativeClass.h>

// 에셋 그룹과 그 언어의 구현이다(Docs/Design/Localization 6.5절 "LZ11 구현 규칙").
namespace rocks::engine_assets_detail {

AssetCultureGroups::AssetCultureGroups(Allocator& allocator) noexcept
    : allocator_(&allocator), groups_(allocator) {
}

Result<void> AssetCultureGroups::Initialize(const AssetCultureGroupSettings& settings,
                                            TypeRegistry& types, bool ignoresCultures) noexcept {
    groups_.Clear();
    auto read = ReadGroups(settings, types);
    if (read) {
        read = ReadCultures(settings, !ignoresCultures);
    }

    if (!read) {
        groups_.Clear();
    }

    return read;
}

Result<void> AssetCultureGroups::ReadGroups(const AssetCultureGroupSettings& settings,
                                            TypeRegistry& types) noexcept {
    for (usize index = 0; index < settings.groups.Size(); ++index) {
        const AssetCultureGroup& source = settings.groups[index];
        if (source.name.IsEmpty()) {
            Log::Error(LogEngineAssets, "Asset culture group {Index} has no name", index);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (Find(source.name.View()) != NotFoundIndex) {
            Log::Error(LogEngineAssets, "Asset culture group '{Group}' is listed twice",
                       source.name.View());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Group group(*allocator_);
        if (auto named = group.name.TryAssign(source.name.View()); !named) {
            return named;
        }

        if (auto read = ReadGroupTypes(source, types, group); !read) {
            return read;
        }

        if (auto added = groups_.TryPushBack(Move(group)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AssetCultureGroups::ReadGroupTypes(const AssetCultureGroup& source,
                                                TypeRegistry& types, Group& group) const noexcept {
    for (const String& text : source.types) {
        ClassReferenceTextFailure why{};
        auto type = ParseClassReferenceText(types, text.View(), ObjectTypeIdOf<Asset>(), &why);
        // `none`은 클래스 참조의 빈 값이라 그룹에 적을 타입이 아니다.
        const bool isNone = type && type.Value() == TypeId{};
        if (!type || isNone) {
            Log::Error(LogEngineAssets,
                       "The type '{Type}' of asset culture group '{Group}' cannot be used: "
                       "{Reason}",
                       text.View(), source.name.View(),
                       isNone ? StringView("'none' does not name an asset type")
                              : StringView(ClassReferenceTextFailureReason(why)));
            return Result<void>::Failure(type ? ErrorCode::InvalidArgument : type.Error());
        }

        StringView owner;
        for (const Group& earlier : groups_) {
            for (const TypeId& listed : earlier.types) {
                owner = listed == type.Value() ? earlier.name.View() : owner;
            }
        }

        for (const TypeId& listed : group.types) {
            owner = listed == type.Value() ? group.name.View() : owner;
        }

        if (!owner.IsEmpty()) {
            Log::Error(LogEngineAssets,
                       "The type '{Type}' of asset culture group '{Group}' is already in group "
                       "'{Owner}'; a type may be listed once",
                       text.View(), source.name.View(), owner);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = group.types.TryPushBack(type.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AssetCultureGroups::ReadCultures(const AssetCultureGroupSettings& settings,
                                              bool applies) noexcept {
    // 그룹마다 이번 설정 값이다(없으면 빈 뷰). 뷰는 settings의 것이다.
    Array<StringView> values(*allocator_);
    Array<bool> listed(*allocator_);
    if (auto sized = values.TryResize(groups_.Size()); !sized) {
        return sized;
    }

    if (auto sized = listed.TryResize(groups_.Size()); !sized) {
        return sized;
    }

    for (const auto& row : settings.cultures) {
        const usize index = Find(row.key.View());
        if (index == NotFoundIndex) {
            Log::Warning(LogEngineAssets,
                         "The culture '{Culture}' is set for the unknown asset culture group "
                         "'{Group}'; it is ignored",
                         row.value.View(), row.key.View());
            continue;
        }

        if (listed[index]) {
            Log::Warning(LogEngineAssets,
                         "The culture '{Culture}' is a second culture of the asset culture group "
                         "'{Group}'; it is ignored",
                         row.value.View(), row.key.View());
            continue;
        }

        listed[index] = true;
        values[index] = row.value.View();
    }

    // 할당은 모두 여기서 한다 — 실패하면 어느 그룹도 바뀌지 않는다.
    Array<String> settingTexts(*allocator_);
    if (auto reserved = settingTexts.TryReserve(groups_.Size()); !reserved) {
        return reserved;
    }

    for (const StringView value : values) {
        auto added = settingTexts.TryEmplaceBack(*allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto copied = added.Value()->TryAssign(value); !copied) {
            return copied;
        }
    }

    for (usize index = 0; index < groups_.Size(); ++index) {
        Group& group = groups_[index];
        if (group.settingSeen && group.setting.View() == values[index]) {
            continue;
        }

        group.setting = Move(settingTexts[index]);
        group.settingSeen = true;
        if (!applies) {
            continue;
        }

        group.cultureFromSetting = true;

        auto culture = ParseCulture(values[index]);
        if (!culture) {
            Log::Warning(LogEngineAssets,
                         "The culture '{Culture}' of the asset culture group '{Group}' cannot be "
                         "used ({Error}); the group follows the text culture",
                         values[index], group.name.View(), ErrorCodeName(culture.Error()));
        }

        group.culture = culture ? culture.Value() : CultureTag();
    }

    return Result<void>::Success();
}

void AssetCultureGroups::ApplySettings(const AssetCultureGroupSettings& settings) noexcept {
    if (auto read = ReadCultures(settings, true); !read) {
        Log::Error(LogEngineAssets,
                   "The cultures of the asset culture groups could not be read ({Error})",
                   ErrorCodeName(read.Error()));
    }
}

usize AssetCultureGroups::Find(StringView group) const noexcept {
    for (usize index = 0; index < groups_.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(groups_[index].name.View(), group)) {
            return index;
        }
    }

    return NotFoundIndex;
}

void AssetCultureGroups::SetCulture(usize index, const CultureTag& culture) noexcept {
    groups_[index].culture = culture;
    groups_[index].cultureFromSetting = false;
}

const CultureTag& AssetCultureGroups::Culture(usize index) const noexcept {
    return groups_[index].culture;
}

bool AssetCultureGroups::HasChanges() const noexcept {
    for (const Group& group : groups_) {
        if (group.culture.View() != group.committed.View()) {
            return true;
        }
    }

    return false;
}

void AssetCultureGroups::Commit() noexcept {
    for (Group& group : groups_) {
        group.cultureFromSetting = false;
        if (group.culture.View() == group.committed.View()) {
            continue;
        }

        group.committed = group.culture;
        if (group.culture.IsEmpty()) {
            Log::Info(LogEngineAssets, "The asset culture group '{Group}' follows the text culture",
                      group.name.View());
        } else {
            Log::Info(LogEngineAssets, "The asset culture group '{Group}' uses culture '{Culture}'",
                      group.name.View(), group.culture.View());
        }
    }
}

void AssetCultureGroups::Revert() noexcept {
    for (Group& group : groups_) {
        group.culture = group.committed;
        // 쓰지 못한 설정 값은 다음에 설정이 바뀔 때 다시 읽는다.
        group.settingSeen = group.settingSeen && !group.cultureFromSetting;
        group.cultureFromSetting = false;
    }
}

Result<void> AssetCultureGroups::AppendTypeCultures(Array<AssetTypeCulture>& out) const noexcept {
    for (const Group& group : groups_) {
        if (group.culture.IsEmpty()) {
            continue;
        }

        for (const TypeId& type : group.types) {
            if (auto added = out.TryPushBack(AssetTypeCulture{type, group.culture}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<CultureTag> AssetCultureGroups::ParseCulture(StringView culture) noexcept {
    if (culture.IsEmpty()) {
        return Result<CultureTag>::Success(CultureTag());
    }

    auto tag = CultureTag::Parse(culture);
    if (!tag || IsPseudoCulture(tag.Value())) {
        return tag;
    }

    // 표를 지을 때(LocalizedAssetRedirects::Build)와 같은 검사다.
    if (auto chain = BuildCultureChain(tag.Value()); !chain) {
        return Result<CultureTag>::Failure(chain.Error());
    }

    return tag;
}

} // namespace rocks::engine_assets_detail
