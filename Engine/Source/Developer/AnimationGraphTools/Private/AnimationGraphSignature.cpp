#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/AnimationReferenceSink.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphAppliedSignature.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <NodeGraph/GraphMigration.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace animation_graph_signature {

// 불린 그래프 하나에서 구한 크기다.
struct CallSize {
    AssetId asset;
    // 이 그래프에서 다시 부르는 깊이다. AnimationMaxCallDepth를 넘지 않는다.
    uint32 depth = 0;
    // 자기를 넣어 끝까지 편 그래프의 수다. AnimationMaxGraphUnits + 1을 넘지 않는다.
    uint32 units = 1;
};

class SignatureReader {
public:
    SignatureReader(ObjectRegistry& registry, const ObjectAccessContext& access,
                    const AnimationDocumentNodeRegistry& nodes, Allocator& allocator,
                    AnimationGraphSignature& out) noexcept
        : registry_(registry), access_(access), nodes_(nodes), catalog_(nodes.Catalog()),
          names_(nodes.Names()), allocator_(allocator), out_(out), open_(allocator),
          visited_(allocator) {
    }

    Result<void> Read(ObjectHandle handle, AssetId caller) noexcept {
        if (auto pushed = open_.TryPushBack(caller); !pushed) {
            return pushed;
        }

        return WithGraph(handle, [&](const AnimationGraph& graph) noexcept {
            for (const AnimationGraphParameter& parameter : graph.parameters) {
                if (auto added = out_.parameters.TryPushBack(
                        AnimationCallValue{parameter.name, parameter.type});
                    !added) {
                    return added;
                }
            }

            nodegraph::GraphDocument migrated(allocator_);
            auto document =
                nodegraph::MigratedGraphDocument(graph.document, nodes_.Registry(), migrated);
            if (!document) {
                return Result<void>::Failure(document.Error());
            }

            if (auto read = ReadInputs(*document.Value()); !read) {
                return read;
            }

            CallSize size;
            auto measured = Measure(graph, *document.Value(), 0, size);
            out_.callDepth = size.depth;
            out_.unitCount = size.units;
            return measured;
        });
    }

private:
    template <typename Fn>
    Result<void> WithGraph(ObjectHandle handle, Fn&& fn) noexcept {
        auto borrowed = registry_.Resolve<AnimationGraph>(access_, handle);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<AnimationGraph*>::Failure(borrowed.Error());
        return value ? fn(static_cast<const AnimationGraph&>(*value.Value()))
                     : Result<void>::Failure(value.Error());
    }

    Result<void> ReadInputs(const nodegraph::GraphDocument& document) noexcept {
        for (const nodegraph::Graph& graph : document.graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                const AnimationNodeType* type = catalog_.Find(node.type);
                if (type == nullptr || type->kind != AnimationNodeKind::InputPose) {
                    continue;
                }

                auto text = ReadAnimationNodeName(node, *type, allocator_);
                auto name =
                    text ? names_.TryIntern(text.Value()) : Result<Name>::Failure(text.Error());
                if (!name && name.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(name.Error());
                }

                if (!name) {
                    continue;
                }

                if (auto added = AddInput(name.Value()); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    // 이름순 자리에 넣는다. 문서의 순서에 따라 결과가 달라지지 않는다.
    Result<void> AddInput(Name name) noexcept {
        if (name.IsNone() || out_.inputs.Contains(name)) {
            return Result<void>::Success();
        }

        if (auto pushed = out_.inputs.TryPushBack(name); !pushed) {
            return pushed;
        }

        for (usize at = out_.inputs.Size() - 1; at > 0; --at) {
            auto order = nodegraph::CompareNames(names_, out_.inputs[at], out_.inputs[at - 1]);
            if (!order) {
                return Result<void>::Failure(order.Error());
            }

            if (order.Value() >= 0) {
                break;
            }

            out_.inputs[at] = out_.inputs[at - 1];
            out_.inputs[at - 1] = name;
        }

        return Result<void>::Success();
    }

    // level은 서명을 읽는 그래프가 0이다. 재생 자료를 읽을 때처럼 깊이와 자기 부르기는 graphs
    // 배열을 따라가고, 같은 그래프는 한 번만 본다. 수는 부르는 노드마다 센다.
    Result<void> Measure(const AnimationGraph& graph, const nodegraph::GraphDocument& document,
                         uint32 level, CallSize& out) noexcept {
        out = CallSize{graph.Id()};
        if (level == AnimationMaxCallDepth) {
            // 서명의 깊이가 이미 상한이다. 더 내려가지 않아도 부르는 쪽이 거부한다.
            return Result<void>::Success();
        }

        if (auto pushed = open_.TryPushBack(graph.Id()); !pushed) {
            return pushed;
        }

        Array<CallSize> called(allocator_);
        for (const ObjectHandle handle : graph.graphs.View()) {
            CallSize size;
            bool found = false;
            auto measured = WithGraph(handle, [&](const AnimationGraph& target) noexcept {
                found = true;
                return MeasureCalled(target, level + 1, size);
            });
            if (!measured && (found || measured.Error() == ErrorCode::OutOfMemory)) {
                return measured;
            }

            // 빈 원소와 없어진 에셋은 그 그래프의 컴파일이 진단한다.
            if (!measured) {
                continue;
            }

            out.depth = math::Max(out.depth, math::Min(size.depth + 1, AnimationMaxCallDepth));
            if (auto pushed = called.TryPushBack(size); !pushed) {
                return pushed;
            }
        }

        (void)open_.TryPopBack();
        if (auto counted = CountUnits(document, called.View(), out.units); !counted) {
            return counted;
        }

        return visited_.TryPushBack(out);
    }

    Result<void> MeasureCalled(const AnimationGraph& target, uint32 level, CallSize& out) noexcept {
        if (open_.Contains(target.Id())) {
            out_.recursive = true;
            out = CallSize{target.Id()};
            return Result<void>::Success();
        }

        for (const CallSize& visited : visited_) {
            if (visited.asset == target.Id()) {
                out = visited;
                return Result<void>::Success();
            }
        }

        nodegraph::GraphDocument migrated(allocator_);
        auto document =
            nodegraph::MigratedGraphDocument(target.document, nodes_.Registry(), migrated);
        return document ? Measure(target, *document.Value(), level, out)
                        : Result<void>::Failure(document.Error());
    }

    // 부르는 노드마다 불린 그래프의 수를 더한다. 같은 그래프를 두 번 부르면 두 번 센다.
    Result<void> CountUnits(const nodegraph::GraphDocument& document, Span<const CallSize> called,
                            uint32& units) noexcept {
        for (const nodegraph::Graph& graph : document.graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                const AnimationNodeType* type = catalog_.Find(node.type);
                if (type == nullptr || type->kind != AnimationNodeKind::CallGraph) {
                    continue;
                }

                auto properties =
                    OpenAnimationNodeProperties(*type, node.properties.bytes.View(), allocator_);
                auto asset = properties ? properties.Value().ReadGuid("graph", Guid{})
                                        : Result<Guid>::Failure(properties.Error());
                if (!asset && asset.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(asset.Error());
                }

                for (const CallSize& size : called) {
                    if (asset && size.asset.value == asset.Value()) {
                        units = math::Min(units + size.units, AnimationMaxGraphUnits + 1);
                    }
                }
            }
        }

        return Result<void>::Success();
    }

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    const AnimationDocumentNodeRegistry& nodes_;
    const AnimationGraphCatalog& catalog_;
    NamePool& names_;
    Allocator& allocator_;
    AnimationGraphSignature& out_;
    // 지금 보고 있는 그래프다. 앞의 것이 뒤의 것을 부른다. 첫 원소는 부르는 쪽이다.
    Array<AssetId> open_;
    // 다 본 그래프다.
    Array<CallSize> visited_;
};

} // namespace animation_graph_signature

Result<void> ReadAnimationGraphSignature(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle graph,
                                         AssetId caller, const AnimationDocumentNodeRegistry& nodes,
                                         Allocator& allocator,
                                         AnimationGraphSignature& out) noexcept {
    out.inputs.Clear();
    out.parameters.Clear();
    out.callDepth = 0;
    out.unitCount = 1;
    out.recursive = false;
    animation_graph_signature::SignatureReader reader(registry, access, nodes, allocator, out);
    return reader.Read(graph, caller);
}

#endif // ROCKS_WITH_EDITOR_DATA

Result<void> UseAppliedAnimationSignature(Span<const AnimationGraphAppliedSignature> applied,
                                          AssetId graph,
                                          AnimationGraphSignature& signature) noexcept {
    for (const AnimationGraphAppliedSignature& entry : applied) {
        if (!(entry.graph == graph)) {
            continue;
        }

        ROCKS_ASSERT(entry.signature != nullptr);
        signature.inputs.Clear();
        signature.parameters.Clear();
        if (auto copied = signature.inputs.TryAppend(entry.signature->inputs.View()); !copied) {
            return copied;
        }

        return signature.parameters.TryAppend(entry.signature->parameters.View());
    }

    return Result<void>::Success();
}

} // namespace rocks
