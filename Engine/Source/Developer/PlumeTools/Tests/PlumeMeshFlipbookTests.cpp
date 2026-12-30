#include <Base/Compiler.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Text/String.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTools/PlumeMeshFlipbook.h>
#include <TestSupport/Test.h>

#include "PlumeToolsTestScene.h"

// PU7d2 flipbook 목록 시험이다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.3·
// 10.17.8절): 꺼짐·첫 메시 없음·한 프레임·토큰 없음, 이름 만들기(자리 수·번호 없는 이름·토큰 뒤
// 문자열), 토큰 둘의 만들기와 불일치, int32 경계·마지막 번호 넘침·폴더 없는 경로, 없는 프레임,
// 다시 만들 필드, LOD 범위 규칙.
#if ROCKS_WITH_EDITOR_DATA
namespace rocks::plume_tools_test {

namespace {

using plume_compiler_test::PlumeCompilerTestLogs;

constexpr StringView FlipSuffix = "_{frame_number}";
constexpr StringView FlipMissingToken = "Mesh flipbook suffix format is missing {{frame_number}}";
constexpr StringView FlipMissingFrame =
    "Failed to find static mesh {Path} while creating the mesh flipbook; this frame is missing";
constexpr StringView FlipRangeError =
    "Mesh flipbook frame count {Count} from frame {First} exceeds the frame number range";
constexpr uint32 FlipOneFrame = 1;
constexpr uint32 FlipThreeFrames = 3;
constexpr uint32 FlipTwoFrames = 2;
constexpr uint32 FlipTwoDigits = 2;
constexpr uint32 FlipThreeDigits = 3;
constexpr int32 FlipMaxLods = static_cast<int32>(StaticMeshMaxLods);
// LOD 범위 경계 값이다(묶기 전 x·y).
constexpr int32 FlipLodBelow = -1;
constexpr int32 FlipLodLow = 1;
constexpr int32 FlipLodMid = 3;
constexpr int32 FlipLodHigh = 4;
constexpr int32 FlipLodAbove = 5;

// 경로 ↔ 메시 표다(찾기 인터페이스 시험 구현).
class FlipLookup final : public PlumeMeshFlipbookLookup {
public:
    FlipLookup() noexcept : paths_(TestAllocator()), meshes_(TestAllocator()) {
    }

    void Add(StringView path, ObjectHandle mesh) noexcept {
        String text(TestAllocator());
        Need(text.TryAssign(path) && paths_.TryPushBack(Move(text)) && meshes_.TryPushBack(mesh),
             "flipbook lookup add failed");
    }

    Result<String> PathOf(ObjectHandle mesh) noexcept override {
        for (usize index = 0; index < meshes_.Size(); ++index) {
            if (meshes_[index] == mesh) {
                String text(TestAllocator());
                if (!text.TryAssign(paths_[index].View())) {
                    return Result<String>::Failure(ErrorCode::OutOfMemory);
                }

                return Result<String>::Success(Move(text));
            }
        }

        return Result<String>::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> Find(StringView path) noexcept override {
        ++finds;
        for (usize index = 0; index < paths_.Size(); ++index) {
            if (paths_[index].View() == path) {
                return Result<ObjectHandle>::Success(meshes_[index]);
            }
        }

        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    uint32 finds = 0;

private:
    Array<String> paths_;
    Array<ObjectHandle> meshes_;
};

// 첫 메시와 flipbook 설정을 둔다(flipbook 켬).
void FlipSet(ToolsScene& scene, ObjectHandle first, StringView format, uint32 frames,
             uint32 digits = 1) noexcept {
    ObjectRegistry& registry = *scene.env.source;
    {
        auto held =
            registry.Resolve<PlumeMeshRendererProperties>(registry.OwnerAccess(), scene.renderer);
        Need(held && registry
                         .SetReference(registry.OwnerAccess(), scene.renderer,
                                       scene.properties->firstFlipbookFrame, first)
                         .IsOk(),
             "flipbook first frame was not set");
    }

    scene.properties->enableMeshFlipbook = true;
    scene.properties->numFlipbookFrames = frames;
    scene.properties->flipbookSuffixNumDigits = digits;
    Need(scene.properties->flipbookSuffixFormat.TryAssign(format).IsOk(),
         "flipbook format was not set");
}

Result<PlumeMeshFlipbookResult> FlipRebuild(ToolsScene& scene, FlipLookup& lookup) noexcept {
    ObjectRegistry& registry = *scene.env.source;
    return PlumeRebuildMeshList(registry, registry.OwnerAccess(), scene.renderer, lookup);
}

ObjectHandle FlipMeshAt(ToolsScene& scene, usize index) noexcept {
    return scene.properties->meshes[index].mesh.Handle();
}

// path 메시를 만들어 표에 더한다.
ObjectHandle FlipMesh(ToolsScene& scene, FlipLookup& lookup, StringView name,
                      StringView path) noexcept {
    const ObjectHandle mesh = scene.NewStaticMesh(name);
    lookup.Add(path, mesh);
    return mesh;
}

} // namespace

TEST(PlumeTools_FlipbookBasics) {
    // 꺼짐 → 목록 그대로. 첫 메시 없음 → 빈 목록. 한 프레임 → 첫 원소 하나. 토큰 없음 → 첫 원소와
    // MissingFrameNumber·Warning.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ToolsScene scene;
    REQUIRE(scene.ready);
    FlipLookup lookup;
    const ObjectHandle rock = FlipMesh(scene, lookup, "Rock_01", "/Game/Fx/Rock_01");
    REQUIRE(scene.AddEntry(ObjectHandle{}));
    REQUIRE(scene.AddEntry(ObjectHandle{}));
    auto disabled = FlipRebuild(scene, lookup);
    REQUIRE(disabled);
    CHECK(disabled.Value().status == PlumeMeshFlipbookStatus::Disabled);
    CHECK(scene.properties->meshes.Size() == 2);

    FlipSet(scene, ObjectHandle{}, FlipSuffix, FlipThreeFrames);
    auto empty = FlipRebuild(scene, lookup);
    REQUIRE(empty);
    CHECK(empty.Value().status == PlumeMeshFlipbookStatus::Rebuilt);
    CHECK(scene.properties->meshes.IsEmpty());

    FlipSet(scene, rock, FlipSuffix, FlipOneFrame);
    auto single = FlipRebuild(scene, lookup);
    REQUIRE(single);
    CHECK(single.Value().status == PlumeMeshFlipbookStatus::Rebuilt);
    REQUIRE(scene.properties->meshes.Size() == 1);
    CHECK(FlipMeshAt(scene, 0) == rock);

    FlipSet(scene, rock, "_frame", FlipThreeFrames);
    auto noToken = FlipRebuild(scene, lookup);
    REQUIRE(noToken);
    CHECK(noToken.Value().status == PlumeMeshFlipbookStatus::MissingFrameNumber);
    REQUIRE(scene.properties->meshes.Size() == 1);
    CHECK(FlipMeshAt(scene, 0) == rock);
    CHECK(logs.Count(LogLevel::Warning, FlipMissingToken) == 1);

    // 토큰은 대소문자를 구분한다({Frame_Number}는 토큰 없음).
    FlipSet(scene, rock, "_{Frame_Number}", FlipThreeFrames);
    auto otherCase = FlipRebuild(scene, lookup);
    REQUIRE(otherCase);
    CHECK(otherCase.Value().status == PlumeMeshFlipbookStatus::MissingFrameNumber);
    CHECK(logs.Count(LogLevel::Warning, FlipMissingToken) == 2);
    CHECK(lookup.finds == 0);
}

TEST(PlumeTools_FlipbookNames) {
    // Rock_01 + _{frame_number} 셋 → Rock_02·Rock_03. 자리 수 3 → Rock_002·Rock_003. 번호 없는 이름
    // → 기본 이름 전체·첫 번호 0(Rock_1). 토큰 뒤 문자열 → Rock_02_LOD.
    ToolsScene scene;
    REQUIRE(scene.ready);
    FlipLookup lookup;
    const ObjectHandle rock = FlipMesh(scene, lookup, "Rock_01", "/Game/Fx/Rock_01");
    const ObjectHandle second = FlipMesh(scene, lookup, "Rock_02", "/Game/Fx/Rock_02");
    const ObjectHandle third = FlipMesh(scene, lookup, "Rock_03", "/Game/Fx/Rock_03");
    const ObjectHandle padded2 = FlipMesh(scene, lookup, "Rock_002", "/Game/Fx/Rock_002");
    const ObjectHandle padded3 = FlipMesh(scene, lookup, "Rock_003", "/Game/Fx/Rock_003");
    const ObjectHandle plain = FlipMesh(scene, lookup, "Rock", "/Game/Fx/Rock");
    const ObjectHandle plain1 = FlipMesh(scene, lookup, "Rock_1", "/Game/Fx/Rock_1");
    const ObjectHandle lod1 = FlipMesh(scene, lookup, "Rock_01_LOD", "/Game/Fx/Rock_01_LOD");
    const ObjectHandle lod2 = FlipMesh(scene, lookup, "Rock_02_LOD", "/Game/Fx/Rock_02_LOD");

    FlipSet(scene, rock, FlipSuffix, FlipThreeFrames, FlipTwoDigits);
    auto made = FlipRebuild(scene, lookup);
    REQUIRE(made);
    CHECK(made.Value().status == PlumeMeshFlipbookStatus::Rebuilt);
    CHECK(made.Value().missingFrames == 0);
    REQUIRE(scene.properties->meshes.Size() == FlipThreeFrames);
    CHECK(FlipMeshAt(scene, 0) == rock);
    CHECK(FlipMeshAt(scene, 1) == second);
    CHECK(FlipMeshAt(scene, 2) == third);

    FlipSet(scene, rock, FlipSuffix, FlipThreeFrames, FlipThreeDigits);
    REQUIRE(FlipRebuild(scene, lookup));
    REQUIRE(scene.properties->meshes.Size() == FlipThreeFrames);
    CHECK(FlipMeshAt(scene, 1) == padded2);
    CHECK(FlipMeshAt(scene, 2) == padded3);

    FlipSet(scene, plain, FlipSuffix, FlipTwoFrames);
    REQUIRE(FlipRebuild(scene, lookup));
    REQUIRE(scene.properties->meshes.Size() == FlipTwoFrames);
    CHECK(FlipMeshAt(scene, 1) == plain1);

    FlipSet(scene, lod1, "_{frame_number}_LOD", FlipTwoFrames, FlipTwoDigits);
    REQUIRE(FlipRebuild(scene, lookup));
    REQUIRE(scene.properties->meshes.Size() == FlipTwoFrames);
    CHECK(FlipMeshAt(scene, 1) == lod2);
}

TEST(PlumeTools_FlipbookTwoTokens) {
    // 모든 토큰을 맞춘다: Rock_01_01 → Rock_02_02. 값이 다른 Rock_01_02는 불일치라 이름 전체가 기본
    // 이름이고 첫 번호 0이다(다음 Rock_01_02_1_1).
    ToolsScene scene;
    REQUIRE(scene.ready);
    FlipLookup lookup;
    const ObjectHandle same = FlipMesh(scene, lookup, "Rock_01_01", "/Game/Fx/Rock_01_01");
    const ObjectHandle next = FlipMesh(scene, lookup, "Rock_02_02", "/Game/Fx/Rock_02_02");
    const ObjectHandle differ = FlipMesh(scene, lookup, "Rock_01_02", "/Game/Fx/Rock_01_02");
    const ObjectHandle whole = FlipMesh(scene, lookup, "Rock_01_02_1_1", "/Game/Fx/Rock_01_02_1_1");

    FlipSet(scene, same, "_{frame_number}_{frame_number}", FlipTwoFrames, FlipTwoDigits);
    REQUIRE(FlipRebuild(scene, lookup));
    REQUIRE(scene.properties->meshes.Size() == FlipTwoFrames);
    CHECK(FlipMeshAt(scene, 1) == next);

    FlipSet(scene, differ, "_{frame_number}_{frame_number}", FlipTwoFrames);
    REQUIRE(FlipRebuild(scene, lookup));
    REQUIRE(scene.properties->meshes.Size() == FlipTwoFrames);
    CHECK(FlipMeshAt(scene, 1) == whole);
}

TEST(PlumeTools_FlipbookBounds) {
    // int32를 넘는 숫자 열은 불일치(Rock_99999999999_1). 마지막 번호가 int32를 넘으면
    // InvalidArgument· Error 로그·목록 그대로. 폴더 없는 경로는 이름만으로 찾는다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ToolsScene scene;
    REQUIRE(scene.ready);
    FlipLookup lookup;
    const ObjectHandle huge =
        FlipMesh(scene, lookup, "Rock_99999999999", "/Game/Fx/Rock_99999999999");
    const ObjectHandle hugeNext =
        FlipMesh(scene, lookup, "Rock_99999999999_1", "/Game/Fx/Rock_99999999999_1");
    const ObjectHandle top = FlipMesh(scene, lookup, "Rock_2147483647", "/Game/Fx/Rock_2147483647");
    const ObjectHandle bare = FlipMesh(scene, lookup, "Bare_01", "Bare_01");
    const ObjectHandle bareNext = FlipMesh(scene, lookup, "Bare_02", "Bare_02");
    const ObjectHandle root = FlipMesh(scene, lookup, "Root_01", "/Root_01");
    const ObjectHandle rootNext = FlipMesh(scene, lookup, "Root_02", "/Root_02");

    FlipSet(scene, huge, FlipSuffix, FlipTwoFrames);
    REQUIRE(FlipRebuild(scene, lookup));
    REQUIRE(scene.properties->meshes.Size() == FlipTwoFrames);
    CHECK(FlipMeshAt(scene, 1) == hugeNext);

    FlipSet(scene, top, FlipSuffix, FlipTwoFrames);
    auto overflow = FlipRebuild(scene, lookup);
    REQUIRE(!overflow);
    CHECK(overflow.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, FlipRangeError) == 1);
    REQUIRE(scene.properties->meshes.Size() == FlipTwoFrames);
    CHECK(FlipMeshAt(scene, 1) == hugeNext);

    FlipSet(scene, bare, FlipSuffix, FlipTwoFrames, FlipTwoDigits);
    REQUIRE(FlipRebuild(scene, lookup));
    REQUIRE(scene.properties->meshes.Size() == FlipTwoFrames);
    CHECK(FlipMeshAt(scene, 1) == bareNext);

    // 폴더가 빈 글이어도 `/`가 있으면 붙인다(/Root_02).
    FlipSet(scene, root, FlipSuffix, FlipTwoFrames, FlipTwoDigits);
    REQUIRE(FlipRebuild(scene, lookup));
    REQUIRE(scene.properties->meshes.Size() == FlipTwoFrames);
    CHECK(FlipMeshAt(scene, 1) == rootNext);
}

TEST(PlumeTools_FlipbookMissingFrame) {
    // 없는 프레임은 메시 없는 원소·Warning 하나·missingFrames다(다음 프레임은 계속 찾는다).
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ToolsScene scene;
    REQUIRE(scene.ready);
    FlipLookup lookup;
    const ObjectHandle rock = FlipMesh(scene, lookup, "Rock_01", "/Game/Fx/Rock_01");
    const ObjectHandle third = FlipMesh(scene, lookup, "Rock_03", "/Game/Fx/Rock_03");
    FlipSet(scene, rock, FlipSuffix, FlipThreeFrames, FlipTwoDigits);
    auto made = FlipRebuild(scene, lookup);
    REQUIRE(made);
    CHECK(made.Value().status == PlumeMeshFlipbookStatus::Rebuilt);
    CHECK(made.Value().missingFrames == 1);
    REQUIRE(scene.properties->meshes.Size() == FlipThreeFrames);
    CHECK(FlipMeshAt(scene, 1).IsNull());
    CHECK(FlipMeshAt(scene, 2) == third);
    CHECK(logs.CountWith(LogLevel::Warning, FlipMissingFrame, "Path=/Game/Fx/Rock_02;") == 1);
}

TEST(PlumeTools_FlipbookRebuildFieldsAndLodRange) {
    // 다시 만들 필드 여섯과 그 밖 필드, LOD 범위 규칙 경계 값.
    constexpr StringView rebuild[] = {"enableMeshFlipbook",   "firstFlipbookFrame",
                                      "flipbookSuffixFormat", "flipbookSuffixNumDigits",
                                      "numFlipbookFrames",    "mesh"};
    for (const StringView field : rebuild) {
        CHECK(PlumeMeshListRebuildField(field));
    }

    CHECK(!PlumeMeshListRebuildField("lodLevel"));
    CHECK(!PlumeMeshListRebuildField("Mesh"));
    CHECK(!PlumeMeshListRebuildField(""));

    const struct {
        IntVec2 input;
        IntVec2 expected;
    } cases[] = {{IntVec2(FlipLodBelow, 0), IntVec2(0, FlipLodLow)},
                 {IntVec2(0, 0), IntVec2(0, FlipLodLow)},
                 {IntVec2(FlipMaxLods - 1, FlipMaxLods), IntVec2(FlipMaxLods - 1, FlipMaxLods)},
                 {IntVec2(FlipMaxLods, FlipMaxLods + 1), IntVec2(FlipMaxLods - 1, FlipMaxLods)},
                 {IntVec2(FlipLodAbove, FlipLodMid), IntVec2(FlipLodMid - 1, FlipLodMid)},
                 {IntVec2(FlipLodMid, FlipLodMid), IntVec2(FlipLodMid - 1, FlipLodMid)},
                 {IntVec2(FlipLodLow, FlipLodHigh), IntVec2(FlipLodLow, FlipLodHigh)}};
    for (const auto& item : cases) {
        const IntVec2 clamped = PlumeClampMeshLodRange(item.input);
        CHECK(clamped.x == item.expected.x);
        CHECK(clamped.y == item.expected.y);
    }
}

} // namespace rocks::plume_tools_test
#endif
