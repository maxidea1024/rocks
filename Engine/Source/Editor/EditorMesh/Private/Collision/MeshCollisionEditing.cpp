#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshCollisionEditing.h"

#include "../EditorMeshLog.h"
#include "../MeshAssetOpen.h"
#include "../MeshNotice.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Collision/BodyCollisionDefaults.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/MeshSectionEditing.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>

namespace rocks::editor {

namespace mesh_collision_editing_file {

namespace {

// UE GeomFitUtils.cpp·StaticMeshEditor.cpp의 글이다.
constexpr TextLiteral NoGeometryText =
    Loc("MeshEditor.Collision.NoGeometry", "Could not create geometry.");
constexpr TextLiteral EditFailedText =
    Loc("MeshEditor.Collision.EditFailed", "The collision could not be changed.");

constexpr StringView CollisionField = "simpleCollision";
// 새로 더한 형상을 겹치지 않게 미는 걸음과 복제가 옮기는 거리다(cm — UE OverlapNudge·
// DuplicateSelectedPrims).
constexpr Vec3d SeparateStep(10.0, 10.0, 10.0);
constexpr Vec3d DuplicateOffset(20.0, 20.0, 20.0);

using CollisionEdit = Delegate<Result<bool>(SimpleCollision&)>;

Result<bool> Failed(const Result<void>& result) noexcept {
    return Result<bool>::Failure(result.Error());
}

// 복사할 충돌 값이다(UE UBodySetup::CopyBodyPropertiesFrom).
struct CopiedBody {
    explicit CopiedBody(Allocator& allocator) noexcept : shapes(allocator), defaults(allocator) {
    }

    CollisionClip shapes;
    BodyCollisionDefaults defaults;
    CollisionComplexity complexity = CollisionComplexity::Default;
    ObjectHandle material{};
    bool doubleSided = false;
};

Result<void> ReadBody(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle mesh, CopiedBody& out) noexcept {
    auto borrowed = registry.Resolve<StaticMesh>(access, mesh);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    auto outer = registry.GetOutermost(access, mesh);
    if (!value || !outer) {
        return Result<void>::Failure(!value ? value.Error() : outer.Error());
    }

    auto package = registry.Resolve<Package>(access, outer.Value());
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto bytes = package.Value().Get();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    const StaticMesh& source = *value.Value();
    if (auto copied = CopyCollision(source.simpleCollision, *bytes.Value(), out.shapes); !copied) {
        return copied;
    }

    out.complexity = source.complexity;
    out.material = source.physicalMaterial.Handle();
    out.doubleSided = source.doubleSidedGeometry;
    return CopyBodyCollisionDefaults(source.defaultCollision, out.defaults);
}

} // namespace

} // namespace mesh_collision_editing_file

using namespace mesh_collision_editing_file;

// clip을 넣는 자리다.
struct MeshCollisionEditing::Placement {
    explicit Placement(Allocator& allocator) noexcept : added(allocator) {
    }

    // 더한 형상이다.
    Array<CollisionShapeRef> added;
    // 형상을 모두 비우고 넣는다.
    bool replace = false;
    // 상자를 비우고 넣는다.
    bool replaceBoxes = false;
    // 같은 자리의 형상과 겹치지 않게 민다(형상 하나일 때).
    bool separate = false;
};

MeshCollisionEditing::MeshCollisionEditing(Allocator& allocator) noexcept
    : allocator_(allocator), state_(allocator) {
}

MeshCollisionEditing::~MeshCollisionEditing() noexcept {
    Release();
}

Result<void> MeshCollisionEditing::Start(const StartArgs& args) noexcept {
    const AssetDocument* asset =
        args.document != nullptr ? args.document->AsAssetDocument() : nullptr;
    if (asset == nullptr || args.commands == nullptr || args.mesh.IsNull() ||
        args.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (document_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto listening = args.document->AddListener(*this); !listening) {
        return listening;
    }

    document_ = args.document;
    assets_ = args.assets;
    window_ = args.window;
    asset_ = asset->GetAssetId();
    target_.Set(MeshEditorKind::Static, *args.document, *args.commands, args.mesh);
    return Result<void>::Success();
}

void MeshCollisionEditing::Release() noexcept {
    if (document_ == nullptr) {
        return;
    }

    document_->RemoveListener(*this);
    document_ = nullptr;
    assets_ = nullptr;
    window_ = nullptr;
    target_.Reset();
}

// ---- 읽기 ----

bool MeshCollisionEditing::HasShapes() const noexcept {
    const auto found = target_.Visit(
        false, MeshVisitor::CreateLambda([](const MeshView& view) noexcept -> Result<bool> {
            return Result<bool>::Success(view.staticMesh->simpleCollision.ElementCount() != 0);
        }));
    return found && found.Value();
}

bool MeshCollisionEditing::HasBoxes() const noexcept {
    const auto found = target_.Visit(
        false, MeshVisitor::CreateLambda([](const MeshView& view) noexcept -> Result<bool> {
            return Result<bool>::Success(!view.staticMesh->simpleCollision.boxes.IsEmpty());
        }));
    return found && found.Value();
}

Result<void> MeshCollisionEditing::ReadBase(MeshSource& source, Vec3d& scale) const noexcept {
    const auto read = target_.Visit(
        false, MeshVisitor::CreateLambda(
                   [this, &source, &scale](const MeshView& view) noexcept -> Result<bool> {
                       const StaticMesh& mesh = *view.staticMesh;
                       const MeshSourceData* data =
                           mesh.sourceLods.IsEmpty() ? nullptr : SectionSourceOf(mesh, 0);
                       if (data == nullptr) {
                           return Result<bool>::Failure(ErrorCode::NotFound);
                       }

                       scale = mesh.sourceLods[0].build.buildScale;
                       const Result<void> loaded = target_.LoadSource(*data, source);
                       return loaded ? Result<bool>::Success(true) : Failed(loaded);
                   }));
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

Result<void> MeshCollisionEditing::ReadCollision(SimpleCollision& out) const noexcept {
    const auto read = target_.Visit(
        false, MeshVisitor::CreateLambda([&out](const MeshView& view) noexcept -> Result<bool> {
            const auto copied = CopySimpleCollision(view.staticMesh->simpleCollision, out);
            return copied ? Result<bool>::Success(true) : Failed(copied);
        }));
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

Result<void> MeshCollisionEditing::ReadTriangles(CollisionTriangles& out) const noexcept {
    MeshSource source(allocator_);
    out.positions.Clear();
    out.indices.Clear();
    if (auto read = ReadBase(source, out.scale); !read) {
        return read;
    }

    if (auto copied = out.positions.TryAppend(source.Positions()); !copied) {
        return copied;
    }

    const auto collect = [&source, &out](const MeshView& view) noexcept -> Result<bool> {
        const Span<const MeshTriangleCorners> triangles = source.TriangleCorners();
        const Span<const uint32> polygons = source.TrianglePolygons();
        const Span<const uint32> groups = source.PolygonGroups();
        const Span<const uint32> vertices = source.CornerVertices();
        const Span<const MeshSectionInfoEntry> sections = view.staticMesh->sectionInfo.View();
        uint32 judged = MeshNoIndex;
        bool collides = false;
        for (usize triangle = 0; triangle < triangles.Size(); ++triangle) {
            // 이웃 삼각형은 대개 같은 섹션이다.
            const uint32 group = groups[polygons[triangle]];
            if (group != judged) {
                collides = ChooseSectionInfo(sections, 0, group).info.enableCollision;
                judged = group;
            }

            if (!collides) {
                continue;
            }

            const uint32(&corners)[3] = triangles[triangle].corners;
            const uint32 indices[] = {vertices[corners[0]], vertices[corners[1]],
                                      vertices[corners[2]]};
            if (auto added = out.indices.TryAppend(Span<const uint32>(indices)); !added) {
                return Failed(added);
            }
        }

        return Result<bool>::Success(true);
    };
    const auto collected = target_.Visit(false, MeshVisitor::CreateLambda(collect));
    return collected ? Result<void>::Success() : Result<void>::Failure(collected.Error());
}

// ---- 더하기 ----

Result<void> MeshCollisionEditing::AddShape(SimpleCollisionShapeKind kind) noexcept {
    MeshSource source(allocator_);
    CollisionFitPoints points;
    if (auto read = ReadBase(source, points.scale); !read) {
        NotifyNoGeometry();
        return read;
    }

    const MeshSource& loaded = source;
    points.positions = loaded.Positions();
    CollisionClip clip(allocator_);
    bool fitted = false;
    StringView title;
    Result<void> added = Result<void>::Success();
    if (kind == SimpleCollisionShapeKind::Box) {
        CollisionBox box;
        fitted = FitCollisionBox(points, box);
        added = clip.shapes.boxes.TryPushBack(box);
        title = "Create Box Collision";
    } else if (kind == SimpleCollisionShapeKind::Sphere) {
        CollisionSphere sphere;
        fitted = FitCollisionSphere(points, sphere);
        added = clip.shapes.spheres.TryPushBack(sphere);
        title = "Create Sphere Collision";
    } else if (kind == SimpleCollisionShapeKind::Capsule) {
        CollisionCapsule capsule;
        fitted = FitCollisionCapsule(points, capsule);
        added = clip.shapes.capsules.TryPushBack(capsule);
        title = "Create Capsule Collision";
    } else {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!fitted) {
        NotifyNoGeometry();
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Placement placement(allocator_);
    placement.separate = true;
    if (!added) {
        return NotifyFailed(title, added.Error());
    }

    if (auto placed = Place(clip, title, placement); !placed) {
        return placed;
    }

    state_.Select(Move(placement.added));
    return Result<void>::Success();
}

Result<void> MeshCollisionEditing::AddKDop(CollisionKDop directions) noexcept {
    constexpr StringView Title = "Create Convex Collision";
    MeshSource source(allocator_);
    CollisionFitPoints points;
    if (auto read = ReadBase(source, points.scale); !read) {
        NotifyNoGeometry();
        return read;
    }

    const MeshSource& loaded = source;
    points.positions = loaded.Positions();
    CollisionClip clip(allocator_);
    ConvexGeometry geometry(allocator_);
    const Result<bool> fitted = FitCollisionKDop(points, directions, geometry);
    if (!fitted) {
        return NotifyFailed(Title, fitted.Error());
    }

    if (!fitted.Value()) {
        NotifyNoGeometry();
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Placement placement(allocator_);
    Result<void> added = clip.shapes.convexes.TryPushBack(CollisionConvex{});
    if (added) {
        added = clip.convexes.TryPushBack(Move(geometry));
    }

    if (!added) {
        return NotifyFailed(Title, added.Error());
    }

    if (auto placed = Place(clip, Title, placement); !placed) {
        return placed;
    }

    state_.Select(Move(placement.added));
    return Result<void>::Success();
}

Result<void> MeshCollisionEditing::ConvertBoxes() noexcept {
    constexpr StringView Title = "Convert Boxes to Convex";
    CollisionClip clip(allocator_);
    const auto collect = [this, &clip](const MeshView& view) noexcept -> Result<bool> {
        for (const CollisionBox& box : view.staticMesh->simpleCollision.boxes) {
            ConvexGeometry geometry(allocator_);
            CollisionConvex convex;
            Result<void> made = MakeBoxConvex(box, geometry, convex);
            if (made) {
                made = clip.shapes.convexes.TryPushBack(convex);
            }

            if (made) {
                made = clip.convexes.TryPushBack(Move(geometry));
            }

            if (!made) {
                return Failed(made);
            }
        }

        return Result<bool>::Success(!clip.convexes.IsEmpty());
    };
    const Result<bool> collected = target_.Visit(false, MeshVisitor::CreateLambda(collect));
    if (!collected) {
        return NotifyFailed(Title, collected.Error());
    }

    if (!collected.Value()) {
        return Result<void>::Success();
    }

    Placement placement(allocator_);
    placement.replaceBoxes = true;
    if (auto placed = Place(clip, Title, placement); !placed) {
        return placed;
    }

    state_.Select(Move(placement.added));
    return Result<void>::Success();
}

Result<void> MeshCollisionEditing::ReplaceWithHulls(Array<ConvexGeometry>&& hulls) noexcept {
    constexpr StringView Title = "Create Convex Collision";
    CollisionClip clip(allocator_);
    clip.convexes = Move(hulls);
    Placement placement(allocator_);
    placement.replace = true;
    if (auto sized = clip.shapes.convexes.TryResize(clip.convexes.Size()); !sized) {
        return NotifyFailed(Title, sized.Error());
    }

    if (auto placed = Place(clip, Title, placement); !placed) {
        return placed;
    }

    // 앞 형상의 번호가 새 convex를 가리키지 않게 한다.
    state_.Clear();
    return Result<void>::Success();
}

Result<void> MeshCollisionEditing::Place(CollisionClip& clip, StringView title,
                                         Placement& placement) noexcept {
    if (!target_.IsSet()) {
        return NotifyFailed(title, ErrorCode::NotReady);
    }

    EditorPackageSet& packages = assets_->Packages();
    if (auto staged = StageCollisionClip(clip, packages, asset_); !staged) {
        return NotifyFailed(title, staged.Error());
    }

    const auto put = [&clip, &placement](const MeshView& view) noexcept -> Result<bool> {
        SimpleCollision& collision = view.staticMesh->simpleCollision;
        Array<CollisionShapeRef>& added = placement.added;
        if (placement.replace) {
            SimpleCollision next(collision.boxes.GetAllocator());
            if (auto appended = AppendCollisionClip(next, clip, &added); !appended) {
                return Failed(appended);
            }

            collision = Move(next);
            return Result<bool>::Success(true);
        }

        // 형상이 없는 클립보드 글은 기록을 남기지 않는다.
        if (!placement.replaceBoxes && clip.shapes.ElementCount() == 0) {
            return Result<bool>::Success(false);
        }

        if (placement.replaceBoxes) {
            // 자리를 먼저 잡으므로 상자를 비운 뒤의 더하기는 실패하지 않는다.
            Result<void> reserved = collision.convexes.TryReserve(collision.convexes.Size() +
                                                                  clip.shapes.convexes.Size());
            if (reserved) {
                reserved = added.TryReserve(clip.shapes.convexes.Size());
            }

            if (!reserved) {
                return Failed(reserved);
            }

            collision.boxes.Clear();
        }

        if (auto appended = AppendCollisionClip(collision, clip, &added); !appended) {
            return Failed(appended);
        }

        if (placement.separate) {
            (void)SeparateCollisionShape(collision, added[added.Size() - 1], SeparateStep);
        }

        return Result<bool>::Success(true);
    };
    const StringView fields[] = {CollisionField};
    auto edited = target_.Edit(fields, title, MeshVisitor::CreateLambda(put));
    if (!edited) {
        UnstageCollisionClip(clip, packages, asset_);
        return NotifyEditFailed(edited.Error());
    }

    return edited;
}

// ---- 있는 형상 고치기 ----

Result<void> MeshCollisionEditing::EditCollision(StringView title,
                                                 const CollisionEdit& apply) noexcept {
    const StringView fields[] = {CollisionField};
    auto edited = target_.Edit(fields, title,
                               MeshVisitor::CreateLambda([&apply](const MeshView& view) noexcept {
                                   return apply.Execute(view.staticMesh->simpleCollision);
                               }));
    return edited ? Move(edited) : NotifyEditFailed(edited.Error());
}

Result<void> MeshCollisionEditing::RemoveAll() noexcept {
    auto removed = EditCollision(
        "Remove Collision",
        CollisionEdit::CreateLambda([](SimpleCollision& collision) noexcept -> Result<bool> {
            const bool any = collision.ElementCount() != 0;
            collision = SimpleCollision(collision.boxes.GetAllocator());
            return Result<bool>::Success(any);
        }));
    if (removed) {
        state_.Clear();
    }

    return removed;
}

Result<void> MeshCollisionEditing::DeleteSelected() noexcept {
    // 문서 알림이 고른 것을 줄이므로 사본으로 지운다.
    Array<CollisionShapeRef> shapes(allocator_);
    if (auto copied = shapes.TryAppend(state_.Selected()); !copied) {
        return NotifyFailed("Delete Collision", copied.Error());
    }

    auto removed = EditCollision(
        "Delete Collision",
        CollisionEdit::CreateLambda([&shapes](SimpleCollision& collision) noexcept -> Result<bool> {
            return Result<bool>::Success(DeleteCollisionShapes(collision, shapes.View()) != 0);
        }));
    if (removed) {
        // 남은 형상의 번호가 당겨졌으므로 모두 비운다.
        state_.Clear();
    }

    return removed;
}

Result<void> MeshCollisionEditing::DuplicateSelected() noexcept {
    return DuplicateSelected(DuplicateOffset);
}

Result<void> MeshCollisionEditing::DuplicateSelected(const Vec3d& offset) noexcept {
    constexpr StringView Title = "Duplicate Collision";
    Array<CollisionShapeRef> shapes(allocator_);
    if (auto copied = shapes.TryAppend(state_.Selected()); !copied) {
        return NotifyFailed(Title, copied.Error());
    }

    if (shapes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto duplicated = EditCollision(
        Title, CollisionEdit::CreateLambda(
                   [&shapes, &offset](SimpleCollision& collision) noexcept -> Result<bool> {
                       const auto done = DuplicateCollisionShapes(collision, shapes.View(), offset);
                       return done ? Result<bool>::Success(true) : Failed(done);
                   }));
    if (duplicated) {
        state_.Select(Move(shapes));
    }

    return duplicated;
}

// ---- 복사와 붙여넣기 ----

Result<void> MeshCollisionEditing::WriteSelected(String& out) noexcept {
    if (!target_.IsSet()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ObjectRegistry& registry = document_->History().Registry();
    NamePool* names = registry.Names();
    auto package = registry.Resolve<Package>(document_->History().Access(),
                                             document_->AsAssetDocument()->Package());
    if (!package || names == nullptr) {
        return Result<void>::Failure(!package ? package.Error() : ErrorCode::NotReady);
    }

    auto bytes = package.Value().Get();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    CollisionClip clip(allocator_);
    const Package* source = bytes.Value();
    const auto copied = target_.Visit(
        false, MeshVisitor::CreateLambda(
                   [this, source, &clip](const MeshView& view) noexcept -> Result<bool> {
                       const auto done = CopyCollisionShapes(view.staticMesh->simpleCollision,
                                                             *source, state_.Selected(), clip);
                       return done ? Result<bool>::Success(true) : Failed(done);
                   }));
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    StringBuilder<> text(allocator_);
    if (auto written = WriteCollisionText(clip, *names, text); !written) {
        return written;
    }

    return out.TryAssign(text.View());
}

Result<void> MeshCollisionEditing::Paste(StringView text) noexcept {
    constexpr StringView Title = "Paste Collision";
    NamePool* names = target_.IsSet() ? document_->History().Registry().Names() : nullptr;
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    CollisionClip clip(allocator_);
    Placement placement(allocator_);
    if (auto read = ReadCollisionText(text, *names, clip); !read) {
        return NotifyFailed(Title, read.Error());
    }

    if (auto placed = Place(clip, Title, placement); !placed) {
        return placed;
    }

    state_.SetShown(true);
    return Result<void>::Success();
}

Result<void> MeshCollisionEditing::CopyFrom(AssetId asset) noexcept {
    constexpr StringView Title = "Copy Collision from Selected Static Mesh";
    if (!target_.IsSet()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (asset == asset_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EditorPackageSet& packages = assets_->Packages();
    CopiedBody body(allocator_);
    const auto mesh = OpenMeshAsset(allocator_, packages, asset);
    Result<void> copied = mesh
                              ? ReadBody(packages.Registry(), packages.Access(), mesh.Value(), body)
                              : Result<void>::Failure(mesh.Error());
    if (copied) {
        copied = StageCollisionClip(body.shapes, packages, asset_);
    }

    if (!copied) {
        return NotifyFailed(Title, copied.Error());
    }

    ObjectRegistry& registry = document_->History().Registry();
    const ObjectAccessContext& access = document_->History().Access();
    const auto put = [this, &registry, &access,
                      &body](const MeshView& view) noexcept -> Result<bool> {
        StaticMesh& target = *view.staticMesh;
        Allocator& memory = target.simpleCollision.boxes.GetAllocator();
        SimpleCollision shapes(memory);
        BodyCollisionDefaults defaults(memory);
        Result<void> made = AppendCollisionClip(shapes, body.shapes);
        if (made) {
            made = CopyBodyCollisionDefaults(body.defaults, defaults);
        }

        if (made) {
            made = registry.SetReference(access, target_.Mesh(), target.physicalMaterial,
                                         body.material);
        }

        if (!made) {
            return Failed(made);
        }

        target.simpleCollision = Move(shapes);
        target.defaultCollision = Move(defaults);
        target.complexity = body.complexity;
        target.doubleSidedGeometry = body.doubleSided;
        return Result<bool>::Success(true);
    };
    const StringView fields[] = {CollisionField, "complexity", "defaultCollision",
                                 "doubleSidedGeometry", "physicalMaterial"};
    if (auto edited = target_.Edit(fields, Title, MeshVisitor::CreateLambda(put)); !edited) {
        UnstageCollisionClip(body.shapes, packages, asset_);
        return NotifyEditFailed(edited.Error());
    }

    // 고른 것은 앞 충돌의 형상이다.
    state_.Clear();
    state_.SetShown(true);
    return Result<void>::Success();
}

// ---- 알림 ----

void MeshCollisionEditing::OnRevisionChanged(const EditDocument& document,
                                             uint64 revision) noexcept {
    (void)document;
    (void)revision;
    const auto kept = target_.Visit(
        false, MeshVisitor::CreateLambda([this](const MeshView& view) noexcept -> Result<bool> {
            state_.KeepExisting(view.staticMesh->simpleCollision);
            return Result<bool>::Success(true);
        }));
    if (!kept) {
        // 없어진 형상을 고르고 있지 않게 비운다.
        Log::Warning(LogEditorMesh, "The collision of the mesh could not be read: {Error}",
                     ErrorCodeName(kept.Error()));
        state_.Clear();
    }
}

void MeshCollisionEditing::NotifyNoGeometry() noexcept {
    ShowMeshNotice(allocator_, window_, Text(NoGeometryText));
}

Result<void> MeshCollisionEditing::NotifyFailed(StringView action, ErrorCode error) noexcept {
    Log::Warning(LogEditorMesh, "\"{Action}\" did not change the collision: {Error}", action,
                 ErrorCodeName(error));
    return NotifyEditFailed(error);
}

Result<void> MeshCollisionEditing::NotifyEditFailed(ErrorCode error) noexcept {
    ShowMeshNotice(allocator_, window_, Text(EditFailedText));
    return Result<void>::Failure(error);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
