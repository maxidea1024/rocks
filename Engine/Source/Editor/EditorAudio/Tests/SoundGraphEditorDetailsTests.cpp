#include "../Private/SoundArrayElementCell.h"
#include "../Private/SoundGraphDetails.h"
#include "../Private/SoundGraphPinText.h"
#include "../Private/SoundValueField.h"
#include "SoundGraphMembersTestSupport.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphDetails.h>
#include <GraphView/GraphSessionModel.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorTargets.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Object/ModuleRegistration.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphNodeEdits.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/TextComboBox.h>

// SoundGraph 창의 Details 탭 시험이다(Docs/Design/AudioSystem 3.60a.9절). 진짜 Inspector를 붙인다:
// 타입마다 보이는 행, 멤버 편집 나누기, 이름 거절, Patch 고르기, Members 선택, 읽기 전용, 배열
// 원소, 타입 칸, 섞인 선택, 끌기, 재생 중 편집, 창을 닫은 뒤.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_editor_details_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;
using editor::ContainerOp;
using editor::InspectorValueState;
using soundgraph::SoundDocumentNodeType;
using soundgraph::SoundPinType;

namespace {

// 노드가 없는 그래프 자리다.
constexpr Vec2 EmptySpot{4000, 4000};
constexpr uint64 MissingPatchId = 3699;
constexpr StringView NameRow = "GraphNodeObject/General/Name";
constexpr StringView TypeRow = "GraphNodeObject/General/Type";
constexpr StringView ValueRow = "GraphNodeObject/Default Value/Value";
constexpr StringView FirstElementRow = "GraphNodeObject/Default Value/Value/0";
constexpr StringView ConstantRow = "GraphNodeObject/Constant/Value";
constexpr StringView PatchRow = "GraphNodeObject/Patch/properties/patch";
constexpr StringView DescriptionRow = "GraphNodeObject/Node/description";
constexpr StringView RejectedNotice = "The node could not be changed";
constexpr float NewValue = 2.5f;
// 교체와 그 페이드가 지나는 프레임 수다.
constexpr uint32 LiveFrames = 12;

// 편집기 모듈 타입의 등록이다. 끝날 때 뺀다.
struct EditorTypes {
    explicit EditorTypes(AssetEnv& env) noexcept : registration(env.types, env.allocator) {
    }

    ~EditorTypes() noexcept {
        CHECK(registration.Unregister().IsOk());
    }

    ModuleRegistration registration;
};

// 알림을 적어 두는 창이다.
class RecordingWindow final : public editor::AssetEditorWindow {
public:
    explicit RecordingWindow(Allocator& allocator) noexcept : reason(allocator) {
    }

    AssetId Asset() const noexcept override {
        return {};
    }

    void RequestClose() noexcept override {
    }

    void RequestToolBarRebuild() noexcept override {
    }

    void ShowError(const Text&, const Text&) noexcept override {
        ++errors;
    }

    void Notify(ui::NotificationInfo&& notice, bool) noexcept override {
        ++notices;
        CHECK(notice.text.SourcePattern() == RejectedNotice);
        CHECK(reason.TryAssign(notice.subText.SourcePattern()).IsOk());
    }

    // 앞 확인 뒤에 까닭이 expected인 알림 하나만 왔는지다.
    bool TookNotice(StringView expected) noexcept {
        const bool matches = notices == 1 && errors == 0 && reason.View() == expected;
        notices = 0;
        return matches;
    }

    String reason;
    uint32 notices = 0;
    uint32 errors = 0;
};

// element 아래의 첫 T다.
template <class T>
T* FindIn(ui::Element* element) noexcept {
    if (element == nullptr) {
        return nullptr;
    }

    if (auto* found = ui::ElementCast<T>(element)) {
        return found;
    }

    for (usize at = 0; at < element->ChildCount(); ++at) {
        if (T* found = FindIn<T>(element->ChildAt(at))) {
            return found;
        }
    }

    return nullptr;
}

bool IsEnabledInTree(const ui::Element* element) noexcept {
    for (; element != nullptr; element = element->Parent()) {
        if (!element->IsEnabled()) {
            return false;
        }
    }

    return true;
}

// 세부 내용이 진짜 Inspector인 창이다.
struct DetailsScene : MembersScene {
    DetailsScene(const char* projectTag, const char* engineTag) noexcept
        : MembersScene(projectTag, engineTag), types(preview.sounds.env), editors(allocator),
          recorder(allocator) {
        ready = ready && generated::EditorBackend::RegisterModuleTypes(types.registration) &&
                RegisterDefaultValueEditors(editors) && RegisterSoundArrayElementCell(editors);
        hostWindow = &recorder;
        detailsFactory = editor::AssetDetailsFactory::CreateLambda(
            [this](const editor::AssetDetailsArgs& args) noexcept { return MakeInspector(args); });
    }

    // 대리 객체의 타입 등록이 빠지기 전에 창 내용을 놓는다.
    ~DetailsScene() noexcept {
        CloseContent();
    }

    void CloseContent() noexcept {
        if (content.release.IsBound()) {
            content.release.Execute();
        }

        content = {};
        window.Reset();
    }

    editor::SoundGraphDetails& Details() noexcept {
        return window->NodeDetails();
    }

    editor::GraphDetails& Following() noexcept {
        return *Details().Following();
    }

    // 미룬 따라가기와 행 다시 짓기를 한다.
    bool Follow() noexcept {
        if (!Settle()) {
            return false;
        }

        Following().Flush();
        view->FlushPending();
        if (!Paint()) {
            return false;
        }

        view->FlushPending();
        return Settle();
    }

    bool Select(Guid node) noexcept {
        const Guid nodes[] = {node};
        Canvas().SetSelection(nodes);
        return Follow();
    }

    // 노드 메뉴로 type 노드를 더한다. 새 노드가 골라진다.
    Guid AddNode(StringView type) noexcept {
        if (!Canvas().OpenActionMenu({400, 300}, {})) {
            return Guid{};
        }

        editor::GraphActionMenu* menu = Canvas().OpenedActionMenu();
        const Name name = preview.sounds.Intern(type);
        for (usize at = 0; menu != nullptr && at < menu->EntryCount(); ++at) {
            if (menu->EntryAt(at).nodeType == name) {
                return menu->ChooseEntry(at) && Follow() && Canvas().Selection().Count() == 1
                           ? *Canvas().Selection().begin()
                           : Guid{};
            }
        }

        return Guid{};
    }

    bool Has(StringView row) noexcept {
        return view->FindField(row).IsValid();
    }

    bool SetText(StringView row, StringView text) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Utf8String;
        return value.string.TryAssign(text) && view->FindField(row).Set(value) && Follow();
    }

    bool SetFloat(StringView row, float number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Float32;
        value.float32 = number;
        return view->FindField(row).Set(value) && Follow();
    }

    bool SetPatch(AssetId patch) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::AssetId;
        value.guid = patch.value;
        return view->FindField(PatchRow).Set(value) && Follow();
    }

    bool TextIs(StringView row, StringView text) noexcept {
        FieldValue value(allocator);
        auto read = view->FindField(row).Read(value);
        return read && read.Value() == InspectorValueState::Single && value.string.View() == text;
    }

    bool FloatIs(StringView row, float number) noexcept {
        FieldValue value(allocator);
        auto read = view->FindField(row).Read(value);
        return read && read.Value() == InspectorValueState::Single && value.float32 == number;
    }

    bool PatchIs(AssetId patch) noexcept {
        FieldValue value(allocator);
        auto read = view->FindField(PatchRow).Read(value);
        return read && read.Value() == InspectorValueState::Single && value.guid == patch.value;
    }

    bool HasPin(Guid node, StringView pin, nodegraph::PinDirection direction) noexcept {
        return Canvas().PinEndpoint({node, preview.sounds.Intern(pin), direction}).HasValue();
    }

    FieldValue FloatValue(float number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Float32;
        value.float32 = number;
        return value;
    }

    // 문서에 있는 node의 속성 byte다(없으면 빈 배열).
    Array<uint8> BytesOf(Guid node) noexcept {
        Array<uint8> bytes(allocator);
        auto read = Canvas().Model()->Read();
        const nodegraph::Graph* graph =
            read ? read.Value().View().FindGraph(Canvas().Graph()) : nullptr;
        const nodegraph::GraphNode* found =
            graph != nullptr ? read.Value().View().FindNode(*graph, node) : nullptr;
        CHECK(found != nullptr && bytes.TryAppend(found->properties.bytes.View()).IsOk());
        return bytes;
    }

    // key 멤버의 값 타입이다.
    SoundPinType TypeOf(uint64 key) noexcept {
        return Model().Find(key)->type;
    }

    // 화면의 element 가운데를 누른다.
    bool Click(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        const Vec2 at = geometry.render.Apply(geometry.size * 0.5f);
        for (const ui::PointerEventType type :
             {ui::PointerEventType::Move, ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            if (!app.RoutePointer(ui::PointerEvent{type, at})) {
                return false;
            }
        }

        return Follow();
    }

    EditorTypes types;
    editor::InspectorValueEditors editors;
    RecordingWindow recorder;
    SharedPtr<editor::InspectorView> view;

private:
    // Inspector 모듈의 세부 공장과 같다(설정 기억은 없다).
    Result<editor::AssetDetailsContent>
    MakeInspector(const editor::AssetDetailsArgs& args) noexcept {
        using Made = Result<editor::AssetDetailsContent>;
        auto made = SharedPtr<editor::InspectorView>::TryMake(allocator, allocator, args.shaper,
                                                              ui::Platform{});
        if (!made) {
            return Made::Failure(made.Error());
        }

        view = made.Value();
        if (auto built =
                view->Initialize({.editors = &editors, .instanceLayouts = args.instanceLayouts});
            !built) {
            return Made::Failure(built.Error());
        }

        view->SetAssetContext({.assets = args.assets, .browsing = args.browsing});
        const auto show = [shown = view, document = args.document, commands = args.commands,
                           object = args.object](
                              const editor::AssetDetailsTargets& targets) noexcept -> Result<void> {
            const ObjectHandle asset[] = {object};
            if (targets.document == nullptr) {
                return shown->SetTargets(
                    {.document = document, .commands = commands, .objects = asset});
            }

            return shown->SetTargets({.document = targets.document,
                                      .commands = targets.commands,
                                      .objects = targets.objects,
                                      .defaults = targets.defaults});
        };
        if (auto shown = show({}); !shown) {
            return Made::Failure(shown.Error());
        }

        editor::AssetDetailsContent built;
        built.element = view;
        built.release = Delegate<void()>::CreateLambda(
            [shown = view]() noexcept { CHECK(shown->SetTargets({}).IsOk()); });
        built.retarget =
            Delegate<Result<void>(const editor::AssetDetailsTargets&)>::CreateLambda(show);
        return Made::Success(Move(built));
    }
};

} // namespace

// 멤버의 타입을 바꾸면 이름과 고른 것은 그대로고 행은 새 타입의 값 하나다. 값이 없는 타입과 값
// 출력에는 값 행이 없다.
TEST(EditorAudio_SoundGraphDetailsRowsByMemberType) {
    DetailsScene scene("sound-details-types", "sound-details-types-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_DetailsTypes", ObjectTypeIdOf<SoundGraphPatch>()));
    Array<SoundPinType> types(scene.allocator);
    for (const SoundGraphMemberKind kind : Kinds) {
        const uint64 key = scene.Add(kind, "Level");
        REQUIRE(key != NoSoundGraphMemberKey && scene.Follow());
        CHECK(scene.Following().ShowsNodes());
        const Guid node = scene.Model().NodesOf(key)[0].node;
        REQUIRE(soundgraph::CollectSoundGraphMemberTypes(kind, true, types));
        CHECK(types.Size() > 1);
        for (const SoundPinType type : types) {
            if (type != scene.TypeOf(key)) {
                REQUIRE(scene.Details().ChangeType(type) && scene.Follow());
            }

            CHECK(scene.TypeOf(key) == type);
            CHECK(scene.Members().SelectedKey() == key);
            CHECK(scene.Model().NodesOf(key)[0].node == node);
            CHECK(scene.TextIs(NameRow, "Level") && scene.Has(TypeRow));
            const bool valued =
                kind != SoundGraphMemberKind::Output && !editor::SoundValueField(type).IsEmpty();
            CHECK(scene.Has(ValueRow) == valued);
            CHECK(!scene.Has(ConstantRow));
            CHECK(!scene.Has("GraphNodeObject/Default Value/properties/floatValue"));
        }

        // 다음 종류의 같은 이름과 섞이지 않게 비운다.
        REQUIRE(scene.Key(input::Key::Delete));
    }

    CHECK(scene.recorder.notices == 0);
}

// 상수에는 값 행만 있다.
TEST(EditorAudio_SoundGraphDetailsConstantRows) {
    DetailsScene scene("sound-details-constants", "sound-details-constants-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_DetailsConstants"));
    usize constants = 0;
    for (const SoundDocumentNodeType& type : soundgraph::SoundDocumentNodeTypes()) {
        if (type.role != SoundDocumentRole::Constant) {
            continue;
        }

        ++constants;
        REQUIRE(scene.AddNode(type.type) != Guid{});
        CHECK(scene.Has(ConstantRow));
        CHECK(!scene.Has(NameRow) && !scene.Has(TypeRow) && !scene.Has(ValueRow));
        CHECK(scene.Has(DescriptionRow));
    }

    CHECK(constants > 0);

    // 멤버도 상수도 아닌 노드는 자기 속성 그대로다.
    REQUIRE(scene.AddNode("Sound.Delay") != Guid{});
    CHECK(scene.Has("GraphNodeObject/Delay/properties/maxDelayTime"));
    CHECK(!scene.Has(NameRow) && !scene.Has(ConstantRow));
}

// 노드 하나의 값과 이름을 고치면 멤버의 노드가 모두 따라가고 되돌리기는 한 번이다. 못 쓰는 이름은
// 까닭을 알리고 되돌아간다.
TEST(EditorAudio_SoundGraphDetailsShareMemberEdits) {
    DetailsScene scene("sound-details-share", "sound-details-share-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_DetailsShare"));
    const uint64 other = scene.Add(SoundGraphMemberKind::Input, "Angle");
    const uint64 key = scene.Add(SoundGraphMemberKind::Input, "Speed");
    REQUIRE(other != NoSoundGraphMemberKey && key != NoSoundGraphMemberKey);
    REQUIRE(scene.Drop(key, EmptySpot) && scene.Model().NodesOf(key).Size() == 2);
    REQUIRE(scene.Select(scene.Model().NodesOf(key)[0].node));

    REQUIRE(scene.SetFloat(ValueRow, NewValue));
    CHECK(scene.FloatIs(ValueRow, NewValue));
    CHECK(scene.Model().NodesOf(scene.KeyOf("Speed")).Size() == 2);
    REQUIRE(scene.Canvas().UndoEdit() && scene.Follow());
    CHECK(scene.FloatIs(ValueRow, 0));
    CHECK(scene.Model().NodesOf(scene.KeyOf("Speed")).Size() == 2);

    REQUIRE(scene.SetText(NameRow, "Pace"));
    CHECK(scene.KeyOf("Speed") == NoSoundGraphMemberKey);
    CHECK(scene.Model().NodesOf(scene.KeyOf("Pace")).Size() == 2);
    CHECK(scene.recorder.notices == 0);

    REQUIRE(scene.SetText(NameRow, "Angle"));
    CHECK(scene.recorder.TookNotice("Another member already uses this name"));
    CHECK(scene.TextIs(NameRow, "Pace"));
    REQUIRE(scene.SetText(NameRow, ""));
    CHECK(scene.recorder.TookNotice("The name cannot be empty"));
    CHECK(scene.TextIs(NameRow, "Pace"));
    CHECK(scene.Model().NodesOf(scene.KeyOf("Pace")).Size() == 2);

    // 두 노드를 함께 골라도 한 멤버다.
    const Guid both[] = {scene.Model().NodesOf(scene.KeyOf("Pace"))[0].node,
                         scene.Model().NodesOf(scene.KeyOf("Pace"))[1].node};
    scene.Canvas().SetSelection(both);
    REQUIRE(scene.Follow());
    CHECK(scene.TextIs(NameRow, "Pace") && scene.Has(TypeRow));
    // 멤버가 다르면 이름과 타입이 없고 값은 타입이 같을 때 있다.
    const Guid mixed[] = {both[0], scene.Model().NodesOf(scene.KeyOf("Angle"))[0].node};
    scene.Canvas().SetSelection(mixed);
    REQUIRE(scene.Follow());
    CHECK(!scene.Has(NameRow) && !scene.Has(TypeRow) && scene.Has(ValueRow));
}

// 뜻이 다른 값(기본값 없는 출력, 상수, 다른 종류의 멤버)이 섞이면 고른 순서와 상관없이 값 행이
// 없다.
TEST(EditorAudio_SoundGraphDetailsMixedKinds) {
    DetailsScene scene("sound-details-mixed", "sound-details-mixed-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_DetailsMixed", ObjectTypeIdOf<SoundGraphPatch>()));
    Array<Guid> nodes(scene.allocator);
    for (const SoundGraphMemberKind kind : Kinds) {
        const StringView name = kind == SoundGraphMemberKind::Input    ? "Speed"
                                : kind == SoundGraphMemberKind::Output ? "Result"
                                                                       : "Kept";
        const uint64 key = scene.Add(kind, name);
        REQUIRE(key != NoSoundGraphMemberKey && scene.TypeOf(key) == SoundPinType::Float);
        REQUIRE(nodes.TryPushBack(scene.Model().NodesOf(key)[0].node));
    }

    const Guid constant = scene.AddNode("Sound.Constant.Float");
    REQUIRE(constant != Guid{} && scene.Has(ConstantRow) && nodes.TryPushBack(constant));
    for (const Guid& first : nodes) {
        for (const Guid& second : nodes) {
            if (first == second) {
                continue;
            }

            const Guid both[] = {first, second};
            scene.Canvas().SetSelection(both);
            REQUIRE(scene.Follow());
            CHECK(scene.Following().ShowsNodes() && scene.Has(DescriptionRow));
            CHECK(!scene.Has(NameRow) && !scene.Has(TypeRow));
            CHECK(!scene.Has(ValueRow) && !scene.Has(ConstantRow));
        }
    }
}

// 값을 끄는 동안에도 멤버의 노드가 함께 바뀐다. 취소하면 모두 처음 값이고, 놓으면 되돌리기 하나다.
TEST(EditorAudio_SoundGraphDetailsDragSharesMember) {
    DetailsScene scene("sound-details-drag", "sound-details-drag-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_DetailsDrag"));
    const uint64 key = scene.Add(SoundGraphMemberKind::Input, "Speed");
    REQUIRE(key != NoSoundGraphMemberKey);
    REQUIRE(scene.Drop(key, EmptySpot) && scene.Model().NodesOf(key).Size() == 2);
    const Guid nodes[] = {scene.Model().NodesOf(key)[0].node, scene.Model().NodesOf(key)[1].node};
    REQUIRE(scene.Select(nodes[0]));
    const Array<uint8> start = scene.BytesOf(nodes[0]);
    const usize records = scene.editing.History().UndoCount();
    // 두 노드가 같은 byte이고, 처음과 같은지가 expected인지다.
    const auto shared = [&](bool expected) noexcept {
        const Array<uint8> first = scene.BytesOf(nodes[0]);
        return first == scene.BytesOf(nodes[1]) && (first == start) == expected;
    };
    REQUIRE(shared(true));

    const auto drag = [&](float number) noexcept {
        const auto stepped = scene.view->FindField(ValueRow).UpdateDrag(scene.FloatValue(number));
        return stepped && stepped.Value().IsSuccess() && scene.Follow();
    };
    REQUIRE(scene.view->FindField(ValueRow).BeginDrag());
    for (const float number : {0.5f, 1.0f, NewValue}) {
        REQUIRE(drag(number));
        CHECK(scene.FloatIs(ValueRow, number) && shared(false));
    }

    REQUIRE(scene.view->FindField(ValueRow).CancelDrag() && scene.Follow());
    CHECK(scene.FloatIs(ValueRow, 0) && shared(true));
    CHECK(scene.editing.History().UndoCount() == records);

    REQUIRE(scene.view->FindField(ValueRow).BeginDrag());
    REQUIRE(drag(0.5f));
    REQUIRE(scene.view->FindField(ValueRow).CommitDrag(scene.FloatValue(NewValue)) &&
            scene.Follow());
    CHECK(scene.FloatIs(ValueRow, NewValue) && shared(false));
    CHECK(scene.Model().NodesOf(scene.KeyOf("Speed")).Size() == 2);
    CHECK(scene.editing.History().UndoCount() == records + 1);
    REQUIRE(scene.Canvas().UndoEdit() && scene.Follow());
    CHECK(scene.FloatIs(ValueRow, 0) && shared(true));
    CHECK(scene.recorder.notices == 0);
}

// Patch를 고르면 핀이 그 Patch의 것이 되고 비우면 없어진다. 잠깐 연 패키지는 닫힌다. 읽지 못하면
// 알리고 앞 Patch가 남는다.
TEST(EditorAudio_SoundGraphDetailsChoosePatch) {
    using nodegraph::PinDirection;
    DetailsScene scene("sound-details-patch", "sound-details-patch-engine");
    REQUIRE(scene.ready && scene.preview.sounds.MakeGraph());
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_DetailsPatch"));
    const Guid node = scene.AddNode("Sound.Patch");
    REQUIRE(node != Guid{} && scene.Has(PatchRow));
    CHECK(!scene.HasPin(node, "In", PinDirection::Input));
    const usize opened = scene.preview.sounds.Packages().Count();

    REQUIRE(scene.SetPatch(FixedId(PatchId)));
    CHECK(scene.PatchIs(FixedId(PatchId)));
    CHECK(scene.HasPin(node, "In", PinDirection::Input) &&
          scene.HasPin(node, "Out", PinDirection::Output));
    CHECK(scene.preview.sounds.Packages().Count() == opened);
    CHECK(scene.recorder.notices == 0);

    REQUIRE(scene.SetPatch(FixedId(MissingPatchId)));
    CHECK(scene.recorder.TookNotice("The patch could not be read; see the log"));
    CHECK(scene.PatchIs(FixedId(PatchId)) && scene.HasPin(node, "In", PinDirection::Input));
    CHECK(scene.preview.sounds.Packages().Count() == opened);

    REQUIRE(scene.SetPatch({}));
    CHECK(scene.PatchIs({}) && !scene.HasPin(node, "In", PinDirection::Input));
    REQUIRE(scene.Canvas().UndoEdit() && scene.Follow());
    CHECK(scene.PatchIs(FixedId(PatchId)) && scene.HasPin(node, "In", PinDirection::Input));
}

// Patch 창에서는 자기나 자기를 부르는 Patch를 고르지 못한다.
TEST(EditorAudio_SoundGraphDetailsRejectRecursivePatch) {
    DetailsScene scene("sound-details-recursive", "sound-details-recursive-engine");
    REQUIRE(scene.ready && scene.Register() && scene.preview.sounds.MakeGraph());
    REQUIRE(scene.OpenWindow(FixedId(InnerPatchId), ObjectTypeIdOf<SoundGraphPatch>()));
    const Guid node = scene.AddNode("Sound.Patch");
    REQUIRE(node != Guid{});
    for (const uint64 patch : {InnerPatchId, PatchId}) {
        REQUIRE(scene.SetPatch(FixedId(patch)));
        CHECK(scene.recorder.TookNotice("A patch cannot call itself"));
        CHECK(scene.PatchIs({}));
    }
}

// 저장하지 않은 편집으로 자기를 부르게 된 Patch도 고르지 못한다(색인은 아직 모른다).
TEST(EditorAudio_SoundGraphDetailsRejectUnsavedRecursion) {
    DetailsScene scene("sound-details-unsaved", "sound-details-unsaved-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph());
    REQUIRE(scene.OpenWindow(FixedId(PatchId), ObjectTypeIdOf<SoundGraphPatch>()));
    const Guid node = scene.AddNode("Sound.Patch");
    REQUIRE(node != Guid{});
    REQUIRE(sounds.Packages().Open(FixedId(InnerPatchId)));
    REQUIRE(sounds.Write<SoundGraphPatch>(
        InnerPatchId, [&](ObjectRegistry&, ObjectHandle, SoundGraphPatch& patch) noexcept {
            return sounds.FillPatch(patch.document, 1.0f, PatchId);
        }));
    const usize opened = sounds.Packages().Count();
    REQUIRE(scene.SetPatch(FixedId(InnerPatchId)));
    CHECK(scene.recorder.TookNotice("A patch cannot call itself"));
    CHECK(scene.PatchIs({}) && sounds.Packages().Count() == opened);
}

// Members에서 고른 멤버를 설명 없이 보인다. 그래프에서 고른 노드가 먼저고, 둘 다 없으면 에셋이다.
TEST(EditorAudio_SoundGraphDetailsFollowMembers) {
    DetailsScene scene("sound-details-members", "sound-details-members-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_DetailsMembers"));
    CHECK(!scene.Following().ShowsNodes());
    const uint64 first = scene.Add(SoundGraphMemberKind::Input, "First");
    const uint64 second = scene.Add(SoundGraphMemberKind::Variable, "Second");
    REQUIRE(first != NoSoundGraphMemberKey && second != NoSoundGraphMemberKey);
    REQUIRE(scene.Follow());
    CHECK(scene.TextIs(NameRow, "Second") && !scene.Has(DescriptionRow));
    scene.Members().SelectMember(first);
    REQUIRE(scene.Follow());
    CHECK(scene.TextIs(NameRow, "First") && !scene.Has(DescriptionRow));

    REQUIRE(scene.Select(scene.Model().NodesOf(second)[0].node));
    CHECK(scene.TextIs(NameRow, "Second") && scene.Has(DescriptionRow));
    scene.Canvas().ClearSelection();
    REQUIRE(scene.Follow());
    CHECK(!scene.Following().ShowsNodes() && !scene.Has(NameRow));

    // 고른 멤버를 지우면 남은 것을, 마지막이면 에셋을 보인다.
    scene.Members().SelectMember(first);
    REQUIRE(scene.Follow() && scene.Following().ShowsNodes());
    REQUIRE(scene.Key(input::Key::Delete) && scene.Follow());
    CHECK(scene.KeyOf("First") == NoSoundGraphMemberKey && !scene.TextIs(NameRow, "First"));
    CHECK(scene.Following().ShowsNodes() ==
          (scene.Members().SelectedKey() != NoSoundGraphMemberKey));
}

// 배열 원소의 칸은 그 배열이 쓰는 값 하나다.
TEST(EditorAudio_SoundGraphDetailsArrayElements) {
    DetailsScene scene("sound-details-array", "sound-details-array-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_DetailsArray"));
    const uint64 key = scene.Add(SoundGraphMemberKind::Input, "Steps");
    REQUIRE(key != NoSoundGraphMemberKey);
    REQUIRE(scene.Details().ChangeType(SoundPinType::FloatArray) && scene.Follow());
    REQUIRE(scene.view->FindField(ValueRow).EditContainer(ContainerOp::Add) && scene.Follow());
    REQUIRE(scene.Has(FirstElementRow));
    REQUIRE(scene.view->Grid()->SetExpanded(scene.view->FindField(ValueRow).Key(), true) &&
            scene.Follow());
    const auto* number = FindIn<ui::NumericEntryBox>(scene.view.Get());
    REQUIRE(number != nullptr);
    CHECK(number->Value() && *number->Value() == 0);

    FieldValue value(scene.allocator);
    value.kind = ValueKind::Float32;
    value.float32 = NewValue;
    REQUIRE(scene.view->FindField(FirstElementRow).Child("floatValue").Set(value) &&
            scene.Follow());
    number = FindIn<ui::NumericEntryBox>(scene.view.Get());
    REQUIRE(number != nullptr);
    CHECK(number->Value() && *number->Value() == static_cast<double>(NewValue));

    REQUIRE(scene.Details().ChangeType(SoundPinType::StringArray) && scene.Follow());
    CHECK(!scene.Has(FirstElementRow));
    REQUIRE(scene.view->FindField(ValueRow).EditContainer(ContainerOp::Add) && scene.Follow());
    REQUIRE(scene.view->Grid()->SetExpanded(scene.view->FindField(ValueRow).Key(), true) &&
            scene.Follow());
    CHECK(scene.Has(FirstElementRow));
    CHECK(FindIn<ui::NumericEntryBox>(scene.view.Get()) == nullptr);
    CHECK(scene.recorder.notices == 0);
}

// 타입 칸은 원소 타입 목록과 배열 단추다. 고른 것이 그 자리에서 칸에 보인다.
TEST(EditorAudio_SoundGraphDetailsTypeCell) {
    DetailsScene scene("sound-details-cell", "sound-details-cell-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_DetailsCell"));
    const uint64 key = scene.Add(SoundGraphMemberKind::Variable, "Tone");
    REQUIRE(key != NoSoundGraphMemberKey && scene.Follow());
    auto* combo = FindIn<ui::TextComboBox>(scene.view.Get());
    REQUIRE(combo != nullptr);
    CHECK(combo->SelectedText() == editor::SoundPinTypeText(SoundPinType::Float).SourcePattern());

    const auto choose = [&](SoundPinType type) noexcept {
        combo = FindIn<ui::TextComboBox>(scene.view.Get());
        const Text text = editor::SoundPinTypeText(type);
        for (usize at = 0; combo != nullptr && at < combo->OptionCount(); ++at) {
            if (combo->OptionAt(at) == text.SourcePattern()) {
                return combo->Select(static_cast<int32>(at), ui::SelectionCause::Pointer).IsOk() &&
                       scene.Follow();
            }
        }

        return false;
    };
    const auto check = [&]() noexcept {
        combo = FindIn<ui::TextComboBox>(scene.view.Get());
        return combo != nullptr ? FindIn<ui::CheckBox>(combo->Parent()) : nullptr;
    };

    REQUIRE(choose(SoundPinType::Int));
    CHECK(scene.TypeOf(key) == SoundPinType::Int);
    REQUIRE(check() != nullptr && check()->GetState() == ui::CheckState::Unchecked);
    REQUIRE(scene.Click(*check()));
    CHECK(scene.TypeOf(key) == SoundPinType::IntArray);
    REQUIRE(check() != nullptr);
    CHECK(check()->GetState() == ui::CheckState::Checked);

    // 배열은 새 타입에서도 배열이다.
    REQUIRE(choose(SoundPinType::Bool));
    CHECK(scene.TypeOf(key) == SoundPinType::BoolArray);
    REQUIRE(check() != nullptr && scene.Click(*check()));
    CHECK(scene.TypeOf(key) == SoundPinType::Bool);
    CHECK(scene.Members().SelectedKey() == key);

    // 읽기 전용이면 칸이 꺼지고 풀면 돌아온다.
    auto document = scene.editing.OpenDocument(scene.asset);
    REQUIRE(document);
    document.Value()->SetReadOnly(true);
    REQUIRE(scene.Follow());
    combo = FindIn<ui::TextComboBox>(scene.view.Get());
    REQUIRE(combo != nullptr);
    CHECK(!IsEnabledInTree(combo));
    CHECK(!scene.Details().ChangeType(SoundPinType::Float));
    CHECK(scene.TypeOf(key) == SoundPinType::Bool);
    document.Value()->SetReadOnly(false);
    REQUIRE(scene.Follow());
    combo = FindIn<ui::TextComboBox>(scene.view.Get());
    REQUIRE(combo != nullptr);
    CHECK(IsEnabledInTree(combo));
}

// 재생 중에 Details에서 고친 기본값은 재생을 잇는 채로 반영된다.
TEST(EditorAudio_SoundGraphDetailsLiveValue) {
    DetailsScene scene("sound-details-live", "sound-details-live-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeClip(LongPath, LongId, LongFrames));
    soundgraph::SoundPinValue clip(sounds.ObjectAllocator());
    clip.clipAsset = FixedId(LongId);
    soundgraph::SoundGraphInputProperties level(sounds.ObjectAllocator());
    level.floatValue = 1.0f;
    REQUIRE(level.name.TryAssign("Level"));
    // 1 OnPlay → 2 Clip Player(Long) → 3 Gain(5 입력 Level) → 4 출력이다.
    REQUIRE(sounds.Make<SoundGraph>(
        GraphPath, GraphId, [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
            return sounds.Fill(graph.document, [&](nodegraph::Graph& main) noexcept {
                return sounds.AddNode(main, 1, "Sound.OnPlay") &&
                       sounds.AddNode(main, 2, "Sound.ClipPlayer.Mono") &&
                       sounds.AddNode(main, 3, "Sound.Gain") &&
                       sounds.AddNode(main, 4, "Sound.Output.Mono") &&
                       sounds.AddNode(main, 5, "Sound.Input.Float", sounds.Record(level).View()) &&
                       sounds.AddEdge(main, 1, "On Play", 2, "Play") &&
                       sounds.AddEdge(main, 2, "Out 0", 3, "In") &&
                       sounds.AddEdge(main, 5, "Value", 3, "Gain") &&
                       sounds.AddEdge(main, 3, "Out", 4, "Out 0") &&
                       sounds.AddEdge(main, 2, "On Finished", 4, "On Finished") &&
                       sounds.SetDefault(main, 1, "Clip", clip);
            });
        }));
    REQUIRE(scene.OpenWindow(FixedId(GraphId), ObjectTypeIdOf<SoundGraph>()));
    REQUIRE(scene.Select({SoundNodeHigh, 5}));
    CHECK(scene.FloatIs(ValueRow, 1.0f));
    REQUIRE(scene.content.commands->Execute(editor::SoundGraphEditorPlayCommand));
    editor::SoundPreviewPlayer& player = scene.preview.player;
    const PlaybackHandle handle = player.Handle();
    const auto frames = [&](uint32 count) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            scene.preview.Frame();
            scene.registration.Tick();
        }
    };
    frames(LiveFrames);
    CHECK(player.Audio()->ControlStats().graphReplacements == 0);
    REQUIRE(scene.SetFloat(ValueRow, NewValue));
    frames(LiveFrames);
    CHECK(player.Audio()->ControlStats().graphReplacements == 1);
    CHECK(player.Handle() == handle && player.IsPlaying(FixedId(GraphId)));

    // 끄는 동안에도 반영된다.
    REQUIRE(scene.view->FindField(ValueRow).BeginDrag());
    REQUIRE(scene.view->FindField(ValueRow).UpdateDrag(scene.FloatValue(0.5f)) && scene.Follow());
    frames(LiveFrames);
    CHECK(player.Audio()->ControlStats().graphReplacements == 2);
    REQUIRE(scene.view->FindField(ValueRow).CommitDrag(scene.FloatValue(0.5f)) && scene.Follow());
    CHECK(player.Handle() == handle && player.IsPlaying(FixedId(GraphId)));
}

// 창 내용을 놓은 뒤에는 남은 보기와 캔버스를 만져도 노드를 따라가지 않는다.
TEST(EditorAudio_SoundGraphDetailsAfterRelease) {
    DetailsScene scene("sound-details-release", "sound-details-release-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_DetailsRelease"));
    const uint64 key = scene.Add(SoundGraphMemberKind::Input, "Speed");
    REQUIRE(key != NoSoundGraphMemberKey && scene.Follow());
    const SharedPtr<editor::SoundGraphEditorWindow> window = scene.window;
    REQUIRE(scene.content.release.IsBound());
    scene.content.release.Execute();
    scene.content.release = {};
    CHECK(window->NodeDetails().Following() == nullptr);
    CHECK(!window->NodeDetails().ChangeType(SoundPinType::Int));
    window->NodeDetails().OnGraphSelectionChanged();
    window->NodeDetails().OnMembersChanged();
    window->NodeDetails().Update();
    scene.view->FlushPending();
    CHECK(scene.view->TargetCount() == 0 && !scene.Has(NameRow));
    CHECK(scene.Paint());
}

} // namespace sound_graph_editor_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
