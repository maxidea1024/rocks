#include <MeshTools/Clothing/ClothSectionExtract.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>

namespace rocks {
// 유니티 빌드에서 다른 파일의 도우미와 겹치지 않게 파일 전용 namespace에 둔다.
namespace cloth_section_extract {

// 용접 이웃 칸 크기다. 문턱 거리(1e-8)보다 커서 문턱 안 두 점은 같은 칸이거나 이웃 칸이다.
constexpr double CellSize = 1.0e-6;
// 칸 좌표 한도다(아주 큰 좌표의 int64 넘침을 막는다 — 잘린 칸끼리도 실제 거리로 판정하므로 결과는
// 같다).
constexpr double CellLimit = 1.0e15;
constexpr uint32 NoRepresentative = NumericLimits<uint32>::Max();

// 정점 하나의 칸이다(칸 좌표 → 정점 번호 순으로 정렬한다).
struct CellEntry {
    int64 x = 0;
    int64 y = 0;
    int64 z = 0;
    uint32 vertex = 0;
};

bool CellLess(const CellEntry& left, const CellEntry& right) noexcept {
    if (left.x != right.x) {
        return left.x < right.x;
    }

    if (left.y != right.y) {
        return left.y < right.y;
    }

    if (left.z != right.z) {
        return left.z < right.z;
    }

    return left.vertex < right.vertex;
}

bool SameCell(const CellEntry& left, const CellEntry& right) noexcept {
    return left.x == right.x && left.y == right.y && left.z == right.z;
}

int64 CellOf(float value) noexcept {
    double scaled = static_cast<double>(value) / CellSize;
    if (scaled > CellLimit) {
        scaled = CellLimit;
    } else if (scaled < -CellLimit) {
        scaled = -CellLimit;
    }

    int64 cell = static_cast<int64>(scaled);
    if (scaled < static_cast<double>(cell)) {
        --cell;
    }

    return cell;
}

double DistanceSquared(const Vec3& left, const Vec3& right) noexcept {
    const double dx = static_cast<double>(left.x) - static_cast<double>(right.x);
    const double dy = static_cast<double>(left.y) - static_cast<double>(right.y);
    const double dz = static_cast<double>(left.z) - static_cast<double>(right.z);
    return dx * dx + dy * dy + dz * dz;
}

Result<void> Fail(MeshDiagnostic* failure, MeshIssue issue, uint32 index) noexcept {
    if (failure != nullptr) {
        *failure = MeshDiagnostic{};
        failure->code = AssetDiagnosticCode::InvalidSetting;
        failure->error = ErrorCode::InvalidArgument;
        failure->issue = issue;
        failure->index = index;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> FailMemory(MeshDiagnostic* failure, ErrorCode error) noexcept {
    if (failure != nullptr) {
        *failure = MeshDiagnostic{};
        failure->error = error;
    }

    return Result<void>::Failure(error);
}

// 섹션 렌더 정점(local 번호 0..count−1)을 용접해 local 번호 → 대표 번호(remap)와 대표 local 번호
// 목록(representatives)을 만든다. 결과는 O(n²) 첫 일치와 같다: 대표 번호는 local 번호 순으로 늘므로
// 이웃 칸마다 문턱 안 첫 대표(가장 작은 local 번호)가 그 칸의 가장 앞 대표이고, 칸들 가운데 가장
// 작은 것이 전체 첫 일치다.
Result<void> Weld(Span<const Vec3> positions, Array<uint32>& remap,
                  Array<uint32>& representatives) noexcept {
    Allocator& allocator = remap.GetAllocator();
    const uint32 count = static_cast<uint32>(positions.Size());
    Array<CellEntry> cells(allocator);
    Array<uint32> representativeOf(allocator);
    if (!cells.TryReserve(count) || !remap.TryResize(count) || !representativeOf.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 vertex = 0; vertex < count; ++vertex) {
        const Vec3& position = positions[vertex];
        (void)cells.TryPushBack(
            CellEntry{CellOf(position.x), CellOf(position.y), CellOf(position.z), vertex});
        representativeOf[vertex] = NoRepresentative;
    }

    algo::Sort(cells.View(), CellLess);
    for (uint32 vertex = 0; vertex < count; ++vertex) {
        const Vec3& position = positions[vertex];
        const CellEntry home{CellOf(position.x), CellOf(position.y), CellOf(position.z), 0};
        uint32 best = NoRepresentative;
        for (int64 dx = -1; dx <= 1; ++dx) {
            for (int64 dy = -1; dy <= 1; ++dy) {
                for (int64 dz = -1; dz <= 1; ++dz) {
                    const CellEntry key{home.x + dx, home.y + dy, home.z + dz, 0};
                    for (usize at = algo::LowerBound(cells.View(), key, CellLess);
                         at < cells.Size() && SameCell(cells[at], key) && cells[at].vertex < vertex;
                         ++at) {
                        const uint32 other = cells[at].vertex;
                        if (representativeOf[other] == NoRepresentative ||
                            DistanceSquared(positions[other], position) >
                                ClothExtractWeldDistanceSquared) {
                            continue;
                        }

                        if (representativeOf[other] < best) {
                            best = representativeOf[other];
                        }

                        break;
                    }
                }
            }
        }

        if (best == NoRepresentative) {
            best = static_cast<uint32>(representatives.Size());
            representativeOf[vertex] = best;
            if (!representatives.TryPushBack(vertex)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        remap[vertex] = best;
    }

    return Result<void>::Success();
}

// 이름의 usedBoneNames 번호다(없으면 끝에 더한다 — UE AddUnique).
Result<uint32> NameSlot(Array<Name>& names, Name name) noexcept {
    for (usize index = 0; index < names.Size(); ++index) {
        if (names[index] == name) {
            return Result<uint32>::Success(static_cast<uint32>(index));
        }
    }

    if (auto pushed = names.TryPushBack(name); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(names.Size() - 1));
}

} // namespace cloth_section_extract

Result<void> ExtractClothSection(const SkinnedMeshBuildResult& built, uint32 section,
                                 const BoneHierarchy& bones, Array<Name>& usedBoneNames,
                                 ClothSimMesh& out, MeshDiagnostic* failure) noexcept {
    using namespace cloth_section_extract;
    const StaticMeshBuildResult& mesh = built.mesh;
    if (section >= mesh.sections.Size() || mesh.sections[section].triangleCount == 0) {
        return Fail(failure, MeshIssue::ClothEditSection, section);
    }

    const MeshBuildSection& range = mesh.sections[section];
    const uint32 first = range.minVertex;
    const uint32 count = range.maxVertex - range.minVertex + 1;
    Allocator& allocator = out.positions.GetAllocator();
    Array<uint32> remap(allocator);
    Array<uint32> representatives(allocator);
    if (auto welded = Weld(mesh.positions.View().Slice(first, count), remap, representatives);
        !welded) {
        return FailMemory(failure, welded.Error());
    }

    const uint32 vertices = static_cast<uint32>(representatives.Size());
    Array<Vec3> positions(allocator);
    Array<Vec3> normals(out.normals.GetAllocator());
    Array<uint32> indices(out.indices.GetAllocator());
    Array<Color> colors(out.colors.GetAllocator());
    Array<ClothVertexBones> boneData(out.boneData.GetAllocator());
    Array<Name> names(usedBoneNames.GetAllocator());
    const usize indexCount = usize{range.triangleCount} * 3;
    if (!positions.TryReserve(vertices) || !normals.TryReserve(vertices) ||
        !indices.TryReserve(indexCount) || !boneData.TryReserve(vertices) ||
        !colors.TryReserve(vertices) || !names.TryAppend(usedBoneNames.View())) {
        return FailMemory(failure, ErrorCode::OutOfMemory);
    }

    const uint32 slots = built.influencesPerVertex;
    const float total = static_cast<float>(built.weightTotal);
    for (const uint32 local : representatives) {
        const uint32 vertex = first + local;
        (void)positions.TryPushBack(mesh.positions[vertex]);
        (void)normals.TryPushBack(mesh.normals[vertex]);
        // 원본에 색이 없으면 흰색이다(UE FSoftSkinVertex::Color의 기본값).
        Color color = Color::White();
        if (!mesh.colors.IsEmpty()) {
            const Vec4& linear = mesh.colors[vertex];
            color = LinearColor(linear.x, linear.y, linear.z, linear.w).ToSRGB();
        }

        (void)colors.TryPushBack(color);
        ClothVertexBones influences;
        for (uint32 slot = 0; slot < slots; ++slot) {
            const BoneInfluence& influence = built.influences[usize{vertex} * slots + slot];
            if (influence.weight == 0) {
                break;
            }

            const uint16 meshBone = built.boneMap[influence.boneIndex];
            auto named = NameSlot(names, bones.bones[meshBone].name);
            if (!named) {
                return FailMemory(failure, named.Error());
            }

            if (influences.influenceCount < ClothMaxBoneInfluences) {
                influences.boneIndices[influences.influenceCount] =
                    static_cast<uint16>(named.Value());
                influences.boneWeights[influences.influenceCount] =
                    static_cast<float>(influence.weight) / total;
                ++influences.influenceCount;
            }
        }

        (void)boneData.TryPushBack(influences);
    }

    // UE MaxBoneWeights = 섹션 MaxBoneInfluences(섹션 모든 렌더 정점의 최댓값).
    int32 maxBoneWeights = 0;
    for (uint32 local = 0; local < count; ++local) {
        int32 used = 0;
        for (uint32 slot = 0; slot < slots; ++slot) {
            if (built.influences[usize{first + local} * slots + slot].weight == 0) {
                break;
            }

            ++used;
        }

        if (used > maxBoneWeights) {
            maxBoneWeights = used;
        }
    }

    if (maxBoneWeights > static_cast<int32>(ClothMaxBoneInfluences)) {
        maxBoneWeights = static_cast<int32>(ClothMaxBoneInfluences);
    }

    for (usize corner = 0; corner < indexCount; ++corner) {
        (void)indices.TryPushBack(remap[mesh.indices[range.firstIndex + corner] - first]);
    }

    for (uint32 triangle = 0; triangle < range.triangleCount; ++triangle) {
        const Vec3& a = positions[indices[usize{triangle} * 3]];
        const Vec3& b = positions[indices[usize{triangle} * 3 + 1]];
        const Vec3& c = positions[indices[usize{triangle} * 3 + 2]];
        const Vec3d ab(static_cast<double>(b.x) - a.x, static_cast<double>(b.y) - a.y,
                       static_cast<double>(b.z) - a.z);
        const Vec3d ac(static_cast<double>(c.x) - a.x, static_cast<double>(c.y) - a.y,
                       static_cast<double>(c.z) - a.z);
        const Vec3d cross(ab.y * ac.z - ab.z * ac.y, ab.z * ac.x - ab.x * ac.z,
                          ab.x * ac.y - ab.y * ac.x);
        if (cross.x * cross.x + cross.y * cross.y + cross.z * cross.z <=
            ClothExtractDegenerateCrossSquared) {
            return Fail(failure, MeshIssue::ClothEditDegenerate, triangle);
        }
    }

    if (vertices < ClothExtractMinVertices || vertices > ClothMaxSimVertices) {
        return Fail(failure, MeshIssue::ClothEditVertexCount, vertices);
    }

    out.positions = Move(positions);
    out.normals = Move(normals);
    out.indices = Move(indices);
    out.colors = Move(colors);
    out.boneData = Move(boneData);
    out.maxBoneWeights = maxBoneWeights;
    out.weightMaps.Clear();
    out.selfCollisionVertices.Clear();
    out.euclideanTethers.tethers.Clear();
    out.euclideanTethers.batchStarts.Clear();
    out.geodesicTethers.tethers.Clear();
    out.geodesicTethers.batchStarts.Clear();
    out.fixedVertexCount = 0;
    usedBoneNames = Move(names);
    return Result<void>::Success();
}

} // namespace rocks
