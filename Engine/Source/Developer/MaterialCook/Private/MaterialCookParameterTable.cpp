#include "MaterialCookParameterTable.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <MaterialCompiler/MaterialParameterDefaults.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/NodePropertyReader.h>
#include <Platform/Memory.h>

// 쿠킹 파라미터 표다(Docs/Design/MaterialSystem 12.8절 MS3d3 7단계).
namespace rocks::detail {

namespace {

using material::IrParameterOrigin;
using material::MaterialParameterMetadata;
using material::ParameterKey;

bool SameBits(double left, double right) noexcept {
    uint64 leftBits = 0;
    uint64 rightBits = 0;
    platform::MemoryCopy(&leftBits, &left, sizeof(double));
    platform::MemoryCopy(&rightBits, &right, sizeof(double));
    return leftBits == rightBits;
}

// 두 키의 순서다(소유 → parameterId → scope 종류 → layer → 경로 사전 순).
int32 CompareKeys(const ParameterKey& left, const ParameterKey& right) noexcept {
    const auto compare = [](Guid a, Guid b) noexcept {
        return GuidLess(a, b) ? -1 : (GuidLess(b, a) ? 1 : 0);
    };

    if (int32 order = compare(left.ownerAssetId.value, right.ownerAssetId.value); order != 0) {
        return order;
    }

    if (int32 order = compare(left.parameterId, right.parameterId); order != 0) {
        return order;
    }

    if (left.scope.kind != right.scope.kind) {
        return static_cast<uint8>(left.scope.kind) < static_cast<uint8>(right.scope.kind) ? -1 : 1;
    }

    if (int32 order = compare(left.scope.layer, right.scope.layer); order != 0) {
        return order;
    }

    const usize shared = left.scope.callPath.Size() < right.scope.callPath.Size()
                             ? left.scope.callPath.Size()
                             : right.scope.callPath.Size();
    for (usize index = 0; index < shared; ++index) {
        if (int32 order = compare(left.scope.callPath[index], right.scope.callPath[index]);
            order != 0) {
            return order;
        }
    }

    if (left.scope.callPath.Size() != right.scope.callPath.Size()) {
        return left.scope.callPath.Size() < right.scope.callPath.Size() ? -1 : 1;
    }

    return 0;
}

// 출처의 소유 그래프다(루트는 null 소유).
const nodegraph::GraphDocument* OwnerDocument(const ParameterTableInputs& inputs,
                                              Guid owner) noexcept {
    if (owner == Guid{}) {
        return inputs.root;
    }

    if (const material::MaterialGraphSnapshot* function = inputs.sources->FindFunction(owner)) {
        return function->document;
    }

    const material::MaterialGraphSnapshot* material = inputs.sources->FindMaterial(owner);
    return material != nullptr ? material->document : nullptr;
}

// 노드 하나의 hook 값이다(파라미터 노드가 아니면 false).
Result<bool> ReadNode(const ParameterTableInputs& inputs, const nodegraph::GraphNode& node,
                      Allocator& scratch, MaterialParameterMetadata& out) noexcept {
    const material::MaterialNodeDefinition* definition = inputs.catalog->Find(node.type);
    if (definition == nullptr || definition->parameterValue == nullptr) {
        return Result<bool>::Success(false);
    }

    auto reader = material::NodePropertyReader::Open(scratch, node.properties.bytes.View(),
                                                     definition->propertiesSchema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(reader.Error())
                                                        : Result<bool>::Success(false);
    }

    auto read = definition->parameterValue(reader.Value(), out);
    if (!read) {
        return read.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(read.Error())
                                                      : Result<bool>::Success(false);
    }

    return read;
}

} // namespace

ParameterTable::ParameterTable(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator) {
}

usize ParameterTable::Find(const ParameterKey& key) const noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (CompareKeys(entries_[index].key, key) == 0) {
            return index;
        }
    }

    return entries_.Size();
}

Result<bool> ParameterTable::Merge(Entry&& entry) noexcept {
    const usize at = Find(entry.key);
    if (at == entries_.Size()) {
        if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        return Result<bool>::Success(false);
    }

    const Entry& existing = entries_[at];
    bool same = existing.type == entry.type &&
                NameTextEquals(existing.name.View(), entry.name.View()) &&
                existing.primitiveDataIndex == entry.primitiveDataIndex &&
                existing.texture == entry.texture;
    for (usize index = 0; same && index < material::MaterialParameterComponents; ++index) {
        same = SameBits(existing.defaults[index], entry.defaults[index]);
    }

    return Result<bool>::Success(!same);
}

Result<bool> ParameterTable::AddOrigin(const ParameterTableInputs& inputs,
                                       const IrParameterOrigin& origin) noexcept {
    const nodegraph::GraphDocument* document = OwnerDocument(inputs, origin.owner);
    if (document == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 소유 그래프의 같은 parameterId 파라미터 노드를 모두 읽어 하나의 항목으로 합친다(다르면 충돌).
    SystemAllocator scratch;
    bool found = false;
    bool conflict = false;
    for (const nodegraph::Graph& graph : document->graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            MaterialParameterMetadata metadata;
            auto read = ReadNode(inputs, node, scratch, metadata);
            if (!read) {
                return Result<bool>::Failure(read.Error());
            }

            if (!read.Value() || !(metadata.parameterId == origin.parameterId)) {
                continue;
            }

            Entry entry(*allocator_);
            entry.key.ownerAssetId =
                origin.owner == Guid{} ? inputs.rootAsset : AssetId{origin.owner};
            entry.key.parameterId = origin.parameterId;
            entry.key.scope.kind = origin.scope;
            entry.key.scope.layer = origin.layer;
            if (auto copied = entry.key.scope.callPath.TryAppend(origin.callPath.View()); !copied) {
                return Result<bool>::Failure(copied.Error());
            }

            if (auto assigned = entry.name.TryAssign(metadata.name); !assigned) {
                return Result<bool>::Failure(assigned.Error());
            }

            entry.type = metadata.type;
            entry.primitiveDataIndex = metadata.primitiveDataIndex;
            entry.texture = metadata.texture;
            double defaults[material::MaxIrComponents] = {};
            if (!material::ResolveParameterDefaults(
                    metadata, inputs.sources->FindCurveAtlas(metadata.atlas), defaults)) {
                // 커브가 atlas에 없다(번역이 오류로 냈을 입력 — 적중이면 atlas 행이 키에 들어
                // 같은 결과였다).
                conflict = true;
            }

            for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
                entry.defaults[index] = defaults[index];
            }

            found = true;
            auto merged = Merge(Move(entry));
            if (!merged) {
                return merged;
            }

            conflict = conflict || merged.Value();
        }
    }

    if (!found) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<bool>::Success(conflict);
}

Result<bool> ParameterTable::AddPrimitiveData(const ParameterTableInputs& inputs) noexcept {
    SystemAllocator scratch;
    bool conflict = false;
    const auto scan = [&](const nodegraph::GraphDocument& document, AssetId owner) noexcept {
        for (const nodegraph::Graph& graph : document.graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                MaterialParameterMetadata metadata;
                auto read = ReadNode(inputs, node, scratch, metadata);
                if (!read) {
                    return Result<void>::Failure(read.Error());
                }

                if (!read.Value() ||
                    metadata.primitiveDataIndex == material::NoPrimitiveDataIndex) {
                    continue;
                }

                Entry entry(*allocator_);
                entry.key.ownerAssetId = owner;
                entry.key.parameterId = metadata.parameterId;
                if (auto assigned = entry.name.TryAssign(metadata.name); !assigned) {
                    return assigned;
                }

                entry.type = metadata.type;
                entry.primitiveDataIndex = metadata.primitiveDataIndex;
                for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
                    entry.defaults[index] = metadata.defaults[index];
                }

                auto merged = Merge(Move(entry));
                if (!merged) {
                    return Result<void>::Failure(merged.Error());
                }

                conflict = conflict || merged.Value();
            }
        }

        return Result<void>::Success();
    };

    if (auto scanned = scan(*inputs.root, inputs.rootAsset); !scanned) {
        return Result<bool>::Failure(scanned.Error());
    }

    for (usize index = 0; index < inputs.sources->GraphCount(); ++index) {
        const material::MaterialGraphSnapshot& snapshot = inputs.sources->Graph(index);
        if (snapshot.document == nullptr) {
            continue;
        }

        if (auto scanned = scan(*snapshot.document, AssetId{snapshot.asset}); !scanned) {
            return Result<bool>::Failure(scanned.Error());
        }
    }

    return Result<bool>::Success(conflict);
}

void ParameterTable::Sort() noexcept {
    for (usize index = 1; index < entries_.Size(); ++index) {
        for (usize at = index; at > 0 && CompareKeys(entries_[at].key, entries_[at - 1].key) < 0;
             --at) {
            Entry swap = Move(entries_[at]);
            entries_[at] = Move(entries_[at - 1]);
            entries_[at - 1] = Move(swap);
        }
    }
}

uint32 ParameterTable::IndexOf(const ParameterTableInputs& inputs,
                               const IrParameterOrigin& origin) const noexcept {
    SystemAllocator scratch;
    ParameterKey key(scratch);
    key.ownerAssetId = origin.owner == Guid{} ? inputs.rootAsset : AssetId{origin.owner};
    key.parameterId = origin.parameterId;
    key.scope.kind = origin.scope;
    key.scope.layer = origin.layer;
    if (!key.scope.callPath.TryAppend(origin.callPath.View())) {
        return material::NoMaterialReference;
    }

    const usize at = Find(key);
    return at == entries_.Size() ? material::NoMaterialReference : static_cast<uint32>(at);
}

Guid ParameterTable::DefaultTexture(uint32 index) const noexcept {
    return index < entries_.Size() &&
                   entries_[index].type == material::MaterialParameterType::Texture
               ? entries_[index].texture
               : Guid{};
}

} // namespace rocks::detail
