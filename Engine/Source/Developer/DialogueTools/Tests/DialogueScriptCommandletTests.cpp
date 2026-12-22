#include "DialogueScriptTestSupport.h"

#include <Localization/CodeTextId.h>

// 녹음 대본 명령 시험이다(Docs/Design/AudioSystem 3.59.6절 AU10g4): 대본의 열·합치기·정렬·번역
// 판정, 녹음 파일로 clip과 언어별 판 만들기·갱신·설정 물려받기, 실패가 다른 녹음을 막지 않음.
namespace dialogue_script_commandlet_tests_file {

using namespace rocks;
using namespace rocks::dialogue_test;

namespace {

constexpr TextId HaltText{0x4841, 1};
constexpr TextId GreetText{0x4841, 2};
constexpr TextId ReplyText{0x4841, 3};
constexpr StringView HaltLine = "/Game/Lines/Halt";
constexpr StringView GreetLine = "/Game/Lines/Greet";
constexpr StringView ClipFolder = "/Game/ImportedDialogue";
constexpr StringView VariantFolder = "/Game/Localized/ko/ImportedDialogue";
constexpr AssetId BareClipId{Guid{0x4449414c4f47ull, 21}};

Text Localized(TextId id, StringView source) noexcept {
    auto text = Text::Localized(id, CodeTextSourceRevision(source), source);
    CHECK(text);
    return text ? Move(text.Value()) : Text();
}

// 에셋 문구의 원문 항목이다.
void AppendSource(StringBuilderBase& out, TextId id, StringView source) noexcept {
    out.AppendFormat("    \"{}\": {{ source: \"", id)
        .Append(source)
        .Append("\", asset: \"/Game/Lines/Halt 0a000000-0000-0000-0000-000000000001\", "
                "field: \"spokenText\" },\n");
}

// 번역 항목이다. accepted가 거짓이면 확정하지 않은 번역이다.
void AppendTranslation(StringBuilderBase& out, TextId id, StringView text, StringView from,
                       bool accepted = true) noexcept {
    out.AppendFormat("    \"{}\": {{ text: \"", id)
        .Append(text)
        .Append("\", translatedFrom: \"")
        .Append(from)
        .Append("\", state: \"translated\"");
    if (accepted) {
        out.Append(", accepted: \"").Append(TextAcceptanceHash(text).View()).Append("\"");
    }

    out.Append(" },\n");
}

// Guard가 "Halt!", Queen이 "Yes?"라고 말하는 줄과 두 문구의 ko 번역이다.
bool MakeSmallProject(DialogueScene& scene) noexcept {
    const Text reply = Localized(ReplyText, "Yes?");
    const ContextSpec contexts[] = {{GuardId, QueenId, {}, nullptr},
                                    {QueenId, GuardId, {}, &reply}};
    StringBuilder<1024> sources(scene.allocator);
    AppendSource(sources, HaltText, "Halt!");
    AppendSource(sources, ReplyText, "Yes?");
    StringBuilder<1024> korean(scene.allocator);
    AppendTranslation(korean, HaltText, "멈춰!", "Halt!");
    AppendTranslation(korean, ReplyText, "왜?", "Yes?");
    return scene.MakeVoices() &&
           scene.MakeLine(HaltLine, HaltId, Localized(HaltText, "Halt!"), "Loud",
                          Span<const ContextSpec>(contexts)) &&
           sources.Status() && korean.Status() && scene.WriteTexts("en", sources.View()) &&
           scene.WriteTexts("ko", korean.View()) && scene.disk.MakeDirectory("Audio");
}

// 작은 프로젝트에 en 녹음 둘(100·200 frame)을 들인다.
bool ImportSmallProject(DialogueScene& scene) noexcept {
    return MakeSmallProject(scene) && scene.Export("en") == 0 && scene.Rows() == 2 &&
           scene.WriteWav(scene.Recording(0).View(), 100) &&
           scene.WriteWav(scene.Recording(1).View(), 200) && scene.Import("en") == 0;
}

} // namespace

// 열 전부: 같은 말하는 이의 같은 글자는 듣는 이와 줄이 달라도 한 줄이고, 말하는 이가 다르면 따로다.
TEST(DialogueScript_ExportColumns) {
    DialogueScene scene("dialogue-export-columns");
    REQUIRE(scene.ready);
    REQUIRE(scene.MakeVoices());
    const Text formula = Text::FromValue("=1+1, \"now\"\nplease");
    const Text empty;
    const ContextSpec halt[] = {
        {GuardId, QueenId, {}, nullptr},  {GuardId, CrowdId, QueenId, nullptr},
        {QueenId, GuardId, {}, &formula}, {{}, GuardId, {}, nullptr},
        {QueenId, GuardId, {}, &empty},   {QueenId, {}, {}, nullptr},
    };
    const ContextSpec greet[] = {{GuardId, {}, {}, nullptr}};
    REQUIRE(scene.MakeLine(HaltLine, HaltId, Localized(HaltText, "Halt!"), "Loud",
                           Span<const ContextSpec>(halt)));
    REQUIRE(scene.MakeLine(GreetLine, GreetId, Localized(GreetText, "Halt!"), "Tired",
                           Span<const ContextSpec>(greet)));
    // 언어별 판 폴더의 줄은 보지 않는다.
    REQUIRE(scene.MakeLine("/Game/Localized/ko/Lines/Halt", AssetId{Guid{0x4449414c4f47ull, 13}},
                           Text::FromValue("Not here"), {}, Span<const ContextSpec>(greet)));

    CHECK(scene.Export("en") == 0);
    CHECK(scene.Says("dialogue-script-export: en: 3 recordings, 0 recorded, 0 not translated, "
                     "2 incomplete\n"));
    REQUIRE(scene.Rows() == 3);
    CHECK(scene.script[0].cells.Size() == 12);
    // Guard의 줄은 Greet와 Halt를 합친 것이고 이름은 첫 단위(경로 순)의 것이다.
    CHECK(scene.Cell(0, "speaker") == "Guard");
    CHECK(scene.Cell(0, "speakerGender") == "Masculine");
    CHECK(scene.Cell(0, "speakerPlurality") == "Singular");
    CHECK(scene.Cell(0, "targets") == "Queen; Crowd");
    CHECK(scene.Cell(0, "targetGenders") == "Feminine; Mixed");
    CHECK(scene.Cell(0, "targetPluralities") == "Singular; Plural");
    CHECK(scene.Cell(0, "dialogue") == "Halt!");
    CHECK(scene.Cell(0, "direction") == "Tired\nLoud");
    CHECK(scene.Cell(0, "recorded") == "no");
    CHECK(scene.Cell(0, "lines") == "/Game/Lines/Greet; /Game/Lines/Halt");
    CHECK(scene.Cell(0, "recording").StartsWith("Greet_", StringComparison::CaseSensitive));
    CHECK(scene.Cell(0, "recording").ByteCount() == 6 + 12);
    auto keys = TryFormat(scene.allocator, "{}; {}", GreetText, HaltText);
    REQUIRE(keys);
    CHECK(scene.Cell(0, "keys") == keys.Value().View());
    // Queen의 줄 둘은 글자 순이고, 수식으로 읽힐 칸은 `'`를 앞세운다.
    CHECK(scene.Cell(1, "speaker") == "Queen");
    CHECK(scene.Cell(1, "dialogue") == "'=1+1, \"now\"\nplease");
    CHECK(scene.Cell(1, "keys").IsEmpty());
    CHECK(scene.Cell(2, "dialogue") == "Halt!");
    CHECK(scene.Cell(2, "targets").IsEmpty());
    if (scene.Rows() != 3 || !(scene.Cell(0, "speaker") == "Guard")) {
        scene.Show();
    }
}

// 확정했고 지금 원문 위인 번역만 싣는다. 번역하지 않는 글자는 원문 그대로다.
TEST(DialogueScript_ExportTranslations) {
    DialogueScene scene("dialogue-export-translations");
    REQUIRE(scene.ready);
    REQUIRE(scene.MakeVoices());
    constexpr TextId Ids[] = {{0x54, 1}, {0x54, 2}, {0x54, 3}, {0x54, 4}, {0x54, 5}, {0x54, 6}};
    const Text current = Localized(Ids[0], "Current");
    const Text stale = Localized(Ids[1], "Stale");
    const Text unaccepted = Localized(Ids[2], "Unaccepted");
    const Text missing = Localized(Ids[3], "Missing");
    // 번역 파일의 원문이 에셋의 지금 원문과 다르다(text-sync 전).
    const Text edited = Localized(Ids[4], "Edited");
    // 번역문의 자리 표시가 틀렸다(게임은 원문을 보인다).
    const Text broken = Localized(Ids[5], "Broken");
    const Text fixed = Text::FromValue("OK");
    const ContextSpec contexts[] = {
        {GuardId, {}, {}, &current}, {GuardId, {}, {}, &stale},  {GuardId, {}, {}, &unaccepted},
        {GuardId, {}, {}, &missing}, {GuardId, {}, {}, &edited}, {GuardId, {}, {}, &fixed},
        {GuardId, {}, {}, &broken},
    };
    REQUIRE(scene.MakeLine(HaltLine, HaltId, Text(), {}, Span<const ContextSpec>(contexts)));
    StringBuilder<2048> sources(scene.allocator);
    AppendSource(sources, Ids[0], "Current");
    AppendSource(sources, Ids[1], "Stale");
    AppendSource(sources, Ids[2], "Unaccepted");
    AppendSource(sources, Ids[3], "Missing");
    AppendSource(sources, Ids[4], "Before the edit");
    AppendSource(sources, Ids[5], "Broken");
    StringBuilder<2048> korean(scene.allocator);
    AppendTranslation(korean, Ids[0], "지금", "Current");
    AppendTranslation(korean, Ids[1], "낡음", "Old source");
    AppendTranslation(korean, Ids[2], "확정 전", "Unaccepted", false);
    AppendTranslation(korean, Ids[4], "고치기 전", "Before the edit");
    AppendTranslation(korean, Ids[5], "깨짐 {Bogus}", "Broken");
    REQUIRE(sources.Status() && korean.Status());
    REQUIRE(scene.WriteTexts("en", sources.View()) && scene.WriteTexts("ko", korean.View()));

    CHECK(scene.Export("ko") == 0);
    CHECK(scene.Says("ko: 2 recordings, 0 recorded, 5 not translated, 0 incomplete\n"));
    REQUIRE(scene.Rows() == 2);
    CHECK(scene.Cell(0, "dialogue") == "OK");
    CHECK(scene.Cell(1, "dialogue") == "지금");
    CHECK(scene.Complains("ko: warning: the translation files have 1 errors; "));

    // 깨진 번역 파일은 경고하고 읽은 것만 쓴다.
    REQUIRE(scene.disk.WriteFile("Content/Localization/ko/Assets/Dialogue.json5", "{ broken"));
    CHECK(scene.Export("ko") == 0);
    CHECK(scene.Complains("dialogue-script-export: ko: warning: the translation files have "));
    CHECK(scene.Rows() == 1);
}

// 코드는 번역·원문·줄 이름을 바꿔도 같고, 말하는 이나 글자 id가 다르면 다르다.
TEST(DialogueScript_CodesAreStable) {
    DialogueScene scene("dialogue-codes");
    REQUIRE(scene.ready);
    REQUIRE(MakeSmallProject(scene));
    REQUIRE(scene.Export("en") == 0);
    REQUIRE(scene.Rows() == 2);
    const auto codeOf = [&](usize row) noexcept {
        const StringView name = scene.Cell(row, "recording");
        String code(scene.allocator);
        CHECK(name.ByteCount() > 12);
        CHECK(code.TryAssign(name.SliceBytes(name.ByteCount() - 12, 12)));
        return code;
    };
    const String guard = codeOf(0);
    const String queen = codeOf(1);
    CHECK(!(guard.View() == queen.View()));

    REQUIRE(scene.Export("ko") == 0);
    REQUIRE(scene.Rows() == 2);
    CHECK(codeOf(0).View() == guard.View());
    CHECK(scene.Cell(0, "dialogue") == "멈춰!");

    REQUIRE(scene.MovePackage(HaltLine, "/Game/Lines/Stop"));
    REQUIRE(scene.Export("en") == 0);
    CHECK(codeOf(0).View() == guard.View());
    CHECK(codeOf(1).View() == queen.View());
    CHECK(scene.Cell(0, "recording").StartsWith("Stop_", StringComparison::CaseSensitive));
}

// 목소리를 열지 못하면 파일을 쓰지 않고 1로 끝난다. 잘못 쓴 인자는 2다.
TEST(DialogueScript_ExportFailures) {
    DialogueScene scene("dialogue-export-failures");
    REQUIRE(scene.ready);
    REQUIRE(scene.MakeVoices());
    const ContextSpec contexts[] = {{AssetId{Guid{0x4449414c4f47ull, 99}}, {}, {}, nullptr}};
    REQUIRE(scene.MakeLine(HaltLine, HaltId, Text::FromValue("Halt!"), {},
                           Span<const ContextSpec>(contexts)));
    CHECK(scene.Export("en") == 1);
    CHECK(scene.Complains("en: 1 dialogue lines or voices failed; nothing was written"));
    CHECK(!scene.disk.Exists("Script.csv"));

    const auto usage = [&](std::initializer_list<StringView> args) noexcept {
        return scene.Run(&commandlet_host::RunDialogueScriptExportCommand, args);
    };
    CHECK(usage({}) == 2);
    CHECK(usage({"--culture=en"}) == 2);
    CHECK(usage({"--out=a.csv"}) == 2);
    CHECK(usage({"--culture=en", "--culture=ko", "--out=a.csv"}) == 2);
    CHECK(usage({"--culture=en", "--out=a.csv", "--folder=x"}) == 2);
    CHECK(usage({"--culture=en", "--out=a.csv", "--wait=soon"}) == 2);
    CHECK(usage({"--culture=??", "--out=a.csv"}) == 2);
    CHECK(usage({"--culture=qps-ploc", "--out=a.csv"}) == 2);
    CHECK(usage({"--culture=en", "--out=a.csv", "--under=/Nowhere/x"}) == 1);
}

// en 들이기: 새 clip과 문맥 연결, 다시 부르면 그대로, 바뀐 파일만 갱신, 앞 이름을 바꾼 파일.
TEST(DialogueScript_ImportSource) {
    DialogueScene scene("dialogue-import-source");
    REQUIRE(scene.ready);
    REQUIRE(ImportSmallProject(scene));
    CHECK(scene.Says("dialogue-script-import: en: 2 imported, 0 updated, 0 unchanged, "
                     "0 without a recording, 0 not translated, 0 failed\n"));
    const String guard = scene.ClipPath(ClipFolder, scene.Cell(0, "recording"));
    const String queen = scene.ClipPath(ClipFolder, scene.Cell(1, "recording"));
    CHECK(scene.ClipIs(guard.View(), 100));
    CHECK(scene.ClipIs(queen.View(), 200));
    const AssetId guardClip = scene.IdOf(guard.View());
    CHECK(!guardClip.IsNull() && scene.ClipOf(HaltLine, 0) == guardClip);
    CHECK(scene.ClipOf(HaltLine, 1) == scene.IdOf(queen.View()));

    CHECK(scene.Import("en") == 0);
    CHECK(scene.Says("en: 0 imported, 0 updated, 2 unchanged, "));

    // 녹음실이 앞 이름과 코드의 대소문자를 바꿔도 맞는다.
    const String original = scene.Recording(0);
    REQUIRE(scene.disk.RemoveFile(original.View()));
    REQUIRE(scene.WriteWav(scene.Recording(0, "take2 ").View(), 150));
    CHECK(scene.Import("en") == 0);
    CHECK(scene.Says("en: 0 imported, 1 updated, 1 unchanged, "));
    CHECK(scene.ClipIs(guard.View(), 150));
    CHECK(scene.IdOf(guard.View()) == guardClip);

    CHECK(scene.Export("en") == 0);
    CHECK(scene.Says("en: 2 recordings, 2 recorded, "));
    CHECK(scene.Cell(0, "recorded") == "yes");

    // 걸린 clip을 열지 못하는 줄은 실패다(clip이 없는 줄로 보고 연결을 바꾸지 않는다).
    StringBuilder<256> file(scene.allocator);
    file.Append("Content/ImportedDialogue/").Append(scene.Cell(0, "recording")).Append(".rasset");
    REQUIRE(file.Status() && scene.disk.RemoveFile(file.View()));
    CHECK(scene.Import("en") == 1);
    CHECK(scene.Complains("dialogue-script-import: MissingDependency: /Game/Lines/Halt"));
    CHECK(!scene.Has(guard.View()));
    CHECK(scene.Export("en") == 1);
}

// 걸려 있던 clip(임시 음성)은 그대로 두고 그 설정을 새 clip이 물려받는다. 옮긴 clip은 그 자리에서
// 갱신한다. 합쳐진 단위는 파일 하나를 나눠 쓴다.
TEST(DialogueScript_ImportSourceKeepsSettings) {
    DialogueScene scene("dialogue-import-settings");
    REQUIRE(scene.ready);
    REQUIRE(MakeSmallProject(scene));
    const ContextSpec same[] = {{GuardId, {}, {}, nullptr}};
    REQUIRE(scene.MakeLine("/Game/Lines/Again", GreetId, Localized(GreetText, "Halt!"), {},
                           Span<const ContextSpec>(same)));
    REQUIRE(scene.Export("en") == 0);
    REQUIRE(scene.Rows() == 2);
    REQUIRE(scene.WriteWav(scene.Recording(0).View(), 100));
    CHECK(scene.Import("en", "--clip-folder=/Game/Temporary") == 0);
    // Again과 Halt의 Guard 단위가 같은 파일로 clip을 하나씩 만든다. Queen은 녹음이 없다.
    CHECK(scene.Says("en: 2 imported, 0 updated, 0 unchanged, 1 without a recording, "));
    const String made = scene.ClipPath("/Game/Temporary", scene.Cell(0, "recording"));
    REQUIRE(scene.Assign(made.View(), "volume=0.5"));

    // 코드가 맞는 clip은 옮겨도 그 자리에서 갱신된다(설정은 그대로다).
    REQUIRE(scene.MovePackage(made.View(), "/Game/Voice/Elsewhere_000000000000"));
    REQUIRE(
        scene.Assign("/Game/Lines/Halt", "contexts[1].clip=/Game/Voice/Elsewhere_000000000000"));
    // 코드가 다른 clip(임시 음성)은 녹음으로 보지 않는다.
    REQUIRE(scene.Export("en") == 0);
    CHECK(scene.Cell(1, "recorded") == "no");
    REQUIRE(scene.WriteWav(scene.Recording(1).View(), 300));
    CHECK(scene.Import("en") == 0);
    // Queen의 문맥에 걸린 clip은 코드가 달라 새 clip을 만들고 볼륨을 물려받는다.
    const String queen = scene.ClipPath(ClipFolder, scene.Cell(1, "recording"));
    CHECK(scene.ClipIs(queen.View(), 300, 0.5f));
    CHECK(scene.ClipIs("/Game/Voice/Elsewhere_000000000000", 100, 0.5f));
    CHECK(scene.ClipOf(HaltLine, 1) == scene.IdOf(queen.View()));

    REQUIRE(scene.MovePackage(queen.View(),
                              scene.ClipPath("/Game/Voice", scene.Cell(1, "recording")).View()));
    REQUIRE(scene.WriteWav(scene.Recording(1).View(), 350));
    CHECK(scene.Import("en") == 0);
    CHECK(scene.Says("en: 0 imported, 1 updated, "));
    CHECK(
        scene.ClipIs(scene.ClipPath("/Game/Voice", scene.Cell(1, "recording")).View(), 350, 0.5f));
    CHECK(!scene.Has(queen.View()));
}

// ko 들이기: 걸린 clip의 언어별 판을 만들고 설정을 물려받는다. 줄과 원문 clip은 그대로다.
TEST(DialogueScript_ImportVariants) {
    DialogueScene scene("dialogue-import-variants");
    REQUIRE(scene.ready);
    REQUIRE(ImportSmallProject(scene));
    const String guard = scene.ClipPath(ClipFolder, scene.Cell(0, "recording"));
    const String variant = scene.ClipPath(VariantFolder, scene.Cell(0, "recording"));
    REQUIRE(scene.Assign(guard.View(), "volume=0.25"));
    const AssetId clip = scene.ClipOf(HaltLine, 0);
    REQUIRE(scene.disk.RemoveFile(scene.Recording(1).View()));
    REQUIRE(scene.WriteWav(scene.Recording(0).View(), 170));

    CHECK(scene.Import("ko") == 0);
    CHECK(scene.Says("ko: 1 imported, 0 updated, 0 unchanged, 1 without a recording, "
                     "0 not translated, 0 failed\n"));
    CHECK(scene.ClipIs(variant.View(), 170, 0.25f));
    CHECK(scene.ClipIs(guard.View(), 100, 0.25f));
    CHECK(scene.ClipOf(HaltLine, 0) == clip);
    CHECK(!(scene.IdOf(variant.View()) == clip));

    CHECK(scene.Import("ko") == 0);
    CHECK(scene.Says("ko: 0 imported, 0 updated, 1 unchanged, "));
    REQUIRE(scene.WriteWav(scene.Recording(0).View(), 180));
    CHECK(scene.Import("ko") == 0);
    CHECK(scene.Says("ko: 0 imported, 1 updated, 0 unchanged, "));
    CHECK(scene.ClipIs(variant.View(), 180, 0.25f));

    CHECK(scene.Export("ko") == 0);
    CHECK(scene.Says("ko: 2 recordings, 1 recorded, "));
    CHECK(scene.Cell(0, "recorded") == "yes" && scene.Cell(1, "recorded") == "no");
    CHECK(scene.Import("ko", "--clip-folder=/Game/Other") == 2);
}

// 판을 만들 수 없는 때: 원문 clip 없음, 한 clip에 녹음 둘, 임포트하지 않은 판, 깨진 파일, 번역
// 없음.
TEST(DialogueScript_ImportVariantFailures) {
    DialogueScene scene("dialogue-variant-failures");
    REQUIRE(scene.ready);
    REQUIRE(MakeSmallProject(scene));
    REQUIRE(scene.Export("en") == 0);
    REQUIRE(scene.Rows() == 2);
    REQUIRE(scene.WriteWav(scene.Recording(0).View(), 100));
    CHECK(scene.Import("ko") == 1);
    CHECK(scene.Complains("NotFound: /Game/Lines/Halt: the dialogue has no clip; import the "
                          "source culture first"));

    CHECK(scene.Import("en") == 0);
    const String guard = scene.ClipPath(ClipFolder, scene.Cell(0, "recording"));
    const String variant = scene.ClipPath(VariantFolder, scene.Cell(0, "recording"));
    // 깨진 파일이면 복제한 판이 남지 않는다.
    REQUIRE(scene.disk.WriteFile(scene.Recording(0).View(), "not a sound"));
    CHECK(scene.Import("ko") == 1);
    CHECK(scene.Says("ko: 0 imported, 0 updated, 0 unchanged, 1 without a recording, "
                     "0 not translated, 1 failed\n"));
    CHECK(!scene.Has(variant.View()));

    // 한 clip을 두 단위가 쓰면 어느 녹음인지 정할 수 없다.
    StringBuilder<256> link(scene.allocator);
    link.Append("contexts[1].clip=").Append(guard.View());
    REQUIRE(link.Status() && scene.Assign(HaltLine, link.View()));
    REQUIRE(scene.WriteWav(scene.Recording(0).View(), 110));
    REQUIRE(scene.WriteWav(scene.Recording(1).View(), 120));
    CHECK(scene.Import("ko") == 1);
    CHECK(scene.Complains("two recordings match this clip: "));
    CHECK(!scene.Has(variant.View()));

    // 임포트하지 않은 판은 덮어쓰지 않는다.
    REQUIRE(scene.disk.RemoveFile(scene.Recording(1).View()));
    REQUIRE(scene.MakeBareClip(variant.View(), BareClipId));
    CHECK(scene.Import("ko") == 1);
    CHECK(scene.Complains("the clip was not imported, so it is not overwritten"));
    CHECK(scene.ClipIs(variant.View(), 0));

    // 번역이 없는 언어는 파일이 있어도 들이지 않는다.
    CHECK(scene.Import("ja") == 0);
    CHECK(scene.Says("ja: 0 imported, 0 updated, 0 unchanged, 0 without a recording, "
                     "2 not translated, 0 failed\n"));
}

// 파일 문제: 같은 코드 파일 둘은 그 코드만 실패하고 나머지는 들인다. 맞지 않는 파일은 경고다.
TEST(DialogueScript_ImportFileProblems) {
    DialogueScene scene("dialogue-file-problems");
    REQUIRE(scene.ready);
    REQUIRE(MakeSmallProject(scene));
    REQUIRE(scene.Export("en") == 0);
    REQUIRE(scene.Rows() == 2);
    REQUIRE(scene.WriteWav(scene.Recording(0, "a").View(), 100));
    REQUIRE(scene.WriteWav(scene.Recording(0, "b").View(), 100));
    REQUIRE(scene.WriteWav(scene.Recording(1).View(), 200));
    REQUIRE(scene.WriteWav("Audio/Notes.wav", 10));
    REQUIRE(scene.WriteWav("Audio/Old_0123456789ab.WAV", 10));
    REQUIRE(scene.disk.WriteFile("Audio/readme.txt", "ignored"));
    CHECK(scene.Import("en") == 1);
    CHECK(scene.Says("en: 1 imported, 0 updated, 0 unchanged, 0 without a recording, "
                     "0 not translated, 1 failed\n"));
    CHECK(scene.Complains("has the same recording code\n"));
    CHECK(scene.Complains("Notes.wav: warning: no dialogue uses this file\n"));
    CHECK(scene.Complains("Old_0123456789ab.WAV: warning: no dialogue uses this file\n"));
    CHECK(!scene.captured.error.View().Contains("readme"));
    CHECK(scene.ClipOf(HaltLine, 0).IsNull());
    CHECK(!scene.ClipOf(HaltLine, 1).IsNull());

    CHECK(scene.Import("en", "--clip-folder=/Engine/Voices") == 2);
    CHECK(scene.Run(&commandlet_host::RunDialogueScriptImportCommand,
                    {"--culture=en", "--audio=NoSuchRecordingFolder"}) == 1);
    CHECK(scene.Complains("cannot read the recording folder"));
}

} // namespace dialogue_script_commandlet_tests_file
