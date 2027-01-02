#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <HostConfig/HostSettings.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <SparksCompiler/LanguageCatalog.h>
#include <SparksTools/SparksCommand.h>
#include <TestSupport/Test.h>
#include "SparksToolsTestSupport.h"

// Sparks 엔진 binding(Docs/Design/SparksBinding.ko.md EI1a)의 C++ 쪽 시험이다. (1) 메타 컴파일러가
// 읽는 이름 표(SparksNames.json)가 컴파일러 목록과 같은지(B6 — 사본이 어긋나지 않게), (2) 빌드가
// 생성한 실제 엔진 schema로 Sparks 코드가 진단 없이 컴파일되는지(B9). 생성 규칙 자체(지정자·타입
// 대응·오류 코드)는 C# meta 시험(MetaTests.SparksBinding*)이 본다.
using namespace rocks;
using namespace rocks::sparks;
using namespace rocks::sparks::tools;
namespace sparks_tools_binding_tests_file {

using namespace rocks::test::sparks_tools;

namespace {

constexpr StringView NamesPath = "Programs/Rocks.MetaCompiler/SparksNames.json";

// 이름 표·schema 파일 읽기 상한이다(지금 수 KB — 엔진 schema는 수십 KB).
constexpr uint64 FileMaxBytes = 16 * 1024 * 1024;

constexpr usize PathCapacity = 4096;

bool ReadText(StringView path, Array<uint8>& bytes) noexcept {
    bool existed = false;
    return ReadWholeFile(platform::PhysicalFileSystem(), path, FileMaxBytes, bytes, existed) &&
           existed;
}

StringView TextOf(const Array<uint8>& bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

// path의 마지막 구분자(`/`·`\`) 앞까지의 길이다(없으면 0).
usize ParentLength(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/' && path.Data()[at - 1] != '\\') {
        --at;
    }

    return at == 0 ? 0 : at - 1;
}

bool Contains(const Array<StringView>& words, StringView word) noexcept {
    for (usize at = 0; at < words.Size(); ++at) {
        if (words[at] == word) {
            return true;
        }
    }

    return false;
}

// JSON 문자열 배열을 words에 넣는다. 문자열이 아니거나 겹치면 거짓이다.
bool Strings(JsonValue array, Array<StringView>& words) noexcept {
    if (!array.IsValid() || !array.IsArray()) {
        return false;
    }

    for (usize at = 0; at < array.Size(); ++at) {
        const JsonValue item = array.At(at);
        if (!item.IsString() || Contains(words, item.GetString()) ||
            !words.TryPushBack(item.GetString())) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(SparksBinding_NamesMatchCompiler) {
    SystemAllocator allocator;
    {
        char engine[PathCapacity];
        auto found = FindEngineDirectory(Span<char>(engine, PathCapacity));
        REQUIRE(found);
        // 엔진 폴더(`<저장소>/Engine`)의 부모가 저장소 뿌리다.
        const usize root = ParentLength(StringView(engine, found.Value()));
        REQUIRE(root > 0);
        auto path = Path::Combine(allocator, StringView(engine, root), NamesPath);
        REQUIRE(path);
        Array<uint8> bytes(allocator);
        REQUIRE(ReadText(path.Value().View(), bytes));
        JsonDocument document(allocator);
        REQUIRE(document.Parse(TextOf(bytes)).Succeeded());

        Array<StringView> owned(allocator);
        Array<StringView> hooks(allocator);
        Array<StringView> unity(allocator);
        Array<StringView> keywords(allocator);
        Array<StringView> reserved(allocator);
        REQUIRE(Strings(document.Root().Find("languageOwnedNames"), owned));
        REQUIRE(Strings(document.Root().Find("keywords"), keywords));
        REQUIRE(Strings(document.Root().Find("reservedNames"), reserved));
        REQUIRE(Strings(document.Root().Find("hooks"), hooks));
        REQUIRE(Strings(document.Root().Find("unityHookAliases"), unity));

        // 집합이 같다(크기가 같고 컴파일러의 이름이 모두 표에 있다 — 표에 겹침이 없음은 위에서
        // 봤다).
        CHECK(owned.Size() == LanguageOwnedNameCount());
        for (uint32 at = 0; at < LanguageOwnedNameCount(); ++at) {
            CHECK(Contains(owned, LanguageOwnedNameAt(at)));
        }

        CHECK(hooks.Size() == LanguageHooks().Size());
        for (const LanguageHook& hook : LanguageHooks()) {
            CHECK(Contains(hooks, hook.name));
        }

        usize unityHooks = 0;
        for (const UnityAlias& alias : UnityAliases()) {
            if (alias.hook) {
                ++unityHooks;
                CHECK(Contains(unity, alias.unity));
            }
        }

        CHECK(unity.Size() == unityHooks);

        // 키워드는 함수 매개변수 이름 검사가 쓴다(SparksBinding B13).
        CHECK(keywords.Size() == LanguageKeywordCount());
        for (uint32 at = 0; at < LanguageKeywordCount(); ++at) {
            CHECK(Contains(keywords, LanguageKeywordAt(at).name));
        }

        // 예약 이름은 노출 멤버 이름 검사가 쓴다(SparksBinding B13).
        CHECK(reserved.Size() == ReservedNameCount());
        for (uint32 at = 0; at < ReservedNameCount(); ++at) {
            CHECK(Contains(reserved, ReservedNameAt(at)));
        }
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

// 빌드 출력 `Metadata/`의 modules schema를 temp의 `Schemas/`로 옮긴다(SparksBinding B9 — 시험
// 실행 파일 `<출력>/bin/` 옆).
bool CopySchemas(Allocator& allocator, TempFolder& temp, Span<const StringView> modules) noexcept {
    char executable[PathCapacity];
    usize bytes = 0;
    if (!platform::GetExecutablePath(executable, PathCapacity, bytes)) {
        return false;
    }

    const usize bin = ParentLength(StringView(executable, bytes));
    const usize output = ParentLength(StringView(executable, bin));
    auto metadata = Path::Combine(allocator, StringView(executable, output), "Metadata");
    if (output == 0 || !metadata) {
        return false;
    }

    for (const StringView module : modules) {
        StringBuilder<128> name(allocator);
        StringBuilder<128> target(allocator);
        if (!name.TryAppendFormat("{}.sparkbind.json", module) ||
            !target.TryAppendFormat("Schemas/{}", name.View())) {
            return false;
        }

        auto source = Path::Combine(allocator, metadata.Value().View(), name.View());
        Array<uint8> text(allocator);
        if (!source || !ReadText(source.Value().View(), text) ||
            !temp.Write(target.View(), TextOf(text))) {
            return false;
        }
    }

    return true;
}

// Sparks 원본 하나를 검사한 종료 코드와 출력(요약·진단)이다.
struct EventCheck {
    int32 exit = 0;
    String output;
};

// modules의 schema로 Sparks 원본 하나를 검사한다.
EventCheck CheckWithSchemas(Allocator& allocator, Span<const StringView> modules,
                            StringView source) noexcept {
    EventCheck checked{ExitFailure, String(allocator)};
    TempFolder temp(allocator);
    if (!CopySchemas(allocator, temp, modules) ||
        !temp.Write("Pkg/SparksPackage.json5", Manifest) ||
        !temp.Write("Pkg/Probe.spark", source)) {
        return checked;
    }

    const String schemas = temp.PathOf("Schemas");
    const String package = temp.PathOf("Pkg");
    BufferOutput result(allocator);
    const StringView arguments[] = {"check", "--schema", schemas.View(), package.View()};
    checked.exit = RunCommand(allocator, platform::PhysicalFileSystem(), arguments, result);
    (void)checked.output.TryAssign(result.output.View());
    return checked;
}

// 이벤트 fixture(ReflectionTestFixtures EventBeacon)를 쓰는 원본을 검사한다.
EventCheck CheckWithEvents(Allocator& allocator, StringView source) noexcept {
    constexpr StringView Modules[] = {"CoreTypeBindings", "World", "ReflectionTestFixtures"};
    return CheckWithSchemas(allocator, Modules, source);
}

// UI 위젯 schema(UiWidget·UiScreens)로 검사한다(UiToolkit 21.5b절 — 네 모듈을 함께 읽어 패키지 안
// 타입 이름 겹침도 reader가 본다).
EventCheck CheckWithWidgets(Allocator& allocator, StringView source) noexcept {
    constexpr StringView Modules[] = {"CoreTypeBindings", "World", "UiWidget", "UiScreens"};
    return CheckWithSchemas(allocator, Modules, source);
}

// 애니메이션 컴포지션과 그래프를 쓰는 원본을 검사한다(Docs/Design/AnimationComposition 6.11절,
// Docs/Design/AnimationGraph 20.2절).
EventCheck CheckWithAnimation(Allocator& allocator, StringView source) noexcept {
    // WorldIntegration의 함수가 Material의 타입(MaterialBase)을 쓴다.
    // 볼륨은 VirtualTextureTypes의 에셋을 쓴다.
    constexpr StringView Modules[] = {"CoreTypeBindings", "World",    "Animation",
                                      "AnimationGraph",   "Material", "VirtualTextureTypes",
                                      "WorldIntegration"};
    return CheckWithSchemas(allocator, Modules, source);
}

} // namespace

// 빌드 출력 배치 `<출력>/bin/<실행 파일>` → `<출력>/Metadata/`에
// 기댄다(Docs/Design/SparksBinding.ko.md B9 — 폴더가 없으면 건너뛰지 않고 실패한다).
TEST(SparksBinding_EngineSchemasCompile) {
    SystemAllocator allocator;
    {
        // 읽을 모듈은 목록으로 정한다(도구·픽스처 모듈과 남은 옛 파일이 섞이지 않게).
        constexpr StringView Modules[] = {"CoreTypeBindings", "World", "Gameplay"};
        TempFolder temp(allocator);
        REQUIRE(CopySchemas(allocator, temp, Modules));

        // 실제 엔진 타입·필드를 읽는다(필드 타입이 기대와 같아야 대입·비교가 진단 없이 통과한다).
        REQUIRE(temp.Write("Pkg/SparksPackage.json5", Manifest));
        REQUIRE(
            temp.Write("Pkg/Probe.spark",
                       "fn Probe(a: Actor, s: SceneComponent, p: Pawn): bool {\n"
                       "    let root: SceneComponent? = a.RootComponent;\n"
                       "    let parts: Array<Component> = a.Components;\n"
                       "    let place: Transform = s.RelativeTransform;\n"
                       "    let parent: SceneComponent? = s.AttachParent;\n"
                       "    let moves: bool = s.Mobility == ComponentMobility.Movable;\n"
                       "    let shown: bool = s.Visible && !s.HiddenInGame;\n"
                       "    let fixed: bool = s.AbsoluteLocation || s.AbsoluteRotation || "
                       "s.AbsoluteScale;\n"
                       "    let component: Component = s;\n"
                       "    return a.Enabled && p.Enabled && component.Enabled && moves && shown "
                       "&& !fixed && root != null && parent == null && parts.AliveCount() > 0 && "
                       "place.Scale.X > 0.0;\n"
                       "}\n"));
        // 노출 함수(EI1b — SparksBinding B17)를 부른다: TryX → X·Pure 값·enum 인자. 계산 속성
        // RelativeLocation(EI1d — B37)을 읽고 대입하고 경로로 대입한다(SetRelativeLocation은 함수로
        // 보이지 않는다). 상태를 바꾸는 엔진 함수는 hook 문맥에서만 부를 수 있다(S0602 — 최상위
        // 함수는 안 된다).
        REQUIRE(temp.Write("Pkg/Mover.spark",
                           "class Mover : Actor {\n"
                           "    fn Move(s: SceneComponent): Result<void> {\n"
                           "        let local: vec3 = s.RelativeLocation;\n"
                           "        s.RelativeLocation = s.WorldLocation() + local;\n"
                           "        s.RelativeLocation.Z += 1.0;\n"
                           "        let placed: Transform = try s.WorldTransform();\n"
                           "        s.SetMobility(ComponentMobility.Movable);\n"
                           "        let shown: bool = s.IsVisible();\n"
                           "        _ = placed;\n"
                           "        _ = shown;\n"
                           "        return;\n"
                           "    }\n"
                           "\n"
                           "    on Start() {\n"
                           "        if (let root = RootComponent) {\n"
                           "            _ = Move(root);\n"
                           "            _ = root.SetEnabled(false);\n"
                           "            root.RequestDestroy();\n"
                           "        }\n"
                           "        _ = SetEnabled(true);\n"
                           "        RequestDestroy();\n"
                           "    }\n"
                           "}\n"));
        // 스크립트 단계 끝 적용 요청(ScriptRuntime 12장 15절 b2-D3)은 schema `deferred`로 보인다.
        {
            Array<uint8> world(allocator);
            REQUIRE(ReadText(temp.PathOf("Schemas/World.sparkbind.json").View(), world));
            const StringView text = TextOf(world);
            const StringView names[] = {"\"SetEnabled\"", "\"RequestDestroy\""};
            for (const StringView name : names) {
                usize at = text.Find(name, StringComparison::CaseSensitive);
                uint32 found = 0;
                while (at != StringView::NotFound) {
                    // 함수 객체(자기 "id" 뒤 ~ 다음 멤버·타입의 "id" 앞 — 매개변수에는 id가 없다)에
                    // deferred가 있다.
                    const usize own = text.Find("\"id\"", StringComparison::CaseSensitive,
                                                StringSearchDirection::FromStart, at);
                    const usize next = own == StringView::NotFound
                                           ? StringView::NotFound
                                           : text.Find("\"id\"", StringComparison::CaseSensitive,
                                                       StringSearchDirection::FromStart, own + 1);
                    const usize end = next == StringView::NotFound ? text.ByteCount() : next;
                    found += text.SliceBytes(at, end - at).Contains("\"deferred\"") ? 1 : 0;
                    at = text.Find(name, StringComparison::CaseSensitive,
                                   StringSearchDirection::FromStart, at + name.ByteCount());
                }

                CHECK(found == 2); // Actor·Component
            }
        }

        const String schemas = temp.PathOf("Schemas");
        const String package = temp.PathOf("Pkg");
        BufferOutput result(allocator);
        const StringView arguments[] = {"check", "--schema", schemas.View(), package.View()};
        CHECK(RunCommand(allocator, platform::PhysicalFileSystem(), arguments, result) ==
              ExitSuccess);
        // 원본 파일 하나가 모듈 하나다(Probe·Mover).
        CHECK(result.output.View() == "0 errors in 2 modules\n");
        CHECK(result.error.View().IsEmpty());

        // 쓰기 가능한 계산 속성의 setter는 함수로 노출하지 않는다(SL 10.3 — B37).
        REQUIRE(temp.Write("Pkg/Mover.spark",
                           "class Mover : Actor {\n"
                           "    on Start() {\n"
                           "        if (let root = RootComponent) {\n"
                           "            _ = root.SetRelativeLocation(root.WorldLocation());\n"
                           "        }\n"
                           "    }\n"
                           "}\n"));
        BufferOutput rejected(allocator);
        CHECK(RunCommand(allocator, platform::PhysicalFileSystem(), arguments, rejected) ==
              ExitFailure);
        CHECK(rejected.output.View().Contains("SetRelativeLocation"));

        // 편집 전용 필드 `label`은 Sparks에 보이지 않지만 같은 이름의 필드는 S0310이다(13절).
        REQUIRE(temp.Write("Pkg/Mover.spark", "class Mover : Actor {\n"
                                              "    var Label: string = \"\";\n"
                                              "}\n"));
        BufferOutput hidden(allocator);
        CHECK(RunCommand(allocator, platform::PhysicalFileSystem(), arguments, hidden) ==
              ExitFailure);
        CHECK(hidden.output.View().Contains("S0310", StringComparison::CaseSensitive));
        CHECK(hidden.output.View().Contains("'label'", StringComparison::CaseSensitive));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 노출 이벤트(Docs/Design/SparksBinding.ko.md EI1c B29): 생성된 fixture schema의 이벤트에 `on`
// handler(인자 일부 — 앞 인자만, 전부, 인자 없음, 약한 참조 인자)와 `await`가 진단 없이 컴파일되고,
// 인자 타입이 다른 handler는 S0810, 엔진 이벤트 `emit`은 S0811이다.
TEST(SparksBinding_EngineEventsCompile) {
    SystemAllocator allocator;
    {
        const EventCheck accepted = CheckWithEvents(
            allocator, "class Watcher : Actor {\n"
                       "    @edit var Source: EventBeacon?;\n"
                       "    @edit var Spare: EventBeacon?;\n"
                       "    var Total: int32 = 0;\n"
                       "\n"
                       "    on Source.Scored(amount: int32) { Total = Total + amount; }\n"
                       "    on Source.Tagged(label: string) { _ = label; }\n"
                       "    on Spare.Tagged(label: string, mood: BeaconMood) {\n"
                       "        if (mood == BeaconMood.Alert) { Total = Total + 1; }\n"
                       "        _ = label;\n"
                       "    }\n"
                       "    on Source.Pinged() { Total = Total + 1; }\n"
                       "    on Source.Linked(other: EventBeacon?) { _ = other; }\n"
                       "\n"
                       "    async fn Wait(beacon: EventBeacon) { await beacon.Pinged; }\n"
                       "}\n");
        CHECK(accepted.exit == ExitSuccess);
        CHECK(accepted.output.View() == "0 errors in 1 modules\n");

        const EventCheck mismatched =
            CheckWithEvents(allocator, "class Watcher : Actor {\n"
                                       "    @edit var Source: EventBeacon?;\n"
                                       "\n"
                                       "    on Source.Scored(amount: string) { _ = amount; }\n"
                                       "}\n");
        CHECK(mismatched.exit == ExitFailure);
        CHECK(mismatched.output.View().Contains("S0810", StringComparison::CaseSensitive));

        const EventCheck emitted = CheckWithEvents(
            allocator, "class Watcher : Actor {\n"
                       "    fn Ring(beacon: EventBeacon) { emit beacon.Pinged(); }\n"
                       "}\n");
        CHECK(emitted.exit == ExitFailure);
        CHECK(emitted.output.View().Contains("S0811", StringComparison::CaseSensitive));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 위젯 이벤트는 스크립트에 노출된다(UiToolkit 21.5b절 UW9h — SparksBinding B28): 필드 원천
// handler(인자 없음·float·string + enum·struct 필드 읽기·기반 클래스 이벤트)와 await가 통과하고,
// 인자 타입이 다르면 S0810, 노출하지 않은 이벤트(Name 인자 TabSelected)는 연결할 수 없다.
TEST(SparksBinding_WidgetEventsCompile) {
    SystemAllocator allocator;
    {
        const EventCheck accepted = CheckWithWidgets(
            allocator,
            "class MenuDriver : Actor {\n"
            "    @edit var Ok: ButtonWidget?;\n"
            "    @edit var Loudness: SliderWidget?;\n"
            "    @edit var Entry: EditableTextWidget?;\n"
            "    @edit var Agree: CheckBoxWidget?;\n"
            "    @edit var Keys: InputKeySelectorWidget?;\n"
            "    @edit var Popup: MenuAnchorWidget?;\n"
            "    @edit var Choice: ComboBoxStringWidget?;\n"
            "    @edit var Amount: SpinBoxWidget?;\n"
            "    var Total: int32 = 0;\n"
            "\n"
            "    on Ok.Clicked() { Total = Total + 1; }\n"
            "    on Loudness.ValueChanged(value: float32) { _ = value; }\n"
            "    on Entry.TextCommitted(text: string, reason: WidgetTextCommitReason) {\n"
            "        if (reason == WidgetTextCommitReason.Enter) { Total = Total + 1; }\n"
            "        _ = text;\n"
            "    }\n"
            "    on Agree.StateChanged(state: WidgetCheckState) {\n"
            "        if (state == WidgetCheckState.Indeterminate) { Total = 0; }\n"
            "    }\n"
            "    on Keys.KeySelected(chord: InputChordValue) {\n"
            "        if (chord.Control && !chord.Shift) { Total = Total + 1; }\n"
            "        _ = chord.KeyName;\n"
            "    }\n"
            "    on Popup.MenuOpenChanged(isOpen: bool) { _ = isOpen; }\n"
            "    on Choice.SelectionChanged(index: int32, cause: WidgetSelectionCause) {\n"
            "        if (cause == WidgetSelectionCause.Pointer) { Total = index; }\n"
            "    }\n"
            "    on Amount.ValueCommitted(value: float32, reason: WidgetSpinCommitReason) {\n"
            "        if (reason == WidgetSpinCommitReason.ArrowKey) { Total = Total + 1; }\n"
            "        _ = value;\n"
            "    }\n"
            "    on Amount.BeginSliderMovement() { Total = Total + 1; }\n"
            "\n"
            "    async fn Wait(button: ButtonWidget) { await button.Clicked; }\n"
            "}\n");
        CHECK(accepted.exit == ExitSuccess);
        CHECK(accepted.output.View() == "0 errors in 1 modules\n");

        const EventCheck mismatched = CheckWithWidgets(
            allocator, "class MenuDriver : Actor {\n"
                       "    @edit var Loudness: SliderWidget?;\n"
                       "\n"
                       "    on Loudness.ValueChanged(value: string) { _ = value; }\n"
                       "}\n");
        CHECK(mismatched.exit == ExitFailure);
        CHECK(mismatched.output.View().Contains("S0810", StringComparison::CaseSensitive));

        const EventCheck hidden =
            CheckWithWidgets(allocator, "class MenuDriver : Actor {\n"
                                        "    @edit var Tabs: ScreenTabListWidget?;\n"
                                        "\n"
                                        "    on Tabs.TabSelected() { }\n"
                                        "}\n");
        CHECK(hidden.exit == ExitFailure);
        CHECK(hidden.output.View().Contains("S0808", StringComparison::CaseSensitive));
        CHECK(hidden.output.View().Contains("TabSelected", StringComparison::CaseSensitive));

        // 타입은 보인다 — 빠진 것은 이벤트뿐이다(위 실패가 타입 해석 실패가 아님).
        const EventCheck visible =
            CheckWithWidgets(allocator, "class MenuDriver : Actor {\n"
                                        "    @edit var Tabs: ScreenTabListWidget?;\n"
                                        "}\n");
        CHECK(visible.exit == ExitSuccess);
        CHECK(visible.output.View() == "0 errors in 1 modules\n");
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 목록 엔트리 계약은 스크립트에 보인다(UiToolkit 53.7.5절 6항 a — Sparks 루트 타입 `Object?`):
// Sparks 클래스가 IUserObjectListEntry를 구현하고(항목 인자 `Object?`와 기반 IUserListEntry의 네
// 함수 — 엔진 interface는 C++ 기본 본문이 있어도 모든 함수를 구현한다, S0324) 스크립트가 엔트리에
// 항목을 넘길 수 있다. 함수가 빠지거나 인자 타입이 다르면 S0324다.
TEST(SparksBinding_ObjectListEntryCompiles) {
    SystemAllocator allocator;
    {
        const EventCheck accepted = CheckWithWidgets(
            allocator, "class RowProbe : Actor, IUserObjectListEntry {\n"
                       "    var Seen: int32 = 0;\n"
                       "\n"
                       "    fn OnListItemObjectSet(item: Object?) {\n"
                       "        _ = item;\n"
                       "        Seen = Seen + 1;\n"
                       "    }\n"
                       "\n"
                       "    fn OnItemSelectionChanged(selected: bool) {\n"
                       "        if (selected) { Seen = Seen + 10; }\n"
                       "    }\n"
                       "\n"
                       "    fn OnItemExpansionChanged(expanded: bool) { _ = expanded; }\n"
                       "\n"
                       "    fn OnEntryReleased() { Seen = 0; }\n"
                       "\n"
                       "    fn IsListItemSelectable(): bool { return Seen >= 0; }\n"
                       "}\n"
                       "\n"
                       "class Feeder : Actor {\n"
                       "    fn Feed(entry: IUserObjectListEntry, item: Object?) {\n"
                       "        entry.OnListItemObjectSet(item);\n"
                       "    }\n"
                       "}\n");
        CHECK(accepted.exit == ExitSuccess);
        CHECK(accepted.output.View() == "0 errors in 1 modules\n");

        // 기반 interface 함수가 빠졌다.
        const EventCheck missing =
            CheckWithWidgets(allocator, "class RowProbe : Actor, IUserObjectListEntry {\n"
                                        "    fn OnListItemObjectSet(item: Object?) { _ = item; }\n"
                                        "}\n");
        CHECK(missing.exit == ExitFailure);
        CHECK(missing.output.View().Contains("S0324", StringComparison::CaseSensitive));
        CHECK(missing.output.View().Contains("IUserListEntry.OnEntryReleased",
                                             StringComparison::CaseSensitive));
        CHECK(!missing.output.View().Contains("IUserObjectListEntry.OnListItemObjectSet",
                                              StringComparison::CaseSensitive));

        // 항목 인자 타입이 다르다.
        const EventCheck mismatched = CheckWithWidgets(
            allocator, "class RowProbe : Actor, IUserObjectListEntry {\n"
                       "    fn OnListItemObjectSet(item: int32) { _ = item; }\n"
                       "    fn OnItemSelectionChanged(selected: bool) { _ = selected; }\n"
                       "    fn OnItemExpansionChanged(expanded: bool) { _ = expanded; }\n"
                       "    fn OnEntryReleased() { }\n"
                       "    fn IsListItemSelectable(): bool { return true; }\n"
                       "}\n");
        CHECK(mismatched.exit == ExitFailure);
        CHECK(mismatched.output.View().Contains("S0324", StringComparison::CaseSensitive));
        CHECK(mismatched.output.View().Contains("OnListItemObjectSet",
                                                StringComparison::CaseSensitive));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 애니메이션 컴포지션의 함수와 이벤트는 스크립트에 보인다(Docs/Design/AnimationComposition 6.11절).
// 재생, 조작, 조회와 세 이벤트를 쓰는 원본이 진단 없이 컴파일되고, 인자 타입이 다른 handler는
// S0810이다.
TEST(SparksBinding_AnimationCompositionCompiles) {
    SystemAllocator allocator;
    {
        const EventCheck accepted = CheckWithAnimation(
            allocator,
            "class Fighter : Actor {\n"
            "    @edit var Body: SkeletalMeshComponent?;\n"
            "    @edit var Attack: Soft<AnimationComposition>?;\n"
            "    @edit var Nod: Soft<AnimationClip>?;\n"
            "    var Current: AnimationCompositionHandle?;\n"
            "    var Hits: int32 = 0;\n"
            "\n"
            "    fn Swing(mesh: SkeletalMeshComponent): Result<void> {\n"
            "        try mesh.PreloadAnimationComposition(Attack);\n"
            "        try mesh.PreloadSlotClip(Nod);\n"
            "        let handle = try mesh.PlayAnimationComposition(Attack, 1.0, \"\");\n"
            "        Current = handle;\n"
            "        let other = try mesh.PlayAnimationCompositionFrom(Attack, 1.0, 0.5, false, "
            "null);\n"
            "        try mesh.FollowAnimationComposition(other, mesh, handle);\n"
            "        try mesh.StopFollowingAnimationComposition(other);\n"
            "        _ = try mesh.PlayClipInSlot(Nod, \"Face\", 0.25, 0.25, 1.0, 1.0, -1.0, "
            "0.0);\n"
            "        try mesh.SetNextAnimationCompositionSection(handle, \"Loop\", \"\");\n"
            "        try mesh.SetAnimationCompositionPosition(handle, 0.5, true);\n"
            "        try mesh.SetAnimationCompositionPlayRate(handle, 2.0);\n"
            "        try mesh.SetAnimationCompositionPaused(handle, false);\n"
            "        try mesh.StopAnimationComposition(handle, 0.2);\n"
            "        try mesh.StopAnimationCompositionsInGroup(\"DefaultGroup\", null);\n"
            "        try mesh.StopAllAnimationCompositions(null);\n"
            "        return;\n"
            "    }\n"
            "\n"
            "    fn IsLooping(mesh: SkeletalMeshComponent): bool {\n"
            "        if (let active = mesh.ActiveAnimationComposition(\"DefaultGroup\")) {\n"
            "            if (let status = mesh.FindAnimationComposition(active)) {\n"
            "                return status.Section == \"Loop\" && !status.Loading && "
            "!status.Paused && !status.BlendingOut && !status.ReachedEnd && status.Weight > 0.5 "
            "&& status.Position >= 0.0 && status.PlayRate > 0.0;\n"
            "            }\n"
            "        }\n"
            "        return false;\n"
            "    }\n"
            "\n"
            "    on Start() {\n"
            "        if (let mesh = Body) {\n"
            "            _ = Swing(mesh);\n"
            "            if (IsLooping(mesh)) { Hits = 0; }\n"
            "        }\n"
            "    }\n"
            "\n"
            "    on Body.ClipEvent(name: string, type: string, clipEvent: "
            "SkeletalMeshClipEvent) {\n"
            "        if (name == \"ComboWindow\" && type != \"Effect\" && clipEvent.Immediate && "
            "clipEvent.EventTime >= 0.0 && "
            "clipEvent.Phase == ClipEventPhase.Triggered) {\n"
            "            if (let mesh = Body) {\n"
            "                _ = mesh.JumpToAnimationCompositionSection(clipEvent.Composition, "
            "\"Swing2\");\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "\n"
            "    on Body.AnimationCompositionChanged(change: AnimationCompositionChange, section: "
            "string) {\n"
            "        if (let playing = Current) {\n"
            "            if (change.Handle.Id == playing.Id && change.Kind == "
            "AnimationCompositionChangeKind.Ended && !change.Interrupted) {\n"
            "                Hits = Hits + 1;\n"
            "            }\n"
            "        }\n"
            "        if (section == \"Loop\" && change.Reason == "
            "AnimationCompositionNotStartedReason.None) { Hits = 0; }\n"
            "    }\n"
            "\n"
            "    on Body.AllAnimationCompositionsEnded() { Current = null; }\n"
            "}\n");
        CHECK(accepted.exit == ExitSuccess);
        CHECK(accepted.output.View() == "0 errors in 1 modules\n");

        const EventCheck mismatched =
            CheckWithAnimation(allocator, "class Fighter : Actor {\n"
                                          "    @edit var Body: SkeletalMeshComponent?;\n"
                                          "\n"
                                          "    on Body.ClipEvent(name: int32) { _ = name; }\n"
                                          "}\n");
        CHECK(mismatched.exit == ExitFailure);
        CHECK(mismatched.output.View().Contains("S0810", StringComparison::CaseSensitive));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 가상 텍스처 볼륨이 내놓는 것이다(Docs/Design/VirtualTexture 9.1.3절). 가상 텍스처를 읽고 바꾸고,
// 다시 그리고, 미리 부른다. 번호는 스크립트가 만들지 못한다.
TEST(SparksBinding_VirtualTextureVolumeCompiles) {
    SystemAllocator allocator;
    {
        const EventCheck accepted = CheckWithAnimation(
            allocator,
            "class Teleporter : Actor {\n"
            "    @edit var Ground: VirtualTextureVolumeComponent?;\n"
            "    @edit var Winter: Soft<RuntimeVirtualTexture>?;\n"
            "    var Pending: VirtualTexturePreloadHandle?;\n"
            "\n"
            "    fn Prepare(volume: VirtualTextureVolumeComponent, low: vec3, high: vec3): "
            "Result<void> {\n"
            "        let before: Soft<RuntimeVirtualTexture>? = volume.VirtualTexture;\n"
            "        if (before == null) { volume.VirtualTexture = Winter; }\n"
            "        try volume.InvalidateBounds(low, high, true);\n"
            "        volume.InvalidateAll(false);\n"
            "        Pending = try volume.PreloadBounds(low, high, 0);\n"
            "        return;\n"
            "    }\n"
            "\n"
            "    fn IsReady(volume: VirtualTextureVolumeComponent): bool {\n"
            "        if (let handle = Pending) { return volume.IsPreloadFinished(handle); }\n"
            "        return true;\n"
            "    }\n"
            "\n"
            "    on Start() {\n"
            "        if (let volume = Ground) {\n"
            "            _ = Prepare(volume, volume.WorldLocation(), volume.WorldLocation());\n"
            "            if (!IsReady(volume)) {\n"
            "                if (let handle = Pending) { volume.CancelPreload(handle); }\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "}\n");
        CHECK(accepted.exit == ExitSuccess);
        CHECK(accepted.output.View() == "0 errors in 1 modules\n");

        const EventCheck made =
            CheckWithAnimation(allocator, "class Teleporter : Actor {\n"
                                          "    var Pending: VirtualTexturePreloadHandle = "
                                          "VirtualTexturePreloadHandle();\n"
                                          "}\n");
        CHECK(made.exit == ExitFailure);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 애니메이션 속성을 읽는 함수도 스크립트에 보인다(Docs/Design/AnimationRuntime 10.5절).
TEST(SparksBinding_AnimationAttributesCompile) {
    SystemAllocator allocator;
    {
        const EventCheck accepted = CheckWithAnimation(
            allocator,
            "class Runner : Actor {\n"
            "    @edit var Body: SkeletalMeshComponent?;\n"
            "    var Combo: int32 = 0;\n"
            "\n"
            "    fn Reach(mesh: SkeletalMeshComponent): float32 {\n"
            "        let heat = mesh.AnimationAttributeFloat(\"hand\", \"Heat\", "
            "AnimationAttributeLookup.BoneOnly) ?? 0.0;\n"
            "        let aim = mesh.AnimationAttributeVector(\"hand\", \"Aim\", "
            "AnimationAttributeLookup.ImmediateParent) ?? vec3(0.0, 0.0, 0.0);\n"
            "        if (let turn = mesh.AnimationAttributeQuaternion(\"hand\", \"Turn\", "
            "AnimationAttributeLookup.BoneOnly)) {\n"
            "            let kept: quat = turn;\n"
            "            _ = kept;\n"
            "        }\n"
            "        if (let grip = mesh.AnimationAttributeTransform(\"hand\", \"Grip\", "
            "AnimationAttributeLookup.BoneOnly)) {\n"
            "            let place: Transform = grip;\n"
            "            return heat + float32(place.Scale.X);\n"
            "        }\n"
            "        return heat + float32(aim.X);\n"
            "    }\n"
            "\n"
            "    on Tick() {\n"
            "        if (let mesh = Body) {\n"
            "            if (let note = mesh.AnimationAttributeText(\"root\", \"Note\", "
            "AnimationAttributeLookup.ParentHierarchy)) {\n"
            "                if (note == \"Swing\" && Reach(mesh) > 0.5) {\n"
            "                    Combo = mesh.AnimationAttributeInt(\"root\", \"Step\", "
            "AnimationAttributeLookup.ParentHierarchy) ?? 0;\n"
            "                }\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "}\n");
        CHECK(accepted.exit == ExitSuccess);
        CHECK(accepted.output.View() == "0 errors in 1 modules\n");
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 애니메이션 그래프의 함수와 이벤트도 스크립트에 보인다(Docs/Design/AnimationGraph 20.2절). 모든
// 함수와 이벤트를 쓰는 원본이 진단 없이 컴파일되고, 인자 타입이 다른 handler는 S0810이다.
TEST(SparksBinding_AnimationGraphCompiles) {
    SystemAllocator allocator;
    {
        const EventCheck accepted = CheckWithAnimation(
            allocator,
            "class Runner : Actor {\n"
            "    @edit var Body: SkeletalMeshComponent?;\n"
            "    @edit var Moves: Soft<AnimationGraph>?;\n"
            "    @edit var Rifle: Soft<AnimationGraph>?;\n"
            "    @edit var LookAt: Soft<AnimationGraph>?;\n"
            "    var Speed: float32 = 0.0;\n"
            "    var Landings: int32 = 0;\n"
            "\n"
            "    fn Prepare(mesh: SkeletalMeshComponent): Result<void> {\n"
            "        try mesh.SetAnimationGraph(Moves);\n"
            "        try mesh.SetPostProcessGraph(LookAt);\n"
            "        mesh.SetPostProcessEnabled(true);\n"
            "        try mesh.SetAnimationLayer(\"Upper\", Rifle);\n"
            "        try mesh.ResetAnimationLayer(\"Lower\");\n"
            "        try mesh.SetAnimationParameterBool(\"IsAiming\", true);\n"
            "        try mesh.SetAnimationParameterInt(\"Weapon\", 2);\n"
            "        try mesh.SetAnimationParameterVec2(\"Lean\", vec2(0.0, 1.0));\n"
            "        try mesh.SetAnimationParameterVec3(\"PostProcess/Target\", vec3(1.0, 2.0, "
            "3.0));\n"
            "        try mesh.SetAnimationParameterName(\"Stance\", \"Crouch\");\n"
            "        try mesh.RequestAnimationTransition(\"Jump\", 0.2);\n"
            "        mesh.ClearAnimationTransitionRequests(\"Jump\");\n"
            "        return;\n"
            "    }\n"
            "\n"
            "    fn IsCrouching(mesh: SkeletalMeshComponent): bool {\n"
            "        if (!mesh.IsAnimationGraphPlaying() || "
            "mesh.IsAnimationLayerLoadPending(\"Upper\")) {\n"
            "            return false;\n"
            "        }\n"
            "        if (let stance = mesh.AnimationParameterName(\"Stance\")) {\n"
            "            if (let state = mesh.CurrentAnimationState(\"Locomotion\")) {\n"
            "                return stance == \"Crouch\" && state == \"Idle\";\n"
            "            }\n"
            "        }\n"
            "        return false;\n"
            "    }\n"
            "\n"
            "    fn Readiness(mesh: SkeletalMeshComponent): float32 {\n"
            "        let isAiming = mesh.AnimationParameterBool(\"IsAiming\") ?? false;\n"
            "        let weapon = mesh.AnimationParameterInt(\"Weapon\") ?? 0;\n"
            "        let lean = mesh.AnimationParameterVec2(\"Lean\") ?? vec2(0.0, 0.0);\n"
            "        let target = mesh.AnimationParameterVec3(\"PostProcess/Target\") ?? vec3(0.0, "
            "0.0, 0.0);\n"
            "        let weight = mesh.AnimationStateWeight(\"Locomotion\", \"Run\") ?? 0.0;\n"
            "        let seconds = mesh.AnimationStateSeconds(\"Locomotion\") ?? 0.0;\n"
            "        if (isAiming && weapon > 0) {\n"
            "            return weight + seconds + float32(lean.X + target.Z);\n"
            "        }\n"
            "        return mesh.AnimationParameterFloat(\"Speed\") ?? 0.0;\n"
            "    }\n"
            "\n"
            "    on Start() {\n"
            "        if (let mesh = Body) {\n"
            "            _ = Prepare(mesh);\n"
            "        }\n"
            "    }\n"
            "\n"
            "    on Tick() {\n"
            "        if (let mesh = Body) {\n"
            "            _ = mesh.SetAnimationParameterFloat(\"Speed\", Speed);\n"
            "            if (IsCrouching(mesh)) { Speed = Readiness(mesh); }\n"
            "        }\n"
            "    }\n"
            "\n"
            "    on Body.AnimationStateChanged(machine: string, _: string, next: string) {\n"
            "        if (machine == \"Locomotion\" && next == \"Land\") { Landings = Landings + 1; "
            "}\n"
            "    }\n"
            "}\n");
        CHECK(accepted.exit == ExitSuccess);
        CHECK(accepted.output.View() == "0 errors in 1 modules\n");

        const EventCheck mismatched = CheckWithAnimation(
            allocator, "class Runner : Actor {\n"
                       "    @edit var Body: SkeletalMeshComponent?;\n"
                       "\n"
                       "    on Body.AnimationStateChanged(machine: int32) { _ = machine; }\n"
                       "}\n");
        CHECK(mismatched.exit == ExitFailure);
        CHECK(mismatched.output.View().Contains("S0810", StringComparison::CaseSensitive));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace sparks_tools_binding_tests_file
