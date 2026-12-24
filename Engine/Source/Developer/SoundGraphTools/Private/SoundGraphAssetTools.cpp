#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/SignalBus/SignalBus.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundGraphAssetTools.h>
#include <SoundGraphTools/SoundGraphCompiler.h>

// SoundGraph 에셋 편집·쿠킹 도우미다(Docs/Design/AudioSystem 3.57.18절).
namespace rocks::soundgraph {

namespace {

// record가 schema의 값 Record면 그 field 에셋 id(값 칸과 arrayValue 원소 칸 — clipAsset·
// waveTableBankAsset)를 out에 더한다(다른 schema·빈 Record는 넘긴다).
Result<void> AppendRecordAsset(Span<const uint8> record, const TypeSchema& schema, StringView field,
                               Allocator& allocator, Array<Guid>& out) noexcept {
    if (record.IsEmpty()) {
        return Result<void>::Success();
    }

    auto reader = nodegraph::NodePropertyReader::Open(allocator, record, schema);
    if (!reader) {
        return reader.Error() == ErrorCode::TypeMismatch ? Result<void>::Success()
                                                         : Result<void>::Failure(reader.Error());
    }

    auto asset = reader.Value().ReadGuid(field, Guid{});
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    if (asset.Value() != Guid{}) {
        if (auto added = out.TryPushBack(asset.Value()); !added) {
            return added;
        }
    }

    // 배열 원소다(3.57.29절).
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

        auto elementAsset = element.Value().ReadGuid(field, Guid{});
        if (!elementAsset) {
            return Result<void>::Failure(elementAsset.Error());
        }

        if (elementAsset.Value() != Guid{}) {
            if (auto added = out.TryPushBack(elementAsset.Value()); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// id 순으로 정렬하고 중복을 뺀다.
void SortUniqueIds(Array<Guid>& out) noexcept {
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
}

// record가 schema의 Record면 field 이름의 0 아닌 id를 out에 더한다(다른 schema·빈 Record는 넘긴다).
Result<void> AppendRecordIds(Span<const uint8> record, const TypeSchema& schema,
                             Span<const StringView> fields, Allocator& allocator,
                             Array<Guid>& out) noexcept {
    if (record.IsEmpty()) {
        return Result<void>::Success();
    }

    auto reader = nodegraph::NodePropertyReader::Open(allocator, record, schema);
    if (!reader) {
        return reader.Error() == ErrorCode::TypeMismatch ? Result<void>::Success()
                                                         : Result<void>::Failure(reader.Error());
    }

    for (const StringView field : fields) {
        auto id = reader.Value().ReadGuid(field, Guid{});
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (id.Value() != Guid{}) {
            if (auto added = out.TryPushBack(id.Value()); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// 객체 참조 표의 대표 에셋 id를 그 순서로 out에 채운다.
template <typename T>
Result<void> TableIds(const ObjectRefArray<T>& table, ObjectRegistry& registry,
                      const ObjectAccessContext& access, Array<Guid>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(table.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < table.Size(); ++index) {
        auto resolved = registry.Resolve<T>(access, table[index]);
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

// document와 patches가 주는 그 Patch 문서들(중첩 포함, 같은 에셋은 한 번, 찾지 못한 Patch는
// 건너뜀)마다 visit을 부른다(3.57.46절).
template <typename Visit>
Result<void> ForEachSoundDocument(const nodegraph::GraphDocument& document,
                                  const SoundGraphPatchProvider* patches, Allocator& allocator,
                                  Visit&& visit) noexcept {
    if (auto visited = visit(document); !visited) {
        return visited;
    }

    if (patches == nullptr) {
        return Result<void>::Success();
    }

    Array<Guid> pending(allocator);
    Array<Guid> seen(allocator);
    Array<Guid> nested(allocator);
    if (auto collected = CollectSoundGraphPatchIds(document, allocator, pending); !collected) {
        return collected;
    }

    while (!pending.IsEmpty()) {
        const Guid id = pending[pending.Size() - 1];
        (void)pending.TryPopBack();
        bool done = false;
        for (const Guid& earlier : seen) {
            done = done || earlier == id;
        }

        const SoundGraphPatchSource* source = done ? nullptr : patches->Find(id);
        if (source == nullptr || source->document == nullptr) {
            continue;
        }

        if (auto pushed = seen.TryPushBack(id); !pushed) {
            return pushed;
        }

        if (auto visited = visit(*source->document); !visited) {
            return visited;
        }

        if (auto collected = CollectSoundGraphPatchIds(*source->document, allocator, nested);
            !collected) {
            return collected;
        }

        if (auto appended = pending.TryAppend(nested.View()); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// 값 Record(상수·입력·변수 속성, 입력 기본값)의 field 에셋 id 집합을 모은다(Clip·bank 공용).
Result<void> CollectValueAssetIds(const nodegraph::GraphDocument& root, StringView field,
                                  Allocator& allocator, Array<Guid>& out,
                                  const SoundGraphPatchProvider* patches) noexcept {
    out.Clear();
    const TypeSchema& pinValue = GeneratedType<SoundPinValue>::Schema();
    const TypeSchema& inputProperties = GeneratedType<SoundGraphInputProperties>::Schema();
    const TypeSchema& variableProperties = GeneratedType<SoundVariableProperties>::Schema();
    const TypeSchema& constantProperties = GeneratedType<SoundConstantProperties>::Schema();
    auto collected = ForEachSoundDocument(
        root, patches, allocator,
        [&](const nodegraph::GraphDocument& document) noexcept -> Result<void> {
            for (const nodegraph::Graph& graph : document.graphs) {
                for (const nodegraph::GraphNode& node : graph.nodes) {
                    if (auto added = AppendRecordAsset(node.properties.bytes.View(),
                                                       constantProperties, field, allocator, out);
                        !added) {
                        return added;
                    }

                    if (auto added = AppendRecordAsset(node.properties.bytes.View(),
                                                       inputProperties, field, allocator, out);
                        !added) {
                        return added;
                    }

                    if (auto added = AppendRecordAsset(node.properties.bytes.View(),
                                                       variableProperties, field, allocator, out);
                        !added) {
                        return added;
                    }

                    for (const nodegraph::PinValueEntry& entry : node.inputDefaults) {
                        if (auto added = AppendRecordAsset(entry.value.bytes.View(), pinValue,
                                                           field, allocator, out);
                            !added) {
                            return added;
                        }
                    }
                }
            }

            return Result<void>::Success();
        });
    if (!collected) {
        return collected;
    }

    SortUniqueIds(out);
    return Result<void>::Success();
}

} // namespace

Result<void> CollectSoundGraphModulationIds(const nodegraph::GraphDocument& root,
                                            Allocator& allocator, Array<Guid>& modulators,
                                            Array<Guid>& parameters,
                                            const SoundGraphPatchProvider* patches) noexcept {
    constexpr StringView ModulatorFields[] = {"modulatorAsset"};
    constexpr StringView MixFields[] = {"firstAsset", "secondAsset"};
    constexpr StringView ParameterFields[] = {"parameterAsset"};
    modulators.Clear();
    parameters.Clear();
    const TypeSchema& single = GeneratedType<SoundModulatorProperties>::Schema();
    const TypeSchema& mix = GeneratedType<SoundMixModulatorsProperties>::Schema();
    auto collected = ForEachSoundDocument(
        root, patches, allocator,
        [&](const nodegraph::GraphDocument& document) noexcept -> Result<void> {
            for (const nodegraph::Graph& graph : document.graphs) {
                for (const nodegraph::GraphNode& node : graph.nodes) {
                    const Span<const uint8> bytes = node.properties.bytes.View();
                    if (auto added = AppendRecordIds(bytes, single,
                                                     Span<const StringView>(ModulatorFields, 1),
                                                     allocator, modulators);
                        !added) {
                        return added;
                    }

                    if (auto added =
                            AppendRecordIds(bytes, mix, Span<const StringView>(MixFields, 2),
                                            allocator, modulators);
                        !added) {
                        return added;
                    }

                    if (auto added =
                            AppendRecordIds(bytes, mix, Span<const StringView>(ParameterFields, 1),
                                            allocator, parameters);
                        !added) {
                        return added;
                    }
                }
            }

            return Result<void>::Success();
        });
    if (!collected) {
        return collected;
    }

    SortUniqueIds(modulators);
    SortUniqueIds(parameters);
    return Result<void>::Success();
}

Result<void> SoundGraphModulationTableIds(const SoundGraph& asset, ObjectRegistry& registry,
                                          const ObjectAccessContext& access,
                                          Array<Guid>& modulators,
                                          Array<Guid>& parameters) noexcept {
    if (auto filled = TableIds(asset.modulators, registry, access, modulators); !filled) {
        return filled;
    }

    return TableIds(asset.modulationParameters, registry, access, parameters);
}

Result<void> CollectSoundGraphSignalBusIds(const nodegraph::GraphDocument& root,
                                           Allocator& allocator, Array<Guid>& out,
                                           const SoundGraphPatchProvider* patches) noexcept {
    constexpr StringView BusFields[] = {"busAsset"};
    out.Clear();
    const TypeSchema& schema = GeneratedType<SoundSignalBusProperties>::Schema();
    auto collected = ForEachSoundDocument(
        root, patches, allocator,
        [&](const nodegraph::GraphDocument& document) noexcept -> Result<void> {
            for (const nodegraph::Graph& graph : document.graphs) {
                for (const nodegraph::GraphNode& node : graph.nodes) {
                    if (auto added =
                            AppendRecordIds(node.properties.bytes.View(), schema,
                                            Span<const StringView>(BusFields, 1), allocator, out);
                        !added) {
                        return added;
                    }
                }
            }

            return Result<void>::Success();
        });
    if (!collected) {
        return collected;
    }

    SortUniqueIds(out);
    return Result<void>::Success();
}

Result<void> SoundGraphSignalBusTableIds(const SoundGraph& asset, ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         Array<Guid>& out) noexcept {
    return TableIds(asset.signalBuses, registry, access, out);
}

Result<void> CollectSoundGraphClipIds(const nodegraph::GraphDocument& root, Allocator& allocator,
                                      Array<Guid>& out,
                                      const SoundGraphPatchProvider* patches) noexcept {
    return CollectValueAssetIds(root, "clipAsset", allocator, out, patches);
}

Result<void> CollectSoundGraphWaveTableBankIds(const nodegraph::GraphDocument& root,
                                               Allocator& allocator, Array<Guid>& out,
                                               const SoundGraphPatchProvider* patches) noexcept {
    return CollectValueAssetIds(root, "waveTableBankAsset", allocator, out, patches);
}

Result<void> SoundGraphClipTableIds(const SoundGraph& asset, ObjectRegistry& registry,
                                    const ObjectAccessContext& access, Array<Guid>& out) noexcept {
    return TableIds(asset.clips, registry, access, out);
}

Result<void> SoundGraphWaveTableBankTableIds(const SoundGraph& asset, ObjectRegistry& registry,
                                             const ObjectAccessContext& access,
                                             Array<Guid>& out) noexcept {
    return TableIds(asset.waveTableBanks, registry, access, out);
}

#if ROCKS_WITH_EDITOR_DATA

namespace {

Result<SharedPtr<const SoundGraphProgram>>
CompileWithTables(const nodegraph::GraphDocument& document, Guid asset,
                  const SoundGraphReferenceIds& tables, const SoundGraphNodeRegistry& nodes,
                  Allocator& allocator, nodegraph::GraphDiagnosticList& diagnostics,
                  Array<uint8>& bytes, bool stripEditorOnly, const SoundGraphPatchProvider* patches,
                  SoundGraphProbeTable* probes) noexcept {
    bytes.Clear();
    const SoundGraphCompileInput input{.document = document,
                                       .registry = nodes.Registry(),
                                       .catalog = nodes.Catalog(),
                                       .names = nodes.Names(),
                                       .clips = tables.clips.View(),
                                       .asset = asset,
                                       .stripEditorOnly = stripEditorOnly,
                                       .modulators = tables.modulators.View(),
                                       .modulationParameters = tables.modulationParameters.View(),
                                       .signalBuses = tables.signalBuses.View(),
                                       .patches = patches,
                                       .waveTableBanks = tables.waveTableBanks.View(),
                                       .keepNodeKeys = !stripEditorOnly};
    auto compiled = CompileSoundGraph(input, allocator, diagnostics, probes);
    if (!compiled) {
        return compiled;
    }

    if (auto written = WriteSoundGraphProgram(*compiled.Value(), bytes); !written) {
        return Result<SharedPtr<const SoundGraphProgram>>::Failure(written.Error());
    }

    return compiled;
}

} // namespace

Result<SharedPtr<const SoundGraphProgram>> CompileSoundGraphAsset(
    const SoundGraph& asset, ObjectRegistry& registry, const ObjectAccessContext& access,
    const SoundGraphNodeRegistry& nodes, Allocator& allocator,
    nodegraph::GraphDiagnosticList& diagnostics, Array<uint8>& bytes, bool stripEditorOnly,
    const SoundGraphPatchProvider* patches, SoundGraphProbeTable* probes) noexcept {
    bytes.Clear();
    SoundGraphReferenceIds tables(allocator);
    if (auto listed = SoundGraphTableIds(asset, registry, access, tables); !listed) {
        return Result<SharedPtr<const SoundGraphProgram>>::Failure(listed.Error());
    }

    return CompileWithTables(asset.document, asset.Id().value, tables, nodes, allocator,
                             diagnostics, bytes, stripEditorOnly, patches, probes);
}

Result<SharedPtr<const SoundGraphProgram>>
CompileSoundGraphDocument(const nodegraph::GraphDocument& document, Guid asset,
                          const SoundGraphReferenceIds& tables, const SoundGraphNodeRegistry& nodes,
                          Allocator& allocator, nodegraph::GraphDiagnosticList& diagnostics,
                          Array<uint8>& bytes, const SoundGraphPatchProvider* patches,
                          SoundGraphProbeTable* probes) noexcept {
    return CompileWithTables(document, asset, tables, nodes, allocator, diagnostics, bytes, false,
                             patches, probes);
}

#endif

} // namespace rocks::soundgraph
