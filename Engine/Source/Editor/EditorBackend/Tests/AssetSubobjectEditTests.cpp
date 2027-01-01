#include "AssetSubobjectTestSupport.h"

#include <AssetTestFixtures/TestAssets.generated.h>
#include <AssetTestFixtures/TestAssets.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

// 에셋 안 객체의 기록 생성과 삭제 시험이다(Docs/Design/RocksStrata/63-AssetSubobjects.ko.md
// 63.5절): 만들기·지우기의 undo와 redo 왕복, 저장한 파일의 내용, 회수와의 관계, 서로 가리키는 형제,
// 거부, 할당 실패, dirty와 revision.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace asset_subobject_edit_tests_file {

using namespace rocks::asset_subobject_test;
using asset_fixture::TestScratch;
using editor::DestroyAssetSubobjectsRecorded;
using editor::NewAssetSubobjectRecorded;
using editor::TransactionScope;

namespace {

constexpr int32 FilledLevel = 7;
constexpr uint8 FilledPayload[] = {4, 0, 2, 7};
constexpr uint64 AssetSubobjectLevelId = 2962;
constexpr uint64 MaxFailedAttempts = 2000;

// 필드, 리플렉션 밖 데이터, 다른 에셋의 참조를 채운다.
bool FillPart(SubobjectScene& scene, ObjectHandle part, ObjectHandle link) noexcept {
    return scene.Fill(part, [&](EditableSubobject& value) noexcept {
        value.level = FilledLevel;
        value.weak = WeakObjectRef<Object>(link);
        return value.payload.TryAppend(Span<const uint8>(FilledPayload)) &&
               scene.Registry().SetReference(scene.Access(), part, value.link, link);
    });
}

bool IsFilled(SubobjectScene& scene, ObjectHandle part, ObjectHandle link) noexcept {
    return scene.Fill(part, [&](EditableSubobject& value) noexcept {
        if (value.level != FilledLevel || value.link.Handle() != link ||
            value.weak.Handle() != link || value.payload.Size() != sizeof(FilledPayload)) {
            return false;
        }

        for (usize index = 0; index < value.payload.Size(); ++index) {
            if (value.payload[index] != FilledPayload[index]) {
                return false;
            }
        }

        return true;
    });
}

// part(EditableSubobjectWithPart)가 타입으로 선언한 객체다.
ObjectHandle DeclaredOf(SubobjectScene& scene, ObjectHandle part) noexcept {
    ObjectHandle declared{};
    (void)WithBorrow<EditableSubobjectWithPart>(scene.Registry(), part,
                                                [&](EditableSubobjectWithPart& value) noexcept {
                                                    declared = value.part.Handle();
                                                    return true;
                                                });
    return declared;
}

bool SetDeclaredLevel(SubobjectScene& scene, ObjectHandle declared, int32 level) noexcept {
    return WithBorrow<EditableSubobjectPart>(scene.Registry(), declared,
                                             [&](EditableSubobjectPart& value) noexcept {
                                                 value.level = level;
                                                 return true;
                                             });
}

bool HasDeclaredLevel(SubobjectScene& scene, ObjectHandle declared, int32 level) noexcept {
    return WithBorrow<EditableSubobjectPart>(
        scene.Registry(), declared,
        [&](EditableSubobjectPart& value) noexcept { return value.level == level; });
}

// 저장한 파일을 새 집합으로 읽어, 대표 에셋 아래 name이 선언으로 가진 객체의 level을 준다. 선언으로
// 생긴 객체가 없으면 -1이다.
int32 DeclaredLevelInFile(SubobjectScene& scene, StringView name) noexcept {
    EditorPackageSet reader(scene.env.allocator, SaveConfig(scene.env, scene.project, scene.hooks));
    if (!scene.project.Rebuild() || !reader.Initialize() || !reader.Open(FixedId(OwnerId))) {
        return -1;
    }

    ObjectRegistry& registry = reader.Registry();
    auto part = registry.FindChild(reader.Access(), RepresentativeOf(reader, OwnerId), name);
    if (!part) {
        return -1;
    }

    ObjectHandle declared{};
    (void)WithBorrow<EditableSubobjectWithPart>(registry, part.Value(),
                                                [&](EditableSubobjectWithPart& value) noexcept {
                                                    declared = value.part.Handle();
                                                    return true;
                                                });
    auto origin = registry.GetOrigin(reader.Access(), declared);
    int32 level = -1;
    if (origin && origin.Value() == ObjectOrigin::ClassSubobject) {
        (void)WithBorrow<EditableSubobjectPart>(registry, declared,
                                                [&](EditableSubobjectPart& value) noexcept {
                                                    level = value.level;
                                                    return true;
                                                });
    }

    return level;
}

} // namespace

// 만들기: 같은 편집의 목록 넣기와 함께 왕복한다. 선언 subobject도 함께 생긴다.
TEST(AssetSubobjectEdit_CreateUndoRedo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const usize before = scene.ObjectCount();
    const ObjectHandle part = scene.Add<EditableSubobjectWithPart>("Part");
    REQUIRE(!part.IsNull());
    CHECK(scene.History().UndoCount() == 1 && scene.Info().dirty &&
          !scene.Info(OtherOwnerId).dirty);
    const ObjectHandle declared = DeclaredOf(scene, part);
    CHECK(!declared.IsNull() && scene.ObjectCount() == before + 2);
    // 만든 뒤 바뀐 값도 undo가 찍어 redo가 되돌린다.
    REQUIRE(FillPart(scene, part, scene.Owner(OtherOwnerId)) &&
            SetDeclaredLevel(scene, declared, FilledLevel + 1));

    for (uint32 round = 0; round < 3; ++round) {
        auto undone = scene.History().Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0 && undone.Value().objects.failed == 0);
        CHECK(!scene.IsAlive(part) && !scene.IsAlive(declared));
        CHECK(scene.Child("Part").IsNull() && scene.ListSize() == 0);
        CHECK(!scene.Info().dirty);

        auto redone = scene.History().Redo();
        REQUIRE(redone);
        CHECK(redone.Value().structuralFailed == 0 && redone.Value().objects.failed == 0);
        CHECK(scene.IsAlive(part) && scene.Child("Part") == part && scene.InList(part));
        CHECK(DeclaredOf(scene, part) == declared && scene.IsAlive(declared));
        CHECK(IsFilled(scene, part, scene.Owner(OtherOwnerId)) &&
              HasDeclaredLevel(scene, declared, FilledLevel + 1));
        CHECK(scene.Info().dirty);
    }
}

// 지우기: 저장한 파일에 없고, undo하면 값이 모두 돌아와 다시 저장된다.
TEST(AssetSubobjectEdit_DeleteLeavesFileAndUndoRestores) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.Add("Part");
    REQUIRE(!part.IsNull() && FillPart(scene, part, scene.Owner(OtherOwnerId)));
    REQUIRE(scene.Save());
    CHECK(scene.InFile("Part"));

    REQUIRE(scene.Remove(part));
    CHECK(!scene.IsAlive(part) && scene.ListSize() == 0);
    REQUIRE(scene.Save());
    CHECK(!scene.InFile("Part"));

    for (uint32 round = 0; round < 3; ++round) {
        // 회수를 한 뒤와 하지 않은 때가 모두 된다.
        if (round == 1) {
            REQUIRE(scene.Registry().Collect(scene.Access()));
        }

        auto undone = scene.History().Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0 && undone.Value().nativeDataFailed == 0);
        CHECK(scene.IsAlive(part) && scene.Child("Part") == part && scene.InList(part));
        CHECK(IsFilled(scene, part, scene.Owner(OtherOwnerId)));
        REQUIRE(scene.Save());
        CHECK(scene.InFile("Part"));
        REQUIRE(scene.History().Redo());
        CHECK(!scene.IsAlive(part) && scene.ListSize() == 0);
        REQUIRE(scene.Save());
        CHECK(!scene.InFile("Part"));
    }
}

// 이 기능이 필요한 까닭이다: 목록에서 빼기만 하면 객체가 파일에 남는다.
TEST(AssetSubobjectEdit_UnlinkingAloneKeepsObjectInFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.Add("Part");
    REQUIRE(!part.IsNull());
    REQUIRE(scene.Transact("Unlink", [&](uint64 transaction) noexcept {
        return scene.RemoveFromList(part, transaction);
    }));
    REQUIRE(scene.Save());
    CHECK(scene.ListSize() == 0 && scene.InFile("Part"));
}

// 한 편집에서 만들고 고치고 지워도 undo와 redo가 앞 상태를 그대로 준다.
TEST(AssetSubobjectEdit_CreateAndDeleteInOneTransaction) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const usize before = scene.ObjectCount();
    ObjectHandle part{};
    REQUIRE(scene.Transact("Create And Delete", [&](uint64 transaction) noexcept {
        auto created = NewAssetSubobjectRecorded<EditableSubobject>(
            scene.History(), *scene.set, scene.Owner(), "Part", scene.Slot());
        part = created ? created.Value() : ObjectHandle{};
        const AssetSubobjectRemoval removed[] = {{part, scene.Slot()}};
        return created && scene.AddToList(part, transaction) &&
               scene.EditLevel(part, FilledLevel, transaction) &&
               scene.RemoveFromList(part, transaction) &&
               DestroyAssetSubobjectsRecorded(scene.History(), *scene.set, removed).IsOk();
    }));
    CHECK(scene.ObjectCount() == before);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = scene.History().Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0);
        CHECK(scene.ObjectCount() == before && !scene.IsAlive(part) && scene.ListSize() == 0);
        auto redone = scene.History().Redo();
        REQUIRE(redone);
        CHECK(redone.Value().structuralFailed == 0);
        CHECK(scene.ObjectCount() == before && !scene.IsAlive(part) && scene.ListSize() == 0);
    }
}

// 지운 이름으로 다시 만든 뒤 차례로 되돌린다.
TEST(AssetSubobjectEdit_ReusesDeletedName) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle first = scene.Add("Part");
    REQUIRE(!first.IsNull() && scene.Remove(first));
    const ObjectHandle second = scene.Add("Part");
    REQUIRE(!second.IsNull() && second != first);
    CHECK(scene.Child("Part") == second);
    REQUIRE(scene.History().Undo());
    CHECK(scene.Child("Part").IsNull());
    REQUIRE(scene.History().Undo());
    CHECK(scene.Child("Part") == first && scene.InList(first));
    REQUIRE(scene.History().Redo());
    REQUIRE(scene.History().Redo());
    CHECK(scene.Child("Part") == second && !scene.IsAlive(first));
}

// 고치고 지운 편집을 되돌리면 고치기 전 값이다. 값 기록이 지운 객체를 쥐면 되살릴 수 없다(Covers).
TEST(AssetSubobjectEdit_EditThenDeleteRestoresOldValue) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.Add("Part");
    REQUIRE(!part.IsNull());
    REQUIRE(scene.Transact("Edit", [&](uint64 transaction) noexcept {
        return scene.EditLevel(part, 1, transaction);
    }));
    REQUIRE(scene.Transact("Edit And Delete", [&](uint64 transaction) noexcept {
        const AssetSubobjectRemoval removed[] = {{part, scene.Slot()}};
        return scene.EditLevel(part, 2, transaction) && scene.RemoveFromList(part, transaction) &&
               DestroyAssetSubobjectsRecorded(scene.History(), *scene.set, removed).IsOk();
    }));
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = scene.History().Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0 && undone.Value().objects.failed == 0);
        CHECK(scene.IsAlive(part) && scene.LevelOf(part) == 1 && scene.InList(part));
        REQUIRE(scene.History().Redo());
        CHECK(!scene.IsAlive(part));
    }
}

// 증분 회수가 도는 가운데 되돌린다. 선언 subobject까지 버릴 객체가 둘이라, 하나씩 회수하면 회수
// 단계에서도 멈춘다(하나면 분류를 끝낸 걸음이 회수까지 마친다).
TEST(AssetSubobjectEdit_UndoDuringIncrementalCollection) {
    for (const GcPhase stopAt : {GcPhase::Marking, GcPhase::Sweeping, GcPhase::Reclaiming}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        SubobjectScene scene(env);
        REQUIRE(scene.Start());
        const ObjectHandle part = scene.Add<EditableSubobjectWithPart>("Part");
        REQUIRE(!part.IsNull() && scene.Remove(part));
        ObjectRegistry& registry = scene.Registry();
        REQUIRE(registry.BeginCollection(scene.Access()));
        while (registry.CollectionPhase() != stopAt &&
               registry.CollectionPhase() != GcPhase::Idle) {
            REQUIRE(registry.StepCollection(scene.Access(), GcBudget{1, 0}));
        }

        CHECK(registry.CollectionPhase() == stopAt);
        auto undone = scene.History().Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0);
        CHECK(scene.IsAlive(part) && scene.Child("Part") == part && scene.InList(part));
        // 뒤의 회수가 되살린 객체를 지우지 않는다.
        REQUIRE(registry.Collect(scene.Access()));
        CHECK(scene.IsAlive(part));
    }
}

// 객체를 빌리고 있으면 undo가 아무것도 바꾸지 않고 Busy다. 놓으면 같은 undo가 된다. RootRef로 쥔
// 객체는 회수되지 않으므로 그 항목만 실패한다.
TEST(AssetSubobjectEdit_HeldObjects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.Add("Part");
    REQUIRE(!part.IsNull() && scene.Remove(part));
    {
        auto borrowed = scene.Registry().Resolve<EditableOwnerAsset>(scene.Access(), scene.Owner());
        REQUIRE(borrowed);
        CHECK(ErrorOf(scene.History().Undo()) == ErrorCode::Busy);
        CHECK(!scene.IsAlive(part));
    }

    CHECK(scene.ListSize() == 0 && scene.History().UndoCount() == 2);
    REQUIRE(scene.History().Undo());
    CHECK(scene.IsAlive(part) && scene.InList(part));

    auto held = WeakObjectRef<EditableSubobject>(part).TryPin(scene.Registry(), scene.Access());
    REQUIRE(held);
    REQUIRE(scene.History().Redo());
    CHECK(!scene.IsAlive(part));
    const usize undos = scene.History().UndoCount();
    CHECK(!scene.History().Undo());
    CHECK(!scene.IsAlive(part) && scene.Child("Part").IsNull() && scene.ListSize() == 0);
    CHECK(scene.History().UndoCount() == undos);
    held.Value().Reset();
    REQUIRE(scene.History().Undo());
    CHECK(scene.IsAlive(part) && scene.InList(part));
}

// 되살리기가 한 번 실패해도 다음 적용에서 다시 맞는다: 만들고 지운 편집의 redo에서 만들기가 이름을
// 빼앗겨 실패하면 지우기는 할 일이 없다. 이름을 되찾은 뒤의 redo는 만들기와 지우기를 모두 한다.
TEST(AssetSubobjectEdit_FailedRestoreRecovers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle kept = scene.Add("Kept");
    REQUIRE(!kept.IsNull());
    ObjectHandle part{};
    REQUIRE(scene.Transact("Create And Delete", [&](uint64 transaction) noexcept {
        if (!scene.EditLevel(kept, FilledLevel, transaction)) {
            return false;
        }

        auto created = NewAssetSubobjectRecorded<EditableSubobject>(
            scene.History(), *scene.set, scene.Owner(), "Part", scene.Slot());
        part = created ? created.Value() : ObjectHandle{};
        const AssetSubobjectRemoval removed[] = {{part, scene.Slot()}};
        return created &&
               DestroyAssetSubobjectsRecorded(scene.History(), *scene.set, removed).IsOk();
    }));
    const usize before = scene.ObjectCount();
    REQUIRE(scene.History().Undo());
    const ObjectHandle taken =
        Make<EditableSubobject>(scene.Registry(), IdOf<EditableSubobject>(), scene.Owner(), "Part");
    REQUIRE(!taken.IsNull());
    auto partial = scene.History().Redo();
    REQUIRE(partial);
    CHECK(partial.Value().structuralFailed == 1 && !scene.IsAlive(part));
    CHECK(scene.LevelOf(kept) == FilledLevel && scene.Child("Part") == taken);

    REQUIRE(scene.Registry().Discard(scene.Access(), taken));
    auto undone = scene.History().Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralFailed == 0 && scene.LevelOf(kept) == 0);
    auto redone = scene.History().Redo();
    REQUIRE(redone);
    CHECK(redone.Value().structuralFailed == 0);
    CHECK(!scene.IsAlive(part) && scene.Child("Part").IsNull());
    CHECK(scene.ObjectCount() == before);
}

// 편집을 취소하면 만든 것은 없어지고 지운 것은 돌아온다.
TEST(AssetSubobjectEdit_Cancel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.Add("Part");
    REQUIRE(!part.IsNull() && scene.Save());
    const usize objects = scene.ObjectCount();
    const usize undos = scene.History().UndoCount();
    const auto begun = scene.commands.BeginTransaction(scene.Header(), "Canceled");
    REQUIRE(begun.IsSuccess());
    const AssetSubobjectRemoval removed[] = {{part, scene.Slot()}};
    REQUIRE(scene.EditLevel(part, FilledLevel, begun.transactionId));
    REQUIRE(scene.RemoveFromList(part, begun.transactionId));
    REQUIRE(DestroyAssetSubobjectsRecorded(scene.History(), *scene.set, removed));
    auto created = NewAssetSubobjectRecorded<EditableSubobject>(scene.History(), *scene.set,
                                                                scene.Owner(), "New", scene.Slot());
    REQUIRE(created && scene.AddToList(created.Value(), begun.transactionId));
    REQUIRE(scene.commands.CancelTransaction(scene.Header(begun.transactionId)).IsSuccess());
    CHECK(scene.IsAlive(part) && scene.InList(part) && scene.LevelOf(part) == 0);
    CHECK(!scene.IsAlive(created.Value()) && scene.Child("New").IsNull());
    CHECK(scene.ListSize() == 1 && scene.ObjectCount() == objects);
    CHECK(scene.History().UndoCount() == undos && !scene.Info().dirty);
}

// 지운 객체만 가리키던 다른 패키지의 객체는 회수가 돌아도 산다. undo 뒤 같은 객체를 가리킨다.
TEST(AssetSubobjectEdit_KeepsObjectsReferencedOnlyByDeleted) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.Add("Part");
    ObjectHandle nowhere{};
    ObjectHandle outside{};
    {
        auto package =
            NewPackage(scene.Registry(), scene.Access(), FixedId(NowhereId), PackageKind::Editor);
        REQUIRE(package);
        nowhere = package.Value().Handle();
        outside = Make<EditableOwnerAsset>(scene.Registry(), IdOf<EditableOwnerAsset>(),
                                           package.Value().Handle(), "");
        REQUIRE(!part.IsNull() && !outside.IsNull());
        REQUIRE(scene.Fill(part, [&](EditableSubobject& value) noexcept {
            return scene.Registry().SetReference(scene.Access(), part, value.link, outside).IsOk();
        }));
    }

    REQUIRE(scene.Registry().Collect(scene.Access()));
    REQUIRE(scene.IsAlive(outside));
    REQUIRE(scene.Remove(part));
    REQUIRE(scene.Registry().Collect(scene.Access()));
    CHECK(!scene.IsAlive(part) && scene.IsAlive(outside));
    REQUIRE(scene.History().Undo());
    CHECK(scene.Fill(
        part, [&](EditableSubobject& value) noexcept { return value.link.Handle() == outside; }));
    // 기록이 사라지면 붙잡지 않는다: 버린 패키지의 객체가 회수까지 된다. 패키지에 든 객체는
    // 버려야만 죽으므로 회수 전에 버린다.
    REQUIRE(scene.History().Redo());
    REQUIRE(scene.History().Reset());
    REQUIRE(scene.Registry().Discard(scene.Access(), nowhere));
    REQUIRE(scene.Registry().Collect(scene.Access()));
    CHECK(ErrorOf(scene.Registry().InspectLifecycle(scene.Access(), outside)) ==
          ErrorCode::StaleHandle);
}

// 없어진 에셋을 가리키던 객체를 지우면 저장이 막히지 않는다. undo 뒤에는 원래 대상으로 다시 묻는다.
TEST(AssetSubobjectEdit_DeletedPartWithLostReference) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    ObjectHandle part = scene.Add("Part");
    REQUIRE(!part.IsNull() && FillPart(scene, part, scene.Owner(OtherOwnerId)) && scene.Save());
    REQUIRE(scene.set->Close(FixedId(OwnerId)) && scene.set->Close(FixedId(OtherOwnerId)));
    scene.project.files.Remove("Other.rasset");
    REQUIRE(scene.project.Rebuild() && scene.set->Open(FixedId(OwnerId)));
    auto opened = scene.editing->OpenDocument(FixedId(OwnerId));
    REQUIRE(opened);
    scene.document = opened.Value();
    part = scene.Child("Part");
    REQUIRE(!part.IsNull());
    CHECK(!scene.Save());

    REQUIRE(scene.Remove(part));
    REQUIRE(scene.Save());
    CHECK(!scene.InFile("Part"));
    REQUIRE(scene.History().Undo());
    CHECK(scene.IsAlive(part));
    CHECK(!scene.Save());
    const PackageUnresolvedImport* lost = scene.set->FirstUnresolved(scene.Info());
    REQUIRE(lost != nullptr);
    CHECK(lost->target == FixedId(OtherOwnerId));
}

// 서로 가리키는 형제는 함께 지울 수 없다. 참조를 같은 편집에서 먼저 비우면 되고 undo가 모두
// 되돌린다.
TEST(AssetSubobjectEdit_SiblingReferences) {
    for (const uint32 links : {1u, 2u, 3u}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        SubobjectScene scene(env);
        REQUIRE(scene.Start());
        const ObjectHandle first = scene.Add("First");
        const ObjectHandle second = scene.Add("Second");
        const ObjectHandle toSecond = (links & 1) != 0 ? second : ObjectHandle{};
        const ObjectHandle toFirst = (links & 2) != 0 ? first : ObjectHandle{};
        REQUIRE(scene.SetSibling(first, toSecond) && scene.SetSibling(second, toFirst));
        const AssetSubobjectRemoval removed[] = {{first, scene.Slot()}, {second, scene.Slot()}};
        ErrorCode refused = ErrorCode::None;
        const usize undos = scene.History().UndoCount();
        REQUIRE(scene.Transact("Refused", [&](uint64 transaction) noexcept {
            const bool unlinked = scene.RemoveFromList(first, transaction) &&
                                  scene.RemoveFromList(second, transaction);
            refused = ErrorOf(DestroyAssetSubobjectsRecorded(scene.History(), *scene.set, removed));
            return unlinked;
        }));
        CHECK(refused == ErrorCode::Unsupported);
        CHECK(scene.IsAlive(first) && scene.IsAlive(second));
        REQUIRE(scene.History().Undo());
        REQUIRE(scene.History().UndoCount() == undos);

        REQUIRE(scene.Transact("Remove Both", [&](uint64 transaction) noexcept {
            return scene.RemoveFromList(first, transaction) &&
                   scene.RemoveFromList(second, transaction) &&
                   scene.EditSibling(first, ObjectHandle{}, transaction) &&
                   scene.EditSibling(second, ObjectHandle{}, transaction) &&
                   DestroyAssetSubobjectsRecorded(scene.History(), *scene.set, removed).IsOk();
        }));
        CHECK(!scene.IsAlive(first) && !scene.IsAlive(second));
        auto undone = scene.History().Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0 && undone.Value().objects.failed == 0);
        CHECK(scene.IndexInList(first) == 0 && scene.IndexInList(second) == 1);
        CHECK(scene.Fill(first, [&](EditableSubobject& value) noexcept {
            return value.sibling.Handle() == toSecond;
        }));
        CHECK(scene.Fill(second, [&](EditableSubobject& value) noexcept {
            return value.sibling.Handle() == toFirst;
        }));
    }
}

// 두 패키지의 객체를 함께 지우면 둘 다 dirty이고 두 문서의 revision이 오른다. 한쪽만 고치면 그쪽만
// 그렇다.
TEST(AssetSubobjectEdit_TouchesOnlyEditedPackages) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const uint64 otherStart = scene.otherDocument->Revision();
    const uint64 start = scene.document->Revision();
    const ObjectHandle part = scene.Add("Part");
    REQUIRE(!part.IsNull());
    CHECK(scene.document->Revision() > start && scene.otherDocument->Revision() == otherStart);
    CHECK(scene.Info().dirty && !scene.Info(OtherOwnerId).dirty);
    const ObjectHandle other = scene.Add("Part", OtherOwnerId);
    REQUIRE(!other.IsNull() && scene.Save() && scene.Save(OtherOwnerId));
    CHECK(!scene.Info().dirty && !scene.Info(OtherOwnerId).dirty);

    uint64 revision = scene.document->Revision();
    uint64 otherRevision = scene.otherDocument->Revision();
    const auto bothRose = [&]() noexcept {
        const bool rose = scene.document->Revision() > revision &&
                          scene.otherDocument->Revision() > otherRevision;
        revision = scene.document->Revision();
        otherRevision = scene.otherDocument->Revision();
        return rose;
    };
    REQUIRE(scene.Transact("Remove Both", [&](uint64 transaction) noexcept {
        const AssetSubobjectRemoval removed[] = {{part, scene.Slot()},
                                                 {other, scene.Slot(OtherOwnerId)}};
        return scene.RemoveFromList(part, transaction) &&
               scene.RemoveFromList(other, transaction, OtherOwnerId) &&
               DestroyAssetSubobjectsRecorded(scene.History(), *scene.set, removed).IsOk();
    }));
    CHECK(scene.Info().dirty && scene.Info(OtherOwnerId).dirty && bothRose());
    REQUIRE(scene.History().Undo());
    CHECK(bothRose());
    CHECK(scene.InList(part) && scene.InList(other, OtherOwnerId));
    CHECK(!scene.Info().dirty && !scene.Info(OtherOwnerId).dirty);
}

// 만들기의 거부다. 모두 객체 수, 기록, dirty가 그대로다.
TEST(AssetSubobjectEdit_CreateRefusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.Add("Part");
    REQUIRE(!part.IsNull() && scene.Save());
    ObjectRegistry& registry = scene.Registry();
    const ObjectHandle scratch =
        Make<TestScratch>(registry, IdOf<TestScratch>(), scene.Owner(), "Scratch");
    auto loose = NewPackage(registry, scene.Access(), FixedId(NowhereId), PackageKind::Editor);
    auto levelPath = ParseLogicalPath(env.allocator, "/Game/Level");
    REQUIRE(
        !scratch.IsNull() && loose && levelPath &&
        scene.set->Create(levelPath.Value(), IdOf<LevelAsset>(), FixedId(AssetSubobjectLevelId)));
    const ObjectHandle looseAsset =
        Make<EditableOwnerAsset>(registry, IdOf<EditableOwnerAsset>(), loose.Value().Handle(), "");
    REQUIRE(!looseAsset.IsNull());
    const TypeId type = IdOf<EditableSubobject>();
    const AssetSubobjectSlot slot = scene.Slot();
    const auto create = [&](ObjectHandle outer, TypeId made, StringView name,
                            const AssetSubobjectSlot& at) noexcept {
        return ErrorOf(
            NewAssetSubobjectRecorded(scene.History(), *scene.set, outer, made, name, at));
    };

    // 열린 Transaction이 없다.
    CHECK(create(scene.Owner(), type, "New", slot) == ErrorCode::NotFound);

    struct Refusal {
        ObjectHandle outer;
        TypeId type;
        StringView name;
        AssetSubobjectSlot slot;
        ErrorCode error;
    };

    const Guid parts = slot.field;
    const ObjectHandle level = scene.Owner(AssetSubobjectLevelId);
    const Refusal refusals[] = {
        {ObjectHandle{}, type, "New", slot, ErrorCode::StaleHandle},
        {looseAsset, type, "New", {looseAsset, parts}, ErrorCode::NotFound},
        {scene.Info().package, type, "New", slot, ErrorCode::InvalidArgument},
        {scratch, type, "New", slot, ErrorCode::Unsupported},
        {scene.Owner(), type, "New", {scene.Owner(), Guid{1, 2}}, ErrorCode::InvalidArgument},
        {scene.Owner(), type, "New", {ObjectHandle{}, parts}, ErrorCode::InvalidArgument},
        {scene.Owner(), type, "New", scene.Slot(OtherOwnerId), ErrorCode::InvalidArgument},
        {level,
         type,
         "New",
         {level, GeneratedType<LevelAsset>::Schema().fields[0].id},
         ErrorCode::Unsupported},
        {scene.Owner(), TypeId{Guid{1, 2}}, "New", slot, ErrorCode::NotFound},
        {scene.Owner(), IdOf<EditableOwnerAsset>(), "New", slot, ErrorCode::Unsupported},
        {scene.Owner(), IdOf<Actor>(), "New", slot, ErrorCode::Unsupported},
        {scene.Owner(), IdOf<TestScratch>(), "New", slot, ErrorCode::Unsupported},
        {scene.Owner(), type, "", slot, ErrorCode::InvalidArgument},
        {scene.Owner(), type, "Part", slot, ErrorCode::AlreadyExists},
        {scene.Owner(), type, "part", slot, ErrorCode::AlreadyExists},
    };
    const usize objects = scene.ObjectCount();
    const usize undos = scene.History().UndoCount();
    for (const Refusal& row : refusals) {
        TransactionScope scope(scene.History(), "Refused");
        CHECK(create(row.outer, row.type, row.name, row.slot) == row.error);
    }

    // 다른 Registry의 집합이다.
    {
        EditorPackageSet other(env.allocator, SaveConfig(env, scene.project, scene.hooks));
        REQUIRE(other.Initialize());
        TransactionScope scope(scene.History(), "Refused");
        CHECK(ErrorOf(NewAssetSubobjectRecorded(scene.History(), other, scene.Owner(), type, "New",
                                                slot)) == ErrorCode::InvalidArgument);
    }

    REQUIRE(scene.set->MarkWriteProtected(FixedId(OtherOwnerId)));
    {
        TransactionScope scope(scene.History(), "Refused");
        CHECK(create(scene.Owner(OtherOwnerId), type, "New", scene.Slot(OtherOwnerId)) ==
              ErrorCode::PermissionDenied);
    }

    CHECK(scene.ObjectCount() == objects && scene.History().UndoCount() == undos);
    CHECK(!scene.Info().dirty && !scene.Info(OtherOwnerId).dirty);
}

// 지우기의 거부다. 모두 객체 수, 기록, dirty가 그대로다.
TEST(AssetSubobjectEdit_DeleteRefusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle listed = scene.Add("Listed");
    ObjectRegistry& registry = scene.Registry();
    // 목록에 없는 객체와 그 안의 객체다.
    const ObjectHandle loose =
        Make<EditableSubobject>(registry, IdOf<EditableSubobject>(), scene.Owner(), "Loose");
    const ObjectHandle inner =
        Make<EditableSubobject>(registry, IdOf<EditableSubobject>(), loose, "Inner");
    // 저장되지 않는 객체, 열지 않은 패키지, 레벨, 쓰기 보호된 패키지 안의 객체다.
    const auto makeIn = [&](ObjectHandle outer) noexcept {
        return Make<EditableSubobject>(registry, IdOf<EditableSubobject>(), outer, "Refused");
    };
    const ObjectHandle scratch =
        Make<TestScratch>(registry, IdOf<TestScratch>(), scene.Owner(), "Scratch");
    auto closed = NewPackage(registry, scene.Access(), FixedId(NowhereId), PackageKind::Editor);
    auto levelPath = ParseLogicalPath(env.allocator, "/Game/Level");
    REQUIRE(
        !scratch.IsNull() && closed && levelPath &&
        scene.set->Create(levelPath.Value(), IdOf<LevelAsset>(), FixedId(AssetSubobjectLevelId)));
    const ObjectHandle closedAsset =
        Make<EditableOwnerAsset>(registry, IdOf<EditableOwnerAsset>(), closed.Value().Handle(), "");
    const ObjectHandle level = scene.Owner(AssetSubobjectLevelId);
    const ObjectHandle inScratch = makeIn(scratch);
    const ObjectHandle inClosed = makeIn(closedAsset);
    const ObjectHandle inLevel = makeIn(level);
    const ObjectHandle inProtected = makeIn(scene.Owner(OtherOwnerId));
    REQUIRE(!inScratch.IsNull() && !inClosed.IsNull() && !inLevel.IsNull() &&
            !inProtected.IsNull());
    REQUIRE(scene.set->MarkWriteProtected(FixedId(OtherOwnerId)));
    REQUIRE(!listed.IsNull() && !loose.IsNull() && !inner.IsNull() && scene.Save());
    const AssetSubobjectSlot slot = scene.Slot();
    const auto destroy = [&](std::initializer_list<AssetSubobjectRemoval> objects) noexcept {
        return ErrorOf(DestroyAssetSubobjectsRecorded(
            scene.History(), *scene.set,
            Span<const AssetSubobjectRemoval>(objects.begin(), objects.size())));
    };
    const usize objects = scene.ObjectCount();
    const usize undos = scene.History().UndoCount();
    CHECK(destroy({{loose, slot}}) == ErrorCode::NotFound);
    {
        TransactionScope scope(scene.History(), "Refused");
        CHECK(destroy({}) == ErrorCode::InvalidArgument);
        CHECK(destroy({{ObjectHandle{}, slot}}) == ErrorCode::StaleHandle);
        CHECK(destroy({{loose, slot}, {loose, slot}}) == ErrorCode::InvalidArgument);
        CHECK(destroy({{inner, slot}, {loose, slot}}) == ErrorCode::InvalidArgument);
        CHECK(destroy({{loose, {scene.Owner(), Guid{1, 2}}}}) == ErrorCode::InvalidArgument);
        CHECK(destroy({{scene.Owner(), slot}}) == ErrorCode::Unsupported);
        CHECK(destroy({{scene.Info().package, slot}}) == ErrorCode::Unsupported);
        CHECK(destroy({{inScratch, slot}}) == ErrorCode::Unsupported);
        CHECK(destroy({{inClosed, {closedAsset, slot.field}}}) == ErrorCode::NotFound);
        CHECK(destroy({{inLevel, {level, GeneratedType<LevelAsset>::Schema().fields[0].id}}}) ==
              ErrorCode::Unsupported);
        CHECK(destroy({{inProtected, scene.Slot(OtherOwnerId)}}) == ErrorCode::PermissionDenied);
        // 목록이 아직 가리킨다.
        CHECK(destroy({{listed, slot}}) == ErrorCode::Unsupported);
        CHECK(destroy({{loose, slot}, {listed, slot}}) == ErrorCode::Unsupported);
        auto borrowed = registry.Resolve<EditableOwnerAsset>(scene.Access(), scene.Owner());
        REQUIRE(borrowed);
        CHECK(destroy({{loose, slot}}) == ErrorCode::Busy);
    }

    // 스냅샷을 찍지 못하면 아무것도 지우지 않는다.
    REQUIRE(scene.Fill(inner, [](EditableSubobject& value) noexcept {
        value.failsWrite = true;
        return true;
    }));
    {
        TransactionScope scope(scene.History(), "Refused");
        CHECK(destroy({{loose, slot}}) == ErrorCode::IoError);
    }

    CHECK(scene.ObjectCount() == objects && scene.History().UndoCount() == undos);
    CHECK(scene.IsAlive(loose) && scene.Child("Loose") == loose && !scene.Info().dirty);
    // 약한 참조는 막지 않는다.
    REQUIRE(scene.Fill(inner, [](EditableSubobject& value) noexcept {
        value.failsWrite = false;
        return true;
    }));
    REQUIRE(scene.Fill(listed, [&](EditableSubobject& value) noexcept {
        value.weak = WeakObjectRef<Object>(loose);
        return true;
    }));
    {
        TransactionScope scope(scene.History(), "Delete");
        CHECK(destroy({{loose, slot}}) == ErrorCode::None);
    }

    CHECK(!scene.IsAlive(loose) && !scene.IsAlive(inner));
    REQUIRE(scene.History().Undo());
    CHECK(scene.IsAlive(loose) && scene.IsAlive(inner));
}

// 타입이 선언한 객체는 따로 지울 수 없고, 가진 객체를 지우면 함께 없어졌다가 같은 handle로
// 돌아온다.
TEST(AssetSubobjectEdit_DeclaredObjectsFollowTheirOwner) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.Add<EditableSubobjectWithPart>("Part");
    REQUIRE(!part.IsNull());
    const ObjectHandle declared = DeclaredOf(scene, part);
    REQUIRE(!declared.IsNull() && SetDeclaredLevel(scene, declared, FilledLevel));
    const usize objects = scene.ObjectCount();
    const usize undos = scene.History().UndoCount();
    {
        TransactionScope scope(scene.History(), "Refused");
        const AssetSubobjectRemoval removed[] = {{declared, scene.Slot()}};
        CHECK(ErrorOf(DestroyAssetSubobjectsRecorded(scene.History(), *scene.set, removed)) ==
              ErrorCode::Unsupported);
    }

    CHECK(scene.ObjectCount() == objects && scene.History().UndoCount() == undos);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(scene.Remove(part));
        CHECK(!scene.IsAlive(part) && !scene.IsAlive(declared));
        auto undone = scene.History().Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0);
        CHECK(scene.IsAlive(part) && DeclaredOf(scene, part) == declared);
        CHECK(HasDeclaredLevel(scene, declared, FilledLevel));
    }
}

// 타입이 선언한 객체를 가진 하위 객체도 저장된다. 값까지 파일에 있고, 만들기를 되돌리고 다시 하는
// 것이 저장에 그대로 나타난다.
TEST(AssetSubobjectEdit_SavesDeclaredObjects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.Add<EditableSubobjectWithPart>("Part");
    REQUIRE(!part.IsNull());
    const ObjectHandle declared = DeclaredOf(scene, part);
    REQUIRE(!declared.IsNull() && SetDeclaredLevel(scene, declared, FilledLevel));
    REQUIRE(scene.Save());
    CHECK(!scene.Info().dirty);
    CHECK(DeclaredLevelInFile(scene, "Part") == FilledLevel);

    REQUIRE(scene.History().Undo());
    REQUIRE(scene.Save());
    CHECK(!scene.InFile("Part"));

    REQUIRE(scene.History().Redo());
    CHECK(scene.IsAlive(part) && DeclaredOf(scene, part) == declared);
    REQUIRE(scene.Save());
    CHECK(DeclaredLevelInFile(scene, "Part") == FilledLevel);
}

// 만들기와 지우기의 할당을 하나씩 실패시킨다. 실패하면 앞 상태 그대로다.
TEST(AssetSubobjectEdit_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TaggedFailAllocator memory(env.allocator);
    SubobjectScene scene(env, &memory);
    REQUIRE(scene.Start());
    const ObjectHandle loose = Make<EditableSubobject>(scene.Registry(), IdOf<EditableSubobject>(),
                                                       scene.Owner(), "Loose");
    // 서로 상관없는 둘과, 하나가 다른 하나를 가리키는 둘이다.
    const auto make = [&](StringView name) noexcept {
        return Make<EditableSubobject>(scene.Registry(), IdOf<EditableSubobject>(), scene.Owner(),
                                       name);
    };
    const ObjectHandle first = make("First");
    const ObjectHandle second = make("Second");
    const ObjectHandle from = make("From");
    const ObjectHandle to = make("To");
    REQUIRE(!first.IsNull() && !second.IsNull() && !from.IsNull() && scene.SetSibling(from, to));
    REQUIRE(!loose.IsNull() && scene.Save());
    const AssetSubobjectSlot slot = scene.Slot();
    const auto destroyPair = [&](ObjectHandle left, ObjectHandle right) noexcept {
        const AssetSubobjectRemoval removed[] = {{left, slot}, {right, slot}};
        return ErrorOf(DestroyAssetSubobjectsRecorded(scene.History(), *scene.set, removed));
    };
    const auto create = [&]() noexcept {
        return ErrorOf(NewAssetSubobjectRecorded<EditableSubobjectWithPart>(
            scene.History(), *scene.set, scene.Owner(), "New", slot));
    };
    const auto destroy = [&]() noexcept {
        const AssetSubobjectRemoval removed[] = {{loose, slot}};
        return ErrorOf(DestroyAssetSubobjectsRecorded(scene.History(), *scene.set, removed));
    };
    // whole은 할당이 모두 될 때의 결과다.
    const auto sweep = [&](ErrorCode whole, auto&& edit) noexcept {
        const usize objects = scene.ObjectCount();
        for (uint64 attempt = 1; attempt < MaxFailedAttempts; ++attempt) {
            const usize undos = scene.History().UndoCount();
            ErrorCode error = ErrorCode::None;
            bool failed = false;
            {
                TransactionScope scope(scene.History(), "Edit");
                memory.FailOnAttempt(attempt);
                error = edit();
                failed = memory.Failed();
                memory.DisableFailure();
            }

            CHECK(error == whole || (failed && error == ErrorCode::OutOfMemory));
            if (error == ErrorCode::None) {
                // 삼킨 실패(GC 표의 자리 등)여도 편집은 온전하다.
                REQUIRE(scene.History().UndoCount() == undos + 1);
                auto undone = scene.History().Undo();
                REQUIRE(undone);
                CHECK(undone.Value().structuralFailed == 0);
            } else {
                CHECK(scene.History().UndoCount() == undos);
            }

            CHECK(scene.ObjectCount() == objects && scene.IsAlive(loose));
            CHECK(scene.IsAlive(first) && scene.IsAlive(second));
            CHECK(scene.IsAlive(from) && scene.IsAlive(to));
            CHECK(scene.Child("Loose") == loose && scene.Child("New").IsNull());
            if (!failed) {
                return;
            }
        }

        CHECK(false);
    };
    sweep(ErrorCode::None, create);
    sweep(ErrorCode::None, destroy);
    sweep(ErrorCode::None, [&]() noexcept { return destroyPair(first, second); });
    // 가리키는 둘은 할당이 실패해도 지워지지 않는다.
    sweep(ErrorCode::Unsupported, [&]() noexcept { return destroyPair(from, to); });
}

} // namespace asset_subobject_edit_tests_file

#endif
