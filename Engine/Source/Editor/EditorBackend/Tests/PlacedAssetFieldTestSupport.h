#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/AssetId.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::editor_placement_test {

// 레벨에 놓는 종류의 등록 내용이 실제 Actor에 맞는지 본다(Docs/Design/RocksStrata 42.10절 2·8):
// types에 등록된 actor 형을 편집 World에 만들고, 그 루트 컴포넌트의 rootField에 편집 명령으로 에셋
// 참조를 쓴다. 필드가 없거나 에셋 참조가 아니면 거짓이다.
//
// 사용 예:
//   CHECK(TakesPlacedAsset(allocator, types, placement->actor, placement->rootField));
inline bool TakesPlacedAsset(Allocator& allocator, TypeRegistry& types, TypeId actor,
                             StringView rootField) noexcept {
    WorldDesc desc;
    desc.name = "PlacedAssetField";
    desc.context = {0x504C41434531ull, 1u};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.kind = WorldKind::Editor;
    auto world = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
    if (!world || !world.Value()->Initialize()) {
        return false;
    }

    auto document = UniquePtr<editor::WorldDocument>::TryMake(allocator, allocator, *world.Value());
    editor::EditDocuments documents(allocator);
    editor::EditCommands commands(allocator, documents);
    if (!document || !document.Value()->Start() || !documents.Register(*document.Value())) {
        return false;
    }

    const auto write = [&]() noexcept {
        auto spawned = world.Value()->SpawnActor(actor, SpawnParams{});
        if (!spawned) {
            return false;
        }

        auto root = world.Value()->With<Actor>(
            spawned.Value(), [](Actor& value) noexcept { return value.RootComponent(); });
        PropertyPathBuffer path;
        if (!root || !ParsePropertyPath(world.Value()->Objects(), world.Value()->Access(),
                                        root.Value(), rootField, path)) {
            return false;
        }

        editor::CommandHeader header;
        header.document = document.Value()->Id();
        header.expectedRevision = document.Value()->Revision();
        FieldValue value(allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = Guid{0x50, 0x1};
        const ObjectHandle targets[] = {root.Value()};
        return commands.SetProperty(header, targets, path.View(), value).IsSuccess() &&
               document.Value()->History().UndoCount() == 1;
    };
    const bool written = write();
    documents.Unregister(*document.Value());
    document.Value().Reset();
    return written;
}

} // namespace rocks::editor_placement_test
