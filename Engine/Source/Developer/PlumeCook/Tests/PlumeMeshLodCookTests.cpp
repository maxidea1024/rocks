#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookTestScene.h"

#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeParameterBindings.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <PlumeCook/PlumeEmitterCook.h>

// PU7d1 Mesh LOD 값 쿠킹 시험이다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.2·
// 10.17.8절): 시스템 쿠킹은 실행에 쓰는 판의 Mesh 렌더러에 static int 기록을 넣고(Emitter. 이름은
// slot 이름으로 풂) 나머지 판은 binding 기본값이며, 풀리지 않은 binding은 처리기 경고다. 에디터
// 값은 쓰기 성공·쓰기 실패·중간 교환 실패 모두 되돌아온다. 시스템 패키지 밖 이미터는 시스템 쿠킹이
// 건드리지 않고, 이미터 쿠킹은 기본값만 쓰고 경고하지 않는다.
namespace rocks::plume_system_cook_test {

namespace {

constexpr int32 MeshLodRecorded = 3;
constexpr int32 MeshLodLevelDefault = 1;
constexpr int32 MeshLodBiasDefault = 2;
// 쿠킹 전 에디터 저장 값이다(되돌림 확인 — 쿠킹 값과 겹치지 않는다).
constexpr int32 MeshLodEditorValue = 77;
constexpr uint64 MeshLodOtherVersionLow = 4;
constexpr StringView MeshLodMissing = "System.Missing";
constexpr StringView MeshLodParticle = "Particles.Bad";
// 판·렌더러·원소 번호와 원소 수다.
constexpr usize MeshLodFirst = 0;
constexpr usize MeshLodSecond = 1;
constexpr usize MeshLodOneMesh = 1;
constexpr usize MeshLodTwoMeshes = 2;
constexpr uint32 MeshLodSecondSetting = 1;

struct MeshLodPair {
    int32 level = 0;
    int32 bias = 0;
};

// version에 Mesh 렌더러를 더한다.
ObjectHandle MeshLodRenderer(SystemCookScene& scene, ObjectHandle version,
                             StringView name) noexcept {
    const ObjectHandle made = scene.NewInner<PlumeMeshRendererProperties>(version, name);
    scene.AddRef(version, &PlumeEmitterVersion::renderers, made);
    return made;
}

// renderer에 원소 하나를 더한다(binding 이름·int 기본값, 저장 값은 MeshLodEditorValue).
void MeshLodEntry(SystemCookScene& scene, ObjectHandle renderer, PlumeMeshLodMode mode,
                  StringView levelName, StringView biasName) noexcept {
    scene.WithOwner<PlumeMeshRendererProperties>(
        renderer, [&](PlumeMeshRendererProperties& value) noexcept {
            auto added = scene.Objects().AddElement(scene.Access(), renderer, value.meshes);
            if (!added) {
                return false;
            }

            PlumeMeshRendererMesh& entry = value.meshes[added.Value()];
            entry.lodMode = mode;
            entry.lodLevel = MeshLodEditorValue;
            entry.lodBias = MeshLodEditorValue;
            return entry.lodLevelBinding.binding.name.TryAssign(levelName).IsOk() &&
                   PlumeSetBindingInt(entry.lodLevelBinding, MeshLodLevelDefault).IsOk() &&
                   entry.lodBiasBinding.binding.name.TryAssign(biasName).IsOk() &&
                   PlumeSetBindingInt(entry.lodBiasBinding, MeshLodBiasDefault).IsOk();
        });
}

// 에디터 렌더러 원소의 저장 값이다.
MeshLodPair MeshLodEditor(SystemCookScene& scene, ObjectHandle renderer, usize mesh) noexcept {
    const PlumeMeshRendererMesh& entry =
        scene.At<PlumeMeshRendererProperties>(renderer).meshes[mesh];
    return MeshLodPair{entry.lodLevel, entry.lodBias};
}

bool MeshLodEditorRestored(SystemCookScene& scene, ObjectHandle renderer, usize count) noexcept {
    for (usize mesh = 0; mesh < count; ++mesh) {
        const MeshLodPair pair = MeshLodEditor(scene, renderer, mesh);
        if (pair.level != MeshLodEditorValue || pair.bias != MeshLodEditorValue) {
            return false;
        }
    }

    return true;
}

template <class T>
T& MeshLodCookedAt(SystemCookScene& scene, ObjectHandle handle) noexcept {
    auto borrow = scene.cooked->Resolve<T>(scene.cooked->OwnerAccess(), handle);
    Need(static_cast<bool>(borrow), "cooked object was not resolved");
    auto pointer = borrow.Value().Get();
    Need(static_cast<bool>(pointer), "cooked object was not read");
    return *pointer.Value();
}

// 로드한 쿠킹 이미터의 version 판 renderer 렌더러 mesh 원소 값이다.
MeshLodPair MeshLodCooked(SystemCookScene& scene, ObjectHandle emitter, usize version,
                          usize renderer, usize mesh) noexcept {
    const ObjectHandle versionHandle =
        MeshLodCookedAt<PlumeEmitter>(scene, emitter).versions[version];
    const ObjectHandle rendererHandle =
        MeshLodCookedAt<PlumeEmitterVersion>(scene, versionHandle).renderers[renderer];
    const PlumeMeshRendererMesh& entry =
        MeshLodCookedAt<PlumeMeshRendererProperties>(scene, rendererHandle).meshes[mesh];
    return MeshLodPair{entry.lodLevel, entry.lodBias};
}

// 로드한 쿠킹 시스템 slot 0의 이미터다.
ObjectHandle MeshLodCookedEmitter(SystemCookScene& scene, ObjectHandle system) noexcept {
    return MeshLodCookedAt<PlumeSystem>(scene, system).emitters[MeshLodFirst].emitter.Handle();
}

usize MeshLodWarnings(const SystemCookOut& out, uint32 setting) noexcept {
    usize count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        if (warning.warning && warning.code == AssetDiagnosticCode::PlumeMeshLodBindingUnresolved &&
            warning.setting == setting) {
            ++count;
        }
    }

    return count;
}

usize MeshLodAllWarnings(const SystemCookOut& out) noexcept {
    usize count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        count += warning.code == AssetDiagnosticCode::PlumeMeshLodBindingUnresolved ? 1 : 0;
    }

    return count;
}

SystemCookShape MeshLodShape() noexcept {
    SystemCookShape shape;
    shape.callScript = false;
    shape.writeMeshLod = true;
    shape.meshLod = MeshLodRecorded;
    return shape;
}

// 쓰기를 늘 거절하는 출력이다(쓰기 실패 뒤 되돌림).
class MeshLodFailingSink final : public PackageSink {
public:
    Result<void> Append(Span<const uint8> bytes) noexcept override {
        (void)bytes;
        return Result<void>::Failure(ErrorCode::IoError);
    }

    Result<void> WriteAt(uint64 offset, Span<const uint8> bytes) noexcept override {
        (void)offset;
        (void)bytes;
        return Result<void>::Failure(ErrorCode::IoError);
    }
};

} // namespace

// 실행 판(V1)의 원소 0은 lodLevel binding Emitter.MeshLod → A.MeshLod 기록 3, 원소 1(LodBias)은
// System.Missing → 기본값 2와 경고(setting 1) 하나다. 실행하지 않는 판(V2)은 같은 binding도
// 기본값이고 경고가 없다. 에디터 값은 되돌아온다.
TEST(PlumeSystemCook_MeshLodValues) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(MeshLodShape());
    const ObjectHandle active = MeshLodRenderer(scene, scene.emitterVersion, "Mesh");
    MeshLodEntry(scene, active, PlumeMeshLodMode::LodLevel, SystemCookMeshLodName, "");
    MeshLodEntry(scene, active, PlumeMeshLodMode::LodBias, "", MeshLodMissing);
    const ObjectHandle other = scene.NewInner<PlumeEmitterVersion>(scene.emitter, "V2");
    scene.AddRef(scene.emitter, &PlumeEmitter::versions, other);
    scene.At<PlumeEmitterVersion>(other).version.id = SystemCookVersion(MeshLodOtherVersionLow);
    const ObjectHandle inactive = MeshLodRenderer(scene, other, "Mesh");
    MeshLodEntry(scene, inactive, PlumeMeshLodMode::LodLevel, SystemCookMeshLodName, "");

    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, &opener));
    CHECK(MeshLodAllWarnings(out) == 1);
    CHECK(MeshLodWarnings(out, MeshLodSecondSetting) == 1);
    CHECK(MeshLodEditorRestored(scene, active, MeshLodTwoMeshes));
    CHECK(MeshLodEditorRestored(scene, inactive, MeshLodOneMesh));

    const ObjectHandle loaded = MeshLodCookedEmitter(scene, scene.Load(out.sink.Bytes()));
    const MeshLodPair recorded =
        MeshLodCooked(scene, loaded, MeshLodFirst, MeshLodFirst, MeshLodFirst);
    CHECK(recorded.level == MeshLodRecorded);
    CHECK(recorded.bias == MeshLodBiasDefault);
    const MeshLodPair missing =
        MeshLodCooked(scene, loaded, MeshLodFirst, MeshLodFirst, MeshLodSecond);
    CHECK(missing.level == MeshLodLevelDefault);
    CHECK(missing.bias == MeshLodBiasDefault);
    const MeshLodPair unused =
        MeshLodCooked(scene, loaded, MeshLodSecond, MeshLodFirst, MeshLodFirst);
    CHECK(unused.level == MeshLodLevelDefault);
    CHECK(unused.bias == MeshLodBiasDefault);
}

// slot이 V2를 고르면 V2가 기록을 쓰고 V1은 기본값이다(slot emitterVersion → 실행 판).
TEST(PlumeSystemCook_MeshLodSlotVersion) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape = MeshLodShape();
    shape.slotVersion = SystemCookVersion(SystemCookEmitterVersionLow);
    scene.Build(shape);
    const ObjectHandle first = MeshLodRenderer(scene, scene.emitterVersion, "Mesh");
    MeshLodEntry(scene, first, PlumeMeshLodMode::LodLevel, SystemCookMeshLodName, "");
    // 노출 판을 V2로 옮겨도 slot이 V1을 고르므로 V1이 실행 판이다.
    const ObjectHandle other = scene.NewInner<PlumeEmitterVersion>(scene.emitter, "V2");
    scene.AddRef(scene.emitter, &PlumeEmitter::versions, other);
    scene.At<PlumeEmitterVersion>(other).version.id = SystemCookVersion(MeshLodOtherVersionLow);
    scene.At<PlumeEmitter>(scene.emitter).exposedVersion =
        SystemCookVersion(MeshLodOtherVersionLow);
    const ObjectHandle second = MeshLodRenderer(scene, other, "Mesh");
    MeshLodEntry(scene, second, PlumeMeshLodMode::LodLevel, SystemCookMeshLodName, "");

    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, &opener));
    CHECK(MeshLodAllWarnings(out) == 0);
    const ObjectHandle loaded = MeshLodCookedEmitter(scene, scene.Load(out.sink.Bytes()));
    CHECK(MeshLodCooked(scene, loaded, MeshLodFirst, MeshLodFirst, MeshLodFirst).level ==
          MeshLodRecorded);
    CHECK(MeshLodCooked(scene, loaded, MeshLodSecond, MeshLodFirst, MeshLodFirst).level ==
          MeshLodLevelDefault);
}

// 꺼진 slot은 이미터 단계 기록이 없어 기본값이고, 쓰지 않는 binding이라 경고하지 않는다(PUD234).
TEST(PlumeSystemCook_MeshLodDisabledSlot) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(MeshLodShape());
    scene.WithOwner<PlumeSystem>(scene.system, [](PlumeSystem& value) noexcept {
        value.emitters[MeshLodFirst].enabled = false;
        return true;
    });
    const ObjectHandle renderer = MeshLodRenderer(scene, scene.emitterVersion, "Mesh");
    MeshLodEntry(scene, renderer, PlumeMeshLodMode::LodLevel, SystemCookMeshLodName, "");

    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, &opener));
    CHECK(MeshLodAllWarnings(out) == 0);
    CHECK(MeshLodEditorRestored(scene, renderer, MeshLodOneMesh));
    const ObjectHandle loaded = MeshLodCookedEmitter(scene, scene.Load(out.sink.Bytes()));
    CHECK(MeshLodCooked(scene, loaded, MeshLodFirst, MeshLodFirst, MeshLodFirst).level ==
          MeshLodLevelDefault);
}

// 두 번째 렌더러의 binding이 Particles.면 교환이 InvalidArgument로 실패하고, 이미 바꾼 첫 렌더러와
// compiled가 되돌아온다.
TEST(PlumeSystemCook_MeshLodExchangeFailureRestores) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(MeshLodShape());
    const ObjectHandle good = MeshLodRenderer(scene, scene.emitterVersion, "Good");
    MeshLodEntry(scene, good, PlumeMeshLodMode::LodLevel, SystemCookMeshLodName, "");
    const ObjectHandle bad = MeshLodRenderer(scene, scene.emitterVersion, "Bad");
    MeshLodEntry(scene, bad, PlumeMeshLodMode::LodLevel, MeshLodParticle, "");
    const BulkDataRef before = scene.At<PlumeSystem>(scene.system).compiled;

    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    auto cooked = scene.Cook(out, &opener);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::InvalidArgument);
    CHECK(out.failure.error == ErrorCode::InvalidArgument);
    CHECK(out.sink.Bytes().IsEmpty());
    CHECK(MeshLodEditorRestored(scene, good, MeshLodOneMesh));
    CHECK(MeshLodEditorRestored(scene, bad, MeshLodOneMesh));
    const BulkDataRef after = scene.At<PlumeSystem>(scene.system).compiled;
    CHECK(after.bulkId == before.bulkId && after.rawBytes == before.rawBytes);
}

// 쓰기 실패(IoError) 뒤에도 에디터 LOD 값이 되돌아온다.
TEST(PlumeSystemCook_MeshLodWriteFailureRestores) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(MeshLodShape());
    const ObjectHandle renderer = MeshLodRenderer(scene, scene.emitterVersion, "Mesh");
    MeshLodEntry(scene, renderer, PlumeMeshLodMode::LodLevel, SystemCookMeshLodName, "");

    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    MeshLodFailingSink failing;
    CookContext context = scene.Context(out, &opener, ObjectHandle{}, AssetId{});
    context.sink = &failing;
    auto cooked = scene.processor.Cook(context);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::IoError);
    CHECK(MeshLodEditorRestored(scene, renderer, MeshLodOneMesh));
}

// 따로 패키지인 이미터는 시스템 쿠킹이 건드리지 않는다(경고 없음). 그 이미터 패키지를 이미터
// 처리기로 쿠킹하면 시스템 기록이 없어 기본값이고, 풀리지 않는 binding도 경고하지 않는다.
TEST(PlumeEmitterCook_MeshLodDefaults) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape = MeshLodShape();
    shape.separateEmitter = true;
    scene.Build(shape);
    const ObjectHandle renderer = MeshLodRenderer(scene, scene.emitterVersion, "Mesh");
    MeshLodEntry(scene, renderer, PlumeMeshLodMode::LodLevel, SystemCookMeshLodName,
                 MeshLodMissing);
    MeshLodEntry(scene, renderer, PlumeMeshLodMode::LodBias, MeshLodMissing, MeshLodMissing);

    SystemCookOpener opener;
    opener.Add(SystemCookId(SystemCookEmitterLow), scene.emitterPackage.Handle());
    SystemCookOut systemOut(scene.env.allocator);
    REQUIRE(scene.Cook(systemOut, &opener));
    CHECK(MeshLodAllWarnings(systemOut) == 0);
    CHECK(MeshLodEditorRestored(scene, renderer, MeshLodTwoMeshes));

    PlumeEmitterCookProcessor emitterProcessor;
    SystemCookOut out(scene.env.allocator);
    CookContext context = scene.Context(out, nullptr, scene.emitterPackage.Handle(),
                                        SystemCookId(SystemCookEmitterLow));
    REQUIRE(emitterProcessor.Cook(context));
    CHECK(MeshLodAllWarnings(out) == 0);
    CHECK(MeshLodEditorRestored(scene, renderer, MeshLodTwoMeshes));
    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    for (usize mesh = 0; mesh < MeshLodTwoMeshes; ++mesh) {
        const MeshLodPair pair = MeshLodCooked(scene, loaded, MeshLodFirst, MeshLodFirst, mesh);
        CHECK(pair.level == MeshLodLevelDefault);
        CHECK(pair.bias == MeshLodBiasDefault);
    }
}

} // namespace rocks::plume_system_cook_test

#endif
