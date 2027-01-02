#pragma once

#include "../../../../../../Source/Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../MeshOperations/Tests/MeshOperationTestSupport.h"
#include "../Private/Tools/EditSkinWeightsTool.h"

#include <Animation/BoneHierarchy.h>
#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <MeshModelingTools/MeshModelingToolsModule.h>
#include <MeshModelingTools/MeshToolHost.h>
#include <MeshModelingTools/MeshToolRegistry.h>
#include <MeshModelingTools/MeshToolSession.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <MeshModelingTools/Tools/StandardMeshTools.h>
#include <MeshOperations/EditedBoneWeights.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// Edit Skin Weights 시험이 함께 쓰는 편집기다. 진짜 viewport의 카메라로 1cm 격자를 내려다본다.
namespace rocks::editor::edit_skin_weights_test {

using namespace rocks::mesh_operation_test;

inline constexpr uint32 GridSize = 10;
inline constexpr uint32 Middle = 5 * (GridSize + 1) + 5;
inline constexpr Vec3d MiddlePlace{5.0, 5.0, 0.0};
inline constexpr Vec3d EmptyPlace{-20.0, 5.0, 0.0};
inline constexpr uint32 Root = 0;
inline constexpr uint32 Arm = 1;
inline constexpr Vec2 ViewSize{320.0f, 240.0f};
inline constexpr double ViewHeight = 50.0;

inline bool IsClose(float left, double right, double tolerance = 1.0e-4) noexcept {
    return math::Abs(static_cast<double>(left) - right) <= tolerance;
}

inline RegistryOptions OptionsWith(NamePool& names) noexcept {
    RegistryOptions options;
    options.names = &names;
    return options;
}

// 도구를 켠 편집기를 흉내 낸다. 보이는 자리는 메시를 pose만큼 옮긴 것이다.
struct PaintHost final : MeshToolHost {
    PaintHost() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          registry(allocator, types, {0x45535754, 1}, OptionsWith(names)), mesh(allocator),
          editing(allocator, registry, registry.OwnerAccess(), {}), bones(allocator),
          selectedBones(allocator), clipboard(allocator), colors(allocator), views(allocator),
          app(allocator), tools(allocator), session(allocator, tools, *this) {
    }

    ~PaintHost() {
        app.SetRoot({});
    }

    bool Start() noexcept {
        if (!names.Initialize() || !RegisterMeshModelingToolsTypes(registration) ||
            !editing.Start() || !BuildFlatGrid(mesh, GridSize) || !Arrange() || !AddBones() ||
            !AddViewport() || !standard.Register(tools, {}) || !session.Open() ||
            !session.Start("EditSkinWeights")) {
            return false;
        }

        // 가운데와 둘레 여덟 정점에 끝까지 같은 세기로 닿는다.
        return Set("radius", 1.5f) && Set("add.falloff", 0.0f) && Set("relax.falloff", 0.0f);
    }

    // 격자를 shift만큼 옮기고, groupSplit의 왼쪽과 오른쪽을 다른 묶음으로 한다.
    bool Arrange() noexcept {
        for (const uint32 vertex : mesh.Vertices()) {
            if (mesh.SetPosition(vertex, mesh.Position(vertex) + shift) != MeshEditStatus::Ok) {
                return false;
            }
        }

        if (!mesh.Attributes().SetGroupLayerCount(1)) {
            return false;
        }

        for (const uint32 triangle : mesh.Triangles()) {
            // 칸마다 삼각형이 둘이다(BuildFlatGrid).
            const uint32 cell = (triangle / 2) % GridSize;
            if (mesh.Attributes().GroupLayer(0)->Set(triangle, cell < groupSplit ? 1 : 2) !=
                MeshEditStatus::Ok) {
                return false;
            }
        }

        return true;
    }

    // 루트 아래에 두 팔이 선다. 이름이 서로의 거울이다.
    bool AddBones() noexcept {
        constexpr StringView BoneNames[] = {"root", "arm_l", "arm_r"};
        for (uint32 index = 0; index < 3; ++index) {
            BoneInfo info(allocator);
            auto name = names.TryIntern(BoneNames[index]);
            if (!name) {
                return false;
            }

            info.name = name.Value();
            info.parentIndex = static_cast<int32>(index) - 1;
            if (!bones.bones.TryPushBack(Move(info)) ||
                !bones.referencePose.TryPushBack(Transform{})) {
                return false;
            }
        }

        return true;
    }

    bool AddViewport() noexcept {
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !root) {
            return false;
        }

        auto made = SharedPtr<EditorPreviewViewport>::TryMake(
            allocator, allocator, shaper.Value(), EditorPreviewViewportArgs{.views = &views});
        if (!made || !made.Value()->Initialize() || !root.Value()->TryAddChild(made.Value())) {
            return false;
        }

        viewport = made.Value();
        app.SetRoot(root.Value());
        app.BeginFrame();
        EditorViewportCamera camera;
        camera.perspective.location = {5.0, 5.0, ViewHeight};
        camera.perspective.rotation = Rotator<double>(-89.0, 0.0, 0.0);
        return app.UpdatePaintCache(ui::Geometry::Root(ViewSize, {}), 1).IsOk() &&
               viewport->View().Navigation().SetCamera(camera).IsOk();
    }

    TransactionHistory& History() noexcept override {
        return editing.History();
    }
    const DynamicMesh& Mesh() const noexcept override {
        return mesh;
    }
    Result<void> Commit(DynamicMesh&& edited) noexcept override {
        CHECK(preview == nullptr);
        if (commitError != ErrorCode::None) {
            const DynamicMesh dropped = Move(edited);
            return Result<void>::Failure(commitError);
        }

        mesh = Move(edited);
        ++commits;
        return Result<void>::Success();
    }
    Result<void> ApplyToAsset() noexcept override {
        return Result<void>::Success();
    }
    const BoneHierarchy* Bones() const noexcept override {
        return &bones;
    }
    Optional<uint32> CurrentBone() const noexcept override {
        return bone;
    }
    Result<void> ReadSelectedBones(Array<uint32>& picked) const noexcept override {
        picked.Clear();
        return picked.TryAppend(selectedBones.View());
    }
    void SelectBone(uint32 next) noexcept override {
        bone = next;
        session.NoteCurrentBone();
    }
    Result<void> ReadClipboardText(String& text) const noexcept override {
        return text.TryAssign(clipboard.View());
    }
    Result<void> WriteClipboardText(StringView text) noexcept override {
        return clipboard.TryAssign(text);
    }
    EditorPreviewViewport* Viewport() noexcept override {
        return viewport.Get();
    }
    void ShowPreview(const DynamicMesh* next) noexcept override {
        preview = next;
    }
    Result<void> ShowVertexColors(Span<const LinearColor> next) noexcept override {
        colors.Clear();
        return colors.TryAppend(next);
    }
    Result<void> NoteShownWeights(Span<const uint32>) noexcept override {
        ++weightNotes;
        return Result<void>::Success();
    }
    Result<void> UpdateVertexColors(Span<const uint32> vertices,
                                    Span<const LinearColor> next) noexcept override {
        CHECK(vertices.Size() == next.Size() && !colors.IsEmpty());
        for (usize index = 0; index < vertices.Size(); ++index) {
            colors[vertices[index]] = next[index];
        }

        return Result<void>::Success();
    }
    Result<uint64> ReadShownPositions(uint64 revision, Array<Vec3d>& positions,
                                      Array<uint32>& moved) const noexcept override {
        moved.Clear();
        if (!isDrawn) {
            return Result<uint64>::Failure(ErrorCode::NotReady);
        }

        if (revision == shownRevision) {
            return Result<uint64>::Success(shownRevision);
        }

        if (auto sized = positions.TryResize(mesh.VertexIdLimit()); !sized) {
            return Result<uint64>::Failure(sized.Error());
        }

        for (uint32 vertex = 0; vertex < mesh.VertexIdLimit(); ++vertex) {
            positions[vertex] = mesh.Position(vertex) + pose;
            if (auto added = moved.TryPushBack(vertex); !added) {
                return Result<uint64>::Failure(added.Error());
            }
        }

        return Result<uint64>::Success(shownRevision);
    }
    void ShowPointerText(const Text& text, const Vec2d& pixel) noexcept override {
        hasPointerText = !text.IsEmpty();
        pointerPlace = pixel;
    }
    void ShowNotice(const Text& notice) noexcept override {
        hasNotice = !notice.IsEmpty();
        ++notices;
    }

    EditSkinWeightsToolSettings& Settings() noexcept {
        auto borrowed = registry.Resolve<EditSkinWeightsToolSettings>(registry.OwnerAccess(),
                                                                      session.Settings());
        CHECK(borrowed);
        return *borrowed.Value().Get().Value();
    }

    EditSkinWeightsActions& Actions() noexcept {
        CHECK(Settings().actions != nullptr);
        return *Settings().actions;
    }
    const MeshElementSelection& Selection() const noexcept {
        return static_cast<const EditSkinWeightsTool*>(session.Active())->Selection();
    }

    // 세부 창처럼 고친다.
    bool SetField(StringView path, const FieldValue& value) noexcept {
        auto lease = types.Acquire(TypeIdOf<EditSkinWeightsToolSettings>());
        PropertyPathBuffer parsed;
        if (!lease || !ParsePropertyPath(lease.Value(), path, parsed)) {
            return false;
        }

        const ObjectHandle objects[] = {session.Settings()};
        return EditField(registry, registry.OwnerAccess(), objects, parsed.View(), value,
                         EditChangeKind::Committed, EditOrigin::User)
            .IsOk();
    }
    bool Set(StringView path, float number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Float32;
        value.float32 = number;
        return SetField(path, value);
    }
    template <class Kind>
    bool SetEnum(StringView path, Kind kind) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Enum;
        value.signedInteger = static_cast<int64>(kind);
        value.type = TypeIdOf<Kind>();
        return SetField(path, value);
    }

    EditorViewportPointer At(const Vec3d& place, EditorViewportModifiers held = {}) noexcept {
        const EditorViewportView& view = viewport->View();
        const auto projection =
            EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
        CHECK(projection.HasValue());
        const Optional<Vec2d> pixel =
            projection ? projection->WorldToPixel(place) : Optional<Vec2d>();
        CHECK(pixel.HasValue());
        EditorViewportPointer pointer;
        pointer.pixel = pixel ? *pixel : Vec2d{};
        pointer.modifiers = held;
        return pointer;
    }
    void Click(const Vec3d& place, EditorViewportModifiers held = {}) noexcept {
        CHECK(session.OnPress(At(place, held)));
        session.OnRelease(At(place, held));
    }
    bool Key(input::Key key, bool down, EditorViewportModifiers held = {},
             bool repeat = false) noexcept {
        EditorViewportKey sent;
        sent.key = key;
        sent.down = down;
        sent.repeat = repeat;
        sent.modifiers = held;
        return session.OnKey(sent);
    }

    // 미리 보이는 메시의 가중치다.
    float WeightOf(uint32 wanted, uint32 vertex = Middle) const noexcept {
        return WeightIn(preview != nullptr ? *preview : mesh, wanted, vertex);
    }
    static float WeightIn(const DynamicMesh& from, uint32 wanted, uint32 vertex) noexcept {
        const MeshAttributes& attributes = from.Attributes();
        const MeshSkinLayer* const layer = attributes.SkinLayer(attributes.FindSkinLayer({}));
        const MeshBoneWeights weights = layer != nullptr ? layer->Get(vertex) : MeshBoneWeights{};
        return EditedBoneWeights::From(weights).WeightOf(wanted);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry registry;
    DynamicMesh mesh;
    RegistryEditing editing;
    BoneHierarchy bones;
    Optional<uint32> bone{Arm};
    Array<uint32> selectedBones;
    String clipboard;
    // Start 앞에서 정한다.
    Vec3d shift{};
    uint32 groupSplit = 0;
    const DynamicMesh* preview = nullptr;
    Array<LinearColor> colors;
    Vec3d pose{};
    uint64 shownRevision = 1;
    bool isDrawn = true;
    ErrorCode commitError = ErrorCode::None;
    uint32 commits = 0;
    uint32 weightNotes = 0;
    uint32 notices = 0;
    bool hasNotice = false;
    bool hasPointerText = false;
    Vec2d pointerPlace{};
    SceneViewRegistry views;
    ui::Application app;
    SharedPtr<EditorPreviewViewport> viewport;
    MeshToolRegistry tools;
    StandardMeshTools standard;
    MeshToolSession session;
};

} // namespace rocks::editor::edit_skin_weights_test
