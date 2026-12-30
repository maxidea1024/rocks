#include "StaticMeshCookAssembly.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectRegistry.h>
#include <PolyteData/PolyteAttachmentTable.h>

#include "MeshCookCommon.h"
#include "MeshCookPolyte.h"
#include "MeshPolyteAssembly.h"
#include "StaticMeshCookPolyte.h"

namespace rocks::mesh_cook {

namespace {

namespace static_mesh_cook_assembly {

constexpr LogCategory LogAssemblyCook{"MeshAssemblyCook"};
// 결과가 바뀌면 올린다(너겟 키). 펼친 메시의 오차와 삼각형 상한도 여기에 든다.
constexpr uint32 MeshAssemblyVersion = 1;
// 조립 메시 안의 조립 메시를 이보다 깊이 펴지 않는다.
constexpr usize MaxAssemblyDepth = 16;

// 편 부품을 놓은 자리다. 배율이 고르지 않은 변환을 곱하면 기울임이 생기므로 축 셋으로 둔다.
struct Placed {
    uint32 part = 0;
    Vec3d axes[3] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    Vec3d origin{};
};

Placed PlacedBy(const Transform& transform) noexcept {
    Placed placed;
    for (Vec3d& axis : placed.axes) {
        axis = transform.TransformVector(axis);
    }

    placed.origin = transform.translation;
    return placed;
}

Vec3d Turn(const Placed& placed, const Vec3d& vector) noexcept {
    return placed.axes[0] * vector.x + placed.axes[1] * vector.y + placed.axes[2] * vector.z;
}

// inner를 놓은 것을 outer로 다시 놓는다.
Placed Combine(const Placed& inner, const Placed& outer) noexcept {
    Placed combined = inner;
    for (Vec3d& axis : combined.axes) {
        axis = Turn(outer, axis);
    }

    combined.origin = Turn(outer, inner.origin) + outer.origin;
    return combined;
}

PolyteAttachmentTransform TransformOf(const Placed& placed) noexcept {
    PolyteAttachmentTransform transform;
    transform.axisX = Vec3(placed.axes[0]);
    transform.axisY = Vec3(placed.axes[1]);
    transform.axisZ = Vec3(placed.axes[2]);
    transform.origin = Vec3(placed.origin);
    return transform;
}

// 메시에서 읽은 부품 하나다.
struct PartValues {
    explicit PartValues(Allocator& allocator) noexcept : slots(allocator) {
    }

    ObjectHandle staticMesh{};
    ObjectHandle skeletalMesh{};
    Array<int32> slots;
    bool used = false;
};

struct AttachmentValues {
    uint32 part = 0;
    Placed placed;
};

// 메시에서 읽은 조립 목록이다. 부품을 여는 동안 메시를 빌릴 수 없어 옮겨 둔다.
struct AssemblyValues {
    explicit AssemblyValues(Allocator& allocator) noexcept
        : parts(allocator), attachments(allocator) {
    }

    usize slotCount = 0;
    VirtualGeometrySettings settings;
    Array<PartValues> parts;
    Array<AttachmentValues> attachments;
};

class AssemblyCollector {
public:
    AssemblyCollector(CookContext& context, NamePool& names, Name profileName,
                      MeshAssemblyInput& out) noexcept
        : context_(context), names_(names), profileName_(profileName), out_(out),
          allocator_(*context.allocator), stack_(allocator_) {
    }

    Result<void> Run(ObjectHandle mesh) noexcept {
        Array<Placed> placed(allocator_);
        if (auto flattened = Flatten(mesh, {}, 0, placed); !flattened) {
            return flattened;
        }

        if (auto reserved = out_.attachments.TryReserve(placed.Size()); !reserved) {
            return Failed(reserved.Error());
        }

        for (const Placed& place : placed) {
            PolyteAttachment attachment;
            attachment.part = place.part;
            attachment.transform = TransformOf(place);
            if (!IsPolyteAttachmentValid(attachment.transform)) {
                return Invalid(mesh, "a nested attachment has a scale that is zero or too large");
            }

            (void)out_.attachments.TryPushBack(attachment);
        }

        return Result<void>::Success();
    }

private:
    Result<void> Failed(ErrorCode error) const noexcept {
        return CookFail(context_, AssetDiagnosticCode::None, error);
    }

    // mesh의 assembly가 틀렸다. detail은 부품이나 붙임의 번호다.
    Result<void> Invalid(ObjectHandle mesh, StringView reason, uint64 detail = 0) const noexcept {
        Log::Error(LogAssemblyCook, "{Path} has an invalid assembly: {Reason} (index {Index})",
                   context_.entry->path.View(), reason, detail);
        auto asset = OpenReferencedAsset(context_, mesh);
        return asset ? ReferencedAssetFail(context_, asset.Value().asset,
                                           AssetDiagnosticCode::InvalidSetting,
                                           ErrorCode::InvalidArgument, detail)
                     : Result<void>::Failure(asset.Error());
    }

    template <class Fn>
    Result<void> Read(ObjectHandle mesh, Fn&& fn) const noexcept {
        auto borrowed = context_.registry->Resolve<StaticMesh>(context_.access, mesh);
        if (!borrowed) {
            return Failed(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? fn(*value.Value()) : Failed(value.Error());
    }

    Result<void> ReadAssembly(ObjectHandle mesh, AssemblyValues& out) noexcept {
        const char* problem = nullptr;
        usize where = 0;
        auto read = Read(mesh, [&](const StaticMesh& value) noexcept -> Result<void> {
            out.slotCount = value.materialSlots.Size();
            out.settings = value.virtualGeometry;
            const MeshAssembly& assembly = value.assembly;
            if (assembly.IsEmpty()) {
                return Result<void>::Success();
            }

            if (!out.parts.TryReserve(assembly.parts.Size()) ||
                !out.attachments.TryReserve(assembly.attachments.Size())) {
                return Failed(ErrorCode::OutOfMemory);
            }

            for (usize index = 0; index < assembly.parts.Size(); ++index) {
                const MeshAssemblyPart& part = assembly.parts[index];
                PartValues values(allocator_);
                values.staticMesh = part.staticMesh.Handle();
                values.skeletalMesh = part.skeletalMesh.Handle();
                if (!values.slots.TryAppend(part.materialSlots.View())) {
                    return Failed(ErrorCode::OutOfMemory);
                }

                (void)out.parts.TryPushBack(Move(values));
            }

            for (; where < assembly.attachments.Size(); ++where) {
                const MeshAssemblyAttachment& attachment = assembly.attachments[where];
                if (attachment.part < 0 ||
                    static_cast<usize>(attachment.part) >= out.parts.Size()) {
                    problem = "an attachment names a part that does not exist";
                    return Result<void>::Success();
                }

                if (attachment.space != MeshAssemblySpace::Local) {
                    problem = "an attachment of a static mesh cannot be relative to bones";
                    return Result<void>::Success();
                }

                if (!IsMeshAssemblyTransformValid(attachment.transform)) {
                    problem = "an attachment has a transform that is not finite or has no volume";
                    return Result<void>::Success();
                }

                AttachmentValues values;
                values.part = static_cast<uint32>(attachment.part);
                values.placed = PlacedBy(attachment.transform);
                out.parts[values.part].used = true;
                (void)out.attachments.TryPushBack(values);
            }

            return Result<void>::Success();
        });
        if (!read || problem == nullptr) {
            return read;
        }

        return Invalid(mesh, problem, where);
    }

    // 부품 번호 part의 슬롯 대응을 쿠킹하는 메시의 슬롯까지 잇는다. outer는 owner 자신의 대응이고
    // 쿠킹하는 메시면 비어 있다.
    Result<void> MapSlots(ObjectHandle owner, const AssemblyValues& values, usize part,
                          Span<const uint32> outer, bool root, Array<uint32>& out) noexcept {
        usize count = 0;
        auto read = Read(values.parts[part].staticMesh, [&](const StaticMesh& value) noexcept {
            count = value.materialSlots.Size();
            return Result<void>::Success();
        });
        if (!read) {
            return read;
        }

        const Array<int32>& table = values.parts[part].slots;
        if (!table.IsEmpty() && table.Size() < count) {
            return Invalid(owner, "a part maps fewer material slots than its mesh has", part);
        }

        if (auto reserved = out.TryReserve(count); !reserved) {
            return Failed(reserved.Error());
        }

        for (usize slot = 0; slot < count; ++slot) {
            const int64 mapped = table.IsEmpty() ? static_cast<int64>(slot) : table[slot];
            if (mapped < 0 || static_cast<usize>(mapped) >= values.slotCount) {
                return Invalid(owner, "a part maps to a material slot that does not exist", part);
            }

            (void)out.TryPushBack(root ? static_cast<uint32>(mapped)
                                       : outer[static_cast<usize>(mapped)]);
        }

        return Result<void>::Success();
    }

    // 부품 메시의 바탕을 더하고 번호를 준다. 이미 있으면 그 번호다. 바탕이 빈 조립 메시면
    // MeshNoIndex다.
    Result<uint32> AddPart(ObjectHandle mesh, Span<const uint32> slots, uint32 top) noexcept {
        using PartResult = Result<uint32>;
        for (uint32 index = 0; index < out_.parts.Size(); ++index) {
            const MeshAssemblyPartInput& part = out_.parts[index];
            bool same = part.mesh.mesh == mesh && part.slots.Size() == slots.Size();
            for (usize slot = 0; same && slot < slots.Size(); ++slot) {
                same = part.slots[slot] == slots[slot];
            }

            if (same) {
                return PartResult::Success(index);
            }
        }

        MeshAssemblyPartInput part(allocator_);
        part.part = top;
        if (auto resolved = ResolveReferencedMesh(context_, names_, profileName_, ObjectHandle{},
                                                  mesh, ReferencedMeshLod::Part, part.mesh);
            !resolved) {
            return PartResult::Failure(resolved.Error());
        }

        if (part.mesh.mesh.IsNull()) {
            return PartResult::Success(MeshNoIndex);
        }

        if (auto read = ReadPart(mesh, part); !read) {
            return PartResult::Failure(read.Error());
        }

        if (!part.slots.TryAppend(slots) || !out_.parts.TryPushBack(Move(part))) {
            (void)Failed(ErrorCode::OutOfMemory);
            return PartResult::Failure(ErrorCode::OutOfMemory);
        }

        return PartResult::Success(static_cast<uint32>(out_.parts.Size() - 1));
    }

    Result<void> ReadPart(ObjectHandle mesh, MeshAssemblyPartInput& part) noexcept {
        auto read = Read(mesh, [&](const StaticMesh& value) noexcept -> Result<void> {
            part.settings = value.virtualGeometry;
            Array<NameLease> leases(allocator_);
            Array<StringView> slots(allocator_);
            if (auto acquired = AcquireSlotNames(names_, value.materialSlots, leases, slots);
                !acquired) {
                return Failed(acquired.Error());
            }

            NuggetKeyWriter writer;
            writer.WriteList(slots.Size());
            for (const StringView slot : slots) {
                writer.WriteString(slot);
            }

            auto digest = writer.Finish();
            if (!digest) {
                return Failed(digest.Error());
            }

            part.slotNames = digest.Value();
            return Result<void>::Success();
        });
        if (!read || !part.settings.enabled) {
            return read;
        }

        auto collected = CollectMeshDisplacement(context_, mesh, part.settings, part.displacement);
        if (!collected && context_.failure != nullptr && context_.failure->related.IsNull()) {
            context_.failure->related = part.mesh.asset;
        }

        return collected;
    }

    // mesh의 붙임을 mesh 공간에 펴서 out에 더한다. 부품으로 불렸으면 mesh의 바탕도 붙임 하나로
    // 더한다. slots는 mesh의 슬롯 대응, top은 mesh를 품은 쿠킹하는 메시의 부품 번호다.
    Result<void> Flatten(ObjectHandle mesh, Span<const uint32> slots, uint32 top,
                         Array<Placed>& out) noexcept {
        for (const ObjectHandle outer : stack_) {
            if (outer == mesh) {
                return Invalid(mesh, "a part contains the mesh itself");
            }
        }

        if (stack_.Size() >= MaxAssemblyDepth) {
            return Invalid(mesh, "assemblies are nested too deeply");
        }

        AssemblyValues values(allocator_);
        if (auto read = ReadAssembly(mesh, values); !read) {
            return read;
        }

        const bool root = stack_.IsEmpty();
        if (!values.attachments.IsEmpty() && !values.settings.enabled) {
            return Invalid(mesh, "Polyte must be enabled for a mesh with attachments");
        }

        if (!root) {
            auto part = AddPart(mesh, slots, top);
            if (!part) {
                return Result<void>::Failure(part.Error());
            }

            Placed placed;
            placed.part = part.Value();
            if (placed.part != MeshNoIndex) {
                if (auto pushed = out.TryPushBack(placed); !pushed) {
                    return Failed(pushed.Error());
                }
            }
        }

        if (auto pushed = stack_.TryPushBack(mesh); !pushed) {
            return Failed(pushed.Error());
        }

        auto placed = FlattenParts(mesh, values, slots, root, top, out);
        (void)stack_.TryPopBack();
        return placed;
    }

    Result<void> FlattenParts(ObjectHandle mesh, const AssemblyValues& values,
                              Span<const uint32> slots, bool root, uint32 top,
                              Array<Placed>& out) noexcept {
        Array<Array<Placed>> parts(allocator_);
        for (usize index = 0; index < values.parts.Size(); ++index) {
            Array<Placed> placed(allocator_);
            const uint32 part = root ? static_cast<uint32>(index) : top;
            if (auto done = FlattenPart(mesh, values, index, slots, root, part, placed); !done) {
                return done;
            }

            if (auto pushed = parts.TryPushBack(Move(placed)); !pushed) {
                return Failed(pushed.Error());
            }
        }

        for (const AttachmentValues& attachment : values.attachments) {
            const Array<Placed>& part = parts[attachment.part];
            if (out.Size() + part.Size() > PolyteMaxAttachments) {
                return Invalid(mesh, "there are more than 65535 attachments",
                               out.Size() + part.Size());
            }

            for (const Placed& inner : part) {
                if (auto pushed = out.TryPushBack(Combine(inner, attachment.placed)); !pushed) {
                    return Failed(pushed.Error());
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> FlattenPart(ObjectHandle mesh, const AssemblyValues& values, usize index,
                             Span<const uint32> slots, bool root, uint32 top,
                             Array<Placed>& out) noexcept {
        const PartValues& part = values.parts[index];
        if (values.attachments.IsEmpty()) {
            return Result<void>::Success();
        }

        if (part.staticMesh.IsNull() == part.skeletalMesh.IsNull()) {
            return Invalid(mesh, "a part must name exactly one mesh", index);
        }

        if (part.staticMesh.IsNull()) {
            return Invalid(mesh, "a static mesh cannot have a skeletal mesh part", index);
        }

        if (!part.used) {
            return Result<void>::Success();
        }

        // 부품을 읽기 전에 그 패키지를 연다.
        if (auto opened = OpenReferencedAsset(context_, part.staticMesh); !opened) {
            return Result<void>::Failure(opened.Error());
        }

        Array<uint32> mapped(allocator_);
        if (auto done = MapSlots(mesh, values, index, slots, root, mapped); !done) {
            return done;
        }

        return Flatten(part.staticMesh, mapped.View(), top, out);
    }

    CookContext& context_;
    NamePool& names_;
    Name profileName_;
    MeshAssemblyInput& out_;
    Allocator& allocator_;
    // 펴는 중인 메시다(바깥이 앞).
    Array<ObjectHandle> stack_;
};

// 부품 하나를 빌드한다. 변위를 굽는 부품이면 민다.
Result<void> BuildPart(CookContext& context, NamePool& names, const MeshAssemblyPartInput& part,
                       WorkerScheduler* scheduler, Allocator& scratch,
                       StaticMeshBuildResult& out) noexcept {
    Allocator& allocator = *context.allocator;
    Array<MeshSectionInfo> sections(allocator);
    if (auto built = BuildReferencedLod(context, names, part.mesh, out, sections); !built) {
        return built;
    }

    if (part.displacement.IsEmpty()) {
        return Result<void>::Success();
    }

    const int32 channel = part.settings.displacementUvChannel;
    if (channel < 0 || static_cast<uint32>(channel) >= out.texCoordChannels) {
        return ReferencedAssetFail(context, part.mesh.asset, AssetDiagnosticCode::InvalidSetting,
                                   ErrorCode::InvalidArgument, out.texCoordChannels);
    }

    MeshDisplacementMaps maps(allocator);
    if (auto loaded = LoadMeshDisplacement(context, part.displacement.View(), maps); !loaded) {
        return loaded;
    }

    StaticMeshBuildResult displaced(allocator);
    auto moved =
        DisplaceStaticMesh(out, part.settings, maps.slots.View(), scheduler, scratch, displaced);
    if (!moved) {
        return ReferencedAssetFail(context, part.mesh.asset, AssetDiagnosticCode::None,
                                   moved.Error());
    }

    if (moved.Value().displaced) {
        out = Move(displaced);
    }

    return Result<void>::Success();
}

// 편 부품의 번호를 쿠킹하는 메시의 것으로 바꾸고 같은 번호를 합친다.
void MergeUnmergedParts(const MeshAssemblyInput& assembly,
                        Array<MeshUnmergedPart>& parts) noexcept {
    usize kept = 0;
    for (usize index = 0; index < parts.Size(); ++index) {
        const MeshUnmergedPart part{assembly.parts[parts[index].part].part,
                                    parts[index].attachments};
        usize same = 0;
        while (same < kept && parts[same].part != part.part) {
            ++same;
        }

        if (same < kept) {
            parts[same].attachments += part.attachments;
        } else {
            parts[kept++] = part;
        }
    }

    // 줄이기만 하므로 실패하지 않는다.
    (void)parts.TryResize(kept);
}

} // namespace static_mesh_cook_assembly

} // namespace

bool IsMeshAssemblyTransformValid(const Transform& transform) noexcept {
    using namespace static_mesh_cook_assembly;
    return transform.IsValid() && IsPolyteAttachmentValid(TransformOf(PlacedBy(transform)));
}

Result<void> CollectMeshAssembly(CookContext& context, NamePool& names, Name profileName,
                                 ObjectHandle mesh, MeshAssemblyInput& out) noexcept {
    out.parts.Clear();
    out.attachments.Clear();
    static_mesh_cook_assembly::AssemblyCollector collector(context, names, profileName, out);
    return collector.Run(mesh);
}

void WriteMeshAssemblyKey(NuggetKeyWriter& writer, const MeshAssemblyInput& assembly) noexcept {
    if (assembly.IsEmpty()) {
        return;
    }

    writer.WriteU32(static_mesh_cook_assembly::MeshAssemblyVersion);
    writer.WriteList(assembly.parts.Size());
    for (const MeshAssemblyPartInput& part : assembly.parts) {
        writer.WriteDigest(part.mesh.key);
        writer.WriteDigest(part.slotNames);
        writer.WriteList(part.slots.Size());
        for (const uint32 slot : part.slots) {
            writer.WriteU32(slot);
        }

        writer.WriteBool(!part.displacement.IsEmpty());
        if (!part.displacement.IsEmpty()) {
            writer.WriteF32(part.settings.trimRelativeError);
            WriteMeshDisplacementKey(writer, part.displacement.View(), part.settings);
        }
    }

    writer.WriteList(assembly.attachments.Size());
    for (const PolyteAttachment& attachment : assembly.attachments) {
        writer.WriteU32(attachment.part);
        const PolyteAttachmentTransform& transform = attachment.transform;
        for (const Vec3& value :
             {transform.axisX, transform.axisY, transform.axisZ, transform.origin}) {
            writer.WriteF32(value.x);
            writer.WriteF32(value.y);
            writer.WriteF32(value.z);
        }
    }
}

Result<void> BuildStaticMeshAssembly(CookContext& context, NamePool& names,
                                     const StaticMeshBuildResult& mesh,
                                     const VirtualGeometrySettings& settings,
                                     Span<const MeshDisplacementSource> displacement,
                                     const MeshAssemblyInput& assembly, MeshPolyteBuild& out,
                                     StaticMeshBuildResult& expanded) noexcept {
    using namespace static_mesh_cook_assembly;
    Allocator& allocator = *context.allocator;
    const bool threaded = context.scheduler != nullptr && context.scratch != nullptr;
    WorkerScheduler* const scheduler = threaded ? context.scheduler : nullptr;
    Allocator& scratch = threaded ? *context.scratch : allocator;
    MeshDisplacementMaps maps(allocator);
    if (auto loaded = LoadBaseDisplacement(context, mesh, settings, displacement, maps); !loaded) {
        return loaded;
    }

    // 모양이 원소를 가리키므로 자리를 먼저 모두 잡는다.
    Array<StaticMeshBuildResult> meshes(allocator);
    Array<MeshAssemblyPartShape> shapes(allocator);
    if (!meshes.TryReserve(assembly.parts.Size()) || !shapes.TryReserve(assembly.parts.Size())) {
        return CookFail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
    }

    for (const MeshAssemblyPartInput& part : assembly.parts) {
        StaticMeshBuildResult built(allocator);
        if (auto done = BuildPart(context, names, part, scheduler, scratch, built); !done) {
            return done;
        }

        (void)meshes.TryPushBack(Move(built));
        (void)shapes.TryPushBack(MeshAssemblyPartShape{&meshes.Last(), part.slots.View()});
    }

    MeshAssemblyShapeInput input;
    input.mesh = &mesh;
    input.parts = shapes.View();
    input.attachments = assembly.attachments.View();
    input.heightMaps = maps.slots.View();
    if (auto built = BuildAssemblyMeshPolyte(input, settings, scheduler, &scratch, out, expanded);
        !built) {
        return CookFail(context, AssetDiagnosticCode::None, built.Error());
    }

    // 보통 메시는 원래 LOD 0을 그리면 되지만 조립 메시의 원래 LOD 0에는 부품이 없다.
    if (out.issue == PolyteCookIssue::TooManyMaterials) {
        Log::Error(LogAssemblyCook, "{Path} puts too many materials in one cluster",
                   context.entry->path.View());
        return CookFail(context, AssetDiagnosticCode::PolyteTooManyMaterials,
                        ErrorCode::Unsupported);
    }

    MergeUnmergedParts(assembly, out.unmergedParts);
    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
