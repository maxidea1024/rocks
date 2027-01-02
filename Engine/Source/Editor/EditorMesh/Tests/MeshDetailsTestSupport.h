#pragma once

#include "../../../Developer/AssetDatabase/Tests/AssetImportTestSupport.h"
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

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Config/CVarAccess.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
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
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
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
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShapeRun.h>
#include <UiFramework/Text/TextShaper.h>

// 메시 편집기 Details 시험의 공용 장면이다(Docs/Design/MeshEditor 8.10절 —
// MeshDetailsLayoutTests.cpp·MeshDetailsSectionTests.cpp·MeshDetailsLodTests.cpp).
namespace mesh_details_test {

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
using editor::MeshLodImport;
using editor_session_test::SessionScene;
using editor_set_test::RepresentativeOf;
using mesh_tools_test::BuildPolygonMesh;
using mesh_tools_test::PolygonSpec;
using mesh_tools_test::SlotNames;

constexpr uint64 BoxId = 7301;
constexpr uint64 RedId = 7302;
constexpr uint64 BlueId = 7303;
constexpr uint64 RigId = 7304;
constexpr uint64 BodyId = 7305;

constexpr StringView CategoryName = "Material Slots";
constexpr StringView StaticOverlayVar = "mesh.static.ui_show_material_slot_overlay";
// 시험 설정 문맥 ID다(고정 값).
constexpr ContextId MeshDetailsSettingContext{0x4d45534844455453, 1};
constexpr float TestGlyphAdvance = 7.0f;

// 슬롯 행 값 칸의 자식 순서다(에셋 칸: 위 줄·customContent, 아래 줄: 텍스처 단추·슬롯 줄·덧씌움
// 줄, 슬롯 줄: "Slot"·이름 칸·지우기 단추).
constexpr usize EntryContentChild = 1;
constexpr usize TexturesChild = 0;
constexpr usize SlotLineChild = 1;
constexpr usize NameBoxChild = 1;
constexpr usize RemoveChild = 2;

inline String& TestClipboard() noexcept {
    static SystemAllocator allocator;
    static String text(allocator);
    return text;
}

inline Result<void> ReadTestClipboard(String& out) noexcept {
    out.Clear();
    return out.TryAppend(TestClipboard().View());
}

inline Result<void> WriteTestClipboard(StringView text) noexcept {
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
inline bool ShowsAs(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

inline bool EndsWith(StringView text, StringView tail) noexcept {
    if (text.ByteCount() < tail.ByteCount()) {
        return false;
    }

    return text.SliceBytes(text.ByteCount() - tail.ByteCount(), tail.ByteCount()) == tail;
}

// 시험 장면이다: 에셋 세션(Box·M_Red·M_Blue·Rig·Body — 모두 열림, 임포터는 확장자 trock 하나,
// SourceArt 폴더), 편집 기반, 시험 셰이퍼.
struct Scene {
    // sessionAllocator는 에셋 세션이 쓰는 할당기다(할당 실패 시험 — null이면 장면의 것).
    explicit Scene(Allocator* sessionAllocator = nullptr) noexcept
        : allocator(env.allocator), importers(env.allocator, env.types),
          importer(import_test::TestImporterInfo()),
          assets(env, "mesh-details", "mesh-details-engine", sessionAllocator),
          documents(env.allocator), commands(env.allocator, documents), bulk(env.allocator) {
        ready = env.Ready() && RegisterMaterialTypes(env.modules).IsOk() &&
                RegisterMeshTypes(env.modules).IsOk() && assets.Prepare(env, nullptr) &&
                assets.MakeDirectory(assets.project.Root(), "/SourceArt") && WriteBox() &&
                WriteBody() && OpenSession() &&
                assets.session.Packages().Open(FixedId(BoxId)).IsOk() &&
                assets.session.Packages().Open(FixedId(BodyId)).IsOk() &&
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
        body = RepresentativeOf(assets.session.Packages(), BodyId);
        red = RepresentativeOf(assets.session.Packages(), RedId);
        blue = RepresentativeOf(assets.session.Packages(), BlueId);
        auto boxDocument = editing->OpenDocument(FixedId(BoxId));
        auto rigDocument = editing->OpenDocument(FixedId(RigId));
        auto bodyDocument = editing->OpenDocument(FixedId(BodyId));
        ready = boxDocument.IsOk() && rigDocument.IsOk() && bodyDocument.IsOk() && !box.IsNull() &&
                !rig.IsNull() && !body.IsNull() && !red.IsNull() && !blue.IsNull();
        if (ready) {
            boxDoc = boxDocument.Value();
            rigDoc = rigDocument.Value();
            bodyDoc = bodyDocument.Value();
        }
    }

    ~Scene() noexcept {
        editing.Reset();
    }

    bool OpenSession() noexcept {
        auto registered = importers.Register(importer);
        if (!registered) {
            return false;
        }

        importerToken = Move(registered.Value());
        editor::EditorAssetSessionConfig config = assets.Config(env);
        config.importers = &importers;
        return assets.session.Open(config).IsOk();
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

    // Body 스킨 메시 패키지를 같은 방법으로 쓴다: 슬롯 셋(Red·Green·Extra), 원본 LOD 셋 — LOD 0·1은
    // 같은 원본(묶음 "Red"·"Green" — 바닥에 누운 삼각형과 y = 0에 선 삼각형), LOD 1은 자기 원본을
    // 반으로 줄이는 설정(생성 LOD), LOD 2는 원본이 없다. 섹션 정보는 비어 있다. 본은 뿌리 "root"
    // 하나다.
    bool WriteBody() noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(BodyId), PackageKind::Editor);
        if (!package) {
            return false;
        }

        const ObjectHandle packageHandle = package.Value().Handle();
        auto created = registry.NewObject<SkeletalMesh>(access, ObjectTypeIdOf<SkeletalMesh>(),
                                                        packageHandle, "");
        MeshSource source(allocator);
        const Vec3 points[] = {Vec3(0, 0, 0), Vec3(100, 0, 0), Vec3(0, 100, 0), Vec3(0, 0, 100)};
        const uint32 flat[] = {0, 1, 2};
        const uint32 upright[] = {0, 1, 3};
        const PolygonSpec polygons[] = {{Span<const uint32>(flat, 3), 0},
                                        {Span<const uint32>(upright, 3), 1}};
        const StringView groupNames[] = {"Red", "Green"};
        if (!created || !BuildPolygonMesh(source, points, polygons, 2, false) ||
            !SlotNames(source, groupNames)) {
            return false;
        }

        // 정점 3만 본 1에, 나머지는 뿌리에 붙은 같은 모양이다.
        MeshSource weighted(allocator);
        if (!BuildPolygonMesh(weighted, points, polygons, 2, false) ||
            !SlotNames(weighted, groupNames)) {
            return false;
        }

        auto weights = weighted.AddAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights,
                                             MeshValueType::BoneInfluences, 1);
        for (uint32 vertex = 0; weights && vertex < 4; ++vertex) {
            const BoneInfluence influence{static_cast<uint16>(vertex == 3 ? 1 : 0),
                                          BoneWeightTotal};
            if (!weighted.SetInfluences(weights.Value(), vertex,
                                        Span<const BoneInfluence>(&influence, 1))) {
                return false;
            }
        }

        if (!weights) {
            return false;
        }

        const ObjectHandle mesh = created.Value().Handle();
        {
            auto borrowed = registry.ResolveForWrite<SkeletalMesh>(access, mesh);
            if (!borrowed) {
                return false;
            }

            auto value = borrowed.Value().Get();
            if (!value) {
                return false;
            }

            SkeletalMesh& target = *value.Value();
            BoneInfo root(allocator);
            root.name = Intern("root");
            if (!root.exportName.TryAssign("root") || !target.bones.bones.TryPushBack(Move(root)) ||
                !target.bones.referencePose.TryPushBack(Transform())) {
                return false;
            }

            const StringView slotNames[] = {"Red", "Green", "Extra"};
            for (usize index = 0; index < 3; ++index) {
                if (!registry.AddElement(access, mesh, target.materialSlots)) {
                    return false;
                }

                target.materialSlots[index].slotName = Intern(slotNames[index]);
                target.materialSlots[index].importedSlotName = Intern(slotNames[index]);
            }

            for (int32 index = 0; index < 3; ++index) {
                SkeletalMeshSourceLod lod(allocator);
                lod.hasSource = index < 2;
                lod.reduction.baseLod = index == 1 ? 1 : 0;
                // 기본 비율(0.5)은 축소다 — LOD 0은 원본을 그대로 쓴다.
                lod.reduction.percentTriangles = index == 0 ? 1.0f : 0.5f;

                // LOD 2의 baked 자리에는 가중치가 있는 원본을 둔다(hasBakedSource 거짓 — 쓰이지
                // 않는 본 시험이 켠다).
                if ((lod.hasSource && !source.Store(bulk, env.names, lod.source)) ||
                    (index == 2 && !weighted.Store(bulk, env.names, lod.bakedSource)) ||
                    !target.sourceLods.TryPushBack(Move(lod))) {
                    return false;
                }
            }
        }

        PackageWriteOptions options = asset_test::EditorOptions();
        options.bulkSource = &bulk;
        Array<uint8> bytes = asset_test::Write(allocator, registry, packageHandle, options);
        return !bytes.IsEmpty() && asset_database_test::WriteContentFile(
                                       allocator, assets.project, "Body.rasset", bytes.View());
    }

    ObjectRegistry& Registry() noexcept {
        return boxDoc->History().Registry();
    }

    const ObjectAccessContext& Access() noexcept {
        return boxDoc->History().Access();
    }

    // mesh 값을 fn(값)으로 읽는다(읽기 Borrow 동안).
    template <class T, class Fn>
    bool ReadMesh(ObjectHandle mesh, Fn&& fn) noexcept {
        auto borrowed = Registry().Resolve<T>(Access(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    template <class Fn>
    bool ReadBox(Fn&& fn) noexcept {
        return ReadMesh<StaticMesh>(box, fn);
    }

    template <class Fn>
    bool ReadBody(Fn&& fn) noexcept {
        return ReadMesh<SkeletalMesh>(body, fn);
    }

    // mesh의 fields를 fn(값)으로 한 번 고친다(다른 쪽 편집 — 명령 하나, 실행 취소 하나).
    template <class T, class Fn>
    bool EditMesh(AssetDocument* document, ObjectHandle mesh, Span<const StringView> names,
                  Fn&& fn) noexcept {
        Guid ids[3] = {};
        for (usize index = 0; index < names.Size(); ++index) {
            for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
                if (StringView(field.name.Data(), field.name.Size()) == names[index]) {
                    ids[index] = field.id;
                }
            }
        }

        const auto write = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&](ObjectHandle object, uint32) noexcept -> Result<bool> {
                auto borrowed = Registry().ResolveForWrite<T>(Access(), object);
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
            .EditFields(Header(document), Span<const ObjectHandle>(&mesh, 1),
                        Span<const Guid>(ids, names.Size()), write, "Outside edit")
            .IsSuccess();
    }

    template <class Fn>
    bool EditBox(Span<const StringView> names, Fn&& fn) noexcept {
        return EditMesh<StaticMesh>(boxDoc, box, names, fn);
    }

    template <class Fn>
    bool EditBody(Span<const StringView> names, Fn&& fn) noexcept {
        return EditMesh<SkeletalMesh>(bodyDoc, body, names, fn);
    }

    // 스킨 메시의 스켈레톤을 바꾼다. 표시 전용 필드라 편집 명령이 받지 않는다(임포트만 쓴다).
    bool SetBodySkeleton(ObjectHandle skeleton) noexcept {
        auto borrowed = Registry().ResolveForWrite<SkeletalMesh>(Access(), body);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value &&
               Registry().SetReference(Access(), body, value.Value()->skeleton, skeleton).IsOk();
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
    AssetImporterTable importers;
    import_test::TestImporter importer;
    AssetImporterRegistration importerToken;
    SessionScene assets;
    EditDocuments documents;
    EditCommands commands;
    MemoryBulkSource bulk;
    UniquePtr<AssetEditing> editing;
    SharedPtr<ui::TextShaper> shaper;
    AssetDocument* boxDoc = nullptr;
    AssetDocument* rigDoc = nullptr;
    AssetDocument* bodyDoc = nullptr;
    ObjectHandle box;
    ObjectHandle rig;
    ObjectHandle body;
    ObjectHandle red;
    ObjectHandle blue;
    uint64 requests = 0;
    bool ready = false;
};

// 메시 문서 하나의 Details다(창 자리 — 배치 상태·인스턴스 배치·보기). 소멸: 보기 → 배치.
struct Details {
    // reduction은 메시 축소기가 있는 것처럼 짓는지다(축소 묶음이 보인다). lodImport는 LOD 임포트
    // 행이 부를 곳이다(보기보다 오래 산다).
    Details(Scene& scene, MeshEditorKind kind, AssetDocument* document, ObjectHandle mesh,
            bool reduction = true, MeshLodImport* lodImport = nullptr,
            editor::AssetEditorWindow* window = nullptr,
            editor::MeshEditorExtensions* extensions = nullptr) noexcept
        : editors(scene.allocator), preview(scene.allocator) {
        auto state = SharedPtr<MeshDetailsLayout>::TryMake(scene.allocator, scene.allocator);
        if (!state) {
            return;
        }

        layout = state.Value();
        ready = layout
                    ->Start({.kind = kind,
                             .document = document,
                             .commands = &scene.commands,
                             .mesh = mesh,
                             .reductionAvailable = reduction,
                             .lodImport = lodImport,
                             .window = window,
                             .preview = &preview,
                             .extensions = extensions})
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
    // 창의 미리보기 값 자리다(배치보다 오래 산다).
    editor::MeshPreviewState preview;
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

constexpr Vec2 SectionTestView{800, 600};
// 행 상한에 하나는 들어가고 둘은 들어가지 않는 섹션 수다.
constexpr uint32 LimitedSections = 1536;
static_assert(LimitedSections < editor::InspectorMaxCustomRows &&
              LimitedSections * 2 > editor::InspectorMaxCustomRows);
constexpr float SectionTestDpi = 1.0f;
constexpr uint32 SectionTestUser = 0;

// root 아래(자기 포함)에서 match가 참인 첫 T다.
template <class T, class Match>
T* FindPart(ui::Element* root, const Match& match) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* self = ui::ElementCast<T>(root); self != nullptr && match(*self)) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* found = FindPart<T>(root->ChildAt(index), match)) {
            return found;
        }
    }

    return nullptr;
}

// 문구가 text인 글자다.
inline ui::TextLabel* FindText(ui::Element* root, StringView text) noexcept {
    return FindPart<ui::TextLabel>(root, [text](const ui::TextLabel& label) noexcept {
        return ShowsAs(label.BoundText(), text);
    });
}

// 글이 text인 체크다.
inline ui::CheckBox* FindCheck(ui::Element* root, StringView text) noexcept {
    return FindPart<ui::CheckBox>(
        root, [text](ui::CheckBox& check) noexcept { return FindText(&check, text) != nullptr; });
}

// 지금 글이 text인 콤보다.
inline ui::ComboButton* FindCombo(ui::Element* root, StringView text) noexcept {
    return FindPart<ui::ComboButton>(root, [text](ui::ComboButton& combo) noexcept {
        return FindText(&combo, text) != nullptr;
    });
}

inline ui::NumericEntryBox* FindNumber(ui::Element* root) noexcept {
    return FindPart<ui::NumericEntryBox>(root,
                                         [](const ui::NumericEntryBox&) noexcept { return true; });
}

// element 툴팁 글이 text인지다.
inline bool TipShows(ui::Element* element, StringView text) noexcept {
    if (element == nullptr || !element->HasToolTip()) {
        return false;
    }

    auto tip = element->MakeToolTip();
    return tip && FindText(tip.Value().Get(), text) != nullptr;
}

// 확인 키로 누른다(사용자 조작 — 화면 트리 없이).
inline void Press(ui::Element& element) noexcept {
    input::InputEvent event;
    event.key = input::Key::Space;
    for (const auto type : {input::InputEventType::KeyDown, input::InputEventType::KeyUp}) {
        event.type = type;
        (void)element.OnKeyEvent(
            {.user = SectionTestUser, .input = event, .action = ui::NavigationAction::Accept});
    }
}

// 숫자 칸에 text를 쳐서 초점을 잃으며 확정한다. 끌기 없는 칸(값이 섞인 칸도)은 글 칸에 친다.
inline bool TypeNumber(ui::NumericEntryBox& box, StringView text) noexcept {
    ui::SpinBox* spin = box.Spin();
    if (spin == nullptr) {
        ui::EditableText& editor = box.TextBox()->Editor();
        editor.OnFocusReceived(SectionTestUser);
        const bool typed = editor.SetText(text).IsOk();
        editor.OnFocusLost(SectionTestUser);
        return typed;
    }

    if (spin->Editor() == nullptr) {
        return false;
    }

    input::InputEvent event;
    event.type = input::InputEventType::KeyDown;
    event.key = input::Key::Enter;
    (void)spin->OnKeyEvent({.user = SectionTestUser, .input = event});
    spin->Editor()->OnFocusReceived(SectionTestUser);
    const bool typed = spin->Editor()->SetText(text).IsOk();
    spin->Editor()->OnFocusLost(SectionTestUser);
    return typed;
}

// 메시 문서 하나의 LOD 범주다. allLods면 LOD Picker의 Custom을 켜 모든 LOD를 보인다(창 없는 보기는
// 바로 다시 짓는다).
struct Sections : Details {
    Sections(Scene& scene, MeshEditorKind kind, bool allLods = true, bool reduction = true,
             MeshLodImport* lodImport = nullptr, editor::AssetEditorWindow* window = nullptr,
             editor::MeshEditorExtensions* extensions = nullptr) noexcept
        : Details(scene, kind, kind == MeshEditorKind::Skeletal ? scene.bodyDoc : scene.boxDoc,
                  kind == MeshEditorKind::Skeletal ? scene.body : scene.box, reduction, lodImport,
                  window, extensions),
          allocator(scene.allocator),
          type(kind == MeshEditorKind::Skeletal ? "SkeletalMesh" : "StaticMesh") {
        if (ready && allLods) {
            layout->SetCustomLods(true);
        }
    }

    // LOD lod 범주의 path 행 key다(없으면 0).
    uint64 KeyOf(uint32 lod, StringView path) noexcept {
        StringBuilder<> persist(allocator);
        CHECK(persist.TryAppendFormat("{}/LOD{}/{}", type, lod, path));
        // 필드 없는 사용자 정의 행은 IsValid가 거짓이라 키만 본다(없는 행이면 0).
        return view->FindField(persist.View()).Key();
    }

    uint64 GroupKey(uint32 lod) noexcept {
        return KeyOf(lod, "Sections");
    }

    uint64 SectionKey(uint32 lod, uint32 section) noexcept {
        StringBuilder<> path(allocator);
        CHECK(path.TryAppendFormat("Sections/Section{}", section));
        return KeyOf(lod, path.View());
    }

    SharedPtr<ui::Element> Value(uint32 lod, uint32 section) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(SectionKey(lod, section), item)) {
            return {};
        }

        auto made = Source().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    SharedPtr<ui::Element> NameCell(uint32 lod, uint32 section) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(SectionKey(lod, section), item)) {
            return {};
        }

        auto made = Source().MakeNameElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    // 보이는 이름이 name인 범주 key다(없으면 0).
    uint64 CategoryOf(StringView name) noexcept {
        for (uint32 index = 0; index < Source().RootCount(); ++index) {
            ui::PropertyGridItem item;
            if (Source().Describe(Source().RootKey(index), item) &&
                ShowsAs(item.displayName.text, name)) {
                return Source().RootKey(index);
            }
        }

        return 0;
    }

    // 범주 머리 내용이다(없으면 null).
    SharedPtr<ui::Element> Header(StringView category) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(CategoryOf(category), item)) {
            return {};
        }

        auto made = Source().MakeCategoryHeader(item, allocator);
        CHECK(made.IsOk());
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    // 묶음의 처음 펼침이다(격자 기본의 반대를 주어 배치가 정하는지 본다).
    bool StartsExpanded(uint32 lod, bool fallback) noexcept {
        ui::PropertyGridItem item;
        CHECK(Source().Describe(GroupKey(lod), item));
        return Source().InitialExpansion(item, false, fallback);
    }

    Allocator& allocator;
    StringView type;
};

// 값 칸을 창에 붙여 콤보 메뉴를 여는 자리다.
struct MenuBench {
    MenuBench(Allocator& allocator, const SharedPtr<ui::Element>& content) noexcept
        : app(allocator) {
        auto made = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        REQUIRE(made);
        overlay = made.Value();
        REQUIRE(overlay->TryAddChild(content));
        app.SetRoot(overlay);
        Frame();
    }

    ~MenuBench() noexcept {
        app.SetRoot({});
        app.Shutdown();
    }

    void Frame() noexcept {
        app.BeginFrame();
        REQUIRE(app.PrepareLayout(ui::Geometry::Root(SectionTestView, {}), SectionTestDpi));
    }

    // 열린 combo 메뉴에서 글이 text인 줄이다.
    ui::MenuRow* Row(ui::ComboButton& combo, StringView text) noexcept {
        return FindPart<ui::MenuRow>(combo.MenuContent(), [text](const ui::MenuRow& row) noexcept {
            return row.LabelText() == text;
        });
    }

    bool Open(ui::ComboButton& combo) noexcept {
        const bool opened = combo.Open().IsOk();
        Frame();
        return opened && combo.IsOpen();
    }

    ui::Application app;
    SharedPtr<ui::Overlay> overlay;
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

} // namespace mesh_details_test
