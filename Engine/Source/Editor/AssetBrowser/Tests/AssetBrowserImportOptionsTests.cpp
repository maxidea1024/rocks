#include "../../../Developer/AssetDatabase/Tests/AssetImportSequenceTestSupport.h"
#include "AssetBrowserActionsTestSupport.h"

#include "../Private/Actions/AssetBrowserImportOptionsMemory.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 임포트 창 흐름 시험이다(Docs/Design/RocksStrata 23.10절 9): 끌어 놓은 시퀀스 파일 묶기와 이름, 창
// → 충돌 → 가져오기 차례, 고른 옵션과 임포터, Cancel, 파일 하나의 진행 취소.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::asset_browser_actions_test;
using import_sequence_test::FrameImporter;
using import_sequence_test::FrameInfo;
using import_sequence_test::FrameReadHook;
using import_sequence_test::SequenceImporterName;

namespace {

// 창을 띄우고 짝을 이루는 시험 임포터의 정보다(OpenVDB 임포터 둘과 같은 모양).
AssetImporterInfo OptionsFrameInfo(bool sequence) noexcept {
    AssetImporterInfo info = FrameInfo(sequence);
    info.optionsType = IdOf<asset_fixture::TestImportOptions>();
    info.previewsOptions = true;
    info.reportsProgress = true;
    info.sequenceImporter = sequence ? StringView() : SequenceImporterName;
    return info;
}

// 원본마다 후보는 `5`, `6`이고 처음 값은 5다.
constexpr StringView FrameOne = "value=1\nlayers=5,6\n";
constexpr StringView FrameTwo = "value=2\nlayers=5,6\n";
constexpr StringView FrameThree = "value=4\nlayers=5,6\n";
constexpr int32 FirstScale = 5;
constexpr int32 SecondScale = 6;
constexpr int32 SecondScaleChoice = 2;

struct OptionsScene {
    OptionsScene(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : base(env, projectTag, engineTag, false),
          paths{String(env.allocator), String(env.allocator), String(env.allocator),
                String(env.allocator)},
          single(OptionsFrameInfo(false)), sequence(OptionsFrameInfo(true)) {
        auto first = base.fixture.importers.Register(single);
        auto second = base.fixture.importers.Register(sequence);
        ready = base.ready && first && second;
        if (first && second) {
            singleToken = Move(first.Value());
            sequenceToken = Move(second.Value());
        }
    }

    Result<void> Import(Span<const StringView> files) noexcept {
        return base.actions.Import(files, "/Game", base.done.Callback());
    }

    // 이어지지 않는 파일 name을 두고 가져올 목록에 더한다.
    bool Add(StringView name, StringView text) noexcept {
        return count < MaxFiles && base.Put(name, text, paths[count]) && ++count != 0;
    }

    // Add로 더한 파일들을 가져오고 목록을 비운다.
    bool ImportAdded() noexcept {
        StringView files[MaxFiles];
        for (usize at = 0; at < count; ++at) {
            files[at] = paths[at].View();
        }

        const bool imported = static_cast<bool>(Import(Span<const StringView>(files, count))) &&
                              !base.actions.IsBusy();
        for (String& path : paths) {
            path.Clear();
        }

        count = 0;
        return imported;
    }

    bool Has(StringView path) noexcept {
        return base.fixture.scene.Entry(path) != nullptr;
    }

    int32 ValueOf(StringView path) noexcept {
        return base.fixture.ValueOf(base.IdAt(path));
    }

    static constexpr usize MaxFiles = 4;

    ImportActionsScene base;
    String paths[MaxFiles];
    usize count = 0;
    FrameImporter single;
    FrameImporter sequence;
    AssetImporterRegistration singleToken;
    AssetImporterRegistration sequenceToken;
    bool ready = false;
};

// 임포터가 원본을 읽는 동안 진행 창의 Cancel을 누른다.
class CancelOnRead final : public FrameReadHook {
public:
    explicit CancelOnRead(ImportProgressHub& hub) noexcept : hub_(hub) {
    }

    void OnRead(AssetImportContext&, usize) noexcept override {
        cancelled += onPreview ? 0 : hub_.CancelBlocking();
    }

    void OnPreview() noexcept override {
        cancelled += onPreview ? hub_.CancelBlocking() : 0;
    }

    usize cancelled = 0;
    // 참이면 가져올 때가 아니라 창의 내용을 만들 때 누른다.
    bool onPreview = false;

private:
    ImportProgressHub& hub_;
};

// 임포터가 원본을 읽을 때마다 진행 창의 비율을 적는다.
class FractionOnRead final : public FrameReadHook {
public:
    FractionOnRead(Allocator& allocator, ImportProgressHub& hub) noexcept
        : fractions(allocator), hub_(hub) {
    }

    void OnRead(AssetImportContext&, usize) noexcept override {
        const ProgressTaskView* live = hub_.Pull() ? hub_.LiveBlocking() : nullptr;
        CHECK(fractions.TryPushBack(live != nullptr ? live->fraction : -1.0));
    }

    Array<double> fractions;

private:
    ImportProgressHub& hub_;
};

} // namespace

// 끌어 놓은 시퀀스 파일 셋은 창 한 번과 에셋 하나다. 이름은 번호와 끝의 '_'를 뗀다. 다른 시퀀스가
// 섞여 있어도 저마다 하나다.
TEST(AssetBrowserImportOptions_GroupsSequences) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OptionsScene scene(env, "options-sequence", "options-sequence-engine");
    REQUIRE(scene.ready);
    FakePrompter& prompter = scene.base.prompter;
    String smoke[3] = {String(env.allocator), String(env.allocator), String(env.allocator)};
    String fire[2] = {String(env.allocator), String(env.allocator)};
    REQUIRE(scene.base.Put("Smoke_0001.tframe", FrameOne, smoke[0]) &&
            scene.base.Put("Smoke_0002.tframe", FrameTwo, smoke[1]) &&
            scene.base.Put("Smoke_0003.tframe", FrameThree, smoke[2]) &&
            scene.base.Put("Fire-1.tframe", FrameOne, fire[0]) &&
            scene.base.Put("Fire-2.tframe", FrameTwo, fire[1]));

    const StringView files[] = {smoke[1].View(), fire[0].View(), smoke[0].View(), smoke[2].View(),
                                fire[1].View()};
    REQUIRE(scene.Import(files));
    CHECK(prompter.optionsAsked == 2 && prompter.importShown == 0 && !scene.base.actions.IsBusy());
    CHECK(prompter.lastCanSequence && prompter.lastSequence && prompter.lastFileCount == 2);
    CHECK(prompter.lastSequencePath.View() == "/Game/Fire-" &&
          prompter.lastSinglePath.View() == "/Game/Fire-1");
    CHECK(scene.sequence.calls == 2 && scene.single.calls == 0 &&
          scene.sequence.lastScale == FirstScale);
    CHECK(scene.ValueOf("/Game/Smoke") == 7 && scene.ValueOf("/Game/Fire-") == 3);
    CHECK(!scene.Has("/Game/Smoke_0001") && !scene.Has("/Game/Smoke_0002") &&
          !scene.Has("/Game/Smoke_0003"));
    CHECK(scene.base.done.select.Size() == 2);
}

// 확인란을 끄면 끌어 놓은 파일마다 따로 묻고 따로 가져온다. 끈 선택을 이어받아 다음 파일들도 처음
// 값이 파일 하나다.
TEST(AssetBrowserImportOptions_SplitsWhenSequenceIsOff) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OptionsScene scene(env, "options-split", "options-split-engine");
    REQUIRE(scene.ready);
    FakePrompter& prompter = scene.base.prompter;
    String one(env.allocator);
    String two(env.allocator);
    REQUIRE(scene.base.Put("Smoke_1.tframe", FrameOne, one) &&
            scene.base.Put("Smoke_2.tframe", FrameTwo, two));
    prompter.AnswerOptions({{.flip = true}, {.choice = SecondScaleChoice}});
    const StringView files[] = {one.View(), two.View()};
    REQUIRE(scene.Import(files));
    CHECK(prompter.optionsAsked == 2 && !prompter.lastSequence && prompter.lastCanSequence);
    CHECK(scene.single.calls == 2 && scene.sequence.calls == 0 &&
          scene.single.lastScale == SecondScale);
    CHECK(scene.ValueOf("/Game/Smoke_1") == 1 && scene.ValueOf("/Game/Smoke_2") == 2 &&
          !scene.Has("/Game/Smoke"));
}

// 시퀀스 이름 규칙이다: 끝의 '_'와 이름에 쓸 수 없는 ASCII 글자를 떼고 '-'는 둔다. 숫자뿐인 이름은
// 번호를 둔다. 파일이 하나여도 시퀀스로 가져올 수 있다.
TEST(AssetBrowserImportOptions_SequenceNames) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OptionsScene scene(env, "options-names", "options-names-engine");
    REQUIRE(scene.ready);
    FakePrompter& prompter = scene.base.prompter;
    const struct {
        StringView file;
        StringView path;
    } cases[] = {{"Cloud_. 01.tframe", "/Game/Cloud"},
                 {"0001.tframe", "/Game/0001"},
                 {"Ember-7.tframe", "/Game/Ember-"},
                 {"Plain.tframe", "/Game/Plain"},
                 // 이름에 쓸 수 없는 ASCII 아닌 구두점(U+3002)도 '_'로 남지 않는다.
                 {"Haze\u30023.tframe", "/Game/Haze"}};
    for (const auto& item : cases) {
        String path(env.allocator);
        REQUIRE(scene.base.Put(item.file, FrameOne, path));
        prompter.AnswerOptions({{.flip = true}});
        const usize asked = prompter.optionsAsked;
        const StringView files[] = {path.View()};
        REQUIRE(scene.Import(files));
        CHECK(prompter.optionsAsked == asked + 1 && !prompter.lastSequence);
        CHECK(prompter.lastSequencePath.View() == item.path && scene.Has(item.path));
    }

    CHECK(scene.sequence.calls == 5 && scene.single.calls == 0 && prompter.importShown == 0);
}

// 창의 Cancel은 남은 파일도 그만두고 실패가 아니다. 읽지 못한 파일은 창 없이 실패 줄이고 다음
// 파일로 간다. 고를 것이 없는 임포터는 묻지 않는다.
TEST(AssetBrowserImportOptions_CancelAndFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OptionsScene scene(env, "options-cancel", "options-cancel-engine");
    REQUIRE(scene.ready);
    FakePrompter& prompter = scene.base.prompter;
    String frame(env.allocator);
    String broken(env.allocator);
    String rock(env.allocator);
    REQUIRE(scene.base.Put("Frame.tframe", FrameOne, frame) &&
            scene.base.Put("Broken.tframe", "value=1\nerror=corrupt\n", broken) &&
            scene.base.Put("Rock.trock", "value=3\n", rock));

    // 창이 열린 동안은 바쁘고, 답하면 이어서 끝난다.
    prompter.defer = true;
    prompter.AnswerOptions({{.proceed = false}});
    const StringView cancelled[] = {frame.View(), rock.View()};
    REQUIRE(scene.Import(cancelled));
    CHECK(prompter.optionsAsked == 1 && scene.base.actions.IsBusy() && scene.base.done.calls == 0);
    REQUIRE(prompter.ReleaseOptions());
    prompter.defer = false;
    CHECK(!scene.base.actions.IsBusy() && scene.base.done.calls == 1 && prompter.importShown == 0);
    CHECK(!scene.Has("/Game/Frame") && !scene.Has("/Game/Rock"));

    const StringView failed[] = {broken.View(), rock.View()};
    REQUIRE(scene.Import(failed));
    CHECK(prompter.optionsAsked == 1 && prompter.importShown == 1 &&
          prompter.FailedFile(0, "Broken.tframe") && prompter.importSources.Size() == 1);
    CHECK(!scene.Has("/Game/Broken") && scene.ValueOf("/Game/Rock") == 3);
}

// 같은 임포터의 에셋이 있으면 Overwrite이고 새로 고른 옵션을 쓴다(id 유지). 확인란으로 이름과
// 임포터가 바뀌면 그 이름의 에셋으로 다시 판정한다(Replace).
TEST(AssetBrowserImportOptions_ConflictsUseChosenImporter) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OptionsScene scene(env, "options-conflict", "options-conflict-engine");
    REQUIRE(scene.ready);
    FakePrompter& prompter = scene.base.prompter;
    String frame(env.allocator);
    String rock(env.allocator);
    REQUIRE(scene.base.Put("Rock_1.tframe", FrameOne, frame) &&
            scene.base.Put("Rock.trock", "value=9\n", rock));
    const StringView frameOnly[] = {frame.View()};
    const StringView rockOnly[] = {rock.View()};
    REQUIRE(scene.Import(frameOnly));
    REQUIRE(scene.Import(rockOnly));
    const AssetId frameId = scene.base.IdAt("/Game/Rock_1");
    const AssetId rockId = scene.base.IdAt("/Game/Rock");
    REQUIRE(!frameId.IsNull() && !rockId.IsNull() && scene.single.lastScale == FirstScale);

    prompter.AnswerOptions({{.choice = SecondScaleChoice}});
    prompter.Answer({{AssetBrowserImportChoice::Overwrite, false}});
    REQUIRE(scene.Import(frameOnly));
    CHECK(prompter.conflictAsked == 1 && prompter.lastOverwrite &&
          scene.base.IdAt("/Game/Rock_1") == frameId && scene.single.lastScale == SecondScale);

    // 기록한 옵션이 재임포트에 그대로 쓰이고 창은 뜨지 않는다.
    scene.single.lastScale = 0;
    const usize asked = prompter.optionsAsked;
    const StringView reimport[] = {"/Game/Rock_1"};
    REQUIRE(scene.base.actions.Reimport(reimport, scene.base.done.Callback()));
    CHECK(prompter.optionsAsked == asked && scene.single.lastScale == SecondScale);

    prompter.AnswerOptions({{.flip = true}});
    prompter.Answer({{AssetBrowserImportChoice::Replace, false}});
    REQUIRE(scene.Import(frameOnly));
    CHECK(prompter.conflictAsked == 2 && !prompter.lastOverwrite &&
          prompter.conflictPath.View() == "/Game/Rock");
    CHECK(scene.sequence.calls == 1 && scene.ValueOf("/Game/Rock") == 1 &&
          !(scene.base.IdAt("/Game/Rock") == rockId));
}

// 다른 폴더의 같은 시퀀스와, 확장자만 다른 파일은 따로 가져오고 이름이 겹치지 않는다. 시퀀스에 든
// 파일은 남은 파일로 세지 않는다.
TEST(AssetBrowserImportOptions_SameNamesInOneDrop) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OptionsScene scene(env, "options-same", "options-same-engine");
    REQUIRE(scene.ready);
    FakePrompter& prompter = scene.base.prompter;
    String near[2] = {String(env.allocator), String(env.allocator)};
    String far[2] = {String(env.allocator), String(env.allocator)};
    String rock(env.allocator);
    REQUIRE(scene.base.fixture.scene.MakeDirectory(scene.base.fixture.scene.project.Root(),
                                                   "/SourceArt/Far"));
    REQUIRE(scene.base.Put("Smoke_1.tframe", FrameOne, near[0]) &&
            scene.base.Put("Smoke_2.tframe", FrameTwo, near[1]) &&
            scene.base.Put("Far/Smoke_1.tframe", FrameThree, far[0]) &&
            scene.base.Put("Far/Smoke_2.tframe", FrameThree, far[1]) &&
            scene.base.Put("Smoke.trock", "value=9\n", rock));
    const StringView files[] = {near[0].View(), far[0].View(), near[1].View(), rock.View(),
                                far[1].View()};
    REQUIRE(scene.Import(files));
    CHECK(prompter.optionsAsked == 2 && prompter.conflictAsked == 0 && prompter.importShown == 0);
    CHECK(scene.ValueOf("/Game/Smoke") == 3 && scene.ValueOf("/Game/Smoke1") == 8 &&
          scene.ValueOf("/Game/Smoke2") == 9);

    const StringView again[] = {near[0].View(), near[1].View()};
    prompter.Answer({{AssetBrowserImportChoice::Skip, false}});
    REQUIRE(scene.Import(again));
    CHECK(prompter.conflictAsked == 1 && !prompter.lastMore);
}

// 고른 옵션은 충돌과 편집 버리기를 차례로 물은 뒤에도 그대로 쓰인다(답이 모두 나중에 온다).
TEST(AssetBrowserImportOptions_KeepsChoicesThroughQuestions) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OptionsScene scene(env, "options-discard", "options-discard-engine");
    REQUIRE(scene.ready);
    FakePrompter& prompter = scene.base.prompter;
    String frame(env.allocator);
    REQUIRE(scene.base.Put("Frame.tframe", FrameOne, frame));
    const StringView files[] = {frame.View()};
    REQUIRE(scene.Import(files));
    const AssetId id = scene.base.IdAt("/Game/Frame");
    EditorPackageSet& set = scene.base.fixture.scene.session.Packages();
    REQUIRE(!id.IsNull() && set.Open(id) && set.MarkDirty(id));

    prompter.defer = true;
    prompter.AnswerOptions({{.choice = SecondScaleChoice}});
    prompter.Answer({{AssetBrowserImportChoice::Overwrite, false}});
    REQUIRE(scene.Import(files));
    REQUIRE(prompter.ReleaseOptions());
    CHECK(prompter.conflictAsked == 1 && prompter.discardAsked == 0 && scene.base.actions.IsBusy());
    REQUIRE(prompter.ReleaseConflict());
    CHECK(prompter.discardAsked == 1 && scene.base.actions.IsBusy());
    REQUIRE(prompter.ReleaseDiscard());
    CHECK(!scene.base.actions.IsBusy() && scene.single.lastScale == SecondScale &&
          scene.single.calls == 2 && scene.base.IdAt("/Game/Frame") == id);
}

// 진행 비율은 따로 가져올 파일 수로 나눈다: 시퀀스에 든 파일은 세지 않고, 나중에 온 답이 시퀀스를
// 풀면 그 파일들도 센다.
TEST(AssetBrowserImportOptions_ProgressCountsImports) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportProgressHub hub(env.allocator);
    REQUIRE(hub.ready);
    OptionsScene scene(env, "options-fraction", "options-fraction-engine");
    REQUIRE(scene.ready);
    FakePrompter& prompter = scene.base.prompter;
    String smoke[3] = {String(env.allocator), String(env.allocator), String(env.allocator)};
    String last(env.allocator);
    REQUIRE(scene.base.Put("Smoke_1.tframe", FrameOne, smoke[0]) &&
            scene.base.Put("Smoke_2.tframe", FrameTwo, smoke[1]) &&
            scene.base.Put("Smoke_3.tframe", FrameThree, smoke[2]) &&
            scene.base.Put("Last.tframe", FrameOne, last));
    FractionOnRead hook(env.allocator, hub);
    scene.single.hook = &hook;
    const StringView files[] = {smoke[0].View(), smoke[1].View(), smoke[2].View(), last.View()};
    REQUIRE(scene.Import(files));
    REQUIRE(hook.fractions.Size() == 1);
    CHECK(hook.fractions[0] >= 0.5 && hook.fractions[0] < 1.0);

    hook.fractions.Clear();
    prompter.defer = true;
    prompter.AnswerOptions({{.flip = true}});
    const StringView split[] = {smoke[0].View(), smoke[1].View()};
    REQUIRE(scene.Import(split));
    REQUIRE(prompter.ReleaseOptions());
    CHECK(scene.base.actions.IsBusy() && prompter.optionsAsked == 4);
    REQUIRE(prompter.ReleaseOptions());
    CHECK(!scene.base.actions.IsBusy());
    REQUIRE(hook.fractions.Size() == 2);
    CHECK(hook.fractions[0] >= 0.0 && hook.fractions[0] < 0.5);
    CHECK(hook.fractions[1] >= 0.5 && hook.fractions[1] < 1.0);
    CHECK(scene.Has("/Game/Smoke_1") && scene.Has("/Game/Smoke_2"));
}

// 창의 내용을 만드는 동안 취소하면 창을 띄우지 않고 남은 파일도 그만둔다. 창이 열리기 직전의
// Cancel은 답한 파일을 가져온 뒤 남은 파일을 건너뛴다.
TEST(AssetBrowserImportOptions_CancelsAroundTheWindow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportProgressHub hub(env.allocator);
    REQUIRE(hub.ready);
    OptionsScene scene(env, "options-around", "options-around-engine");
    REQUIRE(scene.ready);
    FakePrompter& prompter = scene.base.prompter;
    String frame(env.allocator);
    String rock(env.allocator);
    REQUIRE(scene.base.Put("Frame.tframe", FrameOne, frame) &&
            scene.base.Put("Rock.trock", "value=3\n", rock));
    const StringView files[] = {frame.View(), rock.View()};
    CancelOnRead hook(hub);
    hook.onPreview = true;
    scene.single.hook = &hook;
    REQUIRE(scene.Import(files));
    CHECK(hook.cancelled == 1 && prompter.optionsAsked == 0 && !scene.base.actions.IsBusy());
    CHECK(prompter.importShown == 0 && !scene.Has("/Game/Frame") && !scene.Has("/Game/Rock"));

    scene.single.hook = nullptr;
    usize cancelled = 0;
    prompter.defer = true;
    prompter.onOptions = Delegate<void()>::CreateLambda(
        [&hub, &cancelled]() noexcept { cancelled = hub.CancelBlocking(); });
    REQUIRE(scene.Import(files));
    REQUIRE(prompter.ReleaseOptions());
    CHECK(cancelled == 1 && !scene.base.actions.IsBusy());
    CHECK(scene.Has("/Game/Frame") && !scene.Has("/Game/Rock"));
}

// 파일이 하나여도 진행을 알리는 임포터면 취소할 수 있다. 임포터가 취소로 끝나면 실패 줄이 없고,
// Replace는 옛 에셋을 되살리며, 재임포트는 옛 내용이 남는다.
TEST(AssetBrowserImportOptions_CancelsOneFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportProgressHub hub(env.allocator);
    REQUIRE(hub.ready);
    OptionsScene scene(env, "options-progress", "options-progress-engine");
    REQUIRE(scene.ready);
    FakePrompter& prompter = scene.base.prompter;
    String frame(env.allocator);
    String rock(env.allocator);
    REQUIRE(scene.base.Put("Rock_1.tframe", FrameOne, frame) &&
            scene.base.Put("Rock.trock", "value=9\n", rock));
    const StringView frameOnly[] = {frame.View()};
    const StringView rockOnly[] = {rock.View()};
    REQUIRE(scene.Import(rockOnly));
    const AssetId rockId = scene.base.IdAt("/Game/Rock");
    REQUIRE(!rockId.IsNull() && hub.Pull());

    CancelOnRead hook(hub);
    scene.single.hook = &hook;
    scene.sequence.hook = &hook;
    prompter.defer = true;
    REQUIRE(scene.Import(frameOnly));
    REQUIRE(hub.Pull());
    REQUIRE(prompter.ReleaseOptions());
    CHECK(hook.cancelled == 1 && !scene.base.actions.IsBusy());
    CHECK(!scene.Has("/Game/Rock_1") && prompter.importShown == 0);

    // 창을 답한 뒤의 바퀴에서 취소했다. 충돌까지 물은 Replace도 같다.
    prompter.defer = false;
    prompter.AnswerOptions({{.flip = true}});
    prompter.Answer({{AssetBrowserImportChoice::Replace, false}});
    REQUIRE(scene.Import(frameOnly));
    CHECK(prompter.conflictAsked == 1 && hook.cancelled == 2 && prompter.importShown == 0);
    CHECK(scene.base.IdAt("/Game/Rock") == rockId && scene.ValueOf("/Game/Rock") == 9);
    CHECK(!scene.base.actions.IsBusy());

    scene.single.hook = nullptr;
    REQUIRE(scene.Import(frameOnly));
    REQUIRE(scene.ValueOf("/Game/Rock_1") == 1);
    scene.single.hook = &hook;
    REQUIRE(scene.base.Put("Rock_1.tframe", FrameThree, frame));
    REQUIRE(hub.Pull());
    const StringView reimport[] = {"/Game/Rock_1"};
    REQUIRE(scene.base.actions.Reimport(reimport, scene.base.done.Callback()));
    CHECK(hook.cancelled == 3 && prompter.importShown == 0 && scene.ValueOf("/Game/Rock_1") == 1);

    // 충돌에 Overwrite로 답한 임포트의 취소도 같다.
    prompter.Answer({{AssetBrowserImportChoice::Overwrite, false}});
    REQUIRE(scene.Import(frameOnly));
    CHECK(hook.cancelled == 4 && prompter.lastOverwrite && prompter.importShown == 0 &&
          !scene.base.actions.IsBusy() && scene.ValueOf("/Game/Rock_1") == 1);
}

// "나머지에도 적용"을 켜면 같은 임포터의 뒤 파일은 묻지 않고 같은 답으로 가져온다. 다른 임포터의
// 파일은 상관없다. 답은 다음 임포트에 남지 않는다(Docs/Design/Font 14.6절 2).
TEST(AssetBrowserImportOptions_AppliesToRemainingFiles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OptionsScene scene(env, "options-apply", "options-apply-engine");
    REQUIRE(scene.ready);
    FakePrompter& prompter = scene.base.prompter;

    // 임포터가 이름을 주지 않으면 켜는 곳이 없다.
    REQUIRE(scene.Add("Ash.tframe", FrameOne) && scene.Add("Bay.tframe", FrameOne));
    REQUIRE(scene.ImportAdded());
    CHECK(prompter.optionsAsked == 2 && prompter.applyOffered == 0);

    scene.single.offersApplyToAll = true;
    scene.sequence.offersApplyToAll = true;
    prompter.optionsAsked = 0;
    prompter.AnswerOptions({{.choice = SecondScaleChoice, .applyToAll = true}});
    REQUIRE(scene.Add("Cat.tframe", FrameOne) && scene.Add("Rock.trock", "value=3\n") &&
            scene.Add("Dog.tframe", FrameTwo) && scene.Add("Elk.tframe", FrameThree));
    const uint32 calls = scene.single.calls;
    REQUIRE(scene.ImportAdded());
    CHECK(prompter.optionsAsked == 1 && prompter.lastCanApply && !prompter.lastApply);
    CHECK(scene.single.calls == calls + 3 && scene.single.lastScale == SecondScale &&
          prompter.importShown == 0);
    CHECK(scene.Has("/Game/Cat") && scene.Has("/Game/Rock") && scene.Has("/Game/Dog") &&
          scene.Has("/Game/Elk"));

    // 다음 임포트는 다시 묻고 처음 값이다. 켜지 않으면 파일마다 묻는다. 마지막 파일에는 적용할
    // 나머지가 없다.
    prompter.optionsAsked = 0;
    prompter.applyOffered = 0;
    REQUIRE(scene.Add("Fox.tframe", FrameOne) && scene.Add("Gnu.tframe", FrameOne));
    REQUIRE(scene.ImportAdded());
    CHECK(prompter.optionsAsked == 2 && prompter.applyOffered == 1 && !prompter.lastCanApply &&
          prompter.lastSelected == 1 && scene.single.lastScale == FirstScale);

    // 시퀀스 임포터의 창은 뒤의 파일 하나짜리와 임포터가 달라 묻지 않는다.
    prompter.applyOffered = 0;
    REQUIRE(scene.Add("Hen_1.tframe", FrameOne) && scene.Add("Hen_2.tframe", FrameTwo) &&
            scene.Add("Ibis.tframe", FrameOne));
    REQUIRE(scene.ImportAdded());
    CHECK(prompter.applyOffered == 0 && scene.Has("/Game/Hen") && scene.Has("/Game/Ibis"));
}

// 앞의 답이 다음 파일에 맞지 않으면 맞는 칸은 고른 채, 확인란은 켠 채 다시 묻는다. 끄고 답하면 그
// 뒤의 파일도 묻는다. 도중에 Cancel하면 답을 버린다.
TEST(AssetBrowserImportOptions_AsksAgainWhenTheAnswerDoesNotFit) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OptionsScene scene(env, "options-again", "options-again-engine");
    REQUIRE(scene.ready);
    scene.single.offersApplyToAll = true;
    FakePrompter& prompter = scene.base.prompter;
    // 둘째 칸의 답 5가 없는 원본이다. 첫 칸의 답 6은 있다.
    constexpr StringView OtherLayers = "value=1\nlayers=7,6\n";

    prompter.AnswerOptions(
        {{.choice = SecondScaleChoice, .applyToAll = true}, {.applyToAll = true}});
    REQUIRE(scene.Add("Ash.tframe", FrameOne) && scene.Add("Bay.tframe", OtherLayers) &&
            scene.Add("Cat.tframe", OtherLayers));
    REQUIRE(scene.ImportAdded());
    CHECK(prompter.optionsAsked == 2 && prompter.lastCanApply && prompter.lastApply);
    CHECK(prompter.lastSelected == SecondScaleChoice && prompter.lastDefault == 1 &&
          scene.single.lastScale == SecondScale && scene.single.calls == 3);

    prompter.optionsAsked = 0;
    prompter.AnswerOptions({{.choice = SecondScaleChoice, .applyToAll = true}, {}, {}});
    REQUIRE(scene.Add("Dog.tframe", FrameOne) && scene.Add("Elk.tframe", OtherLayers) &&
            scene.Add("Fox.tframe", FrameOne) && scene.Add("Gnu.tframe", FrameOne));
    REQUIRE(scene.ImportAdded());
    CHECK(prompter.optionsAsked == 4 && !prompter.lastApply && prompter.lastSelected == 1 &&
          scene.single.lastScale == FirstScale);

    prompter.optionsAsked = 0;
    prompter.AnswerOptions({{.choice = SecondScaleChoice, .applyToAll = true}, {.proceed = false}});
    REQUIRE(scene.Add("Hen.tframe", FrameOne) && scene.Add("Ibis.tframe", OtherLayers) &&
            scene.Add("Jay.tframe", FrameOne));
    REQUIRE(scene.ImportAdded());
    CHECK(prompter.optionsAsked == 2 && scene.Has("/Game/Hen") && !scene.Has("/Game/Ibis") &&
          !scene.Has("/Game/Jay") && prompter.importShown == 0);
    REQUIRE(scene.Add("Kea.tframe", FrameOne) && scene.Add("Lynx.tframe", FrameOne));
    REQUIRE(scene.ImportAdded());
    CHECK(prompter.optionsAsked == 4 && prompter.lastSelected == 1);
}

// 답은 임포터와 칸의 경로로 찾는다. 답하지 않은 칸이 있으면 거짓이고, 적다가 할당이 실패하면 그
// 임포터의 답을 모두 잊는다.
TEST(AssetBrowserImportOptions_MemoryMatchesPaths) {
    SystemAllocator allocator;
    const auto fill = [&](AssetImportOptionPreview& out, usize rows) noexcept {
        AssetImportChoiceList list(allocator);
        for (const StringView value : {"off", "on"}) {
            AssetImportChoice choice(allocator);
            if (!choice.value.TryAssign(value) || !list.choices.TryPushBack(Move(choice))) {
                return false;
            }
        }

        return out.choiceLists.TryPushBack(Move(list)) && out.AddRow("first", {}, 0, 0, false) &&
               (rows == 1 || out.AddRow("second", {}, 0, 0, false));
    };
    FrameImporter single(OptionsFrameInfo(false));
    FrameImporter other(OptionsFrameInfo(true));
    AssetImportOptionPreview one(allocator);
    AssetImportOptionPreview two(allocator);
    REQUIRE(fill(one, 1) && fill(two, 2));
    one.rows[0].selected = 1;

    AssetBrowserImportOptionsMemory memory(allocator);
    REQUIRE(memory.Remember(single, one));
    CHECK(memory.Contains(single) && !memory.Contains(other));
    CHECK(!memory.Apply(other, two) && two.rows[0].selected == 0);
    CHECK(!memory.Apply(single, two) && two.rows[0].selected == 1 && two.rows[1].selected == 0);
    REQUIRE(memory.Remember(other, one) && memory.Remember(single, two));
    two.Reset();
    CHECK(memory.Apply(single, two) && two.rows[0].selected == 1);
    memory.Forget(single);
    CHECK(!memory.Contains(single) && memory.Contains(other));
    memory.Clear();
    CHECK(!memory.Contains(other));

    rocks::test::NFailAllocator failing(allocator);
    bool remembered = false;
    for (uint64 attempt = 1; !remembered; ++attempt) {
        AssetBrowserImportOptionsMemory kept(failing);
        failing.FailOnAttempt(attempt);
        auto done = kept.Remember(single, two);
        remembered = done.IsOk();
        failing.DisableFailure();
        CHECK(kept.Contains(single) == remembered);
        CHECK((remembered || done.Error() == ErrorCode::OutOfMemory));
    }
}

#endif
