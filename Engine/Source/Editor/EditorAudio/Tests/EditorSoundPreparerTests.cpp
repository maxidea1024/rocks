#include "../Private/EditorSoundPreparer.h"
#include "EditorSoundTestSupport.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <Object/PropertyPath.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>
#include <SoundGraphTools/SoundGraphReferences.h>

// 편집 패키지 준비 시험이다(Docs/Design/AudioSystem 3.60.5절): 저장하지 않은 편집이 스냅숏에
// 들어가고, 패키지를 dirty로 만들지 않고, 이번에 연 것만 닫는다. 닿은 패키지가 그대로면 앞 스냅숏을
// 다시 쓰고, 하나라도 달라지면 새로 만든다. 빠진 참조·그래프 오류·음성 없음·사운드 아님은 이유를
// 남기고 거부한다.
#if ROCKS_WITH_EDITOR_DATA

namespace editor_sound_preparer_tests_file {

using namespace rocks;
using namespace rocks::editor_sound_test;
using editor::EditorSoundFailure;
using editor::EditorSoundPreparer;
using editor::EditorSoundProblem;

namespace {

constexpr float QuietVolume = 0.25f;

const soundgraph::SoundGraphProgram* ProgramOf(const SoundSourceRef& sound) noexcept {
    const SoundPlayable* playable = sound.Get();
    if (playable == nullptr || !playable->generator) {
        return nullptr;
    }

    // 팩토리 형식만 확인한다(생성기는 만들지 않는다).
    soundgraph::SoundGraphGeneratorFactory* graph = playable->generator->AsSoundGraph();
    return graph != nullptr ? graph->Program().Get() : nullptr;
}

} // namespace

// 닫힌 clip: 잠깐 열어 읽고 닫는다. 그대로면 같은 스냅숏이고, 고쳐 저장하면 새 스냅숏이다.
TEST(EditorAudio_PrepareClosedClip) {
    SoundScene scene("editor-sound-closed", "editor-sound-closed-engine");
    REQUIRE(scene.ready && scene.MakeClip(ClickPath, ClickId, ClickFrames));
    EditorPackageSet& packages = scene.Packages();
    REQUIRE(packages.Count() == 0);

    EditorSoundPreparer preparer(scene.env.allocator);
    EditorSoundFailure failure(scene.env.allocator);
    auto first = preparer.Prepare(packages, FixedId(ClickId), failure);
    REQUIRE(first);
    REQUIRE(first.Value().IsValid());
    CHECK(first.Value().Get()->FrameCount() == ClickFrames);
    CHECK(first.Value().Get()->volume == 1.0f);
    CHECK(packages.Count() == 0);

    auto again = preparer.Prepare(packages, FixedId(ClickId), failure);
    REQUIRE(again);
    CHECK(again.Value().Get() == first.Value().Get());

    REQUIRE(packages.Open(FixedId(ClickId)));
    REQUIRE(scene.Write<SoundClip>(ClickId,
                                   [](ObjectRegistry&, ObjectHandle, SoundClip& clip) noexcept {
                                       clip.volume = QuietVolume;
                                       return true;
                                   }));
    REQUIRE(scene.SaveAndClose(ClickId));
    auto changed = preparer.Prepare(packages, FixedId(ClickId), failure);
    REQUIRE(changed);
    CHECK(changed.Value().Get() != first.Value().Get());
    CHECK(changed.Value().Get()->volume == QuietVolume);
    // 앞 스냅숏은 그것을 쥔 재생이 끝까지 쓴다.
    CHECK(first.Value().Get()->volume == 1.0f);

    preparer.Release();
    auto released = preparer.Prepare(packages, FixedId(ClickId), failure);
    REQUIRE(released);
    CHECK(released.Value().Get() != changed.Value().Get());
}

// 열린 clip: 저장하지 않은 편집이 들린다. 준비는 dirty·세대를 바꾸지 않고 패키지를 닫지 않는다.
// 버리고 다시 열면 세대가 같아도 새 스냅숏이다.
TEST(EditorAudio_PrepareUnsavedClip) {
    SoundScene scene("editor-sound-unsaved", "editor-sound-unsaved-engine");
    REQUIRE(scene.ready && scene.MakeClip(ClickPath, ClickId, ClickFrames));
    EditorPackageSet& packages = scene.Packages();
    REQUIRE(packages.Open(FixedId(ClickId)));

    EditorSoundPreparer preparer(scene.env.allocator);
    EditorSoundFailure failure(scene.env.allocator);
    REQUIRE(preparer.Prepare(packages, FixedId(ClickId), failure));
    CHECK(!packages.Find(FixedId(ClickId))->dirty);

    const auto quiet = [](ObjectRegistry&, ObjectHandle, SoundClip& clip) noexcept {
        clip.volume = QuietVolume;
        return true;
    };
    REQUIRE(scene.Write<SoundClip>(ClickId, quiet));
    const uint64 generation = packages.Find(FixedId(ClickId))->generation;
    auto edited = preparer.Prepare(packages, FixedId(ClickId), failure);
    REQUIRE(edited);
    CHECK(edited.Value().Get()->volume == QuietVolume);
    const EditorPackageInfo* info = packages.Find(FixedId(ClickId));
    REQUIRE(info != nullptr);
    CHECK(info->dirty && info->generation == generation);
    CHECK(packages.Count() == 1);

    // 편집을 버리고 다시 연다. 같은 세대까지 올려도 앞 스냅숏이 아니다.
    REQUIRE(packages.Close(FixedId(ClickId)) && packages.Open(FixedId(ClickId)));
    while (packages.Find(FixedId(ClickId))->generation < generation) {
        REQUIRE(packages.MarkDirty(FixedId(ClickId)));
    }

    auto reopened = preparer.Prepare(packages, FixedId(ClickId), failure);
    REQUIRE(reopened);
    CHECK(reopened.Value().Get()->volume == 1.0f);
}

// 편집 기록: 한 번 들어도 되돌리기·다시 하기가 남고, 값을 끄는 중에도 들을 수 있으며 잠깐 연
// 패키지가 남지 않는다. 편집 기반의 닫기 guard는 이 닫기를 모른다.
TEST(EditorAudio_PrepareKeepsEditHistory) {
    SoundScene scene("editor-sound-history", "editor-sound-history-engine");
    REQUIRE(scene.ready && scene.MakeClip(ClickPath, ClickId, ClickFrames) &&
            scene.MakeClip(LongPath, LongId, ClickFrames));
    EditorPackageSet& packages = scene.Packages();
    Allocator& allocator = scene.env.allocator;
    editor::EditDocuments documents(allocator);
    editor::EditCommands commands(allocator, documents);
    editor::AssetPreSaveHooks preSave(allocator);
    editor::AssetEditing editing(allocator, packages, documents, editor::TransactionLimits{},
                                 &preSave);
    REQUIRE(editing.Start() && packages.Open(FixedId(ClickId)));
    auto opened = editing.OpenDocument(FixedId(ClickId));
    REQUIRE(opened);
    editor::AssetDocument& document = *opened.Value();

    uint64 requests = 0;
    const auto header = [&](uint64 transaction = 0) noexcept {
        editor::CommandHeader made;
        made.requestId = ++requests;
        made.document = document.Id();
        made.expectedRevision = editor::AnyRevision;
        made.transactionId = transaction;
        return made;
    };
    const auto volume = [&](float value) noexcept {
        FieldValue field(allocator);
        field.kind = ValueKind::Float32;
        field.float32 = value;
        return field;
    };
    PropertyPathBuffer path;
    const ObjectHandle targets[] = {RepresentativeOf(packages, ClickId)};
    REQUIRE(ParsePropertyPath(packages.Registry(), packages.Access(), targets[0], "volume", path));
    REQUIRE(commands.SetProperty(header(), targets, path.View(), volume(QuietVolume)).IsSuccess());
    REQUIRE(commands.SetProperty(header(), targets, path.View(), volume(0.5f)).IsSuccess());
    REQUIRE(editing.History().Undo());
    const usize undo = editing.History().UndoCount();
    REQUIRE(undo == 1 && editing.History().RedoCount() == 1);

    EditorSoundPreparer preparer(allocator);
    EditorSoundFailure failure(allocator);
    auto edited = preparer.Prepare(packages, FixedId(ClickId), failure);
    REQUIRE(edited);
    CHECK(edited.Value().Get()->volume == QuietVolume);
    REQUIRE(preparer.Prepare(packages, FixedId(LongId), failure));
    CHECK(packages.Count() == 1);
    CHECK(editing.History().UndoCount() == undo && editing.History().RedoCount() == 1);
    CHECK(editing.DocumentCount() == 1);

    // 끄는 중이다.
    auto begun = commands.BeginInteractive(header(), targets, path.View());
    REQUIRE(begun.IsSuccess());
    REQUIRE(commands.UpdateInteractive(header(begun.transactionId), volume(0.75f)).IsSuccess());
    preparer.Release();
    REQUIRE(preparer.Prepare(packages, FixedId(LongId), failure));
    CHECK(packages.Count() == 1 && packages.Find(FixedId(LongId)) == nullptr);
    auto dragged = preparer.Prepare(packages, FixedId(ClickId), failure);
    REQUIRE(dragged);
    CHECK(dragged.Value().Get()->volume == 0.75f);
    // 이어서 끌면 앞 스냅숏을 다시 쓰지 않는다.
    REQUIRE(commands.UpdateInteractive(header(begun.transactionId), volume(0.6f)).IsSuccess());
    dragged = preparer.Prepare(packages, FixedId(ClickId), failure);
    REQUIRE(dragged);
    CHECK(dragged.Value().Get()->volume == 0.6f);
    REQUIRE(commands.CommitInteractive(header(begun.transactionId), volume(0.75f)).IsSuccess());
    CHECK(editing.History().UndoCount() == undo + 1);
    REQUIRE(editing.History().Undo());
    REQUIRE(editing.History().Undo());
    CHECK(preparer.Prepare(packages, FixedId(ClickId), failure).Value().Get()->volume == 1.0f);
    REQUIRE(editing.CloseDocument(document));
}

// 대사: 음성이 있는 첫 문맥이다. 하나도 없으면 NoVoice다. 대사만 열려 있었으면 clip은 닫는다.
TEST(EditorAudio_PrepareDialogueLine) {
    SoundScene scene("editor-sound-line", "editor-sound-line-engine");
    REQUIRE(scene.ready && scene.MakeClip(ClickPath, ClickId, ClickFrames));
    REQUIRE(scene.MakeLine({0, ClickId}));
    EditorPackageSet& packages = scene.Packages();

    EditorSoundPreparer preparer(scene.env.allocator);
    EditorSoundFailure failure(scene.env.allocator);
    auto line = preparer.Prepare(packages, FixedId(LineId), failure);
    REQUIRE(line);
    CHECK(line.Value().Get()->FrameCount() == ClickFrames);
    CHECK(packages.Count() == 0);

    // 저장하지 않은 편집으로 음성을 뺀다.
    REQUIRE(packages.Open(FixedId(LineId)));
    const usize opened = packages.Count();
    REQUIRE(scene.Write<DialogueLine>(
        LineId, [](ObjectRegistry& objects, ObjectHandle handle, DialogueLine& value) noexcept {
            return static_cast<bool>(
                objects.SetElementReference(objects.OwnerAccess(), handle, value.contexts, 1,
                                            value.contexts[1].clip, ObjectHandle{}));
        }));
    CHECK(preparer.Prepare(packages, FixedId(LineId), failure).Error() == ErrorCode::NotFound);
    CHECK(failure.problem == EditorSoundProblem::NoVoice && failure.asset == FixedId(LineId));
    CHECK(packages.Count() == opened);
}

// 그래프: clip과 Patch(중첩 포함)를 편집 패키지에서 모아 컴파일한다. 저장하지 않은 Patch 편집이
// 프로그램을 바꾸고, 중첩 Patch만 바뀌어도 새로 만든다. 컴파일 결과가 패키지를 dirty로 만들지
// 않는다.
TEST(EditorAudio_PrepareGraphWithPatches) {
    SoundScene scene("editor-sound-graph", "editor-sound-graph-engine");
    REQUIRE(scene.ready && scene.MakeGraph());
    EditorPackageSet& packages = scene.Packages();

    EditorSoundPreparer preparer(scene.env.allocator);
    EditorSoundFailure failure(scene.env.allocator);
    auto first = preparer.Prepare(packages, FixedId(GraphId), failure);
    REQUIRE(first);
    const soundgraph::SoundGraphProgram* program = ProgramOf(first.Value());
    REQUIRE(program != nullptr);
    CHECK(packages.Count() == 0);
    auto again = preparer.Prepare(packages, FixedId(GraphId), failure);
    REQUIRE(again);
    CHECK(again.Value().Get() == first.Value().Get());

    // Patch의 gain을 저장하지 않고 바꾼다.
    REQUIRE(packages.Open(FixedId(PatchId)));
    REQUIRE(scene.Write<SoundGraphPatch>(
        PatchId, [&](ObjectRegistry&, ObjectHandle, SoundGraphPatch& patch) noexcept {
            return scene.FillPatch(patch.document, QuietVolume, InnerPatchId);
        }));
    auto edited = preparer.Prepare(packages, FixedId(GraphId), failure);
    REQUIRE(edited);
    CHECK(edited.Value().Get() != first.Value().Get());
    CHECK(ProgramOf(edited.Value()) != nullptr && ProgramOf(edited.Value()) != program);
    CHECK(packages.Count() == 1 && packages.Find(FixedId(PatchId)) != nullptr);

    // 안쪽 Patch만 바뀐다.
    REQUIRE(packages.Open(FixedId(InnerPatchId)));
    REQUIRE(packages.MarkDirty(FixedId(InnerPatchId)));
    auto inner = preparer.Prepare(packages, FixedId(GraphId), failure);
    REQUIRE(inner);
    CHECK(inner.Value().Get() != edited.Value().Get());

    // 열린 그래프는 컴파일해도 깨끗하다.
    REQUIRE(packages.Open(FixedId(GraphId)));
    REQUIRE(preparer.Prepare(packages, FixedId(GraphId), failure));
    CHECK(!packages.Find(FixedId(GraphId))->dirty);
}

// 그래프가 쓰는 WaveTable bank: 설정에서 바로 구워 재생 스냅숏에 넣는다. 저장하지 않은 해상도
// 편집이 새 스냅숏에 반영되고, 이미 만든 스냅숏의 테이블은 그대로다.
TEST(EditorAudio_PrepareGraphWithBank) {
    SoundScene scene("editor-sound-bank", "editor-sound-bank-engine");
    REQUIRE(scene.ready && scene.MakeBankGraph());
    EditorPackageSet& packages = scene.Packages();

    EditorSoundPreparer preparer(scene.env.allocator);
    EditorSoundFailure failure(scene.env.allocator);
    const auto bankOf = [](const SoundSourceRef& sound) noexcept -> const WaveTableBankData* {
        const SoundPlayable* playable = sound.Get();
        const SoundGeneratorWaveTableBanks* banks =
            playable != nullptr ? playable->generatorWaveTableBanks.Get() : nullptr;
        return banks != nullptr && banks->count == 1 ? banks->banks[0].Get() : nullptr;
    };
    auto first = preparer.Prepare(packages, FixedId(GraphId), failure);
    REQUIRE(first);
    const WaveTableBankData* saved = bankOf(first.Value());
    REQUIRE(saved != nullptr && saved->Count() == 1);
    CHECK(saved->Table(0).count == 256);
    CHECK(packages.Count() == 0);

    REQUIRE(packages.Open(FixedId(BankId)));
    REQUIRE(scene.Write<WaveTableBank>(
        BankId, [](ObjectRegistry&, ObjectHandle, WaveTableBank& bank) noexcept {
            bank.resolution = WaveTableBankResolution::R512;
            return true;
        }));
    auto edited = preparer.Prepare(packages, FixedId(GraphId), failure);
    REQUIRE(edited);
    const WaveTableBankData* changed = bankOf(edited.Value());
    REQUIRE(changed != nullptr && changed->Count() == 1);
    CHECK(changed->Table(0).count == 512);
    CHECK(saved->Table(0).count == 256);
    CHECK(packages.Count() == 1 && packages.Find(FixedId(BankId))->dirty);
}

// 그래프 문서 오류는 진단 글과 함께 거부하고, 고치면 재생된다.
TEST(EditorAudio_PrepareGraphErrors) {
    SoundScene scene("editor-sound-errors", "editor-sound-errors-engine");
    REQUIRE(scene.ready && scene.MakeGraph());
    EditorPackageSet& packages = scene.Packages();
    REQUIRE(packages.Open(FixedId(GraphId)));
    const usize opened = packages.Count();
    REQUIRE(scene.Write<SoundGraph>(GraphId,
                                    [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
                                        return scene.FillGraph(graph.document, false);
                                    }));

    EditorSoundPreparer preparer(scene.env.allocator);
    EditorSoundFailure failure(scene.env.allocator);
    CHECK(preparer.Prepare(packages, FixedId(GraphId), failure).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(failure.problem == EditorSoundProblem::GraphErrors);
    CHECK(failure.asset == FixedId(GraphId) && !failure.message.IsEmpty());
    CHECK(packages.Count() == opened);

    REQUIRE(scene.Write<SoundGraph>(GraphId,
                                    [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
                                        return scene.FillGraph(graph.document, true);
                                    }));
    CHECK(preparer.Prepare(packages, FixedId(GraphId), failure));
}

// 참조 배열을 맞추지 않은 그래프(3.60a.3절): 저장하지 않고 고른 새 clip도 들린다. 준비가 끝나면
// 열린 그래프의 배열·세대·열린 패키지가 앞과 같다. 실패한 길도 같다. 낡은 배열로 저장된 그래프도
// 재생된다. 편집 기록에는 아무것도 남지 않는다.
TEST(EditorAudio_PrepareBorrowsOpenGraph) {
    SoundScene scene("editor-sound-borrow", "editor-sound-borrow-engine");
    REQUIRE(scene.ready && scene.MakeGraph() && scene.MakeClip(LongPath, LongId, ClickFrames * 2));
    EditorPackageSet& packages = scene.Packages();
    Allocator& allocator = scene.env.allocator;
    editor::EditDocuments documents(allocator);
    editor::AssetPreSaveHooks preSave(allocator);
    editor::AssetEditing editing(allocator, packages, documents, editor::TransactionLimits{},
                                 &preSave);
    REQUIRE(editing.Start() && packages.Open(FixedId(GraphId)));
    auto document = editing.OpenDocument(FixedId(GraphId));
    REQUIRE(document);
    const usize opened = packages.Count();
    const auto edit = [&](bool output) noexcept {
        return scene.Write<SoundGraph>(
            GraphId, [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
                return scene.FillGraph(graph.document, output, LongId);
            });
    };
    const auto unchanged = [&](uint64 generation) noexcept {
        auto graph = packages.Registry().Resolve<SoundGraph>(packages.Access(),
                                                             RepresentativeOf(packages, GraphId));
        if (!graph || !graph.Value().Get()) {
            return false;
        }

        const SoundGraph& value = *graph.Value().Get().Value();
        return value.clips.Size() == 1 && value.clips[0] == RepresentativeOf(packages, ClickId) &&
               value.ProgramBytes().IsEmpty() && packages.Count() == opened &&
               packages.Find(FixedId(LongId)) == nullptr &&
               packages.Find(FixedId(GraphId))->generation == generation &&
               editing.History().UndoCount() == 0 && editing.DocumentCount() == 1;
    };
    REQUIRE(edit(true));
    uint64 generation = packages.Find(FixedId(GraphId))->generation;

    EditorSoundPreparer preparer(scene.env.allocator);
    EditorSoundFailure failure(scene.env.allocator);
    auto made = preparer.Prepare(packages, FixedId(GraphId), failure);
    REQUIRE(made);
    const soundgraph::SoundGraphProgram* program = ProgramOf(made.Value());
    REQUIRE(program != nullptr && program->Clips().Size() == 1);
    REQUIRE(program->Clips()[0].pcm);
    CHECK(program->Clips()[0].pcm->FrameCount() == ClickFrames * 2);
    CHECK(unchanged(generation));

    REQUIRE(edit(false));
    generation = packages.Find(FixedId(GraphId))->generation;
    CHECK(!preparer.Prepare(packages, FixedId(GraphId), failure));
    CHECK(failure.problem == EditorSoundProblem::GraphErrors);
    CHECK(unchanged(generation));

    REQUIRE(edit(true));
    REQUIRE(editing.CloseDocument(*document.Value()));
    REQUIRE(scene.Save(GraphId) && scene.CloseAll());
    CHECK(preparer.Prepare(packages, FixedId(GraphId), failure));
    CHECK(packages.Count() == 0);
}

// 맞춤이 실패한 길: 새 clip의 파일이 깨졌으면 그 에셋을 알리고, 열린 그래프와 열린 패키지는 앞과
// 같다.
TEST(EditorAudio_PrepareRestoresAfterBrokenClip) {
    SoundScene scene("editor-sound-broken", "editor-sound-broken-engine");
    REQUIRE(scene.ready && scene.MakeGraph() && scene.MakeClip(LongPath, LongId, ClickFrames));
    EditorPackageSet& packages = scene.Packages();
    REQUIRE(packages.Open(FixedId(GraphId)));
    const usize opened = packages.Count();
    REQUIRE(scene.Write<SoundGraph>(GraphId,
                                    [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
                                        return scene.FillGraph(graph.document, true, LongId);
                                    }));
    const uint8 garbage[] = {1, 2, 3, 4, 5, 6, 7, 8};
    REQUIRE(WriteContentFile(scene.env.allocator, scene.scene.project, "Sounds/Long.rasset",
                             Span<const uint8>(garbage)));

    EditorSoundPreparer preparer(scene.env.allocator);
    EditorSoundFailure failure(scene.env.allocator);
    CHECK(!preparer.Prepare(packages, FixedId(GraphId), failure));
    CHECK(failure.problem == EditorSoundProblem::Load && failure.asset == FixedId(LongId));
    CHECK(packages.Count() == opened && packages.Find(FixedId(LongId)) == nullptr);
    auto graph = packages.Registry().Resolve<SoundGraph>(packages.Access(),
                                                         RepresentativeOf(packages, GraphId));
    REQUIRE(graph && graph.Value().Get());
    const SoundGraph& value = *graph.Value().Get().Value();
    CHECK(value.clips.Size() == 1 && value.clips[0] == RepresentativeOf(packages, ClickId));
}

// 색인을 아는 대조(3.60a.3절): 배열에 넣을 수 있는데 빠진 에셋만 낡은 것이다. 색인에 없거나 형식이
// 다른 에셋은 다시 저장해도 들지 않는다.
TEST(EditorAudio_ReferencesInSyncUsesIndex) {
    SoundScene scene("editor-sound-sync", "editor-sound-sync-engine");
    REQUIRE(scene.ready && scene.MakeGraph() && scene.MakeClip(LongPath, LongId, ClickFrames));
    EditorPackageSet& packages = scene.Packages();
    REQUIRE(packages.Open(FixedId(GraphId)));
    const soundgraph::SoundGraphPatchSources patches(scene.env.allocator);
    AssetId missing{};
    const auto inSync = [&](uint64 clip) noexcept {
        missing = AssetId{};
        const bool edited = scene.Write<SoundGraph>(
            GraphId, [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
                return scene.FillGraph(graph.document, true, clip);
            });
        auto result = soundgraph::SoundGraphReferencesInSync(packages.Registry(), packages.Access(),
                                                             RepresentativeOf(packages, GraphId),
                                                             patches, packages.Index(), missing);
        CHECK(edited && result);
        return result && result.Value();
    };
    CHECK(inSync(ClickId));
    CHECK(!inSync(LongId));
    CHECK(missing == FixedId(LongId));
    CHECK(inSync(NowhereId) && missing.IsNull());
    CHECK(inSync(PatchId) && missing.IsNull());
}

// 빠진 clip을 가리키는 대사는 그 자리를 비운 채 재생하지 않는다. 사운드가 아닌 에셋과 없는 에셋도
// 거부하고, 어느 길에서도 연 패키지가 남지 않는다.
TEST(EditorAudio_PrepareRejects) {
    SoundScene scene("editor-sound-rejects", "editor-sound-rejects-engine");
    REQUIRE(scene.ready && scene.MakeClip(ClickPath, ClickId, ClickFrames) &&
            scene.MakeClip(LongPath, LongId, ClickFrames));
    REQUIRE(scene.MakeLine({ClickId, LongId}));
    REQUIRE(scene.MakePatch(PatchPath, PatchId, 1.0f));
    EditorPackageSet& packages = scene.Packages();

    EditorSoundPreparer preparer(scene.env.allocator);
    EditorSoundFailure failure(scene.env.allocator);
    CHECK(preparer.Prepare(packages, FixedId(PatchId), failure).Error() == ErrorCode::TypeMismatch);
    CHECK(failure.problem == EditorSoundProblem::NotSound);
    CHECK(packages.Count() == 0);

    CHECK(!preparer.Prepare(packages, FixedId(NowhereId), failure));
    CHECK(failure.problem == EditorSoundProblem::Load);
    CHECK(packages.Count() == 0);

    editor::AssetOperationReport report(scene.env.allocator);
    REQUIRE(scene.scene.session.Delete(LongPath, editor::AssetDeleteMode::Force, report));
    CHECK(preparer.Prepare(packages, FixedId(LineId), failure).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(failure.problem == EditorSoundProblem::MissingReference);
    CHECK(failure.asset == FixedId(LineId));
    CHECK(packages.Count() == 0);
}

} // namespace editor_sound_preparer_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
