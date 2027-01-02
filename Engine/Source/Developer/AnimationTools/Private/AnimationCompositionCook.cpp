#include "EventSettingsIssueLog.h"

#include <AnimationTools/AnimationCompositionCook.h>
#include <AnimationTools/ChildAnimationComposition.h>
#include <AnimationTools/ChildAnimationCompositionTag.h>

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Optional.h>
#include <Object/ObjectRegistry.h>

// 애니메이션 컴포지션 쿠킹 처리기다(Docs/Design/AnimationComposition 4.3절 — ACM1).
namespace rocks {
// 유니티 빌드에서 다른 처리기의 같은 이름 도우미와 겹치지 않게 파일 전용 namespace에 둔다.
namespace animation_composition_cook {

Result<void> CookFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                      uint64 detail = 0) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

// composition을 빌려 body를 부른다. 빌리지 못하면 쿠킹의 실패다.
template <class Body>
Result<void> ReadComposition(CookContext& context, ObjectHandle composition, Body&& body) noexcept {
    auto borrowed = context.registry->Resolve<AnimationComposition>(context.access, composition);
    if (!borrowed) {
        return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return CookFail(context, AssetDiagnosticCode::None, value.Error());
    }

    const AnimationComposition& read = *value.Value();
    return body(read);
}

uint64 DetailOf(const AnimationCompositionDiagnostic& diagnostic) noexcept {
    return diagnostic.index == AnimationCompositionNoIndex ? 0 : diagnostic.index;
}

// 쿠킹할 내용이 규칙을 지키는지 본다.
Result<void> Validate(CookContext& context, ObjectHandle composition) noexcept {
    return ReadComposition(
        context, composition, [&context](const AnimationComposition& value) noexcept {
            AnimationCompositionDiagnostic failure;
            auto checked =
                ValidateAnimationComposition(*context.registry, context.access, value, &failure);
            if (checked) {
                return checked;
            }

            animation_tools_detail::LogEventSettingsIssue(
                context.entry != nullptr ? context.entry->id : AssetId{}, failure.index,
                failure.settingsIssue);
            return CookFail(context, failure.code, checked.Error(), DetailOf(failure));
        });
}

// 부모와 합치지 못했거나 쓸 수 없는 바꾸기가 있다.
Result<void> FailMerge(const CookContext& context, const Result<void>& merged,
                       Span<const AnimationCompositionDiagnostic> issues) noexcept {
    if (issues.IsEmpty()) {
        return CookFail(context, AssetDiagnosticCode::None, merged.Error());
    }

    return CookFail(context, issues[0].code, merged ? issues[0].error : merged.Error(),
                    DetailOf(issues[0]));
}

// key에서 prefix를 뺀 나머지다. prefix로 시작하지 않으면 값이 없다.
Optional<StringView> TagSuffix(StringView key, StringView prefix) noexcept {
    const auto rest = key.StartsWith(prefix) ? key.TryMidBytes(prefix.ByteCount())
                                             : Result<StringView>::Failure(ErrorCode::NotFound);
    return rest ? Optional<StringView>(rest.Value()) : Optional<StringView>();
}

// 키가 prefix와 suffix를 이은 것인 태그의 에셋이다. 없거나 id가 아니면 null이다.
AssetId FindAssetTag(const AssetIndexEntry& entry, StringView prefix, StringView suffix) noexcept {
    for (const PackageTag& tag : entry.tags) {
        const Optional<StringView> rest = TagSuffix(tag.key.View(), prefix);
        if (!rest.HasValue() || rest.Value() != suffix) {
            continue;
        }

        const auto id = AssetId::TryParse(tag.value.View());
        return id ? id.Value() : AssetId{};
    }

    return AssetId{};
}

// 자식이 asset 대신 쓰는 에셋이다. 바꾸지 않으면 asset이다.
AssetId FindReplacement(const AssetIndexEntry& entry, AssetId asset) noexcept {
    for (const PackageTag& tag : entry.tags) {
        const Optional<StringView> number =
            TagSuffix(tag.key.View(), ChildCompositionSourceTagPrefix);
        const auto source = number.HasValue() ? AssetId::TryParse(tag.value.View())
                                              : Result<AssetId>::Failure(ErrorCode::NotFound);
        if (!source || source.Value() != asset) {
            continue;
        }

        const AssetId target = FindAssetTag(entry, ChildCompositionTargetTagPrefix, number.Value());
        return target.IsNull() ? asset : target;
    }

    return asset;
}

} // namespace animation_composition_cook

Result<void> AnimationCompositionCookProcessor::Cook(CookContext& context) const noexcept {
    using namespace animation_composition_cook;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return CookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return CookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<AnimationComposition>()) {
        return CookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    bool isChild = false;
    if (auto read = ReadComposition(context, asset.Value(),
                                    [&isChild](const AnimationComposition& value) noexcept {
                                        isChild = IsChildAnimationComposition(value);
                                        return Result<void>::Success();
                                    });
        !read) {
        return read;
    }

    const auto write = [&context, &asset]() noexcept {
        auto valid = Validate(context, asset.Value());
        // bulk 정렬은 프로파일 값이다(컴포지션에는 bulk가 없다 — 0 = 최소 정렬 없음).
        return valid ? WriteCookedPackage(context, 0) : Move(valid);
    };
    if (!isChild) {
        return write();
    }

    // 쿠킹할 내용을 자식에 쓰고, 성공하든 실패하든 되돌린다.
    Array<AnimationCompositionDiagnostic> issues(registry.ObjectAllocator());
    auto merged =
        MergeChildAnimationComposition(registry, access, asset.Value(), asset.Value(), issues);
    auto cooked = issues.IsEmpty() && merged ? write() : FailMerge(context, merged, issues.View());
    // 되돌리지 못하면 편집한 에셋에 쿠킹 값이 남는다. 앞의 오류보다 먼저 알린다.
    if (auto cleared = ClearMergedAnimationComposition(registry, access, asset.Value()); !cleared) {
        return CookFail(context, AssetDiagnosticCode::None, cleared.Error());
    }

    return cooked;
}

Result<void> AnimationCompositionCookProcessor::AppendIndexedCookDependencies(
    const AssetIndexEntry& entry, const AssetIndex& index, Array<AssetId>& out) const noexcept {
    using namespace animation_composition_cook;
    const AssetId parent = FindAssetTag(entry, ChildCompositionParentTagKey, StringView());
    if (parent.IsNull()) {
        return Result<void>::Success();
    }

    const auto found = index.FindById(parent);
    if (!found) {
        // 부모가 없으면 쿠킹이 Build 의존에서 알린다.
        return found.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                    : Result<void>::Failure(found.Error());
    }

    for (const PackageDependencyEntry& dependency : found.Value()->dependencies) {
        const bool isSoft = dependency.kind == PackageDependencyKind::Soft;
        // 없는 Soft 대상은 오류가 아니다. 더하면 Hard처럼 오류가 된다.
        if ((!isSoft && dependency.kind != PackageDependencyKind::Hard) ||
            (isSoft && !index.FindById(dependency.asset))) {
            continue;
        }

        if (auto added = out.TryPushBack(FindReplacement(entry, dependency.asset)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RegisterAnimationCompositionCookProcessor(void* state,
                                                       CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<AnimationComposition>(),
                          *static_cast<const AnimationCompositionCookProcessor*>(state));
}

} // namespace rocks
