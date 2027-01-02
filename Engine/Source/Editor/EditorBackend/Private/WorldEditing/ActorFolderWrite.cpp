#include "ActorFolderWrite.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>

namespace rocks::editor::detail {

namespace {

Guid FindFolderField(const TypeSchema& schema, StringView fieldName) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> name = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(name.Data(), name.Size()) == fieldName) {
            return field.id;
        }
    }

    Log::Error(LogEditorBackend,
               "The {Type} schema has no field named {Name}; actor folders cannot be edited",
               StringView(schema.toolName.Data(), schema.toolName.Size()), fieldName);
    return Guid{};
}

// EditObjects 쓰기 문맥이다.
struct FolderWrite {
    World& world;
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    Guid field;
    Guid folder;
};

EditWrite WriteFolder(void* user, ObjectHandle object, uint32) noexcept {
    auto& write = *static_cast<FolderWrite*>(user);
    auto written = write.world.With<Actor>(
        object, [&write](Actor& actor) noexcept { actor.SetFolderId(write.folder); });
    if (!written) {
        return EditWrite{
            .state = EditWriteState::NotWritten, .changed = false, .error = written.Error()};
    }

    (void)write.registry.NotifyIfTarget(write.access, object, write.field);
    return EditWrite{.state = EditWriteState::Written, .changed = true, .error = ErrorCode::None};
}

} // namespace

Guid ActorFolderFieldId() noexcept {
    static const Guid field =
        FindFolderField(GeneratedType<Actor>::Schema(), Actor::FolderIdFieldName);
    return field;
}

Guid LevelFoldersFieldId() noexcept {
    static const Guid field =
        FindFolderField(GeneratedType<Level>::Schema(), Level::FoldersFieldName);
    return field;
}

Result<void> CollectActorTree(World& world, ObjectHandle actor, Array<ObjectHandle>& out) noexcept {
    Array<ObjectHandle> tree(out.GetAllocator());
    if (auto pushed = tree.TryPushBack(actor); !pushed) {
        return pushed;
    }

    Array<ObjectHandle> parts(out.GetAllocator());
    Array<ObjectHandle> attached(out.GetAllocator());
    // tree 자체가 너비 우선 대기열이다(부착은 순환이 없다).
    for (usize index = 0; index < tree.Size(); ++index) {
        // ChildActorComponent가 만든 자식은 저장하지 않고 Outliner에도 없어 폴더가 뜻이 없다. 그
        // 아래에 붙은 다른 Actor는 계속 따라간다.
        if (index == 0 || world.ParentComponentOf(tree[index]).IsNull()) {
            if (auto pushed = out.TryPushBack(tree[index]); !pushed) {
                return pushed;
            }
        }

        parts.Clear();
        attached.Clear();
        auto listed = world.With<Actor>(tree[index], [&parts](Actor& value) noexcept {
            return parts.TryAppend(value.Components());
        });
        if (!listed) {
            return listed;
        }

        for (const ObjectHandle part : parts) {
            auto borrowed = world.Resolve<SceneComponent>(part);
            if (!borrowed) {
                // SceneComponent가 아닌 Component다.
                continue;
            }

            auto scene = borrowed.Value().Get();
            if (!scene) {
                return Result<void>::Failure(scene.Error());
            }

            if (auto added = attached.TryAppend(scene.Value()->Children()); !added) {
                return added;
            }
        }

        for (const ObjectHandle child : attached) {
            const ObjectHandle owner = world.GetOwningActor(child);
            if (owner.IsNull() || owner == tree[index] || world.IsPendingDestroy(owner)) {
                continue;
            }

            // Actor의 부착은 루트의 부착이다(AttachParentActor와 같은 규칙).
            auto root = world.With<Actor>(
                owner, [](Actor& value) noexcept { return value.RootComponent(); });
            if (!root) {
                return Result<void>::Failure(root.Error());
            }

            if (root.Value() == child) {
                if (auto pushed = tree.TryPushBack(owner); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

ObjectHandle TopmostAttachParent(World& world, ObjectHandle actor) noexcept {
    ObjectHandle top = actor;
    for (ObjectHandle at = AttachParentActor(world, actor); !at.IsNull();
         at = AttachParentActor(world, at)) {
        top = at;
    }

    return top;
}

Result<void> SyncAttachedActorFolder(Allocator& allocator, TransactionHistory& history,
                                     World& world, ObjectHandle childComponent,
                                     ObjectHandle parentActor, EditOrigin origin) noexcept {
    const ObjectHandle child = world.GetOwningActor(childComponent);
    if (child.IsNull() || parentActor.IsNull() || child == parentActor) {
        return Result<void>::Success();
    }

    auto root =
        world.With<Actor>(child, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    // 루트가 아닌 Component의 부착은 Actor 계층을 바꾸지 않는다.
    if (root.Value() != childComponent) {
        return Result<void>::Success();
    }

    auto folder = world.With<Actor>(TopmostAttachParent(world, parentActor),
                                    [](Actor& value) noexcept { return value.FolderId(); });
    if (!folder) {
        return Result<void>::Failure(folder.Error());
    }

    Array<ObjectHandle> tree(allocator);
    if (auto collected = CollectActorTree(world, child, tree); !collected) {
        return collected;
    }

    Array<ObjectHandle> changing(allocator);
    for (const ObjectHandle actor : tree) {
        auto differs = world.With<Actor>(
            actor, [&folder](Actor& value) noexcept { return value.FolderId() != folder.Value(); });
        if (!differs) {
            return Result<void>::Failure(differs.Error());
        }

        if (differs.Value()) {
            if (auto pushed = changing.TryPushBack(actor); !pushed) {
                return pushed;
            }
        }
    }

    if (changing.IsEmpty()) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    FolderWrite write{.world = world,
                      .registry = registry,
                      .access = access,
                      .field = ActorFolderFieldId(),
                      .folder = folder.Value()};
    const PathStep step{.fieldId = write.field};
    const EditItem item{.path = PropertyPath{.steps = Span<const PathStep>(&step, 1)},
                        .kind = EditChangeKind::Committed};
    const EditRequest request{
        .objects = changing.View(), .items = Span<const EditItem>(&item, 1), .origin = origin};
    auto edited = EditObjects(registry, access, request, WriteFolder, &write);
    if (!edited) {
        return Result<void>::Failure(edited.Error());
    }

    return edited.Value().failed + edited.Value().partial > 0
               ? Result<void>::Failure(edited.Value().firstError)
               : Result<void>::Success();
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
