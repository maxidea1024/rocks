#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshSourceHash.h"

#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Math/Transform.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorMesh/MeshEditorHost.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>

namespace rocks::editor {

namespace {

void AddNumber(ContentHasher& hasher, uint64 value) noexcept {
    uint8 bytes[sizeof(value)];
    for (usize index = 0; index < sizeof(value); ++index) {
        bytes[index] = static_cast<uint8>(value >> (index * 8));
    }

    hasher.Update(bytes);
}

Result<void> AddName(ContentHasher& hasher, NamePool& names, Name name) noexcept {
    if (name.IsNone()) {
        AddNumber(hasher, 0);
        return Result<void>::Success();
    }

    auto lease = names.Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const StringView text = lease.Value().View();
    AddNumber(hasher, text.ByteCount());
    hasher.Update({reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()});
    return Result<void>::Success();
}

void AddReal(ContentHasher& hasher, double value) noexcept {
    AddNumber(hasher, platform::BitCast<uint64>(value));
}

void AddPlace(ContentHasher& hasher, const Transform& place) noexcept {
    for (const double value : {place.rotation.x, place.rotation.y, place.rotation.z,
                               place.rotation.w, place.translation.x, place.translation.y,
                               place.translation.z, place.scale.x, place.scale.y, place.scale.z}) {
        AddReal(hasher, value);
    }
}

void AddBulk(ContentHasher& hasher, const BulkDataRef& bulk) noexcept {
    AddNumber(hasher, bulk.rawBytes);
    hasher.Update(bulk.hash.bytes);
}

Result<void> AddSource(ContentHasher& hasher, NamePool& names,
                       const MeshSourceData& source) noexcept {
    AddNumber(hasher, source.vertexCount);
    AddNumber(hasher, source.cornerCount);
    AddNumber(hasher, source.edgeCount);
    AddNumber(hasher, source.polygonCount);
    AddNumber(hasher, source.triangleCount);
    AddNumber(hasher, source.polygonGroupCount);
    AddBulk(hasher, source.topology);
    for (const MeshAttributeRecord& attribute : source.attributes) {
        if (auto added = AddName(hasher, names, attribute.name); !added) {
            return added;
        }

        AddNumber(hasher, static_cast<uint64>(attribute.element));
        AddNumber(hasher, static_cast<uint64>(attribute.type));
        AddNumber(hasher, attribute.channels);
        AddBulk(hasher, attribute.data);
    }

    return Result<void>::Success();
}

} // namespace

Result<ContentHash> HashSkeletalMeshSource(const MeshEditorHost& host, uint32 lod) noexcept {
    using Hashed = Result<ContentHash>;
    TransactionHistory& history = host.Document().History();
    ObjectRegistry& registry = history.Registry();
    NamePool* const names = registry.Names();
    if (names == nullptr) {
        return Hashed::Failure(ErrorCode::NotReady);
    }

    auto resolved = registry.Resolve<SkeletalMesh>(history.Access(), host.Mesh());
    if (!resolved) {
        return Hashed::Failure(resolved.Error());
    }

    auto pointer = resolved.Value().Get();
    if (!pointer) {
        return Hashed::Failure(pointer.Error());
    }

    const SkeletalMesh& mesh = *pointer.Value();
    if (lod >= mesh.sourceLods.Size() || !mesh.sourceLods[lod].hasSource) {
        return Hashed::Failure(ErrorCode::NotFound);
    }

    ContentHasher hasher;
    if (auto added = AddSource(hasher, *names, mesh.sourceLods[lod].source); !added) {
        return Hashed::Failure(added.Error());
    }

    AddNumber(hasher, mesh.bones.bones.Size());
    for (const BoneInfo& bone : mesh.bones.bones) {
        if (auto added = AddName(hasher, *names, bone.name); !added) {
            return Hashed::Failure(added.Error());
        }

        AddNumber(hasher, static_cast<uint64>(static_cast<int64>(bone.parentIndex)));
    }

    // 본의 자리로 가중치를 만드는 도구가 있다.
    for (const Transform& place : mesh.bones.referencePose) {
        AddPlace(hasher, place);
    }

    return Hashed::Success(hasher.Finish());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
