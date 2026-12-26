#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"

#include <Base/Compiler.h>
#include <AssetDatabase/ScriptClassTags.h>
#include <AssetTestFixtures/CombinationAssets.generated.h>
#include <AssetTestFixtures/CombinationAssets.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>

// 고른 Sparks 클래스 태그의 시험이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.8절): 값의 모든
// 자리(단일·배열·고정 배열·사전의 키와 값·집합·struct 멤버·InstancedStruct 내용)와 패키지 안의 모든
// 객체에서 모은다. 네이티브 클래스·null·EditorOnly 필드는 남기지 않는다. 등록되지 않은 클래스는
// Sparks 클래스인지 알 수 없으므로 남긴다.
using namespace rocks;
namespace script_class_tags_tests_file {

using namespace rocks::asset_test;
using asset_fixture::ComboAsset;
using asset_fixture::ComboClassRef;
using asset_fixture::ComboEditorAsset;

namespace {

// 이 프로세스에 없는 클래스다(Sparks 프로그램을 읽지 못했다).
TypeId Missing(uint64 number) noexcept {
    return TypeId{0x5363726970745467ull, number};
}

ClassRef<Asset> Picks(uint64 number) noexcept {
    return ClassRef<Asset>(Missing(number));
}

// sink의 클래스 태그가 numbers의 Missing과 정확히 같은지다.
bool TagsAre(const AssetTagSink& sink, Allocator& allocator, Span<const uint64> numbers) noexcept {
    usize found = 0;
    for (const PackageTag& tag : sink.Tags()) {
        if (tag.key.View() != ScriptClassTagKey) {
            return false;
        }

        bool expected = false;
        for (const uint64 number : numbers) {
            StringBuilder<64> text(allocator);
            if (!text.TryAppendFormat("{}", Missing(number))) {
                return false;
            }

            expected = expected || tag.value.View() == text.View();
        }

        if (!expected) {
            return false;
        }

        ++found;
    }

    return found == numbers.Size();
}

} // namespace

TEST(ScriptClassTags_CollectsEveryPlace) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ObjectRegistry& registry = *env.source;
    Allocator& objects = registry.ObjectAllocator();
    auto package = NewPackage(registry, registry.OwnerAccess(), FixedId(1), PackageKind::Editor);
    REQUIRE(package);
    const ObjectHandle asset =
        Make<ComboAsset>(registry, GeneratedType<ComboAsset>::Id(), package.Value().Handle(), "");
    const ObjectHandle inner =
        Make<ComboAsset>(registry, GeneratedType<ComboAsset>::Id(), asset, "Inner");
    ComboAsset* value = Pointer<ComboAsset>(registry, asset);
    ComboAsset* child = Pointer<ComboAsset>(registry, inner);
    REQUIRE(value != nullptr && child != nullptr);

    AssetTagSink none(env.allocator);
    REQUIRE(CollectScriptClassTags(registry, registry.OwnerAccess(), package.Value().Handle(),
                                   env.allocator, none));
    CHECK(none.Tags().IsEmpty());

    ComboClassRef& refs = value->values.cClassRef;
    value->fClassRef = Picks(1);
    refs.value = Picks(2);
    refs.fixed[1] = Picks(3);
    REQUIRE(refs.array.TryPushBack(Picks(4)));
    REQUIRE(refs.array.TryPushBack(ClassRef<Asset>::Of<ComboAsset>()));
    REQUIRE(refs.keyed.Insert(Picks(5), int32{1}));
    REQUIRE(refs.mapped.Insert(int32{1}, Picks(6)));
    REQUIRE(refs.set.Add(Picks(7)));
    REQUIRE(value->fInstanced.Emplace<ComboClassRef>(env.types, objects));
    value->fInstanced.Get<ComboClassRef>()->value = Picks(8);
    child->fClassRef = Picks(9);
    // 같은 클래스를 둘이 골라도 태그는 하나다.
    child->values.cClassRef.value = Picks(1);

    AssetTagSink tags(env.allocator);
    REQUIRE(CollectScriptClassTags(registry, registry.OwnerAccess(), package.Value().Handle(),
                                   env.allocator, tags));
    const uint64 everywhere[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    CHECK(TagsAre(tags, env.allocator, everywhere));

    // 할당이 몇 번째에 실패하든 빠진 태그 없이 성공하거나 OutOfMemory로 실패한다.
    test::NFailAllocator failing(env.allocator);
    bool completed = false;
    for (uint64 attempt = 1; attempt < 200 && !completed; ++attempt) {
        failing.FailOnAttempt(attempt);
        AssetTagSink sink(failing);
        const Result<void> collected = CollectScriptClassTags(
            registry, registry.OwnerAccess(), package.Value().Handle(), failing, sink);
        completed = failing.Attempts() < attempt;
        failing.DisableFailure();
        if (collected) {
            CHECK(TagsAre(sink, env.allocator, everywhere));
        } else {
            CHECK(collected.Error() == ErrorCode::OutOfMemory);
        }
    }

    CHECK(completed);
}

#if ROCKS_WITH_EDITOR_DATA
TEST(ScriptClassTags_SkipsEditorOnly) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ObjectRegistry& registry = *env.source;
    auto package = NewPackage(registry, registry.OwnerAccess(), FixedId(2), PackageKind::Editor);
    REQUIRE(package);
    const ObjectHandle asset = Make<ComboEditorAsset>(
        registry, GeneratedType<ComboEditorAsset>::Id(), package.Value().Handle(), "");
    ComboEditorAsset* value = Pointer<ComboEditorAsset>(registry, asset);
    REQUIRE(value != nullptr);
    value->fClassRef = Picks(1);
    value->values.cClassRef.value = Picks(2);
    AssetTagSink tags(env.allocator);
    REQUIRE(CollectScriptClassTags(registry, registry.OwnerAccess(), package.Value().Handle(),
                                   env.allocator, tags));
    CHECK(tags.Tags().IsEmpty());
}
#endif

} // namespace script_class_tags_tests_file
