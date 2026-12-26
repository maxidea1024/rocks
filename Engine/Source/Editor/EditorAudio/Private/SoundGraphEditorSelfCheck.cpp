#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "Analyzers/SoundAnalyzers.h"
#include "Analyzers/SoundSpectrogramView.h"
#include "SoundGraphEditorPreferences.h"
#include "SoundGraphEditorSelfCheck.h"
#include "SoundGraphEditorWindow.h"

#include "EditorAudioLog.h"
#include "Members/SoundGraphMemberRow.h"
#include "Members/SoundGraphMembersView.h"
#include "SoundGraphEditing.h"
#include "SoundPreviewPlayer.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Audio/AudioFormat.h>
#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/AttenuationSettings.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphSessionModel.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphPinValue.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <SoundGraph/SoundGraphTypes.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphSchema.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Commands.h>

// SoundGraph 편집기 창의 셸 self-test 검사다(Docs/Design/AudioSystem 3.60a.4절). 창 명령과 노드
// 메뉴를 사용자와 같은 길로 돌린다.
namespace rocks::editor {

namespace {

// 보기 가운데 판정의 허용 차이다(그래프 단위).
constexpr float CenterTolerance = 1.0f;
// 노드 메뉴에서 고르는 항목이다. 그래프와 Patch 둘 다 쓸 수 있다.
constexpr StringView SelfCheckNode = "Gain";
// 새 그래프에 더하면 오류(출력 둘)가 되는 노드다.
constexpr StringView SelfCheckErrorNode = "Stereo Output";
constexpr StringView SelfCheckErrorCapture = "SoundGraphErrorWindow.ppm";
constexpr StringView SelfCheckMembersCapture = "SoundGraphMembersWindow.ppm";
// 끌어 놓을 clip과 놓을 노드다.
constexpr StringView SelfCheckClipPath = "/Game/SelfTest/SC_SelfTestClip";
// clip이 쓰는 감쇠와 그 안쪽 반경, 바깥까지의 거리(cm)다. 레벨 viewport 검사가 이 clip을 놓아 화면
// 안에 드는 감쇠 선을 본다(RocksStrata 42.10절 8).
constexpr StringView SelfCheckAttenuationPath = "/Game/SelfTest/AT_SelfTestAttenuation";
constexpr float SelfCheckAttenuationRadius = 60.0f;
constexpr float SelfCheckAttenuationFalloff = 90.0f;
constexpr StringView SelfCheckClipNode = "Clip Player (Mono)";
constexpr StringView SelfCheckDropMenuCapture = "SoundGraphDropMenuWindow.ppm";
constexpr StringView SelfCheckDropCapture = "SoundGraphDropWindow.ppm";
constexpr uint32 SelfCheckClipFrames = 1024;
// 재생 화면에 쓰는 발진기와 그 주파수(Hz), 출력 앞 이득(-40 dB)이다. 검사가 장치로 소리를 내지
// 않게 들리지 않는 높이로 하고, 스피커가 크게 움직이지 않게 줄인다.
constexpr StringView SelfCheckToneNode = "Sine (Wavetable)";
// 새 그래프의 기본 출력이다.
constexpr StringView SelfCheckOutputType = "Sound.Output.Mono";
constexpr double SelfCheckToneFrequency = 5.0;
constexpr double SelfCheckToneGain = 0.01;
constexpr StringView SelfCheckPlayingCapture = "SoundGraphPlayingWindow.ppm";
constexpr StringView SelfCheckAnalyzersCapture = "SoundGraphAnalyzersWindow.ppm";
constexpr StringView SelfCheckMoreAnalyzersCapture = "SoundGraphMoreAnalyzersWindow.ppm";
// 분석기 화면에 넣는 사인파 둘(왼쪽 -6 dB, 오른쪽 -12 dB)이다. 오른쪽은 끝으로 갈수록 높아진다.
// 소리로 내지 않는다.
constexpr uint32 SelfCheckAnalyzerRate = 48000;
constexpr uint32 SelfCheckAnalyzerFrames = SelfCheckAnalyzerRate * 5;
constexpr float SelfCheckLeftHertz = 440.0f;
constexpr float SelfCheckRightHertz = 2640.0f;
// 연결선에 세기가 보이기를 기다리는 상한이다. 판정은 상태로 하고 끝나지 않을 때만 쓴다.
constexpr double SelfCheckPlayingLimitSeconds = 120.0;
// 놓는 점과 노드 사이의 간격이다(그래프 단위).
constexpr float SelfCheckDropGap = 48.0f;

// 검사하는 동안 OS 클립보드를 대신하는 글이다. 함수가 값을 받지 않아 지역 글을 여기로 가리킨다.
String* selfCheckClipboard = nullptr;

Result<void> ReadSelfCheckClipboard(String& output) noexcept {
    return selfCheckClipboard != nullptr ? output.TryAppend(selfCheckClipboard->View())
                                         : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> WriteSelfCheckClipboard(StringView text) noexcept {
    return selfCheckClipboard != nullptr ? selfCheckClipboard->TryAssign(text)
                                         : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> FillSelfCheckAttenuation(const AssetCreateInitArgs& args) noexcept {
    auto borrowed = args.packages.Registry().ResolveForWrite<AttenuationSettings>(
        args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto settings = borrowed.Value().Get();
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    settings.Value()->shapeExtents = Vec3(SelfCheckAttenuationRadius, 0.0f, 0.0f);
    settings.Value()->falloffDistance = SelfCheckAttenuationFalloff;
    return Result<void>::Success();
}

// 감쇠 에셋 attenuation을 쓰는 소리 없는 짧은 모노 clip을 채운다. 만든 에셋은 닫히므로 감쇠를
// 여기서 다시 열고, 부르는 쪽이 clip을 저장한 뒤 닫는다.
Result<void> FillSelfCheckClip(const AssetCreateInitArgs& args, AssetId attenuation,
                               Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    if (auto sized = bytes.TryResize(usize{SelfCheckClipFrames} * sizeof(int16)); !sized) {
        return sized;
    }

    for (uint8& byte : bytes) {
        byte = 0;
    }

    auto bulk = args.packages.StageBulk(args.asset, Move(bytes));
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    auto opened = args.packages.Open(attenuation);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto settings =
        args.packages.Registry().FindChild(args.packages.Access(), opened.Value(), StringView());
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    auto borrowed =
        args.packages.Registry().ResolveForWrite<SoundClip>(args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto clip = borrowed.Value().Get();
    if (!clip) {
        return Result<void>::Failure(clip.Error());
    }

    clip.Value()->source.format = SoundSourceStorage::Int16;
    clip.Value()->source.bulk = bulk.Value();
    clip.Value()->channelCount = 1;
    clip.Value()->sampleRate = audio::DefaultMixSampleRate;
    clip.Value()->frameCount = SelfCheckClipFrames;
    return args.packages.Registry().SetReference(args.packages.Access(), args.object,
                                                 clip.Value()->attenuation, settings.Value());
}

bool SamePositions(const Array<Vec2>& left, const Array<Vec2>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (!(left[at] == right[at])) {
            return false;
        }
    }

    return true;
}

} // namespace

bool SoundGraphEditorWindow::CountNodes(usize& count) const noexcept {
    count = 0;
    auto read = canvas_->Model()->Read();
    if (!read) {
        return false;
    }

    const Guid shown = canvas_->Graph();
    for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
        if (graph.id == shown) {
            count = graph.nodes.Size();
            return true;
        }
    }

    return false;
}

bool SoundGraphEditorWindow::ReadPositions(Array<Vec2>& positions) const noexcept {
    positions.Clear();
    auto read = canvas_->Model()->Read();
    if (!read) {
        return false;
    }

    for (const nodegraph::GraphLayout& graph : read.Value().Layout().graphs) {
        for (const nodegraph::NodeLayout& node : graph.nodes) {
            if (!positions.TryPushBack(node.position)) {
                return false;
            }
        }
    }

    return true;
}

bool SoundGraphEditorWindow::AddNodeFromMenu(StringView displayName) noexcept {
    const Vec2 center = canvas_->View().PanelToGraph(canvas_->GetGeometry().size * 0.5f);
    return canvas_->OpenActionMenu(center, {}).IsOk() && ChooseMenuNode(displayName);
}

bool SoundGraphEditorWindow::ChooseMenuNode(StringView displayName) noexcept {
    GraphActionMenu* menu = canvas_->OpenedActionMenu();
    for (usize at = 0; menu != nullptr && at < menu->EntryCount(); ++at) {
        if (menu->EntryAt(at).displayName == displayName) {
            return menu->ChooseEntry(at);
        }
    }

    canvas_->CloseActionMenu();
    return false;
}

Vec2 SoundGraphEditorWindow::SelfCheckFreeSpot() const noexcept {
    Vec2 spot(0.0f, 0.0f);
    auto read = canvas_->Model()->Read();
    const nodegraph::Graph* graph =
        read ? read.Value().View().FindGraph(canvas_->Graph()) : nullptr;
    for (usize at = 0; graph != nullptr && at < graph->nodes.Size(); ++at) {
        if (const auto bounds = canvas_->NodeBounds(graph->nodes[at].id)) {
            spot.y = math::Max(spot.y, bounds->max.y + SelfCheckDropGap);
        }
    }

    return spot;
}

bool SoundGraphEditorWindow::SelfCheckDropClip(AssetId clip, bool setValue) noexcept {
    // 장식을 만들지 않아 글자 모양기는 필요 없다.
    auto drag =
        SharedPtr<AssetDragOperation>::TryMake(allocator_, allocator_, SharedPtr<ui::TextShaper>());
    const AssetDragItem items[] = {
        {.path = SelfCheckClipPath, .asset = clip, .type = ObjectTypeIdOf<SoundClip>()}};
    if (!drag || !drag.Value()->Initialize(items, Invariant("SC_SelfTestClip"))) {
        return false;
    }

    const Vec2 local = canvas_->View().GraphToPanel(SelfCheckFreeSpot());
    ui::KeyChord keys;
    keys.shift = setValue;
    const ui::DragEvent event{
        .pointer = {ui::PointerEventType::Move, canvas_->GetGeometry().render.Apply(local)},
        .modifiers = keys,
        .operation = drag.Value()};
    return canvas_->OnDragOver(event) == ui::DragOverReply::Accept && canvas_->OnDrop(event) &&
           canvas_->OpenedActionMenu() != nullptr;
}

bool SoundGraphEditorWindow::SelfCheckDrop(const PanelSelfCheckContext& context) noexcept {
    if (kind_ == SoundGraphEditorKind::Patch || !context.scratchProject ||
        !context.capture.IsBound()) {
        return true;
    }

    EditorPackageSet* packages = nullptr;
    AssetOperationReport settings(allocator_);
    AssetOperationReport report(allocator_);
    bool made =
        assetContext_.assets != nullptr &&
        assetContext_.assets
            ->CreateAsset(
                SelfCheckAttenuationPath, ObjectTypeIdOf<AttenuationSettings>(),
                AssetCreateInitializer::CreateLambda([](const AssetCreateInitArgs& args) noexcept {
                    return FillSelfCheckAttenuation(args);
                }),
                settings)
            .IsOk() &&
        assetContext_.assets
            ->CreateAsset(
                SelfCheckClipPath, ObjectTypeIdOf<SoundClip>(),
                AssetCreateInitializer::CreateLambda([&](const AssetCreateInitArgs& args) noexcept {
                    packages = &args.packages;
                    return FillSelfCheckClip(args, settings.id, allocator_);
                }),
                report)
            .IsOk();
    if (packages != nullptr && packages->Find(settings.id) != nullptr) {
        made = packages->Close(settings.id).IsOk() && made;
    }

    usize before = 0;
    usize nodes = 0;
    if (!ExpectSoundGraphCheck(made && CountNodes(before),
                               "a sound clip is made for the drop check")) {
        return false;
    }

    // 이어진 입력과 함께 놓기다.
    bool passed = ExpectSoundGraphCheck(canvas_->FitAll() && SelfCheckDropClip(report.id, false),
                                        "a dropped sound clip opens the node menu");
    passed = ExpectSoundGraphCheck(passed && context.capture.Execute(SelfCheckDropMenuCapture),
                                   "the node menu of the dropped clip is captured") &&
             passed;
    const bool placed = ChooseMenuNode(SelfCheckClipNode);
    passed = ExpectSoundGraphCheck(placed && CountNodes(nodes) && nodes == before + 2,
                                   "the chosen node is placed with a connected input") &&
             passed;
    // 핀 값으로 놓기다. 방금 놓은 노드의 크기를 재야 겹치지 않는다.
    const bool drawn = context.capture.Execute(SelfCheckDropCapture);
    const bool valued = SelfCheckDropClip(report.id, true) && ChooseMenuNode(SelfCheckClipNode);
    passed = ExpectSoundGraphCheck(drawn && valued && CountNodes(nodes) && nodes == before + 3,
                                   "Shift places the chosen node with the clip set on it") &&
             passed;
    passed =
        ExpectSoundGraphCheck(context.capture.Execute(SelfCheckDropCapture) && canvas_->FitAll() &&
                                  context.capture.Execute(SelfCheckDropCapture),
                              "the dropped clips are captured") &&
        passed;
    bool undone = !valued || canvas_->UndoEdit();
    undone = (!placed || canvas_->UndoEdit()) && undone;
    canvas_->ClearSelection();
    return ExpectSoundGraphCheck(undone && CountNodes(nodes) && nodes == before,
                                 "undo removes the dropped clips") &&
           passed;
}

bool SoundGraphEditorWindow::SelfCheckView() noexcept {
    const ui::CommandList& commands = *commands_;
    const int32 zoom = canvas_->View().zoomLevel;
    const bool went = commands.Execute(SoundGraphEditorHomeCommand);
    Vec2 target(0.0f, 0.0f);
    if (canvas_->Selection().Count() == 1) {
        if (const auto bounds = canvas_->NodeBounds(*canvas_->Selection().begin())) {
            target = bounds->Center();
        }
    }

    const Vec2 center = canvas_->View().Center(canvas_->GetGeometry().size);
    bool passed = ExpectSoundGraphCheck(
        went && canvas_->View().zoomLevel == zoom && (center - target).Length() < CenterTolerance,
        "Home centres the output node, or the origin without one, and keeps the "
        "zoom");
    canvas_->ClearSelection();
    passed = ExpectSoundGraphCheck(commands.Execute(SoundGraphEditorLineWiresCommand) &&
                                       canvas_->WireShape() == GraphWireShape::Line &&
                                       commands.IsChecked(SoundGraphEditorLineWiresCommand) &&
                                       commands.Execute(SoundGraphEditorCurveWiresCommand) &&
                                       canvas_->WireShape() == GraphWireShape::Curve &&
                                       commands.IsChecked(SoundGraphEditorCurveWiresCommand),
                                   "the wire commands change and check the wire shape") &&
             passed;
    return passed;
}

bool SoundGraphEditorWindow::SelfCheckEdits() noexcept {
    const ui::CommandList* generic = canvas_->Commands();
    const SharedPtr<ui::CommandList> graph = ElementCommands();
    usize before = 0;
    usize nodes = 0;
    if (!ExpectSoundGraphCheck(generic != nullptr && graph && CountNodes(before),
                               "the sound graph and its canvas commands can be used")) {
        return false;
    }

    // 메뉴로 노드 하나를 더하고, 그 노드를 복사해 붙인다.
    canvas_->ClearSelection();
    if (!ExpectSoundGraphCheck(AddNodeFromMenu(SelfCheckNode) && CountNodes(nodes) &&
                                   nodes == before + 1 && canvas_->Selection().Count() == 1,
                               "the node menu adds one selected node")) {
        return false;
    }

    const GraphCanvasClipboard original = canvas_->Clipboard();
    String copied(allocator_);
    selfCheckClipboard = &copied;
    GraphCanvasClipboard memory = original;
    memory.platform.readClipboardText = &ReadSelfCheckClipboard;
    memory.platform.writeClipboardText = &WriteSelfCheckClipboard;
    canvas_->SetClipboard(memory);
    const bool pasted = generic->Execute(GenericCopyCommand) &&
                        generic->Execute(GenericPasteCommand) && CountNodes(nodes) &&
                        nodes == before + 2;
    canvas_->SetClipboard(original);
    selfCheckClipboard = nullptr;
    bool passed = ExpectSoundGraphCheck(pasted, "Copy and Paste add a copy of the selected node");

    // 겹쳐 놓인 두 노드를 정렬하고 되돌린다. 정렬은 잰 크기를 쓰므로 새 노드를 먼저 배치한다.
    canvas_->ClearSelection();
    passed = ExpectSoundGraphCheck(canvas_->Arrange(canvas_->GetGeometry()).IsOk(),
                                   "the canvas lays out the new nodes") &&
             passed;
    Array<Vec2> placed(allocator_);
    Array<Vec2> arranged(allocator_);
    Array<Vec2> restored(allocator_);
    const bool moved = ReadPositions(placed) && graph->Execute(GraphAutoArrangeCommand) &&
                       ReadPositions(arranged) && !SamePositions(placed, arranged);
    passed = ExpectSoundGraphCheck(moved, "Auto Arrange moves the sound graph nodes") && passed;
    if (moved) {
        passed = ExpectSoundGraphCheck(canvas_->UndoEdit() && ReadPositions(restored) &&
                                           SamePositions(placed, restored),
                                       "one undo restores the arrangement") &&
                 passed;
    }

    if (pasted) {
        passed =
            ExpectSoundGraphCheck(canvas_->UndoEdit() && CountNodes(nodes) && nodes == before + 1,
                                  "one undo removes the pasted node") &&
            passed;
    }

    passed = ExpectSoundGraphCheck(canvas_->UndoEdit() && CountNodes(nodes) && nodes == before,
                                   "one undo removes the node made from the menu") &&
             passed;
    canvas_->ClearSelection();
    return passed;
}

bool SoundGraphEditorWindow::SelfCheckMembers(const PanelSelfCheckContext& context) noexcept {
    using soundgraph::SoundGraphMemberKind;
    usize before = 0;
    usize nodes = 0;
    if (!ExpectSoundGraphCheck(members_ && CountNodes(before), "the window has its Members tab")) {
        return false;
    }

    // 구역마다 멤버 하나를 만든다. 편집은 셋이다.
    constexpr SoundGraphMemberKind kinds[] = {
        SoundGraphMemberKind::Input, SoundGraphMemberKind::Output, SoundGraphMemberKind::Variable};
    usize made = 0;
    bool listed = true;
    for (const SoundGraphMemberKind kind : kinds) {
        const uint32 count = members_->Model().Count(kind);
        members_->AddMember(kind, 0);
        const bool added = members_->Model().Count(kind) == count + 1 &&
                           members_->SelectedKey() != NoSoundGraphMemberKey;
        made += added ? 1 : 0;
        listed = listed && added;
    }

    bool passed =
        ExpectSoundGraphCheck(listed && CountNodes(nodes) && nodes == before + made,
                              "each section of the Members tab adds one member with its node");
    // 화면을 그리는 동안 마지막 멤버의 이름 편집이 열린다.
    if (listed && context.capture.IsBound()) {
        const uint64 last = members_->SelectedKey();
        const bool captured = canvas_->FitAll() && context.capture.Execute(SelfCheckMembersCapture);
        SoundGraphMemberRow* row = members_->RowFor(last);
        const bool renaming = row != nullptr && row->Label()->IsInEditMode();
        passed = ExpectSoundGraphCheck(captured && renaming,
                                       "the new members are captured, the last one with "
                                       "its name being edited") &&
                 passed;
        if (renaming) {
            row->Label()->CancelEditMode();
        }
    }

    bool undone = true;
    for (usize at = 0; at < made; ++at) {
        undone = canvas_->UndoEdit() && undone;
    }

    members_->Update();
    // 화면을 그리는 동안 돈 검사는 잇지 않은 출력을 오류로 본다. 되돌린 그래프로 다시 검사한다.
    passed =
        ExpectSoundGraphCheck(checker_.CheckNow() == SoundGraphCheckState::Valid,
                              "the sound graph has no errors after the new members are removed") &&
        passed;
    return ExpectSoundGraphCheck(undone && CountNodes(nodes) && nodes == before &&
                                     members_->SelectedKey() == NoSoundGraphMemberKey,
                                 "undo removes the new members") &&
           passed;
}

bool SoundGraphEditorWindow::SelfCheckPlayback(const PanelSelfCheckContext& context) noexcept {
    const ui::CommandList& commands = *commands_;
    if (kind_ == SoundGraphEditorKind::Patch) {
        return ExpectSoundGraphCheck(!commands.IsEnabled(SoundGraphEditorPlayCommand) &&
                                         !commands.IsEnabled(SoundGraphEditorTogglePlaybackCommand),
                                     "a sound graph patch cannot be played");
    }

    const bool played = commands.Execute(SoundGraphEditorPlayCommand) &&
                        player_->IsPlaying(asset_) &&
                        commands.IsEnabled(SoundGraphEditorStopCommand);
    const bool stopped = commands.Execute(SoundGraphEditorTogglePlaybackCommand) &&
                         !player_->IsPlaying(asset_) &&
                         !commands.IsEnabled(SoundGraphEditorStopCommand);
    const bool passed =
        ExpectSoundGraphCheck(played, "Play starts the sound graph") &&
        ExpectSoundGraphCheck(stopped, "Toggle Playback stops the playing sound graph");
    if (!passed || canvas_->Model()->IsReadOnly() || !context.capture.IsBound() ||
        !context.drawFrames.IsBound()) {
        return passed;
    }

    return SelfCheckAnalyzers(context) && SelfCheckPlayingWires(context);
}

bool SoundGraphEditorWindow::SelfCheckAnalyzers(const PanelSelfCheckContext& context) noexcept {
    if (!ExpectSoundGraphCheck(analyzers_ && docks_->IsActive(SoundGraphEditorAnalyzersTab),
                               "the Analyzers tab is shown")) {
        return false;
    }

    // 듣던 소리가 직접 넣는 소리에 섞이지 않게 놓는다. 다음 재생은 새로 듣는다.
    analyzerFeed_.Update(false);
    Array<float> samples(allocator_);
    if (!ExpectSoundGraphCheck(samples.TryResize(usize{SelfCheckAnalyzerFrames} * 2).IsOk() &&
                                   analyzers_->Reset(2, SelfCheckAnalyzerRate).IsOk(),
                               "the analyzers are ready")) {
        return false;
    }

    float* const channels[] = {samples.Data(), samples.Data() + SelfCheckAnalyzerFrames};
    float leftTurns = 0.0f;
    float rightTurns = 0.0f;
    for (uint32 frame = 0; frame < SelfCheckAnalyzerFrames; ++frame) {
        const float rising =
            static_cast<float>(frame) / static_cast<float>(SelfCheckAnalyzerFrames);
        channels[0][frame] = 0.5f * math::Sin(math::TwoPi<float> * leftTurns);
        channels[1][frame] = 0.25f * math::Sin(math::TwoPi<float> * rightTurns);
        leftTurns += SelfCheckLeftHertz / static_cast<float>(SelfCheckAnalyzerRate);
        rightTurns += SelfCheckRightHertz * rising / static_cast<float>(SelfCheckAnalyzerRate);
        leftTurns -= math::Floor(leftTurns);
        rightTurns -= math::Floor(rightTurns);
    }

    analyzers_->Process(channels, SelfCheckAnalyzerFrames);
    const bool captured = context.capture.Execute(SelfCheckAnalyzersCapture);

    // 처음에 숨은 셋만 보였다가 되돌린다. 사람이 쓰는 세션에서도 돌 수 있다.
    bool shows[SoundAnalyzerKindCount] = {};
    for (usize index = 0; index < SoundAnalyzerKindCount; ++index) {
        const SoundAnalyzerKind kind = static_cast<SoundAnalyzerKind>(index);
        shows[index] = preferences_->ShowsAnalyzer(kind);
        preferences_->SetShowsAnalyzer(kind, kind == SoundAnalyzerKind::Loudness ||
                                                 kind == SoundAnalyzerKind::Vectorscope ||
                                                 kind == SoundAnalyzerKind::Spectrogram);
    }

    const bool drawn = context.drawFrames.Execute();
    const bool shown = analyzersPanel_.IsShown(SoundAnalyzerKind::Loudness) &&
                       analyzersPanel_.IsShown(SoundAnalyzerKind::Vectorscope) &&
                       analyzersPanel_.Spectrogram()->Texture() != ui::NoUiTexture;
    const bool capturedMore = context.capture.Execute(SelfCheckMoreAnalyzersCapture);
    for (usize index = 0; index < SoundAnalyzerKindCount; ++index) {
        preferences_->SetShowsAnalyzer(static_cast<SoundAnalyzerKind>(index), shows[index]);
    }

    analyzers_->Clear();
    return ExpectSoundGraphCheck(captured, "the analyzers are captured") &&
           ExpectSoundGraphCheck(drawn && shown, "the other analyzers are shown") &&
           ExpectSoundGraphCheck(capturedMore, "the other analyzers are captured");
}

bool SoundGraphEditorWindow::AddSelfCheckNode(StringView displayName, Guid& node) noexcept {
    canvas_->ClearSelection();
    if (!AddNodeFromMenu(displayName) || canvas_->Selection().Count() != 1) {
        return false;
    }

    node = *canvas_->Selection().begin();
    return true;
}

bool SoundGraphEditorWindow::UndoToNodeCount(usize count) noexcept {
    usize nodes = 0;
    while (CountNodes(nodes) && nodes > count && canvas_->UndoEdit()) {
    }

    return CountNodes(nodes) && nodes == count;
}

bool SoundGraphEditorWindow::AddSelfCheckTone(nodegraph::GraphEdge& wire) noexcept {
    Guid tone;
    Guid gain;
    if (!AddSelfCheckNode(SelfCheckToneNode, tone) || !AddSelfCheckNode(SelfCheckNode, gain)) {
        return false;
    }

    const Guid graph = canvas_->Graph();
    const auto connect = [&](const SoundGraphEditing& edit) noexcept -> Result<void> {
        NamePool* names = edit.context.registry.Names();
        const nodegraph::Graph* shown = edit.context.view.FindGraph(graph);
        if (names == nullptr || shown == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        Guid output;
        for (const nodegraph::GraphNode& node : shown->nodes) {
            const auto type = names->Acquire(node.type);
            output = type && type.Value().View() == SelfCheckOutputType ? node.id : output;
        }

        const auto join = [&](Guid from, StringView fromPin, Guid to,
                              StringView toPin) noexcept -> Result<nodegraph::GraphEdge> {
            using Joined = Result<nodegraph::GraphEdge>;
            auto fromKey = names->TryIntern(fromPin);
            auto toKey = names->TryIntern(toPin);
            if (!fromKey || !toKey) {
                return Joined::Failure(!fromKey ? fromKey.Error() : toKey.Error());
            }

            nodegraph::GraphEdge edge;
            edge.fromNode = from;
            edge.fromPin = fromKey.Value();
            edge.toNode = to;
            edge.toPin = toKey.Value();
            auto connected = edit.commands.Connect(graph, edge);
            return connected ? Joined::Success(edge) : Joined::Failure(connected.Error());
        };
        const auto setFloat = [&](Guid node, StringView pin, double number) noexcept {
            auto key = names->TryIntern(pin);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            nodegraph::GraphPinValueQuery query;
            query.view = &edit.context.view;
            query.graph = graph;
            query.pin = key.Value();
            query.type = static_cast<nodegraph::PinTypeId>(soundgraph::SoundPinType::Float);
            query.allocator = &allocator_;
            nodegraph::GraphPinValue value;
            value.kind = nodegraph::GraphPinValueKind::Float;
            value.components[0] = number;
            Array<uint8> record(allocator_);
            nodegraph::GraphPinValueReject reject;
            if (auto encoded =
                    edit.context.catalog.Schema().EncodePinValue(query, value, record, reject);
                !encoded) {
                return encoded;
            }

            return edit.commands.SetInputDefault(graph, node, key.Value(), record.View());
        };

        auto first = join(tone, "Audio", gain, "In");
        if (!first) {
            return Result<void>::Failure(first.Error());
        }

        wire = first.Value();
        if (auto joined = join(gain, "Out", output, soundgraph::SoundOutputChannelPinNames[0]);
            !joined) {
            return Result<void>::Failure(joined.Error());
        }

        if (auto set = setFloat(tone, "Frequency", SelfCheckToneFrequency); !set) {
            return set;
        }

        return setFloat(gain, "Gain", SelfCheckToneGain);
    };
    return EditSoundGraph(EditTarget(), allocator_, "connect the self check tone",
                          Text(Invariant("Connect Self Check Tone")),
                          SoundGraphEditBuilder::CreateLambda(connect));
}

bool SoundGraphEditorWindow::SelfCheckPlayingWires(const PanelSelfCheckContext& context) noexcept {
    nodegraph::GraphEdge wire;
    usize before = 0;
    if (!ExpectSoundGraphCheck(CountNodes(before),
                               "the sound graph can be read before the playback check")) {
        return false;
    }

    if (!AddSelfCheckTone(wire)) {
        (void)UndoToNodeCount(before);
        return ExpectSoundGraphCheck(false, "a sine is connected to the output for playback");
    }

    // 노드를 펴고 다 보이게 해야 연결선이 그려진다. 정렬은 고른 노드만 옮기고 잰 크기를 쓰므로,
    // 선택을 풀고 새 노드를 먼저 배치한다.
    canvas_->ClearSelection();
    const SharedPtr<ui::CommandList> graph = ElementCommands();
    const ui::CommandList& commands = *commands_;
    bool passed = ExpectSoundGraphCheck(context.drawFrames.Execute() && graph &&
                                            graph->Execute(GraphAutoArrangeCommand),
                                        "the self check tone is arranged") &&
                  ExpectSoundGraphCheck(context.drawFrames.Execute() && canvas_->FitAll(),
                                        "the arranged sound graph fits the view") &&
                  ExpectSoundGraphCheck(commands.Execute(SoundGraphEditorPlayCommand) &&
                                            player_->IsPlaying(asset_),
                                        "the connected sound graph plays");
    if (passed) {
        const uint64 start = platform::MonotonicTicks();
        const double limit =
            SelfCheckPlayingLimitSeconds * static_cast<double>(platform::MonotonicTickFrequency());
        const auto analyzed = [this]() noexcept {
            const Span<const SoundMeterLevel> levels = analyzers_->Meter().Levels();
            return !levels.IsEmpty() && levels[0].heldPeak > 0.0f;
        };
        while (player_->IsPlaying(asset_) &&
               !(canvas_->PaintedWireSignal(wire) > 0.0f && analyzed()) &&
               static_cast<double>(platform::MonotonicTicks() - start) < limit &&
               context.drawFrames.Execute()) {
        }

        if (player_->EndReason() == PlaybackEndReason::Ignored) {
            Log::Warning(LogEditorAudio, "The playing sound graph was not checked because there is "
                                         "no audio output device");
        } else {
            passed =
                ExpectSoundGraphCheck(canvas_->PaintedWireSignal(wire) > 0.0f,
                                      "the wires of a playing sound graph show its signal") &&
                ExpectSoundGraphCheck(analyzed(), "the analyzers hear the playing sound graph") &&
                ExpectSoundGraphCheck(context.capture.Execute(SelfCheckPlayingCapture),
                                      "the playing sound graph is captured");
        }

        player_->Stop();
        passed = ExpectSoundGraphCheck(context.drawFrames.Execute() &&
                                           canvas_->PaintedWireSignal(wire) == 0.0f,
                                       "the wires show no signal after the playback stops") &&
                 passed;
    }

    // 노드 둘을 더한 것이 첫 편집이라, 노드 수가 돌아오면 뒤의 편집도 모두 되돌려졌다.
    const bool undone = UndoToNodeCount(before);
    canvas_->ClearSelection();
    return ExpectSoundGraphCheck(undone, "undo removes the self check tone") && passed;
}

bool SoundGraphEditorWindow::SelfCheckDiagnostics(const PanelSelfCheckContext& context) noexcept {
    if (kind_ == SoundGraphEditorKind::Patch || canvas_->Model()->IsReadOnly()) {
        return true;
    }

    const ui::CommandList& commands = *commands_;
    bool passed = ExpectSoundGraphCheck(checker_.CheckNow() == SoundGraphCheckState::Valid &&
                                            commands.IsEnabled(SoundGraphEditorPlayCommand),
                                        "the sound graph has no errors before the check");
    if (!ExpectSoundGraphCheck(AddNodeFromMenu(SelfCheckErrorNode),
                               "the node menu adds a second output node")) {
        return false;
    }

    passed = ExpectSoundGraphCheck(checker_.CheckNow() == SoundGraphCheckState::Errors &&
                                       !commands.IsEnabled(SoundGraphEditorPlayCommand) &&
                                       !commands.Describe(SoundGraphEditorPlayCommand).IsEmpty(),
                                   "a second output node is an error that turns Play off") &&
             passed;
    // 겹친 노드를 펴서 마커가 보이게 남긴다.
    const SharedPtr<ui::CommandList> graph = ElementCommands();
    // 메뉴로 만든 노드만 선택되어 있다. 선택을 풀어야 그래프 전체를 정렬한다. 정렬은 잰 크기를
    // 쓰므로 새 노드를 먼저 배치한다.
    canvas_->ClearSelection();
    const bool arranged = graph && canvas_->Arrange(canvas_->GetGeometry()) &&
                          graph->Execute(GraphAutoArrangeCommand);
    const bool fitted = canvas_->FitAll();
    if (context.capture.IsBound()) {
        passed = ExpectSoundGraphCheck(arranged && fitted &&
                                           context.capture.Execute(SelfCheckErrorCapture),
                                       "the error marker is captured") &&
                 passed;
    }

    passed = ExpectSoundGraphCheck((!arranged || canvas_->UndoEdit()) && canvas_->UndoEdit() &&
                                       checker_.CheckNow() == SoundGraphCheckState::Valid &&
                                       commands.IsEnabled(SoundGraphEditorPlayCommand),
                                   "undo removes the error and turns Play on") &&
             passed;
    canvas_->ClearSelection();
    return passed;
}

bool SoundGraphEditorWindow::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    if (!ExpectSoundGraphCheck(canvas_ && canvas_->Model() && commands_,
                               "the sound graph editor window has its graph and commands")) {
        return false;
    }

    bool passed = SelfCheckView();
    if (!canvas_->Model()->IsReadOnly()) {
        passed = SelfCheckEdits() && passed;
        passed = SelfCheckMembers(context) && passed;
        passed = SelfCheckDetails(context) && passed;
        passed = SelfCheckDrop(context) && passed;
    }

    passed = SelfCheckPlayback(context) && passed;
    return SelfCheckDiagnostics(context) && passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
