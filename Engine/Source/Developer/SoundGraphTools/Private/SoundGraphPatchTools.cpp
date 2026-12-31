#include "SoundGraphPatchInterface.h"
#include "SoundGraphSharedInputs.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphFlatten.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>

// SoundGraph Patch 도구다(Docs/Design/AudioSystem 3.57.46절).
namespace rocks::soundgraph {

namespace patch_interface {

namespace {

// interface 순서 묶음이다(입력 채널 → 이름 입력 → 출력 채널 → 이름 출력).
uint32 PinGroup(const SoundPatchInterfacePin& pin) noexcept {
    return (pin.output ? 2u : 0u) + (pin.named ? 1u : 0u);
}

// 같은 노드의 같은 문제는 하나만 남긴다(핀이 여럿인 노드).
Result<void> AddProblem(Array<SoundPatchInterfaceProblem>& problems, SoundGraphDiagnosticCode code,
                        Guid node) noexcept {
    for (const SoundPatchInterfaceProblem& problem : problems) {
        if (problem.code == code && problem.node == node) {
            return Result<void>::Success();
        }
    }

    return problems.TryPushBack(SoundPatchInterfaceProblem{code, node});
}

// 이름 붙은 interface 노드(입력·값 출력)의 이름을 읽는다. 읽지 못하거나 비면 문제를 남기고 빈
// view다.
Result<StringView> ReadPinName(const nodegraph::GraphNode& node, const TypeSchema& schema,
                               SoundGraphDiagnosticCode empty, Allocator& allocator,
                               Array<SoundPatchInterfaceProblem>& problems) noexcept {
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator, node.properties.bytes.View(), schema);
    if (!reader && reader.Error() == ErrorCode::OutOfMemory) {
        return Result<StringView>::Failure(ErrorCode::OutOfMemory);
    }

    auto name = reader ? reader.Value().ReadText("name")
                       : Result<StringView>::Failure(ErrorCode::InvalidArgument);
    const SoundGraphDiagnosticCode code =
        !name ? SoundGraphDiagnosticCode::InvalidProperties : empty;
    if (!name || name.Value().IsEmpty()) {
        auto added = AddProblem(problems, code, node.id);
        return added ? Result<StringView>::Success(StringView())
                     : Result<StringView>::Failure(added.Error());
    }

    return name;
}

} // namespace

Result<void> AppendNodes(Span<const nodegraph::GraphNode> nodes, const SoundGraphCatalog& catalog,
                         NamePool& names, Allocator& allocator, Array<SoundPatchInterfacePin>& pins,
                         Array<SoundPatchInterfaceProblem>& problems) noexcept {
    const auto push = [&](StringView keyText, SoundPinType type, bool output, Guid node,
                          StringView pinText, uint32 channel, bool named) noexcept {
        auto key = names.TryIntern(keyText);
        auto pin = names.TryIntern(pinText);
        if (!key || !pin) {
            return Result<void>::Failure(!key ? key.Error() : pin.Error());
        }

        SoundPatchInterfacePin entry;
        entry.key = key.Value();
        entry.type = type;
        entry.output = output;
        entry.node = node;
        entry.pin = pin.Value();
        entry.channel = channel;
        entry.named = named;
        entry.name = keyText;
        return pins.TryPushBack(entry);
    };

    for (const nodegraph::GraphNode& node : nodes) {
        const SoundDocumentNodeType* type = catalog.Find(node.type);
        if (type == nullptr) {
            continue;
        }

        Result<void> added = Result<void>::Success();
        switch (type->role) {
        case SoundDocumentRole::Input:
        case SoundDocumentRole::ValueOutput: {
            const bool output = type->role == SoundDocumentRole::ValueOutput;
            auto name = ReadPinName(node,
                                    output ? GeneratedType<SoundGraphOutputProperties>::Schema()
                                           : GeneratedType<SoundGraphInputProperties>::Schema(),
                                    output ? SoundGraphDiagnosticCode::EmptyOutputName
                                           : SoundGraphDiagnosticCode::EmptyInputName,
                                    allocator, problems);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (!name.Value().IsEmpty()) {
                added = push(name.Value(), type->valueType, output, node.id,
                             output ? SoundValueOutputPinName : SoundInputValuePinName, 0, true);
                if (added && !output) {
                    pins[pins.Size() - 1].properties = node.properties.bytes.View();
                }
            }

            break;
        }
        case SoundDocumentRole::InputFormat:
        case SoundDocumentRole::Output: {
            const bool output = type->role == SoundDocumentRole::Output;
            for (uint32 channel = 0; channel < audio::ChannelCount(type->format) && added;
                 ++channel) {
                const StringView pin = output ? SoundOutputChannelPinNames[channel]
                                              : SoundInputChannelPinNames[channel];
                added = push(pin, SoundPinType::Audio, output, node.id, pin, channel, false);
            }

            break;
        }
        default:
            break;
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

SoundGraphDiagnosticCode CodeOf(nodegraph::FlattenProblemKind kind) noexcept {
    switch (kind) {
    case nodegraph::FlattenProblemKind::Disabled:
        return SoundGraphDiagnosticCode::CollapsedDisabled;
    case nodegraph::FlattenProblemKind::MultipleEdges:
        return SoundGraphDiagnosticCode::CollapsedMultipleEdges;
    case nodegraph::FlattenProblemKind::Loop:
        return SoundGraphDiagnosticCode::Cycle;
    case nodegraph::FlattenProblemKind::TooDeep:
    case nodegraph::FlattenProblemKind::None:
        break;
    }

    return SoundGraphDiagnosticCode::CollapsedTooDeep;
}

Result<void> Finish(Array<SoundPatchInterfacePin>& pins,
                    Array<SoundPatchInterfaceProblem>& problems) noexcept {
    // 입력 형식 노드가 둘 이상이면 모두 DuplicateInputFormat이다(3.68.1절). 핀은 id가 가장 작은
    // 노드의 것만 남긴다.
    Guid format{};
    uint32 formats = 0;
    for (const SoundPatchInterfacePin& pin : pins) {
        if (!pin.output && !pin.named && pin.channel == 0) {
            format = formats == 0 || GuidLess(pin.node, format) ? pin.node : format;
            ++formats;
        }
    }

    usize kept = 0;
    for (usize index = 0; index < pins.Size(); ++index) {
        const SoundPatchInterfacePin pin = pins[index];
        const bool channelInput = !pin.output && !pin.named;
        if (channelInput && formats > 1) {
            if (auto added =
                    AddProblem(problems, SoundGraphDiagnosticCode::DuplicateInputFormat, pin.node);
                !added) {
                return added;
            }
        }

        if (!channelInput || pin.node == format) {
            pins[kept++] = pin;
        }
    }

    while (pins.Size() > kept) {
        (void)pins.TryPopBack();
    }

    algo::Sort(pins.View(), [](const SoundPatchInterfacePin& left,
                               const SoundPatchInterfacePin& right) noexcept {
        if (PinGroup(left) != PinGroup(right)) {
            return PinGroup(left) < PinGroup(right);
        }

        if (left.channel != right.channel) {
            return left.channel < right.channel;
        }

        const int32 order = nodegraph::CompareNameText(left.name, right.name);
        return order != 0 ? order < 0 : GuidLess(left.node, right.node);
    });

    // 핀 키는 입력·출력 전체에서 유일해야 한다(노드 하나의 핀 키). 겹친 노드 모두의
    // 문제다(3.68.1절).
    kept = 0;
    for (usize index = 0; index < pins.Size(); ++index) {
        // 이름 붙은 핀은 그 쪽 채널 핀 이름(입력 `In i`·출력 `Out i`)을 쓰지 못한다 — 사본의 `Out
        // 0`부터 이어지는 Audio 핀이 늘 채널 핀이어야 형식으로 읽힌다(3.57.46절 f9b2, 개정 155).
        // 잘못은 그 핀에만 있으므로 겹침보다 먼저 본다(채널 핀의 노드에는 내지 않는다).
        const StringView* reserved =
            pins[index].output ? SoundOutputChannelPinNames : SoundInputChannelPinNames;
        bool clash = false;
        for (uint32 channel = 0; pins[index].named && channel < audio::MaxOutputChannels && !clash;
             ++channel) {
            clash = pins[index].name == reserved[channel];
        }

        for (usize earlier = 0; earlier < kept && !clash; ++earlier) {
            clash = pins[earlier].key == pins[index].key;
            if (!clash) {
                continue;
            }

            if (auto added = AddProblem(problems, SoundGraphDiagnosticCode::PatchPinNameClash,
                                        pins[earlier].node);
                !added) {
                return added;
            }
        }

        if (clash) {
            if (auto added = AddProblem(problems, SoundGraphDiagnosticCode::PatchPinNameClash,
                                        pins[index].node);
                !added) {
                return added;
            }

            continue;
        }

        pins[kept++] = pins[index];
    }

    while (pins.Size() > kept) {
        (void)pins.TryPopBack();
    }

    return Result<void>::Success();
}

} // namespace patch_interface

namespace {

const nodegraph::GraphNode* FindDocumentNode(const nodegraph::GraphDocument& document,
                                             Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return &node;
            }
        }
    }

    return nullptr;
}

// 평탄화한 사본에서 읽은 이름과 입력 속성을 문서 노드의 같은 것으로 바꾼다. 사본은 모으기가
// 끝나면 사라진다.
Result<void> BorrowNamesFromDocument(const nodegraph::GraphDocument& document, Allocator& allocator,
                                     Array<SoundPatchInterfacePin>& pins) noexcept {
    for (SoundPatchInterfacePin& pin : pins) {
        if (!pin.named) {
            continue;
        }

        const nodegraph::GraphNode* node = FindDocumentNode(document, pin.node);
        if (node == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto reader = nodegraph::NodePropertyReader::Open(
            allocator, node->properties.bytes.View(),
            pin.output ? GeneratedType<SoundGraphOutputProperties>::Schema()
                       : GeneratedType<SoundGraphInputProperties>::Schema());
        auto name =
            reader ? reader.Value().ReadText("name") : Result<StringView>::Failure(reader.Error());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        pin.name = name.Value();
        if (!pin.output) {
            pin.properties = node->properties.bytes.View();
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CollectSoundGraphPatchInterface(const nodegraph::GraphDocument& document,
                                             const SoundGraphCatalog& catalog, NamePool& names,
                                             Allocator& allocator,
                                             Array<SoundPatchInterfacePin>& pins,
                                             Array<SoundPatchInterfaceProblem>& problems) noexcept {
    pins.Clear();
    problems.Clear();
    const nodegraph::Graph* main = nullptr;
    for (const nodegraph::Graph& graph : document.graphs) {
        main = graph.id == document.mainGraph ? &graph : main;
    }

    if (main == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 컴파일과 같은 그래프(하위 그래프를 평탄화한 주 그래프)를 본다 — 참조되지 않는 하위 그래프의
    // interface 노드는 interface가 아니다.
    nodegraph::Graph flat(allocator);
    Array<nodegraph::FlattenedNodeOwner> owners(allocator);
    Array<nodegraph::FlattenProblem> collapsed(allocator);
    auto flattened =
        nodegraph::FlattenCollapsedGraphs(document, *main, names, flat, owners, collapsed);
    if (!flattened) {
        return Result<void>::Failure(flattened.Error());
    }

    for (const nodegraph::FlattenProblem& problem : collapsed) {
        if (auto added = problems.TryPushBack(
                SoundPatchInterfaceProblem{patch_interface::CodeOf(problem.kind), problem.node});
            !added) {
            return added;
        }
    }

    if (!collapsed.IsEmpty()) {
        return Result<void>::Success();
    }

    // 같은 입력을 여러 곳에 둔 노드는 핀 하나다(3.60a.7절).
    const nodegraph::Graph& seen = flattened.Value() ? flat : *main;
    Array<SharedInput> shared(allocator);
    auto merged = MergeSharedInputs(seen, flattened.Value(), catalog, allocator, flat, &shared);
    if (!merged) {
        return Result<void>::Failure(merged.Error());
    }

    const nodegraph::Graph& graph = merged.Value() ? flat : *main;
    if (auto appended = patch_interface::AppendNodes(graph.nodes.View(), catalog, names, allocator,
                                                     pins, problems);
        !appended) {
        return appended;
    }

    if (auto finished = patch_interface::Finish(pins, problems); !finished) {
        return finished;
    }

    // 합쳐 없앤 입력 노드도 남은 노드와 같은 문제다.
    const usize found = problems.Size();
    for (const SharedInput& each : shared) {
        for (usize index = 0; index < found; ++index) {
            const SoundPatchInterfaceProblem problem = problems[index];
            if (!(problem.node == each.kept)) {
                continue;
            }

            if (auto added =
                    problems.TryPushBack(SoundPatchInterfaceProblem{problem.code, each.removed});
                !added) {
                return added;
            }
        }
    }

    return merged.Value() ? BorrowNamesFromDocument(document, allocator, pins)
                          : Result<void>::Success();
}

SoundGraphPatchSources::SoundGraphPatchSources(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

Result<void> SoundGraphPatchSources::Add(Guid asset, StringView name,
                                         const nodegraph::GraphDocument& document) noexcept {
    if (asset == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(asset) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    if (auto assigned = entry.name.TryAssign(name); !assigned) {
        return assigned;
    }

    if (auto cloned = nodegraph::CloneGraphDocument(document, entry.document); !cloned) {
        return cloned;
    }

    entry.source = SoundGraphPatchSource{asset, entry.name.View(), &entry.document};
    return entries_.TryPushBack(Move(made.Value()));
}

#if ROCKS_WITH_EDITOR_DATA

Result<void> SoundGraphPatchSources::Gather(Span<const Guid> roots, ObjectRegistry& registry,
                                            const ObjectAccessContext& access,
                                            CookDependencyOpener* opener, const AssetIndex* index,
                                            AssetDiagnostic* failure) noexcept {
    if (opener == nullptr) {
        return Result<void>::Success();
    }

    // opener 밖 오류의 실패 진단(코드 없음 — 오류만)이다.
    const auto fail = [&](ErrorCode error) noexcept {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->error = error;
        }

        return Result<void>::Failure(error);
    };

    Array<Guid> pending(allocator_);
    Array<Guid> nested(allocator_);
    if (auto appended = pending.TryAppend(roots); !appended) {
        return fail(appended.Error());
    }

    while (!pending.IsEmpty()) {
        const Guid id = pending[pending.Size() - 1];
        (void)pending.TryPopBack();
        if (id == Guid{} || Find(id) != nullptr) {
            continue;
        }

        AssetDiagnostic opened;
        auto package = opener->Open(AssetId{id}, &opened);
        if (!package) {
            if (package.Error() == ErrorCode::NotFound) {
                continue;
            }

            if (failure != nullptr) {
                *failure = opened;
                failure->error =
                    failure->error == ErrorCode::None ? package.Error() : failure->error;
            }

            return Result<void>::Failure(package.Error());
        }

        auto asset = registry.FindChild(access, package.Value(), "");
        if (!asset) {
            if (asset.Error() == ErrorCode::NotFound) {
                continue;
            }

            return fail(asset.Error());
        }

        auto type = registry.AcquireType(access, asset.Value());
        if (!type) {
            return fail(type.Error());
        }

        if (type.Value().Id() != TypeIdOf<SoundGraphPatch>()) {
            continue;
        }

        // 이름은 색인의 논리 경로, 없으면 id 표기다.
        const AssetIndexEntry* entry = nullptr;
        if (index != nullptr) {
            auto found = index->FindById(AssetId{id});
            entry = found ? found.Value() : nullptr;
        }

        auto name = entry != nullptr ? TryFormat(allocator_, "{}", entry->path.View())
                                     : TryFormat(allocator_, "{}", id);
        if (!name) {
            return fail(name.Error());
        }

        {
            auto borrowed = registry.Resolve<SoundGraphPatch>(access, asset.Value());
            if (!borrowed) {
                return fail(borrowed.Error());
            }

            auto pointer = borrowed.Value().Get();
            if (!pointer) {
                return fail(pointer.Error());
            }

            if (auto added = Add(id, name.Value().View(), pointer.Value()->document); !added) {
                return fail(added.Error());
            }
        }

        if (auto collected = CollectSoundGraphPatchIds(*Find(id)->document, allocator_, nested);
            !collected) {
            return fail(collected.Error());
        }

        if (auto appended = pending.TryAppend(nested.View()); !appended) {
            return fail(appended.Error());
        }
    }

    return Result<void>::Success();
}

#endif

const SoundGraphPatchSource* SoundGraphPatchSources::Find(Guid asset) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->source.asset == asset) {
            return &entry->source;
        }
    }

    return nullptr;
}

} // namespace rocks::soundgraph
