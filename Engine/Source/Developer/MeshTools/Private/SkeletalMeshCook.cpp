#include <MeshTools/SkeletalMeshCook.h>

#include <AssetCooker/CookBulkSource.h>
#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/SkeletalMeshBakePose.h>
#include <MeshTools/SkeletalMeshSamplingBuild.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshCook.h>
#include <PolyteBuild/PolyteDag.h>
#include <PolyteBuild/PolyteEncode.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>

#include "MeshAssemblyCollect.h"
#include "MeshCookCommon.h"
#include "MeshUvDensityCook.h"
#include "SkeletalMeshClothCook.h"
#include "SkeletalMeshCookAssembly.h"
#include "SkeletalMeshCookPolyte.h"
#include "SkeletalMeshCookPresets.h"
#include "SkeletalMeshLodBuild.h"
#include "SkeletalMeshLodInputs.h"

// 스킨 메시 쿠킹 처리기다(Docs/Design/MeshAnimationAssets 6.7.2절 — MA5b2). 흐름은 정적 처리기
// (StaticMeshCook.cpp)와 같고 같은 단계는 MeshCookCommon.h다.
namespace rocks {
// 유니티 빌드에서 정적 처리기(StaticMeshCook.cpp)의 같은 이름 도우미와 겹치지 않게 파일 전용
// namespace에 둔다.
namespace skeletal_mesh_cook {

using mesh_cook::CookFail;
using mesh_cook::CookWarn;
using mesh_cook::PendingBulkId;
using skeletal_mesh_cloth_cook::ClothCookValues;

// 너겟 값 part 번호다(머리, inverse-bind, 천 계산 값, LOD 0부터의 덩어리 — Docs/Design/
// ClothSimulation 8.10절).
constexpr uint32 PartHeader = 0;
constexpr uint32 PartInverseBind = 1;
constexpr uint32 PartClothValues = 2;
constexpr uint32 PartFirstLod = 3;

constexpr LogCategory LogSkeletalMeshCook{"SkeletalMeshCook"};

// 쿠킹 LOD 하나의 입력이다(원본 LOD 번호, 만드는 방법, 너겟 밖 값, 머티리얼 맵, 원본 LOD의 천
// 바인딩 — 빌드는 읽기 Borrow 밖이라 복사해 둔다). plan의 원본 자료는 메시의 원본 칸을
// 가리킨다(쿠킹 중 메시가 바뀌지 않는다).
struct LodInput {
    explicit LodInput(Allocator& allocator) noexcept
        : plan(allocator), materialMap(allocator), clothBindings(allocator) {
    }

    uint32 sourceLod = 0;
    mesh_cook::SkeletalLodPlan plan;
    // 결과를 줄일 앞 입력의 번호다. MeshNoIndex면 원본을 빌드한다.
    uint32 reduceFrom = MeshNoIndex;
    // 원본을 읽는 입력의 번호다. 자기 원본을 빌드하면 자기 번호다.
    uint32 dataInput = 0;
    float screenSize = 0.0f;
    float lodHysteresis = 0.0f;
    Array<int32> materialMap;
    Array<SkeletalMeshClothBinding> clothBindings;
};

// Polyte 너겟의 지역 키다(Docs/Design/Polyte 8.4절). 쿠킹 LOD 0의 빌드를 정하는 값과 Polyte
// 설정이다.
Result<ContentHash> PolyteLocalKey(const CookContext& context, NamePool& names,
                                   const SkeletalMesh& mesh, const LodInput& input,
                                   Span<const StringView> slots,
                                   const mesh_cook::MeshAssemblyInput& assembly) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, SkeletalMeshPolyteNuggetProcessorId,
                         context.nuggets->ProjectGeneration());
    writer.WriteU32(StaticMeshBuildVersion);
    writer.WriteU32(SkinnedMeshBuildVersion);
    writer.WriteU32(MeshMikkTSpacePatchVersion);
    writer.WriteU32(MeshBuildThresholdVersion);
    writer.WriteList(slots.Size());
    for (StringView slot : slots) {
        writer.WriteString(slot);
    }

    if (auto written = mesh_cook::WriteBonesKey(writer, names, mesh.bones); !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    if (auto written = mesh_cook::WriteSkeletalLodInputKey(writer, context, names, mesh, input.plan,
                                                           input.reduceFrom);
        !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    mesh_cook::WritePolyteKey(writer, mesh.virtualGeometry);
    mesh_cook::WriteMeshAssemblyKey(writer, assembly);
    return writer.Finish();
}

// 지역 키다(6.7.2절 7 — 정적 키 항목 + 스킨 빌드 버전, 메시 본, LOD마다 머티리얼 맵, 천 항목 —
// Docs/Design/ClothSimulation 8.10절). 스켈레톤은 넣지 않는다(6.7.2절 3).
Result<ContentHash> LocalKey(const CookContext& context, NamePool& names, const SkeletalMesh& mesh,
                             Span<const LodInput> inputs, Span<const uint32> sourceLods,
                             Span<const StringView> slots, MeshColorFormat color, bool device,
                             const mesh_cook::MeshAssemblyInput& assembly) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, SkeletalMeshNuggetProcessorId,
                         context.nuggets->ProjectGeneration());
    writer.WriteGuid(TypeIdOf<SkeletalMesh>());
    // 정적 단계(빌드 5.2절·공용 패킹)를 함께 쓰므로 정적 버전도 넣는다.
    writer.WriteU32(StaticMeshBuildVersion);
    writer.WriteU32(SkinnedMeshBuildVersion);
    writer.WriteU32(MeshMikkTSpacePatchVersion);
    writer.WriteU32(MeshBuildThresholdVersion);
    writer.WriteU32(static_cast<uint32>(color));
    writer.WriteBool(device);
    writer.WriteList(slots.Size());
    for (StringView slot : slots) {
        writer.WriteString(slot);
    }

    if (auto written = mesh_cook::WriteBonesKey(writer, names, mesh.bones); !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    writer.WriteList(inputs.Size());
    for (const LodInput& input : inputs) {
        if (auto written = mesh_cook::WriteSkeletalLodInputKey(writer, context, names, mesh,
                                                               input.plan, input.reduceFrom);
            !written) {
            return Result<ContentHash>::Failure(written.Error());
        }

        writer.WriteList(input.materialMap.Size());
        for (const int32 slot : input.materialMap) {
            writer.WriteI64(slot);
        }
    }

    skeletal_mesh_cloth_cook::WriteClothKey(writer, mesh, sourceLods);
    // 조립 메시의 LOD에는 Polyte 설정대로 줄인 부품이 든다(Docs/Design/Polyte 11.6.2절).
    if (!assembly.IsEmpty()) {
        mesh_cook::WritePolyteKey(writer, mesh.virtualGeometry);
        mesh_cook::WriteMeshAssemblyKey(writer, assembly);
    }

    return writer.Finish();
}

// 앞 LOD를 줄이는 입력의 번호를 inputs 안에서 찾는다. 앞 입력은 이미 들어 있다.
void LinkReduction(Span<const LodInput> inputs, LodInput& input) noexcept {
    input.dataInput = static_cast<uint32>(inputs.Size());
    for (usize index = 0; index < inputs.Size(); ++index) {
        if (inputs[index].sourceLod == input.plan.choice.reduceFrom) {
            input.reduceFrom = static_cast<uint32>(index);
            input.dataInput = inputs[index].dataInput;
        }
    }
}

// index번 입력의 결과를 뒤 입력이 줄이는지다.
bool IsReductionBase(Span<const LodInput> inputs, usize index) noexcept {
    for (usize later = index + 1; later < inputs.Size(); ++later) {
        if (inputs[later].reduceFrom == index) {
            return true;
        }
    }

    return false;
}

// 본을 빼는 LOD에 묶인 천이 읽는 본을 모은다(쓰는 본과 기준 본 — 본 번호는 쿠킹 천 값의 것이다).
Result<void> CollectClothBones(const ClothCookValues& cloth, LodInput& input) noexcept {
    if (input.plan.bonesToRemove.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto add = [&](int32 bone) noexcept -> Result<void> {
        return bone < 0 ? Result<void>::Success()
                        : input.plan.clothBones.TryPushBack(static_cast<uint16>(bone));
    };
    for (const SkeletalMeshClothBinding& binding : input.clothBindings) {
        // 범위 밖 번호는 BindClothSections가 알린다.
        if (binding.dataIndex >= cloth.cloths.Size()) {
            continue;
        }

        const ClothingData& data = *cloth.cloths[binding.dataIndex];
        auto added = add(data.referenceBoneIndex);
        for (usize index = 0; added && index < data.usedBoneIndices.Size(); ++index) {
            added = add(data.usedBoneIndices[index]);
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 삼각형이 있는 섹션의 천 바인딩만 out에 담는다. 줄이면서 섹션이 비면 그 바인딩을 빼고 empty가
// 참이다. 줄이지 않는 LOD는 그대로 담는다(빈 섹션은 BindClothSections의 오류다).
Result<void> KeepClothBindings(const LodInput& input, const StaticMeshBuildResult& built,
                               Array<SkeletalMeshClothBinding>& out, bool& empty) noexcept {
    empty = false;
    for (const SkeletalMeshClothBinding& binding : input.clothBindings) {
        if (input.plan.choice.reduces && binding.section < built.sections.Size() &&
            built.sections[binding.section].triangleCount == 0) {
            empty = true;
            continue;
        }

        if (auto pushed = out.TryPushBack(binding); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 쿠킹 LOD 하나의 결과다(빌드·패킹 또는 적중 값 — bytes는 data 덩어리).
struct CookedLod {
    explicit CookedLod(Allocator& allocator) noexcept : lod(allocator), bytes(allocator) {
    }

    SkinnedRenderLod lod;
    Array<uint8> bytes;
};

// 쿠킹 결과 전체다(inverseBind는 본마다 float 16개 byte).
struct CookedMesh {
    explicit CookedMesh(Allocator& allocator) noexcept
        : allocator(&allocator), lods(allocator), warnings(allocator), inverseBind(allocator) {
    }

    Allocator* allocator;
    Array<CookedLod> lods;
    Box<double> box{};
    double sphereRadius = 0.0;
    Array<MeshCookWarning> warnings;
    Array<uint8> inverseBind;
};

// lod의 값을 out에 복사한다(배열 포함 — screenSize·lodHysteresis는 너겟 밖이라 복사하지 않는다).
Result<void> CopyLodShape(const SkinnedRenderLod& source, SkinnedRenderLod& out) noexcept {
    out.vertexCount = source.vertexCount;
    out.data.rawBytes = source.data.rawBytes;
    out.data.bulkId = source.data.bulkId;
    out.positions = source.positions;
    out.tangentBasis = source.tangentBasis;
    out.colors = source.colors;
    out.influencesPerVertex = source.influencesPerVertex;
    out.boneIndices = source.boneIndices;
    out.boneWeights = source.boneWeights;
    out.indexFormat = source.indexFormat;
    out.indices = source.indices;
    if (auto copied = out.texCoords.TryAppend(source.texCoords.View()); !copied) {
        return copied;
    }

    if (auto copied = out.sections.TryAppend(source.sections.View()); !copied) {
        return copied;
    }

    if (auto copied = out.boneMap.TryAppend(source.boneMap.View()); !copied) {
        return copied;
    }

    if (auto copied = out.requiredBones.TryAppend(source.requiredBones.View()); !copied) {
        return copied;
    }

    if (auto copied = out.morphTargets.TryAppend(source.morphTargets.View()); !copied) {
        return copied;
    }

    if (auto copied = out.skinWeightProfiles.TryAppend(source.skinWeightProfiles.View()); !copied) {
        return copied;
    }

    return out.clothSections.TryAppend(source.clothSections.View());
}

// 메시 객체 renderData와 같은 모양의 값(머리 쓰기용 — data는 크기만)을 만든다.
Result<void> ShapeOf(const CookedMesh& cooked, SkeletalMeshRenderData& out) noexcept {
    out.lods.Clear();
    if (auto reserved = out.lods.TryReserve(cooked.lods.Size()); !reserved) {
        return reserved;
    }

    for (const CookedLod& source : cooked.lods) {
        SkinnedRenderLod lod(*cooked.allocator);
        if (auto copied = CopyLodShape(source.lod, lod); !copied) {
            return copied;
        }

        (void)out.lods.TryPushBack(Move(lod));
    }

    out.box = cooked.box;
    out.sphereRadius = cooked.sphereRadius;
    return Result<void>::Success();
}

// 장치 없는 프로파일: stream·data를 비운다(섹션·정점 수·bounds·bone map·필요 본·이름·천 섹션
// 값은 남는다 — 6.7.1절 7, Docs/Design/ClothSimulation 7.7.4절).
void StripStreams(SkinnedRenderLod& lod) noexcept {
    lod.data = BulkDataRef{};
    lod.positions = MeshRenderStream{};
    lod.tangentBasis = MeshRenderStream{};
    lod.colors = MeshRenderStream{};
    lod.indices = MeshRenderStream{};
    lod.indexFormat = 0;
    lod.texCoords.Clear();
    lod.influencesPerVertex = 0;
    lod.boneIndices = MeshRenderStream{};
    lod.boneWeights = MeshRenderStream{};
    for (SkinWeightProfileRenderLod& profile : lod.skinWeightProfiles) {
        profile.boneIndices = MeshRenderStream{};
        profile.boneWeights = MeshRenderStream{};
    }

    for (SkinnedMorphTarget& target : lod.morphTargets) {
        target.deltaCount = 0;
        target.deltas = MeshRenderStream{};
    }

    for (SkinnedClothSection& cloth : lod.clothSections) {
        cloth.mappings = MeshRenderStream{};
    }
}

// inverse-bind 행렬을 float 16개(행 우선, little-endian)로 쓴다(6.7.1절 6).
Result<void> InverseBindBytes(Span<const Mat4d> matrices, Array<uint8>& out) noexcept {
    out.Clear();
    ByteWriter writer(out);
    for (const Mat4d& matrix : matrices) {
        for (const double value : matrix.m) {
            writer.WriteF32LE(static_cast<float>(value));
        }
    }

    return writer.Status();
}

// 원본 속성 이름에서 접두를 뗀 Name이다(프로필·morph 이름 — 6.7.2절 7).
Result<Name> SuffixName(NamePool& names, const MeshSource& source, uint32 attribute,
                        StringView prefix) noexcept {
    const StringView name = source.AttributeInfo(attribute).name;
    return names.TryIntern(
        StringView(name.Data() + prefix.ByteCount(), name.ByteCount() - prefix.ByteCount()));
}

Result<void> BuildNames(NamePool& names, const MeshSource& source,
                        const SkinnedMeshBuildResult& built, Array<Name>& profiles,
                        Array<Name>& morphs) noexcept {
    for (const SkinWeightProfileBuild& profile : built.profiles) {
        auto name = SuffixName(names, source, profile.sourceAttribute,
                               MeshAttributeName::SkinWeightsPrefix);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto pushed = profiles.TryPushBack(name.Value()); !pushed) {
            return pushed;
        }
    }

    for (const MorphTargetBuild& target : built.morphTargets) {
        auto name = target.positionAttribute != MeshNoAttribute
                        ? SuffixName(names, source, target.positionAttribute,
                                     MeshAttributeName::MorphPrefix)
                        : SuffixName(names, source, target.normalAttribute,
                                     MeshAttributeName::MorphNormalPrefix);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto pushed = morphs.TryPushBack(name.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 적중 값을 받아들일 수 있으면 cooked에 채운다(6.7.2절 7 — 아니면 false). 천 계산 값(part 2)은
// cloth에 읽고, 검증은 쿠킹 천 값으로 한다(Docs/Design/ClothSimulation 8.9절 5·8.10절). false면
// cloth의 비싼 칸이 읽다 만 값일 수 있다(다시 빌드가 덮는다). 오류는 할당 실패뿐이다.
Result<bool> AcceptHit(const NuggetCacheGetResult& got, usize lodCount, usize boneCount,
                       ClothCookValues& cloth, bool device, NamePool& names, Allocator& allocator,
                       CookedMesh& cooked) noexcept {
    const usize parts = PartFirstLod + (device ? lodCount : 0);
    // inverse-bind는 LOD 0 빌드의 결과라 LOD가 없는 빈 메시는 0 byte다(6.7.2절).
    const usize inverseBindBytes = lodCount == 0 ? 0 : boneCount * SkinnedInverseBindMatrixBytes;
    if (got.values.Size() != parts || got.values[0].id != NuggetSccValueId(0, PartHeader) ||
        got.values[1].id != NuggetSccValueId(0, PartInverseBind) ||
        got.values[1].bytes.Size() != inverseBindBytes ||
        got.values[PartClothValues].id != NuggetSccValueId(0, PartClothValues)) {
        return Result<bool>::Success(false);
    }

    if (auto read = skeletal_mesh_cloth_cook::ReadClothPart(
            got.values[PartClothValues].bytes.View(), cloth);
        !read) {
        return read.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(read.Error())
                                                      : Result<bool>::Success(false);
    }

    if (!skeletal_mesh_cloth_cook::ValidateClothValues(cloth, boneCount, lodCount, nullptr)) {
        return Result<bool>::Success(false);
    }

    SkeletalMeshRenderData shape(allocator);
    Array<MeshCookWarning> warnings(allocator);
    if (auto read =
            ReadSkeletalMeshNuggetHeader(got.values[0].bytes.View(), names, shape, warnings);
        !read) {
        return read.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(read.Error())
                                                      : Result<bool>::Success(false);
    }

    if (shape.lods.Size() != lodCount) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; device && index < lodCount; ++index) {
        SkinnedRenderLod& lod = shape.lods[index];
        const NuggetValue& value = got.values[PartFirstLod + index];
        if (value.id != NuggetSccValueId(0, static_cast<uint32>(PartFirstLod + index)) ||
            value.bytes.Size() != lod.data.rawBytes) {
            return Result<bool>::Success(false);
        }

        // 검증이 data를 "있음"으로 보게 임시 id를 둔다(채우기가 실제 ref로 바꾼다).
        lod.data.bulkId = PendingBulkId;
    }

    if (!ValidateSkeletalMeshRenderData(shape, boneCount, cloth.views.View())) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < lodCount; ++index) {
        const Span<const uint8> bytes =
            device ? got.values[PartFirstLod + index].bytes.View() : Span<const uint8>{};
        if (!ValidateSkinnedRenderLodBulk(shape.lods[index], static_cast<uint32>(index),
                                          cloth.views.View(), bytes)) {
            return Result<bool>::Success(false);
        }
    }

    cooked.lods.Clear();
    if (auto reserved = cooked.lods.TryReserve(lodCount); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (usize index = 0; index < lodCount; ++index) {
        CookedLod lod(allocator);
        lod.lod = Move(shape.lods[index]);
        if (device) {
            if (auto copied = lod.bytes.TryAppend(got.values[PartFirstLod + index].bytes.View());
                !copied) {
                return Result<bool>::Failure(copied.Error());
            }
        }

        (void)cooked.lods.TryPushBack(Move(lod));
    }

    if (auto copied = cooked.inverseBind.TryAppend(got.values[1].bytes.View()); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    cooked.box = shape.box;
    cooked.sphereRadius = shape.sphereRadius;
    cooked.warnings = Move(warnings);
    return Result<bool>::Success(true);
}

bool SameBytes(Span<const uint8> a, Span<const uint8> b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

// 두 결과가 같은지다(verify — 머리·inverse-bind·LOD byte).
bool SameCooked(Span<const uint8> leftHeader, const CookedMesh& left, Span<const uint8> rightHeader,
                const CookedMesh& right) noexcept {
    if (!SameBytes(leftHeader, rightHeader) || left.lods.Size() != right.lods.Size() ||
        !SameBytes(left.inverseBind.View(), right.inverseBind.View())) {
        return false;
    }

    for (usize index = 0; index < left.lods.Size(); ++index) {
        if (!SameBytes(left.lods[index].bytes.View(), right.lods[index].bytes.View())) {
            return false;
        }
    }

    return true;
}

// 맞바꾼 천 칸을 되돌리지 못했음을 알린다(swapped가 nullptr면 맞바꾸지 않았으므로 알릴 것이 없다).
// 객체에 쿠킹 천 값이 남고 원본 천 값은 사라진다(ClothSimulation 8.9절 6).
void ReportClothRestoreLost(const ClothCookValues* swapped, ErrorCode error) noexcept {
    if (swapped == nullptr) {
        return;
    }

    Log::Error(
        LogSkeletalMeshCook,
        "The cloth fields of the editor skeletal mesh could not be restored after the cook "
        "({Error}); the object keeps the cooked cloth values and its source cloth values are "
        "lost",
        ErrorCodeName(error));
}

// 에디터 객체의 renderData·플랫폼 값·천 칸을 되돌린다(할당하지 않는다 — 에디터 패키지의
// renderData는 늘 비어 있다). swapped는 쓰기 전에 맞바꾼 쿠킹 천 값이다(없으면 nullptr — 다시
// 맞바꾸면 제자리다). 천 칸을 되돌리지 못하면 원본 천 값(원본 LOD 번호의 lodMap·정규화 전
// boneData 등)을 잃으므로 Error 로그로 알린다.
Result<void> Restore(ObjectRegistry& registry, const ObjectAccessContext& access,
                     ObjectHandle handle, PerPlatformInt32& savedMinLod, ClothCookValues* swapped,
                     Span<MeshUvDensity> densities) noexcept {
    auto borrowed = registry.ResolveForWrite<SkeletalMesh>(access, handle);
    if (!borrowed) {
        ReportClothRestoreLost(swapped, borrowed.Error());
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        ReportClothRestoreLost(swapped, value.Error());
        return Result<void>::Failure(value.Error());
    }

    SkeletalMesh& mesh = *value.Value();
    SkeletalMeshRenderData empty(mesh.renderData.lods.GetAllocator());
    mesh.renderData = Move(empty);
    mesh.polyte.Reset();
    mesh.minLod = Move(savedMinLod);
    mesh_cook::SwapSlotUvDensities(mesh.materialSlots, densities);
    if (swapped != nullptr) {
        if (auto restored = skeletal_mesh_cloth_cook::SwapClothValues(mesh, *swapped); !restored) {
            ReportClothRestoreLost(swapped, restored.Error());
            return restored;
        }
    }

    return Result<void>::Success();
}

} // namespace skeletal_mesh_cook

Result<void> SkeletalMeshCookProcessor::Cook(CookContext& context) const noexcept {
    using namespace skeletal_mesh_cook;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;

    // 1. 대표 에셋과 타입.
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return CookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return CookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<SkeletalMesh>()) {
        return CookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    // 2. LOD 설정 에셋의 값(6.9.3절 4).
    CookPresets presets(context, asset.Value());
    if (auto applied = presets.Apply(); !applied) {
        return applied;
    }

    Result<void> cooked = CookMesh(context, asset.Value());
    Result<void> restored = presets.Restore();
    if (cooked && !restored) {
        return CookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return cooked;
}

Result<void> SkeletalMeshCookProcessor::CookMesh(CookContext& context,
                                                 ObjectHandle asset) const noexcept {
    using namespace skeletal_mesh_cook;
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    const AssetId assetId = context.entry->id;
    NamePool* names = registry.Names();
    if (names == nullptr || context.bulkSource == nullptr) {
        return CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    auto found = names->TryFind(context.profile->id.View());
    const Name profileName = found ? found.Value() : Name{};
    const MeshColorFormat color = StaticMeshColorFormat(*context.profile);
    const bool device = StaticMeshProfileHasDevice(*context.profile);

    // 3. 뺀 본의 pose. 클립 패키지를 열 수 있어 메시를 빌리기 전에 읽는다(6.8.7절 7).
    SkeletalMeshBakePoseInput bakeInput;
    bakeInput.registry = &registry;
    bakeInput.access = &access;
    bakeInput.mesh = asset;
    bakeInput.asset = assetId;
    bakeInput.package = context.package;
    bakeInput.bulk = context.bulkSource;
    bakeInput.dependencies = context.dependencies;
    SkeletalMeshBakePoses bakePoses(allocator);
    if (auto read = ReadSkeletalMeshBakePoses(bakeInput, bakePoses, context.failure); !read) {
        return read;
    }

    // 3b. 조립 메시의 부품과 붙임(Docs/Design/Polyte 11.6절). 부품의 패키지를 열 수 있다.
    mesh_cook::MeshAssemblyInput assembly(allocator);
    if (auto collected =
            mesh_cook::CollectMeshAssembly(context, *names, profileName, asset, assembly);
        !collected) {
        return collected;
    }

    const bool assembled = !assembly.IsEmpty();

    // 4. 본 계층·LOD 입력·키·조회·(미적중이면) 원본 로드 — 읽기 Borrow 안.
    Array<LodInput> inputs(allocator);
    Array<uint32> sourceLods(allocator);
    ClothCookValues cloth(allocator);
    Array<MeshCookWarning> selection(allocator);
    Array<NameLease> slotLeases(allocator);
    Array<StringView> slots(allocator);
    Array<MeshSource> sources(allocator);
    Array<Array<MeshBuildSectionInfo>> buildSections(allocator);
    Array<Array<MeshSectionInfo>> packSections(allocator);
    BoneHierarchy bones(allocator);
    PerPlatformInt32 savedMinLod(allocator);
    int32 minLod = 0;
    NuggetCache* nuggets = context.nuggets;
    ContentHash sccKey{};
    VirtualGeometrySettings polyteSettings;
    ContentHash polyteKey{};
    NuggetCacheGetResult got(allocator);
    CookedMesh hitMesh(allocator);
    bool hit = false;
    {
        auto borrowed = registry.Resolve<SkeletalMesh>(access, asset);
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        const SkeletalMesh& mesh = *value.Value();
        if (mesh.sourceLods.Size() > SkeletalMeshMaxLods) {
            return CookFail(context, AssetDiagnosticCode::InvalidSetting,
                            ErrorCode::InvalidArgument, mesh.sourceLods.Size());
        }

        SkeletonDiagnostic skeleton;
        if (auto valid = ValidateBoneHierarchy(mesh.bones, allocator, &skeleton); !valid) {
            return CookFail(context,
                            valid.Error() == ErrorCode::OutOfMemory
                                ? AssetDiagnosticCode::None
                                : AssetDiagnosticCode::InvalidSkeletonData,
                            valid.Error(), skeleton.index);
        }

        if (auto copied = mesh_cook::CopyBones(mesh.bones, bones); !copied) {
            return CookFail(context, AssetDiagnosticCode::None, copied.Error());
        }

        polyteSettings = mesh.virtualGeometry;
        minLod = mesh.minLod.Resolve(profileName);
        for (uint32 index = 0; index < mesh.sourceLods.Size(); ++index) {
            const SkeletalMeshSourceLod& lod = mesh.sourceLods[index];
            LodInput input(allocator);
            input.sourceLod = index;
            input.screenSize = lod.screenSize.Resolve(profileName);
            input.lodHysteresis = lod.lodHysteresis;
            if (auto copied = input.materialMap.TryAppend(lod.lodMaterialMap.View()); !copied) {
                return CookFail(context, AssetDiagnosticCode::None, copied.Error());
            }

            if (auto copied = input.clothBindings.TryAppend(lod.clothBindings.View()); !copied) {
                return CookFail(context, AssetDiagnosticCode::None, copied.Error());
            }

            if (auto read = mesh_cook::ReadSkeletalLodPlan(mesh, index, input.plan); !read) {
                return CookFail(context, AssetDiagnosticCode::None, read.Error());
            }

            if (auto copied = input.plan.bakePose.TryAppend(bakePoses.PoseOf(index)); !copied) {
                return CookFail(context, AssetDiagnosticCode::None, copied.Error());
            }

            LinkReduction(inputs.View(), input);
            const SkeletalLodBuildChoice& choice = input.plan.choice;
            if (!choice.IsCooked() || choice.replacedBase) {
                // 뺀 LOD와 축소 기준을 LOD 0으로 바꾼 LOD의 경고다(쿠킹 LOD 번호 — 뺀 LOD는 다음
                // 쿠킹 LOD).
                const MeshCookWarning warning{AssetDiagnosticCode::UnsupportedSetting,
                                              static_cast<uint32>(inputs.Size())};
                if (!selection.TryPushBack(warning)) {
                    return CookFail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
                }

                if (!choice.IsCooked()) {
                    continue;
                }
            }

            // 굽지 못한 LOD다(클립의 스켈레톤이 메시와 다르다 — 6.8.7절 3).
            if (index < bakePoses.lods.Size() && bakePoses.lods[index].mismatched) {
                if (auto pushed = selection.TryPushBack(MeshCookWarning{
                        AssetDiagnosticCode::SkeletonMismatch, static_cast<uint32>(inputs.Size())});
                    !pushed) {
                    return CookFail(context, AssetDiagnosticCode::None, pushed.Error());
                }
            }

            if (auto pushed = inputs.TryPushBack(Move(input)); !pushed) {
                return CookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        // 원본 LOD가 하나도 없는 조립 메시는 부품만의 LOD 하나로 쿠킹한다.
        if (assembled && mesh.sourceLods.IsEmpty()) {
            LodInput input(allocator);
            input.plan.choice.emptyBase = true;
            input.screenSize = 1.0f;
            if (auto pushed = inputs.TryPushBack(Move(input)); !pushed) {
                return CookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        if (assembly.trimmedInfluences) {
            if (auto pushed = selection.TryPushBack(
                    MeshCookWarning{AssetDiagnosticCode::InfluencesTrimmed, 0});
                !pushed) {
                return CookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        // 빈 메시(원본 LOD 0개)는 LOD 없이 쿠킹한다(아래 EmptyMesh 경고 — 6.7.2절).
        if (inputs.IsEmpty() && !mesh.sourceLods.IsEmpty()) {
            return CookFail(context, AssetDiagnosticCode::InvalidSource,
                            ErrorCode::InvalidArgument);
        }

        // 마지막 LOD를 뺀 경고는 마지막 쿠킹 LOD에 둔다(빈 메시는 경고도 없다).
        for (MeshCookWarning& warning : selection) {
            if (warning.lod >= inputs.Size()) {
                warning.lod = static_cast<uint32>(inputs.Size() - 1);
            }
        }

        if (auto reserved = sourceLods.TryReserve(inputs.Size()); !reserved) {
            return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        for (const LodInput& input : inputs) {
            (void)sourceLods.TryPushBack(input.sourceLod);
        }

        // 쿠킹 천 값은 적중이어도 매번 만든다(객체 값이라 싸다 — ClothSimulation 8.9절 1).
        if (auto prepared = skeletal_mesh_cloth_cook::PrepareClothValues(context, mesh,
                                                                         sourceLods.View(), cloth);
            !prepared) {
            return prepared;
        }

        for (LodInput& input : inputs) {
            if (auto collected = CollectClothBones(cloth, input); !collected) {
                return CookFail(context, AssetDiagnosticCode::None, collected.Error());
            }
        }

        if (auto acquired =
                mesh_cook::AcquireSlotNames(*names, mesh.materialSlots, slotLeases, slots);
            !acquired) {
            return CookFail(context, AssetDiagnosticCode::None, acquired.Error());
        }

        for (const LodInput& input : inputs) {
            Array<MeshBuildSectionInfo> build(allocator);
            Array<MeshSectionInfo> pack(allocator);
            if (auto chosen =
                    mesh_cook::ChooseSections(mesh.sectionInfo.View(), input.plan.choice.sectionLod,
                                              input.plan.choice.SectionCount(), build, pack);
                !chosen) {
                return CookFail(context, AssetDiagnosticCode::None, chosen.Error());
            }

            if (!buildSections.TryPushBack(Move(build)) || !packSections.TryPushBack(Move(pack))) {
                return CookFail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
            }
        }

        if (nuggets != nullptr) {
            auto localKey = LocalKey(context, *names, mesh, inputs.View(), sourceLods.View(),
                                     slots.View(), color, device, assembly);
            if (!localKey) {
                return CookFail(context, AssetDiagnosticCode::None, localKey.Error());
            }

            if (!inputs.IsEmpty() && mesh_cook::CooksMeshPolyte(*context.profile, polyteSettings)) {
                auto made =
                    PolyteLocalKey(context, *names, mesh, inputs[0], slots.View(), assembly);
                if (!made) {
                    return CookFail(context, AssetDiagnosticCode::None, made.Error());
                }

                polyteKey = made.Value();
            }

            const NuggetSccMember member{assetId, localKey.Value()};
            auto key = NuggetSccKey(allocator, Span<const NuggetSccMember>(&member, 1), {});
            if (!key) {
                return CookFail(context, AssetDiagnosticCode::None, key.Error());
            }

            sccKey = key.Value();
            lastKey_ = sccKey;
            got = nuggets->GetSccMember(NuggetBucketMesh, sccKey, assetId);
            if (got.failed && nuggets->IsRequired()) {
                return CookFail(context, AssetDiagnosticCode::None,
                                got.error != ErrorCode::None ? got.error : ErrorCode::IoError);
            }

            if (got.status == NuggetStatus::Hit) {
                auto accepted = AcceptHit(got, inputs.Size(), bones.bones.Size(), cloth, device,
                                          *names, allocator, hitMesh);
                if (!accepted) {
                    return CookFail(context, AssetDiagnosticCode::None, accepted.Error());
                }

                hit = accepted.Value();
                if (!hit) {
                    auto rejected = nuggets->Reject(NuggetBucketMesh, sccKey, got.digest);
                    if (!rejected && nuggets->IsRequired()) {
                        return CookFail(context, AssetDiagnosticCode::None, rejected.Error());
                    }
                }
            }
        }

        // 미적중이거나 verify면 원본을 읽는다(적중이면 원본 bulk를 읽지 않는다).
        if (!hit || context.verifyNuggets) {
            if (auto reserved = sources.TryReserve(inputs.Size()); !reserved) {
                return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
            }

            for (const LodInput& input : inputs) {
                MeshSource source(allocator);
                MeshDiagnostic failure;
                // 앞 입력을 줄이거나 바탕이 비었으면 원본을 읽지 않는다.
                auto loaded = input.reduceFrom != MeshNoIndex || input.plan.choice.emptyBase
                                  ? Result<void>::Success()
                                  : source.Load(*input.plan.choice.data, *context.bulkSource,
                                                *names, &failure);
                if (!loaded) {
                    return CookFail(context, AssetDiagnosticCode::InvalidSource, loaded.Error(),
                                    input.sourceLod);
                }

                (void)sources.TryPushBack(Move(source));
            }
        }
    }

    // 5. 미적중이거나 verify면 빌드·패킹한다.
    CookedMesh builtMesh(allocator);
    Array<uint8> builtHeader(allocator);
    Array<uint8> builtCloth(allocator);
    const bool rebuild = !hit || context.verifyNuggets;
    const bool cooksPolyte = mesh_cook::CooksMeshPolyte(*context.profile, polyteSettings);
    // 뒤 입력이 줄일 결과와 Polyte가 읽을 LOD 0의 결과다(그 밖은 빈다). 빌드하지 않으면 비어 있다.
    Array<SkinnedMeshBuildResult> bases(allocator);
    mesh_cook::SkeletalMeshAssemblyBuild assemblyBuild(allocator);
    if (rebuild) {
        if (auto reserved = builtMesh.lods.TryReserve(inputs.Size()); !reserved) {
            return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        // 천의 비싼 계산(tether·자기 충돌·전환 — 적중 판정이 읽다 만 값과 퇴화 여부를 덮는다).
        if (auto computed = skeletal_mesh_cloth_cook::ComputeClothExpensive(context, cloth);
            !computed) {
            return computed;
        }

        if (auto reserved = bases.TryReserve(inputs.Size()); !reserved) {
            return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        for (usize index = 0; index < inputs.Size(); ++index) {
            const LodInput& input = inputs[index];
            mesh_cook::SkeletalLodBuildArgs build;
            build.plan = &input.plan;
            build.bones = &bones;
            build.source = &sources[index];
            build.base = input.reduceFrom != MeshNoIndex ? &bases[input.reduceFrom] : nullptr;
            build.slotNames = slots.View();
            build.sectionInfo = buildSections[index].View();
            build.scratch = &allocator;
            SkinnedMeshBuildResult built(allocator);
            MeshDiagnostic failure;
            ++builds_;
            if (auto done = mesh_cook::BuildSkeletalLod(build, built, &failure); !done) {
                return CookFail(context, failure.code, done.Error(), index);
            }

            for (const MeshDiagnostic& warning : built.mesh.warnings) {
                if (auto pushed = builtMesh.warnings.TryPushBack(
                        MeshCookWarning{warning.code, static_cast<uint32>(index)});
                    !pushed) {
                    return CookFail(context, AssetDiagnosticCode::None, pushed.Error());
                }
            }

            // 조립 메시의 LOD 0에는 부품을 붙인다. 뒤 LOD는 부품을 더 자세히 붙인 것을 줄인다.
            mesh_cook::SkinnedAssemblyLods assemblyLods(allocator);
            const bool attaches = index == 0 && assembled;
            if (attaches) {
                mesh_cook::SkeletalMeshAssemblyArgs args;
                args.assembly = &assembly;
                args.bones = &bones;
                args.plan = &input.plan;
                args.settings = &polyteSettings;
                args.base = &built;
                if (auto made = mesh_cook::BuildSkeletalMeshAssembly(context, *names, args,
                                                                     assemblyBuild, assemblyLods);
                    !made) {
                    return made;
                }

                built = Move(assemblyLods.lod0);
            }

            Array<Name> profileNames(allocator);
            Array<Name> morphNames(allocator);
            if (auto named =
                    BuildNames(*names, sources[input.dataInput], built, profileNames, morphNames);
                !named) {
                return CookFail(context, AssetDiagnosticCode::None, named.Error());
            }

            // 천 섹션 바인딩과 렌더 매핑(ClothSimulation 8.9절 3).
            Array<SkeletalMeshClothBinding> clothBindings(allocator);
            bool emptyCloth = false;
            if (auto kept = KeepClothBindings(input, built.mesh, clothBindings, emptyCloth);
                !kept) {
                return CookFail(context, AssetDiagnosticCode::None, kept.Error());
            }

            if (emptyCloth) {
                if (auto pushed = builtMesh.warnings.TryPushBack(MeshCookWarning{
                        AssetDiagnosticCode::UnsupportedSetting, static_cast<uint32>(index)});
                    !pushed) {
                    return CookFail(context, AssetDiagnosticCode::None, pushed.Error());
                }
            }

            Array<Array<ClothRenderMapping>> clothMappings(allocator);
            Array<SkinnedClothSectionPack> clothPacks(allocator);
            if (auto bound = skeletal_mesh_cloth_cook::BindClothSections(
                    context, clothBindings.View(), static_cast<uint32>(index), built.mesh, cloth,
                    clothMappings, clothPacks);
                !bound) {
                return bound;
            }

            // 부품의 섹션은 이미 이 메시의 슬롯을 쓰므로 LOD의 맵은 바탕의 섹션에만 듣는다.
            Span<const int32> materialMap = input.materialMap.View();
            if (assembled) {
                materialMap = materialMap.Left(
                    math::Min(materialMap.Size(), usize{input.plan.choice.SectionCount()}));
            }

            CookedLod lod(allocator);
            if (auto packed = PackSkinnedMeshLod(
                    built, input.plan.choice.settings, packSections[index].View(), materialMap,
                    static_cast<uint32>(slots.Size()), color, profileNames.View(),
                    morphNames.View(), clothPacks.View(), lod.bytes, lod.lod);
                !packed) {
                return CookFail(context, AssetDiagnosticCode::None, packed.Error(), index);
            }

            lod.lod.data.rawBytes = lod.bytes.Size();
            lod.lod.data.bulkId = PendingBulkId;
            if (!device) {
                StripStreams(lod.lod);
                lod.bytes.Clear();
            }

            if (index == 0) {
                builtMesh.box = Box<double>(built.mesh.bounds.boxMin, built.mesh.bounds.boxMax);
                builtMesh.sphereRadius = built.mesh.bounds.sphereRadius;
                // inverse-bind는 본 계층만의 함수라 LOD마다 같다(6.5절 12).
                if (auto bound =
                        InverseBindBytes(built.inverseBindMatrices.View(), builtMesh.inverseBind);
                    !bound) {
                    return CookFail(context, AssetDiagnosticCode::None, bound.Error());
                }
            }

            (void)builtMesh.lods.TryPushBack(Move(lod));
            const bool kept = IsReductionBase(inputs.View(), index) || (index == 0 && cooksPolyte);
            SkinnedMeshBuildResult& base = attaches ? assemblyLods.expanded : built;
            (void)bases.TryPushBack(kept ? Move(base) : SkinnedMeshBuildResult(allocator));
        }

        SkeletalMeshRenderData shape(allocator);
        if (auto shaped = ShapeOf(builtMesh, shape); !shaped) {
            return CookFail(context, AssetDiagnosticCode::None, shaped.Error());
        }

        if (auto written = WriteSkeletalMeshNuggetHeader(shape, builtMesh.warnings.View(), *names,
                                                         builtHeader);
            !written) {
            // 머리 상한(프로필·morph·본 목록 수) 위반은 설정 문제다(할당 실패는 진단 없음).
            return CookFail(context,
                            written.Error() == ErrorCode::InvalidArgument
                                ? AssetDiagnosticCode::InvalidSetting
                                : AssetDiagnosticCode::None,
                            written.Error());
        }

        if (auto written = skeletal_mesh_cloth_cook::WriteClothPart(cloth, builtCloth); !written) {
            return CookFail(context, AssetDiagnosticCode::None, written.Error());
        }

        // 저장 전에 쿠킹 계산·패킹 결과를 로드 검증으로 본다(ClothSimulation 8.9절 5 — 위반은
        // 쿠킹 버그라 진단 None, detail = 위반 위치).
        MeshDiagnostic invalid;
        if (auto valid = skeletal_mesh_cloth_cook::ValidateClothValues(
                cloth, bones.bones.Size(), builtMesh.lods.Size(), &invalid);
            !valid) {
            return CookFail(context, AssetDiagnosticCode::None, valid.Error(), invalid.index);
        }

        if (auto valid = ValidateSkeletalMeshRenderData(shape, bones.bones.Size(),
                                                        cloth.views.View(), &invalid);
            !valid) {
            return CookFail(context, AssetDiagnosticCode::None, valid.Error(), invalid.index);
        }

        for (usize index = 0; index < builtMesh.lods.Size(); ++index) {
            if (auto valid = ValidateSkinnedRenderLodBulk(
                    shape.lods[index], static_cast<uint32>(index), cloth.views.View(),
                    builtMesh.lods[index].bytes.View(), &invalid);
                !valid) {
                return CookFail(context, AssetDiagnosticCode::None, valid.Error(), invalid.index);
            }
        }

        if (hit &&
            (!SameCooked(got.values[0].bytes.View(), hitMesh, builtHeader.View(), builtMesh) ||
             !SameBytes(got.values[PartClothValues].bytes.View(), builtCloth.View()))) {
            return CookFail(context, AssetDiagnosticCode::NuggetMismatch,
                            ErrorCode::InvalidArgument);
        }
    }

    CookedMesh& cooked = rebuild ? builtMesh : hitMesh;

    // 6. 경고(쿠킹 LOD 순서 — LOD마다 입력 선택 경고, 그다음 빌드 경고).
    if (auto warned = mesh_cook::ReportWarnings(context, static_cast<uint32>(cooked.lods.Size()),
                                                selection.View(), cooked.warnings.View());
        !warned) {
        return warned;
    }

    // 빈 메시 경고 하나다(적중도 같다 — 6.7.2절).
    if (cooked.lods.IsEmpty()) {
        if (auto warned = CookWarn(context, AssetDiagnosticCode::EmptyMesh, 0); !warned) {
            return CookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    // 천 경고는 메시 경고 다음, 천 번호 순서다(ClothSimulation 8.9절 7).
    if (auto warned = skeletal_mesh_cloth_cook::ReportClothWarnings(context, cloth); !warned) {
        return warned;
    }

    // 6b. Polyte(Docs/Design/Polyte 8.4절). LOD 0에서만 만들고 LOD는 그대로 둔다.
    mesh_cook::CookedPolyte polyte(allocator);
    if (cooksPolyte && !cooked.lods.IsEmpty()) {
        mesh_cook::SkinnedPolyteCookInput input;
        input.mesh = asset;
        input.sourceLod = inputs[0].sourceLod;
        input.settings = polyteSettings;
        input.key = nuggets != nullptr ? &polyteKey : nullptr;
        input.built = bases.IsEmpty() ? nullptr : &bases[0];
        input.bones = &bones;
        input.plan = &inputs[0].plan;
        input.sections = buildSections[0].View();
        input.slotNames = slots.View();
        input.lod = &cooked.lods[0].lod;
        input.assembly = assembled ? &assembly : nullptr;
        input.assemblyBuild = assembled && rebuild ? &assemblyBuild : nullptr;
        if (auto made =
                mesh_cook::CookSkinnedMeshPolyte(context, *names, input, polyte, polyteBuilds_);
            !made) {
            return made;
        }
    }

    // 7. renderData·inverse-bind·플랫폼 값·쿠킹 천 값을 채우고 쓰고, 성공·실패 모두 되돌린다. 화면
    // 크기는 LOD 정보 값이다(자동 계산 없음 — 6.7.2절 2). 천 칸은 맞바꾸고 되돌릴 때 다시
    // 맞바꾼다(ClothSimulation 8.9절 6).
    CookChainedBulkSource bulk(allocator, context.bulkSource);
    Array<MeshUvDensity> densities(allocator);
    Result<void> filled = Result<void>::Success();
    AssetDiagnosticCode fillCode = AssetDiagnosticCode::None;
    Array<uint32> warnedRegions(allocator);
    ClothCookValues* swapped = nullptr;
    {
        auto borrowed = registry.ResolveForWrite<SkeletalMesh>(access, asset);
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        SkeletalMesh& mesh = *value.Value();
        if (auto exchanged = skeletal_mesh_cloth_cook::SwapClothValues(mesh, cloth); !exchanged) {
            return CookFail(context, AssetDiagnosticCode::None, exchanged.Error());
        }

        swapped = &cloth;
        // 슬롯의 UV 밀도다(정적 메시와 같다 — Docs/Design/TextureStreaming 5.7.1절).
        if (device) {
            mesh_cook::UvDensityLod uvLods[SkeletalMeshMaxLods];
            for (usize index = 0; index < cooked.lods.Size(); ++index) {
                uvLods[index] = mesh_cook::UvDensityLod::Of(cooked.lods[index].lod,
                                                            cooked.lods[index].bytes.View());
            }

            filled = mesh_cook::MeasureSlotUvDensities(
                Span<const mesh_cook::UvDensityLod>(uvLods, cooked.lods.Size()), mesh.materialSlots,
                densities);
            mesh_cook::SwapSlotUvDensities(mesh.materialSlots, densities.View());
        }

        // 덮어쓴 값의 표까지 옮겨 둔다. 표가 남으면 패키지 쓰기가 쿠킹 LOD 번호로 옮긴 값 대신 원본
        // LOD 번호의 값을 다시 고른다(PerPlatformResolver).
        savedMinLod = Move(mesh.minLod);
        mesh.minLod.defaultValue = mesh_cook::MapLod(inputs.View(), minLod);
        SkeletalMeshRenderData& data = mesh.renderData;
        data.lods.Clear();
        data.box = cooked.box;
        data.sphereRadius = cooked.sphereRadius;
        if (filled) {
            filled = data.lods.TryReserve(cooked.lods.Size());
        }

        for (usize index = 0; filled && index < cooked.lods.Size(); ++index) {
            CookedLod& source = cooked.lods[index];
            SkinnedRenderLod lod = Move(source.lod);
            lod.screenSize = inputs[index].screenSize;
            lod.lodHysteresis = inputs[index].lodHysteresis;
            if (device) {
                auto added = bulk.Add(source.bytes.View());
                if (!added) {
                    filled = Result<void>::Failure(added.Error());
                    break;
                }

                lod.data = added.Value();
            } else {
                lod.data = BulkDataRef{};
            }

            (void)data.lods.TryPushBack(Move(lod));
        }

        // 표본 표·영역은 쿠킹 LOD byte로 만든다(Docs/Design/Plume 9.21.7절 — 캐시 적중도 같은
        // byte라 너겟 형식은 그대로다. 장치 없는 프로파일은 byte가 없어 표·영역도 없다).
        // 천 값은 위에서 맞바꿨다 — cloth.views는 이제 편집 원본(원본 LOD 번호 lodMap)을 가리키므로
        // 렌더 LOD 번호로 옮긴 쿠킹 값(mesh.clothing)을 넘긴다.
        if (filled && device) {
            Array<Span<const uint8>> lodBytes(allocator);
            Array<const ClothingData*> clothing(allocator);
            filled = lodBytes.TryReserve(cooked.lods.Size());
            if (filled) {
                filled = clothing.TryReserve(mesh.clothing.Size());
            }

            for (usize index = 0; filled && index < cooked.lods.Size(); ++index) {
                (void)lodBytes.TryPushBack(cooked.lods[index].bytes.View());
            }

            for (usize index = 0; filled && index < mesh.clothing.Size(); ++index) {
                (void)clothing.TryPushBack(&mesh.clothing[index]);
            }

            if (filled) {
                filled = BuildSkeletalMeshSampling(mesh, sourceLods.View(), lodBytes.View(),
                                                   clothing.View(), allocator, data, warnedRegions);
                // 넓이가 float 범위를 넘는 위치는 메시 내용 탓이다.
                if (!filled && filled.Error() == ErrorCode::InvalidArgument) {
                    fillCode = AssetDiagnosticCode::InvalidMeshData;
                }
            }
        }

        // LOD가 없으면 inverse-bind도 없다(null ref — ValidateSkeletalMesh).
        if (filled && !cooked.inverseBind.IsEmpty()) {
            auto added = bulk.Add(cooked.inverseBind.View());
            if (added) {
                data.inverseBindMatrices = added.Value();
            } else {
                filled = Result<void>::Failure(added.Error());
            }
        }

        if (filled) {
            filled = mesh_cook::StoreMeshPolyte(polyte, bulk, mesh.polyte);
        }
    }

    Result<void> written = Result<void>::Success();
    if (filled) {
        CookContext write = context;
        write.bulkSource = &bulk;
        written = WriteCookedPackage(write, SkeletalMeshStreamingBulkAlignment);
    } else {
        written = CookFail(context, fillCode, filled.Error());
    }

    Result<void> restored =
        Restore(registry, access, asset, savedMinLod, swapped, densities.View());
    if (!written) {
        return written;
    }

    if (!restored) {
        return CookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    // 표본 영역 경고(영역 LOD 없음·메시에 없는 뼈 필터 — detail = 영역 번호, 9.21.7절).
    for (const uint32 region : warnedRegions) {
        if (auto warned = CookWarn(context, AssetDiagnosticCode::InvalidSetting, region); !warned) {
            return CookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    // 8. 미적중이면 Put한다(값 byte를 옮긴다 — 쓰기가 끝난 뒤). Put 실패는 required일 때만 오류다.
    if (nuggets == nullptr || hit) {
        return Result<void>::Success();
    }

    Array<NuggetValue> values(allocator);
    if (auto reserved = values.TryReserve(PartFirstLod + builtMesh.lods.Size()); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    NuggetValue head(allocator);
    head.id = NuggetSccValueId(0, PartHeader);
    head.bytes = Move(builtHeader);
    (void)values.TryPushBack(Move(head));
    NuggetValue binds(allocator);
    binds.id = NuggetSccValueId(0, PartInverseBind);
    binds.bytes = Move(builtMesh.inverseBind);
    (void)values.TryPushBack(Move(binds));
    NuggetValue clothPart(allocator);
    clothPart.id = NuggetSccValueId(0, PartClothValues);
    clothPart.bytes = Move(builtCloth);
    (void)values.TryPushBack(Move(clothPart));
    for (usize index = 0; device && index < builtMesh.lods.Size(); ++index) {
        NuggetValue part(allocator);
        part.id = NuggetSccValueId(0, static_cast<uint32>(PartFirstLod + index));
        part.bytes = Move(builtMesh.lods[index].bytes);
        (void)values.TryPushBack(Move(part));
    }

    return mesh_cook::PutNuggets(context, sccKey, assetId, values.View());
}

void SkeletalMeshCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                                 const AssetIndexEntry& entry) const noexcept {
    (void)entry;
    // 너겟 키에 넣는 빌드 규칙의 버전들이다. 여기에도 있어야 버전만 올렸을 때 이미 쿠킹한 패키지를
    // 다시 만든다.
    writer.WriteU32(StaticMeshBuildVersion);
    writer.WriteU32(SkinnedMeshBuildVersion);
    writer.WriteU32(MeshMikkTSpacePatchVersion);
    writer.WriteU32(MeshBuildThresholdVersion);
    writer.WriteU32(PolyteBuildVersion);
    writer.WriteU32(PolytePageLayoutVersion);
}

Result<void> RegisterSkeletalMeshCookProcessors(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<SkeletalMesh>(),
                          *static_cast<const SkeletalMeshCookProcessor*>(state));
}

} // namespace rocks
