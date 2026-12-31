#include "MeshAssemblyCollect.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshSource/MeshSourceValidation.h>
#include <MeshTools/SkinnedMeshBuilder.h>
#include <Object/ObjectRegistry.h>
#include <PolyteData/PolyteAttachmentTable.h>

#include "MeshAssemblyPlacement.h"
#include "MeshCookCommon.h"

namespace rocks::mesh_cook {

namespace {

namespace mesh_assembly_collect {

constexpr LogCategory LogAssemblyCook{"MeshAssemblyCook"};
// 결과가 바뀌면 올린다(너겟 키). 펼친 메시의 오차와 삼각형 상한도 여기에 든다.
constexpr uint32 MeshAssemblyVersion = 1;
// 조립 메시 안의 조립 메시를 이보다 깊이 펴지 않는다.
constexpr usize MaxAssemblyDepth = 16;

static_assert(PolyteMaxInfluences == MeshCookedInfluencesHigh);

// 편 부품을 놓은 자리다.
struct Placed {
    uint32 part = 0;
    // 쿠킹하는 메시의 붙임 번호다. 안쪽 붙임도 이 붙임의 본을 따라간다.
    uint32 source = 0;
    MeshPlacement place;
};

// 붙임 하나의 영향이다. 정적 메시면 count가 0이다.
struct Influences {
    uint32 count = 0;
    BoneInfluence values[PolyteMaxInfluences] = {};
};

// 메시에서 읽은 부품 하나다.
struct PartValues {
    explicit PartValues(Allocator& allocator) noexcept : slots(allocator) {
    }

    ObjectHandle Mesh() const noexcept {
        return staticMesh.IsNull() ? skeletalMesh : staticMesh;
    }

    ObjectHandle staticMesh{};
    ObjectHandle skeletalMesh{};
    Array<int32> slots;
    bool used = false;
};

struct AttachmentValues {
    uint32 part = 0;
    MeshPlacement place;
    Influences influences;
};

// 메시에서 읽은 조립 목록이다. 부품을 여는 동안 메시를 빌릴 수 없어 옮겨 둔다.
struct AssemblyValues {
    explicit AssemblyValues(Allocator& allocator) noexcept
        : parts(allocator), attachments(allocator) {
    }

    bool skeletal = false;
    usize slotCount = 0;
    VirtualGeometrySettings settings;
    bool trimmed = false;
    Array<PartValues> parts;
    Array<AttachmentValues> attachments;
};

// 두 종류의 메시에서 다른 것이다. 정적 메시에는 본이 없다.
const BoneHierarchy* BonesOf(const StaticMesh&) noexcept {
    return nullptr;
}

const BoneHierarchy* BonesOf(const SkeletalMesh& mesh) noexcept {
    return &mesh.bones;
}

class AssemblyCollector {
public:
    AssemblyCollector(CookContext& context, NamePool& names, Name profileName,
                      MeshAssemblyInput& out) noexcept
        : context_(context), names_(names), profileName_(profileName), out_(out),
          allocator_(*context.allocator), stack_(allocator_), merged_(allocator_) {
    }

    Result<void> Run(ObjectHandle mesh) noexcept {
        AssemblyValues root(allocator_);
        Array<Placed> placed(allocator_);
        if (auto flattened = Flatten(mesh, {}, 0, root, placed); !flattened) {
            return flattened;
        }

        if (auto reserved = out_.attachments.TryReserve(placed.Size()); !reserved) {
            return Failed(reserved.Error());
        }

        for (const Placed& place : placed) {
            PolyteAttachment attachment;
            attachment.part = place.part;
            attachment.transform = AttachmentTransformOf(place.place);
            if (!IsPolyteAttachmentValid(attachment.transform)) {
                return Invalid(mesh, "a nested attachment has a scale that is zero or too large",
                               place.source);
            }

            const Influences& influences = root.attachments[place.source].influences;
            attachment.influenceCount = influences.count;
            for (uint32 at = 0; at < influences.count; ++at) {
                attachment.bones[at] = influences.values[at].boneIndex;
                attachment.weights[at] = influences.values[at].weight;
            }

            (void)out_.attachments.TryPushBack(attachment);
        }

        out_.trimmedInfluences = root.trimmed;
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

    // mesh를 빌려 fn(const StaticMesh&)나 fn(const SkeletalMesh&)를 부른다.
    template <class Fn>
    Result<void> Read(ObjectHandle mesh, Fn&& fn) const noexcept {
        auto type = context_.registry->AcquireType(context_.access, mesh);
        if (!type) {
            return Failed(type.Error());
        }

        return type.Value().Id() == TypeIdOf<SkeletalMesh>() ? ReadAs<SkeletalMesh>(mesh, fn)
                                                             : ReadAs<StaticMesh>(mesh, fn);
    }

    template <class T, class Fn>
    Result<void> ReadAs(ObjectHandle mesh, Fn&& fn) const noexcept {
        auto borrowed = context_.registry->Resolve<T>(context_.access, mesh);
        if (!borrowed) {
            return Failed(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? fn(*value.Value()) : Failed(value.Error());
    }

    // 붙임의 본을 메시 본 번호와 정수 가중치로 바꾼다. 계약: FindMeshAssemblyBonesProblem이 null.
    Result<void> ReadInfluences(const BoneHierarchy& bones, Span<const MeshAssemblyBone> source,
                                Influences& out, bool& trimmed) noexcept {
        double sum = 0.0;
        for (const MeshAssemblyBone& influence : source) {
            sum += static_cast<double>(influence.weight);
        }

        merged_.Clear();
        for (const MeshAssemblyBone& influence : source) {
            const auto bone = static_cast<uint16>(FindBoneIndex(bones, influence.name));
            const double weight = static_cast<double>(influence.weight) / sum;
            usize at = 0;
            while (at < merged_.Size() && merged_[at].boneIndex != bone) {
                ++at;
            }

            if (at == merged_.Size()) {
                if (auto pushed = merged_.TryPushBack(BoneInfluence{bone, 0}); !pushed) {
                    return Failed(pushed.Error());
                }
            }

            const double total = static_cast<double>(merged_[at].weight) +
                                 math::Round(weight * static_cast<double>(BoneWeightTotal));
            merged_[at].weight =
                static_cast<uint16>(math::Min(total, static_cast<double>(BoneWeightTotal)));
        }

        (void)NormalizeBoneWeights(merged_.View());
        bool missing = false;
        bool dropped = false;
        out.count = ReduceBoneInfluences(merged_.View(), PolyteMaxInfluences,
                                         Span<BoneInfluence>(out.values, PolyteMaxInfluences),
                                         dropped, missing);
        trimmed = trimmed || dropped;
        return Result<void>::Success();
    }

    Result<void> ReadAssembly(ObjectHandle mesh, AssemblyValues& out) noexcept {
        const char* problem = nullptr;
        usize where = 0;
        auto read = Read(mesh, [&](const auto& value) noexcept -> Result<void> {
            const BoneHierarchy* const bones = BonesOf(value);
            out.skeletal = bones != nullptr;
            out.slotCount = value.materialSlots.Size();
            out.settings = value.virtualGeometry;
            if (value.assembly.IsEmpty()) {
                return Result<void>::Success();
            }

            Array<Mat4d> bindPoses(allocator_);
            if (bones != nullptr) {
                if (auto valid = ReadSkeleton(mesh, *bones, bindPoses); !valid) {
                    return valid;
                }
            }

            return ReadLists(value.assembly, bones, bindPoses.View(), out, problem, where);
        });
        if (!read || problem == nullptr) {
            return read;
        }

        return Invalid(mesh, problem, where);
    }

    Result<void> ReadSkeleton(ObjectHandle mesh, const BoneHierarchy& bones,
                              Array<Mat4d>& bindPoses) const noexcept {
        SkeletonDiagnostic invalid;
        if (auto valid = ValidateBoneHierarchy(bones, allocator_, &invalid); !valid) {
            if (valid.Error() == ErrorCode::OutOfMemory) {
                return Failed(valid.Error());
            }

            auto asset = OpenReferencedAsset(context_, mesh);
            return asset ? ReferencedAssetFail(context_, asset.Value().asset,
                                               AssetDiagnosticCode::InvalidSkeletonData,
                                               valid.Error(), invalid.index)
                         : Result<void>::Failure(asset.Error());
        }

        auto read = ReadBindPoses(bones, bindPoses);
        return read ? Result<void>::Success() : Failed(read.Error());
    }

    // 부품과 붙임을 옮긴다. bones는 스킨 메시의 것이고 정적 메시면 null이다. 틀린 값을 만나면
    // problem과 where를 채우고 멈춘다.
    Result<void> ReadLists(const MeshAssembly& assembly, const BoneHierarchy* bones,
                           Span<const Mat4d> bindPoses, AssemblyValues& out, const char*& problem,
                           usize& where) noexcept {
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
            problem = FindProblem(attachment, out.parts.Size(), bones);
            if (problem != nullptr) {
                return Result<void>::Success();
            }

            AttachmentValues values;
            values.part = static_cast<uint32>(attachment.part);
            values.place = PlacementOf(attachment.transform);
            if (bones != nullptr) {
                if (attachment.space == MeshAssemblySpace::BoneRelative) {
                    values.place =
                        PlaceOnBones(values.place, *bones, bindPoses, attachment.bones.View());
                }

                if (auto read = ReadInfluences(*bones, attachment.bones.View(), values.influences,
                                               out.trimmed);
                    !read) {
                    return read;
                }
            }

            out.parts[values.part].used = true;
            (void)out.attachments.TryPushBack(values);
        }

        return Result<void>::Success();
    }

    static const char* FindProblem(const MeshAssemblyAttachment& attachment, usize parts,
                                   const BoneHierarchy* bones) noexcept {
        if (attachment.part < 0 || static_cast<usize>(attachment.part) >= parts) {
            return "an attachment names a part that does not exist";
        }

        if (bones == nullptr && attachment.space != MeshAssemblySpace::Local) {
            return "an attachment of a static mesh cannot be relative to bones";
        }

        if (!IsMeshAssemblyTransformValid(attachment.transform)) {
            return "an attachment has a transform that is not finite or has no volume";
        }

        return bones == nullptr ? nullptr
                                : FindMeshAssemblyBonesProblem(*bones, attachment.bones.View());
    }

    // 부품 번호 part의 슬롯 대응을 쿠킹하는 메시의 슬롯까지 잇는다. outer는 owner 자신의 대응이고
    // 쿠킹하는 메시면 비어 있다.
    Result<void> MapSlots(ObjectHandle owner, const AssemblyValues& values, usize part,
                          Span<const uint32> outer, bool root, Array<uint32>& out) noexcept {
        usize count = 0;
        auto read = Read(values.parts[part].Mesh(), [&](const auto& value) noexcept {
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
    Result<uint32> AddPart(ObjectHandle mesh, bool skeletal, Span<const uint32> slots,
                           uint32 top) noexcept {
        using PartResult = Result<uint32>;
        for (uint32 index = 0; index < out_.parts.Size(); ++index) {
            const MeshAssemblyPartInput& part = out_.parts[index];
            bool same = part.Mesh() == mesh && part.slots.Size() == slots.Size();
            for (usize slot = 0; same && slot < slots.Size(); ++slot) {
                same = part.slots[slot] == slots[slot];
            }

            if (same) {
                return PartResult::Success(index);
            }
        }

        MeshAssemblyPartInput part(allocator_);
        part.part = top;
        part.skeletal = skeletal;
        auto resolved =
            skeletal ? ResolveReferencedSkeletalMesh(context_, names_, mesh, part.skeletalMesh)
                     : ResolveReferencedMesh(context_, names_, profileName_, ObjectHandle{}, mesh,
                                             ReferencedMeshLod::Part, part.staticMesh);
        if (!resolved) {
            return PartResult::Failure(resolved.Error());
        }

        if (part.Mesh().IsNull()) {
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
        auto read = Read(mesh, [&](const auto& value) noexcept -> Result<void> {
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
        if (!read || part.skeletal || !part.settings.enabled) {
            return read;
        }

        auto collected = CollectMeshDisplacement(context_, mesh, part.settings, part.displacement);
        if (!collected && context_.failure != nullptr && context_.failure->related.IsNull()) {
            context_.failure->related = part.Asset();
        }

        return collected;
    }

    // mesh의 붙임을 mesh 공간에 펴서 out에 더한다. 부품으로 불렸으면 mesh의 바탕도 붙임 하나로
    // 더한다. slots는 mesh의 슬롯 대응, top은 mesh를 품은 쿠킹하는 메시의 부품 번호다. values에는
    // mesh에서 읽은 목록이 남는다.
    Result<void> Flatten(ObjectHandle mesh, Span<const uint32> slots, uint32 top,
                         AssemblyValues& values, Array<Placed>& out) noexcept {
        for (const ObjectHandle outer : stack_) {
            if (outer == mesh) {
                return Invalid(mesh, "a part contains the mesh itself");
            }
        }

        if (stack_.Size() >= MaxAssemblyDepth) {
            return Invalid(mesh, "assemblies are nested too deeply");
        }

        if (auto read = ReadAssembly(mesh, values); !read) {
            return read;
        }

        const bool root = stack_.IsEmpty();
        if (!values.attachments.IsEmpty() && !values.settings.enabled) {
            return Invalid(mesh, "Polyte must be enabled for a mesh with attachments");
        }

        if (!root) {
            auto part = AddPart(mesh, values.skeletal, slots, top);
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

        for (usize index = 0; index < values.attachments.Size(); ++index) {
            const AttachmentValues& attachment = values.attachments[index];
            const Array<Placed>& part = parts[attachment.part];
            if (out.Size() + part.Size() > PolyteMaxAttachments) {
                return Invalid(mesh, "there are more than 65535 attachments",
                               out.Size() + part.Size());
            }

            for (const Placed& inner : part) {
                Placed placed;
                placed.part = inner.part;
                placed.source = root ? static_cast<uint32>(index) : 0;
                placed.place = CombinePlacements(inner.place, attachment.place);
                if (auto pushed = out.TryPushBack(placed); !pushed) {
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

        if (part.staticMesh.IsNull() && !values.skeletal) {
            return Invalid(mesh, "a static mesh cannot have a skeletal mesh part", index);
        }

        if (!part.used) {
            return Result<void>::Success();
        }

        // 부품을 읽기 전에 그 패키지를 연다.
        if (auto opened = OpenReferencedAsset(context_, part.Mesh()); !opened) {
            return Result<void>::Failure(opened.Error());
        }

        Array<uint32> mapped(allocator_);
        if (auto done = MapSlots(mesh, values, index, slots, root, mapped); !done) {
            return done;
        }

        AssemblyValues inner(allocator_);
        return Flatten(part.Mesh(), mapped.View(), top, inner, out);
    }

    CookContext& context_;
    NamePool& names_;
    Name profileName_;
    MeshAssemblyInput& out_;
    Allocator& allocator_;
    // 펴는 중인 메시다(바깥이 앞).
    Array<ObjectHandle> stack_;
    // 붙임 하나의 본을 모으는 자리다.
    Array<BoneInfluence> merged_;
};

// 부품 하나를 빌드한다. 변위를 굽는 부품이면 민다.
Result<void> BuildPart(CookContext& context, NamePool& names, const MeshAssemblyPartInput& part,
                       WorkerScheduler* scheduler, Allocator& scratch,
                       StaticMeshBuildResult& out) noexcept {
    if (part.skeletal) {
        return BuildReferencedSkeletalMesh(context, names, part.skeletalMesh, out);
    }

    Allocator& allocator = *context.allocator;
    Array<MeshSectionInfo> sections(allocator);
    if (auto built = BuildReferencedLod(context, names, part.staticMesh, out, sections); !built) {
        return built;
    }

    if (part.displacement.IsEmpty()) {
        return Result<void>::Success();
    }

    const int32 channel = part.settings.displacementUvChannel;
    if (channel < 0 || static_cast<uint32>(channel) >= out.texCoordChannels) {
        return ReferencedAssetFail(context, part.Asset(), AssetDiagnosticCode::InvalidSetting,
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
        return ReferencedAssetFail(context, part.Asset(), AssetDiagnosticCode::None, moved.Error());
    }

    if (moved.Value().displaced) {
        out = Move(displaced);
    }

    return Result<void>::Success();
}

} // namespace mesh_assembly_collect

} // namespace

Result<void> CollectMeshAssembly(CookContext& context, NamePool& names, Name profileName,
                                 ObjectHandle mesh, MeshAssemblyInput& out) noexcept {
    out.parts.Clear();
    out.attachments.Clear();
    out.trimmedInfluences = false;
    mesh_assembly_collect::AssemblyCollector collector(context, names, profileName, out);
    return collector.Run(mesh);
}

void WriteMeshAssemblyKey(NuggetKeyWriter& writer, const MeshAssemblyInput& assembly) noexcept {
    if (assembly.IsEmpty()) {
        return;
    }

    writer.WriteU32(mesh_assembly_collect::MeshAssemblyVersion);
    writer.WriteList(assembly.parts.Size());
    for (const MeshAssemblyPartInput& part : assembly.parts) {
        writer.WriteDigest(part.Key());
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

        writer.WriteU32(attachment.influenceCount);
        for (uint32 at = 0; at < attachment.influenceCount; ++at) {
            writer.WriteU32(attachment.bones[at]);
            writer.WriteU32(attachment.weights[at]);
        }
    }
}

Result<void> BuildMeshAssemblyParts(CookContext& context, NamePool& names,
                                    const MeshAssemblyInput& assembly, WorkerScheduler* scheduler,
                                    Allocator& scratch, MeshAssemblyParts& out) noexcept {
    // 모양이 원소를 가리키므로 자리를 먼저 모두 잡는다.
    if (!out.meshes.TryReserve(assembly.parts.Size()) ||
        !out.shapes.TryReserve(assembly.parts.Size())) {
        return CookFail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
    }

    for (const MeshAssemblyPartInput& part : assembly.parts) {
        StaticMeshBuildResult built(*context.allocator);
        if (auto done =
                mesh_assembly_collect::BuildPart(context, names, part, scheduler, scratch, built);
            !done) {
            return done;
        }

        (void)out.meshes.TryPushBack(Move(built));
        (void)out.shapes.TryPushBack(MeshAssemblyPartShape{&out.meshes.Last(), part.slots.View()});
    }

    return Result<void>::Success();
}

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

} // namespace rocks::mesh_cook
