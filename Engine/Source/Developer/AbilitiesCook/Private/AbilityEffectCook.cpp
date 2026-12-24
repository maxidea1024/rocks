#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeSet.generated.h>
#include <AbilitiesCook/AbilityEffectCook.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Tags/TagDictionary.h>

namespace rocks {
namespace {

inline constexpr LogCategory LogAbilitiesCook{"Abilities.Cook"};

Result<void> EffectCookFail(CookContext& context, AssetDiagnosticCode code,
                            ErrorCode error) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
    }

    return Result<void>::Failure(error);
}

StringView EffectPath(const CookContext& context) noexcept {
    return context.entry != nullptr ? context.entry->path.View() : StringView("(unknown)");
}

// 잘못마다 한 줄을 남긴다. 쿠킹을 막는 잘못이 있었는지다. 등록되지 않은 수치 묶음은 스크립트
// 클래스일 수 있어 막지 않는다(3.6절). 그런 묶음의 수치는 실행 사본을 만들 때 본다.
bool ReportIssues(StringView path, const Array<AbilityEffectIssue>& issues) noexcept {
    bool broken = false;
    for (const AbilityEffectIssue& issue : issues) {
        const char* const problem = DescribeAbilityEffectIssue(issue.kind);
        const char* const part = AbilityEffectPartName(issue.part);
        if (issue.kind == AbilityEffectIssue::Kind::UnknownAttributeSet) {
            Log::Info(LogAbilitiesCook,
                      "{Path}: {Problem} ({Part} {Item}); the game checks this attribute when it "
                      "loads the effect",
                      path, problem, part, issue.item);
            continue;
        }

        Log::Error(LogAbilitiesCook, "{Path}: {Problem} ({Part} {Item})", path, problem, part,
                   issue.item);
        broken = true;
    }

    return broken;
}

// types에 있는 수치 묶음마다 그 수치 이름을 모은 해시다. 타입 버전은 필드 이름이 바뀌어도 그대로라
// (Docs/Design/ReflectionFoundations 4장) 쿠커의 타입 표로는 바뀐 것을 알 수 없다.
Result<ContentHash> HashAttributeSets(Allocator& allocator, TypeRegistry& types) noexcept {
    using Out = Result<ContentHash>;
    Array<TypeVersionEntry> list(allocator);
    if (auto listed = types.ListTypeVersions(list); !listed) {
        return Out::Failure(listed.Error());
    }

    NuggetKeyWriter writer;
    for (const TypeVersionEntry& entry : list) {
        if (entry.kind != TypeKind::Class) {
            continue;
        }

        auto set = types.AcquireDerivedClass(entry.type, TypeIdOf<AttributeSet>());
        if (!set) {
            if (set.Error() == ErrorCode::InvalidArgument) {
                continue;
            }

            return Out::Failure(set.Error());
        }

        writer.WriteGuid(entry.type);
        for (const FieldSchema& field : set.Value().Schema().fields) {
            if (const StringView name = AttributeKey::NameOf(field); !name.IsEmpty()) {
                writer.WriteString(name);
            }
        }
    }

    return writer.Finish();
}

} // namespace

Result<bool> AbilityEffectCookProcessor::WriteDerivedKey(NuggetKeyWriter& writer,
                                                         const AssetIndexEntry& entry,
                                                         const AssetIndex& index) const noexcept {
    (void)entry;
    (void)index;
    if (dictionary_ == nullptr) {
        return Result<bool>::Success(false);
    }

    writer.WriteDigest(dictionary_->Hash());
    writer.WriteDigest(attributes_);
    return Result<bool>::Success(true);
}

Result<void> AbilityEffectCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    auto effect = registry.FindChild(context.access, context.package, StringView());
    if (!effect) {
        return EffectCookFail(context, AssetDiagnosticCode::None, effect.Error());
    }

    if (dictionary_ == nullptr) {
        Log::Error(LogAbilitiesCook,
                   "{Path}: the ability effect cannot be checked without the tag dictionary of "
                   "the project",
                   EffectPath(context));
        return EffectCookFail(context, AssetDiagnosticCode::None, ErrorCode::DependencyFailed);
    }

    Array<AbilityEffectIssue> issues(*context.allocator);
    if (auto checked =
            ValidateAbilityEffect(registry, context.access, effect.Value(), *dictionary_, issues);
        !checked) {
        return EffectCookFail(context, AssetDiagnosticCode::None, checked.Error());
    }

    if (ReportIssues(EffectPath(context), issues)) {
        return EffectCookFail(context, AssetDiagnosticCode::InvalidAbilityEffect,
                              ErrorCode::InvalidArgument);
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterAbilityEffectCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AbilityEffectCookProcessor& processor = *static_cast<AbilityEffectCookProcessor*>(state);
    auto attributes = HashAttributeSets(*processor.allocator_, table.Types());
    if (!attributes) {
        return Result<void>::Failure(attributes.Error());
    }

    processor.attributes_ = attributes.Value();
    return table.Register(TypeIdOf<AbilityEffect>(), processor);
}

} // namespace rocks
