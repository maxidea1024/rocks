#include "InlineObjectTestSupport.h"

#include <Base/Compiler.h>

// 참조가 끊긴 안쪽 객체를 지우는 규칙의 시험이다(Docs/Design/RocksStrata/64-InlineObjects.ko.md
// 64.4절): 비우기와 되돌리기와 함수 편집, 서로 가리키는 형제, 밖에서 가리키는 객체와 거기서 닿는
// 객체, 파일에 남지 않음.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inline_object_sweep_tests_file {

using namespace rocks::inline_object_test;
using editor::ContainerOp;

namespace {

// 만들지 않고 고르는 필드 chosen이 object를 가리키게 한다(준비).
bool Choose(InlineScene& scene, ObjectHandle object) noexcept {
    const ObjectHandle owner = scene.Owner();
    return WithBorrow<InlineOwnerAsset>(
        scene.Registry(), owner, [&](InlineOwnerAsset& value) noexcept {
            return scene.Registry()
                .SetReference(scene.Access(), owner, value.chosen, object)
                .IsOk();
        });
}

} // namespace

TEST(InlineObjectSweep_ClearDeletesElements) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const usize before = scene.base.ObjectCount();
    const ObjectHandle first = scene.MakeElement<InlineHealPart>(0);
    const ObjectHandle second = scene.MakeElement<InlineDamagePart>(1);
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    const PathStep list{FieldIdOf<InlineOwnerAsset>("parts")};
    REQUIRE(scene.Edit(list, ContainerOp::Clear));
    CHECK(scene.base.ObjectCount() == before);

    REQUIRE(scene.History().Undo());
    const PathStep at[] = {scene.Element(1)};
    CHECK(scene.Read(scene.Owner(), at) == second);
    REQUIRE(scene.base.Save(InlineOwnerId));
    CHECK(scene.base.InFile("InlineHealPart_0", InlineOwnerId));

    // 지운 객체는 저장한 파일에도 없다.
    REQUIRE(scene.Edit(list, ContainerOp::Clear));
    REQUIRE(scene.base.Save(InlineOwnerId));
    CHECK(!scene.base.InFile("InlineHealPart_0", InlineOwnerId));
}

TEST(InlineObjectSweep_ResetToDefault) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const usize before = scene.base.ObjectCount();
    REQUIRE(!scene.Make<InlineHealPart>("part").IsNull());
    REQUIRE(!scene.MakeElement<InlineHealPart>(0).IsNull());
    const ObjectHandle targets[] = {scene.Owner()};
    constexpr StringView Names[] = {"part", "parts"};
    for (const StringView name : Names) {
        const PathStep steps[] = {{FieldIdOf<InlineOwnerAsset>(name)}};
        CHECK(scene.base.commands
                  .ResetToDefault(scene.Header(), targets, PropertyPath{.steps = steps})
                  .IsSuccess());
    }

    CHECK(scene.ElementCount() == 0);
    CHECK(scene.base.ObjectCount() == before);
    REQUIRE(scene.History().Undo());
    CHECK(scene.ElementCount() == 1);
}

TEST(InlineObjectSweep_LinkedSiblingsDeletedTogether) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const usize before = scene.base.ObjectCount();
    const ObjectHandle first = scene.MakeElement<InlineHealPart>(0);
    const ObjectHandle second = scene.MakeElement<InlineHealPart>(1);
    REQUIRE(scene.Link(first, second));
    REQUIRE(scene.Link(second, first));
    REQUIRE(scene.Edit(PathStep{FieldIdOf<InlineOwnerAsset>("parts")}, ContainerOp::Clear));
    CHECK(scene.base.ObjectCount() == before);

    REQUIRE(scene.History().Undo());
    const PathStep sibling[] = {{FieldIdOf<InlinePart>("sibling")}};
    CHECK(scene.Read(first, sibling) == second);
    CHECK(scene.Read(second, sibling) == first);
}

TEST(InlineObjectSweep_KeepsReachableObjects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle chosen = scene.MakeElement<InlineHealPart>(0);
    const ObjectHandle behind = scene.MakeElement<InlineHealPart>(1);
    const ObjectHandle loose = scene.MakeElement<InlineHealPart>(2);
    REQUIRE(Choose(scene, chosen));
    REQUIRE(scene.Link(chosen, behind));
    // 지울 것이 남길 것을 가리켜도 지운다.
    REQUIRE(scene.Link(loose, chosen));

    REQUIRE(scene.Edit(PathStep{FieldIdOf<InlineOwnerAsset>("parts")}, ContainerOp::Clear));
    CHECK(scene.base.IsAlive(chosen));
    CHECK(scene.base.IsAlive(behind));
    CHECK(!scene.base.IsAlive(loose));
    REQUIRE(scene.History().Undo());
    CHECK(scene.base.IsAlive(loose));
}

// 대상 하나가 다른 대상의 안쪽 객체면 바깥 것과 함께 지운다.
TEST(InlineObjectSweep_TargetsInsideEachOther) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const PathStep child[] = {{FieldIdOf<InlinePart>("child")}};
    const ObjectHandle top = scene.Make<InlineHealPart>("part");
    REQUIRE(scene.Set(top, child, IdOf<InlineHealPart>()).IsSuccess());
    const ObjectHandle middle = scene.Read(top, child);
    REQUIRE(scene.Set(middle, child, IdOf<InlineHealPart>()).IsSuccess());
    const ObjectHandle bottom = scene.Read(middle, child);

    const ObjectHandle targets[] = {top, middle};
    REQUIRE(scene.base.commands
                .SetInlineObject(scene.Header(), targets, PropertyPath{.steps = child}, TypeId{})
                .IsSuccess());
    CHECK(scene.base.IsAlive(top));
    CHECK(!scene.base.IsAlive(middle));
    CHECK(!scene.base.IsAlive(bottom));
    REQUIRE(scene.History().Undo());
    CHECK(scene.Read(top, child) == middle);
    CHECK(scene.Read(middle, child) == bottom);
}

TEST(InlineObjectSweep_EditFields) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.Make<InlineHealPart>("part");
    REQUIRE(!part.IsNull());
    const ObjectHandle targets[] = {scene.Owner()};
    const Guid fields[] = {FieldIdOf<InlineOwnerAsset>("part")};
    const auto result = scene.base.commands.EditFields(
        scene.Header(), targets, fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&](ObjectHandle object, uint32) noexcept -> Result<bool> {
                const bool done = WithBorrow<InlineOwnerAsset>(
                    scene.Registry(), object, [&](InlineOwnerAsset& value) noexcept {
                        return scene.Registry()
                            .SetReference(scene.Access(), object, value.part, ObjectHandle{})
                            .IsOk();
                    });
                return done ? Result<bool>::Success(true)
                            : Result<bool>::Failure(ErrorCode::InvalidArgument);
            }));
    REQUIRE(result.IsSuccess());
    CHECK(!scene.base.IsAlive(part));
    REQUIRE(scene.History().Undo());
    CHECK(scene.base.IsAlive(part));
}

} // namespace inline_object_sweep_tests_file

#endif
