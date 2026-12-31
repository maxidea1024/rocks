#include <Core/Text/StringView.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Plume/CurvePort.generated.h>
#include <Plume/CurvePort.h>
#include <Plume/PlumeEngineScriptIds.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// PU8 완료 확인 시험이다(Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md
// 9.23.5절 PU8h3 — PUD419). 등록표에 게시된 모든 포트 class가 golden 테이블에 있고, 테이블의 시험
// 이름이 모두 이 실행 파일에 등록돼 있는지 본다. golden 시험은 UE 식에서 낸 기대값(UE 코드에서
// 옮긴 식이나 UE 실행 값)과 Rocks 출력을 함수마다 견준다.
namespace rocks {

namespace {

// golden 테이블 한 줄이다: 포트 타입 이름과 그 포트의 golden 시험 이름 하나.
struct PgRow {
    StringView port;
    const char* test;
};

// 포트 타입 이름 → golden 시험 이름이다(Plume 엔진 포트 23 + EnginePlume 포트 5 + 예제 플러그인
// 포트 1 — 포트마다 줄이 하나 이상). MousePositionPort(PU8h2)는 PlumeMousePositionSample 플러그인
// 모듈이 시작할 때 게시된다.
constexpr PgRow PlumePortGoldenTable[] = {
    {"CurvePort", "PlumeCurveLut_UeGolden"},
    {"CurvePort", "PlumeCurvePort_UeStoredLuts"},
    {"CurvePort", "PlumeCurvePort_Functions"},
    {"VectorCurvePort", "PlumeCurveLut_UeGolden"},
    {"VectorCurvePort", "PlumeCurvePort_Functions"},
    {"Vector2CurvePort", "PlumeCurveLut_UeGolden"},
    {"Vector2CurvePort", "PlumeCurvePort_Functions"},
    {"Vector4CurvePort", "PlumeCurveLut_UeGolden"},
    {"Vector4CurvePort", "PlumeCurvePort_Functions"},
    {"ColorCurvePort", "PlumeCurveLut_UeGolden"},
    {"ColorCurvePort", "PlumeCurvePort_UeStoredLuts"},
    {"ColorCurvePort", "PlumeCurvePort_Functions"},
    {"CurlNoisePort", "PlumeCurlNoisePort_Golden"},
    {"CurlNoisePort", "PlumeCurlNoisePort_Offsets"},
    {"FloatArrayPort", "PlumeArrayPort_Rows"},
    {"Vector2ArrayPort", "PlumeArrayPort_Rows"},
    {"VectorArrayPort", "PlumeArrayPort_Rows"},
    {"PositionArrayPort", "PlumeArrayPort_Rows"},
    {"Vector4ArrayPort", "PlumeArrayPort_Rows"},
    {"ColorArrayPort", "PlumeArrayPort_Rows"},
    {"QuatArrayPort", "PlumeArrayPort_Rows"},
    {"MatrixArrayPort", "PlumeArrayPort_Rows"},
    {"Int32ArrayPort", "PlumeArrayPort_Rows"},
    {"UInt8ArrayPort", "PlumeArrayPort_Rows"},
    {"BoolArrayPort", "PlumeArrayPort_Rows"},
    {"IdArrayPort", "PlumeArrayPort_Rows"},
    {"FloatArrayPort", "PlumeArrayPort_HostFrame"},
    {"FloatArrayPort", "PlumeArrayPort_HostEmitterWrite"},
    {"EmitterPropertiesPort", "PlumeEmitterPropertiesPort_Rows"},
    {"EmitterPropertiesPort", "PlumeEmitterPropertiesPort_HostReads"},
    {"EmitterPropertiesPort", "PlumeEmitterPropertiesPort_HostWrites"},
    {"SpriteRendererInfoPort", "PlumeRendererInfoPort_Runtime"},
    {"SpriteRendererInfoPort", "PlumeRendererInfoPort_HostReads"},
    {"MeshRendererInfoPort", "PlumeRendererInfoPort_Runtime"},
    {"MeshRendererInfoPort", "PlumeRendererInfoPort_HostReads"},
    {"ExportPort", "PlumeExportPort_Runtime"},
    {"ExportPort", "PlumeExportPort_HostDelivery"},
    {"ParticleReadPort", "PlumeParticleRead_HostValues"},
    {"ParticleReadPort", "PlumeParticleRead_HostSources"},
    {"ParticleReadPort", "PlumeParticleRead_HostSpawnKills"},
    {"CameraPort", "EnginePlumeCameraPort_FunctionGoldens"},
    {"CameraPort", "EnginePlumeCameraPort_ClosestParticles"},
    {"DebugDrawPort", "EnginePlumeDebugDrawPort_ImmediateGoldens"},
    {"DebugDrawPort", "EnginePlumeDebugDrawPort_PersistentGoldens"},
    {"StaticMeshPort", "EnginePlumeStaticMeshFunctions_Vertex"},
    {"StaticMeshPort", "EnginePlumeStaticMeshFunctions_Triangle"},
    {"StaticMeshPort", "EnginePlumeStaticMeshFunctions_TriangleGroups"},
    {"StaticMeshPort", "EnginePlumeStaticMeshFunctions_Sockets"},
    {"StaticMeshPort", "EnginePlumeStaticMeshFunctions_Sections"},
    {"StaticMeshPort", "EnginePlumeStaticMeshFunctions_Misc"},
    {"StaticMeshPort", "EnginePlumeStaticMeshFunctions_Deprecated"},
    {"StaticMeshPort", "EnginePlumeStaticMeshRandom_Vertex"},
    {"StaticMeshPort", "EnginePlumeStaticMeshRandom_Triangle"},
    {"StaticMeshPort", "EnginePlumeStaticMeshRandom_AreaDistribution"},
    {"StaticMeshPort", "EnginePlumeUvLookup_PointGoldens"},
    {"StaticMeshPort", "EnginePlumeUvLookup_BoxGoldens"},
    {"SkeletalMeshPort", "EnginePlumeSkeletalMeshBones_ReferencePose"},
    {"SkeletalMeshPort", "EnginePlumeSkeletalMeshBones_Skinned"},
    {"SkeletalMeshPort", "EnginePlumeSkeletalMeshBones_SocketFunctions"},
    {"SkeletalMeshPort", "EnginePlumeSkeletalMeshSurface_TriangleData"},
    {"SkeletalMeshPort", "EnginePlumeSkeletalMeshSurface_VertexData"},
    {"SkeletalMeshPort", "EnginePlumeSkeletalMeshSurface_SkinnedTriangle"},
    {"SkeletalMeshPort", "EnginePlumeSkeletalMeshRandom_Triangle"},
    {"SkeletalMeshPort", "EnginePlumeSkeletalMeshRandom_Vertex"},
    {"SkeletalMeshPort", "EnginePlumeSkeletalMeshUv_AtUv"},
    {"SkeletalMeshPort", "EnginePlumeSkeletalMeshUv_InAabb"},
    {"CollisionQueryPort", "EnginePlumeCollisionQueryPort_SyncHit"},
    {"CollisionQueryPort", "EnginePlumeCollisionQueryPort_SyncParams"},
    {"CollisionQueryPort", "EnginePlumeCollisionQueryPort_SyncMiss"},
    {"MousePositionPort", "PlumeMousePositionSample_Golden"},
    {"MousePositionPort", "PlumeMousePositionSample_WorldFlow"},
};

// 예제 포트를 게시하는 플러그인 모듈이다(9.23.4절 PU8h2 — EngineTests가 플러그인을 켠다).
constexpr StringView PgMouseSampleModule = "PlumeMousePositionSample";

// 시험 전용 포트 이름 접두다(PlumeTestFixtures·시험 파일 — PUD419).
constexpr StringView PgFixturePrefix = "PlumeFixture";

// 기본 모듈 자리(9.4절 "등급 A 묶음만으로 되는 것")의 엔진 스크립트 패키지 경로다. 충돌 반사는
// UE 원본이 GPU 함수에 기대어 PU9 뒤에 연다(9.22.7절).
constexpr StringView PgBaseModuleSlots[] = {
    // 커브 기반 색·크기
    "/Engine/Plume/Modules/Update/Color/ScaleColor",
    "/Engine/Plume/Modules/Update/Size/ScaleSpriteSize",
    // 메시 표면 생성
    "/Engine/Plume/Modules/Spawn/MeshInterface/SampleStaticMesh",
    "/Engine/Plume/Modules/Spawn/MeshInterface/Surface/SampleSkeletalMeshSurface",
    "/Engine/Plume/Modules/Spawn/Location/StaticMeshLocation",
    "/Engine/Plume/Modules/Spawn/Location/V2/SkeletalMeshLocation",
    // 카메라 거리 규모(PUD417)
    "/Engine/Plume/DynamicInputs/Camera/DistanceToCamera",
    "/Engine/Plume/Modules/Update/Camera/ScaleAttributesByCameraDistance",
};

// port의 테이블 줄 수다.
usize PgRows(StringView port) noexcept {
    usize rows = 0;
    for (const PgRow& row : PlumePortGoldenTable) {
        rows += row.port == port ? 1u : 0u;
    }

    return rows;
}

// 엔진 포트를 모두 게시한다: Plume 엔진 포트는 첫 FindByObjectType이(PUD271), EnginePlume 포트는
// RegisterEnginePlumePorts가, 예제 포트는 플러그인 모듈 시작이 등록한다.
bool PgPublishEnginePorts() noexcept {
    if (!PlumePortRegistry::FindByObjectType(TypeIdOf<CurvePort>()) ||
        !RegisterEnginePlumePorts()) {
        return false;
    }

    const ModuleLoadReport report = test::ProcessModules().Load(PgMouseSampleModule);
    return report.code == ModuleLoadCode::Success &&
           test::ProcessModules().IsStarted(PgMouseSampleModule);
}

} // namespace

TEST(PlumePortGolden_EveryPortListed) {
    REQUIRE(PgPublishEnginePorts());
    // 게시된 비시험 포트마다 테이블 줄이 있다.
    const uint32 count = PlumePortRegistry::PublishedCount();
    usize listedRows = 0;
    for (uint32 index = 0; index < count; ++index) {
        const PlumeTypeId type = PlumePortRegistry::PublishedTypeAt(index);
        REQUIRE(type.IsValid());
        const StringView name = PlumeTypeRegistry::Name(type);
        if (name.StartsWith(PgFixturePrefix, StringComparison::CaseSensitive)) {
            continue;
        }

        const usize rows = PgRows(name);
        if (rows == 0) {
            fprintf(stderr, "port without golden row: %.*s\n", static_cast<int>(name.ByteCount()),
                    name.Data());
        }

        CHECK(rows > 0);
        listedRows += rows;
    }

    // 테이블 줄의 포트가 모두 게시돼 있다(지운 포트의 줄이 남지 않음).
    CHECK(listedRows == sizeof(PlumePortGoldenTable) / sizeof(PlumePortGoldenTable[0]));
    // 테이블의 시험 이름이 모두 등록돼 있다.
    for (const PgRow& row : PlumePortGoldenTable) {
        const bool registered = test::IsRegistered(row.test);
        if (!registered) {
            fprintf(stderr, "golden test is not registered: %s\n", row.test);
        }

        CHECK(registered);
    }
}

TEST(PlumePortGolden_BaseModuleSlots) {
    for (const StringView slot : PgBaseModuleSlots) {
        usize found = 0;
        for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
            found += entry.packagePath == slot ? 1u : 0u;
        }

        CHECK(found == 1);
    }
}

} // namespace rocks
