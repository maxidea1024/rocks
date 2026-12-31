#pragma once

#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetTestFixtures/SubobjectAssets.generated.h>
#include <AssetTestFixtures/SubobjectAssets.h>
#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/AssetSubobjectEdits.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 에셋 안 객체의 기록 생성·삭제 시험의 공용 장면이다(Docs/Design/RocksStrata/
// 63-AssetSubobjects.ko.md 63.5절). 편집은 화면과 같은 길(명령의 Transaction 안에서 목록 편집과
// 구조 기록)로 한다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::asset_subobject_test {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using asset_fixture::EditableOwnerAsset;
using asset_fixture::EditableSubobject;
using asset_fixture::EditableSubobjectPart;
using asset_fixture::EditableSubobjectWithPart;
using editor::AssetSubobjectRemoval;
using editor::AssetSubobjectSlot;

inline constexpr uint64 OwnerId = 2960;
inline constexpr uint64 OtherOwnerId = 2961;

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// T의 필드 id다(없으면 영 id).
template <class T>
Guid FieldIdOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// 저장한 EditableOwnerAsset 패키지 둘을 연 집합과 그 편집 기반이다.
struct SubobjectScene {
    // memory는 집합과 편집 기반의 allocator다(할당 실패 시험이 바꿔 준다).
    explicit SubobjectScene(AssetEnv& env, Allocator* memory = nullptr) noexcept
        : env(env), allocator(memory != nullptr ? *memory : env.allocator), root("asset-subobject"),
          project(env.allocator, root.Root()), hooks(env.allocator, env.types),
          documents(env.allocator), commands(env.allocator, documents), preSave(env.allocator) {
    }

    bool Start() noexcept {
        if (!project.ready || !project.files.Ready() || !project.Rebuild() || !root.made ||
            !RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules)) {
            return false;
        }

        auto made = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator,
                                                         SaveConfig(env, project, hooks));
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(made.Value());
        if (!CreateOwner("/Game/Owner", OwnerId) || !CreateOwner("/Game/Other", OtherOwnerId)) {
            return false;
        }

        auto editingMade = UniquePtr<editor::AssetEditing>::TryMake(
            allocator, allocator, *set, documents, editor::TransactionLimits{}, &preSave);
        if (!editingMade || !editingMade.Value()->Start()) {
            return false;
        }

        editing = Move(editingMade.Value());
        auto opened = editing->OpenDocument(FixedId(OwnerId));
        auto other = editing->OpenDocument(FixedId(OtherOwnerId));
        if (!opened || !other) {
            return false;
        }

        document = opened.Value();
        otherDocument = other.Value();
        return true;
    }

    bool CreateOwner(StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(env.allocator, text);
        return path && set->Create(path.Value(), IdOf<EditableOwnerAsset>(), FixedId(id)) &&
               set->Save(FixedId(id), lock, EditorSaveOptions{});
    }

    editor::TransactionHistory& History() noexcept {
        return editing->History();
    }

    ObjectRegistry& Registry() noexcept {
        return set->Registry();
    }

    ObjectAccessContext Access() const noexcept {
        return set->Access();
    }

    const EditorPackageInfo& Info(uint64 id = OwnerId) noexcept {
        return *set->Find(FixedId(id));
    }

    ObjectHandle Owner(uint64 id = OwnerId) noexcept {
        return RepresentativeOf(*set, id);
    }

    AssetSubobjectSlot Slot(uint64 id = OwnerId) noexcept {
        return {Owner(id), FieldIdOf<EditableOwnerAsset>("parts")};
    }

    ObjectHandle Child(StringView name, uint64 id = OwnerId) noexcept {
        auto found = Registry().FindChild(Access(), Owner(id), name);
        return found ? found.Value() : ObjectHandle{};
    }

    bool IsAlive(ObjectHandle object) noexcept {
        auto state = Registry().InspectLifecycle(Access(), object);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    // 목록에서 object의 자리다(없으면 목록의 크기).
    usize IndexInList(ObjectHandle object, uint64 id = OwnerId) noexcept {
        usize found = 0;
        (void)WithBorrow<EditableOwnerAsset>(
            Registry(), Owner(id), [&](EditableOwnerAsset& value) noexcept {
                while (found < value.parts.Size() && value.parts[found] != object) {
                    ++found;
                }

                return true;
            });
        return found;
    }

    usize ListSize(uint64 id = OwnerId) noexcept {
        usize size = 0;
        (void)WithBorrow<EditableOwnerAsset>(Registry(), Owner(id),
                                             [&](EditableOwnerAsset& value) noexcept {
                                                 size = value.parts.Size();
                                                 return true;
                                             });
        return size;
    }

    bool InList(ObjectHandle object, uint64 id = OwnerId) noexcept {
        return IndexInList(object, id) < ListSize(id);
    }

    usize ObjectCount() noexcept {
        Array<ObjectHandle> objects(env.allocator);
        return Registry().CollectObjects(Access(), objects) ? objects.Size() : 0;
    }

    editor::CommandHeader Header(uint64 transaction = 0, uint64 id = OwnerId) noexcept {
        editor::CommandHeader header;
        header.requestId = ++requests;
        header.document = (id == OwnerId ? document : otherDocument)->Id();
        header.expectedRevision = editor::AnyRevision;
        header.transactionId = transaction;
        return header;
    }

    // 명령의 Transaction 안에서 body(번호)를 부르고 닫는다. body가 거짓이어도 닫는다.
    template <class Fn>
    bool Transact(StringView title, Fn&& body) noexcept {
        const auto begun = commands.BeginTransaction(Header(), title);
        if (!begun.IsSuccess()) {
            return false;
        }

        const bool done = body(begun.transactionId);
        return commands.EndTransaction(Header(begun.transactionId)).IsSuccess() && done;
    }

    // 목록 끝에 object를 넣는 값 편집이다.
    bool AddToList(ObjectHandle object, uint64 transaction, uint64 id = OwnerId) noexcept {
        return EditList(transaction, id,
                        [&](EditableOwnerAsset& value, ObjectHandle owner) noexcept {
                            return Registry().AddReference(Access(), owner, value.parts, object);
                        });
    }

    // 목록에서 object를 빼는 값 편집이다.
    bool RemoveFromList(ObjectHandle object, uint64 transaction, uint64 id = OwnerId) noexcept {
        return EditList(transaction, id,
                        [&](EditableOwnerAsset& value, ObjectHandle owner) noexcept {
                            return Registry().RemoveReferenceAt(Access(), owner, value.parts,
                                                                IndexInList(object, id));
                        });
    }

    template <class Fn>
    bool EditList(uint64 transaction, uint64 id, Fn&& edit) noexcept {
        const ObjectHandle targets[] = {Owner(id)};
        const Guid fields[] = {FieldIdOf<EditableOwnerAsset>("parts")};
        return commands
            .EditFields(Header(transaction, id), targets, fields,
                        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
                            [&](ObjectHandle object, uint32) noexcept -> Result<bool> {
                                Result<void> done = Result<void>::Failure(ErrorCode::NotFound);
                                (void)WithBorrow<EditableOwnerAsset>(
                                    Registry(), object, [&](EditableOwnerAsset& value) noexcept {
                                        done = edit(value, object);
                                        return true;
                                    });
                                return done ? Result<bool>::Success(true)
                                            : Result<bool>::Failure(done.Error());
                            }))
            .IsSuccess();
    }

    // object의 최상위 참조 필드 하나를 바꾸는 값 편집이다.
    bool EditSibling(ObjectHandle object, ObjectHandle target, uint64 transaction) noexcept {
        const ObjectHandle targets[] = {object};
        const Guid fields[] = {FieldIdOf<EditableSubobject>("sibling")};
        return commands
            .EditFields(Header(transaction), targets, fields,
                        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
                            [&](ObjectHandle at, uint32) noexcept -> Result<bool> {
                                return SetSibling(at, target)
                                           ? Result<bool>::Success(true)
                                           : Result<bool>::Failure(ErrorCode::InvalidArgument);
                            }))
            .IsSuccess();
    }

    bool EditLevel(ObjectHandle object, int32 level, uint64 transaction) noexcept {
        const ObjectHandle targets[] = {object};
        const Guid fields[] = {FieldIdOf<EditableSubobject>("level")};
        return commands
            .EditFields(Header(transaction), targets, fields,
                        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
                            [&](ObjectHandle at, uint32) noexcept -> Result<bool> {
                                return Fill(at,
                                            [&](EditableSubobject& value) noexcept {
                                                value.level = level;
                                                return true;
                                            })
                                           ? Result<bool>::Success(true)
                                           : Result<bool>::Failure(ErrorCode::InvalidArgument);
                            }))
            .IsSuccess();
    }

    // 기록 없이 object를 고친다(준비).
    template <class Fn>
    bool Fill(ObjectHandle object, Fn&& fill) noexcept {
        return WithBorrow<EditableSubobject>(Registry(), object, Forward<Fn>(fill));
    }

    bool SetSibling(ObjectHandle object, ObjectHandle target) noexcept {
        return Fill(object, [&](EditableSubobject& value) noexcept {
            return Registry().SetReference(Access(), object, value.sibling, target).IsOk();
        });
    }

    int32 LevelOf(ObjectHandle object) noexcept {
        int32 level = -1;
        (void)Fill(object, [&](EditableSubobject& value) noexcept {
            level = value.level;
            return true;
        });
        return level;
    }

    // 만들어 목록에 넣는 편집 하나다.
    template <class T = EditableSubobject>
    ObjectHandle Add(StringView name, uint64 id = OwnerId) noexcept {
        ObjectHandle made{};
        const bool done = Transact("Add Part", [&](uint64 transaction) noexcept {
            auto created =
                editor::NewAssetSubobjectRecorded<T>(History(), *set, Owner(id), name, Slot(id));
            made = created ? created.Value() : ObjectHandle{};
            return !made.IsNull() && AddToList(made, transaction, id);
        });
        return done ? made : ObjectHandle{};
    }

    // 목록에서 빼고 지우는 편집 하나다.
    bool Remove(ObjectHandle object, uint64 id = OwnerId) noexcept {
        return Transact("Remove Part", [&](uint64 transaction) noexcept {
            const AssetSubobjectRemoval removed[] = {{object, Slot(id)}};
            return RemoveFromList(object, transaction, id) &&
                   editor::DestroyAssetSubobjectsRecorded(History(), *set, removed).IsOk();
        });
    }

    Result<void> Save(uint64 id = OwnerId) noexcept {
        return editing->Save(FixedId(id), lock);
    }

    // 저장한 파일을 새 집합으로 읽어 대표 에셋 아래 name이 있는지 본다.
    bool InFile(StringView name, uint64 id = OwnerId) noexcept {
        EditorPackageSet reader(env.allocator, SaveConfig(env, project, hooks));
        const bool opened = project.Rebuild() && reader.Initialize() && reader.Open(FixedId(id));
        CHECK(opened);
        return opened &&
               reader.Registry().FindChild(reader.Access(), RepresentativeOf(reader, id), name);
    }

    AssetEnv& env;
    Allocator& allocator;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    editor::EditDocuments documents;
    editor::EditCommands commands;
    editor::AssetPreSaveHooks preSave;
    // 집합보다 먼저 부순다(멤버 역순).
    UniquePtr<editor::AssetEditing> editing;
    editor::AssetDocument* document = nullptr;
    editor::AssetDocument* otherDocument = nullptr;
    uint64 requests = 0;
};

} // namespace rocks::asset_subobject_test

#endif
