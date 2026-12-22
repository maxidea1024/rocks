#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Developer/MeshTools/Tests/MeshToolsTestSupport.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/MeshDetailsLayout.h"
#include "../Private/MeshEditorCVars.h"

#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>

#include <Base/NumericLimits.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Config/CVarAccess.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialModule.h>
#include <Mesh/Common/MeshMaterialSlot.generated.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiCore/ModalWindowService.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShapeRun.h>
#include <UiFramework/Text/TextShaper.h>

// 메시 편집기 Details 시험이다(Docs/Design/MeshEditor 8.10절 MX2b1 — 창 없이): 디스크 임시 프로젝트
// 세션에 정적 메시 Box(슬롯 넷, 원본 LOD 하나 — 묶음 "Red"·"Green", 섹션 1 항목 materialIndex 3),
// 머티리얼 둘(M_Red·M_Blue), 원본 없는 스킨 메시 Rig를 두고 메시 문서마다 인스턴스 배치를 건
// InspectorView로 본다: 범주 순서, 머리 글(복수형)·No Materials 행·목록 복사 조건, 슬롯 더하기·
// 지우기(쓰는 슬롯 거부, 경고 한 번, 명시 번호 고침)·이름 바꾸기·머티리얼 바꾸기(이름 채우기·
// 고유 가져온 이름)·되돌리기, 덧씌움 줄(값·CVar), 행·목록 복사 붙여넣기, 다시 짓기 없는 이름 칸
// 맞추기, 이름 바꾸기가 원본을 다시 열지 않음. 이름만 바뀐 원본·읽지 못하는 원본, 묶음 번호 대체
// 섹션의 지우기, 편집하지 않은 초점 칸, Release 뒤·다시 짓기 뒤 옛 칸의 확정, 묻는 동안 바뀐 문서,
// 지우기 경고 창.
namespace mesh_details_layout_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::CommandHeader;
using editor::EditCommands;
using editor::EditDocuments;
using editor::InspectorInstanceLayout;
using editor::InspectorLayoutBuilder;
using editor::InspectorValueEditors;
using editor::InspectorView;
using editor::MeshDetailsLayout;
using editor::MeshEditorKind;
using editor_session_test::SessionScene;
using editor_set_test::RepresentativeOf;
using mesh_tools_test::BuildPolygonMesh;
using mesh_tools_test::PolygonSpec;
using mesh_tools_test::SlotNames;

namespace {

constexpr uint64 BoxId = 7301;
constexpr uint64 RedId = 7302;
constexpr uint64 BlueId = 7303;
constexpr uint64 RigId = 7304;

constexpr StringView CategoryName = "Material Slots";
constexpr StringView StaticOverlayVar = "mesh.static.ui_show_material_slot_overlay";
// 시험 설정 문맥 ID다(고정 값).
constexpr ContextId MeshDetailsSettingContext{0x4d45534844455453, 1};
constexpr float TestGlyphAdvance = 7.0f;

// 슬롯 행 값 칸의 자식 순서다(에셋 칸: 위 줄·customContent, 아래 줄: 슬롯 줄·덧씌움 줄, 슬롯 줄:
// "Slot"·이름 칸·지우기 단추).
constexpr usize EntryContentChild = 1;
constexpr usize SlotLineChild = 0;
constexpr usize NameBoxChild = 1;
constexpr usize RemoveChild = 2;

String& TestClipboard() noexcept {
    static SystemAllocator allocator;
    static String text(allocator);
    return text;
}

Result<void> ReadTestClipboard(String& out) noexcept {
    out.Clear();
    return out.TryAppend(TestClipboard().View());
}

Result<void> WriteTestClipboard(StringView text) noexcept {
    return TestClipboard().TryAssign(text);
}

// 글자마다 고정 폭인 시험 셰이퍼다(Inspector 시험 셰이퍼와 같다).
class MeshDetailsTestShaper final : public ui::TextShaper {
public:
    explicit MeshDetailsTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return Shape(label, Text::FromValue(resolved), style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        return ShapePlain(label, view.source, size);
    }

    Result<void> ShapeRuns(Allocator&, ui::TextLabel& label, StringView plain,
                           Span<const ui::TextShapeRun> runs,
                           const ui::ParagraphShapeOptions&) noexcept override {
        return ShapePlain(label, plain, runs.IsEmpty() ? ui::SmallFontSize : runs[0].font.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView plain, float size) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize i = 0; i < plain.ByteCount(); ++i) {
            const bool continuation = (static_cast<uint8>(plain.Data()[i]) & 0xC0) == 0x80;
            if (continuation && !clusters.IsEmpty()) {
                clusters[clusters.Size() - 1].byteEnd = i + 1;
                continue;
            }

            if (auto added = clusters.TryPushBack({.byteEnd = i + 1, .advance = TestGlyphAdvance});
                !added) {
                return added;
            }
        }

        return label.SetShapedText(plain, clusters.View(), {}, size + 4, false);
    }

    Allocator& allocator_;
};

// 문구를 원문 문맥으로 풀어 expected와 비교한다.
bool ShowsAs(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

bool EndsWith(StringView text, StringView tail) noexcept {
    if (text.ByteCount() < tail.ByteCount()) {
        return false;
    }

    return text.SliceBytes(text.ByteCount() - tail.ByteCount(), tail.ByteCount()) == tail;
}

// 시험 장면이다: 에셋 세션(Box·M_Red·M_Blue·Rig — 모두 열림), 편집 기반, 시험 셰이퍼.
struct Scene {
    Scene() noexcept
        : allocator(env.allocator), assets(env, "mesh-details", "mesh-details-engine"),
          documents(env.allocator), commands(env.allocator, documents), bulk(env.allocator) {
        ready = env.Ready() && RegisterMaterialTypes(env.modules).IsOk() &&
                RegisterMeshTypes(env.modules).IsOk() && assets.Prepare(env, nullptr) &&
                WriteBox() && assets.Open(env) &&
                assets.session.Packages().Open(FixedId(BoxId)).IsOk() &&
                Create("/Game/M_Red", ObjectTypeIdOf<Material>(), RedId) &&
                Create("/Game/M_Blue", ObjectTypeIdOf<Material>(), BlueId) &&
                Create("/Game/Rig", ObjectTypeIdOf<SkeletalMesh>(), RigId);
        if (!ready) {
            return;
        }

        auto made = UniquePtr<AssetEditing>::TryMake(allocator, allocator,
                                                     assets.session.Packages(), documents);
        auto madeShaper = SharedPtr<MeshDetailsTestShaper>::TryMake(allocator, allocator);
        ready = made.IsOk() && made.Value()->Start().IsOk() && madeShaper.IsOk();
        if (!ready) {
            return;
        }

        editing = Move(made.Value());
        shaper = madeShaper.Value();
        box = RepresentativeOf(assets.session.Packages(), BoxId);
        rig = RepresentativeOf(assets.session.Packages(), RigId);
        red = RepresentativeOf(assets.session.Packages(), RedId);
        blue = RepresentativeOf(assets.session.Packages(), BlueId);
        auto boxDocument = editing->OpenDocument(FixedId(BoxId));
        auto rigDocument = editing->OpenDocument(FixedId(RigId));
        ready = boxDocument.IsOk() && rigDocument.IsOk() && !box.IsNull() && !rig.IsNull() &&
                !red.IsNull() && !blue.IsNull();
        if (ready) {
            boxDoc = boxDocument.Value();
            rigDoc = rigDocument.Value();
        }
    }

    ~Scene() noexcept {
        editing.Reset();
    }

    Name Intern(StringView text) noexcept {
        if (text.IsEmpty()) {
            return Name{};
        }

        auto interned = env.names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    }

    bool Create(StringView text, TypeId type, uint64 id) noexcept {
        auto path = ParseLogicalPath(allocator, text);
        auto scope = assets.session.BeginWrite();
        return path && scope && assets.session.Packages().Create(path.Value(), type, FixedId(id)) &&
               assets.session.Packages().Save(FixedId(id), scope.Value().Lock(),
                                              EditorSaveOptions{});
    }

    // Box 패키지를 원본 Registry에 짓고 프로젝트 Content에 쓴다: 슬롯 넷(이름/가져온 이름 —
    // Red/Red, Green/Green, None/None, Extra/M_Red), 원본 LOD 하나(삼각형 묶음 둘 — Red·Green),
    // 섹션 1 항목(materialIndex 3). 사용: 슬롯 0(이름)·3(항목), 슬롯 1·2는 쓰지 않는다.
    bool WriteBox() noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(BoxId), PackageKind::Editor);
        if (!package) {
            return false;
        }

        const ObjectHandle packageHandle = package.Value().Handle();
        auto created =
            registry.NewObject<StaticMesh>(access, ObjectTypeIdOf<StaticMesh>(), packageHandle, "");
        if (!created) {
            return false;
        }

        const ObjectHandle mesh = created.Value().Handle();
        MeshSource source(allocator);
        const Vec3 points[] = {Vec3(0, 0, 0), Vec3(100, 0, 0), Vec3(0, 100, 0)};
        const uint32 triangle[] = {0, 1, 2};
        const PolygonSpec polygons[] = {{Span<const uint32>(triangle, 3), 0},
                                        {Span<const uint32>(triangle, 3), 1}};
        const StringView groupNames[] = {"Red", "Green"};
        if (!BuildPolygonMesh(source, points, polygons, 2, false) ||
            !SlotNames(source, groupNames)) {
            return false;
        }

        {
            auto borrowed = registry.ResolveForWrite<StaticMesh>(access, mesh);
            if (!borrowed) {
                return false;
            }

            auto value = borrowed.Value().Get();
            if (!value) {
                return false;
            }

            StaticMesh& target = *value.Value();
            const StringView slotNames[] = {"Red", "Green", "", "Extra"};
            const StringView importedNames[] = {"Red", "Green", "", "M_Red"};
            for (usize index = 0; index < 4; ++index) {
                if (!registry.AddElement(access, mesh, target.materialSlots)) {
                    return false;
                }

                target.materialSlots[index].slotName = Intern(slotNames[index]);
                target.materialSlots[index].importedSlotName = Intern(importedNames[index]);
            }

            StaticMeshSourceLod lod(allocator);
            lod.hasSource = true;
            // baked 자리에는 묶음 이름만 다른 원본을 둔다(hasBakedSource 거짓 — 이름만 바뀐 원본
            // 시험이 source로 옮긴다).
            MeshSource renamed(allocator);
            const StringView otherNames[] = {"Red", "M_Red"};
            if (!BuildPolygonMesh(renamed, points, polygons, 2, false) ||
                !SlotNames(renamed, otherNames) || !source.Store(bulk, env.names, lod.source) ||
                !renamed.Store(bulk, env.names, lod.bakedSource) ||
                !target.sourceLods.TryPushBack(Move(lod))) {
                return false;
            }

            MeshSectionInfoEntry entry;
            entry.lod = 0;
            entry.section = 1;
            entry.info.materialIndex = 3;
            if (!target.sectionInfo.TryPushBack(entry)) {
                return false;
            }
        }

        PackageWriteOptions options = asset_test::EditorOptions();
        options.bulkSource = &bulk;
        Array<uint8> bytes = asset_test::Write(allocator, registry, packageHandle, options);
        return !bytes.IsEmpty() && asset_database_test::WriteContentFile(
                                       allocator, assets.project, "Box.rasset", bytes.View());
    }

    ObjectRegistry& Registry() noexcept {
        return boxDoc->History().Registry();
    }

    const ObjectAccessContext& Access() noexcept {
        return boxDoc->History().Access();
    }

    // Box 값을 fn(값)으로 읽는다(읽기 Borrow 동안).
    template <class Fn>
    bool ReadBox(Fn&& fn) noexcept {
        auto borrowed = Registry().Resolve<StaticMesh>(Access(), box);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // Box의 fields를 fn(값)으로 한 번 고친다(다른 쪽 편집 — 명령 하나, 실행 취소 하나).
    template <class Fn>
    bool EditBox(Span<const StringView> names, Fn&& fn) noexcept {
        Guid ids[3] = {};
        for (usize index = 0; index < names.Size(); ++index) {
            for (const FieldSchema& field : GeneratedType<StaticMesh>::Schema().fields) {
                if (StringView(field.name.Data(), field.name.Size()) == names[index]) {
                    ids[index] = field.id;
                }
            }
        }

        const auto body = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&](ObjectHandle object, uint32) noexcept -> Result<bool> {
                auto borrowed = Registry().ResolveForWrite<StaticMesh>(Access(), object);
                if (!borrowed) {
                    return Result<bool>::Failure(borrowed.Error());
                }

                auto value = borrowed.Value().Get();
                if (!value) {
                    return Result<bool>::Failure(value.Error());
                }

                fn(*value.Value());
                return Result<bool>::Success(true);
            });
        return commands
            .EditFields(Header(boxDoc), Span<const ObjectHandle>(&box, 1),
                        Span<const Guid>(ids, names.Size()), body, "Outside edit")
            .IsSuccess();
    }

    uint32 RigSlots() noexcept {
        auto borrowed = Registry().Resolve<SkeletalMesh>(Access(), rig);
        if (!borrowed) {
            return NumericLimits<uint32>::Max();
        }

        auto value = borrowed.Value().Get();
        return value ? static_cast<uint32>(value.Value()->materialSlots.Size())
                     : NumericLimits<uint32>::Max();
    }

    CommandHeader Header(AssetDocument* document) noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document->Id();
        return header;
    }

    AssetEnv env;
    Allocator& allocator;
    SessionScene assets;
    EditDocuments documents;
    EditCommands commands;
    MemoryBulkSource bulk;
    UniquePtr<AssetEditing> editing;
    SharedPtr<ui::TextShaper> shaper;
    AssetDocument* boxDoc = nullptr;
    AssetDocument* rigDoc = nullptr;
    ObjectHandle box;
    ObjectHandle rig;
    ObjectHandle red;
    ObjectHandle blue;
    uint64 requests = 0;
    bool ready = false;
};

// 메시 문서 하나의 Details다(창 자리 — 배치 상태·인스턴스 배치·보기). 소멸: 보기 → 배치.
struct Details {
    Details(Scene& scene, MeshEditorKind kind, AssetDocument* document, ObjectHandle mesh) noexcept
        : editors(scene.allocator) {
        auto state = SharedPtr<MeshDetailsLayout>::TryMake(scene.allocator, scene.allocator);
        if (!state) {
            return;
        }

        layout = state.Value();
        ready =
            layout
                ->Start(
                    {.kind = kind, .document = document, .commands = &scene.commands, .mesh = mesh})
                .IsOk() &&
            editor::RegisterDefaultValueEditors(editors).IsOk();
        if (!ready) {
            return;
        }

        layout->SetConfirmDeleteHook(
            MeshDetailsLayout::ConfirmHook::CreateRaw(this, &Details::Ask));
        instances[0] = {.type = kind == MeshEditorKind::Skeletal ? ObjectTypeIdOf<SkeletalMesh>()
                                                                 : ObjectTypeIdOf<StaticMesh>(),
                        .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                            layout.Get(), &MeshDetailsLayout::Customize)};
        auto made = SharedPtr<InspectorView>::TryMake(
            scene.allocator, scene.allocator, scene.shaper,
            ui::Platform{.readClipboardText = &ReadTestClipboard,
                         .writeClipboardText = &WriteTestClipboard});
        if (!made) {
            ready = false;
            return;
        }

        view = made.Value();
        view->SetAssetContext({.assets = &scene.assets.session});
        targets[0] = mesh;
        args = {.document = document, .commands = &scene.commands, .objects = targets};
        ready = view->Initialize({.editors = &editors, .instanceLayouts = instances}).IsOk() &&
                view->SetTargets(args).IsOk();
    }

    ~Details() noexcept {
        view.Reset();
        if (layout) {
            layout->Release();
        }
    }

    void Ask(MeshDetailsLayout::ConfirmReply&& reply) noexcept {
        ++asks;
        if (defer) {
            pending = Move(reply);
            return;
        }

        reply.Execute(accept);
    }

    ui::PropertyGridSource& Source() noexcept {
        return view->Grid()->Source();
    }

    // index번 범주 이름이다.
    StringView RootName(uint32 index) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(Source().RootKey(index), item)) {
            return {};
        }

        return item.displayName.text.SourcePattern();
    }

    // name 범주의 차례다(없으면 IndexNone).
    usize RootIndex(StringView name) noexcept {
        for (uint32 index = 0; index < Source().RootCount(); ++index) {
            if (RootName(index) == name) {
                return index;
            }
        }

        return IndexNone;
    }

    uint64 CategoryKey() noexcept {
        for (uint32 index = 0; index < Source().RootCount(); ++index) {
            if (RootName(index) == CategoryName) {
                return Source().RootKey(index);
            }
        }

        return 0;
    }

    uint32 CategoryRows() noexcept {
        const uint64 category = CategoryKey();
        return category == 0 ? 0 : Source().ChildCount(category);
    }

    // Material Slots 범주의 tag 행 key다(없으면 0).
    uint64 RowKey(StringView tag) noexcept {
        const uint64 category = CategoryKey();
        if (category == 0) {
            return 0;
        }

        for (uint32 index = 0; index < Source().ChildCount(category); ++index) {
            const uint64 key = Source().ChildKey(category, index);
            ui::PropertyGridItem item;
            if (Source().Describe(key, item) && item.persistId.ByteCount() > tag.ByteCount() &&
                EndsWith(item.persistId, tag) &&
                item.persistId.Data()[item.persistId.ByteCount() - tag.ByteCount() - 1] == '/') {
                return key;
            }
        }

        return 0;
    }

    // tag 행의 값 칸을 새로 만든다(격자가 행을 묶을 때와 같다 — 배치가 이 요소를 살아 있는 요소로
    // 기억한다).
    SharedPtr<ui::Element> MakeValue(Allocator& allocator, StringView tag) noexcept {
        ui::PropertyGridItem item;
        const uint64 key = RowKey(tag);
        if (key == 0 || !Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    bool HeaderShows(Allocator& allocator, StringView expected) noexcept {
        SharedPtr<ui::Element> value = MakeValue(allocator, "MaterialSlots");
        auto* label = value ? ui::ElementCast<ui::TextLabel>(value->ChildAt(0)) : nullptr;
        return label != nullptr && ShowsAs(label->BoundText(), expected);
    }

    SharedPtr<MeshDetailsLayout> layout;
    InspectorValueEditors editors;
    InspectorInstanceLayout instances[1];
    ObjectHandle targets[1];
    editor::InspectorTargets args{};
    SharedPtr<InspectorView> view;
    uint32 asks = 0;
    bool accept = true;
    // 참이면 답하지 않고 pending에 둔다.
    bool defer = false;
    MeshDetailsLayout::ConfirmReply pending{};
    bool ready = false;
};

// 슬롯 행 값 칸의 슬롯 줄 자식이다(이름 칸·지우기 단추).
ui::Element* SlotLinePart(const SharedPtr<ui::Element>& value, usize child) noexcept {
    ui::Element* content = value ? value->ChildAt(EntryContentChild) : nullptr;
    ui::Element* line = content != nullptr ? content->ChildAt(SlotLineChild) : nullptr;
    return line != nullptr ? line->ChildAt(child) : nullptr;
}

ui::EditableTextBox* NameBoxOf(const SharedPtr<ui::Element>& value) noexcept {
    return ui::ElementCast<ui::EditableTextBox>(SlotLinePart(value, NameBoxChild));
}

ui::Button* RemoveOf(const SharedPtr<ui::Element>& value) noexcept {
    return ui::ElementCast<ui::Button>(SlotLinePart(value, RemoveChild));
}

constexpr uint32 FocusUser = 0;

// 모달 창을 여는 가짜 서비스다(내용만 쥐고 열림·닫힘을 센다).
class CountingModals final : public ui::ModalWindowService {
public:
    // dialogApp은 대화상자 창의 Application이다(실제 호스트처럼 내용을 바로 붙인다 — 대화상자가
    // 거기서 서비스를 찾아 닫는다).
    explicit CountingModals(ui::Application& dialogApp) noexcept : dialogApp_(dialogApp) {
    }

    Result<ui::ModalWindowId> OpenModal(ui::ModalWindowRequest&& request,
                                        const SharedPtr<ui::Element>& content) noexcept override {
        onCloseRequested = Move(request.onCloseRequested);
        dialogApp_.SetRoot(content);
        open = ++opens;
        return Result<ui::ModalWindowId>::Success(open);
    }

    Result<void> CloseModal(ui::ModalWindowId id) noexcept override {
        if (id == 0 || id != open) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 내용은 나중에 뗀다(실제 호스트는 다음 프레임 — 닫는 콜백 중에 루트를 바꾸지 않는다).
        ++closes;
        open = 0;
        return Result<void>::Success();
    }

    // 창 X를 누른 것과 같다.
    void PressClose() noexcept {
        Delegate<void()> callback = Move(onCloseRequested);
        callback.ExecuteIfBound();
    }

    Delegate<void()> onCloseRequested{};
    uint32 opens = 0;
    uint32 closes = 0;
    ui::ModalWindowId open = 0;

private:
    ui::Application& dialogApp_;
};

// 초기화한 설정 문맥 하나다(덧씌움 CVar). 소멸 순서: 문맥 → Registry → pool → 형식.
struct SettingScene {
    SettingScene() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, MeshDetailsSettingContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
    }

    ~SettingScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

} // namespace

// 정적 메시: Material Slots 범주가 맨 앞이고 머리 행 + 슬롯 행 넷뿐이다(materialSlots 필드 행은
// 숨김). 머리 글은 "4 Material Slots", 목록 복사가 켜져 있다. 사용 표: 슬롯 0(이름)·3(항목)은 쓰고
// 지우기 단추가 꺼진다. 원본은 한 번 열었다.
TEST(MeshDetails_StaticCategoryAndRows) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    CHECK(details.RootName(0) == CategoryName);
    // 8.4절 2: Default 범주는 Material Slots 뒤, Navigation(Uncommon)은 그것들보다 뒤다.
    const StringView defaults[] = {"LOD Settings", "General Settings", "Collision",
                                   "Import Settings"};
    const usize navigation = details.RootIndex("Navigation");
    uint32 present = 0;
    for (const StringView name : defaults) {
        const usize at = details.RootIndex(name);
        if (at != IndexNone) {
            ++present;
            CHECK(at > 0);
            CHECK(navigation == IndexNone || at < navigation);
        }
    }

    CHECK(present >= 2u);
    CHECK(details.CategoryRows() == 5u);
    CHECK(details.RowKey("NoMaterials") == 0u);
    CHECK(details.HeaderShows(scene.allocator, "4 Material Slots"));
    CHECK(details.Source().CanCopy(details.RowKey("MaterialSlots")));
    CHECK(details.layout->SlotCount() == 4u);
    CHECK(details.layout->IsSlotUsed(0));
    CHECK(!details.layout->IsSlotUsed(1));
    CHECK(!details.layout->IsSlotUsed(2));
    CHECK(details.layout->IsSlotUsed(3));
    CHECK(!details.layout->IsOverlayShown(0));
    CHECK(details.layout->SourceLoads() == 1u);

    SharedPtr<ui::Element> used = details.MakeValue(scene.allocator, "Element0");
    SharedPtr<ui::Element> free = details.MakeValue(scene.allocator, "Element1");
    REQUIRE(RemoveOf(used) != nullptr);
    REQUIRE(RemoveOf(free) != nullptr);
    CHECK(!RemoveOf(used)->IsEnabled());
    CHECK(RemoveOf(free)->IsEnabled());
    REQUIRE(NameBoxOf(used) != nullptr);
    CHECK(NameBoxOf(used)->Editor().GetText() == StringView("Red"));
    // None 이름은 빈 칸이다.
    SharedPtr<ui::Element> unnamed = details.MakeValue(scene.allocator, "Element2");
    REQUIRE(NameBoxOf(unnamed) != nullptr);
    CHECK(NameBoxOf(unnamed)->Editor().GetText().IsEmpty());
}

// 스킨 메시(슬롯 없음): Material Slots 맨 앞, "0 Material Slots"·No Materials 행·목록 복사 꺼짐.
// 더하기는 Persona 제목으로 기록하고 다시 지은 머리 글은 단수·복수형이다. 실행 취소·다시 실행이
// 슬롯 수를 되돌린다. 지우기는 경고를 한 번 묻고 Persona 제목이다.
TEST(MeshDetails_SkeletalHeaderAddDelete) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Skeletal, scene.rigDoc, scene.rig);
    REQUIRE(details.ready);
    CHECK(details.RootName(0) == CategoryName);
    // 8.4절 1: 있는 범주는 UE SortCategories 순서로 맨 앞에 이어진다.
    const StringView order[] = {
        "Material Slots", "LODCustomMode",   "LOD0",           "LOD Settings",
        "Clothing",       "Animation",       "Mesh",           "Mirroring",
        "Skin Weights",   "Nanite Settings", "Import Settings"};
    usize next = 0;
    for (const StringView name : order) {
        const usize at = details.RootIndex(name);
        if (at != IndexNone) {
            CHECK(at == next);
            ++next;
        }
    }

    CHECK(next >= 3u);
    CHECK(details.HeaderShows(scene.allocator, "0 Material Slots"));
    CHECK(details.RowKey("NoMaterials") != 0u);
    CHECK(!details.Source().CanCopy(details.RowKey("MaterialSlots")));

    editor::TransactionHistory& history = scene.rigDoc->History();
    const usize before = history.UndoCount();
    details.layout->AddSlot();
    CHECK(scene.RigSlots() == 1u);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Persona editor: Add material slot"));
    CHECK(details.layout->SlotCount() == 1u);
    CHECK(details.RowKey("NoMaterials") == 0u);
    CHECK(details.RowKey("Element0") != 0u);
    CHECK(details.HeaderShows(scene.allocator, "1 Material Slot"));
    details.layout->AddSlot();
    CHECK(details.HeaderShows(scene.allocator, "2 Material Slots"));
    CHECK(details.Source().CanCopy(details.RowKey("MaterialSlots")));

    REQUIRE(scene.commands.Undo(scene.Header(scene.rigDoc)).IsSuccess());
    CHECK(scene.RigSlots() == 1u);
    CHECK(details.layout->SlotCount() == 1u);
    CHECK(details.RowKey("Element1") == 0u);
    REQUIRE(scene.commands.Redo(scene.Header(scene.rigDoc)).IsSuccess());
    CHECK(scene.RigSlots() == 2u);
    CHECK(details.RowKey("Element1") != 0u);

    details.layout->DeleteSlot(1);
    CHECK(details.asks == 1u);
    CHECK(scene.RigSlots() == 1u);
    CHECK(history.NextUndoTitle() == StringView("Persona editor: Delete material slot"));
}

// 이름 바꾸기: 기록하고, 다시 짓지 않고 살아 있는 이름 칸을 맞춘다. 같은 이름은 기록이 없다. 빈
// 글은 None이다. 이름 바꾸기는 원본을 다시 열지 않는다.
TEST(MeshDetails_RenameSyncsNameBox) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element0");
    ui::EditableTextBox* nameBox = NameBoxOf(value);
    REQUIRE(nameBox != nullptr);
    const uint64 rowKey = details.RowKey("Element0");

    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();
    details.layout->RenameSlot(0, "Body");
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Material slot name change"));
    const Name body = scene.Intern("Body");
    CHECK(scene.ReadBox(
        [&](const StaticMesh& mesh) noexcept { return mesh.materialSlots[0].slotName == body; }));
    // 모양이 그대로라 다시 짓지 않았다(같은 행 key) — 살아 있는 칸이 새 이름이다.
    CHECK(details.RowKey("Element0") == rowKey);
    CHECK(nameBox->Editor().GetText() == StringView("Body"));

    details.layout->RenameSlot(0, "Body");
    CHECK(history.UndoCount() == before + 1);
    details.layout->RenameSlot(0, "");
    CHECK(history.UndoCount() == before + 2);
    CHECK(scene.ReadBox(
        [](const StaticMesh& mesh) noexcept { return mesh.materialSlots[0].slotName.IsNone(); }));
    CHECK(nameBox->Editor().GetText().IsEmpty());
    CHECK(details.layout->SourceLoads() == 1u);
}

// 머티리얼 바꾸기: None 이름은 에셋 이름으로 채우고, 빈 가져온 이름은 다른 슬롯과 겹치지 않는
// 이름(M_Red가 있으면 M_Red_1)이다. 이름이 있으면 그대로다. 같은 머티리얼은 기록이 없다. 되돌리기
// 화살표는 null을 쓰고 이미 null이면 기록이 없다.
TEST(MeshDetails_MaterialFillsNames) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();

    details.layout->SetSlotMaterial(2, scene.red);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("StaticMesh: Material changed"));
    const Name red = scene.Intern("M_Red");
    const Name redOne = scene.Intern("M_Red_1");
    CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
        const MeshMaterialSlot& slot = mesh.materialSlots[2];
        return slot.material.Handle() == scene.red && slot.slotName == red &&
               slot.importedSlotName == redOne;
    }));

    details.layout->SetSlotMaterial(1, scene.blue);
    const Name green = scene.Intern("Green");
    CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
        const MeshMaterialSlot& slot = mesh.materialSlots[1];
        return slot.material.Handle() == scene.blue && slot.slotName == green &&
               slot.importedSlotName == green;
    }));
    CHECK(history.UndoCount() == before + 2);
    details.layout->SetSlotMaterial(1, scene.blue);
    CHECK(history.UndoCount() == before + 2);

    details.layout->ResetSlot(1);
    CHECK(history.UndoCount() == before + 3);
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.materialSlots[1].material.Handle().IsNull();
    }));
    details.layout->ResetSlot(1);
    CHECK(history.UndoCount() == before + 3);
    // 격자 되돌리기 화살표도 같은 동작이다.
    details.Source().OnResetToDefault(details.RowKey("Element2"));
    CHECK(history.UndoCount() == before + 4);
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.materialSlots[2].material.Handle().IsNull();
    }));
}

// 지우기: 쓰는 슬롯은 거부한다. 경고는 창에서 처음 한 번 묻고(거절이면 쓰지 않고 다시 묻는다),
// 지운 뒤 뒤 슬롯을 가리키는 명시 번호를 하나 줄인다. 실행 취소가 슬롯과 번호를 되돌린다.
TEST(MeshDetails_DeleteShiftsIndices) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();
    const auto slotsAndIndex = [&scene](usize slots, int32 index) noexcept {
        return scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            return mesh.materialSlots.Size() == slots && mesh.sectionInfo.Size() == 1 &&
                   mesh.sectionInfo[0].info.materialIndex == index;
        });
    };

    details.layout->DeleteSlot(0);
    CHECK(details.asks == 0u);
    CHECK(slotsAndIndex(4, 3));

    details.accept = false;
    details.layout->DeleteSlot(1);
    CHECK(details.asks == 1u);
    CHECK(slotsAndIndex(4, 3));
    CHECK(history.UndoCount() == before);

    details.accept = true;
    details.layout->DeleteSlot(1);
    CHECK(details.asks == 2u);
    CHECK(slotsAndIndex(3, 2));
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Deleted material slot"));
    CHECK(details.layout->SlotCount() == 3u);
    CHECK(details.layout->IsSlotUsed(0));
    CHECK(!details.layout->IsSlotUsed(1));
    CHECK(details.layout->IsSlotUsed(2));
    CHECK(details.CategoryRows() == 4u);

    // 경고는 다시 묻지 않는다.
    details.layout->DeleteSlot(1);
    CHECK(details.asks == 2u);
    CHECK(slotsAndIndex(2, 1));
    CHECK(details.layout->IsSlotUsed(1));

    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(slotsAndIndex(4, 3));
    CHECK(details.layout->SlotCount() == 4u);
    CHECK(details.CategoryRows() == 5u);
    CHECK(details.layout->SourceLoads() == 1u);
}

// 복사·붙여넣기: 행 복사는 슬롯 하나, 목록 복사는 배열(JSON — 이름·머티리얼 참조 글)이다.
// 붙여넣기는 머티리얼·덧씌움만 쓰고 슬롯 수는 그대로다. 같은 값이면 기록이 없고, JSON이 아니면 쓰지
// 않는다.
TEST(MeshDetails_CopyPasteSlots) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    details.layout->SetSlotMaterial(0, scene.red);
    const usize before = history.UndoCount();

    details.Source().OnCopy(details.RowKey("Element0"));
    const StringView copied = TestClipboard().View();
    CHECK(copied.Contains("\"slotName\"", StringComparison::CaseSensitive));
    CHECK(copied.Contains("\"importedSlotName\"", StringComparison::CaseSensitive));
    CHECK(copied.Contains("M_Red", StringComparison::CaseSensitive));
    CHECK(copied.Contains("\"overlayMaterial\": null", StringComparison::CaseSensitive));
    CHECK(!copied.Contains("uvDensity", StringComparison::CaseSensitive));

    details.Source().OnPaste(details.RowKey("Element1"));
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Pasted material item"));
    CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
        return mesh.materialSlots.Size() == 4 &&
               mesh.materialSlots[1].material.Handle() == scene.red;
    }));

    details.Source().OnCopy(details.RowKey("MaterialSlots"));
    details.layout->SetSlotMaterial(0, scene.blue);
    CHECK(history.UndoCount() == before + 2);
    details.Source().OnPaste(details.RowKey("MaterialSlots"));
    CHECK(history.UndoCount() == before + 3);
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Pasted material list"));
    CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
        return mesh.materialSlots.Size() == 4 &&
               mesh.materialSlots[0].material.Handle() == scene.red;
    }));
    details.layout->PasteList();
    CHECK(history.UndoCount() == before + 3);

    REQUIRE(WriteTestClipboard("not json"));
    details.layout->PasteSlot(2);
    details.layout->PasteList();
    CHECK(history.UndoCount() == before + 3);
}

// 덧씌움 줄: 값이 있으면 보이고(모양이 바뀌어 다시 짓는다), 실행 취소면 숨는다. CVar가 켜져 있으면
// 모든 슬롯에 보이고, 끄면 다음 revision에서 다시 숨는다.
TEST(MeshDetails_OverlayLine) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    CHECK(!details.layout->IsOverlayShown(1));

    details.layout->SetSlotOverlay(1, scene.blue);
    CHECK(history.NextUndoTitle() ==
          StringView("Staticmesh editor: Set Overlay Material For Material Slot"));
    CHECK(details.layout->IsOverlayShown(1));
    CHECK(!details.layout->IsOverlayShown(0));
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(!details.layout->IsOverlayShown(1));

    SettingScene settings;
    REQUIRE(editor::RegisterMeshEditorCVars(*settings.config));
    // Sync가 이 스레드를 문맥의 최신 값에 묶는다(ConfigContext 소유 스레드).
    REQUIRE(settings.config->AddAssignment(config::ConfigLayer::Console, "test", StaticOverlayVar,
                                           "true"));
    REQUIRE(settings.config->Sync());
    REQUIRE(details.view->SetTargets(details.args));
    CHECK(details.layout->IsOverlayShown(0));
    CHECK(details.layout->IsOverlayShown(3));

    REQUIRE(settings.config->AddAssignment(config::ConfigLayer::Console, "test", StaticOverlayVar,
                                           "false"));
    REQUIRE(settings.config->Sync());
    CHECK(details.layout->IsOverlayShown(0));
    details.layout->RenameSlot(0, "Body");
    CHECK(!details.layout->IsOverlayShown(0));
    CHECK(!details.layout->IsOverlayShown(3));
}

// 스킨 메시 되돌리기: 머티리얼을 null로 쓰고(Persona 제목), 이미 null이면 기록이 없다.
TEST(MeshDetails_SkeletalResetMaterial) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Skeletal, scene.rigDoc, scene.rig);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.rigDoc->History();
    const auto materialIs = [&](ObjectHandle expected) noexcept {
        auto borrowed = scene.Registry().Resolve<SkeletalMesh>(scene.Access(), scene.rig);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && value.Value()->materialSlots.Size() == 1 &&
               value.Value()->materialSlots[0].material.Handle() == expected;
    };
    details.layout->AddSlot();
    details.layout->SetSlotMaterial(0, scene.red);
    CHECK(materialIs(scene.red));
    CHECK(history.NextUndoTitle() == StringView("Persona editor: material changed"));
    const usize before = history.UndoCount();
    details.Source().OnResetToDefault(details.RowKey("Element0"));
    CHECK(materialIs(ObjectHandle{}));
    CHECK(history.UndoCount() == before + 1);
    details.Source().OnResetToDefault(details.RowKey("Element0"));
    CHECK(history.UndoCount() == before + 1);
}

// 묶음 이름만 바뀐 원본(위상은 같은 내용)도 다시 연다: 이름 대응 섹션이 쓰는 슬롯이 1(Green)에서
// 3(M_Red)으로 옮겨 가고, 실행 취소가 돌려놓는다.
TEST(MeshDetails_NamesOnlySourceChange) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    const StringView table[] = {"sectionInfo"};
    REQUIRE(scene.EditBox(
        table, [](StaticMesh& mesh) noexcept { mesh.sectionInfo[0].info.materialIndex = -1; }));
    CHECK(details.layout->IsSlotUsed(1));
    CHECK(!details.layout->IsSlotUsed(3));
    CHECK(details.layout->SourceLoads() == 1u);
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        const StaticMeshSourceLod& lod = mesh.sourceLods[0];
        return lod.source.topology.SameContent(lod.bakedSource.topology);
    }));

    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBox(lods, [](StaticMesh& mesh) noexcept {
        StaticMeshSourceLod& lod = mesh.sourceLods[0];
        MeshSourceData held = Move(lod.source);
        lod.source = Move(lod.bakedSource);
        lod.bakedSource = Move(held);
    }));
    CHECK(details.layout->SourceLoads() == 2u);
    CHECK(!details.layout->IsSlotUsed(1));
    CHECK(details.layout->IsSlotUsed(3));
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(details.layout->IsSlotUsed(1));
    CHECK(!details.layout->IsSlotUsed(3));
}

// 원본을 읽지 못하는 LOD가 있어도 슬롯 행은 그대로다. 쓰는 슬롯을 모르므로 지우기만 꺼지고, 원본이
// 돌아오면 다시 켜진다.
TEST(MeshDetails_UnreadableSourceKeepsRows) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    CHECK(details.layout->CanDeleteSlot(1));
    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBox(lods, [](StaticMesh& mesh) noexcept {
        BulkDataRef& topology = mesh.sourceLods[0].source.topology;
        topology.bulkId = 7700;
        ++topology.rawBytes;
    }));
    CHECK(details.layout->SlotCount() == 4u);
    CHECK(details.CategoryRows() == 5u);
    CHECK(!details.layout->CanDeleteSlot(1));
    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element1");
    REQUIRE(RemoveOf(value) != nullptr);
    CHECK(!RemoveOf(value)->IsEnabled());
    details.layout->DeleteSlot(1);
    CHECK(details.asks == 0u);
    CHECK(scene.ReadBox(
        [](const StaticMesh& mesh) noexcept { return mesh.materialSlots.Size() == 4; }));

    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(details.layout->CanDeleteSlot(1));
    CHECK(!details.layout->CanDeleteSlot(0));
}

// 이름이 맞지 않아 묶음 번호로 고른 섹션(1)과 이름으로 맞은 섹션(0)이 있는 메시에서 앞 슬롯을
// 지운다: 번호 대체 섹션에는 줄인 번호를 써 넣고, 이름 섹션은 이름으로 다시 맞는다.
TEST(MeshDetails_DeleteKeepsNameAndGroupSections) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    const Name red = scene.Intern("Red");
    const Name other = scene.Intern("Other");
    const Name second = scene.Intern("Second");
    const StringView fields[] = {"materialSlots", "sectionInfo"};
    REQUIRE(scene.EditBox(fields, [&](StaticMesh& mesh) noexcept {
        mesh.materialSlots[0].importedSlotName = other;
        mesh.materialSlots[1].importedSlotName = second;
        mesh.materialSlots[3].importedSlotName = red;
        mesh.sectionInfo[0].info.materialIndex = -1;
    }));
    CHECK(details.layout->CanDeleteSlot(0));
    CHECK(details.layout->IsSlotUsed(1));
    CHECK(details.layout->IsSlotUsed(3));

    details.layout->DeleteSlot(0);
    CHECK(details.layout->SlotCount() == 3u);
    CHECK(details.layout->IsSlotUsed(0));
    CHECK(!details.layout->IsSlotUsed(1));
    CHECK(details.layout->IsSlotUsed(2));
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.sectionInfo.Size() == 1 && mesh.sectionInfo[0].section == 1 &&
               mesh.sectionInfo[0].info.materialIndex == 0;
    }));
}

// 초점이 있는 이름 칸: 편집하지 않았으면 실행 취소를 따라가 초점을 잃어도 기록이 없고(다시 실행이
// 남는다), 편집 중이면 그대로 두었다가 초점을 잃을 때 확정한다.
TEST(MeshDetails_FocusedNameBox) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element0");
    ui::EditableTextBox* box = NameBoxOf(value);
    REQUIRE(box != nullptr);
    ui::EditableText& name = box->Editor();
    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();

    name.OnFocusReceived(FocusUser);
    REQUIRE(name.SetText("Body"));
    details.layout->RenameSlot(0, "Body");
    CHECK(history.UndoCount() == before + 1);
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(name.IsFocused());
    CHECK(name.GetText() == StringView("Red"));
    name.OnFocusLost(FocusUser);
    CHECK(history.UndoCount() == before);
    CHECK(history.RedoCount() == 1u);

    name.OnFocusReceived(FocusUser);
    REQUIRE(name.SetText("Local"));
    details.layout->RenameSlot(0, "Outside");
    CHECK(name.GetText() == StringView("Local"));
    name.OnFocusLost(FocusUser);
    const Name local = scene.Intern("Local");
    CHECK(scene.ReadBox(
        [&](const StaticMesh& mesh) noexcept { return mesh.materialSlots[0].slotName == local; }));
}

// 옛 칸의 확정: 다시 지은 뒤의 옛 칸, Release 뒤, 배치 객체가 사라진 뒤에 초점을 잃은 칸은 아무것도
// 쓰지 않는다(격자는 행 요소를 다음 배치까지 쥔다).
TEST(MeshDetails_StaleNameBoxDoesNotWrite) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    const auto nameIs = [&scene](usize slot, Name expected) noexcept {
        return scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            return slot < mesh.materialSlots.Size() &&
                   mesh.materialSlots[slot].slotName == expected;
        });
    };

    SharedPtr<ui::Element> rebuilt = details.MakeValue(scene.allocator, "Element1");
    REQUIRE(NameBoxOf(rebuilt) != nullptr);
    NameBoxOf(rebuilt)->Editor().OnFocusReceived(FocusUser);
    REQUIRE(NameBoxOf(rebuilt)->Editor().SetText("Stale"));
    details.layout->DeleteSlot(1);
    CHECK(details.layout->SlotCount() == 3u);
    NameBoxOf(rebuilt)->Editor().OnFocusLost(FocusUser);
    CHECK(nameIs(1, Name{}));

    SharedPtr<ui::Element> released = details.MakeValue(scene.allocator, "Element0");
    SharedPtr<ui::Element> orphan = details.MakeValue(scene.allocator, "Element2");
    REQUIRE(NameBoxOf(released) != nullptr);
    REQUIRE(NameBoxOf(orphan) != nullptr);
    NameBoxOf(released)->Editor().OnFocusReceived(FocusUser);
    NameBoxOf(orphan)->Editor().OnFocusReceived(FocusUser);
    REQUIRE(NameBoxOf(released)->Editor().SetText("Late"));
    REQUIRE(NameBoxOf(orphan)->Editor().SetText("Late"));
    REQUIRE(details.view->SetTargets({}));
    details.layout->Release();
    NameBoxOf(released)->Editor().OnFocusLost(FocusUser);
    details.layout = nullptr;
    NameBoxOf(orphan)->Editor().OnFocusLost(FocusUser);
    CHECK(nameIs(0, scene.Intern("Red")));
    CHECK(nameIs(2, scene.Intern("Extra")));
}

// 묻는 동안 문서가 바뀌었으면 OK여도 지우지 않는다(같은 번호가 다른 슬롯일 수 있다). 배치 객체가
// 사라진 뒤의 답은 아무것도 하지 않는다.
TEST(MeshDetails_DeleteAnswerAfterChange) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    details.defer = true;
    details.layout->DeleteSlot(1);
    REQUIRE(details.asks == 1u);
    details.layout->AddSlot();
    CHECK(details.layout->SlotCount() == 5u);
    details.pending.Execute(true);
    CHECK(details.layout->SlotCount() == 5u);

    // OK로 답했으므로 다시 묻지 않는다.
    details.layout->DeleteSlot(1);
    CHECK(details.asks == 1u);
    CHECK(details.layout->SlotCount() == 4u);

    Details other(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(other.ready);
    other.defer = true;
    other.layout->DeleteSlot(1);
    REQUIRE(other.asks == 1u);
    other.view = nullptr;
    other.layout->Release();
    other.layout = nullptr;
    other.pending.Execute(true);
    CHECK(scene.ReadBox(
        [](const StaticMesh& mesh) noexcept { return mesh.materialSlots.Size() == 4; }));
}

// 지우기 경고 창(hook 없음): 한 번에 하나만 열고, 창을 닫으면 지우지 않고 다음에 다시 묻는다.
// Release가 열린 창을 닫는다.
TEST(MeshDetails_DeleteWarningWindow) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    details.layout->SetConfirmDeleteHook({});
    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element1");
    REQUIRE(value);
    ui::Application app(scene.allocator);
    ui::Application dialogApp(scene.allocator);
    auto modals = SharedPtr<CountingModals>::TryMake(scene.allocator, dialogApp);
    REQUIRE(modals);
    REQUIRE(app.SetModalWindowService(modals.Value()));
    REQUIRE(dialogApp.SetModalWindowService(modals.Value()));
    app.SetRoot(value);

    details.layout->DeleteSlot(1);
    CHECK(modals.Value()->opens == 1u);
    details.layout->DeleteSlot(1);
    CHECK(modals.Value()->opens == 1u);
    modals.Value()->PressClose();
    CHECK(modals.Value()->closes == 1u);
    CHECK(details.layout->SlotCount() == 4u);

    details.layout->DeleteSlot(1);
    CHECK(modals.Value()->opens == 2u);
    details.layout->Release();
    CHECK(modals.Value()->closes == 2u);
    CHECK(modals.Value()->open == 0u);
    CHECK(scene.ReadBox(
        [](const StaticMesh& mesh) noexcept { return mesh.materialSlots.Size() == 4; }));
    dialogApp.SetRoot({});
    app.SetRoot({});
}

} // namespace mesh_details_layout_tests_file

#endif
