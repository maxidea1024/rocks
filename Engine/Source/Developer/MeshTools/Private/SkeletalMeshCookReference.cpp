#include "SkeletalMeshCookReference.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/SkeletalMeshBakePose.h>
#include <MeshTools/SkeletalMeshCook.h>
#include <MeshTools/SkinnedMeshBuilder.h>
#include <Object/ObjectRegistry.h>

#include "MeshCookCommon.h"
#include "SkeletalMeshCookPresets.h"
#include "SkeletalMeshLodInputs.h"
#include "StaticMeshCookReference.h"

namespace rocks::mesh_cook {

namespace {

namespace skeletal_mesh_cook_reference {

// 부품 메시에서 옮겨 둔 빌드 입력이다. plan의 원본은 메시의 것을 가리킨다.
struct PartInput {
    explicit PartInput(Allocator& allocator) noexcept
        : plan(allocator), bones(allocator), sections(allocator), leases(allocator),
          slots(allocator), materialMap(allocator) {
    }

    SkeletalLodPlan plan;
    BoneHierarchy bones;
    Array<MeshBuildSectionInfo> sections;
    Array<NameLease> leases;
    Array<StringView> slots;
    Array<int32> materialMap;
};

// 부품 하나를 읽는다. 부품의 LOD 설정 에셋을 옮겨 둔 동안만 쓴다.
class PartReader {
public:
    // context의 bulkSource와 package는 부품의 것이다.
    PartReader(CookContext& context, NamePool& names, AssetId asset, ObjectHandle mesh) noexcept
        : context_(context), names_(names), asset_(asset), mesh_(mesh) {
    }

    // 가장 고운 LOD의 번호다. 없으면 MeshNoIndex다.
    Result<uint32> FindLod() const noexcept {
        uint32 found = MeshNoIndex;
        auto read = Read([&](const SkeletalMesh& mesh) noexcept -> Result<void> {
            if (mesh.sourceLods.Size() > SkeletalMeshMaxLods) {
                return Fail(AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                            mesh.sourceLods.Size());
            }

            for (uint32 lod = 0; lod < mesh.sourceLods.Size() && found == MeshNoIndex; ++lod) {
                found = ChooseSkeletalLodBuild(mesh, lod).hasInput ? lod : MeshNoIndex;
            }

            return Result<void>::Success();
        });
        return read ? Result<uint32>::Success(found) : Result<uint32>::Failure(read.Error());
    }

    Result<void> ReadInput(uint32 lod, PartInput& out) const noexcept {
        // 클립 패키지를 열 수 있어 메시를 빌리기 전에 읽는다.
        SkeletalMeshBakePoseInput bake;
        bake.registry = context_.registry;
        bake.access = &context_.access;
        bake.mesh = mesh_;
        bake.asset = asset_;
        bake.package = context_.package;
        bake.bulk = context_.bulkSource;
        bake.dependencies = context_.dependencies;
        bake.lod = lod;
        SkeletalMeshBakePoses poses(*context_.allocator);
        AssetDiagnostic failure;
        if (auto baked = ReadSkeletalMeshBakePoses(bake, poses, &failure); !baked) {
            return Fail(failure.code, baked.Error(), failure.detail);
        }

        return Read([&](const SkeletalMesh& mesh) noexcept -> Result<void> {
            SkeletonDiagnostic skeleton;
            if (auto valid = ValidateBoneHierarchy(mesh.bones, *context_.allocator, &skeleton);
                !valid) {
                return Fail(valid.Error() == ErrorCode::OutOfMemory
                                ? AssetDiagnosticCode::None
                                : AssetDiagnosticCode::InvalidSkeletonData,
                            valid.Error(), skeleton.index);
            }

            auto copied = Copy(mesh, lod, poses.PoseOf(lod), out);
            return copied ? Result<void>::Success()
                          : Fail(AssetDiagnosticCode::None, copied.Error());
        });
    }

    Result<ContentHash> Key(const PartInput& input) const noexcept {
        NuggetKeyWriter writer;
        writer.WriteGuid(TypeIdOf<SkeletalMesh>());
        writer.WriteGuid(asset_.value);
        writer.WriteU32(SkinnedMeshBuildVersion);
        auto read = Read([&](const SkeletalMesh& mesh) noexcept -> Result<void> {
            if (auto written = WriteBonesKey(writer, names_, mesh.bones); !written) {
                return Fail(AssetDiagnosticCode::None, written.Error());
            }

            auto written =
                WriteSkeletalLodInputKey(writer, context_, names_, mesh, input.plan, MeshNoIndex);
            return written ? Result<void>::Success()
                           : Fail(AssetDiagnosticCode::None, written.Error());
        });
        if (!read) {
            return Result<ContentHash>::Failure(read.Error());
        }

        writer.WriteList(input.materialMap.Size());
        for (const int32 slot : input.materialMap) {
            writer.WriteI64(slot);
        }

        auto key = writer.Finish();
        if (!key) {
            (void)Fail(AssetDiagnosticCode::None, key.Error());
        }

        return key;
    }

    Result<void> Build(uint32 lod, const PartInput& input,
                       StaticMeshBuildResult& out) const noexcept {
        Allocator& allocator = *context_.allocator;
        MeshSource source(allocator);
        MeshDiagnostic failure;
        // 원본 칸은 메시가 바뀌지 않는 동안 그대로다.
        if (auto loaded =
                source.Load(*input.plan.choice.data, *context_.bulkSource, names_, &failure);
            !loaded) {
            return Fail(AssetDiagnosticCode::InvalidSource, loaded.Error(), lod);
        }

        SkeletalLodBuildArgs args;
        args.plan = &input.plan;
        args.bones = &input.bones;
        args.source = &source;
        args.slotNames = input.slots.View();
        args.sectionInfo = input.sections.View();
        args.scratch = &allocator;
        SkinnedMeshBuildResult built(allocator);
        if (auto done = BuildSkeletalLod(args, built, &failure); !done) {
            return Fail(failure.code, done.Error(), lod);
        }

        Array<MeshBuildSection>& sections = built.mesh.sections;
        for (usize index = 0; index < sections.Size() && index < input.materialMap.Size();
             ++index) {
            const int32 slot = input.materialMap[index];
            if (slot >= 0 && static_cast<usize>(slot) < input.slots.Size()) {
                sections[index].materialIndex = static_cast<uint32>(slot);
            }
        }

        out = Move(built.mesh);
        return Result<void>::Success();
    }

private:
    // mesh에서 빌드가 쓰는 값을 옮긴다.
    Result<void> Copy(const SkeletalMesh& mesh, uint32 lod, Span<const Transform> bakePose,
                      PartInput& out) const noexcept {
        if (auto copied = CopyBones(mesh.bones, out.bones); !copied) {
            return copied;
        }

        if (auto read = ReadSkeletalLodPlan(mesh, lod, out.plan); !read) {
            return read;
        }

        if (!out.plan.bakePose.TryAppend(bakePose) ||
            !out.materialMap.TryAppend(mesh.sourceLods[lod].lodMaterialMap.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto acquired = AcquireSlotNames(names_, mesh.materialSlots, out.leases, out.slots);
            !acquired) {
            return acquired;
        }

        Array<MeshSectionInfo> pack(*context_.allocator);
        return ChooseSections(mesh.sectionInfo.View(), out.plan.choice.sectionLod,
                              out.plan.choice.SectionCount(), out.sections, pack);
    }

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail = 0) const noexcept {
        return ReferencedAssetFail(context_, asset_, code, error, detail);
    }

    template <class Fn>
    Result<void> Read(Fn&& fn) const noexcept {
        auto borrowed = context_.registry->Resolve<SkeletalMesh>(context_.access, mesh_);
        if (!borrowed) {
            return Fail(AssetDiagnosticCode::MissingDependency, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? fn(*value.Value()) : Fail(AssetDiagnosticCode::None, value.Error());
    }

    CookContext& context_;
    NamePool& names_;
    AssetId asset_{};
    ObjectHandle mesh_{};
};

// 부품이 LOD 설정 에셋을 쓰면 쿠킹하는 메시처럼 그 값을 옮겨 둔 채로 fn을 부르고 되돌린다.
template <class Fn>
Result<void> WithPart(const CookContext& context, NamePool& names, ObjectHandle mesh,
                      const ReferencedSkeletalMeshInput& target, Fn&& fn) noexcept {
    CookContext part = context;
    part.bulkSource = target.bulk;
    part.package = target.package;
    skeletal_mesh_cook::CookPresets presets(part, mesh);
    if (auto applied = presets.Apply(); !applied) {
        if (context.failure != nullptr) {
            context.failure->related = target.asset;
        }

        return applied;
    }

    const PartReader reader(part, names, target.asset, mesh);
    Result<void> done = fn(reader);
    Result<void> restored = presets.Restore();
    if (done && !restored) {
        return ReferencedAssetFail(context, target.asset, AssetDiagnosticCode::None,
                                   restored.Error());
    }

    return done;
}

} // namespace skeletal_mesh_cook_reference

} // namespace

Result<void> ResolveReferencedSkeletalMesh(CookContext& context, NamePool& names,
                                           ObjectHandle target,
                                           ReferencedSkeletalMeshInput& out) noexcept {
    using namespace skeletal_mesh_cook_reference;
    out = ReferencedSkeletalMeshInput{};
    auto opened = OpenReferencedAsset(context, target);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto package = context.registry->GetOutermost(context.access, target);
    if (!package) {
        return ReferencedAssetFail(context, opened.Value().asset,
                                   AssetDiagnosticCode::MissingDependency, package.Error());
    }

    out.package = package.Value();
    out.asset = opened.Value().asset;
    out.bulk = opened.Value().bulk;
    const auto resolve = [&](const PartReader& reader) noexcept -> Result<void> {
        auto lod = reader.FindLod();
        if (!lod || lod.Value() == MeshNoIndex) {
            return lod ? Result<void>::Success() : Result<void>::Failure(lod.Error());
        }

        PartInput input(*context.allocator);
        if (auto read = reader.ReadInput(lod.Value(), input); !read) {
            return read;
        }

        auto key = reader.Key(input);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        out.mesh = target;
        out.sourceLod = lod.Value();
        out.key = key.Value();
        return Result<void>::Success();
    };
    return WithPart(context, names, target, out, resolve);
}

Result<void> BuildReferencedSkeletalMesh(CookContext& context, NamePool& names,
                                         const ReferencedSkeletalMeshInput& target,
                                         StaticMeshBuildResult& out) noexcept {
    using namespace skeletal_mesh_cook_reference;
    const auto build = [&](const PartReader& reader) noexcept -> Result<void> {
        PartInput input(*context.allocator);
        if (auto read = reader.ReadInput(target.sourceLod, input); !read) {
            return read;
        }

        return reader.Build(target.sourceLod, input, out);
    };
    return WithPart(context, names, target.mesh, target, build);
}

} // namespace rocks::mesh_cook
