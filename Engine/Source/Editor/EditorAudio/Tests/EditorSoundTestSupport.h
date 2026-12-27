#pragma once

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"

#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/DialogueContextMapping.generated.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/DialogueLine.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <Audio/AudioFormat.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphValidation.h>
#include <Object/ModuleRegistration.h>
#include <ObjectSerialization/StructRecord.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <SoundGraph/SoundGraphModuleTypes.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <TestSupport/Test.h>

// 사운드 미리듣기 시험 장면이다(Docs/Design/AudioSystem 3.60.5절): 디스크 임시 프로젝트의 셸 에셋
// 세션에 clip·대사·그래프·Patch를 만들어 저장한다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor_sound_test {

using namespace rocks::editor_session_test;

inline constexpr uint64 ClickId = 3601;
inline constexpr uint64 LongId = 3602;
inline constexpr uint64 LineId = 3603;
inline constexpr uint64 GraphId = 3604;
inline constexpr uint64 PatchId = 3605;
inline constexpr uint64 InnerPatchId = 3606;
inline constexpr uint64 BankId = 3607;
inline constexpr StringView ClickPath = "/Game/Sounds/Click";
inline constexpr StringView LongPath = "/Game/Sounds/Long";
inline constexpr StringView LinePath = "/Game/Sounds/Line";
inline constexpr StringView GraphPath = "/Game/Sounds/Graph";
inline constexpr StringView PatchPath = "/Game/Sounds/Patch";
inline constexpr StringView InnerPatchPath = "/Game/Sounds/InnerPatch";
inline constexpr StringView BankPath = "/Game/Sounds/Bank";
// 짧은 clip은 블록 몇 개로 끝나고, 긴 clip은 시험이 도는 동안 끝나지 않는다.
inline constexpr uint32 ClickFrames = 1024;
inline constexpr uint32 LongFrames = audio::DefaultMixSampleRate * 4;
inline constexpr int16 ClipSample = 8192;
inline constexpr Guid SoundMainGraph{0x534e445052455654ull, 1};
inline constexpr uint64 SoundNodeHigh = 0x534e44504e4f4445ull;

// 오디오 에셋 타입 등록이다. 장면(세션)보다 먼저 만들어 나중에 부순다.
struct SoundTypes {
    explicit SoundTypes(AssetEnv& env) noexcept : modules(env.types, env.allocator) {
        ready = RegisterAudioAssetsTypes(modules).IsOk() && RegisterSoundGraphTypes(modules).IsOk();
    }

    ~SoundTypes() noexcept {
        CHECK(modules.Unregister().IsOk());
    }

    ModuleRegistration modules;
    bool ready = false;
};

struct SoundScene {
    SoundScene(const char* projectTag, const char* engineTag) noexcept
        : types(env), scene(env, projectTag, engineTag), hooks(env.allocator) {
        // 저장이 부르는 Patch를 Build 의존으로 적는다(셸의 에셋 도구 모듈과 같다).
        ready = env.Ready() && types.ready && RegisterSoundGraphAssetHooks(scene.hooks, hooks) &&
                scene.Prepare(env, nullptr) && scene.Open(env);
    }

    EditorPackageSet& Packages() noexcept {
        return scene.session.Packages();
    }

    // path에 T를 만들고 fill(objects, handle, 값)로 채워 저장한 뒤 닫는다.
    template <class T, class Fill>
    bool Make(StringView path, uint64 id, Fill&& fill) noexcept {
        auto logical = ParseLogicalPath(env.allocator, path);
        return logical && Packages().Create(logical.Value(), GeneratedType<T>::Id(), FixedId(id)) &&
               Write<T>(id, fill) && Save(id) && Packages().Close(FixedId(id));
    }

    // 열린 id 패키지의 대표 에셋을 fill로 고치고 바뀌었다고 알린다(저장하지 않는다).
    template <class T, class Fill>
    bool Write(uint64 id, Fill&& fill) noexcept {
        EditorPackageSet& set = Packages();
        ObjectRegistry& objects = set.Registry();
        const ObjectAccessContext access = set.Access();
        const ObjectHandle asset = RepresentativeOf(set, id);
        {
            auto borrowed = objects.ResolveForWrite<T>(access, asset);
            if (!borrowed) {
                return false;
            }

            auto value = borrowed.Value().Get();
            if (!value || !fill(objects, asset, *value.Value())) {
                return false;
            }

            // 창은 노드마다 자리가 있는 문서만 연다.
            if constexpr (requires { value.Value()->layout.graphs; }) {
                if (!PlaceNodes(value.Value()->document, value.Value()->layout)) {
                    return false;
                }
            }
        }

        return set.MarkDirty(FixedId(id)).IsOk();
    }

    bool Save(uint64 id) noexcept {
        auto scope = scene.session.BeginWrite();
        return scope && Packages().Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{});
    }

    // 저장하지 않은 편집을 저장하고 닫는다.
    bool SaveAndClose(uint64 id) noexcept {
        return Save(id) && Packages().Close(FixedId(id));
    }

    // frames 길이의 모노 16비트 clip이다(원본 bulk까지 든다).
    bool MakeClip(StringView path, uint64 id, uint32 frames, bool looping = false) noexcept {
        return Make<SoundClip>(
            path, id, [&](ObjectRegistry&, ObjectHandle, SoundClip& clip) noexcept {
                Array<uint8> bytes(env.allocator);
                if (!bytes.TryResize(usize{frames} * 2)) {
                    return false;
                }

                for (uint32 frame = 0; frame < frames; ++frame) {
                    bytes[usize{frame} * 2] = static_cast<uint8>(ClipSample & 0xFF);
                    bytes[usize{frame} * 2 + 1] = static_cast<uint8>(ClipSample >> 8);
                }

                auto bulk = Packages().StageBulk(FixedId(id), rocks::Move(bytes));
                if (!bulk) {
                    return false;
                }

                clip.source.format = SoundSourceStorage::Int16;
                clip.source.bulk = bulk.Value();
                clip.channelCount = 1;
                clip.sampleRate = audio::DefaultMixSampleRate;
                clip.frameCount = frames;
                clip.looping = looping;
                return true;
            });
    }

    // clips마다 문맥 하나인 대사 줄이다(0이면 음성 없는 문맥). clip 패키지는 잠깐 열었다 닫는다.
    bool MakeLine(std::initializer_list<uint64> clips) noexcept {
        for (const uint64 clip : clips) {
            if (clip != 0 && !Packages().Open(FixedId(clip))) {
                return false;
            }
        }

        const bool made = Make<DialogueLine>(
            LinePath, LineId,
            [&](ObjectRegistry& objects, ObjectHandle handle, DialogueLine& line) noexcept {
                for (const uint64 clip : clips) {
                    auto index = objects.AddElement(objects.OwnerAccess(), handle, line.contexts);
                    if (!index) {
                        return false;
                    }

                    if (clip != 0 && !objects.SetElementReference(
                                         objects.OwnerAccess(), handle, line.contexts,
                                         index.Value(), line.contexts[index.Value()].clip,
                                         RepresentativeOf(Packages(), clip))) {
                        return false;
                    }
                }

                return true;
            });
        return made && CloseAll();
    }

    // 열린 패키지를 모두 닫는다.
    bool CloseAll() noexcept {
        while (Packages().Count() != 0) {
            if (!Packages().Close(Packages().At(Packages().Count() - 1).id)) {
                return false;
            }
        }

        return true;
    }

    Name Intern(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    template <class S>
    Array<uint8> Record(const S& value) noexcept {
        auto lease = env.types.AcquireValueType(GeneratedType<S>::Id(), TypeKind::Struct);
        if (!lease) {
            return Array<uint8>(env.allocator);
        }

        auto saved = SaveStructRecord(env.allocator, Packages().Registry(), Packages().Access(),
                                      lease.Value(), &value);
        return saved ? rocks::Move(saved.Value()) : Array<uint8>(env.allocator);
    }

    Allocator& ObjectAllocator() noexcept {
        return Packages().Registry().ObjectAllocator();
    }

    // 모든 노드를 문서 순서대로 가로로 늘어놓는다.
    static bool PlaceNodes(const nodegraph::GraphDocument& document,
                           nodegraph::GraphDocumentLayout& layout) noexcept {
        constexpr float NodeSpacing = 300.0f;
        Allocator& allocator = layout.graphs.GetAllocator();
        layout.graphs.Clear();
        for (const nodegraph::Graph& graph : document.graphs) {
            nodegraph::GraphLayout placed(allocator);
            placed.graph = graph.id;
            for (const nodegraph::GraphNode& node : graph.nodes) {
                nodegraph::NodeLayout at(allocator);
                at.node = node.id;
                at.position = {static_cast<float>(placed.nodes.Size()) * NodeSpacing, 0.0f};
                if (!placed.nodes.TryPushBack(rocks::Move(at))) {
                    return false;
                }
            }

            if (!layout.graphs.TryPushBack(rocks::Move(placed))) {
                return false;
            }
        }

        return true;
    }

    // 문서를 주 그래프 하나(build가 노드·간선을 채운다)로 다시 만든다.
    template <class Build>
    bool Fill(nodegraph::GraphDocument& document, Build&& build) noexcept {
        Allocator& allocator = document.graphs.GetAllocator();
        document.graphs.Clear();
        document.domain = Intern(soundgraph::SoundGraphDomainName);
        document.mainGraph = SoundMainGraph;
        nodegraph::Graph main(allocator);
        main.id = SoundMainGraph;
        return build(main) && document.graphs.TryPushBack(rocks::Move(main)) &&
               nodegraph::CanonicalizeGraphDocument(document, nullptr, env.names, env.allocator);
    }

    bool AddNode(nodegraph::Graph& main, uint64 low, StringView type,
                 Span<const uint8> properties = {}) noexcept {
        nodegraph::GraphNode node(main.nodes.GetAllocator());
        node.id = Guid{SoundNodeHigh, low};
        node.type = Intern(type);
        node.typeSchemaVersion = soundgraph::SoundDocumentNodeVersion;
        // Clip Player는 속성 Record가 있어야 한다(3.65.2절). 비우면 기본값을 넣는다.
        if (properties.IsEmpty() && type.StartsWith("Sound.ClipPlayer.")) {
            const Array<uint8> defaults = Record(soundgraph::SoundClipPlayerProperties{});
            return !defaults.IsEmpty() && node.properties.bytes.TryAppend(defaults.View()) &&
                   main.nodes.TryPushBack(rocks::Move(node));
        }

        return node.properties.bytes.TryAppend(properties) &&
               main.nodes.TryPushBack(rocks::Move(node));
    }

    bool AddEdge(nodegraph::Graph& main, uint64 from, StringView fromPin, uint64 to,
                 StringView toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = Guid{SoundNodeHigh, from};
        edge.fromPin = Intern(fromPin);
        edge.toNode = Guid{SoundNodeHigh, to};
        edge.toPin = Intern(toPin);
        return main.edges.TryPushBack(edge).IsOk();
    }

    // 더한 순서로 at번째 노드의 입력 기본값이다.
    bool SetDefault(nodegraph::Graph& main, usize at, StringView pin,
                    const soundgraph::SoundPinValue& value) noexcept {
        const Array<uint8> bytes = Record(value);
        nodegraph::PinValueEntry entry(main.nodes.GetAllocator());
        entry.pin = Intern(pin);
        return !bytes.IsEmpty() && entry.value.bytes.TryAppend(bytes.View()) &&
               main.nodes[at].inputDefaults.TryPushBack(rocks::Move(entry));
    }

    // Patch 문서: 1 In → 2 Gain(gain) → 3 Out. inner가 0이 아니면 그 Patch를 부르는 핀 없는 호출
    // 노드 4도 둔다(중첩).
    bool FillPatch(nodegraph::GraphDocument& document, float gain, uint64 inner = 0) noexcept {
        soundgraph::SoundGraphInputProperties input(ObjectAllocator());
        soundgraph::SoundGraphOutputProperties output(ObjectAllocator());
        soundgraph::SoundPatchProperties call(ObjectAllocator());
        soundgraph::SoundPinValue value(ObjectAllocator());
        value.floatValue = gain;
        call.patch = FixedId(inner);
        if (!input.name.TryAssign("In") || !output.name.TryAssign("Out")) {
            return false;
        }

        return Fill(document, [&](nodegraph::Graph& main) noexcept {
            return AddNode(main, 1, "Sound.Input.Audio", Record(input).View()) &&
                   AddNode(main, 2, "Sound.Gain") &&
                   AddNode(main, 3, "Sound.ValueOutput.Audio", Record(output).View()) &&
                   (inner == 0 || AddNode(main, 4, "Sound.Patch", Record(call).View())) &&
                   AddEdge(main, 1, "Value", 2, "In") && AddEdge(main, 2, "Out", 3, "Value") &&
                   SetDefault(main, 1, "Gain", value);
        });
    }

    bool MakePatch(StringView path, uint64 id, float gain, uint64 inner = 0) noexcept {
        return Make<SoundGraphPatch>(
            path, id, [&](ObjectRegistry&, ObjectHandle, SoundGraphPatch& patch) noexcept {
                return FillPatch(patch.document, gain, inner);
            });
    }

    // 그래프 문서: 1 OnPlay → 2 Clip Player(Click) → 3 Patch(In → Out) → 4 출력. output이
    // 거짓이면 출력 노드가 없다(컴파일 오류). clipId는 재생할 clip이다.
    bool FillGraph(nodegraph::GraphDocument& document, bool output,
                   uint64 clipId = ClickId) noexcept {
        soundgraph::SoundPatchProperties call(ObjectAllocator());
        soundgraph::SoundPatchPin in(ObjectAllocator());
        soundgraph::SoundPatchPin out(ObjectAllocator());
        soundgraph::SoundPinValue clip(ObjectAllocator());
        clip.clipAsset = FixedId(clipId);
        call.patch = FixedId(PatchId);
        in.type = static_cast<int32>(soundgraph::SoundPinType::Audio);
        out.type = static_cast<int32>(soundgraph::SoundPinType::Audio);
        if (!in.name.TryAssign("In") || !out.name.TryAssign("Out") ||
            !call.inputs.TryPushBack(rocks::Move(in)) ||
            !call.outputs.TryPushBack(rocks::Move(out))) {
            return false;
        }

        return Fill(document, [&](nodegraph::Graph& main) noexcept {
            const bool ok = AddNode(main, 1, "Sound.OnPlay") &&
                            AddNode(main, 2, "Sound.ClipPlayer.Mono") &&
                            AddNode(main, 3, "Sound.Patch", Record(call).View()) &&
                            AddEdge(main, 1, "On Play", 2, "Play") &&
                            AddEdge(main, 2, "Out 0", 3, "In") && SetDefault(main, 1, "Clip", clip);
            return ok && (!output || (AddNode(main, 4, "Sound.Output.Mono") &&
                                      AddEdge(main, 3, "Out", 4, "Out 0") &&
                                      AddEdge(main, 2, "On Finished", 4, "On Finished")));
        });
    }

    // Click clip·안쪽 Patch·Patch·그래프를 만든다(모두 닫힌 채로 끝난다).
    bool MakeGraph() noexcept {
        if (!MakeClip(ClickPath, ClickId, ClickFrames) ||
            !MakePatch(InnerPatchPath, InnerPatchId, 1.0f) ||
            !MakePatch(PatchPath, PatchId, 0.5f, InnerPatchId) ||
            !Packages().Open(FixedId(ClickId))) {
            return false;
        }

        const bool made = Make<SoundGraph>(
            GraphPath, GraphId,
            [&](ObjectRegistry& objects, ObjectHandle handle, SoundGraph& graph) noexcept {
                return FillGraph(graph.document, true) &&
                       objects.AddReference(objects.OwnerAccess(), handle, graph.clips,
                                            RepresentativeOf(Packages(), ClickId));
            });
        return made && CloseAll();
    }

    // 직선 곡선 하나인 bank다. 구운 데이터는 저장하지 않는다(에디터 패키지에는 설정만 있다).
    bool MakeBank() noexcept {
        return Make<WaveTableBank>(
            BankPath, BankId,
            [](ObjectRegistry& objects, ObjectHandle handle, WaveTableBank& bank) noexcept {
                return static_cast<bool>(
                    objects.AddElement(objects.OwnerAccess(), handle, bank.entries));
            });
    }

    // bank와 그 bank를 재생하는 그래프(1 OnPlay → 2 WaveTable Player → 3 출력)를 만든다.
    bool MakeBankGraph() noexcept {
        if (!MakeBank() || !Packages().Open(FixedId(BankId))) {
            return false;
        }

        soundgraph::SoundPinValue value(ObjectAllocator());
        value.waveTableBankAsset = FixedId(BankId);
        const bool made = Make<SoundGraph>(
            GraphPath, GraphId,
            [&](ObjectRegistry& objects, ObjectHandle handle, SoundGraph& graph) noexcept {
                return Fill(graph.document,
                            [&](nodegraph::Graph& main) noexcept {
                                return AddNode(main, 1, "Sound.OnPlay") &&
                                       AddNode(main, 2, "Sound.WaveTablePlayer") &&
                                       AddNode(main, 3, "Sound.Output.Mono") &&
                                       AddEdge(main, 1, "On Play", 2, "Play") &&
                                       AddEdge(main, 2, "Mono Out", 3, "Out 0") &&
                                       SetDefault(main, 1, "Bank", value);
                            }) &&
                       objects.AddReference(objects.OwnerAccess(), handle, graph.waveTableBanks,
                                            RepresentativeOf(Packages(), BankId));
            });
        return made && CloseAll();
    }

    AssetEnv env;
    SoundTypes types;
    SessionScene scene;
    Array<AssetTypeHookRegistration> hooks;
    bool ready = false;
};

} // namespace rocks::editor_sound_test

#endif
