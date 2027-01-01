#include "MaterialCookParameterTable.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialParameterDefaults.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/Memory.h>

// 쿠킹 파라미터 테이블이다(Docs/Design/MaterialSystem 12.8절 MS3d3 7단계·리뷰 반영).
namespace rocks::detail {

namespace {

bool SameBits(double left, double right) noexcept {
    uint64 leftBits = 0;
    uint64 rightBits = 0;
    platform::MemoryCopy(&leftBits, &left, sizeof(double));
    platform::MemoryCopy(&rightBits, &right, sizeof(double));
    return leftBits == rightBits;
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
    if (material != nullptr) {
        return material->document;
    }

    // 레이어 scope 파라미터의 소유는 기반 함수다(12.10절 MS7a 6항) — 그 함수를 인스턴스로만
    // 불렀으면 인스턴스 snapshot의 문서(기반 그래프 사본)다.
    for (usize index = 0; index < inputs.sources->GraphCount(); ++index) {
        const material::MaterialGraphSnapshot& snapshot = inputs.sources->Graph(index);
        if (snapshot.baseAsset == owner && snapshot.document != nullptr) {
            return snapshot.document;
        }
    }

    return nullptr;
}

// 출처의 소유 에셋이다(루트 그래프는 쿠킹 대상).
AssetId OwnerAsset(const ParameterTableInputs& inputs, Guid owner) noexcept {
    return owner == Guid{} ? inputs.rootAsset : AssetId{owner};
}

// owner의 노드가 든 에셋이다(함수 인스턴스면 기반 함수).
AssetId NodeAsset(const ParameterTableInputs& inputs, Guid owner) noexcept {
    const material::MaterialGraphSnapshot* function =
        owner == Guid{} ? nullptr : inputs.sources->FindFunction(owner);
    return function != nullptr && !(function->baseAsset == Guid{}) ? AssetId{function->baseAsset}
                                                                   : OwnerAsset(inputs, owner);
}

// 노드 하나의 hook 값이다(파라미터 hook이 없는 노드면 false). 파라미터 노드의 속성이나 hook을 읽지
// 못하면 조용히 건너뛰지 않고 InvalidArgument다(할당 실패는 그대로).
Result<bool> ReadNode(const ParameterTableInputs& inputs, const nodegraph::GraphNode& node,
                      AssetId owner, Allocator& scratch,
                      material::MaterialParameterMetadata& out) noexcept {
    const material::MaterialNodeDefinition* definition = inputs.catalog->Find(node.type);
    if (definition == nullptr || definition->parameterValue == nullptr) {
        return Result<bool>::Success(false);
    }

    auto reader = nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(),
                                                      definition->propertiesSchema());
    if (!reader) {
        if (reader.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(reader.Error());
        }

        Log::Error(LogMaterialCook,
                   "The properties of parameter node {Node} in {Owner} cannot be read ({Error})",
                   node.id, owner, reader.Error());
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto read = definition->parameterValue(reader.Value(), out);
    if (!read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        Log::Error(LogMaterialCook,
                   "The parameter value of node {Node} in {Owner} cannot be read ({Error})",
                   node.id, owner, read.Error());
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    return read;
}

} // namespace

ParameterTable::ParameterTable(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator), scans_(allocator) {
}

usize ParameterTable::LowerBound(AssetId owner, Guid parameterId, material::ParameterScopeKind kind,
                                 Guid layer, Span<const Guid> callPath) const noexcept {
    usize low = 0;
    usize high = entries_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (material::CompareParameterKeyParts(entries_[middle].key, owner, parameterId, kind,
                                               layer, callPath) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

Result<const ParameterTable::DocumentScan*>
ParameterTable::Scan(const ParameterTableInputs& inputs, const nodegraph::GraphDocument& document,
                     AssetId owner) noexcept {
    using ScanResult = Result<const DocumentScan*>;
    for (const DocumentScan& scan : scans_) {
        if (scan.document == &document) {
            return ScanResult::Success(&scan);
        }
    }

    DocumentScan scan(*allocator_);
    scan.document = &document;
    SystemAllocator scratch;
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            material::MaterialParameterMetadata metadata;
            auto read = ReadNode(inputs, node, owner, scratch, metadata);
            if (!read) {
                return ScanResult::Failure(read.Error());
            }

            if (!read.Value()) {
                continue;
            }

            NodeValue value(*allocator_);
            value.parameterId = metadata.parameterId;
            if (auto assigned = value.name.TryAssign(metadata.name); !assigned) {
                return ScanResult::Failure(assigned.Error());
            }

            value.type = metadata.type;
            value.primitiveDataIndex = metadata.primitiveDataIndex;
            value.texture = metadata.texture;
            value.fontPage = metadata.fontPage;
            // custom primitive data 기본값도 번역과 같은 함수를 거친다.
            double defaults[material::MaxIrComponents] = {};
            value.node = node.id;
            value.curve = metadata.atlasCurve;
            value.atlas = metadata.atlas;
            value.curveMissing = !material::ResolveParameterDefaults(
                metadata, inputs.sources->FindCurveAtlas(metadata.atlas), defaults);

            for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
                value.defaults[index] = defaults[index];
            }

            // parameterId 순 삽입(같은 id는 뒤에 — 합치기가 순서와 무관하다).
            usize at = scan.nodes.Size();
            while (at > 0 && GuidLess(value.parameterId, scan.nodes[at - 1].parameterId)) {
                --at;
            }

            if (auto inserted = scan.nodes.TryInsert(Move(value), at); !inserted) {
                return ScanResult::Failure(inserted.Error());
            }
        }
    }

    if (auto pushed = scans_.TryPushBack(Move(scan)); !pushed) {
        return ScanResult::Failure(pushed.Error());
    }

    return ScanResult::Success(&scans_[scans_.Size() - 1]);
}

Result<bool> ParameterTable::Merge(
    const ParameterTableInputs& inputs, const NodeValue& node, AssetId owner, AssetId defaultOwner,
    material::ParameterScopeKind kind, Guid layer, Span<const Guid> callPath,
    const material::MaterialFunctionParameterOverride* functionOverride) noexcept {
    // 함수 인스턴스 override면 그 값이 기본값이다(텍스처·SVT는 대상 AssetId).
    double defaults[material::MaterialParameterComponents];
    Guid texture = node.texture;
    int32 fontPage = node.fontPage;
    for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
        defaults[index] = node.defaults[index];
    }

    if (functionOverride != nullptr) {
        if (material::HasReferenceValue(node.type)) {
            texture = functionOverride->texture;
            fontPage = functionOverride->fontPage;
        } else {
            for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
                defaults[index] = functionOverride->values[index];
            }
        }
    }

    if (node.curveMissing) {
        Log::Error(LogMaterialCook,
                   "Material {Asset}: the curve {Curve} of parameter node {Node} in {Owner} is not "
                   "in the curve atlas {Atlas}",
                   inputs.rootAsset, node.curve, node.node, owner, node.atlas);
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 글꼴 파라미터는 고른 페이지의 텍스처 파라미터로 적는다(6.15절 5항).
    const bool isFont = node.type == material::MaterialParameterType::Font;
    const material::MaterialParameterType type =
        isFont ? material::MaterialParameterType::Texture : node.type;
    if (isFont) {
        const material::MaterialFontFacts* font = inputs.sources->FindFont(texture);
        const Guid page = font != nullptr ? material::MaterialFontPage(*font, fontPage) : Guid{};
        if (page == Guid{}) {
            Log::Error(LogMaterialCook,
                       "Material {Asset}: parameter node {Node} in {Owner} has no page {Page} in "
                       "the font {Font}",
                       inputs.rootAsset, node.node, owner, fontPage, AssetId{texture});
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        texture = page;
    }

    const usize at = LowerBound(owner, node.parameterId, kind, layer, callPath);
    if (at == entries_.Size() ||
        material::CompareParameterKeyParts(entries_[at].key, owner, node.parameterId, kind, layer,
                                           callPath) != 0) {
        Entry entry(*allocator_);
        entry.key.ownerAssetId = owner;
        entry.key.parameterId = node.parameterId;
        entry.key.scope.kind = kind;
        entry.key.scope.layer = layer;
        if (auto copied = entry.key.scope.callPath.TryAppend(callPath); !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        if (auto assigned = entry.name.TryAssign(node.name.View()); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }

        entry.type = type;
        entry.isFont = isFont;
        entry.primitiveDataIndex = node.primitiveDataIndex;
        entry.texture = texture;
        entry.defaultOwner = defaultOwner;
        for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
            entry.defaults[index] = defaults[index];
        }

        if (auto inserted = entries_.TryInsert(Move(entry), at); !inserted) {
            return Result<bool>::Failure(inserted.Error());
        }

        return Result<bool>::Success(false);
    }

    Entry& existing = entries_[at];
    bool same = existing.type == type && existing.isFont == isFont &&
                NameTextEquals(existing.name.View(), node.name.View()) &&
                existing.primitiveDataIndex == node.primitiveDataIndex &&
                existing.texture == texture;
    for (usize index = 0; same && index < material::MaterialParameterComponents; ++index) {
        same = SameBits(existing.defaults[index], defaults[index]);
    }

    if (!same) {
        Log::Error(LogMaterialCook,
                   "Material {Asset}: parameter {Parameter} ({Name}, owned by {Owner}) has nodes "
                   "with different types, names or default values",
                   inputs.rootAsset, node.parameterId, node.name.View(), owner);
        return Result<bool>::Success(true);
    }

    // 대소문자만 다른 이름은 byte 순으로 작은 쪽이다(노드 저장 순서와 무관하게).
    if (StringView::CompareBytes(node.name.View(), existing.name.View()) < 0) {
        if (auto assigned = existing.name.TryAssign(node.name.View()); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }
    }

    return Result<bool>::Success(false);
}

Result<bool> ParameterTable::AddOrigin(const ParameterTableInputs& inputs,
                                       const material::IrParameterOrigin& origin) noexcept {
    const AssetId owner = OwnerAsset(inputs, origin.owner);
    if (origin.generated) {
        // 노드가 없으므로 출처가 종류와 기본값을 준다.
        NodeValue value(*allocator_);
        value.parameterId = origin.parameterId;
        value.type = origin.type;
        value.texture = origin.texture;
        for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
            value.defaults[index] = origin.defaults[index];
        }

        if (auto assigned = value.name.TryAssign(origin.name.View()); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }

        return Merge(inputs, value, owner, owner, origin.scope, origin.layer,
                     origin.callPath.View(), nullptr);
    }

    const nodegraph::GraphDocument* document = OwnerDocument(inputs, origin.owner);
    if (document == nullptr) {
        Log::Error(LogMaterialCook,
                   "Material {Asset}: the graph of parameter owner {Owner} is not among the "
                   "gathered sources",
                   inputs.rootAsset, owner);
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto scanned = Scan(inputs, *document, owner);
    if (!scanned) {
        return Result<bool>::Failure(scanned.Error());
    }

    // 소유 그래프의 같은 parameterId 파라미터 노드를 모두 하나의 항목으로 합친다(다르면 충돌).
    const Array<NodeValue>& nodes = scanned.Value()->nodes;
    usize low = 0;
    usize high = nodes.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(nodes[middle].parameterId, origin.parameterId)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    // 함수 인스턴스 override 출처면 그 snapshot 테이블에서 값을 다시 읽는다(12.9절 MS6c 3항).
    const material::MaterialGraphSnapshot* overrides = nullptr;
    if (!(origin.overrideFunction == Guid{})) {
        overrides = inputs.sources->FindFunction(origin.overrideFunction);
        if (overrides == nullptr) {
            Log::Error(LogMaterialCook,
                       "Material {Asset}: the function instance {Function} that overrides "
                       "parameter {Parameter} is not among the gathered sources",
                       inputs.rootAsset, AssetId{origin.overrideFunction}, origin.parameterId);
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        if (origin.overrideCalls > origin.callPath.Size()) {
            Log::Error(LogMaterialCook,
                       "Material {Asset}: the override of parameter {Parameter} names {Calls} "
                       "calls but its call path has {Length}",
                       inputs.rootAsset, origin.parameterId,
                       static_cast<uint64>(origin.overrideCalls),
                       static_cast<uint64>(origin.callPath.Size()));
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 위에서 overrideCalls ≤ callPath 길이를 확인했다(override가 없으면 0 — 빈 범위).
    const usize calls = overrides != nullptr ? static_cast<usize>(origin.overrideCalls) : 0;
    const Span<const Guid> relative =
        origin.callPath.View().Slice(origin.callPath.Size() - calls, calls);
    const AssetId defaultOwner =
        overrides != nullptr ? AssetId{origin.overrideFunction} : NodeAsset(inputs, origin.owner);
    bool conflict = false;
    usize at = low;
    for (; at < nodes.Size() && nodes[at].parameterId == origin.parameterId; ++at) {
        const material::MaterialFunctionParameterOverride* functionOverride = nullptr;
        if (overrides != nullptr) {
            functionOverride = material::FindMaterialFunctionParameterOverride(
                overrides->overrides, origin.parameterId, relative, nodes[at].type);
            if (functionOverride == nullptr) {
                Log::Error(LogMaterialCook,
                           "Material {Asset}: the override of parameter {Parameter} in function "
                           "instance {Function} is not in its override table",
                           inputs.rootAsset, origin.parameterId, AssetId{origin.overrideFunction});
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }
        }

        auto merged = Merge(inputs, nodes[at], owner, defaultOwner, origin.scope, origin.layer,
                            origin.callPath.View(), functionOverride);
        if (!merged) {
            return merged;
        }

        conflict = conflict || merged.Value();
    }

    if (at == low) {
        Log::Error(LogMaterialCook,
                   "Material {Asset}: no parameter node {Parameter} ({Name}) in {Owner}",
                   inputs.rootAsset, origin.parameterId, origin.name.View(), owner);
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<bool>::Success(conflict);
}

Result<bool> ParameterTable::AddPrimitiveData(const ParameterTableInputs& inputs) noexcept {
    bool conflict = false;
    // 함수 인스턴스 snapshot은 자기 테이블의 빈 callPath 항목을 적용한다(12.9절 MS6c 3항 — UE는
    // 최상위 함수 override가 든 cached 값).
    const auto add = [&](const nodegraph::GraphDocument& document, AssetId owner, AssetId base,
                         Span<const material::MaterialFunctionParameterOverride> table) noexcept {
        auto scanned = Scan(inputs, document, owner);
        if (!scanned) {
            return Result<void>::Failure(scanned.Error());
        }

        for (const NodeValue& node : scanned.Value()->nodes) {
            if (node.primitiveDataIndex == material::NoPrimitiveDataIndex) {
                continue;
            }

            const material::MaterialFunctionParameterOverride* functionOverride =
                material::FindMaterialFunctionParameterOverride(table, node.parameterId,
                                                                Span<const Guid>(), node.type);
            auto merged = Merge(inputs, node, owner, functionOverride != nullptr ? owner : base,
                                material::ParameterScopeKind::Global, Guid{}, Span<const Guid>(),
                                functionOverride);
            if (!merged) {
                return Result<void>::Failure(merged.Error());
            }

            conflict = conflict || merged.Value();
        }

        return Result<void>::Success();
    };

    if (auto added = add(*inputs.root, inputs.rootAsset, inputs.rootAsset, {}); !added) {
        return Result<bool>::Failure(added.Error());
    }

    for (usize index = 0; index < inputs.sources->GraphCount(); ++index) {
        const material::MaterialGraphSnapshot& snapshot = inputs.sources->Graph(index);
        if (snapshot.document == nullptr) {
            continue;
        }

        if (auto added = add(*snapshot.document, AssetId{snapshot.asset},
                             NodeAsset(inputs, snapshot.asset), snapshot.overrides);
            !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(conflict);
}

bool ParameterTable::HasReservedName(const ParameterTableInputs& inputs) const noexcept {
    bool found = false;
    for (const Entry& made : entries_) {
        if (!(made.key.ownerAssetId == material::GeneratedMaterialParameterOwner)) {
            continue;
        }

        for (const Entry& other : entries_) {
            if (other.key.ownerAssetId == material::GeneratedMaterialParameterOwner ||
                !NameTextEquals(made.name.View(), other.name.View())) {
                continue;
            }

            found = true;
            Log::Error(LogMaterialCook,
                       "Material {Asset}: parameter {Name} owned by {Owner} uses a name that is "
                       "reserved for terrain layer weights; rename the parameter",
                       inputs.rootAsset, other.name.View(), other.key.ownerAssetId);
        }
    }

    return found;
}

Result<void> ParameterTable::KeepChangedStatics(
    const ParameterTableInputs& inputs,
    Array<material::MaterialStaticParameterValue>& statics) noexcept {
    if (statics.IsEmpty()) {
        return Result<void>::Success();
    }

    // 값마다 (노드가 있는가, 기본값과 다른 노드가 있는가)다.
    Array<uint8> found(*allocator_);
    Array<uint8> changed(*allocator_);
    if (auto sized = found.TryResize(statics.Size()); !sized) {
        return sized;
    }

    if (auto sized = changed.TryResize(statics.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < statics.Size(); ++index) {
        found[index] = 0;
        changed[index] = 0;
    }

    const auto visit = [&](const nodegraph::GraphDocument& document, AssetId owner) noexcept {
        auto scanned = Scan(inputs, document, owner);
        if (!scanned) {
            return Result<void>::Failure(scanned.Error());
        }

        for (const NodeValue& node : scanned.Value()->nodes) {
            const bool mask = node.type == material::MaterialParameterType::StaticComponentMask;
            if (node.type != material::MaterialParameterType::StaticSwitch && !mask) {
                continue;
            }

            const material::MaterialStaticParameterKind kind =
                mask ? material::MaterialStaticParameterKind::ComponentMask
                     : material::MaterialStaticParameterKind::Bool;
            for (usize index = 0; index < statics.Size(); ++index) {
                const material::MaterialStaticParameterValue& value = statics[index];
                if (value.parameterId != node.parameterId || value.kind != kind) {
                    continue;
                }

                bool same = true;
                if (mask) {
                    for (usize channel = 0; channel < material::MaterialParameterComponents;
                         ++channel) {
                        same = same && value.mask[channel] == (node.defaults[channel] != 0.0);
                    }
                } else {
                    same = value.value == (node.defaults[0] != 0.0);
                }

                found[index] = 1;
                changed[index] = changed[index] != 0 || !same ? 1 : 0;
            }
        }

        return Result<void>::Success();
    };

    if (auto visited = visit(*inputs.root, inputs.rootAsset); !visited) {
        return visited;
    }

    for (usize index = 0; index < inputs.sources->GraphCount(); ++index) {
        const material::MaterialGraphSnapshot& snapshot = inputs.sources->Graph(index);
        if (snapshot.document == nullptr) {
            continue;
        }

        if (auto visited = visit(*snapshot.document, AssetId{snapshot.asset}); !visited) {
            return visited;
        }
    }

    // 모은 함수 인스턴스 override 테이블에 있는 static은 노드 기본값과 같아도 남긴다(12.9절 MS6c
    // 7항 — 빼면 함수 인스턴스 override가 머티리얼 인스턴스가 명시한 값을 이긴다).
    for (usize index = 0; index < statics.Size(); ++index) {
        const material::MaterialParameterType type =
            statics[index].kind == material::MaterialStaticParameterKind::ComponentMask
                ? material::MaterialParameterType::StaticComponentMask
                : material::MaterialParameterType::StaticSwitch;
        for (usize graph = 0; graph < inputs.sources->GraphCount() && changed[index] == 0;
             ++graph) {
            for (const material::MaterialFunctionParameterOverride& entry :
                 inputs.sources->Graph(graph).overrides) {
                if (entry.parameterId == statics[index].parameterId && entry.type == type) {
                    found[index] = 1;
                    changed[index] = 1;
                    break;
                }
            }
        }
    }

    // 만들어진 스위치는 노드가 없고 기본값은 끔이다(지형 16.5절).
    for (usize index = 0; index < statics.Size(); ++index) {
        const material::MaterialStaticParameterValue& value = statics[index];
        if (value.kind == material::MaterialStaticParameterKind::Bool && value.value &&
            !material::IsLayerStaticScope(value.scope) &&
            material::IsGeneratedStaticSwitch(value.parameterId)) {
            found[index] = 1;
            changed[index] = 1;
        }
    }

    usize kept = 0;
    for (usize index = 0; index < statics.Size(); ++index) {
        if (found[index] != 0 && changed[index] != 0) {
            statics[kept++] = statics[index];
        }
    }

    // 축소는 실패하지 않는다.
    (void)statics.TryResize(kept);

    return Result<void>::Success();
}

uint32 ParameterTable::IndexOf(const ParameterTableInputs& inputs,
                               const material::IrParameterOrigin& origin) const noexcept {
    const AssetId owner = OwnerAsset(inputs, origin.owner);
    const usize at =
        LowerBound(owner, origin.parameterId, origin.scope, origin.layer, origin.callPath.View());
    if (at == entries_.Size() || material::CompareParameterKeyParts(
                                     entries_[at].key, owner, origin.parameterId, origin.scope,
                                     origin.layer, origin.callPath.View()) != 0) {
        return material::NoMaterialReference;
    }

    return static_cast<uint32>(at);
}

Guid ParameterTable::DefaultTexture(uint32 index) const noexcept {
    if (index >= entries_.Size()) {
        return Guid{};
    }

    const auto& entry = entries_[index];
    return material::HasReferenceValue(entry.type) ? entry.texture : Guid{};
}

bool ParameterTable::IsFont(uint32 index) const noexcept {
    return index < entries_.Size() && entries_[index].isFont;
}

} // namespace rocks::detail
