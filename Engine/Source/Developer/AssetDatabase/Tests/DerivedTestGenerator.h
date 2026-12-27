#pragma once

#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/DerivedAssetGenerator.h>
#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/PackageTags.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>

// 파생 에셋 시험의 생성기와 선언 태그다(Docs/Design/AssetSystem 24장 — 색인, 패키지 집합, 쿠킹
// 시험이 함께 쓴다).
namespace rocks::editor_set_test {

inline constexpr StringView DerivedTestName = "TestCombination";
inline constexpr StringView DerivedTestTagKey = "DerivedAsset.TestCombination";
inline constexpr StringView DerivedTestKindKey = "Kind";
inline constexpr StringView DerivedTestKindValue = "Combination";

// 원본(TestAsset)을 hard로 참조하고 value가 원본 값 + 레시피의 숫자인 TestAsset을 만드는
// 생성기다. 레시피 값은 숫자 한 자리다. 다른 글은 거부한다.
class DerivedTestGenerator final : public DerivedAssetGenerator {
public:
    StringView Name() const noexcept override {
        return DerivedTestName;
    }

    uint32 Version() const noexcept override {
        return version;
    }

    Result<void> Describe(const DerivedAssetRecipeView& recipe,
                          DerivedAssetDescription& out) const noexcept override {
        ++describes;
        if (!IsDigit(recipe.value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        out.type = IdOf<TestAsset>();
        if (contentOnly) {
            return Result<void>::Success();
        }

        // 순서와 중복은 색인에 넣는 쪽이 정리한다.
        for (PackageDependencyKind kind :
             {PackageDependencyKind::Build, PackageDependencyKind::Hard,
              PackageDependencyKind::Build}) {
            if (auto pushed = out.dependencies.TryPushBack(
                    PackageDependencyEntry{recipe.source, kind, TypeId{}, false});
                !pushed) {
                return pushed;
            }
        }

        if (!extraDependency.IsNull()) {
            if (auto pushed = out.dependencies.TryPushBack(PackageDependencyEntry{
                    extraDependency, PackageDependencyKind::Hard, TypeId{}, false});
                !pushed) {
                return pushed;
            }
        }

        PackageTag tag(out.tags.GetAllocator());
        if (auto assigned = tag.key.TryAssign(DerivedTestKindKey); !assigned) {
            return assigned;
        }

        if (auto assigned = tag.value.TryAssign(DerivedTestKindValue); !assigned) {
            return assigned;
        }

        return out.tags.TryPushBack(Move(tag));
    }

    Result<void> Build(const DerivedAssetBuildContext& context) const noexcept override {
        ++builds;
        ObjectRegistry& registry = context.packages.Registry();
        const ObjectAccessContext access = context.packages.Access();
        if (!openInBuild.IsNull()) {
            if (auto opened = context.packages.Open(openInBuild); !opened) {
                return Result<void>::Failure(opened.Error());
            }
        }

        if (buildError != ErrorCode::None) {
            return Result<void>::Failure(buildError);
        }

        const TestAsset* source = Pointer<TestAsset>(registry, context.source);
        TestAsset* asset = Pointer<TestAsset>(registry, context.asset);
        if (source == nullptr || asset == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        asset->value = source->value + (context.recipe.value.Data()[0] - '0');
        if (contentOnly) {
            return Result<void>::Success();
        }

        return registry.SetReference(access, context.asset, asset->hard, context.source);
    }

    static bool IsDigit(StringView value) noexcept {
        return value.ByteCount() == 1 && value.Data()[0] >= '0' && value.Data()[0] <= '9';
    }

    // 색인은 레시피와 판이 같은 항목을 그대로 둔다. 풀어 본 뒤에 다른 칸을 바꾸면 이것도 올린다.
    uint32 version = 1;
    // 참이면 원본을 의존으로 내지 않고 만든 에셋도 참조하지 않는다(24.3절 "원본을 의존으로 내지
    // 않는 생성기"). 태그도 내지 않는다.
    bool contentOnly = false;
    // null이 아니면 Describe가 Hard 의존으로 더한다.
    AssetId extraDependency{};
    // null이 아니면 Build가 연다.
    AssetId openInBuild{};
    // None이 아니면 Build가 이 오류로 실패한다.
    ErrorCode buildError = ErrorCode::None;
    // Build를 부른 횟수다.
    mutable uint32 builds = 0;
    // Describe를 부른 횟수다(색인을 푼 스레드가 쓴다). 색인을 다시 풀지 않았는지 볼 때 쓴다.
    mutable uint32 describes = 0;
};

// source를 value로 만드는 파생 에셋의 id다.
inline AssetId DerivedTestId(uint64 source, StringView value) noexcept {
    auto id = DerivedAssetId({DerivedTestName, FixedId(source), value});
    CHECK(id);
    return id ? id.Value() : AssetId{};
}

// 선언 태그의 값이다("<원본 id>|<value>"). 태그 입력이 빌리므로 쓰기까지 살려 둔다.
inline String DerivedTestTagValue(Allocator& allocator, uint64 source, StringView value) noexcept {
    auto text = TryFormat(allocator, "{}|{}", FixedId(source), value);
    CHECK(text);
    return text ? Move(text.Value()) : String(allocator);
}

// tags를 저장한 TestAsset 패키지 id를 file에 쓴다. hard가 null이 아니면 그것을 참조한다(같은
// registry의 객체). 색인은 부르는 쪽이 다시 읽는다. id 하나는 registry마다 한 번만 만들 수 있다.
inline bool AddTaggedAsset(Allocator& allocator, ObjectRegistry& registry, MemoryFileSystem& files,
                           StringView file, AssetId id, Span<const PackageTagInput> tags,
                           ObjectHandle hard = {}) noexcept {
    auto package = NewPackage(registry, registry.OwnerAccess(), id, PackageKind::Editor);
    if (!package) {
        return false;
    }

    const ObjectHandle asset =
        Make<TestAsset>(registry, IdOf<TestAsset>(), package.Value().Handle(), "");
    TestAsset* value = Pointer<TestAsset>(registry, asset);
    auto tagBytes = WritePackageTags(allocator, tags);
    if (value == nullptr || !tagBytes ||
        (!hard.IsNull() &&
         !registry.SetReference(registry.OwnerAccess(), asset, value->hard, hard))) {
        return false;
    }

    PackageWriteOptions options = EditorOptions();
    options.tags = tagBytes.Value().View();
    const Array<uint8> bytes = Write(allocator, registry, package.Value().Handle(), options);
    return !bytes.IsEmpty() && files.AddFile(file, bytes.View());
}

} // namespace rocks::editor_set_test
