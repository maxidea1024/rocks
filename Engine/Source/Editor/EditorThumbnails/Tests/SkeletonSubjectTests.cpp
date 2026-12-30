#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/SkeletonSubject.h"

#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// 스켈레톤과 애니메이션에 놓을 메시를 색인에서 찾는 시험이다(Docs/Design/RocksStrata 52.6절).
// 찾는 규칙은 타입을 받으므로 시험 에셋으로 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace skeleton_subject_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using asset_fixture::EditableLinkAsset;
using editor::FindFirstDependency;
using editor::FindFirstUser;

constexpr uint64 SharedId = 3500;
constexpr uint64 LateUserId = 3501;
constexpr uint64 EarlyUserId = 3502;
constexpr uint64 UnusedId = 3503;

// SharedId를 Hard로 가리키는 에셋을 만들어 저장한다.
bool CreateUser(SessionScene& scene, StringView text, uint64 id) noexcept {
    auto path = ParseLogicalPath(scene.allocator, text);
    auto scope = scene.session.BeginWrite();
    EditorPackageSet& set = scene.session.Packages();
    if (!path || !scope ||
        !set.Create(path.Value(), GeneratedType<EditableLinkAsset>::Id(), FixedId(id))) {
        return false;
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectHandle user = RepresentativeOf(set, id);
    auto* link = Pointer<EditableLinkAsset>(registry, user);
    return link != nullptr &&
           registry.SetReference(set.Access(), user, link->target,
                                 RepresentativeOf(set, SharedId)) &&
           set.MarkDirty(FixedId(id)) &&
           set.Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{});
}

TEST(SkeletonSubject_FindsUserAndDependency) {
    AssetEnv env;
    SessionScene scene(env, "skeleton-subject-project", "skeleton-subject-engine");
    REQUIRE(env.Ready() && scene.Prepare(env, nullptr) && scene.Open(env));
    REQUIRE(scene.CreateSaved("/Game/Kit/Shared", SharedId));
    REQUIRE(scene.CreateSaved("/Game/Kit/Unused", UnusedId));
    const AssetIndex& index = scene.session.Service().Index();
    const TypeId userType = GeneratedType<EditableLinkAsset>::Id();
    const TypeId sharedType = GeneratedType<EditableAsset>::Id();
    auto none = FindFirstUser(index, FixedId(SharedId), userType);
    REQUIRE(none);
    CHECK(none.Value().IsNull());

    // 만든 순서가 아니라 경로 순으로 첫째다.
    REQUIRE(CreateUser(scene, "/Game/Kit/Late", LateUserId));
    REQUIRE(CreateUser(scene, "/Game/Kit/Early", EarlyUserId));
    auto user = FindFirstUser(index, FixedId(SharedId), userType);
    REQUIRE(user);
    CHECK(user.Value() == FixedId(EarlyUserId));
    auto mistyped = FindFirstUser(index, FixedId(SharedId), sharedType);
    REQUIRE(mistyped);
    CHECK(mistyped.Value().IsNull());

    auto used = FindFirstDependency(index, FixedId(LateUserId), sharedType);
    REQUIRE(used);
    CHECK(used.Value() == FixedId(SharedId));
    auto unused = FindFirstDependency(index, FixedId(UnusedId), sharedType);
    REQUIRE(unused);
    CHECK(unused.Value().IsNull());
    CHECK(FindFirstDependency(index, AssetId{}, sharedType).Error() == ErrorCode::NotFound);

    // 스켈레톤이 아닌 것에는 놓을 메시가 없다.
    auto clip = editor::FindClipMesh(index, FixedId(LateUserId));
    REQUIRE(clip);
    CHECK(clip.Value().IsNull());
}

} // namespace skeleton_subject_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
