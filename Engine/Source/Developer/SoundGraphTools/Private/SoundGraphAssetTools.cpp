#include <AudioAssets/SoundClip.generated.h>
#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundGraphAssetTools.h>
#include <SoundGraphTools/SoundGraphCompiler.h>

// SoundGraph 에셋 편집·쿠킹 도우미다(Docs/Design/AudioSystem 3.57.18절).
namespace rocks::soundgraph {

namespace {

// record가 schema의 Record면 그 clipAsset을 out에 더한다(다른 schema·빈 Record는 넘긴다).
Result<void> AppendRecordClip(Span<const uint8> record, const TypeSchema& schema,
                              Allocator& allocator, Array<Guid>& out) noexcept {
    if (record.IsEmpty()) {
        return Result<void>::Success();
    }

    auto reader = nodegraph::NodePropertyReader::Open(allocator, record, schema);
    if (!reader) {
        return reader.Error() == ErrorCode::TypeMismatch ? Result<void>::Success()
                                                         : Result<void>::Failure(reader.Error());
    }

    auto clip = reader.Value().ReadGuid("clipAsset", Guid{});
    if (!clip) {
        return Result<void>::Failure(clip.Error());
    }

    if (clip.Value() != Guid{}) {
        if (auto added = out.TryPushBack(clip.Value()); !added) {
            return added;
        }
    }

    // Clip 배열 원소다(3.57.29절).
    auto elements = reader.Value().OpenStructArray("arrayValue",
                                                   GeneratedType<SoundArrayElementValue>::Schema());
    if (!elements) {
        return Result<void>::Failure(elements.Error());
    }

    for (usize index = 0; index < elements.Value().Count(); ++index) {
        auto element = elements.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        auto elementClip = element.Value().ReadGuid("clipAsset", Guid{});
        if (!elementClip) {
            return Result<void>::Failure(elementClip.Error());
        }

        if (elementClip.Value() != Guid{}) {
            if (auto added = out.TryPushBack(elementClip.Value()); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CollectSoundGraphClipIds(const nodegraph::GraphDocument& document,
                                      Allocator& allocator, Array<Guid>& out) noexcept {
    out.Clear();
    const TypeSchema& pinValue = GeneratedType<SoundPinValue>::Schema();
    const TypeSchema& inputProperties = GeneratedType<SoundGraphInputProperties>::Schema();
    const TypeSchema& variableProperties = GeneratedType<SoundVariableProperties>::Schema();
    const TypeSchema& constantProperties = GeneratedType<SoundConstantProperties>::Schema();
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (auto added = AppendRecordClip(node.properties.bytes.View(), constantProperties,
                                              allocator, out);
                !added) {
                return added;
            }

            if (auto added =
                    AppendRecordClip(node.properties.bytes.View(), inputProperties, allocator, out);
                !added) {
                return added;
            }

            if (auto added = AppendRecordClip(node.properties.bytes.View(), variableProperties,
                                              allocator, out);
                !added) {
                return added;
            }

            for (const nodegraph::PinValueEntry& entry : node.inputDefaults) {
                if (auto added =
                        AppendRecordClip(entry.value.bytes.View(), pinValue, allocator, out);
                    !added) {
                    return added;
                }
            }
        }
    }

    algo::Sort(out.View(),
               [](const Guid& left, const Guid& right) noexcept { return GuidLess(left, right); });
    usize kept = 0;
    for (usize index = 0; index < out.Size(); ++index) {
        if (kept == 0 || !(out[kept - 1] == out[index])) {
            out[kept++] = out[index];
        }
    }

    while (out.Size() > kept) {
        (void)out.TryPopBack();
    }

    return Result<void>::Success();
}

Result<void> SoundGraphClipTableIds(const SoundGraph& asset, ObjectRegistry& registry,
                                    const ObjectAccessContext& access, Array<Guid>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(asset.clips.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < asset.clips.Size(); ++index) {
        auto resolved = registry.Resolve<SoundClip>(access, asset.clips[index]);
        if (!resolved || !resolved.Value().Get()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Guid id = resolved.Value().Get().Value()->Id().value;
        if (id == Guid{}) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (void)out.TryPushBack(id);
    }

    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA

Result<SharedPtr<const SoundGraphProgram>>
CompileSoundGraphAsset(const SoundGraph& asset, ObjectRegistry& registry,
                       const ObjectAccessContext& access, const SoundGraphNodeRegistry& nodes,
                       Allocator& allocator, nodegraph::GraphDiagnosticList& diagnostics,
                       Array<uint8>& bytes, bool stripEditorOnly) noexcept {
    using Compiled = Result<SharedPtr<const SoundGraphProgram>>;
    bytes.Clear();
    Array<Guid> clipIds(allocator);
    if (auto table = SoundGraphClipTableIds(asset, registry, access, clipIds); !table) {
        return Compiled::Failure(table.Error());
    }

    const SoundGraphCompileInput input{asset.document, nodes.Registry(), nodes.Catalog(),
                                       nodes.Names(),  clipIds.View(),   asset.Id().value,
                                       stripEditorOnly};
    auto compiled = CompileSoundGraph(input, allocator, diagnostics);
    if (!compiled) {
        return compiled;
    }

    if (auto written = WriteSoundGraphProgram(*compiled.Value(), bytes); !written) {
        return Compiled::Failure(written.Error());
    }

    return compiled;
}

#endif

} // namespace rocks::soundgraph
