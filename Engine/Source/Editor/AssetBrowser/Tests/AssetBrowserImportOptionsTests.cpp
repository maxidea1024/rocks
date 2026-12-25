#include "../../../Developer/AssetDatabase/Tests/AssetImportSequenceTestSupport.h"
#include "AssetBrowserActionsTestSupport.h"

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
        : base(env, projectTag, engineTag, false), single(OptionsFrameInfo(false)),
          sequence(OptionsFrameInfo(true)) {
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

    bool Has(StringView path) noexcept {
        return base.fixture.scene.Entry(path) != nullptr;
    }

    int32 ValueOf(StringView path) noexcept {
        return base.fixture.ValueOf(base.IdAt(path));
    }

    ImportActionsScene base;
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
        cancelled += hub_.CancelBlocking();
    }

    usize cancelled = 0;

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
                 {"Plain.tframe", "/Game/Plain"}};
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

    CHECK(scene.sequence.calls == 4 && scene.single.calls == 0 && prompter.importShown == 0);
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
}

#endif
