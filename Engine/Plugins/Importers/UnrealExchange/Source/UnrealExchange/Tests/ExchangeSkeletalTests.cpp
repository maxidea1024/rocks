#include "ExchangeMeshTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <UnrealExchange/ExchangeClothSettings.h>
#include <UnrealExchange/ExchangeSkeletalMesh.h>
#include <UnrealExchange/ExchangeSkeletalMeshSettings.h>
#include <UnrealExchange/ExchangeSkeleton.h>
#include <UnrealExchange/ExchangeSkeletonSettings.h>
#include <stdio.h>

// 교환 스켈레톤·스킨 메시 → 임포트 명세 변환 시험이다(Docs/Design/UnrealExchange 6.4절 10번 —
// UX7b1): golden 스켈레톤 둘·스킨 메시 셋의 변환(본·리타깃·커브·슬롯·LOD 설정의 이름 바꾼 행과
// enum 대응·morph 속성 적재), 경로 편집한 사본으로 가상 본·소켓·가중치 프로필·BonesToRemove·
// LODMaterialMap·Unsupported·형식 거부, 합성 천 덤프(20.2절 — 설정·LOD·정규화·바인딩·경고·거부).
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_skeletal_tests_file {

namespace {

constexpr StringView ColumnSkeletonPath =
    "/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column_Skeleton.SK_Column_Skeleton";
constexpr StringView ColumnPath = "/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column.SK_Column";
constexpr StringView ColumnPhysicsPath =
    "/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column_PhysicsAsset.SK_Column_PhysicsAsset";
constexpr StringView CubeSkeletonPath =
    "/Engine/EngineMeshes/SkeletalCube_Skeleton.SkeletalCube_Skeleton";
constexpr StringView CubePath = "/Engine/EngineMeshes/SkeletalCube.SkeletalCube";
constexpr StringView SoftTargetPath = "/Game/RxGolden/SK_SoftTarget.SK_SoftTarget";
constexpr StringView GridMaterialPath =
    "/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial";
// golden SK_Column 값이다(관절 둘 기둥 — Tip은 Root 위 100 cm, LOD 0 축소 설정).
constexpr double ColumnTipHeight = 100.0;
constexpr uint32 ColumnMaxTriangles = 4;
constexpr uint32 ColumnMaxVertices = 6;
constexpr double ColumnWelding = 0.1;
constexpr double ColumnNormalsThreshold = 60.0;
constexpr double ColumnHysteresis = 0.02;
constexpr uint32 ColumnVertices = 12;

// golden 묶음 에셋 하나와 그 blob byte다.
struct GoldenAsset {
    explicit GoldenAsset(Allocator& allocator) noexcept : bytes(allocator), blobs(allocator) {
    }

    uint32 index = ExchangeNoIndex;
    Array<Array<uint8>> bytes;
    Array<Span<const uint8>> blobs;
};

struct Golden {
    explicit Golden(Allocator& allocator) noexcept
        : bundle(allocator), columnSkeleton(allocator), column(allocator), cubeSkeleton(allocator),
          cube(allocator), softTarget(allocator) {
    }

    const ExchangeAsset& Asset(const GoldenAsset& item) const noexcept {
        return bundle.Assets()[item.index];
    }

    ExchangeBundle bundle;
    GoldenAsset columnSkeleton;
    GoldenAsset column;
    GoldenAsset cubeSkeleton;
    GoldenAsset cube;
    GoldenAsset softTarget;
};

bool LoadAsset(const ExchangeBundle& bundle, StringView path, GoldenAsset& out) noexcept {
    out.index = FindAsset(bundle, path);
    return out.index != ExchangeNoIndex && LoadBlobs(bundle, out.index, out.bytes, out.blobs);
}

bool OpenGolden(Allocator& allocator, Golden& golden) noexcept {
    StringBuilder<512> directory(allocator);
    ExchangeDiagnostics diagnostics(allocator);
    return FixtureSourcePath("Golden.rxbundle", directory) &&
           ReadExchangeBundle(platform::PhysicalFileSystem(), directory.View(), {}, golden.bundle,
                              diagnostics) &&
           LoadAsset(golden.bundle, ColumnSkeletonPath, golden.columnSkeleton) &&
           LoadAsset(golden.bundle, ColumnPath, golden.column) &&
           LoadAsset(golden.bundle, CubeSkeletonPath, golden.cubeSkeleton) &&
           LoadAsset(golden.bundle, CubePath, golden.cube) &&
           LoadAsset(golden.bundle, SoftTargetPath, golden.softTarget);
}

template <class Converted>
usize CountWarnings(const Converted& converted, AssetDiagnosticCode code, uint64 detail,
                    StringView key = {}) noexcept {
    usize count = 0;
    for (const ExchangeSettingWarning& warning : converted.Warnings()) {
        count += warning.code == code && warning.detail == detail &&
                         (key.IsEmpty() || warning.key == key)
                     ? 1
                     : 0;
    }

    return count;
}

template <class Converted>
void PrintWarnings(const Converted& converted) noexcept {
    for (const ExchangeSettingWarning& warning : converted.Warnings()) {
        printf("    warning %s detail %llu key %.*s\n", AssetDiagnosticName(warning.code),
               static_cast<unsigned long long>(warning.detail),
               static_cast<int>(warning.key.ByteCount()), warning.key.Data());
    }
}

uint64 SkeletonRow(StringView key) noexcept {
    const Span<const ExchangeSettingRow> rows = ExchangeSkeletonSettingRows();
    for (usize index = 0; index < rows.Size(); ++index) {
        if (rows[index].ueKey == key) {
            return index;
        }
    }

    return ExchangeUnknownSettingDetail;
}

uint64 MeshRow(StringView key) noexcept {
    const Span<const ExchangeSettingRow> rows = ExchangeSkeletalMeshSettingRows();
    for (usize index = 0; index < rows.Size(); ++index) {
        if (rows[index].ueKey == key) {
            return index;
        }
    }

    return ExchangeUnknownSettingDetail;
}

// 편집한 스켈레톤 변환이다.
struct SkeletonAttempt {
    explicit SkeletonAttempt(Allocator& allocator) noexcept
        : edited(allocator), skeleton(allocator) {
    }

    EditedAsset edited;
    ExchangeSkeleton skeleton;
    ExchangeMeshFailure failure;
    ErrorCode error = ErrorCode::None;
};

void RunSkeleton(MeshEnv& env, Allocator& allocator, const Golden& golden, const GoldenAsset& base,
                 Span<const JsonEdit> edits, SkeletonAttempt& attempt) noexcept {
    if (!Edit(allocator, golden.Asset(base), base.blobs.View(), edits, attempt.edited)) {
        attempt.error = ErrorCode::InvalidArgument;
        return;
    }

    ExchangeSkeletonInput input{&attempt.edited.asset, nullptr, &env.objects, env.access};
    auto built = attempt.skeleton.Build(input, attempt.failure);
    attempt.error = built ? ErrorCode::None : built.Error();
}

// 편집한 스킨 메시 변환이다.
struct MeshAttempt {
    explicit MeshAttempt(Allocator& allocator) noexcept : edited(allocator), mesh(allocator) {
    }

    EditedAsset edited;
    ExchangeSkeletalMesh mesh;
    ExchangeMeshFailure failure;
    ErrorCode error = ErrorCode::None;
};

void RunMesh(MeshEnv& env, Allocator& allocator, const Golden& golden, const GoldenAsset& base,
             Span<const JsonEdit> edits, MeshAttempt& attempt,
             const OrderedMap<String, AssetId>* references = nullptr) noexcept {
    if (!Edit(allocator, golden.Asset(base), base.blobs.View(), edits, attempt.edited)) {
        attempt.error = ErrorCode::InvalidArgument;
        return;
    }

    ExchangeSkeletalMeshInput input{&attempt.edited.asset, attempt.edited.blobs.View(), references,
                                    &env.objects, env.access};
    auto built = attempt.mesh.Build(input, attempt.failure);
    attempt.error = built ? ErrorCode::None : built.Error();
}

bool SkeletonRejects(MeshEnv& env, Allocator& allocator, const Golden& golden,
                     const GoldenAsset& base, const JsonEdit& edit, AssetDiagnosticCode code,
                     uint64 detail) noexcept {
    SkeletonAttempt attempt(allocator);
    RunSkeleton(env, allocator, golden, base, Span<const JsonEdit>(&edit, 1), attempt);
    const bool ok = attempt.error == ErrorCode::CorruptData && attempt.failure.code == code &&
                    attempt.failure.detail == detail;
    if (!ok) {
        printf("    skeleton %.*s: error %d code %s detail %llu\n",
               static_cast<int>(edit.path.ByteCount()), edit.path.Data(),
               static_cast<int>(attempt.error), AssetDiagnosticName(attempt.failure.code),
               static_cast<unsigned long long>(attempt.failure.detail));
    }

    return ok;
}

bool MeshRejects(MeshEnv& env, Allocator& allocator, const Golden& golden, const GoldenAsset& base,
                 const JsonEdit& edit, AssetDiagnosticCode code, uint64 detail) noexcept {
    MeshAttempt attempt(allocator);
    RunMesh(env, allocator, golden, base, Span<const JsonEdit>(&edit, 1), attempt);
    const bool ok = attempt.error == ErrorCode::CorruptData && attempt.failure.code == code &&
                    attempt.failure.detail == detail;
    if (!ok) {
        printf("    mesh %.*s: error %d code %s detail %llu\n",
               static_cast<int>(edit.path.ByteCount()), edit.path.Data(),
               static_cast<int>(attempt.error), AssetDiagnosticName(attempt.failure.code),
               static_cast<unsigned long long>(attempt.failure.detail));
    }

    return ok;
}

// 합성 천 덤프의 바꿀 수 있는 조각이다(UE UClothingAssetCommon 덤프 모양 — 11.5절).
struct ClothDump {
    StringView name = "Cape";
    // UE FGuid 칸은 int32라 상위 비트가 켜진 칸은 음수로 덤프된다.
    StringView guidD = "-1";
    StringView lodMap = "[0, 0]";
    StringView boneIndices = "[0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]";
    StringView sharedIterations = "3";
    StringView vertexColors = R"([{"B": 3, "G": 2, "R": 1, "A": 4}, {"B": 0, "G": 0, "R": 255, )"
                              R"("A": 255}, {"B": 255, "G": 255, "R": 255, "A": 0}])";
};

constexpr StringView ClothPhysicsPath = "/Game/RxGolden/PA_Cape.PA_Cape";

// 천 하나의 덤프 JSON을 out 뒤에 쓴다. 정점 셋(삼각형 하나), 정점마다 UE 가져오기처럼 12칸을 모두
// 채운 영향(첫 칸만 가중치 1), 칠한 map 둘(MaxDistance·Rocks에 없는 대상 150), 설정 셋(Chaos 둘과
// 다른 solver 하나)이다.
bool WriteClothDump(const ClothDump& dump, StringBuilder<>& out) noexcept {
    const StringView bone = R"({"NumInfluences": 12, "BoneIndices": )";
    const StringView weights = R"(, "BoneWeights": [1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]})";
    bool ok =
        out.TryAppend(R"({"subobject": "SK_Column.)") && out.TryAppend(dump.name) &&
        out.TryAppend(R"(", "class": "/Script/ClothingSystemRuntimeCommon.)"
                      R"(ClothingAssetCommon", "properties": {"PhysicsAsset": {"objectPath": ")") &&
        out.TryAppend(ClothPhysicsPath) &&
        out.TryAppend(R"("}, "ClothConfigs": [{"key": "ChaosClothConfig", "value": )"
                      R"({"subobject": "SK_Column.Cape.ChaosClothConfig", "class": )"
                      R"("/Script/ChaosCloth.ChaosClothConfig", "properties": {"MassMode": )"
                      R"("UniformMass", "UniformMass": 0.25, "EdgeStiffnessWeighted": )"
                      R"({"Low": 0.5, "High": 0.75}, "bUseCCD": true, "Gravity": {"X": 0, )"
                      R"("Y": 0, "Z": -500}, "bUseContinuousCollisionDetection": true, )"
                      R"("Unknown": 1}}}, {"key": "ChaosClothSharedSimConfig", "value": )"
                      R"({"subobject": "SK_Column.Cape.Shared", "class": )"
                      R"("/Script/ChaosCloth.ChaosClothSharedSimConfig", "properties": )"
                      R"({"IterationCount": )") &&
        out.TryAppend(dump.sharedIterations) &&
        out.TryAppend(R"(, "MaxIterationCount": 8, "SubdivisionCount": 2, )"
                      R"("bUseLocalSpaceSimulation": true, "bUseXPBDConstraints": false}}}, )"
                      R"({"key": "ClothConfigNv", "value": {"subobject": "SK_Column.Cape.Nv", )"
                      R"("class": "/Script/ClothingSystemRuntimeNv.ClothConfigNv", )"
                      R"("properties": {}}}], "LodData": [{"PhysicalMeshData": {"Vertices": )"
                      R"([{"X": 0, "Y": 0, "Z": 0}, {"X": 10, "Y": 0, "Z": 0}, {"X": 0, )"
                      R"("Y": 10, "Z": 0}], "Normals": [{"X": 0, "Y": 0, "Z": 1}, {"X": 0, )"
                      R"("Y": 0, "Z": 1}, {"X": 0, "Y": 0, "Z": 1}], "VertexColors": )") &&
        out.TryAppend(dump.vertexColors) &&
        out.TryAppend(R"(, "Indices": [0, 1, 2], "WeightMaps": [{"key": 1, "value": )"
                      R"({"Values": [], "Name": "None", "CurrentTarget": 1, "bEnabled": )"
                      R"(true}}], "InverseMasses": [], "BoneData": [)");
    for (usize vertex = 0; ok && vertex < 3; ++vertex) {
        ok = (vertex == 0 || out.TryAppend(", ")) && out.TryAppend(bone) &&
             out.TryAppend(dump.boneIndices) && out.TryAppend(weights);
    }

    return ok &&
           out.TryAppend(R"(], "SelfCollisionVertexSet": [], "MaxBoneWeights": 4, )"
                         R"("NumFixedVerts": 1, "SelfCollisionIndices": []}, )"
                         R"("bUseMultipleInfluences": true, "SkinningKernelRadius": 50, )"
                         R"("bSmoothTransition": true, "PointWeightMaps": [{"Values": [0, 1, 1], )"
                         R"("Name": "Max", "CurrentTarget": 1, "bEnabled": true}, {"Values": )"
                         R"([1, 1, 1], "Name": "Custom", "CurrentTarget": 150, "bEnabled": )"
                         R"(true}]}], "LodMap": )") &&
           out.TryAppend(dump.lodMap) &&
           out.TryAppend(
               R"(, "UsedBoneNames": ["Root"], "UsedBoneIndices": [0], )"
               R"("ReferenceBoneIndex": 0, "AssetGuid": {"A": 1, "B": 2, "C": 3, "D": )") &&
           out.TryAppend(dump.guidD) && out.TryAppend("}}}");
}

// 천 덤프 배열 JSON이다.
bool WriteClothArray(Span<const ClothDump> dumps, StringBuilder<>& out) noexcept {
    bool ok = static_cast<bool>(out.TryAppend("["));
    for (usize index = 0; ok && index < dumps.Size(); ++index) {
        ok = (index == 0 || out.TryAppend(", ")) && WriteClothDump(dumps[index], out);
    }

    return ok && out.TryAppend("]");
}

constexpr StringView ClothBinding =
    R"([{"section": 0, "assetGuid": {"A": 1, "B": 2, "C": 3, "D": -1}, "assetLod": 0}])";

} // namespace

// golden 스켈레톤 둘: 본·부모·기준 pose·리타깃 방식·커브, 경고 없음.
TEST(UnrealExchange_SkeletonGolden) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        Golden golden(allocator);
        REQUIRE(OpenGolden(allocator, golden));
        ExchangeSkeleton column(allocator);
        ExchangeMeshFailure failure;
        ExchangeSkeletonInput input{&golden.Asset(golden.columnSkeleton), nullptr, &env.objects,
                                    env.access};
        REQUIRE(column.Build(input, failure));
        const SkeletonImportSpec& spec = column.Spec();
        REQUIRE(spec.bones.Size() == 2);
        CHECK(spec.bones[0].name == "Root" && spec.bones[0].parentIndex == NoParentBone &&
              spec.bones[1].name == "Tip" && spec.bones[1].parentIndex == 0 &&
              Near(spec.bones[1].referencePose.translation.z, ColumnTipHeight) &&
              Near(spec.bones[1].referencePose.rotation.w, 1.0) &&
              Near(spec.bones[1].referencePose.scale.x, 1.0));
        REQUIRE(spec.retargetModes.Size() == 2);
        CHECK(spec.retargetModes[1] == BoneTranslationRetarget::Animation);
        REQUIRE(spec.curves.Size() == 1);
        CHECK(spec.curves[0].name == "Bulge" && spec.curves[0].isMorphTarget &&
              !spec.curves[0].isMaterial && spec.curves[0].linkedBones.IsEmpty() &&
              spec.curves[0].maxLod == 255);
        CHECK(spec.virtualBones.IsEmpty() && spec.sockets.IsEmpty() && spec.replaceOnReimport);
        CHECK(column.Warnings().IsEmpty());
        PrintWarnings(column);

        ExchangeSkeleton cube(allocator);
        ExchangeSkeletonInput cubeInput{&golden.Asset(golden.cubeSkeleton), nullptr, &env.objects,
                                        env.access};
        REQUIRE(cube.Build(cubeInput, failure));
        CHECK(cube.Spec().bones.Size() == 2 && cube.Spec().curves.IsEmpty() &&
              cube.Warnings().IsEmpty());
        // 두 번 부를 수 없다, 스켈레톤이 아닌 에셋.
        CHECK(cube.Build(cubeInput, failure).Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::InvalidSource);
        ExchangeSkeleton wrong(allocator);
        ExchangeSkeletonInput meshInput{&golden.Asset(golden.column), nullptr, &env.objects,
                                        env.access};
        CHECK(wrong.Build(meshInput, failure).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 스켈레톤 편집: 가상 본·소켓·AssetUserData·Unsupported·형식 거부.
TEST(UnrealExchange_SkeletonEdits) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        Golden golden(allocator);
        REQUIRE(OpenGolden(allocator, golden));
        constexpr StringView VirtualBones =
            R"([{"SourceBoneName": "Root", "TargetBoneName": "Tip", "VirtualBoneName": "VB Root_Tip"}])";
        constexpr StringView Sockets =
            R"([{"subobject": "SkeletalMeshSocket_0", "class": "/Script/Engine.SkeletalMeshSocket",)"
            R"( "properties": {"SocketName": "Hand", "BoneName": "Tip",)"
            R"( "RelativeLocation": {"X": 1, "Y": 2, "Z": 3},)"
            R"( "RelativeRotation": {"Pitch": 0, "Yaw": 90, "Roll": 0},)"
            R"( "RelativeScale": {"X": 2, "Y": 2, "Z": 2}, "bForceAlwaysAnimated": false}}])";
        constexpr StringView UserData =
            R"([{"subobject": "AnimCurveMetaData_0", "class": "/Script/Engine.AnimCurveMetaData",)"
            R"( "properties": {}}, {"subobject": "Extra", "class": "/Script/Foo.Bar", "properties": {}}])";
        const JsonEdit edits[] = {
            {"settings.VirtualBones", VirtualBones},
            {"settings.Sockets", Sockets},
            {"settings.AssetUserData", UserData},
            {"settings.AssetUserDataEditorOnly", UserData},
            {"settings.SlotGroups",
             R"([{"GroupName": "Body", "SlotNames": ["Arms", "Legs"]}, {"GroupName": "Face", "SlotNames": []}])"},
            {"settings.bUnknownThing", "1"},
            {"data.bones.1.retargetMode", R"("OrientAndScale")"},
            {"data.curves.0.linkedBones", R"(["Tip"])"},
        };
        SkeletonAttempt attempt(allocator);
        RunSkeleton(env, allocator, golden, golden.columnSkeleton, edits, attempt);
        REQUIRE(attempt.error == ErrorCode::None);
        const SkeletonImportSpec& spec = attempt.skeleton.Spec();
        REQUIRE(spec.virtualBones.Size() == 1 && spec.sockets.Size() == 1);
        CHECK(spec.virtualBones[0].sourceBone == "Root" &&
              spec.virtualBones[0].targetBone == "Tip" &&
              spec.virtualBones[0].name == "VB Root_Tip");
        const SkeletonImportSocket& socket = spec.sockets[0];
        CHECK(socket.name == "Hand" && socket.boneName == "Tip" &&
              Near(socket.relativeLocation.z, 3.0) && Near(socket.relativeRotation.yaw, 90.0) &&
              Near(socket.relativeScale.y, 2.0) && !socket.forceAlwaysAnimated);
        CHECK(spec.retargetModes[1] == BoneTranslationRetarget::OrientAndScale);
        REQUIRE(spec.curves.Size() == 1 && spec.curves[0].linkedBones.Size() == 1);
        CHECK(spec.curves[0].linkedBones[0] == "Tip");
        REQUIRE(spec.slotGroups.Size() == 2 && spec.slotGroups[0].slots.Size() == 2);
        CHECK(spec.slotGroups[0].name == "Body" && spec.slotGroups[0].slots[1] == "Legs" &&
              spec.slotGroups[1].name == "Face" && spec.slotGroups[1].slots.IsEmpty());
        CHECK(attempt.skeleton.Warnings().Size() == 3);
        CHECK(CountWarnings(attempt.skeleton, AssetDiagnosticCode::UnsupportedSetting,
                            SkeletonRow("AssetUserDataEditorOnly"),
                            "AssetUserDataEditorOnly") == 1);
        CHECK(CountWarnings(attempt.skeleton, AssetDiagnosticCode::UnsupportedSetting,
                            SkeletonRow("AssetUserData"), "AssetUserData") == 1);
        CHECK(CountWarnings(attempt.skeleton, AssetDiagnosticCode::UnsupportedSetting,
                            ExchangeUnknownSettingDetail) == 1);
        PrintWarnings(attempt.skeleton);

        // 이름이 None인 그룹과 슬롯은 빼고 경고 하나를 낸다. 뒤의 그룹은 제 슬롯을 가리킨다.
        const JsonEdit unnamed[] = {{"settings.SlotGroups",
                                     R"([{"GroupName": "None", "SlotNames": ["Lost"]}, )"
                                     R"({"GroupName": "Body", "SlotNames": ["None", "Arms"]}, )"
                                     R"({"GroupName": "Face", "SlotNames": ["Eyes"]}])"}};
        SkeletonAttempt named(allocator);
        RunSkeleton(env, allocator, golden, golden.columnSkeleton, unnamed, named);
        REQUIRE(named.error == ErrorCode::None);
        const Span<const SkeletonImportSlotGroup> groups = named.skeleton.Spec().slotGroups;
        REQUIRE(groups.Size() == 2 && groups[0].slots.Size() == 1 && groups[1].slots.Size() == 1);
        CHECK(groups[0].name == "Body" && groups[0].slots[0] == "Arms" &&
              groups[1].name == "Face" && groups[1].slots[0] == "Eyes");
        CHECK(CountWarnings(named.skeleton, AssetDiagnosticCode::UnsupportedSetting,
                            SkeletonRow("SlotGroups"), "SlotGroups") == 1);

        // 블렌드 프로필(21.8절): 쓸 수 없는 항목은 고치고 프로필마다 한 번 알린다. 뒤의 프로필은 제
        // 본을 가리킨다.
        const JsonEdit profiles[] = {
            {"settings.BlendProfiles",
             R"([{"subobject": "Fast", "class": "/Script/Engine.BlendProfile", "properties": )"
             R"({"OwningSkeleton": {"objectPath": "/Game/A/Sk.Sk"}, "ProfileEntries": )"
             R"([{"BoneReference": {"BoneName": "Tip"}, "BlendScale": 0.5}, )"
             R"({"BoneReference": {"BoneName": "Root"}, "BlendScale": 0}], "Mode": "TimeFactor"}}, )"
             R"({"subobject": "Mask", "class": "/Script/Engine.BlendProfile", "properties": )"
             R"({"ProfileEntries": [{"BoneReference": {"BoneName": "Tip"}, "BlendScale": 1}], )"
             R"("Mode": "BlendMask"}}, )"
             R"({"subobject": "Fixed", "class": "/Script/Engine.BlendProfile", "properties": )"
             R"({"ProfileEntries": [{"BoneReference": {"BoneName": "None"}, "BlendScale": 2}, )"
             R"({"BoneReference": {"BoneName": "Tip"}, "BlendScale": -3}, )"
             R"({"BoneReference": {"BoneName": "TIP"}, "BlendScale": 4}, )"
             R"({"BoneReference": {"BoneName": "Root"}, "BlendScale": -3}]}}, )"
             R"({"subobject": "Extreme", "class": "/Script/Engine.BlendProfile", "properties": )"
             R"({"ProfileEntries": [{"BoneReference": {"BoneName": "Tip"}, "BlendScale": "nan"}, )"
             R"({"BoneReference": {"BoneName": "Tip"}, "BlendScale": "inf"}, )"
             R"({"BoneReference": {"BoneName": "Root"}, "BlendScale": "-inf"}]}}, )"
             R"({"subobject": "Empty", "class": "/Script/Engine.BlendProfile", "properties": )"
             R"({"ProfileEntries": [], "Mode": "WeightFactor"}}])"}};
        SkeletonAttempt blended(allocator);
        RunSkeleton(env, allocator, golden, golden.columnSkeleton, profiles, blended);
        REQUIRE(blended.error == ErrorCode::None);
        const Span<const SkeletonImportBlendProfile> made = blended.skeleton.Spec().blendProfiles;
        REQUIRE(made.Size() == 5 && made[0].bones.Size() == 2 && made[1].bones.Size() == 1 &&
                made[2].bones.Size() == 2 && made[3].bones.Size() == 1);
        CHECK(made[0].name == "Fast" && made[0].mode == BoneBlendProfileMode::TimeFactor &&
              made[0].bones[0].boneName == "Tip" && made[0].bones[0].scale == 0.5f &&
              made[0].bones[1].boneName == "Root" && made[0].bones[1].scale == 0.0f);
        CHECK(made[1].name == "Mask" && made[1].mode == BoneBlendProfileMode::BlendMask &&
              made[1].bones[0].boneName == "Tip" && made[1].bones[0].scale == 1.0f);
        CHECK(made[2].name == "Fixed" && made[2].mode == BoneBlendProfileMode::WeightFactor &&
              made[2].bones[0].boneName == "Tip" && made[2].bones[0].scale == 4.0f &&
              made[2].bones[1].boneName == "Root" && made[2].bones[1].scale == 0.0f);
        CHECK(made[3].name == "Extreme" && made[3].bones[0].boneName == "Root" &&
              made[3].bones[0].scale == 0.0f);
        CHECK(made[4].name == "Empty" && made[4].bones.IsEmpty());
        CHECK(blended.skeleton.Warnings().Size() == 2);
        CHECK(CountWarnings(blended.skeleton, AssetDiagnosticCode::UnsupportedSetting,
                            SkeletonRow("BlendProfiles"), "Fixed") == 1);
        CHECK(CountWarnings(blended.skeleton, AssetDiagnosticCode::UnsupportedSetting,
                            SkeletonRow("BlendProfiles"), "Extreme") == 1);

        const struct {
            JsonEdit edit;
            uint64 detail;
        } rejects[] = {
            {{"settings.BlendProfiles", R"([{"subobject": "Shared"}])"},
             SkeletonRow("BlendProfiles")},
            {{"settings.BlendProfiles", R"([{"properties": {"ProfileEntries": []}}])"},
             SkeletonRow("BlendProfiles")},
            {{"settings.BlendProfiles",
              R"([{"subobject": "Fast", "properties": {"ProfileEntries": [], "Mode": "Bogus"}}])"},
             SkeletonRow("BlendProfiles")},
            {{"settings.BlendProfiles",
              R"([{"subobject": "Fast", "properties": {"ProfileEntries": [{"BlendScale": 1}]}}])"},
             SkeletonRow("BlendProfiles")},
            {{"settings.BlendProfiles",
              R"([{"subobject": "Fast", "properties": {"ProfileEntries": )"
              R"([{"BoneReference": {"BoneName": "Tip"}}]}}])"},
             SkeletonRow("BlendProfiles")},
            {{"data.bones.1.retargetMode", R"("Bogus")"}, 1},
            {{"data.bones.1.retargetMode", ""}, 1},
            {{"data.bones.0.pose.rotation", "[0, 0, 1]"}, 0},
            {{"data.bones.0.parent", R"("x")"}, 0},
            {{"data.bones", "{}"}, 0},
            {{"data.curves.0.maxLod", "256"}, 0},
            {{"data.curves.0.linkedBones", "[1]"}, 0},
            {{"data.curves", "{}"}, 0},
            {{"settings.VirtualBones", R"([{"SourceBoneName": "Root"}])"},
             SkeletonRow("VirtualBones")},
            {{"settings.Sockets", R"([{"subobject": "Shared"}])"}, SkeletonRow("Sockets")},
            {{"settings.SlotGroups", R"([{"GroupName": "Body"}])"}, SkeletonRow("SlotGroups")},
            {{"settings.SlotGroups", R"([{"GroupName": "Body", "SlotNames": [1]}])"},
             SkeletonRow("SlotGroups")},
            {{"settings.AssetUserData", "{}"}, SkeletonRow("AssetUserData")},
        };
        for (const auto& item : rejects) {
            CHECK(SkeletonRejects(env, allocator, golden, golden.columnSkeleton, item.edit,
                                  AssetDiagnosticCode::CorruptBundle, item.detail));
        }

        // 번역 값 종류 위반(배열이어야 할 자리)은 InvalidSource다.
        SkeletonAttempt translate(allocator);
        const JsonEdit notArray[] = {{"settings.VirtualBones", "{}"}};
        RunSkeleton(env, allocator, golden, golden.columnSkeleton, notArray, translate);
        CHECK(translate.error == ErrorCode::CorruptData &&
              translate.failure.code == AssetDiagnosticCode::InvalidSource);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// golden 스킨 메시 셋: 본·LOD 원본(가중치·morph 속성)·LOD 설정(이름 바꾼 행·enum 대응)·슬롯·
// 스켈레톤·물리 에셋 참조, 경고 없음.
TEST(UnrealExchange_SkeletalMeshGolden) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        Golden golden(allocator);
        REQUIRE(OpenGolden(allocator, golden));
        OrderedMap<String, AssetId> references(allocator);
        const AssetId gridId{Guid{0x61, 0x62}};
        const AssetId skeletonId{Guid{0x71, 0x72}};
        String grid(allocator);
        String skeletonPath(allocator);
        REQUIRE(grid.TryAssign(GridMaterialPath) && skeletonPath.TryAssign(ColumnSkeletonPath));
        REQUIRE(references.Insert(Move(grid), gridId));
        REQUIRE(references.Insert(Move(skeletonPath), skeletonId));
        const AssetId physicsId{Guid{0x73, 0x74}};
        String physicsPath(allocator);
        REQUIRE(physicsPath.TryAssign(ColumnPhysicsPath));
        REQUIRE(references.Insert(Move(physicsPath), physicsId));

        ExchangeSkeletalMesh column(allocator);
        ExchangeMeshFailure failure;
        ExchangeSkeletalMeshInput input{&golden.Asset(golden.column), golden.column.blobs.View(),
                                        &references, &env.objects, env.access};
        REQUIRE(column.Build(input, failure));
        const SkeletalMeshImportSpec& spec = column.Spec();
        REQUIRE(spec.bones.Size() == 2 && spec.lods.Size() == 1);
        CHECK(spec.bones[1].name == "Tip" && spec.bones[1].parentIndex == 0);
        const SkeletalMeshImportLod& lod = spec.lods[0];
        REQUIRE(lod.source != nullptr);
        CHECK(lod.source == column.LodSource(0) && lod.bakedSource == nullptr &&
              lod.source->Count(MeshElement::Vertex) == ColumnVertices);
        CHECK(lod.source->FindAttribute(MeshElement::Vertex, "SkinWeights") != MeshNoAttribute &&
              lod.source->FindAttribute(MeshElement::Vertex, "Morph-Bulge") != MeshNoAttribute);
        CHECK(!lod.build.recomputeNormals && lod.build.recomputeTangents &&
              lod.build.useMikkTSpace && lod.build.boneInfluenceLimit == 0);
        CHECK(lod.reduction.terminationCriterion == SkeletalMeshReductionTermination::Triangles &&
              lod.reduction.reductionMethod == SkeletalMeshReductionMethod::Triangles &&
              lod.reduction.maxTriangles == ColumnMaxTriangles &&
              lod.reduction.maxVertices == ColumnMaxVertices &&
              lod.reduction.maxTrianglesFromPercent == NumericLimits<uint32>::Max() &&
              Near(lod.reduction.weldingThreshold, ColumnWelding) &&
              Near(lod.reduction.normalsThreshold, ColumnNormalsThreshold) &&
              lod.reduction.mergeCoincidentVertexBones && !lod.reduction.lockColorBoundaries &&
              lod.reduction.recalculateNormals);
        CHECK(Near(lod.screenSize, 1.0) && Near(lod.lodHysteresis, ColumnHysteresis) &&
              lod.lodMaterialMap.IsEmpty() && lod.bonesToRemove.IsEmpty() &&
              Near(lod.weightOfPrioritization, 1.0));
        REQUIRE(spec.slots.Size() == 1);
        CHECK(spec.slots[0].material == gridId && spec.slots[0].uvDensity.initialized);
        CHECK(spec.skeleton == skeletonId && spec.physicsAsset == physicsId &&
              spec.sockets.IsEmpty() && spec.skinWeightProfiles.IsEmpty() && spec.minLod == 0 &&
              !spec.virtualGeometry.enabled && spec.replaceSettingsOnReimport);
        CHECK(MeshRow("PhysicsAsset") ==
              static_cast<uint64>(ExchangeSkeletalMeshSettingRow::PhysicsAsset));
        CHECK(column.Warnings().IsEmpty());
        PrintWarnings(column);

        // 참조가 없으면 스켈레톤·머티리얼을 비운다(서비스가 보조 스켈레톤을 만든다).
        for (const GoldenAsset* item : {&golden.cube, &golden.softTarget}) {
            ExchangeSkeletalMesh mesh(allocator);
            ExchangeSkeletalMeshInput other{&golden.Asset(*item), item->blobs.View(), nullptr,
                                            &env.objects, env.access};
            REQUIRE(mesh.Build(other, failure));
            CHECK(mesh.Spec().skeleton == AssetId{} && mesh.Spec().lods.Size() == 1 &&
                  mesh.Spec().lods[0].source != nullptr && mesh.Spec().bones.Size() == 2);
            // 옛 에셋(bUseBackwardsCompatibleF16TruncUVs 참)의 LOD 설정 하나만 Rocks 필드가 없다.
            CHECK(mesh.Warnings().Size() == 1 &&
                  CountWarnings(mesh, AssetDiagnosticCode::UnsupportedSetting,
                                MeshRow("SourceModels"),
                                "bUseBackwardsCompatibleF16TruncUVs") == 1);
            PrintWarnings(mesh);
        }

        // 호출 계약: blob 수·스킨 메시가 아님·두 번 부름.
        ExchangeSkeletalMesh contract(allocator);
        ExchangeSkeletalMeshInput noBlobs{
            &golden.Asset(golden.column), {}, nullptr, &env.objects, env.access};
        CHECK(contract.Build(noBlobs, failure).Error() == ErrorCode::InvalidArgument);
        ExchangeSkeletalMesh wrong(allocator);
        ExchangeSkeletalMeshInput skeleton{&golden.Asset(golden.columnSkeleton),
                                           golden.columnSkeleton.blobs.View(), nullptr,
                                           &env.objects, env.access};
        CHECK(wrong.Build(skeleton, failure).Error() == ErrorCode::InvalidArgument);
        CHECK(column.Build(input, failure).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 스킨 메시 편집: enum 대응·LOD 목록·가중치 프로필·소켓·슬롯 멤버 경고·형식 거부.
TEST(UnrealExchange_SkeletalMeshEdits) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        Golden golden(allocator);
        REQUIRE(OpenGolden(allocator, golden));
        constexpr StringView Profiles =
            R"([{"Name": "Alt", "DefaultProfile": {"Default": true, "PerPlatform": []},)"
            R"( "DefaultProfileFromLODIndex": {"Default": 1, "PerPlatform": [{"key": "Mobile",)"
            R"( "value": 2}]}, "PerLODSourceFiles": []}])";
        constexpr StringView Sockets =
            R"([{"subobject": "S", "class": "/Script/Engine.SkeletalMeshSocket", "properties":)"
            R"( {"SocketName": "Muzzle", "BoneName": "Tip"}}])";
        // 표본 영역 둘(Plume 9.21.7절): 필터 있는 영역과 UE 기본 영역(이름 None, LOD -1).
        constexpr StringView Regions =
            R"([{"Name": "Arms", "LODIndex": 0, "bSupportUniformlyDistributedSampling": true,)"
            R"( "MaterialFilters": [{"MaterialName": "Skin"}, {"MaterialName": "None"}],)"
            R"( "BoneFilters": [{"BoneName": "Tip", "bIncludeOrExclude": false,)"
            R"( "bApplyToChildren": false}, {"BoneName": "Root", "bIncludeOrExclude": true,)"
            R"( "bApplyToChildren": true}]}, {"Name": "None", "LODIndex": -1,)"
            R"( "bSupportUniformlyDistributedSampling": false, "MaterialFilters": [],)"
            R"( "BoneFilters": []}])";
        const JsonEdit edits[] = {
            {"settings.SourceModels.0.ReductionSettings.TerminationCriterion",
             R"("SMTC_AbsTriangleOrVert")"},
            {"settings.SourceModels.0.ReductionSettings.ReductionMethod", R"("SMOT_MaxDeviation")"},
            {"settings.SourceModels.0.ReductionSettings.SkinningImportance", R"("SMOI_Highest")"},
            {"settings.SourceModels.0.ReductionSettings.bLockColorBounaries", "true"},
            {"settings.SourceModels.0.ReductionSettings.BaseLOD", "1"},
            {"settings.SourceModels.0.BuildSettings.ThresholdUV", "0.5"},
            {"settings.SourceModels.0.BuildSettings.bOptimizeForInstancing", "true"},
            {"settings.SourceModels.0.LODMaterialMap", "[0, -1]"},
            {"settings.SourceModels.0.BonesToRemove", R"([{"BoneName": "Tip"}])"},
            {"settings.SourceModels.0.BonesToPrioritize", R"([{"BoneName": "Root"}])"},
            {"settings.SourceModels.0.SectionsToPrioritize",
             R"([{"SectionIndex": 1}, {"SectionIndex": -1}])"},
            {"settings.SourceModels.0.BakePose", R"({"objectPath": "/Game/A/Fist.Fist"})"},
            {"settings.SourceModels.0.BakePoseOverride", R"({"objectPath": "/Game/A/Open.Open"})"},
            {"settings.SourceModels.0.WeightOfPrioritization", "2"},
            {"settings.LODSettings", R"({"objectPath": "/Game/A/Lods.Lods"})"},
            {"settings.SourceModels.0.SkinCacheUsage", R"("Enabled")"},
            {"settings.SourceModels.0.bSupportUniformlyDistributedSampling", "true"},
            // Rocks는 inline LOD를 늘 CPU가 읽는다 — 버리고 알리지 않는다(PUD364).
            {"settings.SourceModels.0.bAllowCPUAccess", "true"},
            {"settings.SamplingInfo.Regions", Regions},
            {"settings.SkinWeightProfiles", Profiles},
            {"settings.Sockets", Sockets},
            {"settings.MinLod", R"({"Default": 1, "PerPlatform": []})"},
            {"settings.PositiveBoundsExtension", R"({"X": 1, "Y": 2, "Z": 3})"},
            {"data.materials.0.Extra", "1"},
        };
        const AssetId fistId{Guid{0x4558534b00000000ull, 1}};
        const AssetId openId{Guid{0x4558534b00000000ull, 2}};
        OrderedMap<String, AssetId> references(allocator);
        String fistPath(allocator);
        String openPath(allocator);
        const AssetId lodsId{Guid{0x4558534b00000000ull, 3}};
        String lodsPath(allocator);
        REQUIRE(fistPath.TryAssign("/Game/A/Fist.Fist") && openPath.TryAssign("/Game/A/Open.Open"));
        REQUIRE(lodsPath.TryAssign("/Game/A/Lods.Lods"));
        REQUIRE(references.Insert(Move(fistPath), fistId) &&
                references.Insert(Move(openPath), openId) &&
                references.Insert(Move(lodsPath), lodsId));
        MeshAttempt attempt(allocator);
        RunMesh(env, allocator, golden, golden.column, edits, attempt, &references);
        REQUIRE(attempt.error == ErrorCode::None);
        const SkeletalMeshImportSpec& spec = attempt.mesh.Spec();
        const SkeletalMeshImportLod& lod = spec.lods[0];
        CHECK(lod.reduction.terminationCriterion ==
                  SkeletalMeshReductionTermination::AbsoluteTrianglesOrVertices &&
              lod.reduction.reductionMethod == SkeletalMeshReductionMethod::MaxDeviation &&
              lod.reduction.skinningImportance == MeshFeatureImportance::Highest &&
              lod.reduction.lockColorBoundaries && lod.reduction.baseLod == 1 &&
              Near(lod.build.thresholdUV, 0.5));
        REQUIRE(lod.lodMaterialMap.Size() == 2 && lod.bonesToRemove.Size() == 1 &&
                lod.bonesToPrioritize.Size() == 1);
        CHECK(lod.lodMaterialMap[1] == -1 && lod.bonesToRemove[0] == "Tip" &&
              lod.bonesToPrioritize[0] == "Root" && Near(lod.weightOfPrioritization, 2.0));
        // UE의 빈 섹션 참조(-1)는 빠진다.
        CHECK(lod.sectionsToPrioritize.Size() == 1 && lod.sectionsToPrioritize[0] == 1);
        CHECK(lod.bakePose == fistId && lod.bakePoseOverride == openId);
        CHECK(spec.lodSettings == lodsId);
        REQUIRE(spec.skinWeightProfiles.Size() == 1 && spec.sockets.Size() == 1);
        CHECK(spec.skinWeightProfiles[0].name == "Alt" &&
              spec.skinWeightProfiles[0].defaultProfile &&
              spec.skinWeightProfiles[0].defaultProfileFromLod == 1);
        CHECK(spec.sockets[0].name == "Muzzle" && spec.sockets[0].boneName == "Tip" &&
              spec.sockets[0].forceAlwaysAnimated);
        CHECK(spec.minLod == 1 && Near(spec.positiveBoundsExtension.y, 2.0));
        CHECK(lod.supportUniformlyDistributedSampling);
        REQUIRE(spec.samplingRegions.Size() == 2);
        const SkeletalMeshImportRegion& arms = spec.samplingRegions[0];
        CHECK(arms.name == "Arms" && arms.lodIndex == 0 &&
              arms.supportUniformlyDistributedSampling);
        REQUIRE(arms.materialFilters.Size() == 2 && arms.boneFilters.Size() == 2);
        CHECK(arms.materialFilters[0] == "Skin" && arms.materialFilters[1].IsEmpty());
        CHECK(arms.boneFilters[0].boneName == "Tip" && !arms.boneFilters[0].includeOrExclude &&
              !arms.boneFilters[0].applyToChildren);
        CHECK(arms.boneFilters[1].boneName == "Root" && arms.boneFilters[1].includeOrExclude &&
              arms.boneFilters[1].applyToChildren);
        const SkeletalMeshImportRegion& plain = spec.samplingRegions[1];
        CHECK(plain.name.IsEmpty() && plain.lodIndex == -1 &&
              !plain.supportUniformlyDistributedSampling && plain.materialFilters.IsEmpty() &&
              plain.boneFilters.IsEmpty());
        // 경고: Rocks 필드 없는 빌드·LOD 설정(SourceModels 행 둘), PerPlatform 프로필 값, 슬롯
        // 모르는 멤버(data.materials).
        CHECK(CountWarnings(attempt.mesh, AssetDiagnosticCode::UnsupportedSetting,
                            MeshRow("SourceModels"), "bOptimizeForInstancing") == 1);
        CHECK(CountWarnings(attempt.mesh, AssetDiagnosticCode::UnsupportedSetting,
                            MeshRow("SourceModels"), "SkinCacheUsage") == 1);
        CHECK(CountWarnings(attempt.mesh, AssetDiagnosticCode::UnsupportedSetting,
                            MeshRow("SkinWeightProfiles"), "DefaultProfileFromLODIndex") == 1);
        CHECK(CountWarnings(attempt.mesh, AssetDiagnosticCode::UnsupportedSetting,
                            ExchangeSkeletalMeshMaterialsDetail, "Extra") == 1);
        CHECK(attempt.mesh.Warnings().Size() == 4);
        PrintWarnings(attempt.mesh);

        // 커브 정보(data.curves): 옮긴 커브 메타데이터는 경고가 없고, 다른 AssetUserData만 알린다.
        constexpr StringView UserData =
            R"([{"subobject": "AnimCurveMetaData_0", "class": "/Script/Engine.AnimCurveMetaData",)"
            R"( "properties": {}}, {"subobject": "Extra", "class": "/Script/Foo.Bar", "properties": {}}])";
        constexpr StringView MetaDataOnly =
            R"([{"subobject": "AnimCurveMetaData_0", "class": "/Script/Engine.AnimCurveMetaData",)"
            R"( "properties": {}}])";
        constexpr StringView Curves =
            R"([{"name": "Glow", "isMaterial": true, "isMorphTarget": false,)"
            R"( "linkedBones": ["Tip", "Root"], "maxLod": 1}, {"name": "Smile", "isMaterial": false,)"
            R"( "isMorphTarget": true, "linkedBones": [], "maxLod": 255}, {"name": "Wink",)"
            R"( "isMaterial": false, "isMorphTarget": true, "linkedBones": ["Root"], "maxLod": 0}])";
        const auto warnsUserData = [&](Span<const JsonEdit> changes, usize expected) noexcept {
            MeshAttempt curved(allocator);
            RunMesh(env, allocator, golden, golden.column, changes, curved);
            return curved.error == ErrorCode::None &&
                   CountWarnings(curved.mesh, AssetDiagnosticCode::UnsupportedSetting,
                                 MeshRow("AssetUserData"), "AssetUserData") == expected;
        };
        const JsonEdit curveEdits[] = {{"data.curves", Curves},
                                       {"settings.AssetUserData", MetaDataOnly}};
        MeshAttempt curved(allocator);
        RunMesh(env, allocator, golden, golden.column, curveEdits, curved);
        REQUIRE(curved.error == ErrorCode::None && curved.mesh.Spec().curves.Size() == 3);
        const Span<const SkeletonImportCurve> curves = curved.mesh.Spec().curves;
        CHECK(curves[0].name == "Glow" && curves[0].isMaterial && !curves[0].isMorphTarget &&
              curves[0].maxLod == 1 && curves[0].linkedBones.Size() == 2 &&
              curves[0].linkedBones[0] == "Tip" && curves[0].linkedBones[1] == "Root");
        CHECK(curves[1].name == "Smile" && curves[1].isMorphTarget && !curves[1].isMaterial &&
              curves[1].maxLod == 255 && curves[1].linkedBones.IsEmpty());
        CHECK(curves[2].maxLod == 0 && curves[2].linkedBones.Size() == 1 &&
              curves[2].linkedBones[0] == "Root" && curved.mesh.Warnings().IsEmpty());
        const JsonEdit otherData[] = {{"data.curves", "[]"}, {"settings.AssetUserData", UserData}};
        // 앞 판 플러그인의 묶음이다: 커브 정보가 있는데 data.curves가 없으면 알린다.
        const JsonEdit notMoved[] = {{"data.curves", ""}, {"settings.AssetUserData", MetaDataOnly}};
        CHECK(warnsUserData(otherData, 1) && warnsUserData(notMoved, 1));
        // UE는 AssetUserDataEditorOnly의 커브 메타데이터도 읽는다.
        const JsonEdit editorOnly[] = {{"data.curves", Curves},
                                       {"settings.AssetUserDataEditorOnly", MetaDataOnly}};
        const JsonEdit editorOther[] = {{"data.curves", Curves},
                                        {"settings.AssetUserDataEditorOnly", UserData}};
        MeshAttempt moved(allocator);
        RunMesh(env, allocator, golden, golden.column, editorOnly, moved);
        CHECK(moved.error == ErrorCode::None && moved.mesh.Warnings().IsEmpty());
        MeshAttempt extra(allocator);
        RunMesh(env, allocator, golden, golden.column, editorOther, extra);
        CHECK(extra.error == ErrorCode::None &&
              CountWarnings(extra.mesh, AssetDiagnosticCode::UnsupportedSetting,
                            MeshRow("AssetUserDataEditorOnly"), "AssetUserDataEditorOnly") == 1);
        CHECK(MeshRejects(env, allocator, golden, golden.column, {"data.curves", "{}"},
                          AssetDiagnosticCode::CorruptBundle, 0));
        CHECK(MeshRejects(env, allocator, golden, golden.column,
                          {"data.curves", R"([{"name": "A"}])"}, AssetDiagnosticCode::CorruptBundle,
                          0));
        CHECK(MeshRejects(env, allocator, golden, golden.column, {"settings.AssetUserData", "{}"},
                          AssetDiagnosticCode::CorruptBundle, MeshRow("AssetUserData")));

        // 생성 LOD: 원본이 없고 baked 기록이 bakedSource다(UE 렌더 데이터 — 6.4절 2번).
        StringBuilder<> record(allocator);
        REQUIRE(ToText(golden.Asset(golden.column).data.Find("lods").At(0).Find("source"), {},
                       allocator, record));
        const JsonEdit generated[] = {{"data.lods.0.hasSource", "false"},
                                      {"data.lods.0.source", "null"},
                                      {"data.lods.0.generated", "true"},
                                      {"data.lods.0.baked", record.View()}};
        MeshAttempt bakedAttempt(allocator);
        RunMesh(env, allocator, golden, golden.column, generated, bakedAttempt);
        REQUIRE(bakedAttempt.error == ErrorCode::None);
        CHECK(bakedAttempt.mesh.Spec().lods[0].source == nullptr &&
              bakedAttempt.mesh.Spec().lods[0].bakedSource != nullptr &&
              bakedAttempt.mesh.Spec().lods[0].bakedSource == bakedAttempt.mesh.LodBakedSource(0));
        // 생성 LOD가 아닌데 baked 기록이 있으면 형식 위반이다.
        const JsonEdit notGenerated = {"data.lods.0.baked", record.View()};
        CHECK(MeshRejects(env, allocator, golden, golden.column, notGenerated,
                          AssetDiagnosticCode::CorruptBundle, 0));

        // data.materials가 없는 옛 묶음: 슬롯 없이 들이고 알린다. 모르는 data 키는 모르는 키
        // 경고다.
        const JsonEdit noMaterials[] = {{"data.materials", ""}, {"data.extra", "1"}};
        MeshAttempt oldBundle(allocator);
        RunMesh(env, allocator, golden, golden.column, noMaterials, oldBundle);
        REQUIRE(oldBundle.error == ErrorCode::None);
        CHECK(oldBundle.mesh.Spec().slots.IsEmpty() &&
              CountWarnings(oldBundle.mesh, AssetDiagnosticCode::UnsupportedSetting,
                            ExchangeSkeletalMeshMaterialsDetail, "materials") == 1 &&
              CountWarnings(oldBundle.mesh, AssetDiagnosticCode::UnsupportedSetting,
                            ExchangeUnknownSettingDetail, "extra") == 1);

        // 형식 거부(CorruptBundle).
        const struct {
            JsonEdit edit;
            uint64 detail;
        } rejects[] = {
            {{"data.lods", "[]"}, 0},
            {{"data.lods.0.source", "null"}, 0},
            {{"data.lods.0.hasSource", ""}, 0},
            {{"data.lods.0.baked", "1"}, 0},
            {{"data.bones.1.pose.scale", "[1, 1]"}, 1},
            {{"settings.SourceModels.0.LODMaterialMap", R"(["a"])"}, 0},
            {{"settings.SourceModels.0.BonesToRemove", R"([{"Bone": "Tip"}])"}, 0},
            {{"settings.SourceModels.0.LODHysteresis", R"("x")"}, 0},
            {{"settings.SkinWeightProfiles", R"([{"DefaultProfile": {"Default": true}}])"},
             MeshRow("SkinWeightProfiles")},
            {{"settings.SkinWeightProfiles",
              R"([{"Name": "A", "DefaultProfile": {"Default": 1}}])"},
             MeshRow("SkinWeightProfiles")},
            {{"settings.Sockets", R"([{"subobject": "Shared"}])"}, MeshRow("Sockets")},
            {{"settings.MinLod", R"({"Default": 0.5, "PerPlatform": []})"}, MeshRow("MinLod")},
            {{"settings.NegativeBoundsExtension", "0"}, MeshRow("NegativeBoundsExtension")},
            {{"settings.SamplingInfo.Regions", R"([{"LODIndex": "x"}])"}, MeshRow("SamplingInfo")},
            {{"settings.SamplingInfo.Regions", R"([{"BoneFilters": [{"bApplyToChildren": 1}]}])"},
             MeshRow("SamplingInfo")},
            {{"settings.SamplingInfo.Regions", R"([{"MaterialFilters": [{"MaterialName": 2}]}])"},
             MeshRow("SamplingInfo")},
            {{"data.materials.0.MaterialSlotName", "1"}, ExchangeSkeletalMeshMaterialsDetail},
        };
        for (const auto& item : rejects) {
            CHECK(MeshRejects(env, allocator, golden, golden.column, item.edit,
                              AssetDiagnosticCode::CorruptBundle, item.detail));
        }

        // enum 대응에 없는 값·값 형식은 번역·ImportJson 거부(InvalidSource)다.
        const JsonEdit invalid[] = {
            {"settings.SourceModels.0.ReductionSettings.TerminationCriterion", R"("SMTC_Nope")"},
            {"settings.SourceModels.0.ReductionSettings.ReductionMethod", "1"},
            {"settings.SourceModels.0.BuildSettings.ThresholdUV", R"("x")"},
            {"settings.NaniteSettings.NumRays", R"("many")"},
        };
        for (const JsonEdit& edit : invalid) {
            MeshAttempt rejected(allocator);
            RunMesh(env, allocator, golden, golden.column, Span<const JsonEdit>(&edit, 1),
                    rejected);
            CHECK(rejected.error == ErrorCode::CorruptData &&
                  rejected.failure.code == AssetDiagnosticCode::InvalidSource);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 표: 행 수·UE 키 중복 없음·명세로 옮기는 행 번호.
TEST(UnrealExchange_SkeletalSettingRows) {
    const Span<const ExchangeSettingRow> skeleton = ExchangeSkeletonSettingRows();
    const Span<const ExchangeSettingRow> mesh = ExchangeSkeletalMeshSettingRows();
    CHECK(skeleton.Size() == ExchangeSkeletonSettingRowCount &&
          mesh.Size() == ExchangeSkeletalMeshSettingRowCount);
    for (const Span<const ExchangeSettingRow> rows : {skeleton, mesh}) {
        for (usize index = 0; index < rows.Size(); ++index) {
            for (usize other = 0; other < index; ++other) {
                CHECK(rows[index].ueKey != rows[other].ueKey);
            }
        }
    }

    CHECK(skeleton[static_cast<usize>(ExchangeSkeletonSettingRow::AssetUserData)].ueKey ==
              "AssetUserData" &&
          skeleton[static_cast<usize>(ExchangeSkeletonSettingRow::AssetUserDataEditorOnly)].ueKey ==
              "AssetUserDataEditorOnly" &&
          mesh[static_cast<usize>(ExchangeSkeletalMeshSettingRow::SkinWeightProfiles)].ueKey ==
              "SkinWeightProfiles" &&
          mesh[static_cast<usize>(ExchangeSkeletalMeshSettingRow::Skeleton)].ueKey == "Skeleton" &&
          mesh[static_cast<usize>(ExchangeSkeletalMeshSettingRow::LODSettings)].ueKey ==
              "LODSettings" &&
          mesh[static_cast<usize>(ExchangeSkeletalMeshSettingRow::PhysicsAsset)].ueKey ==
              "PhysicsAsset" &&
          mesh[static_cast<usize>(ExchangeSkeletalMeshSettingRow::MeshClothingAssets)].ueKey ==
              "MeshClothingAssets" &&
          mesh[static_cast<usize>(ExchangeSkeletalMeshSettingRow::SamplingInfo)].ueKey ==
              "SamplingInfo" &&
          mesh[static_cast<usize>(ExchangeSkeletalMeshSettingRow::AssetUserData)].ueKey ==
              "AssetUserData" &&
          mesh[static_cast<usize>(ExchangeSkeletalMeshSettingRow::AssetUserDataEditorOnly)].ueKey ==
              "AssetUserDataEditorOnly");
}

// 천(20.2절): 합성 천 덤프(golden SK_Column에 넣음)의 이름·physics asset·Chaos 설정 둘(값 struct·
// enum·Vec3)·LOD(시뮬레이션 메시·영향 정규화·칠한 map — 쿠킹이 만드는 WeightMaps는 버림)·lodMap
// 자르기·쓰는 본·바인딩, 경고(Rocks에 없는 칸·모르는 칸·다른 solver 설정·모르는 map 대상·lodMap
// 자르기·physics asset 없음), 형식 거부.
TEST(UnrealExchange_SkeletalMeshCloth) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        Golden golden(allocator);
        REQUIRE(OpenGolden(allocator, golden));
        OrderedMap<String, AssetId> references(allocator);
        const AssetId physicsId{Guid{0x81, 0x82}};
        String physicsPath(allocator);
        REQUIRE(physicsPath.TryAssign(ClothPhysicsPath));
        REQUIRE(references.Insert(Move(physicsPath), physicsId));
        StringBuilder<> cloths(allocator);
        const ClothDump cape;
        REQUIRE(WriteClothArray(Span<const ClothDump>(&cape, 1), cloths));
        const JsonEdit edits[] = {{"settings.MeshClothingAssets", cloths.View()},
                                  {"data.lods.0.clothBindings", ClothBinding}};
        MeshAttempt attempt(allocator);
        RunMesh(env, allocator, golden, golden.column, edits, attempt, &references);
        REQUIRE(attempt.error == ErrorCode::None);
        const SkeletalMeshImportSpec& spec = attempt.mesh.Spec();
        REQUIRE(spec.clothing.Size() == 1 && spec.clothing[0].data != nullptr);
        const ClothingData& cloth = *spec.clothing[0].data;
        auto capeName = env.names.TryIntern("Cape");
        auto rootName = env.names.TryIntern("Root");
        REQUIRE(capeName && rootName);
        CHECK(cloth.name == capeName.Value() && spec.clothing[0].physicsAsset == physicsId &&
              cloth.physicsAsset.Handle().IsNull());
        CHECK(cloth.config.massMode == ClothMassMode::UniformMass &&
              Near(cloth.config.uniformMass, 0.25) &&
              Near(cloth.config.edgeStiffnessWeighted.low, 0.5) &&
              Near(cloth.config.edgeStiffnessWeighted.high, 0.75) && cloth.config.useCcd &&
              Near(cloth.config.gravity.z, -500.0) && Near(cloth.config.density, 0.35));
        CHECK(cloth.sharedConfig.iterationCount == 3 && cloth.sharedConfig.maxIterationCount == 8 &&
              cloth.sharedConfig.subdivisionCount == 2);
        REQUIRE(cloth.lods.Size() == 1);
        const ClothingLod& lod = cloth.lods[0];
        CHECK(lod.simMesh.positions.Size() == 3 && Near(lod.simMesh.positions[1].x, 10.0) &&
              lod.simMesh.normals.Size() == 3 && lod.simMesh.indices.Size() == 3 &&
              lod.simMesh.indices[2] == 2 && lod.simMesh.maxBoneWeights == 4 &&
              lod.simMesh.weightMaps.IsEmpty());
        REQUIRE(lod.simMesh.colors.Size() == 3);
        CHECK(lod.simMesh.colors[0] == Color(1, 2, 3, 4) &&
              lod.simMesh.colors[1] == Color(255, 0, 0, 255) &&
              lod.simMesh.colors[2] == Color(255, 255, 255, 0));
        REQUIRE(lod.simMesh.boneData.Size() == 3);
        CHECK(lod.simMesh.boneData[0].influenceCount == 1 &&
              lod.simMesh.boneData[0].boneIndices[0] == 0 &&
              lod.simMesh.boneData[0].boneIndices[1] == ClothUnusedBoneSlot &&
              lod.simMesh.boneData[0].boneWeights[0] == 1.0f);
        CHECK(lod.useMultipleInfluences && Near(lod.skinningKernelRadius, 50.0) &&
              lod.smoothTransition);
        REQUIRE(lod.weightMaps.Size() == 1);
        CHECK(lod.weightMaps[0].target == ClothWeightTarget::MaxDistance &&
              lod.weightMaps[0].enabled && lod.weightMaps[0].values.Size() == 3 &&
              lod.weightMaps[0].values[0] == 0.0f);
        CHECK(cloth.lodMap.Size() == 1 && cloth.lodMap[0] == 0 && cloth.usedBoneNames.Size() == 1 &&
              cloth.usedBoneNames[0] == rootName.Value() && cloth.usedBoneIndices.Size() == 1 &&
              cloth.referenceBoneIndex == 0);
        REQUIRE(spec.lods[0].clothBindings.Size() == 1);
        CHECK(spec.lods[0].clothBindings[0].section == 0 &&
              spec.lods[0].clothBindings[0].dataIndex == 0 &&
              spec.lods[0].clothBindings[0].clothLod == 0);
        const uint64 clothRow = MeshRow("MeshClothingAssets");
        CHECK(clothRow == static_cast<uint64>(ExchangeSkeletalMeshSettingRow::MeshClothingAssets));
        CHECK(CountWarnings(attempt.mesh, AssetDiagnosticCode::UnsupportedSetting, clothRow,
                            "bUseContinuousCollisionDetection") == 1 &&
              CountWarnings(attempt.mesh, AssetDiagnosticCode::UnsupportedSetting, clothRow,
                            "Unknown") == 1 &&
              CountWarnings(attempt.mesh, AssetDiagnosticCode::UnsupportedSetting, clothRow,
                            "ClothConfigNv") == 1 &&
              CountWarnings(attempt.mesh, AssetDiagnosticCode::UnsupportedSetting, clothRow,
                            "PointWeightMaps") == 1 &&
              CountWarnings(attempt.mesh, AssetDiagnosticCode::ClothLodMapTrimmed, 0, "LodMap") ==
                  1);
        CHECK(attempt.mesh.Warnings().Size() == 5);
        PrintWarnings(attempt.mesh);

        // references에 없는 physics asset은 비우고 알린다. lodMap [0]은 자르지 않는다.
        StringBuilder<> plain(allocator);
        ClothDump fitted;
        fitted.lodMap = "[0]";
        fitted.vertexColors = "[]";
        REQUIRE(WriteClothArray(Span<const ClothDump>(&fitted, 1), plain));
        const JsonEdit plainEdits[] = {{"settings.MeshClothingAssets", plain.View()}};
        MeshAttempt missing(allocator);
        RunMesh(env, allocator, golden, golden.column, plainEdits, missing);
        REQUIRE(missing.error == ErrorCode::None);
        // 정점 색이 빈 천은 빈 채로 둔다.
        CHECK(missing.mesh.Spec().clothing[0].data->lods[0].simMesh.colors.IsEmpty());
        CHECK(missing.mesh.Spec().clothing[0].physicsAsset.IsNull() &&
              missing.mesh.Spec().lods[0].clothBindings.IsEmpty() &&
              CountWarnings(missing.mesh, AssetDiagnosticCode::ClothPhysicsAssetMissing, 0,
                            "PhysicsAsset") == 1 &&
              CountWarnings(missing.mesh, AssetDiagnosticCode::ClothLodMapTrimmed, 0) == 0);

        // 자른 칸이 -1(쓰지 않음)뿐이면 경고하지 않는다.
        StringBuilder<> unusedTail(allocator);
        ClothDump tail;
        tail.lodMap = "[0, -1]";
        REQUIRE(WriteClothArray(Span<const ClothDump>(&tail, 1), unusedTail));
        const JsonEdit tailEdits[] = {{"settings.MeshClothingAssets", unusedTail.View()}};
        MeshAttempt tailed(allocator);
        RunMesh(env, allocator, golden, golden.column, tailEdits, tailed);
        REQUIRE(tailed.error == ErrorCode::None);
        CHECK(tailed.mesh.Spec().clothing[0].data->lodMap.Size() == 1 &&
              CountWarnings(tailed.mesh, AssetDiagnosticCode::ClothLodMapTrimmed, 0) == 0);

        // 형식 거부(CorruptBundle): 천 본문은 detail = 천 번호, 바인딩은 detail = LOD.
        const auto rejects = [&](Span<const ClothDump> dumps, StringView bindings,
                                 uint64 detail) noexcept {
            StringBuilder<> text(allocator);
            if (!WriteClothArray(dumps, text)) {
                return false;
            }

            const JsonEdit both[] = {{"settings.MeshClothingAssets", text.View()},
                                     {"data.lods.0.clothBindings", bindings}};
            const usize editCount = bindings.IsEmpty() ? 1 : 2;
            MeshAttempt rejected(allocator);
            RunMesh(env, allocator, golden, golden.column, Span<const JsonEdit>(both, editCount),
                    rejected);
            return rejected.error == ErrorCode::CorruptData &&
                   rejected.failure.code == AssetDiagnosticCode::CorruptBundle &&
                   rejected.failure.detail == detail;
        };

        ClothDump shortBones;
        shortBones.boneIndices = "[0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]";
        CHECK(rejects(Span<const ClothDump>(&shortBones, 1), {}, 0));
        ClothDump wideGuid;
        wideGuid.guidD = "2147483648";
        CHECK(rejects(Span<const ClothDump>(&wideGuid, 1), {}, 0));
        ClothDump wideBone;
        wideBone.boneIndices = "[65536, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]";
        CHECK(rejects(Span<const ClothDump>(&wideBone, 1), {}, 0));
        // 정점 색의 수가 정점 수(3)와 다르거나 칸이 byte 밖이거나 빠졌다.
        for (const StringView colors :
             {StringView(R"([{"B": 0, "G": 0, "R": 0, "A": 0}])"), StringView("{}"),
              StringView(R"([{"B": 0, "G": 0, "R": 256, "A": 0}, {"B": 0, "G": 0, "R": 0, "A": )"
                         R"(0}, {"B": 0, "G": 0, "R": 0, "A": 0}])"),
              StringView(R"([{"B": 0, "G": 0, "R": 0, "A": 0}, {"B": 0, "G": 0, "R": 0}, {"B": )"
                         R"(0, "G": 0, "R": 0, "A": 0}])")}) {
            ClothDump wrongColors;
            wrongColors.vertexColors = colors;
            CHECK(rejects(Span<const ClothDump>(&wrongColors, 1), {}, 0));
        }

        const ClothDump twice[] = {fitted, fitted};
        CHECK(rejects(twice, {}, 1));
        ClothDump other = fitted;
        other.name = "Skirt";
        const ClothDump sameGuid[] = {fitted, other};
        CHECK(rejects(sameGuid, {}, 1));
        CHECK(rejects(Span<const ClothDump>(&fitted, 1),
                      R"([{"section": 0, "assetGuid": {"A": 9, "B": 2, "C": 3, "D": 4},)"
                      R"( "assetLod": 0}])",
                      0));
        CHECK(rejects(Span<const ClothDump>(&fitted, 1),
                      R"([{"section": 0, "assetGuid": {"A": 1, "B": 2, "C": 3, "D": -1},)"
                      R"( "assetLod": 1}])",
                      0));
        CHECK(rejects(Span<const ClothDump>(&fitted, 1), R"({"section": 0})", 0));
        CHECK(MeshRejects(env, allocator, golden, golden.column,
                          JsonEdit{"settings.MeshClothingAssets", "{}"},
                          AssetDiagnosticCode::CorruptBundle, clothRow));

        // 설정 값 종류 위반은 번역·ImportJson 거부(InvalidSource)다.
        StringBuilder<> badShared(allocator);
        ClothDump wrongType = fitted;
        wrongType.sharedIterations = R"("many")";
        REQUIRE(WriteClothArray(Span<const ClothDump>(&wrongType, 1), badShared));
        const JsonEdit badEdits[] = {{"settings.MeshClothingAssets", badShared.View()}};
        MeshAttempt invalid(allocator);
        RunMesh(env, allocator, golden, golden.column, badEdits, invalid);
        CHECK(invalid.error == ErrorCode::CorruptData &&
              invalid.failure.code == AssetDiagnosticCode::InvalidSource);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 천 설정 테이블: 행 수·UE 키 중복 없음.
TEST(UnrealExchange_ClothSettingRows) {
    const Span<const ExchangeSettingRow> config = ExchangeClothConfigRows();
    const Span<const ExchangeSettingRow> shared = ExchangeClothSharedConfigRows();
    CHECK(config.Size() == ExchangeClothConfigRowCount &&
          shared.Size() == ExchangeClothSharedConfigRowCount);
    for (const Span<const ExchangeSettingRow> rows : {config, shared}) {
        for (usize index = 0; index < rows.Size(); ++index) {
            for (usize other = 0; other < index; ++other) {
                CHECK(rows[index].ueKey != rows[other].ueKey);
            }
        }
    }
}

} // namespace exchange_skeletal_tests_file
