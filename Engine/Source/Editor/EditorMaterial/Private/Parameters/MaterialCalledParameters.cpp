#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCalledParameters.h"

#include "../MaterialNodeAssets.h"
#include "../NodeTitles/MaterialAssetTitles.h"
#include "MaterialParameterList.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCook/MaterialLayerNodePlace.h>
#include <MaterialSchema/MaterialAssetReferenceField.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::editor {

namespace {

using material::MaterialParameterType;

constexpr usize CalledValueBytes = 128;

StringView CalledFlag(double value) noexcept {
    return value != 0.0 ? StringView("True") : StringView("False");
}

// 값이 에셋인 파라미터의 참조 필드다(수이면 비었다).
StringView CalledAssetField(const MaterialParameterEntry& entry) noexcept {
    // 커브 atlas의 행은 번호보다 커브가 뜻이 있다.
    for (const material::MaterialAssetReferenceField& reference :
         entry.definition->assetReferences) {
        if (reference.role == material::MaterialAssetReferenceRole::ColorCurve) {
            return reference.field;
        }
    }

    switch (entry.type) {
    case MaterialParameterType::Scalar:
    case MaterialParameterType::Vector:
    case MaterialParameterType::DoubleVector:
    case MaterialParameterType::StaticSwitch:
    case MaterialParameterType::StaticComponentMask:
    case MaterialParameterType::StaticEnum:
    case MaterialParameterType::DynamicBool:
        return {};
    default:
        break;
    }

    return entry.definition->assetReferences.IsEmpty() ? StringView()
                                                       : entry.definition->assetReferences[0].field;
}

Result<void> AppendCalledNumbers(const MaterialParameterEntry& entry,
                                 StringBuilderBase& out) noexcept {
    const double (&numbers)[material::MaterialParameterComponents] = entry.defaults;
    switch (entry.type) {
    case MaterialParameterType::Vector:
        return out.TryAppendFormat("(R={},G={},B={},A={})", static_cast<float>(numbers[0]),
                                   static_cast<float>(numbers[1]), static_cast<float>(numbers[2]),
                                   static_cast<float>(numbers[3]));
    case MaterialParameterType::DoubleVector:
        return out.TryAppendFormat("(X={},Y={},Z={},W={})", numbers[0], numbers[1], numbers[2],
                                   numbers[3]);
    case MaterialParameterType::StaticSwitch:
    case MaterialParameterType::DynamicBool:
        return out.TryAppend(CalledFlag(numbers[0]));
    case MaterialParameterType::StaticComponentMask:
        return out.TryAppendFormat("(R={},G={},B={},A={})", CalledFlag(numbers[0]),
                                   CalledFlag(numbers[1]), CalledFlag(numbers[2]),
                                   CalledFlag(numbers[3]));
    default:
        return out.TryAppendFormat("{}", static_cast<float>(numbers[0]));
    }
}

bool CalledParameterBefore(const MaterialCalledParameter& left,
                           const MaterialCalledParameter& right) noexcept {
    if (const int name =
            nodegraph::CompareNameText(left.functionName.View(), right.functionName.View());
        name != 0) {
        return name < 0;
    }

    // 이름이 같은 다른 함수의 줄이 섞이지 않게 한다.
    if (!(left.function == right.function)) {
        return GuidLess(left.function.value, right.function.value);
    }

    if (left.sortPriority != right.sortPriority) {
        return left.sortPriority < right.sortPriority;
    }

    if (const int name = nodegraph::CompareNameText(left.name.View(), right.name.View());
        name != 0) {
        return name < 0;
    }

    return GuidLess(left.node, right.node);
}

} // namespace

Result<void> MaterialCalledParameters::Collect(const nodegraph::GraphReadView& view,
                                               Array<MaterialCalledParameter>& out) noexcept {
    out.Clear();
    called_.Begin();
    Array<AssetId> calls(allocator_);
    if (auto found = AppendCalls(view, calls); !found) {
        return found;
    }

    // calls는 도는 동안 는다. 인스턴스가 여럿이어도 그래프를 가진 함수마다 한 번만 본다.
    Array<AssetId> visited(allocator_);
    Array<AssetId> chain(allocator_);
    for (usize next = 0; next < calls.Size(); ++next) {
        const AssetId function = calls[next];
        if (auto read = sources_.assets.ReadFunctionChain(function, chain); !read) {
            return read;
        }

        const AssetId owner = chain[chain.Size() - 1];
        const bool isVisited = visited.Contains(owner);
        if (!isVisited) {
            if (auto noted = visited.TryPushBack(owner); !noted) {
                return noted;
            }
        }

        // 이미 본 함수도 읽는다. 사이의 인스턴스가 바뀌면 부르는 함수가 달라진다.
        auto read =
            called_.Read(function, MaterialCalledFunctions::Reader::CreateLambda(
                                       [&](const nodegraph::GraphReadView& inner) noexcept {
                                           if (isVisited) {
                                               return Result<void>::Success();
                                           }

                                           auto added = AppendParameters(inner, owner, out);
                                           return added ? AppendCalls(inner, calls) : Move(added);
                                       }));
        if (!read) {
            return Result<void>::Failure(read.Error());
        }
    }

    algo::Sort(out.View(), &CalledParameterBefore);
    return Result<void>::Success();
}

Result<void> MaterialCalledParameters::AppendCalls(const nodegraph::GraphReadView& view,
                                                   Array<AssetId>& calls) const noexcept {
    Array<AssetId> found(allocator_);
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const material::MaterialNodeDefinition* definition = sources_.catalog.Find(node.type);
            if (definition == nullptr || definition->type == AttributeLayersNodeTypeName) {
                continue;
            }

            // 속성을 읽지 못하는 노드는 진단이 알린다.
            auto added = called_.AppendNodeCalls(node, found);
            if (!added && added.Error() == ErrorCode::OutOfMemory) {
                return added;
            }
        }
    }

    // 같은 함수를 부르는 노드는 많을 수 있다.
    for (const AssetId& function : found) {
        if (calls.Contains(function)) {
            continue;
        }

        if (auto added = calls.TryPushBack(function); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void>
MaterialCalledParameters::AppendParameters(const nodegraph::GraphReadView& view, AssetId owner,
                                           Array<MaterialCalledParameter>& out) noexcept {
    Array<MaterialParameterEntry> entries(allocator_);
    if (auto listed = CollectMaterialParameters(allocator_, view, sources_.catalog, entries);
        !listed) {
        return listed;
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        const MaterialParameterEntry& entry = entries[index];
        bool isListed = entry.primitiveDataIndex != material::NoPrimitiveDataIndex;
        for (usize before = 0; before < index && !isListed; ++before) {
            isListed = entries[before].type == entry.type &&
                       entries[before].primitiveDataIndex == material::NoPrimitiveDataIndex &&
                       SameMaterialParameterName(entries[before].name.View(), entry.name.View());
        }

        if (isListed) {
            continue;
        }

        MaterialCalledParameter parameter(allocator_);
        parameter.function = owner;
        parameter.node = entry.place.node;
        parameter.sortPriority = entry.sortPriority;
        Result<void> made = parameter.name.TryAssign(entry.name.View());
        if (made) {
            made = AppendValue(view, entry, parameter.value);
        }

        if (made) {
            auto named = ReadMaterialAssetName(allocator_, sources_.index, sources_.packages, owner,
                                               parameter.functionName);
            made = named ? out.TryPushBack(Move(parameter)) : Result<void>::Failure(named.Error());
        }

        if (!made) {
            return made;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialCalledParameters::AppendValue(const nodegraph::GraphReadView& view,
                                                   const MaterialParameterEntry& entry,
                                                   String& out) const noexcept {
    const StringView field = CalledAssetField(entry);
    if (field.IsEmpty()) {
        StringBuilder<CalledValueBytes> text(allocator_);
        const Result<void> built = AppendCalledNumbers(entry, text);
        return built ? out.TryAssign(text.View()) : Result<void>::Failure(built.Error());
    }

    const nodegraph::Graph* graph = view.FindGraph(entry.place.graph);
    const nodegraph::GraphNode* node =
        graph != nullptr ? view.FindNode(*graph, entry.place.node) : nullptr;
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto reader = nodegraph::NodePropertyReader::Open(allocator_, node->properties.bytes.View(),
                                                      entry.definition->propertiesSchema());
    auto asset = reader ? MaterialNodeAssets::ReadReference(reader.Value(), field)
                        : Result<AssetId>::Failure(reader.Error());
    if (!asset) {
        // 읽지 못한 값은 비워 둔다. 노드의 오류는 그 함수의 창이 알린다.
        return asset.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(asset.Error())
                                                       : Result<void>::Success();
    }

    if (asset.Value().IsNull()) {
        return Result<void>::Success();
    }

    auto named =
        ReadMaterialAssetName(allocator_, sources_.index, sources_.packages, asset.Value(), out);
    return named ? Result<void>::Success() : Result<void>::Failure(named.Error());
}

bool SameMaterialCalledParameters(Span<const MaterialCalledParameter> left,
                                  Span<const MaterialCalledParameter> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const MaterialCalledParameter& one = left[index];
        const MaterialCalledParameter& other = right[index];
        if (!(one.function == other.function) || !(one.node == other.node) ||
            one.name.View() != other.name.View() || one.value.View() != other.value.View() ||
            one.functionName.View() != other.functionName.View()) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
