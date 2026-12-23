#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Object/PropertyPath.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <WorldTestFixtures/InspectorPlatformFixture.generated.h>

// Inspector 플랫폼별 값 행 시험이다(Docs/Design/RocksStrata 29장 ST6d 세부 10 ST6d8): 머리 행의
// 기본값 읽기·쓰기(세 타입), 더하기 메뉴 항목과 실패, 더하기·지우기와 실행 취소, 여러 대상의
// 합집합·일부 대상, 덮어쓰기까지 되돌리기, 읽기 전용·EnableIf, 배열·Map·Optional 안과 필드 경로 행,
// 프로파일 없는 이름, 목록 등록 규칙.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_platform_row_tests_file {

using editor::CommandStatus;
using editor::FieldHandle;
using editor::InspectorCustomRow;
using editor::InspectorInstanceLayout;
using editor::InspectorLayoutBuilder;
using editor::InspectorPlatformLister;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using editor::InspectorValueState;
using editor::InspectorView;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorPlatformEntry;
using world_fixture::InspectorPlatformProbeComponent;

namespace {

constexpr StringView Root = "InspectorPlatformProbeComponent/Platforms/";
constexpr StringView ListOwner = "PlatformTests";
constexpr Vec2 PlatformTestView{420, 900};
// 시험 목록이다(일부러 이름 순서가 아니다).
constexpr StringView TestPlatforms[] = {"Windows", "Android", "Mac"};

// 플랫폼 이름 목록 함수의 상태다.
struct PlatformList {
    Result<void> List(Array<String>& out) noexcept {
        ++calls;
        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }

        for (const StringView name : names) {
            String copy(out.GetAllocator());
            auto kept = copy.TryAssign(name);
            if (kept) {
                kept = out.TryPushBack(Move(copy));
            }

            if (!kept) {
                return kept;
            }
        }

        return Result<void>::Success();
    }

    InspectorPlatformLister Lister() noexcept {
        return InspectorPlatformLister::CreateRaw(this, &PlatformList::List);
    }

    Span<const StringView> names{TestPlatforms};
    ErrorCode error = ErrorCode::None;
    uint32 calls = 0;
};

// 기본 공장·플랫폼 목록을 가진 등록부와 시험 셰이퍼다.
struct Editors {
    explicit Editors(Fixture& fixture, bool listed = true) noexcept : registry(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(registry).IsOk();
        if (ready && listed) {
            ready = registry.SetPlatformNames(ListOwner, list.Lister()).IsOk();
        }

        if (made) {
            shaper = made.Value();
        }
    }

    void Attach(InspectorSource& source) noexcept {
        source.SetValueEditors(&registry, InspectorUiContext{.shaper = shaper});
    }

    PlatformList list;
    InspectorValueEditors registry;
    SharedPtr<ui::TextShaper> shaper;
    bool ready = false;
};

// Warning 이상 로그를 센다.
class WarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        warnings += event.level >= LogLevel::Warning ? 1 : 0;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

// 시험 하나 동안 설치하는 Manual LogSystem이다. 설치 때 나오는 앞 시험의 버림 알림은 세지 않는다.
struct WarningCapture {
    WarningCapture() noexcept : logs(allocator, MakeConfig()), installed(Started(logs, sink)) {
        (void)Take();
    }

    static LogSystem& Started(LogSystem& logs, WarningSink& sink) noexcept {
        CHECK(logs.AddSink(sink).IsOk());
        CHECK(logs.Start().IsOk());
        return logs;
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    // 앞서 부른 뒤로 남은 Warning 수다.
    uint32 Take() noexcept {
        logs.Pump();
        const uint32 taken = sink.warnings;
        sink.warnings = 0;
        return taken;
    }

    SystemAllocator allocator;
    WarningSink sink;
    LogSystem logs;
    LogInstallScope installed;
};

template <class Body>
void WithPlatforms(Fixture& fixture, ObjectHandle probe, Body&& body) noexcept {
    const auto run = [&](InspectorPlatformProbeComponent& value) noexcept {
        body(value);
        return Result<void>::Success();
    };
    CHECK(fixture.world->With<InspectorPlatformProbeComponent>(probe, run).IsOk());
}

Name NameOf(Fixture& fixture, StringView text) noexcept {
    auto name = fixture.names.TryIntern(text);
    CHECK(name.IsOk());
    return name ? name.Value() : Name{};
}

// scale에 platform 덮어쓰기를 넣는다(명령 밖 — 시험 준비).
void PutScale(Fixture& fixture, ObjectHandle probe, StringView platform, float number) noexcept {
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        CHECK(value.scale.perPlatform.Insert(NameOf(fixture, platform), number).IsOk());
    });
}

// scale의 platform 덮어쓰기다(없으면 값 없음).
Optional<float> ScaleOf(Fixture& fixture, ObjectHandle probe, StringView platform) noexcept {
    Optional<float> found;
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        if (const float* number = value.scale.perPlatform.Find(NameOf(fixture, platform))) {
            found = *number;
        }
    });
    return found;
}

usize ScaleCount(Fixture& fixture, ObjectHandle probe) noexcept {
    usize count = 0;
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        count = value.scale.perPlatform.Count();
    });
    return count;
}

float DefaultScale(Fixture& fixture, ObjectHandle probe) noexcept {
    float number = -1;
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        number = value.scale.defaultValue;
    });
    return number;
}

void SetDefaultScale(Fixture& fixture, ObjectHandle probe, float number) noexcept {
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        value.scale.defaultValue = number;
    });
}

FieldValue FloatValue(Allocator& allocator, float number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Float32;
    value.float32 = number;
    return value;
}

FieldValue Int32Value(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

FieldValue BoolValue(Allocator& allocator, bool on) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Bool;
    value.boolean = on;
    return value;
}

// "InspectorPlatformProbeComponent/Platforms/{rest}" 행의 키다.
uint64 RowKey(const InspectorSource& source, StringView rest) noexcept {
    SystemAllocator allocator;
    String id(allocator);
    CHECK(id.TryAssign(Root).IsOk() && id.TryAppend(rest).IsOk());
    return source.FindKey(id.View());
}

// 다시 읽고 구조가 바뀌었으면 다시 짓는다(보기가 하는 일).
void Refresh(InspectorSource& source) noexcept {
    source.ReadValues();
    if (source.StructureChanged()) {
        CHECK(source.Rebuild().IsOk());
    }
}

editor::CommandHeader UndoHeader(Fixture& fixture) noexcept {
    return {.requestId = 1,
            .document = fixture.document->Id(),
            .expectedRevision = editor::AnyRevision,
            .transactionId = 0,
            .origin = editor::CommandOrigin::User};
}

bool Undo(Fixture& fixture, InspectorSource& source) noexcept {
    const bool undone = fixture.commands.Undo(UndoHeader(fixture)).IsSuccess();
    Refresh(source);
    return undone;
}

bool Succeeded(const Result<editor::CommandResult>& result) noexcept {
    return result.IsOk() && result.Value().IsSuccess();
}

// handle의 더하기 메뉴 이름이 want와 같은 순서인지다.
bool ChoicesAre(Fixture& fixture, const FieldHandle& handle, Span<const StringView> want) noexcept {
    Array<String> names(fixture.allocator);
    if (!handle.PlatformChoices(names) || names.Size() != want.Size()) {
        return false;
    }

    for (usize index = 0; index < want.Size(); ++index) {
        if (names[index].View() != want[index]) {
            return false;
        }
    }

    return true;
}

// root 아래(깊이 우선)의 index번째 T다.
template <class T>
T* FindNth(ui::Element& root, usize& index) noexcept {
    if (auto* found = ui::ElementCast<T>(&root); found != nullptr && index-- == 0) {
        return found;
    }

    for (usize child = 0; child < root.ChildCount(); ++child) {
        if (T* found = FindNth<T>(*root.ChildAt(child), index)) {
            return found;
        }
    }

    return nullptr;
}

// scale 행의 값 칸이다.
SharedPtr<ui::Element> MakeCell(Fixture& fixture, InspectorSource& source,
                                StringView row) noexcept {
    const uint64 key = RowKey(source, row);
    CHECK(key != 0u);
    auto element = source.MakeValueElement(Describe(source, key), fixture.allocator);
    CHECK(element.IsOk());
    return element ? element.Value() : SharedPtr<ui::Element>{};
}

// 칸 안의 단추(더하기 anchor·지우기 단추 — 숫자·체크 칸에는 다른 Button이 없다)다.
ui::Button* ButtonIn(ui::Element& cell) noexcept {
    usize index = 0;
    return FindNth<ui::Button>(cell, index);
}

} // namespace

// 머리 행은 기본값 하나를 읽고 쓰는 값 행이다: Default·perPlatform 멤버 행이 없고, 이름·툴팁·제목은
// 바깥 필드 것이다. 세 타입 모두 같다.
TEST(InspectorPlatform_HeaderEditsDefaultValue) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!probe.IsNull());
    SetDefaultScale(fixture, probe, 2.0f);
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 scale = RowKey(source, "scale");
    REQUIRE(scale != 0u);
    CHECK(source.ChildCount(scale) == 0u);
    CHECK(RowKey(source, "scale/defaultValue") == 0u);
    CHECK(RowKey(source, "scale/perPlatform") == 0u);
    const ui::PropertyGridItem item = Describe(source, scale);
    CHECK(item.kind == ui::PropertyGridItemKind::Property);
    CHECK(item.displayName.text.SourcePattern() == StringView("Scale"));
    CHECK(item.internalName == StringView("scale"));
    REQUIRE(item.valueWidth.HasValue());
    CHECK(source.Handle(scale).Type().kind == ValueKind::Float32);
    FieldValue read(fixture.allocator);
    REQUIRE(source.ReadField(scale, read).IsOk());
    CHECK(read.float32 == 2.0f);
    REQUIRE(Succeeded(source.Handle(scale).Set(FloatValue(fixture.allocator, 3.5f))));
    CHECK(DefaultScale(fixture, probe) == 3.5f);
    CHECK(ScaleCount(fixture, probe) == 0u);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Scale"));

    const uint64 lod = RowKey(source, "minLod");
    const uint64 visible = RowKey(source, "visible");
    REQUIRE(lod != 0u);
    REQUIRE(visible != 0u);
    CHECK(source.Handle(lod).Type().kind == ValueKind::Int32);
    CHECK(source.Handle(visible).Type().kind == ValueKind::Bool);
    REQUIRE(Succeeded(source.Handle(lod).Set(Int32Value(fixture.allocator, 4))));
    REQUIRE(Succeeded(source.Handle(visible).Set(BoolValue(fixture.allocator, true))));
    WithPlatforms(fixture, probe, [](InspectorPlatformProbeComponent& value) noexcept {
        CHECK(value.minLod.defaultValue == 4);
        CHECK(value.visible.defaultValue);
    });

    // 끌기도 보통 값 행과 같다. 끌기 중에는 덮어쓰기를 더하지 못한다.
    const FieldHandle handle = source.Handle(scale);
    REQUIRE(Succeeded(handle.BeginDrag()));
    REQUIRE(Succeeded(handle.UpdateDrag(FloatValue(fixture.allocator, 5.0f))));
    CHECK(handle.AddPlatform("Android").Error() == ErrorCode::Busy);
    REQUIRE(Succeeded(handle.CommitDrag(FloatValue(fixture.allocator, 6.0f))));
    CHECK(DefaultScale(fixture, probe) == 6.0f);
    CHECK(ScaleCount(fixture, probe) == 0u);
}

// 더하기는 그때의 기본값을 복사한 행을 만들고 메뉴에서 그 이름을 뺀다. 지우기는 그 이름만 지운다.
// 각각 실행 취소 하나이고 제목은 UE와 같다. 행은 넣은 순서, 메뉴는 이름 순서다.
TEST(InspectorPlatform_AddRemoveAndUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!probe.IsNull());
    SetDefaultScale(fixture, probe, 2.0f);
    Editors editors(fixture);
    REQUIRE(editors.ready);
    InspectorSource source(fixture.allocator);
    editors.Attach(source);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 scale = RowKey(source, "scale");
    REQUIRE(scale != 0u);
    const FieldHandle head = source.Handle(scale);
    constexpr StringView All[] = {"Android", "Mac", "Windows"};
    CHECK(head.CanAddPlatform());
    CHECK(!head.CanRemovePlatform());
    CHECK(ChoicesAre(fixture, head, All));

    REQUIRE(Succeeded(head.AddPlatform("Windows")));
    CHECK(fixture.History().UndoCount() == 1u);
    CHECK(fixture.History().NextUndoTitle() == StringView("Add Platform Override"));
    CHECK(source.StructureChanged());
    Refresh(source);
    CHECK(RowKey(source, "scale") == scale);
    REQUIRE(source.ChildCount(scale) == 1u);
    const uint64 windows = RowKey(source, "scale/Windows");
    REQUIRE(windows != 0u);
    CHECK(source.ChildKey(scale, 0) == windows);
    const ui::PropertyGridItem item = Describe(source, windows);
    CHECK(item.kind == ui::PropertyGridItemKind::Property);
    CHECK(item.displayName.text.SourcePattern() == StringView("Windows"));
    CHECK(!item.readOnly && item.enabled && !item.undetermined && !item.differsFromDefault);
    CHECK(source.Handle(windows).Type().kind == ValueKind::Float32);
    CHECK(source.Handle(windows).CanRemovePlatform());
    CHECK(!source.Handle(windows).CanAddPlatform());
    CHECK(ScaleOf(fixture, probe, "Windows").ValueOr(-1.0f) == 2.0f);
    constexpr StringView Two[] = {"Android", "Mac"};
    CHECK(ChoicesAre(fixture, source.Handle(scale), Two));

    // 덮어쓰기와 기본값은 따로 쓴다. 제목은 머리 행 이름이다.
    REQUIRE(Succeeded(source.Handle(windows).Set(FloatValue(fixture.allocator, 9.0f))));
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Scale"));
    CHECK(ScaleOf(fixture, probe, "Windows").ValueOr(-1.0f) == 9.0f);
    CHECK(DefaultScale(fixture, probe) == 2.0f);
    REQUIRE(Succeeded(source.Handle(scale).Set(FloatValue(fixture.allocator, 3.0f))));
    CHECK(ScaleOf(fixture, probe, "Windows").ValueOr(-1.0f) == 9.0f);

    REQUIRE(Succeeded(source.Handle(scale).AddPlatform("Android")));
    Refresh(source);
    REQUIRE(source.ChildCount(scale) == 2u);
    CHECK(source.ChildKey(scale, 0) == RowKey(source, "scale/Windows"));
    CHECK(source.ChildKey(scale, 1) == RowKey(source, "scale/Android"));
    CHECK(RowKey(source, "scale/Windows") == windows);
    CHECK(ScaleOf(fixture, probe, "Android").ValueOr(-1.0f) == 3.0f);

    // 이미 있는 이름(대소문자만 달라도)은 명령 없이 성공이다.
    const usize undoCount = fixture.History().UndoCount();
    REQUIRE(Succeeded(source.Handle(scale).AddPlatform("android")));
    CHECK(fixture.History().UndoCount() == undoCount);
    CHECK(ScaleCount(fixture, probe) == 2u);

    REQUIRE(Succeeded(source.Handle(windows).RemovePlatform()));
    CHECK(fixture.History().NextUndoTitle() == StringView("Remove Platform Override"));
    CHECK(fixture.History().UndoCount() == undoCount + 1);
    Refresh(source);
    CHECK(source.ChildCount(scale) == 1u);
    CHECK(RowKey(source, "scale/Windows") == 0u);
    CHECK(!ScaleOf(fixture, probe, "Windows").HasValue());
    // 없어진 행의 키는 NotFound다.
    CHECK(source.Handle(windows).RemovePlatform().Error() == ErrorCode::NotFound);

    // 실행 취소가 행을 되살리고 없앤다.
    REQUIRE(Undo(fixture, source));
    CHECK(source.ChildCount(scale) == 2u);
    CHECK(ScaleOf(fixture, probe, "Windows").ValueOr(-1.0f) == 9.0f);
    REQUIRE(Undo(fixture, source));
    CHECK(source.ChildCount(scale) == 1u);
    CHECK(RowKey(source, "scale/Android") == 0u);
}

// 이름을 모두 덮어쓰면 더하기가 꺼지고 메뉴가 빈다. 목록에 없는 이름의 행은 보이고 지울 수 있다.
// 다른 플랫폼별 값 행은 저마다의 이름만 뺀다.
TEST(InspectorPlatform_ChoicesAndUnknownNames) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!probe.IsNull());
    PutScale(fixture, probe, "Mac", 1.0f);
    PutScale(fixture, probe, "OldConsole", 7.0f);
    Editors editors(fixture);
    REQUIRE(editors.ready);
    InspectorSource source(fixture.allocator);
    editors.Attach(source);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 scale = RowKey(source, "scale");
    REQUIRE(source.ChildCount(scale) == 2u);
    const uint64 old = RowKey(source, "scale/OldConsole");
    REQUIRE(old != 0u);
    FieldValue read(fixture.allocator);
    REQUIRE(source.ReadField(old, read).IsOk());
    CHECK(read.float32 == 7.0f);
    CHECK(source.Handle(old).CanRemovePlatform());

    REQUIRE(Succeeded(source.Handle(scale).AddPlatform("Windows")));
    Refresh(source);
    CHECK(source.Handle(scale).CanAddPlatform());
    REQUIRE(Succeeded(source.Handle(scale).AddPlatform("Android")));
    Refresh(source);
    CHECK(!source.Handle(scale).CanAddPlatform());
    CHECK(ChoicesAre(fixture, source.Handle(scale), {}));
    constexpr StringView All[] = {"Android", "Mac", "Windows"};
    CHECK(source.Handle(RowKey(source, "minLod")).CanAddPlatform());
    CHECK(ChoicesAre(fixture, source.Handle(RowKey(source, "minLod")), All));

    REQUIRE(Succeeded(source.Handle(RowKey(source, "scale/OldConsole")).RemovePlatform()));
    Refresh(source);
    CHECK(RowKey(source, "scale/OldConsole") == 0u);
    CHECK(ScaleCount(fixture, probe) == 3u);

    // 머리·덮어쓰기가 아닌 행이다.
    const FieldHandle gate = source.Handle(RowKey(source, "useGate"));
    Array<String> names(fixture.allocator);
    CHECK(gate.PlatformChoices(names).Error() == ErrorCode::Unsupported);
    CHECK(gate.AddPlatform("Mac").Error() == ErrorCode::Unsupported);
    CHECK(gate.RemovePlatform().Error() == ErrorCode::Unsupported);
    CHECK(!gate.CanAddPlatform() && !gate.CanRemovePlatform());
    CHECK(source.Handle(scale).RemovePlatform().Error() == ErrorCode::Unsupported);
    CHECK(source.Handle(scale).AddPlatform("").Error() == ErrorCode::InvalidArgument);
}

// 여러 대상의 덮어쓰기 행은 합집합이다. 일부 대상에만 있는 이름은 "Multiple Values"이고 쓰지 못하며
// 지우기만 된다. 더하기는 대상마다 자기 기본값을 복사하고 실행 취소는 하나다.
TEST(InspectorPlatform_MultipleTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    SetDefaultScale(fixture, first, 1.0f);
    SetDefaultScale(fixture, second, 2.0f);
    PutScale(fixture, first, "Mac", 5.0f);
    PutScale(fixture, second, "Mac", 5.0f);
    PutScale(fixture, first, "Android", 6.0f);
    Editors editors(fixture);
    REQUIRE(editors.ready);
    InspectorSource source(fixture.allocator);
    editors.Attach(source);
    const ObjectHandle targets[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 scale = RowKey(source, "scale");
    CHECK(Describe(source, scale).undetermined);
    REQUIRE(source.ChildCount(scale) == 2u);
    const uint64 mac = RowKey(source, "scale/Mac");
    const uint64 android = RowKey(source, "scale/Android");
    REQUIRE(mac != 0u);
    REQUIRE(android != 0u);
    CHECK(!Describe(source, mac).undetermined);
    CHECK(Describe(source, android).undetermined);
    FieldValue read(fixture.allocator);
    auto state = source.ReadField(android, read);
    REQUIRE(state.IsOk());
    CHECK(state.Value() == InspectorValueState::Multiple);
    CHECK(!source.CanWrite(android));
    CHECK(source.Handle(android).Set(FloatValue(fixture.allocator, 1.0f)).Error() ==
          ErrorCode::PermissionDenied);
    CHECK(source.Handle(android).CanRemovePlatform());
    constexpr StringView Left[] = {"Windows"};
    CHECK(ChoicesAre(fixture, source.Handle(scale), Left));

    const usize undoCount = fixture.History().UndoCount();
    REQUIRE(Succeeded(source.Handle(scale).AddPlatform("Windows")));
    CHECK(fixture.History().UndoCount() == undoCount + 1);
    CHECK(ScaleOf(fixture, first, "Windows").ValueOr(-1.0f) == 1.0f);
    CHECK(ScaleOf(fixture, second, "Windows").ValueOr(-1.0f) == 2.0f);
    Refresh(source);
    CHECK(Describe(source, RowKey(source, "scale/Windows")).undetermined);
    CHECK(source.CanWrite(RowKey(source, "scale/Windows")));
    REQUIRE(Undo(fixture, source));
    CHECK(!ScaleOf(fixture, first, "Windows").HasValue());
    CHECK(!ScaleOf(fixture, second, "Windows").HasValue());

    // 일부 대상의 이름을 더하면 없는 대상에만 넣고, 있는 값은 그대로다.
    REQUIRE(Succeeded(source.Handle(scale).AddPlatform("Android")));
    CHECK(ScaleOf(fixture, first, "Android").ValueOr(-1.0f) == 6.0f);
    CHECK(ScaleOf(fixture, second, "Android").ValueOr(-1.0f) == 2.0f);
    Refresh(source);
    CHECK(source.CanWrite(RowKey(source, "scale/Android")));
    REQUIRE(Undo(fixture, source));

    // 지우기는 이름이 있는 대상 모두에서 한 번에 지운다.
    WarningCapture logs;
    REQUIRE(Succeeded(source.Handle(RowKey(source, "scale/Android")).RemovePlatform()));
    Refresh(source);
    CHECK(RowKey(source, "scale/Android") == 0u);
    const usize beforeMac = fixture.History().UndoCount();
    REQUIRE(Succeeded(source.Handle(RowKey(source, "scale/Mac")).RemovePlatform()));
    CHECK(fixture.History().UndoCount() == beforeMac + 1);
    CHECK(ScaleCount(fixture, first) == 0u);
    CHECK(ScaleCount(fixture, second) == 0u);
    CHECK(logs.Take() == 0u);
}

// 머리 행의 되돌리기는 기본값과 덮어쓰기 모두다. 덮어쓰기만 있어도 화살표가 있고, 덮어쓰기 행에는
// 없다.
TEST(InspectorPlatform_ResetCoversOverrides) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 scale = RowKey(source, "scale");
    CHECK(!Describe(source, scale).differsFromDefault);

    REQUIRE(Succeeded(source.Handle(scale).AddPlatform("Android")));
    Refresh(source);
    CHECK(Describe(source, scale).differsFromDefault);
    CHECK(!Describe(source, RowKey(source, "scale/Android")).differsFromDefault);
    REQUIRE(Succeeded(source.Handle(scale).Set(FloatValue(fixture.allocator, 4.0f))));

    source.OnResetToDefault(scale);
    Refresh(source);
    CHECK(DefaultScale(fixture, probe) == 0.0f);
    CHECK(ScaleCount(fixture, probe) == 0u);
    CHECK(source.ChildCount(scale) == 0u);
    CHECK(!Describe(source, scale).differsFromDefault);
    REQUIRE(Undo(fixture, source));
    CHECK(DefaultScale(fixture, probe) == 4.0f);
    CHECK(source.ChildCount(scale) == 1u);
}

// 읽기 전용 필드와 EnableIf로 꺼진 필드는 머리·덮어쓰기 모두 쓰기·더하기·지우기를 거절한다.
TEST(InspectorPlatform_ReadOnlyAndEnableIf) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!probe.IsNull());
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        CHECK(value.shown.perPlatform.Insert(NameOf(fixture, "Mac"), 1.0f).IsOk());
        CHECK(value.gated.perPlatform.Insert(NameOf(fixture, "Mac"), 1).IsOk());
    });
    Editors editors(fixture);
    REQUIRE(editors.ready);
    InspectorSource source(fixture.allocator);
    editors.Attach(source);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const auto refuses = [&](StringView head, StringView child, const FieldValue& value) noexcept {
        const FieldHandle top = source.Handle(RowKey(source, head));
        const FieldHandle row = source.Handle(RowKey(source, child));
        return !top.CanAddPlatform() && !row.CanRemovePlatform() &&
               top.AddPlatform("Windows").Error() == ErrorCode::PermissionDenied &&
               row.RemovePlatform().Error() == ErrorCode::PermissionDenied &&
               !Succeeded(top.Set(value)) && !Succeeded(row.Set(value));
    };
    CHECK(Describe(source, RowKey(source, "shown")).readOnly);
    CHECK(Describe(source, RowKey(source, "shown/Mac")).readOnly);
    CHECK(refuses("shown", "shown/Mac", FloatValue(fixture.allocator, 2.0f)));

    const FieldValue two = Int32Value(fixture.allocator, 2);
    CHECK(source.Handle(RowKey(source, "gated")).CanAddPlatform());
    REQUIRE(Succeeded(
        source.Handle(RowKey(source, "useGate")).Set(BoolValue(fixture.allocator, false))));
    Refresh(source);
    CHECK(!Describe(source, RowKey(source, "gated")).enabled);
    CHECK(!Describe(source, RowKey(source, "gated/Mac")).enabled);
    CHECK(refuses("gated", "gated/Mac", two));
    REQUIRE(Succeeded(
        source.Handle(RowKey(source, "useGate")).Set(BoolValue(fixture.allocator, true))));
    Refresh(source);
    CHECK(source.Handle(RowKey(source, "gated/Mac")).CanRemovePlatform());
    REQUIRE(Succeeded(source.Handle(RowKey(source, "gated/Mac")).Set(two)));
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        const int32* mac = value.gated.perPlatform.Find(NameOf(fixture, "Mac"));
        CHECK(mac != nullptr && *mac == 2);
        CHECK(value.gated.defaultValue == 0);
    });

    // 명령이 없는 원본은 읽기만 한다.
    InspectorSource viewer(fixture.allocator);
    editors.Attach(viewer);
    REQUIRE(viewer.SetTargets({.document = fixture.document.Get(), .objects = targets}).IsOk());
    CHECK(!viewer.Handle(RowKey(viewer, "scale")).CanAddPlatform());
    CHECK(viewer.Handle(RowKey(viewer, "scale")).AddPlatform("Mac").Error() ==
          ErrorCode::PermissionDenied);
}

// 배열 원소·배열 안 struct 멤버·Map 값·Optional 안의 플랫폼별 값도 머리 행과 덮어쓰기 행이다.
TEST(InspectorPlatform_InsideContainers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!probe.IsNull());
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        for (int index = 0; index < 2; ++index) {
            CHECK(value.entries.TryPushBack(InspectorPlatformEntry(fixture.allocator)).IsOk());
            PerPlatformFloat size(fixture.allocator);
            size.defaultValue = 10.0f + static_cast<float>(index);
            CHECK(value.sizes.TryPushBack(Move(size)).IsOk());
        }

        PerPlatformFloat row(fixture.allocator);
        row.defaultValue = 20.0f;
        CHECK(value.table.Insert(3, Move(row)).IsOk());
        value.maybe.Emplace(fixture.allocator).defaultValue = 30.0f;
    });
    Editors editors(fixture);
    REQUIRE(editors.ready);
    InspectorSource source(fixture.allocator);
    editors.Attach(source);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 table = RowKey(source, "table");
    REQUIRE(source.ChildCount(table) == 1u);
    const uint64 heads[] = {RowKey(source, "entries/1/screenSize"), RowKey(source, "sizes/1"),
                            source.ChildKey(table, 0), RowKey(source, "maybe")};
    constexpr float Defaults[] = {0.0f, 11.0f, 20.0f, 30.0f};
    FieldValue read(fixture.allocator);
    for (usize index = 0; index < 4; ++index) {
        REQUIRE(heads[index] != 0u);
        CHECK(source.ChildCount(heads[index]) == 0u);
        REQUIRE(source.ReadField(heads[index], read).IsOk());
        CHECK(read.float32 == Defaults[index]);
        REQUIRE(source.Handle(heads[index]).CanAddPlatform());
        REQUIRE(Succeeded(source.Handle(heads[index]).AddPlatform("Mac")));
        Refresh(source);
        REQUIRE(source.ChildCount(heads[index]) == 1u);
        const uint64 child = source.ChildKey(heads[index], 0);
        REQUIRE(source.ReadField(child, read).IsOk());
        CHECK(read.float32 == Defaults[index]);
        REQUIRE(Succeeded(source.Handle(child).Set(FloatValue(fixture.allocator, 0.5f))));
        REQUIRE(Succeeded(source.Handle(heads[index]).Set(FloatValue(fixture.allocator, 0.25f))));
    }

    const Name mac = NameOf(fixture, "Mac");
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        const auto edited = [&](const PerPlatformFloat& size) noexcept {
            const float* number = size.perPlatform.Find(mac);
            return size.defaultValue == 0.25f && number != nullptr && *number == 0.5f;
        };
        CHECK(edited(value.entries[1].screenSize));
        CHECK(value.entries[0].screenSize.perPlatform.Count() == 0u);
        CHECK(edited(value.sizes[1]));
        CHECK(value.sizes[0].defaultValue == 10.0f);
        const PerPlatformFloat* row = value.table.Find(3);
        CHECK(row != nullptr && edited(*row));
        CHECK(value.maybe.HasValue() && edited(value.maybe.Value()));
    });

    // 원소 명령은 원소 전체에, Optional 비우기는 값 전체에 간다.
    REQUIRE(Succeeded(source.Handle(heads[1]).EditContainer(editor::ContainerOp::Delete)));
    Refresh(source);
    CHECK(source.ChildCount(RowKey(source, "sizes")) == 1u);
    REQUIRE(Succeeded(source.Handle(RowKey(source, "maybe")).SetOptional(false)));
    Refresh(source);
    CHECK(source.ChildCount(RowKey(source, "maybe")) == 0u);
    REQUIRE(Undo(fixture, source));
    CHECK(source.ChildCount(RowKey(source, "maybe")) == 1u);
}

// 화면에 붙지 않은 보기는 쓰기마다 그 자리에서 표를 다시 짓는다. 그래도 여러 대상의 Map 값 안
// 덮어쓰기를 끝까지 더하고(바깥 Map 키를 표에서 빌리지 않는다) 머리 행을 펼친다.
TEST(InspectorPlatform_DetachedViewRebuildsDuringAdd) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probes[] = {fixture.MakeProbe<InspectorPlatformProbeComponent>(),
                                   fixture.MakeProbe<InspectorPlatformProbeComponent>(),
                                   fixture.MakeProbe<InspectorPlatformProbeComponent>()};
    float number = 1.0f;
    for (const ObjectHandle probe : probes) {
        REQUIRE(!probe.IsNull());
        WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
            PerPlatformFloat row(fixture.allocator);
            row.defaultValue = number;
            CHECK(value.table.Insert(3, Move(row)).IsOk());
        });
        number += 1.0f;
    }

    Editors editors(fixture);
    REQUIRE(editors.ready);
    auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                  editors.shaper, ui::Platform{});
    REQUIRE(made.IsOk());
    InspectorView& view = *made.Value();
    REQUIRE(view.Initialize({.editors = &editors.registry}).IsOk());
    REQUIRE(view.SetTargets(fixture.Targets(probes)).IsOk());
    ui::PropertyGrid& grid = *view.Grid();
    const uint64 table = view.FindField("InspectorPlatformProbeComponent/Platforms/table").Key();
    REQUIRE(grid.FindNode(table) != nullptr);
    REQUIRE(grid.FindNode(table)->sourceChildren.Size() == 1u);
    const uint64 head = grid.FindNode(table)->sourceChildren[0];
    REQUIRE(grid.SetExpanded(head, false).IsOk());
    String headId(fixture.allocator);
    REQUIRE(headId.TryAssign(grid.FindNode(head)->item.persistId).IsOk());

    const usize undoCount = fixture.History().UndoCount();
    REQUIRE(Succeeded(view.FindField(headId.View()).AddPlatform("Android")));
    CHECK(fixture.History().UndoCount() == undoCount + 1);
    const Name android = NameOf(fixture, "Android");
    number = 1.0f;
    for (const ObjectHandle probe : probes) {
        WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
            const PerPlatformFloat* row = value.table.Find(3);
            REQUIRE(row != nullptr);
            const float* added = row->perPlatform.Find(android);
            CHECK(added != nullptr && *added == number);
        });
        number += 1.0f;
    }

    view.FlushPending();
    REQUIRE(grid.FindNode(head) != nullptr);
    CHECK(grid.FindNode(head)->sourceChildren.Size() == 1u);
    CHECK(grid.IsExpanded(head));

    String childId(fixture.allocator);
    REQUIRE(childId.TryAssign(headId.View()).IsOk() && childId.TryAppend("/Android").IsOk());
    REQUIRE(view.FindField(childId.View()).IsValid());
    REQUIRE(Succeeded(view.FindField(childId.View()).RemovePlatform()));
    view.FlushPending();
    CHECK(!view.FindField(childId.View()).IsValid());
}

// 필드 경로 행(메시 창 LOD Screen Size)도 같은 모양이다. 배열을 지나는 경로에는 되돌리기가 없다.
TEST(InspectorPlatform_FieldPathRow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!probe.IsNull());
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        CHECK(value.entries.TryPushBack(InspectorPlatformEntry(fixture.allocator)).IsOk());
    });
    const auto customize = [](InspectorLayoutBuilder& layout) noexcept {
        InspectorCustomRow row;
        row.tag = "ScreenSize";
        row.field = "entries[0].screenSize";
        row.name = Text::FromValue("Screen Size");
        return layout.AddCustomRow("Platforms", Move(row));
    };
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<InspectorPlatformProbeComponent>::Id(),
         .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateLambda(customize)}};
    InspectorSource source(fixture.allocator);
    source.SetInstanceLayouts(instances);
    const ObjectHandle targets[] = {probe};
    WarningCapture logs;
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 size = RowKey(source, "ScreenSize");
    const uint64 plain = RowKey(source, "entries/0/screenSize");
    REQUIRE(size != 0u);
    REQUIRE(plain != 0u);
    CHECK(size != plain);
    REQUIRE(Succeeded(source.Handle(size).Set(FloatValue(fixture.allocator, 0.5f))));
    REQUIRE(Succeeded(source.Handle(size).AddPlatform("Android")));
    Refresh(source);
    const uint64 android = RowKey(source, "ScreenSize/Android");
    REQUIRE(android != 0u);
    CHECK(RowKey(source, "entries/0/screenSize/Android") != 0u);
    CHECK(!Describe(source, size).differsFromDefault);
    REQUIRE(Succeeded(source.Handle(android).Set(FloatValue(fixture.allocator, 0.125f))));
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        CHECK(value.entries[0].screenSize.defaultValue == 0.5f);
        const float* number =
            value.entries[0].screenSize.perPlatform.Find(NameOf(fixture, "Android"));
        CHECK(number != nullptr && *number == 0.125f);
    });
    REQUIRE(Succeeded(source.Handle(android).RemovePlatform()));
    Refresh(source);
    CHECK(source.ChildCount(size) == 0u);
    CHECK(logs.Take() == 0u);
}

// 다른 쪽이 덮어쓰기를 더하거나 지우면 다시 읽기가 구조 바뀜을 본다. 값만 바뀌면 다시 짓지 않는다.
TEST(InspectorPlatform_OutsideChanges) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!probe.IsNull());
    PutScale(fixture, probe, "Mac", 1.0f);
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 mac = RowKey(source, "scale/Mac");
    REQUIRE(mac != 0u);

    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        float* number = value.scale.perPlatform.Find(NameOf(fixture, "Mac"));
        REQUIRE(number != nullptr);
        *number = 8.0f;
    });
    source.ReadValues();
    CHECK(!source.StructureChanged());
    FieldValue read(fixture.allocator);
    REQUIRE(source.ReadField(mac, read).IsOk());
    CHECK(read.float32 == 8.0f);

    PutScale(fixture, probe, "Windows", 2.0f);
    source.ReadValues();
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(source.ChildCount(RowKey(source, "scale")) == 2u);
    CHECK(RowKey(source, "scale/Mac") == mac);
}

// struct 필드의 범위는 안의 모든 숫자에 적용된다(EditorMetadata 2.3절 5): 기본값·덮어쓰기·벡터 성분
// 쓰기와 끌기를 자르고, 안팎 범위가 있으면 둘 다 지킨다. 스크립트 출처는 자르지 않는다.
TEST(InspectorPlatform_OuterRangeClamps) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!probe.IsNull());
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        CHECK(value.limited.perPlatform.Insert(NameOf(fixture, "Mac"), 1.0f).IsOk());
    });
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    constexpr StringView LimitsRoot = "InspectorPlatformProbeComponent/Limits/";
    const auto handle = [&](StringView rest) noexcept {
        String id(fixture.allocator);
        CHECK(id.TryAssign(LimitsRoot).IsOk() && id.TryAppend(rest).IsOk());
        return source.Handle(source.FindKey(id.View()));
    };
    const auto write = [&](const FieldHandle& field, float number, bool clamped) noexcept {
        auto result = field.Set(FloatValue(fixture.allocator, number));
        return Succeeded(result) && result.Value().clamped == clamped;
    };

    REQUIRE(handle("limited").IsValid());
    REQUIRE(handle("limited/Mac").IsValid());
    REQUIRE(handle("area").Child("x").IsValid());
    REQUIRE(handle("nested").Child("low").IsValid());
    CHECK(write(handle("limited"), 20.0f, true));
    CHECK(write(handle("limited/Mac"), -3.0f, true));
    CHECK(write(handle("area").Child("x"), 50.0f, true));
    CHECK(write(handle("area").Child("y"), 4.0f, false));
    // 안쪽 Min = 2, 바깥 Min = 0·Max = 5다.
    CHECK(write(handle("nested").Child("low"), 1.0f, true));
    CHECK(write(handle("nested").Child("free"), 9.0f, true));
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        CHECK(value.limited.defaultValue == 8.0f);
        const float* mac = value.limited.perPlatform.Find(NameOf(fixture, "Mac"));
        CHECK(mac != nullptr && *mac == 0.0f);
        CHECK(value.area.x == 10.0f);
        CHECK(value.area.y == 4.0f);
        CHECK(value.nested.low == 2.0f);
        CHECK(value.nested.free == 5.0f);
    });

    // 칸도 같은 범위를 안다: 범위 밖 수를 보이거나 확정하지 않는다(칸과 저장 값이 어긋나지 않게).
    Editors editors(fixture);
    REQUIRE(editors.ready);
    editors.Attach(source);
    const auto cell = [&](const FieldHandle& row) noexcept {
        auto element = source.MakeValueElement(Describe(source, row.Key()), fixture.allocator);
        CHECK(element.IsOk());
        return element ? element.Value() : SharedPtr<ui::Element>{};
    };
    const auto limits = [](ui::NumericEntryBox& entry, double low, double high) noexcept {
        const bool lower = entry.SetValue(-1000.0).IsOk() && entry.Value() == Optional<double>(low);
        const bool upper = entry.SetValue(1000.0).IsOk() && entry.Value() == Optional<double>(high);
        return lower && upper;
    };
    const SharedPtr<ui::Element> area = cell(handle("area"));
    REQUIRE(area);
    auto* vector = ui::ElementCast<ui::VectorInputBox>(area.Get());
    REQUIRE(vector != nullptr);
    for (uint32 component = 0; component < 3; ++component) {
        REQUIRE(vector->Entry(component) != nullptr);
        CHECK(limits(*vector->Entry(component), 0.0, 10.0));
    }

    const SharedPtr<ui::Element> low = cell(handle("nested").Child("low"));
    REQUIRE(low);
    auto* number = ui::ElementCast<ui::NumericEntryBox>(low.Get());
    REQUIRE(number != nullptr);
    CHECK(limits(*number, 2.0, 5.0));
    const SharedPtr<ui::Element> platformCell = cell(handle("limited/Mac"));
    REQUIRE(platformCell);
    usize first = 0;
    auto* platform = FindNth<ui::NumericEntryBox>(*platformCell, first);
    REQUIRE(platform != nullptr);
    CHECK(limits(*platform, 0.0, 8.0));

    const FieldHandle mac = handle("limited/Mac");
    REQUIRE(Succeeded(mac.BeginDrag()));
    auto dragged = mac.UpdateDrag(FloatValue(fixture.allocator, 12.0f));
    CHECK(Succeeded(dragged) && dragged.Value().clamped);
    REQUIRE(Succeeded(mac.CommitDrag(FloatValue(fixture.allocator, 12.0f))));
    WithPlatforms(fixture, probe, [&](InspectorPlatformProbeComponent& value) noexcept {
        const float* number = value.limited.perPlatform.Find(NameOf(fixture, "Mac"));
        CHECK(number != nullptr && *number == 8.0f);
    });

    PropertyPathBuffer path;
    REQUIRE(
        ParsePropertyPath(fixture.world->Objects(), fixture.world->Access(), probe, "area.x", path)
            .IsOk());
    editor::CommandHeader script = UndoHeader(fixture);
    script.origin = editor::CommandOrigin::Script;
    const auto raw = fixture.commands.SetProperty(script, targets, path.View(),
                                                  FloatValue(fixture.allocator, 70.0f));
    CHECK(raw.IsSuccess() && !raw.clamped);
    WithPlatforms(fixture, probe, [](InspectorPlatformProbeComponent& value) noexcept {
        CHECK(value.area.x == 70.0f);
    });
}

// 등록부의 플랫폼 이름 목록은 하나다. 주인을 해제하면 다시 등록할 수 있고, 등록이 없으면 더하기가
// 꺼지고 Warning은 등록부마다 한 번이다. 목록 함수가 실패하면 단추는 켜 두고 오류를 준다.
TEST(InspectorPlatform_NameListRegistration) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!probe.IsNull());
    Editors editors(fixture, false);
    REQUIRE(editors.ready);
    InspectorValueEditors& registry = editors.registry;
    InspectorSource source(fixture.allocator);
    editors.Attach(source);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    Array<String> names(fixture.allocator);
    {
        WarningCapture logs;
        const FieldHandle head = source.Handle(RowKey(source, "scale"));
        CHECK(!head.CanAddPlatform());
        CHECK(head.PlatformChoices(names).Error() == ErrorCode::NotReady);
        CHECK(registry.PlatformNames(names).Error() == ErrorCode::NotReady);
        CHECK(logs.Take() == 1u);
    }

    CHECK(registry.SetPlatformNames("", editors.list.Lister()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(registry.SetPlatformNames(ListOwner, InspectorPlatformLister{}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(registry.SetPlatformNames(ListOwner, editors.list.Lister()).IsOk());
    CHECK(registry.SetPlatformNames("Other", editors.list.Lister()).Error() ==
          ErrorCode::AlreadyRegistered);
    REQUIRE(registry.PlatformNames(names).IsOk());
    CHECK(names.Size() == 3u);

    // 다른 주인의 해제는 목록을 지우지 않는다.
    CHECK(registry.UnregisterOwner("Other") == 0u);
    CHECK(registry.PlatformNames(names).IsOk());
    CHECK(registry.UnregisterOwner(ListOwner) == 0u);
    CHECK(registry.PlatformNames(names).Error() == ErrorCode::NotReady);
    CHECK(names.IsEmpty());
    REQUIRE(registry.SetPlatformNames("Other", editors.list.Lister()).IsOk());

    editors.list.error = ErrorCode::IoError;
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const FieldHandle head = source.Handle(RowKey(source, "scale"));
    CHECK(head.CanAddPlatform());
    CHECK(head.PlatformChoices(names).Error() == ErrorCode::IoError);
    CHECK(names.IsEmpty());

    // 켜짐은 다시 지을 때까지 한 번만 목록을 읽는다(칸마다 폴더를 훑지 않는다).
    editors.list.error = ErrorCode::None;
    REQUIRE(source.Rebuild().IsOk());
    editors.list.calls = 0;
    CHECK(source.Handle(RowKey(source, "scale")).CanAddPlatform());
    CHECK(source.Handle(RowKey(source, "minLod")).CanAddPlatform());
    CHECK(editors.list.calls <= 1u);
}

// 값 칸: 머리에는 더하기 단추, 덮어쓰기에는 지우기 단추가 있고 둘 다 툴팁이 있다. 일부 대상의
// 덮어쓰기는 값 칸만 꺼지고 지우기는 켜져 있다. 지우기 단추를 누르면 그 이름이 없어진다.
TEST(InspectorPlatform_ValueCells) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    PutScale(fixture, first, "Mac", 1.0f);
    Editors editors(fixture);
    REQUIRE(editors.ready);
    InspectorSource source(fixture.allocator);
    editors.Attach(source);
    const ObjectHandle targets[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const SharedPtr<ui::Element> head = MakeCell(fixture, source, "scale");
    REQUIRE(head);
    CHECK(head->HasToolTip());
    ui::Button* add = ButtonIn(*head);
    REQUIRE(add != nullptr);
    CHECK(ui::ElementCast<ui::MenuAnchor>(add) != nullptr);
    CHECK(add->IsEnabled());
    CHECK(add->HasToolTip());

    const SharedPtr<ui::Element> row = MakeCell(fixture, source, "scale/Mac");
    REQUIRE(row);
    CHECK(row->HasToolTip());
    CHECK(row->IsEnabled());
    REQUIRE(row->ChildCount() == 2u);
    CHECK(!row->ChildAt(0)->IsEnabled());
    ui::Button* remove = ButtonIn(*row);
    REQUIRE(remove != nullptr);
    CHECK(remove->IsEnabled());
    (void)remove->SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
    (void)remove->SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
    CHECK(ScaleCount(fixture, first) == 0u);
    Refresh(source);
    CHECK(RowKey(source, "scale/Mac") == 0u);
}

// 보기: 더하기 단추를 열면 남은 이름이 순서대로 항목이고, 항목을 부르면 행이 생기고 머리 행이
// 펼쳐진다. 목록을 읽지 못하면 빈 메뉴와 Warning이다.
TEST(InspectorPlatform_AddMenuInView) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPlatformProbeComponent>();
    REQUIRE(!probe.IsNull());
    PutScale(fixture, probe, "Mac", 1.0f);
    Editors editors(fixture);
    REQUIRE(editors.ready);
    auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                  editors.shaper, ui::Platform{});
    REQUIRE(made.IsOk());
    InspectorView& view = *made.Value();
    REQUIRE(view.Initialize({.editors = &editors.registry}).IsOk());
    const ObjectHandle targets[] = {probe};
    REQUIRE(view.SetTargets(fixture.Targets(targets)).IsOk());
    auto overlay = SharedPtr<ui::Overlay>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(overlay.IsOk());
    REQUIRE(overlay.Value()->TryAddChild(made.Value()).IsOk());
    ui::Application app(fixture.allocator);
    app.SetRoot(overlay.Value());
    const auto frame = [&]() noexcept {
        app.BeginFrame();
        return app.PrepareLayout(ui::Geometry::Root(PlatformTestView, {}), 1).IsOk();
    };
    // scale 행 안의 더하기 단추다(격자 위 줄의 보기 설정도 MenuAnchor다).
    const auto addButton = [&]() noexcept -> ui::MenuAnchor* {
        ui::Element* row = view.Grid()->RowElement(
            view.FindField("InspectorPlatformProbeComponent/Platforms/scale").Key());
        usize index = 0;
        return row != nullptr ? FindNth<ui::MenuAnchor>(*row, index) : nullptr;
    };
    const auto rowAt = [](ui::MenuAnchor& anchor, usize index) noexcept {
        ui::Element* content = anchor.MenuContent();
        return content != nullptr ? FindNth<ui::MenuRow>(*content, index) : nullptr;
    };
    REQUIRE(frame());
    const uint64 scale = view.FindField("InspectorPlatformProbeComponent/Platforms/scale").Key();
    REQUIRE(scale != 0u);
    REQUIRE(view.Grid()->SetExpanded(scale, false).IsOk());
    REQUIRE(frame());

    ui::MenuAnchor* add = addButton();
    REQUIRE(add != nullptr);
    REQUIRE(add->Open().IsOk());
    REQUIRE(frame());
    REQUIRE(rowAt(*add, 0) != nullptr);
    REQUIRE(rowAt(*add, 1) != nullptr);
    CHECK(rowAt(*add, 2) == nullptr);
    CHECK(rowAt(*add, 0)->LabelText() == StringView("Android"));
    CHECK(rowAt(*add, 1)->LabelText() == StringView("Windows"));
    CHECK(rowAt(*add, 0)->HasToolTip());
    rowAt(*add, 1)->Invoke();
    view.FlushPending();
    REQUIRE(frame());
    CHECK(ScaleOf(fixture, probe, "Windows").HasValue());
    CHECK(view.FindField("InspectorPlatformProbeComponent/Platforms/scale/Windows").IsValid());
    CHECK(view.Grid()->IsExpanded(scale));

    // 검색은 덮어쓰기 이름도 찾는다.
    const uint64 windows =
        view.FindField("InspectorPlatformProbeComponent/Platforms/scale/Windows").Key();
    const uint64 mac = view.FindField("InspectorPlatformProbeComponent/Platforms/scale/Mac").Key();
    REQUIRE(view.Grid()->SetSearchText("Windows").IsOk());
    CHECK(view.Grid()->IsItemVisible(windows));
    CHECK(!view.Grid()->IsItemVisible(mac));
    REQUIRE(view.Grid()->SetSearchText("").IsOk());
    REQUIRE(frame());

    editors.list.error = ErrorCode::IoError;
    add = addButton();
    REQUIRE(add != nullptr);
    add->Close();
    WarningCapture logs;
    REQUIRE(add->Open().IsOk());
    CHECK(rowAt(*add, 0) == nullptr);
    CHECK(logs.Take() == 1u);
    add->Close();
    app.Shutdown();
}

} // namespace inspector_platform_row_tests_file

#endif
