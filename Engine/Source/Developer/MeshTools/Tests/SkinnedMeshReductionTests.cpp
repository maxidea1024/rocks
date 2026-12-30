// 스킨 메시 LOD 축소 시험이다(Docs/Design/MeshAnimationAssets 6.8.1·6.8.5절): 종료 기준, 영향·
// 프로필·morph의 출처, 영향 수, bone map, 스킨에만 있는 설정, 빼는 섹션, 줄이지 않는 때, 결정성,
// 오류.
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <MeshTools/SkinnedMeshReduction.h>
#include <TestSupport/Test.h>

#include "SkinGridTestSupport.h"

using namespace rocks;
using namespace rocks::skin_grid_test;

namespace skinned_mesh_reduction_tests_file {

namespace {

using Termination = SkeletalMeshReductionTermination;

SkeletalMeshReductionSettings Percent(float percent) noexcept {
    SkeletalMeshReductionSettings settings;
    settings.percentTriangles = percent;
    settings.remapMorphTargets = true;
    return settings;
}

bool Reduce(const SkinnedMeshBuildResult& base, const SkeletalMeshReductionSettings& settings,
            SkinnedMeshBuildResult& out) noexcept {
    SkinnedMeshReductionInput input;
    input.base = &base;
    input.settings = settings;
    return ReduceSkinnedMeshLod(input, out).IsOk();
}

// 결과 정점마다의 base 정점을 morph target 0에서 읽는다. 없으면 정점 수다.
uint32 OriginOf(const SkinnedMeshBuildResult& reduced, uint32 vertex) noexcept {
    return static_cast<uint32>(reduced.morphTargets[0].deltas[vertex].positionDelta.x);
}

bool HasPosition(const SkinnedMeshBuildResult& skin, const Vec3& wanted) noexcept {
    for (const Vec3& position : skin.mesh.positions) {
        if (position.x == wanted.x && position.y == wanted.y && position.z == wanted.z) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(SkinnedMeshReduction_TriangleTargets) {
    SystemAllocator allocator;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(SkinGrid{}, base));
    REQUIRE(IsConsistent(base));
    const uint32 all = Triangles(base);
    for (const float percent : {0.5f, 0.25f, 0.1f}) {
        SkinnedMeshBuildResult out(allocator);
        REQUIRE(Reduce(base, Percent(percent), out));
        const auto target = static_cast<uint32>(
            math::Ceil(static_cast<double>(all) * static_cast<double>(percent)));
        CHECK(Triangles(out) <= target);
        CHECK(Triangles(out) * 10 >= target * 8);
        CHECK(IsConsistent(out));
        CHECK(out.mesh.maxDeviation > 0.0f);
    }

    // 비율의 절대 상한이다.
    SkeletalMeshReductionSettings capped = Percent(0.5f);
    capped.maxTrianglesFromPercent = 40;
    SkinnedMeshBuildResult out(allocator);
    REQUIRE(Reduce(base, capped, out));
    CHECK(Triangles(out) <= 40);
    // 절대 수 기준은 비율을 보지 않는다.
    SkeletalMeshReductionSettings absolute = Percent(0.01f);
    absolute.terminationCriterion = Termination::AbsoluteTriangles;
    absolute.maxTriangles = 200;
    REQUIRE(Reduce(base, absolute, out));
    CHECK(Triangles(out) <= 200);
    CHECK(Triangles(out) >= 160);
    // 하한은 삼각형 4다.
    absolute.maxTriangles = 0;
    REQUIRE(Reduce(base, absolute, out));
    CHECK(Triangles(out) <= 8);
    CHECK(Triangles(out) >= 1);
}

TEST(SkinnedMeshReduction_VertexTargets) {
    SystemAllocator allocator;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(SkinGrid{}, base));
    SkeletalMeshReductionSettings settings = Percent(0.01f);
    settings.terminationCriterion = Termination::Vertices;
    settings.percentVertices = 0.5f;
    SkinnedMeshBuildResult out(allocator);
    REQUIRE(Reduce(base, settings, out));
    const uint32 half = (base.mesh.VertexCount() + 1) / 2;
    CHECK(out.mesh.VertexCount() <= half);
    CHECK(out.mesh.VertexCount() * 10 >= half * 7);
    settings.maxVerticesFromPercent = 40;
    REQUIRE(Reduce(base, settings, out));
    CHECK(out.mesh.VertexCount() <= 40);
    settings.terminationCriterion = Termination::AbsoluteVertices;
    settings.maxVertices = 100;
    REQUIRE(Reduce(base, settings, out));
    CHECK(out.mesh.VertexCount() <= 100);
    CHECK(out.mesh.VertexCount() >= 70);
    CHECK(IsConsistent(out));
}

TEST(SkinnedMeshReduction_StopsAtTheFirstOfTwoTargets) {
    SystemAllocator allocator;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(SkinGrid{}, base));
    // 삼각형 목표에 먼저 닿는다.
    SkeletalMeshReductionSettings settings = Percent(0.5f);
    settings.terminationCriterion = Termination::TrianglesOrVertices;
    settings.percentVertices = 0.05f;
    SkinnedMeshBuildResult out(allocator);
    SkinnedMeshBuildResult only(allocator);
    REQUIRE(Reduce(base, settings, out));
    REQUIRE(Reduce(base, Percent(0.5f), only));
    CHECK(SameShape(out.mesh, only.mesh));
    // 정점 목표에 먼저 닿는다.
    settings.percentTriangles = 0.02f;
    settings.percentVertices = 0.6f;
    REQUIRE(Reduce(base, settings, out));
    CHECK(out.mesh.VertexCount() * 10 >= base.mesh.VertexCount() * 4);
    CHECK(out.mesh.VertexCount() * 10 <= base.mesh.VertexCount() * 6 + 10);
    // 한쪽이 이미 닿아 있으면 줄이지 않는다.
    settings.percentVertices = 1.0f;
    REQUIRE(Reduce(base, settings, out));
    CHECK(Triangles(out) == Triangles(base));
    settings.terminationCriterion = Termination::AbsoluteTrianglesOrVertices;
    settings.maxTriangles = 128;
    settings.maxVertices = 10;
    REQUIRE(Reduce(base, settings, out));
    CHECK(Triangles(out) <= 128);
    CHECK(Triangles(out) >= 100);
}

TEST(SkinnedMeshReduction_KeepsTheSkinOfTheSourceVertex) {
    SystemAllocator allocator;
    for (const bool high : {false, true}) {
        SkinGrid grid;
        grid.sections = 2;
        grid.influences = 3;
        grid.sectionBoneStep = 5;
        grid.high = high;
        SkinnedMeshBuildResult base(allocator);
        REQUIRE(MakeSkinGrid(grid, base));
        SkinnedMeshBuildResult out(allocator);
        SkeletalMeshReductionSettings settings = Percent(0.3f);
        settings.mergeCoincidentVertexBones = false;
        REQUIRE(Reduce(base, settings, out));
        REQUIRE(IsConsistent(out));
        CHECK(out.weightTotal == base.weightTotal);
        CHECK(SameArray(out.requiredBones, base.requiredBones));
        CHECK(out.inverseBindMatrices.Size() == base.inverseBindMatrices.Size());
        REQUIRE(out.morphTargets.Size() == usize{2});
        REQUIRE(out.morphTargets[0].deltas.Size() == out.mesh.positions.Size());
        REQUIRE(out.profiles.Size() == usize{1});
        CHECK(out.profiles[0].sourceAttribute == 7u);
        CHECK(out.morphTargets[1].normalAttribute == 13u);
        usize next = 0;
        for (uint32 vertex = 0; vertex < out.mesh.VertexCount(); ++vertex) {
            const uint32 origin = OriginOf(out, vertex);
            CHECK(SameVertexSkin(out, out.influences, vertex, base, base.influences, origin));
            CHECK(SameVertexSkin(out, out.profiles[0].influences, vertex, base,
                                 base.profiles[0].influences, origin));
            // 반쪽에만 있는 morph도 같은 정점의 값이다.
            const uint32 column = origin % (grid.cells + 1);
            if (column * 2 > grid.cells) {
                REQUIRE(next < out.morphTargets[1].deltas.Size());
                const MorphTargetDelta& delta = out.morphTargets[1].deltas[next++];
                CHECK(delta.vertex == vertex);
                CHECK(delta.positionDelta.x == static_cast<float>(origin));
                CHECK(delta.normalDelta.y == static_cast<float>(column));
            }
        }

        CHECK(next == out.morphTargets[1].deltas.Size());
    }
}

// 위치·속성이 같고 morph 값만 다른 정점은 따로 남는다(다문 입술). morph를 옮기지 않으면 합친다.
TEST(SkinnedMeshReduction_KeepsVerticesThatMorphApart) {
    SystemAllocator allocator;
    SkinGrid grid;
    grid.sections = 2;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(grid, base));
    // 섹션 둘을 하나로 합친다. 경계 줄의 정점은 겹치고 morph target 0의 값만 다르다.
    MeshBuildSection& whole = base.mesh.sections[0];
    const uint32 upper = base.mesh.sections[1].minVertex;
    whole.triangleCount += base.mesh.sections[1].triangleCount;
    whole.maxVertex = base.mesh.sections[1].maxVertex;
    REQUIRE(base.mesh.sections.TryRemoveAt(1));
    const float seam = CellSize * static_cast<float>(grid.cells / 2);
    for (const bool remaps : {true, false}) {
        SkeletalMeshReductionSettings settings = Percent(0.8f);
        settings.remapMorphTargets = remaps;
        SkinnedMeshBuildResult out(allocator);
        REQUIRE(Reduce(base, settings, out));
        REQUIRE(IsConsistent(out));
        const Array<Vec3>& positions = out.mesh.positions;
        uint32 pairs = 0;
        uint32 singles = 0;
        for (uint32 vertex = 0; vertex < positions.Size(); ++vertex) {
            uint32 same = 0;
            bool otherSide = false;
            for (uint32 other = 0; other < positions.Size(); ++other) {
                if (other != vertex && positions[other] == positions[vertex]) {
                    ++same;
                    otherSide =
                        remaps && (OriginOf(out, other) < upper) != (OriginOf(out, vertex) < upper);
                }
            }

            // 축소기가 경계 정점의 위치를 옮길 수 있다. 그때도 두 쪽은 함께 움직인다.
            CHECK(same == 0 || (same == 1 && otherSide));
            pairs += same;
            singles += same == 0 && positions[vertex].y == seam ? 1u : 0u;
        }

        CHECK(remaps ? pairs >= 4 && singles == 0 : pairs == 0 && singles >= 2);
    }
}

TEST(SkinnedMeshReduction_MorphTargetsNeedRemap) {
    SystemAllocator allocator;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(SkinGrid{}, base));
    for (const float percent : {0.5f, 1.0f}) {
        SkeletalMeshReductionSettings settings = Percent(percent);
        settings.remapMorphTargets = false;
        SkinnedMeshBuildResult out(allocator);
        REQUIRE(Reduce(base, settings, out));
        CHECK(out.morphTargets.IsEmpty());
    }
}

TEST(SkinnedMeshReduction_LimitsInfluences) {
    SystemAllocator allocator;
    SkinGrid grid;
    grid.influences = 8;
    for (const bool high : {false, true}) {
        grid.high = high;
        SkinnedMeshBuildResult base(allocator);
        REQUIRE(MakeSkinGrid(grid, base));
        REQUIRE(base.influencesPerVertex == MeshCookedInfluencesHigh);
        // 줄이지 않는 LOD에도 적용한다.
        for (const float percent : {0.4f, 1.0f}) {
            struct Case {
                int32 limit = 0;
                uint32 kept = 0;
            };
            for (const Case& item :
                 {Case{-3, 1}, Case{1, 1}, Case{4, 4}, Case{5, 5}, Case{8, 8}, Case{100, 8}}) {
                SkeletalMeshReductionSettings settings = Percent(percent);
                settings.maxBonesPerVertex = item.limit;
                SkinnedMeshBuildResult out(allocator);
                REQUIRE(Reduce(base, settings, out));
                CHECK(IsConsistent(out));
                CHECK(out.influencesPerVertex ==
                      (item.kept <= 4 ? MeshCookedInfluencesLow : MeshCookedInfluencesHigh));
                for (uint32 vertex = 0; vertex < out.mesh.VertexCount(); ++vertex) {
                    uint32 count = 0;
                    for (uint32 slot = 0; slot < out.influencesPerVertex; ++slot) {
                        count += InfluenceAt(out, out.influences, vertex, slot).weight != 0 ? 1 : 0;
                    }

                    CHECK(count == item.kept);
                    CHECK(InfluenceAt(out, out.influences, vertex, 0).boneIndex ==
                          InfluenceAt(base, base.influences, OriginOf(out, vertex), 0).boneIndex);
                }
            }
        }
    }
}

TEST(SkinnedMeshReduction_DropsSections) {
    SystemAllocator allocator;
    SkinGrid grid;
    grid.sections = 4;
    grid.sectionBoneStep = 6;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(grid, base));
    const uint8 dropped[4] = {0, 1, 0, 1};
    for (const float percent : {0.5f, 1.0f}) {
        SkinnedMeshReductionInput input;
        input.base = &base;
        input.settings = Percent(percent);
        input.droppedSections = dropped;
        SkinnedMeshBuildResult out(allocator);
        REQUIRE(ReduceSkinnedMeshLod(input, out).IsOk());
        CHECK(IsConsistent(out));
        REQUIRE(out.mesh.sections.Size() == usize{4});
        for (uint32 section = 0; section < 4; ++section) {
            CHECK((out.mesh.sections[section].triangleCount == 0) == (dropped[section] != 0));
            CHECK(out.mesh.sections[section].materialIndex == section + 3);
            CHECK(out.mesh.sections[section].castShadow == (section != 1));
        }

        // 목표는 남은 섹션의 수로 정한다.
        CHECK(Triangles(out) * 10 >=
              static_cast<uint32>(static_cast<float>(Triangles(base)) * 0.5f * percent * 8.0f));
        CHECK(static_cast<float>(Triangles(out)) <=
              static_cast<float>(Triangles(base)) * 0.5f * percent + 1.0f);
        // 뺀 섹션만 쓰던 본(6–11, 18–)은 bone map에 없다.
        for (const uint16 bone : out.boneMap) {
            CHECK(bone < 6 || (bone >= 12 && bone < 18));
        }

        CHECK(out.mesh.bounds.boxMax.y < base.mesh.positions[base.mesh.VertexCount() - 1].y);
    }

    // 모두 빼면 삼각형이 없다.
    const uint8 every[4] = {1, 1, 1, 1};
    SkinnedMeshReductionInput input;
    input.base = &base;
    input.settings = Percent(0.5f);
    input.droppedSections = every;
    SkinnedMeshBuildResult out(allocator);
    REQUIRE(ReduceSkinnedMeshLod(input, out).IsOk());
    CHECK(out.mesh.positions.IsEmpty());
    CHECK(out.boneMap.IsEmpty());
    CHECK(out.mesh.sections.Size() == usize{4});
}

TEST(SkinnedMeshReduction_SharesBonesAtTheSamePosition) {
    SystemAllocator allocator;
    // 섹션 경계에서 위치가 같은 정점의 본이 서로 다르다.
    SkinGrid grid;
    grid.sections = 2;
    grid.sectionBoneStep = 5;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(grid, base));
    for (const bool merge : {true, false}) {
        SkeletalMeshReductionSettings settings = Percent(0.5f);
        settings.mergeCoincidentVertexBones = merge;
        SkinnedMeshBuildResult out(allocator);
        REQUIRE(Reduce(base, settings, out));
        CHECK(IsConsistent(out));
        uint32 pairs = 0;
        uint32 different = 0;
        for (uint32 a = 0; a < out.mesh.VertexCount(); ++a) {
            for (uint32 b = a + 1; b < out.mesh.VertexCount(); ++b) {
                const Vec3& left = out.mesh.positions[a];
                const Vec3& right = out.mesh.positions[b];
                if (left.x == right.x && left.y == right.y && left.z == right.z) {
                    ++pairs;
                    different += SameVertexSkin(out, out.influences, a, out, out.influences, b) &&
                                         SameVertexSkin(out, out.profiles[0].influences, a, out,
                                                        out.profiles[0].influences, b)
                                     ? 0
                                     : 1;
                }
            }
        }

        CHECK(pairs > 2);
        CHECK(different == (merge ? 0u : pairs));
    }
}

// 세로줄 x = split에서 정점을 둘로 나누고 오른쪽 삼각형은 새 정점과 본 rightBone만 쓰게 한다.
bool SplitColumn(uint32 cells, uint32 split, uint16 leftBone, uint16 rightBone,
                 SkinnedMeshBuildResult& skin) noexcept {
    StaticMeshBuildResult& mesh = skin.mesh;
    const uint32 side = cells + 1;
    const uint32 vertices = mesh.VertexCount();
    mesh.texCoordChannels = 0;
    mesh.texCoords.Clear();
    skin.profiles.Clear();
    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        const uint16 bone = vertex % side <= split ? leftBone : rightBone;
        for (uint32 slot = 0; slot < skin.influencesPerVertex; ++slot) {
            skin.influences[static_cast<usize>(vertex) * skin.influencesPerVertex + slot] =
                slot == 0 ? BoneInfluence{bone, skin.weightTotal} : BoneInfluence{};
        }
    }

    for (uint32 row = 0; row < side; ++row) {
        const uint32 from = row * side + split;
        if (!mesh.positions.TryPushBack(Vec3(mesh.positions[from])) ||
            !mesh.normals.TryPushBack(Vec3(mesh.normals[from])) ||
            !mesh.tangents.TryPushBack(Vec3(mesh.tangents[from])) ||
            !mesh.binormalSigns.TryPushBack(1.0f) ||
            !mesh.colors.TryPushBack(Vec4(mesh.colors[from]))) {
            return false;
        }

        for (uint32 slot = 0; slot < skin.influencesPerVertex; ++slot) {
            if (!skin.influences.TryPushBack(slot == 0 ? BoneInfluence{rightBone, skin.weightTotal}
                                                       : BoneInfluence{})) {
                return false;
            }
        }

        MorphTargetDelta delta;
        delta.vertex = vertices + row;
        delta.positionDelta.x = static_cast<float>(vertices + row);
        if (!skin.morphTargets[0].deltas.TryPushBack(delta)) {
            return false;
        }
    }

    for (usize triangle = 0; triangle < mesh.indices.Size(); triangle += 3) {
        bool right = false;
        for (usize corner = triangle; corner < triangle + 3; ++corner) {
            right = right || mesh.indices[corner] % side > split;
        }

        for (usize corner = triangle; right && corner < triangle + 3; ++corner) {
            const uint32 vertex = mesh.indices[corner];
            if (vertex % side == split) {
                mesh.indices[corner] = vertices + vertex / side;
            }
        }
    }

    mesh.sections[0].maxVertex = mesh.VertexCount() - 1;
    return true;
}

TEST(SkinnedMeshReduction_KeepsBoneBoundaries) {
    SystemAllocator allocator;
    SkinGrid grid;
    grid.wave = 0.0f;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(grid, base));
    constexpr uint32 Split = 7;
    REQUIRE(SplitColumn(grid.cells, Split, 0, 3, base));
    SkeletalMeshReductionSettings settings = Percent(0.03f);
    settings.mergeCoincidentVertexBones = false;
    settings.enforceBoneBoundaries = true;
    SkinnedMeshBuildResult out(allocator);
    REQUIRE(Reduce(base, settings, out));
    CHECK(IsConsistent(out));
    CHECK(Triangles(out) <= 40);
    constexpr float Line = static_cast<float>(Split) * CellSize;
    for (usize triangle = 0; triangle < out.mesh.indices.Size(); triangle += 3) {
        bool left = false;
        bool right = false;
        for (usize corner = triangle; corner < triangle + 3; ++corner) {
            const float x = out.mesh.positions[out.mesh.indices[corner]].x;
            left = left || x < Line - 0.01f;
            right = right || x > Line + 0.01f;
        }

        CHECK(!(left && right));
    }

    // 본을 합치면 한 정점이 되고, 묶음으로 나눈 사본은 결과에서 다시 하나다. 이 격자는 정점마다
    // morph 값이 다르므로 morph는 옮기지 않는다.
    settings.mergeCoincidentVertexBones = true;
    settings.remapMorphTargets = false;
    settings.percentTriangles = 0.5f;
    REQUIRE(Reduce(base, settings, out));
    CHECK(IsConsistent(out));
    for (uint32 a = 0; a < out.mesh.VertexCount(); ++a) {
        for (uint32 b = a + 1; b < out.mesh.VertexCount(); ++b) {
            const Vec3& left = out.mesh.positions[a];
            const Vec3& right = out.mesh.positions[b];
            CHECK(!(left.x == right.x && left.y == right.y && left.z == right.z));
        }
    }
}

TEST(SkinnedMeshReduction_LocksOpenEdges) {
    SystemAllocator allocator;
    SkinGrid grid;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(grid, base));
    struct Case {
        bool lock = false;
        float percent = 0.0f;
    };
    // 0.01은 잠그면 닿지 못하는 목표다. 그래도 잠근 정점은 없어지지 않는다.
    for (const Case& item :
         {Case{true, 0.3f}, Case{true, 0.01f}, Case{false, 0.3f}, Case{false, 0.01f}}) {
        const bool lock = item.lock;
        SkeletalMeshReductionSettings settings = Percent(item.percent);
        settings.lockEdges = lock;
        SkinnedMeshBuildResult out(allocator);
        REQUIRE(Reduce(base, settings, out));
        uint32 missing = 0;
        for (uint32 vertex = 0; vertex < base.mesh.VertexCount(); ++vertex) {
            const uint32 x = vertex % (grid.cells + 1);
            const uint32 y = vertex / (grid.cells + 1);
            if (x == 0 || y == 0 || x == grid.cells || y == grid.cells) {
                missing += HasPosition(out, base.mesh.positions[vertex]) ? 0 : 1;
            }
        }

        CHECK((missing == 0) == lock);
        CHECK(Triangles(out) < Triangles(base) / 2);
    }
}

TEST(SkinnedMeshReduction_LocksColorBoundaries) {
    SystemAllocator allocator;
    SkinGrid grid;
    grid.wave = 0.0f;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(grid, base));
    const uint32 side = grid.cells + 1;
    for (uint32 vertex = 0; vertex < base.mesh.VertexCount(); ++vertex) {
        // 색 차이가 0.002다. 축소의 색 비용으로는 거의 보이지 않는다.
        base.mesh.colors[vertex].x = vertex % side < 8 ? 0.5f : 0.502f;
    }

    for (const bool lock : {true, false}) {
        SkeletalMeshReductionSettings settings = Percent(0.2f);
        settings.lockColorBoundaries = lock;
        SkinnedMeshBuildResult out(allocator);
        REQUIRE(Reduce(base, settings, out));
        uint32 missing = 0;
        for (uint32 row = 0; row < side; ++row) {
            missing += HasPosition(out, base.mesh.positions[row * side + 7]) ? 0 : 1;
            missing += HasPosition(out, base.mesh.positions[row * side + 8]) ? 0 : 1;
        }

        CHECK((missing == 0) == lock);
    }

    // 색이 없는 메시도 된다.
    base.mesh.colors.Clear();
    SkeletalMeshReductionSettings settings = Percent(0.2f);
    settings.lockColorBoundaries = true;
    SkinnedMeshBuildResult out(allocator);
    REQUIRE(Reduce(base, settings, out));
    CHECK(out.mesh.colors.IsEmpty());
    CHECK(IsConsistent(out));
}

TEST(SkinnedMeshReduction_HoldsPriorityBones) {
    SystemAllocator allocator;
    SkinGrid grid;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(grid, base));
    // 본 3이 이끄는 열은 12–16이다(전체의 5/17).
    const uint16 priority[] = {3};
    const auto kept = [&](float weight, float percent, SkinnedMeshBuildResult& out) noexcept {
        SkinnedMeshReductionInput input;
        input.base = &base;
        input.settings = Percent(percent);
        input.priorityBones = priority;
        input.priorityWeight = weight;
        CHECK(ReduceSkinnedMeshLod(input, out).IsOk());
        CHECK(IsConsistent(out));
        uint32 count = 0;
        for (uint32 vertex = 0; vertex < base.mesh.VertexCount(); ++vertex) {
            if (vertex % (grid.cells + 1) >= 12) {
                count += HasPosition(out, base.mesh.positions[vertex]) ? 1 : 0;
            }
        }

        return count;
    };
    SkinnedMeshBuildResult out(allocator);
    const uint32 all = 5 * (grid.cells + 1);
    CHECK(kept(1000.0f, 0.6f, out) == all);
    CHECK(Triangles(out) <= 308);
    CHECK(kept(0.0f, 0.6f, out) < all);
    // 다른 부분만으로 목표에 못 미치면 우선 본도 줄인다.
    CHECK(kept(1000.0f, 0.1f, out) < all);
    CHECK(Triangles(out) <= 52);
    // 유한하지 않은 값은 우선이 없는 것과 같다.
    CHECK(kept(platform::PlatformMath::QuietNaN<float>(), 0.6f, out) < all);
}

// 우선 섹션의 정점은 다른 섹션보다 늦게 없앤다. 우선 본에도 드는 정점은 그보다도 늦다(6.8.7절 1).
// base에 없는 번호는 건너뛴다.
TEST(SkinnedMeshReduction_HoldsPrioritySections) {
    SystemAllocator allocator;
    SkinGrid grid;
    grid.sections = 2;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(grid, base) && base.mesh.sections.Size() == 2);
    const uint32 side = grid.cells + 1;
    const uint32 rows = grid.cells / 2 + 1;
    struct Kept {
        // 섹션 1에서 남은 정점과, 그 가운데 본 3이 이끄는 정점이다.
        uint32 section = 0;
        uint32 overlap = 0;
    };
    const auto reduce = [&](Span<const uint32> sections, Span<const uint16> bones, float weight,
                            float percent, SkinnedMeshBuildResult& out) noexcept {
        SkinnedMeshReductionInput input;
        input.base = &base;
        input.settings = Percent(percent);
        input.prioritySections = sections;
        input.priorityBones = bones;
        input.priorityWeight = weight;
        CHECK(ReduceSkinnedMeshLod(input, out).IsOk());
        CHECK(IsConsistent(out) && out.mesh.sections.Size() == 2);
        Kept kept;
        const MeshBuildSection& own = base.mesh.sections[1];
        for (uint32 vertex = own.minVertex; vertex <= own.maxVertex; ++vertex) {
            const uint32 count = HasPosition(out, base.mesh.positions[vertex]) ? 1 : 0;
            kept.section += count;
            kept.overlap += (vertex - own.minVertex) % side >= 12 ? count : 0;
        }

        return kept;
    };
    const uint32 wanted[] = {1};
    const uint16 bone[] = {3};
    const uint32 absent[] = {2, 9};
    const uint32 all = rows * side;
    const uint32 allOverlap = rows * 5;
    SkinnedMeshBuildResult out(allocator);
    CHECK(reduce(wanted, {}, 1000.0f, 0.65f, out).section == all);
    CHECK(Triangles(out) <= 333u);
    CHECK(reduce(wanted, {}, 0.0f, 0.65f, out).section < all);
    CHECK(reduce(wanted, {}, 1000.0f, 0.2f, out).section < all);
    CHECK(Triangles(out) <= 103u);

    // 우선 섹션만 남겨서는 목표에 못 미친다. 겹친 정점은 두 배까지 버틴다.
    const Kept both = reduce(wanted, bone, 1000.0f, 0.35f, out);
    CHECK(both.overlap == allOverlap && both.section < all);
    CHECK(Triangles(out) <= 180u);

    SkinnedMeshBuildResult plain(allocator);
    (void)reduce({}, {}, 1000.0f, 0.5f, plain);
    (void)reduce(absent, {}, 1000.0f, 0.5f, out);
    CHECK(SameShape(out.mesh, plain.mesh) && SameSkins(out, plain));
}

TEST(SkinnedMeshReduction_CopiesWhenNothingIsReduced) {
    SystemAllocator allocator;
    SkinGrid grid;
    grid.sections = 2;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(grid, base));
    SkinnedMeshBuildResult out(allocator);
    REQUIRE(Reduce(base, Percent(1.0f), out));
    CHECK(SameShape(out.mesh, base.mesh));
    CHECK(SameSkins(out, base));
    CHECK(out.mesh.maxDeviation == 0.0f);
    // 하한보다 작은 메시는 줄이지 않는다.
    SkinGrid tiny;
    tiny.cells = 1;
    tiny.bones = 1;
    SkinnedMeshBuildResult quad(allocator);
    REQUIRE(MakeSkinGrid(tiny, quad));
    REQUIRE(Reduce(quad, Percent(0.1f), out));
    CHECK(Triangles(out) == 2u);
    CHECK(out.mesh.maxDeviation == 0.0f);
}

TEST(SkinnedMeshReduction_IsDeterministic) {
    SystemAllocator allocator;
    SkinGrid grid;
    grid.sections = 2;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(grid, base));
    SkeletalMeshReductionSettings settings = Percent(0.3f);
    settings.enforceBoneBoundaries = true;
    settings.lockColorBoundaries = true;
    SkinnedMeshBuildResult first(allocator);
    SkinnedMeshBuildResult second(allocator);
    REQUIRE(Reduce(base, settings, first));
    REQUIRE(Reduce(base, settings, second));
    CHECK(SameShape(first.mesh, second.mesh));
    CHECK(SameSkins(first, second));
}

TEST(SkinnedMeshReduction_RejectsBadInput) {
    SystemAllocator allocator;
    SkinnedMeshBuildResult base(allocator);
    REQUIRE(MakeSkinGrid(SkinGrid{}, base));
    SkinnedMeshBuildResult out(allocator);
    REQUIRE(Reduce(base, Percent(0.5f), out));
    const uint32 before = Triangles(out);
    const auto rejects = [&](const SkinnedMeshReductionInput& input) noexcept {
        auto result = ReduceSkinnedMeshLod(input, out);
        return !result && result.Error() == ErrorCode::InvalidArgument && Triangles(out) == before;
    };
    SkinnedMeshReductionInput input;
    input.settings = Percent(0.5f);
    CHECK(rejects(input));
    input.base = &out;
    CHECK(rejects(input));
    input.base = &base;
    const uint8 dropped[3] = {};
    input.droppedSections = dropped;
    CHECK(rejects(input));
    input.droppedSections = {};
    // 가중치 합·본 번호·칸 수·morph 정점이 맞지 않는다.
    base.influences[0].weight -= 1;
    CHECK(rejects(input));
    base.influences[0].weight += 1;
    const uint16 bone = base.influences[0].boneIndex;
    base.influences[0].boneIndex = 500;
    CHECK(rejects(input));
    base.influences[0].boneIndex = bone;
    base.influencesPerVertex = 5;
    CHECK(rejects(input));
    base.influencesPerVertex = MeshCookedInfluencesLow;
    const uint32 vertex = base.morphTargets[0].deltas[1].vertex;
    base.morphTargets[0].deltas[1].vertex = 0;
    CHECK(rejects(input));
    base.morphTargets[0].deltas[1].vertex = vertex;
    const float x = base.mesh.positions[3].x;
    base.mesh.positions[3].x = platform::PlatformMath::QuietNaN<float>();
    CHECK(rejects(input));
    base.mesh.positions[3].x = x;
    CHECK(ReduceSkinnedMeshLod(input, out).IsOk());
}

} // namespace skinned_mesh_reduction_tests_file
