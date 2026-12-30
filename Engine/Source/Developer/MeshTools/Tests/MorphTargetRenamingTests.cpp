#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSourceData.h>
#include <MeshTools/MorphTargetEditing.h>
#include <TestSupport/Test.h>

// 스킨 메시 원본의 morph target 이름 바꾸기와 지우기 시험이다(Docs/Design/MeshEditor 17.10절
// MX9f2): 모든 원본과 baked, 속성의 저장 차례, 겹친 이름, 대소문자만 바꾸기.
namespace morph_target_renaming_tests_file {

using namespace rocks;

namespace {

struct Attribute {
    MeshElement element = MeshElement::Vertex;
    StringView name;
};

struct RenameRig {
    RenameRig() noexcept : names(allocator), mesh(allocator) {
        ready = names.Initialize().IsOk();
        for (uint32 lod = 0; ready && lod < 2; ++lod) {
            SkeletalMeshSourceLod made(allocator);
            made.hasSource = true;
            ready = Fill(made.source) && Fill(made.bakedSource) &&
                    mesh.sourceLods.TryPushBack(Move(made)).IsOk();
        }
    }

    // 저장 차례(요소, 이름의 byte)로 넣는다. values에는 차례를 적어 어느 속성인지 가린다.
    bool Fill(MeshSourceData& source) noexcept {
        constexpr Attribute attributes[] = {
            {MeshElement::Vertex, "Morph-Blink"},       {MeshElement::Vertex, "Morph-Smile"},
            {MeshElement::Vertex, "Position"},          {MeshElement::Corner, "MorphNormal-Frown"},
            {MeshElement::Corner, "MorphNormal-Smile"}, {MeshElement::Corner, "Normal"}};
        uint8 channels = 1;
        for (const Attribute& attribute : attributes) {
            const auto name = names.TryIntern(attribute.name);
            MeshAttributeRecord record;
            record.element = attribute.element;
            record.channels = channels++;
            if (name) {
                record.name = name.Value();
            }

            if (!name || !source.attributes.TryPushBack(Move(record))) {
                return false;
            }
        }

        return true;
    }

    // source의 속성이 "이름:channels"를 공백으로 이은 글과 같은지다.
    bool Reads(const MeshSourceData& source, StringView expected) noexcept {
        String text(allocator);
        for (const MeshAttributeRecord& record : source.attributes) {
            const auto name = names.Acquire(record.name);
            const char digit[] = {':', static_cast<char>('0' + record.channels)};
            if (!name || (!text.IsEmpty() && !text.TryAppend(" ")) ||
                !text.TryAppend(name.Value().View()) || !text.TryAppend(StringView(digit, 2))) {
                return false;
            }
        }

        return text.View() == expected;
    }

    bool AllRead(StringView expected) noexcept {
        for (const SkeletalMeshSourceLod& lod : mesh.sourceLods) {
            if (!Reads(lod.source, expected) || !Reads(lod.bakedSource, expected)) {
                return false;
            }
        }

        return true;
    }

    Name Of(StringView text) noexcept {
        const auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    bool ready = false;
};

constexpr StringView Untouched = "Morph-Blink:1 Morph-Smile:2 Position:3 MorphNormal-Frown:4 "
                                 "MorphNormal-Smile:5 Normal:6";

} // namespace

// 정점과 코너 속성의 이름이 모든 원본에서 바뀌고, 속성은 새 이름의 자리로 간다.
TEST(MorphTargetRenaming_RenamesEverySource) {
    RenameRig rig;
    REQUIRE(rig.ready && rig.AllRead(Untouched));
    REQUIRE(RenameMorphTarget(rig.mesh, rig.names, rig.Of("Smile"), "Angry"));
    CHECK(rig.AllRead("Morph-Angry:2 Morph-Blink:1 Position:3 MorphNormal-Angry:5 "
                      "MorphNormal-Frown:4 Normal:6"));
    // 뒤로도 간다. 한 요소에만 있는 morph도 된다.
    REQUIRE(RenameMorphTarget(rig.mesh, rig.names, rig.Of("Angry"), "smirk"));
    REQUIRE(RenameMorphTarget(rig.mesh, rig.names, rig.Of("Blink"), "Wink"));
    CHECK(rig.AllRead("Morph-Wink:1 Morph-smirk:2 Position:3 MorphNormal-Frown:4 "
                      "MorphNormal-smirk:5 Normal:6"));
}

// 대소문자만 바꿀 수 있다. 이름의 byte 차례가 바뀌면 자리도 옮긴다.
TEST(MorphTargetRenaming_ChangesOnlyCase) {
    RenameRig rig;
    REQUIRE(rig.ready);
    REQUIRE(RenameMorphTarget(rig.mesh, rig.names, rig.Of("Blink"), "blink"));
    CHECK(rig.AllRead("Morph-Smile:2 Morph-blink:1 Position:3 MorphNormal-Frown:4 "
                      "MorphNormal-Smile:5 Normal:6"));
}

// 다른 morph의 이름, 빈 이름, 없는 morph는 거절하고 아무것도 고치지 않는다.
TEST(MorphTargetRenaming_Rejects) {
    RenameRig rig;
    REQUIRE(rig.ready);
    const Name smile = rig.Of("Smile");
    CHECK(RenameMorphTarget(rig.mesh, rig.names, smile, "blink").Error() ==
          ErrorCode::AlreadyExists);
    // 코너에만 있는 morph의 이름도 쓰는 이름이다.
    CHECK(RenameMorphTarget(rig.mesh, rig.names, smile, "Frown").Error() ==
          ErrorCode::AlreadyExists);
    for (const StringView empty : {StringView(""), StringView("None")}) {
        CHECK(RenameMorphTarget(rig.mesh, rig.names, smile, empty).Error() ==
              ErrorCode::InvalidArgument);
    }

    // Name 필드로 저장할 수 없는 글이다: NFC가 아닌 한글(자모)과, 접두사를 붙이면 넘는 길이.
    constexpr StringView decomposed = "\u1100\u1161";
    String longest(rig.allocator);
    while (longest.View().ByteCount() < 1023u - 12u) {
        REQUIRE(longest.TryAppend("a"));
    }

    CHECK(ValidateMorphTargetName(rig.mesh, longest.View()));
    REQUIRE(longest.TryAppend("a"));
    for (const StringView refused : {decomposed, longest.View()}) {
        CHECK(ValidateMorphTargetName(rig.mesh, refused).Error() == ErrorCode::InvalidArgument);
        CHECK(RenameMorphTarget(rig.mesh, rig.names, smile, refused).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(RenameMorphTarget(rig.mesh, rig.names, rig.Of("Missing"), "New").Error() ==
          ErrorCode::NotFound);
    CHECK(rig.AllRead(Untouched));
}

// 쿠킹이 읽지 않는 원본에만 있는 morph도 있는 것이다.
TEST(MorphTargetRenaming_FindsInEverySource) {
    RenameRig rig;
    REQUIRE(rig.ready);
    const Name blink[] = {rig.Of("BLINK")};
    for (SkeletalMeshSourceLod& lod : rig.mesh.sourceLods) {
        lod.source.attributes.Clear();
    }

    rig.mesh.sourceLods[0].bakedSource.attributes.Clear();
    const auto found = HasMorphTarget(rig.mesh, rig.names, blink[0]);
    CHECK(found && found.Value());
    const auto position = HasMorphTarget(rig.mesh, rig.names, rig.Of("Position"));
    CHECK(position && !position.Value());
    REQUIRE(RemoveMorphTargets(rig.mesh, rig.names, blink));
    const auto gone = HasMorphTarget(rig.mesh, rig.names, blink[0]);
    CHECK(gone && !gone.Value());
}

// 고른 morph의 속성만 모든 원본에서 빠지고 나머지의 차례는 그대로다. 없는 이름은 건너뛴다.
TEST(MorphTargetRenaming_Removes) {
    RenameRig rig;
    REQUIRE(rig.ready);
    const Name targets[] = {rig.Of("Smile"), rig.Of("Missing"), rig.Of("Frown")};
    REQUIRE(RemoveMorphTargets(rig.mesh, rig.names, targets));
    CHECK(rig.AllRead("Morph-Blink:1 Position:3 Normal:6"));
    REQUIRE(RemoveMorphTargets(rig.mesh, rig.names, {}));
    CHECK(rig.AllRead("Morph-Blink:1 Position:3 Normal:6"));
}

} // namespace morph_target_renaming_tests_file
