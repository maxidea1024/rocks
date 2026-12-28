#include <AnimationTools/NameReplacePlan.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSourceData.h>
#include <MeshTools/MorphTargetEditing.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 스킨 메시 원본에서 morph target을 읽는 시험이다(Docs/Design/MeshEditor 17.10절): 두 접두사를
// 묶기, LOD를 합친 차례, 생성 LOD의 baked, 대소문자만 다른 이름, 할당 실패.
namespace morph_target_editing_tests_file {

using namespace rocks;

namespace {

struct MorphRig {
    MorphRig() noexcept : names(allocator), mesh(allocator), targets(allocator) {
        CHECK(names.Initialize());
    }

    // 원본 LOD를 하나 더한다. generated면 줄인 LOD다.
    bool AddLod(bool generated = false) noexcept {
        SkeletalMeshSourceLod lod(allocator);
        lod.hasSource = true;
        lod.reduction.baseLod = 0;
        lod.reduction.percentTriangles = generated ? 0.5f : 1.0f;
        return mesh.sourceLods.TryPushBack(Move(lod)).IsOk();
    }

    bool Add(MeshSourceData& source, MeshElement element, StringView name) noexcept {
        const auto interned = names.TryIntern(name);
        MeshAttributeRecord record;
        record.element = element;
        if (interned) {
            record.name = interned.Value();
        }

        return interned && source.attributes.TryPushBack(Move(record)).IsOk();
    }

    bool Collect() noexcept {
        targets.Clear();
        return CollectMorphTargets(mesh, names, targets).IsOk();
    }

    // index번 morph의 이름 글과 LOD들이 맞는지다. 글은 처음 넣은 대소문자다.
    bool Is(usize index, StringView name, uint32 lods) noexcept {
        if (index >= targets.Size()) {
            return false;
        }

        const auto text = names.Acquire(targets[index].name);
        return text && text.Value().View() == name && targets[index].lods == lods;
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    Array<MorphTargetEntry> targets;
};

} // namespace

// 정점 속성과 코너 노멀이 한 morph이고, 접두사만 있거나 다른 요소에 있는 속성은 morph가 아니다.
TEST(MorphTargetEditing_GroupsTheTwoPrefixes) {
    MorphRig rig;
    REQUIRE(rig.AddLod());
    MeshSourceData& source = rig.mesh.sourceLods[0].source;
    REQUIRE(rig.Add(source, MeshElement::Vertex, "Morph-Blink") &&
            rig.Add(source, MeshElement::Vertex, "Morph-Smile") &&
            rig.Add(source, MeshElement::Vertex, "Position") &&
            rig.Add(source, MeshElement::Vertex, "MorphNormal-Wrong") &&
            rig.Add(source, MeshElement::Corner, "Morph-Wrong") &&
            rig.Add(source, MeshElement::Corner, "MorphNormal-Smile") &&
            rig.Add(source, MeshElement::Corner, "MorphNormal-Frown"));
    REQUIRE(rig.Collect() && rig.targets.Size() == 3u);
    CHECK(rig.Is(0, "Blink", 1u) && rig.Is(1, "Smile", 1u) && rig.Is(2, "Frown", 1u));
    CHECK(rig.targets[0].HasLod(0) && !rig.targets[0].HasLod(1));
}

// LOD 0의 차례가 먼저이고, LOD 0에 없는 것이 뒤에 온다. 대소문자만 다른 이름은 하나다.
TEST(MorphTargetEditing_MergesLods) {
    MorphRig rig;
    REQUIRE(rig.AddLod() && rig.AddLod() && rig.AddLod());
    REQUIRE(rig.Add(rig.mesh.sourceLods[0].source, MeshElement::Vertex, "Morph-Smile") &&
            rig.Add(rig.mesh.sourceLods[1].source, MeshElement::Vertex, "Morph-Angry") &&
            rig.Add(rig.mesh.sourceLods[1].source, MeshElement::Vertex, "Morph-smile") &&
            rig.Add(rig.mesh.sourceLods[2].source, MeshElement::Vertex, "Morph-Angry") &&
            rig.Add(rig.mesh.sourceLods[2].source, MeshElement::Vertex, "Morph-Blink"));
    REQUIRE(rig.Collect() && rig.targets.Size() == 3u);
    CHECK(rig.Is(0, "Smile", 0b011u) && rig.Is(1, "Angry", 0b110u) && rig.Is(2, "Blink", 0b100u));

    // out에 있던 것은 그대로 두고 뒤에 더한다.
    REQUIRE(CollectMorphTargets(rig.mesh, rig.names, rig.targets));
    CHECK(rig.targets.Size() == 6u && rig.Is(3, "Smile", 0b011u));
}

// 줄인 LOD는 쿠킹처럼 baked에서 읽는다. baked가 없으면 줄일 기준의 것이고, morph를 옮기는 설정일
// 때만 있다. 만들 수 없는 LOD는 건너뛴다.
TEST(MorphTargetEditing_ReadsWhatTheCookReads) {
    MorphRig rig;
    REQUIRE(rig.AddLod() && rig.AddLod(true));
    SkeletalMeshSourceLod& reduced = rig.mesh.sourceLods[1];
    REQUIRE(rig.Add(rig.mesh.sourceLods[0].source, MeshElement::Vertex, "Morph-Base") &&
            rig.Add(reduced.source, MeshElement::Vertex, "Morph-Raw") &&
            rig.Add(reduced.bakedSource, MeshElement::Vertex, "Morph-Baked"));
    REQUIRE(rig.Collect() && rig.targets.Size() == 1u);
    CHECK(rig.Is(0, "Base", 0b01u));
    reduced.reduction.remapMorphTargets = true;
    REQUIRE(rig.Collect() && rig.targets.Size() == 1u);
    CHECK(rig.Is(0, "Base", 0b11u));
    // 제 원본을 줄인다.
    reduced.reduction.baseLod = 1;
    REQUIRE(rig.Collect() && rig.targets.Size() == 2u);
    CHECK(rig.Is(0, "Base", 0b01u) && rig.Is(1, "Raw", 0b10u));
    // baked는 축소 설정과 상관없이 자기 morph를 갖는다.
    reduced.hasBakedSource = true;
    reduced.reduction.remapMorphTargets = false;
    REQUIRE(rig.Collect() && rig.targets.Size() == 2u);
    CHECK(rig.Is(0, "Base", 0b01u) && rig.Is(1, "Baked", 0b10u));
    reduced.hasBakedSource = false;
    reduced.hasSource = false;
    rig.mesh.sourceLods[0].hasSource = false;
    REQUIRE(rig.Collect());
    CHECK(rig.targets.IsEmpty());
}

// 계획대로 모든 원본의 속성과 파일 기록이 한 번에 바뀌고, 속성은 다시 이름 차례다. LOD마다
// 대소문자가 다른 이름도 한 morph로 바뀐다.
TEST(MorphTargetEditing_ReplacesNames) {
    MorphRig rig;
    REQUIRE(rig.AddLod() && rig.AddLod(true));
    MeshSourceData& source = rig.mesh.sourceLods[0].source;
    MeshSourceData& baked = rig.mesh.sourceLods[1].bakedSource;
    REQUIRE(rig.Add(source, MeshElement::Vertex, "Morph-Blink") &&
            rig.Add(source, MeshElement::Vertex, "Morph-Smile") &&
            rig.Add(source, MeshElement::Vertex, "Position") &&
            rig.Add(source, MeshElement::Corner, "MorphNormal-Blink") &&
            rig.Add(source, MeshElement::Corner, "MorphNormal-Smile") &&
            rig.Add(baked, MeshElement::Vertex, "Morph-smile"));
    SkeletalMeshMorphFile file(rig.allocator);
    file.morph = rig.names.TryIntern("Smile").Value();
    REQUIRE(rig.mesh.sourceLods[0].morphFiles.TryPushBack(Move(file)));

    Array<Name> found(rig.allocator);
    REQUIRE(CollectMorphTargetNames(rig.mesh, rig.names, found));
    REQUIRE(found.Size() == 2u);
    NameReplacePlan plan(rig.allocator);
    const auto is = [&rig](const MeshSourceData& data, usize index, StringView name) noexcept {
        const auto text = rig.names.Acquire(data.attributes[index].name);
        return text && text.Value().View() == name;
    };

    // 대소문자를 가려도 LOD 1의 "smile"이 남아 다른 morph가 되지 않는다.
    REQUIRE(plan.Make(rig.names, found.View(),
                      {.match = {.find = "Smile", .matchCase = true}, .replace = "Angry"}));
    REQUIRE(ReplaceMorphTargetNames(rig.mesh, rig.names, plan));
    CHECK(is(source, 0, "Morph-Angry") && is(source, 1, "Morph-Blink") &&
          is(source, 2, "Position") && is(source, 3, "MorphNormal-Angry") &&
          is(source, 4, "MorphNormal-Blink") && is(baked, 0, "Morph-Angry"));
    CHECK(rig.mesh.sourceLods[0].morphFiles[0].morph == rig.names.TryIntern("Angry").Value());

    // 이미 쓰는 이름으로는 바뀌지 않는다.
    found.Clear();
    REQUIRE(CollectMorphTargetNames(rig.mesh, rig.names, found));
    REQUIRE(plan.Make(rig.names, found.View(), {.match = {.find = "Angry"}, .replace = "blink"}));
    CHECK(plan.Refusals().Size() == 1u);
    REQUIRE(ReplaceMorphTargetNames(rig.mesh, rig.names, plan));
    CHECK(is(source, 0, "Morph-Angry"));

    // 두 이름이 자리를 바꿀 수 있게 이어 바뀐다.
    REQUIRE(RenameMorphTarget(rig.mesh, rig.names, rig.names.TryIntern("blink").Value(), "AngryX"));
    found.Clear();
    REQUIRE(CollectMorphTargetNames(rig.mesh, rig.names, found));
    REQUIRE(plan.Make(rig.names, found.View(), {.match = {.find = "Angry"}, .replace = "AngryX"}));
    REQUIRE(ReplaceMorphTargetNames(rig.mesh, rig.names, plan));
    CHECK(is(source, 0, "Morph-AngryX") && is(source, 1, "Morph-AngryXX") &&
          is(source, 3, "MorphNormal-AngryX") && is(source, 4, "MorphNormal-AngryXX"));
}

// 할당에 실패하면 그 오류를 낸다.
TEST(MorphTargetEditing_ReportsOutOfMemory) {
    MorphRig rig;
    REQUIRE(rig.AddLod() &&
            rig.Add(rig.mesh.sourceLods[0].source, MeshElement::Vertex, "Morph-Smile"));
    test::NFailAllocator failing(rig.allocator);
    failing.FailOnAttempt(1);
    Array<MorphTargetEntry> targets(failing);
    CHECK(CollectMorphTargets(rig.mesh, rig.names, targets).Error() == ErrorCode::OutOfMemory);
}

} // namespace morph_target_editing_tests_file
