#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFindWords.h"

#include "EditorMaterialLog.h"
#include "MaterialNodeAssets.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialSchema/MaterialAssetReferenceField.h>
#include <MaterialSchema/MaterialAssetReferencePath.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace {

using material::MaterialAssetReferenceField;
using material::MaterialAssetReferenceRole;
using material::MaterialNodeDefinition;
using nodegraph::NodePropertyReader;

// 노드마다 다른 이름을 담는 필드다(파라미터, 이름 붙은 재경유, 함수 입력·출력, 사용자 장면
// 텍스처). 한 노드에 둘이 있지 않다.
constexpr StringView FindNameFields[] = {"parameterName", "name", "inputName", "outputName",
                                         "userSceneTexture"};
// 찾기만 하는 글이다.
constexpr StringView FindTextFields[] = {"description"};
constexpr StringView FindTextArrayFields[] = {"paramNames"};
// 이름 붙은 재경유를 쓰는 노드는 선언 노드의 이름으로 찾는다.
constexpr StringView FindRerouteUsageType = "Material.NamedRerouteUsage";
constexpr StringView FindRerouteDeclarationField = "declaration";
constexpr StringView FindRerouteNameField = "name";
constexpr StringView FindPathSeparator = "/";

// 이 종류에 없는 필드는 빈 글이다.
Result<StringView> ReadFindText(NodePropertyReader& reader, StringView field) noexcept {
    auto text = reader.ReadText(field);
    if (!text && text.Error() == ErrorCode::NotFound) {
        return Result<StringView>::Success({});
    }

    return text;
}

// 논리 경로의 마지막 이름이다.
StringView FindAssetName(StringView path) noexcept {
    const usize separator = path.Find(FindPathSeparator, StringComparison::CaseSensitive,
                                      StringSearchDirection::FromEnd);
    return separator == StringView::NotFound
               ? path
               : path.SliceBytes(separator + 1, path.ByteCount() - separator - 1);
}

// 노드 말풍선 글이다(UE Desc). 없으면 빈 글이다.
StringView FindNodeBubble(const nodegraph::GraphDocumentLayout& layout, Guid graph,
                          Guid node) noexcept {
    for (const nodegraph::GraphLayout& entry : layout.graphs) {
        if (entry.graph != graph) {
            continue;
        }

        for (const nodegraph::NodeLayout& place : entry.nodes) {
            if (place.node == node) {
                return place.bubble.View();
            }
        }
    }

    return {};
}

} // namespace

Result<void> MaterialFindWords::Describe(const nodegraph::GraphReadView& view,
                                         const nodegraph::Graph& graph,
                                         const nodegraph::GraphNode& node,
                                         GraphFindWords& out) noexcept {
    auto described = DescribeProperties(view, graph, node, out);
    if (described || described.Error() == ErrorCode::OutOfMemory) {
        return described;
    }

    // 속성이 깨진 노드 하나 때문에 찾기 전체를 잃지 않는다.
    Log::Warning(LogEditorMaterial,
                 "The properties of material node {Node} could not be read ({Error}); it is found "
                 "only by its title and pins",
                 node.id, ErrorCodeName(described.Error()));
    return Result<void>::Success();
}

Result<void> MaterialFindWords::DescribeProperties(const nodegraph::GraphReadView& view,
                                                   const nodegraph::Graph& graph,
                                                   const nodegraph::GraphNode& node,
                                                   GraphFindWords& out) noexcept {
    const MaterialNodeDefinition* definition = sources_.catalog.Find(node.type);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return Result<void>::Success();
    }

    auto reader = NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                           definition->propertiesSchema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (definition->type == FindRerouteUsageType) {
        auto declaration = reader.Value().ReadGuid(FindRerouteDeclarationField, Guid{});
        if (!declaration) {
            return Result<void>::Failure(declaration.Error());
        }

        const nodegraph::GraphNode* source = view.FindNode(graph, declaration.Value());
        const MaterialNodeDefinition* sourceDefinition =
            source != nullptr ? sources_.catalog.Find(source->type) : nullptr;
        if (sourceDefinition == nullptr || sourceDefinition->propertiesSchema == nullptr) {
            return Result<void>::Success();
        }

        auto declared = NodePropertyReader::Open(allocator_, source->properties.bytes.View(),
                                                 sourceDefinition->propertiesSchema());
        if (!declared) {
            return Result<void>::Failure(declared.Error());
        }

        auto name = ReadFindText(declared.Value(), FindRerouteNameField);
        return name ? out.name.TryAssign(name.Value()) : Result<void>::Failure(name.Error());
    }

    for (const StringView field : FindNameFields) {
        auto name = ReadFindText(reader.Value(), field);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (!name.Value().IsEmpty()) {
            if (auto named = out.name.TryAssign(name.Value()); !named) {
                return named;
            }

            break;
        }
    }

    for (const StringView field : FindTextFields) {
        auto text = ReadFindText(reader.Value(), field);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto added = out.text.Add(text.Value()); !added) {
            return added;
        }
    }

    for (const StringView field : FindTextArrayFields) {
        Array<StringView> texts(allocator_);
        auto read = reader.Value().ReadTextArray(field, texts);
        if (!read && read.Error() != ErrorCode::NotFound) {
            return read;
        }

        for (const StringView text : texts) {
            if (auto added = out.text.Add(text); !added) {
                return added;
            }
        }
    }

    return DescribeAssets(*definition, reader.Value(), out);
}

Result<void> MaterialFindWords::DescribeAssets(const MaterialNodeDefinition& definition,
                                               NodePropertyReader& reader,
                                               GraphFindWords& out) noexcept {
    for (const MaterialAssetReferenceField& reference : definition.assetReferences) {
        const Optional<material::MaterialAssetReferencePath> path =
            material::ResolveMaterialAssetReference(definition.propertiesSchema(), reference);
        if (!path) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (path->list.IsEmpty()) {
            if (auto described = DescribeAsset(reference.role, reader, path->field, out);
                !described) {
                return described;
            }

            continue;
        }

        auto list = reader.OpenStructArray(path->list, reference.elementSchema());
        if (!list) {
            return Result<void>::Failure(list.Error());
        }

        for (usize index = 0; index < list.Value().Count(); ++index) {
            auto element = list.Value().Element(index);
            if (!element) {
                return Result<void>::Failure(element.Error());
            }

            if (auto described = DescribeAsset(reference.role, element.Value(), path->field, out);
                !described) {
                return described;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialFindWords::DescribeAsset(MaterialAssetReferenceRole role,
                                              NodePropertyReader& reader, StringView field,
                                              GraphFindWords& out) noexcept {
    auto asset = MaterialNodeAssets::ReadReference(reader, field);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    if (asset.Value().IsNull()) {
        return Result<void>::Success();
    }

    // 색인에 없는 에셋은 이름이 없다. 빠진 참조는 컴파일이 알린다.
    auto entry = sources_.index.FindById(asset.Value());
    if (!entry) {
        return Result<void>::Success();
    }

    const StringView name = FindAssetName(entry.Value()->path.View());
    if (role == MaterialAssetReferenceRole::Function && out.name.IsEmpty()) {
        return out.name.TryAssign(name);
    }

    return out.text.Add(name);
}

Result<AssetId> MaterialFindWords::CalledFunction(const nodegraph::GraphNode& node) noexcept {
    const MaterialNodeDefinition* definition = sources_.catalog.Find(node.type);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return Result<AssetId>::Success(AssetId{});
    }

    for (const MaterialAssetReferenceField& reference : definition->assetReferences) {
        if (reference.role != MaterialAssetReferenceRole::Function ||
            reference.elementSchema != nullptr) {
            continue;
        }

        auto reader = NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                               definition->propertiesSchema());
        return reader ? MaterialNodeAssets::ReadReference(reader.Value(), reference.field)
                      : Result<AssetId>::Failure(reader.Error());
    }

    return Result<AssetId>::Success(AssetId{});
}

bool MaterialFindWords::MatchesInside(const nodegraph::GraphNode& node,
                                      const GraphFindTerms& terms) noexcept {
    // 속성을 읽지 못하는 노드는 Describe가 이미 알렸다.
    auto function = CalledFunction(node);
    if (!function || function.Value().IsNull()) {
        return false;
    }

    auto found = SearchFunctions(function.Value(), terms);
    if (!found) {
        Log::Warning(LogEditorMaterial, "The material functions could not be searched ({Error})",
                     ErrorCodeName(found.Error()));
        return false;
    }

    return found.Value();
}

Result<bool> MaterialFindWords::SearchFunctions(AssetId function,
                                                const GraphFindTerms& terms) noexcept {
    ++questions_;
    Array<AssetId> waiting(allocator_);
    if (auto added = waiting.TryPushBack(function); !added) {
        return Result<bool>::Failure(added.Error());
    }

    // 도는 동안 waiting이 늘어난다.
    for (usize next = 0; next < waiting.Size(); ++next) {
        auto at = ReadFunction(waiting[next], terms);
        if (!at) {
            return Result<bool>::Failure(at.Error());
        }

        FunctionWords& words = functions_[at.Value()];
        if (words.matches) {
            return Result<bool>::Success(true);
        }

        if (words.question == questions_) {
            continue;
        }

        words.question = questions_;
        if (auto added = waiting.TryAppend(words.calls.View()); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(false);
}

Result<usize> MaterialFindWords::ReadFunction(AssetId function,
                                              const GraphFindTerms& terms) noexcept {
    for (usize index = 0; index < functions_.Size(); ++index) {
        if (functions_[index].function == function) {
            return Result<usize>::Success(index);
        }
    }

    FunctionWords words(allocator_);
    words.function = function;
    if (auto read = ReadFunctionGraphs(words, terms); !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return Result<usize>::Failure(read.Error());
        }

        bool told = false;
        for (const AssetId& logged : logged_) {
            told = told || logged == function;
        }

        if (!told) {
            Log::Warning(
                LogEditorMaterial,
                "The material function {Function} could not be opened ({Error}); it is not "
                "searched",
                function.value, ErrorCodeName(read.Error()));
            if (auto kept = logged_.TryPushBack(function); !kept) {
                return Result<usize>::Failure(kept.Error());
            }
        }
    }

    const usize at = functions_.Size();
    auto added = functions_.TryPushBack(Move(words));
    return added ? Result<usize>::Success(at) : Result<usize>::Failure(added.Error());
}

Result<void> MaterialFindWords::ReadFunctionGraphs(FunctionWords& out,
                                                   const GraphFindTerms& terms) noexcept {
    auto source = sources_.assets.OpenFunction(out.function);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    auto borrow = sources_.packages.Registry().Resolve<MaterialFunction>(sources_.packages.Access(),
                                                                         source.Value());
    auto pointer =
        borrow ? borrow.Value().Get() : Result<MaterialFunction*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const nodegraph::GraphReadView view(pointer.Value()->graph, sources_.registry);
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            GraphFindWords words(allocator_);
            auto written = Describe(view, graph, node, words);
            if (written) {
                written = words.text.Add(words.name.View());
            }

            const nodegraph::RegisteredNodeType* type =
                sources_.registry.FindNodeType(view.Document().domain, node.type);
            if (written && type != nullptr) {
                written = words.text.Add(type->descriptor.menu.displayName);
            }

            if (written) {
                written =
                    words.text.Add(FindNodeBubble(pointer.Value()->layout, graph.id, node.id));
            }

            if (!written) {
                return written;
            }

            if (terms.Matches(words.text)) {
                out.matches = true;
                return Result<void>::Success();
            }

            auto called = CalledFunction(node);
            if (!called) {
                if (called.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(called.Error());
                }

                // 속성을 읽지 못하는 노드는 Describe가 알렸다.
                continue;
            }

            if (called.Value().IsNull()) {
                continue;
            }

            if (auto kept = out.calls.TryPushBack(called.Value()); !kept) {
                return kept;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
