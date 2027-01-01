#include <Base/Compiler.h>

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeMeshEntry.h>
#include <Plume/PlumeMeshLayout.h>
#include <Plume/PlumeMeshRenderInfoLookup.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeMeshRendererSetup.h>
#include <Plume/PlumeMeshResolve.h>
#include <Plume/PlumeMeshWarnedSet.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeUserObjectReader.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PlumeRendererTestScene.h"

// PU7d4 메시 설정·풀이 시험이다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.8절):
// 설정 복사(UE 생성자 필드·binding 풀이·고정 축·메시 없음), User 객체 리더(선언 없음·타입 다름
// 경고·저장소 번호·LayoutVersion 뒤 다시 풀기·ObjectAt), 메시 목록 풀이(메시 고르기·경고 한 번·LOD
// 방식 다섯·섹션 슬롯·덮어쓰기·찾기 오류), Emitter 판정(보이기 tag·메시 번호), pivot 공간 넷.
namespace plume_mesh_prep_tests_file {

using namespace rocks;
using namespace rocks::plume_renderer_test;
using plume_hand_test::BatchLogs;

namespace {

constexpr uint64 PrepPackageId = 0x9160;
// 순수 시험의 handle은 Registry 없이 만든다(registry 번호 0이 아니면 null이 아니다).
constexpr uint64 FakeRegistry = 7;
constexpr uint32 FakeGeneration = 1;
constexpr int32 MeshLodCount = 4;
constexpr uint32 RendererIndex = 2;
constexpr StringView Label = "Hand.Fire";
constexpr const char* NotUserWarning =
    "Plume mesh renderer {Index} of {Label} mesh {Mesh} parameter binding {Name} is not a User "
    "parameter; it is ignored";
constexpr const char* PortWarning =
    "Plume mesh renderer {Index} of {Label} mesh array port binding {Name} is not supported until "
    "PU15; it is ignored";
constexpr const char* ZeroAxisWarning =
    "Plume mesh renderer {Index} of {Label} has a zero locked axis; (0, 0, 1) is used";
constexpr const char* NotExposedWarning =
    "Plume user parameter {Name} of type {Type} used by {Label} is not exposed by the system; the "
    "binding is ignored";
constexpr const char* NoRenderDataWarning =
    "Plume static mesh {Slot}:{Generation} has no render data; mesh {Index} of {Label} is skipped";
constexpr const char* NotLiveWarning = "Plume static mesh {Slot}:{Generation} is not a live static "
                                       "mesh; mesh {Index} of {Label} is skipped";
constexpr const char* NotMaterialWarning =
    "Plume user parameter {Name} does not hold a material; override {Index} of {Label} uses its "
    "explicit material or the mesh material";

Allocator& Alloc() noexcept {
    return plume_hand_test::TestAllocator();
}

constexpr ObjectHandle Fake(uint32 slot) noexcept {
    return ObjectHandle{FakeRegistry, slot, FakeGeneration};
}

// Mesh 렌더러와 정적 메시가 있는 편집 장면이다(설정 복사 시험).
struct PrepScene {
    PrepScene() noexcept {
        ready = scene.ready;
        holder = scene.NewHolder(PrepPackageId, PackageKind::Editor);
        handle = scene.NewChild(holder, TypeIdOf<PlumeMeshRendererProperties>(), RendererName);
        renderer = scene.Pointer<PlumeMeshRendererProperties>(handle);
        ready = ready && renderer != nullptr;
    }

    // 메시 원소를 하나 더하고 mesh(빈 handle이면 null)를 가리킨다. 렌더러 Borrow를 쥔 채 한다.
    Result<usize> AddEntry(ObjectHandle mesh) noexcept {
        ObjectRegistry& registry = *scene.env.source;
        auto held = scene.Hold<PlumeMeshRendererProperties>(handle);
        if (!held) {
            return Result<usize>::Failure(held.Error());
        }

        auto added = registry.AddElement(registry.OwnerAccess(), handle, renderer->meshes);
        if (!added || mesh.IsNull()) {
            return Move(added);
        }

        PlumeMeshRendererMesh& entry = renderer->meshes[added.Value()];
        auto set = registry.SetElementReference(registry.OwnerAccess(), handle, renderer->meshes,
                                                added.Value(), entry.mesh, mesh);
        if (!set) {
            return Result<usize>::Failure(set.Error());
        }

        return Move(added);
    }

    // 덮어쓰기 원소를 하나 더한다(렌더러 Borrow를 쥔 채).
    Result<usize> AddOverride() noexcept {
        ObjectRegistry& registry = *scene.env.source;
        auto held = scene.Hold<PlumeMeshRendererProperties>(handle);
        if (!held) {
            return Result<usize>::Failure(held.Error());
        }

        return registry.AddElement(registry.OwnerAccess(), handle, renderer->overrideMaterials);
    }

    ObjectHandle NewStaticMesh(StringView name) noexcept {
        return scene.NewChild(holder, TypeIdOf<StaticMesh>(), name);
    }

    Scene scene;
    ObjectHandle holder{};
    ObjectHandle handle{};
    PlumeMeshRendererProperties* renderer = nullptr;
    bool ready = false;
};

// 가짜 메시 LOD l의 화면 크기다(LOD마다 다른 값 — 구간 복사 시험).
float FakeScreenSize(int32 lod) noexcept {
    return 1.0f / static_cast<float>(lod + 2);
}

// handle마다 정한 그리기 정보를 돌려주는 찾기다(모르는 handle은 NotFound).
struct FakeMesh {
    ObjectHandle mesh;
    PlumeMeshRenderInfoStatus status = PlumeMeshRenderInfoStatus::Found;
    int32 lodCount = MeshLodCount;
    int32 minLod = 0;
    Span<const PlumeMeshSlotMaterial> slots;
};

class FakeLookup final : public PlumeMeshRenderInfoLookup {
public:
    FakeLookup(Span<const FakeMesh> meshes, Span<const ObjectHandle> materials) noexcept
        : meshes_(meshes), materials_(materials) {
    }

    Result<PlumeMeshRenderInfoStatus> Find(ObjectHandle mesh,
                                           PlumeMeshRenderInfo& out) const noexcept override {
        ++calls;
        out.Clear();
        if (!failing.IsNull() && mesh == failing) {
            return Result<PlumeMeshRenderInfoStatus>::Failure(ErrorCode::Busy);
        }

        for (const FakeMesh& entry : meshes_) {
            if (entry.mesh != mesh) {
                continue;
            }

            if (entry.status == PlumeMeshRenderInfoStatus::Found) {
                out.lodCount = entry.lodCount;
                out.minLod = entry.minLod;
                // 실제 lookup처럼 할당 실패를 전한다(OutOfMemory 시험).
                for (const PlumeMeshSlotMaterial& slot : entry.slots) {
                    if (auto pushed = out.slots.TryPushBack(slot); !pushed) {
                        out.Clear();
                        return Result<PlumeMeshRenderInfoStatus>::Failure(pushed.Error());
                    }
                }

                if (auto filled = FillLods(entry.lodCount, out); !filled) {
                    out.Clear();
                    return Result<PlumeMeshRenderInfoStatus>::Failure(filled.Error());
                }
            }

            return Result<PlumeMeshRenderInfoStatus>::Success(entry.status);
        }

        return Result<PlumeMeshRenderInfoStatus>::Success(PlumeMeshRenderInfoStatus::NotFound);
    }

    bool IsMaterial(ObjectHandle object) const noexcept override {
        for (const ObjectHandle material : materials_) {
            if (material == object) {
                return true;
            }
        }

        return false;
    }

    // 표에 있는 handle이 살아 있는 메시다(장면 시험이 쓴다).
    bool IsLiveMesh(ObjectHandle mesh) const noexcept override {
        for (const FakeMesh& entry : meshes_) {
            if (!mesh.IsNull() && entry.mesh == mesh) {
                return true;
            }
        }

        return false;
    }

    ObjectHandle failing{};
    mutable int32 calls = 0;

private:
    // LOD마다 FakeScreenSize 값이다(실제 lookup처럼 할당 실패를 전한다).
    static Result<void> FillLods(int32 lodCount, PlumeMeshRenderInfo& out) noexcept {
        for (int32 lod = 0; lod < lodCount; ++lod) {
            if (auto pushed = out.lodScreenSizes.TryPushBack(FakeScreenSize(lod)); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Span<const FakeMesh> meshes_;
    Span<const ObjectHandle> materials_;
};

// User 객체 매개변수 저장소와 그 선언·리더를 함께 둔다(풀이 시험).
struct UserObjects {
    explicit UserObjects(const PlumeMeshRendererSettings& settings) noexcept
        : reader(Alloc()), indices(Alloc()) {
        Array<PlumeUserObjectBinding> bindings(Alloc());
        ready = PlumeMeshUserObjectBindings(settings, bindings).IsOk();
        Span<const PlumeSimUserParameter> declared(users, UserCount);
        ready = ready && reader.Build(bindings.View(), declared, Label).IsOk() &&
                store.AddParameter("User.Rock", PlumeTypes::StaticMesh).IsOk() &&
                store.AddParameter("User.Glow", PlumeTypes::Material).IsOk() &&
                indices.TryResize(reader.Count()).IsOk();
        if (ready) {
            reader.ResolveUsers(store, indices.View());
        }
    }

    static constexpr usize UserCount = 2;
    const PlumeSimUserParameter users[UserCount] = {{"User.Rock", PlumeTypes::StaticMesh, {}},
                                                    {"User.Glow", PlumeTypes::Material, {}}};
    PlumeParameterStore store;
    PlumeUserObjectReader reader;
    Array<int32> indices;
    bool ready = false;
};

// 메시 원소 하나를 더한다(explicit 메시 mesh, User 이름 user). 실패는 CHECK로 남긴다.
void AddMesh(PlumeMeshRendererSettings& settings, ObjectHandle mesh,
             StringView user = StringView()) noexcept {
    auto added = settings.meshes.TryEmplaceBack(Alloc());
    CHECK(added);
    if (added) {
        added.Value()->mesh = mesh;
        CHECK(added.Value()->meshUser.TryAssign(user));
    }
}

void AddOverride(PlumeMeshRendererSettings& settings, ObjectHandle material,
                 StringView user = StringView()) noexcept {
    auto added = settings.overrides.TryEmplaceBack(Alloc());
    CHECK(added);
    if (added) {
        added.Value()->material = material;
        CHECK(added.Value()->materialUser.TryAssign(user));
    }
}

PlumeMeshResolveInput ResolveInput(const PlumeMeshRendererSettings& settings,
                                   const FakeLookup& lookup, PlumeMeshWarnedSet* warned,
                                   const UserObjects* users = nullptr) noexcept {
    PlumeMeshResolveInput input;
    input.settings = &settings;
    input.lookup = &lookup;
    input.label = Label;
    input.warned = warned;
    if (users != nullptr) {
        input.userObjects = &users->reader;
        input.users = &users->store;
        input.userIndices = users->indices.View();
    }

    return input;
}

// 메시 하나·LOD 정보 하나로 원소 하나를 풀어 그 결과를 돌려준다(풀리지 않으면 실패 CHECK).
PlumeMeshEntry ResolveOne(const PlumeMeshEntrySettings& source, int32 lodCount,
                          int32 minLod) noexcept {
    PlumeMeshRendererSettings settings(Alloc());
    PlumeMeshEntry result(Alloc());
    AddMesh(settings, Fake(1));
    if (settings.meshes.IsEmpty()) {
        return result;
    }

    PlumeMeshEntrySettings& entry = settings.meshes[0];
    entry.lodMode = source.lodMode;
    entry.lodLevel = source.lodLevel;
    entry.lodBias = source.lodBias;
    entry.useLodRange = source.useLodRange;
    entry.lodRange = source.lodRange;
    entry.lodDistanceFactor = source.lodDistanceFactor;
    const FakeMesh meshes[] = {{Fake(1), PlumeMeshRenderInfoStatus::Found, lodCount, minLod, {}}};
    const FakeLookup lookup(meshes, {});
    Array<PlumeMeshEntry> out(Alloc());
    const bool resolved =
        PlumeResolveMeshEntries(ResolveInput(settings, lookup, nullptr), out).IsOk();
    CHECK(resolved);
    CHECK(out.Size() == 1);
    if (resolved && out.Size() == 1) {
        result.lodSelection = out[0].lodSelection;
        result.firstLod = out[0].firstLod;
        result.lodCount = out[0].lodCount;
        result.perParticleOpenEnds = out[0].perParticleOpenEnds;
        result.lodDistanceFactor = out[0].lodDistanceFactor;
        result.screenSizes = Move(out[0].screenSizes);
    }

    return result;
}

PlumeMeshEntrySettings LodEntry(PlumeMeshLodMode mode, int32 level = 0, int32 bias = 0) noexcept {
    PlumeMeshEntrySettings entry(Alloc());
    entry.lodMode = mode;
    entry.lodLevel = level;
    entry.lodBias = bias;
    return entry;
}

PlumeRendererParameterValue Value(PlumeRendererParameterState state, int32 integer) noexcept {
    PlumeRendererParameterValue value;
    value.state = state;
    value.integer = state == PlumeRendererParameterState::Value ? integer : 0;
    return value;
}

} // namespace

// UE 생성자가 복사하는 필드를 모두 옮기고, 메시 binding "User."는 meshUser가 되며, 고정 축은
// 정규화하고, User 객체 binding 차례(메시 다음 덮어쓰기)와 번호를 준다.
TEST(Plume_MeshSettingsCopy) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PrepScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle rock = scene.NewStaticMesh("Rock");
    REQUIRE(!rock.IsNull());
    auto first = scene.AddEntry(rock);
    auto second = scene.AddEntry(ObjectHandle{});
    REQUIRE(first && second);
    REQUIRE(scene.AddOverride());
    PlumeMeshRendererProperties& renderer = *scene.renderer;
    PlumeMeshRendererMesh& one = renderer.meshes[first.Value()];
    one.scale = Vec3d(2.0, 3.0, 4.0);
    one.rotation = Rotator<double>(0.0, 90.0, 0.0);
    one.pivotOffset = Vec3d(5.0, 6.0, 7.0);
    one.pivotOffsetSpace = PlumeMeshPivotOffsetSpace::Local;
    one.lodMode = PlumeMeshLodMode::PerParticle;
    one.lodLevel = 1;
    one.lodBias = 2;
    one.lodDistanceFactor = 1.5f;
    one.useLodRange = true;
    one.lodRange = IntVec2(1, 3);
    PlumeMeshRendererMesh& two = renderer.meshes[second.Value()];
    REQUIRE(two.meshParameterBinding.name.TryAssign("User.Rock"));
    renderer.overrideMaterials[0].userParamBinding.name = scene.scene.Of("User.Glow");
    renderer.enableMaterialOverrides = true;
    renderer.rendererVisibility = 3;
    renderer.sourceMode = PlumeRendererSourceMode::Emitter;
    renderer.facingMode = PlumeMeshFacingMode::Velocity;
    renderer.lockedAxisEnable = true;
    renderer.lockedAxis = Vec3d(0.0, 2.0, 0.0);
    renderer.lockedAxisSpace = PlumeMeshLockedAxisSpace::World;
    renderer.sortMode = PlumeSortMode::ViewDistance;
    renderer.sortOnlyWhenTranslucent = false;
    renderer.sortPrecision = PlumeSortPrecision::High;
    renderer.gpuTranslucentLatency = PlumeGpuTranslucentLatency::Immediate;
    renderer.subImageSize = Vec2d(2.0, 3.0);
    renderer.subImageBlend = false;
    renderer.enableFrustumCulling = true;
    renderer.enableCameraDistanceCulling = true;
    renderer.minCameraDistance = 10.0f;
    renderer.maxCameraDistance = 20.0f;
    renderer.castShadows = false;
    renderer.meshBoundsScale = Vec3d(1.0, 2.0, 3.0);

    PlumeMeshRendererSettings settings(Alloc());
    REQUIRE(PlumeMakeMeshRendererSettings(renderer, RendererIndex, FireEmitter, Label,
                                          scene.scene.env.names, settings));
    REQUIRE(settings.meshes.Size() == 2);
    const PlumeMeshEntrySettings& copied = settings.meshes[0];
    CHECK(copied.mesh == rock);
    CHECK(copied.meshUser.IsEmpty());
    CHECK(copied.scale == Vec3(2.0f, 3.0f, 4.0f));
    CHECK(copied.rotation == Quat(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
    CHECK(copied.pivotOffset == Vec3(5.0f, 6.0f, 7.0f));
    CHECK(copied.pivotOffsetSpace == PlumeMeshPivotOffsetSpace::Local);
    CHECK(copied.lodMode == PlumeMeshLodMode::PerParticle);
    CHECK(copied.lodLevel == 1 && copied.lodBias == 2);
    CHECK(copied.lodDistanceFactor == 1.5f);
    CHECK(copied.useLodRange && copied.lodRange == IntVec2(1, 3));
    CHECK(settings.meshes[1].mesh.IsNull());
    CHECK(settings.meshes[1].meshUser.View() == "User.Rock");
    REQUIRE(settings.overrides.Size() == 1);
    CHECK(settings.overrides[0].material.IsNull());
    CHECK(settings.overrides[0].materialUser.View() == "User.Glow");
    CHECK(settings.enableMaterialOverrides);
    CHECK(settings.rendererVisibility == 3);
    CHECK(settings.sourceMode == PlumeRendererSourceMode::Emitter);
    CHECK(settings.facingMode == PlumeMeshFacingMode::Velocity);
    CHECK(settings.lockedAxisEnable);
    CHECK(settings.lockedAxis == Vec3(0.0f, 1.0f, 0.0f));
    CHECK(settings.lockedAxisSpace == PlumeMeshLockedAxisSpace::World);
    CHECK(settings.sortMode == PlumeSortMode::ViewDistance);
    CHECK(!settings.sortOnlyWhenTranslucent);
    CHECK(settings.sortPrecision == PlumeSortPrecision::High);
    CHECK(settings.gpuTranslucentLatency == PlumeGpuTranslucentLatency::Immediate);
    CHECK(settings.subImageSize == Vec2(2.0f, 3.0f));
    CHECK(!settings.subImageBlend);
    CHECK(settings.enableFrustumCulling && settings.enableCameraDistanceCulling);
    CHECK(settings.minCameraDistance == 10.0f && settings.maxCameraDistance == 20.0f);
    CHECK(!settings.castShadows);
    CHECK(settings.meshBoundsScale == Vec3(1.0f, 2.0f, 3.0f));
    CHECK(logs.Count(ZeroAxisWarning) == 0);
    CHECK(logs.Count(NotUserWarning) == 0);
    CHECK(PlumeMeshRendererHasMesh(settings));

    Array<PlumeUserObjectBinding> bindings(Alloc());
    REQUIRE(PlumeMeshUserObjectBindings(settings, bindings));
    REQUIRE(bindings.Size() == 3);
    CHECK(bindings[0].name.IsEmpty() && bindings[0].type == PlumeTypes::StaticMesh);
    CHECK(bindings[1].name == "User.Rock" && bindings[1].type == PlumeTypes::StaticMesh);
    CHECK(bindings[2].name == "User.Glow" && bindings[2].type == PlumeTypes::Material);
    CHECK(PlumeMeshUserObjectIndex(settings, PlumeMeshUserObjectKind::Mesh, 1) == 1);
    CHECK(PlumeMeshUserObjectIndex(settings, PlumeMeshUserObjectKind::Material, 0) == 2);
}

// 메시 binding이 User가 아니면(System·풀린 Emitter) 경고 뒤 없음, Particles는 InvalidArgument와 빈
// 목록, 배열 포트 binding은 경고 뒤 무시다.
TEST(Plume_MeshSettingsBindingWarnings) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PrepScene scene;
    REQUIRE(scene.ready);
    auto first = scene.AddEntry(ObjectHandle{});
    auto second = scene.AddEntry(ObjectHandle{});
    REQUIRE(first && second);
    PlumeMeshRendererProperties& renderer = *scene.renderer;
    REQUIRE(renderer.meshes[first.Value()].meshParameterBinding.name.TryAssign("System.Rock"));
    REQUIRE(renderer.meshes[second.Value()].meshParameterBinding.name.TryAssign("Emitter.Rock"));
    REQUIRE(renderer.meshesBinding.name.TryAssign("User.Meshes"));

    PlumeMeshRendererSettings settings(Alloc());
    REQUIRE(PlumeMakeMeshRendererSettings(renderer, RendererIndex, FireEmitter, Label,
                                          scene.scene.env.names, settings));
    REQUIRE(settings.meshes.Size() == 2);
    CHECK(settings.meshes[0].meshUser.IsEmpty());
    CHECK(settings.meshes[1].meshUser.IsEmpty());
    CHECK(logs.Count(NotUserWarning) == 2);
    CHECK(logs.Count(PortWarning) == 1);
    CHECK(!PlumeMeshRendererHasMesh(settings));

    REQUIRE(renderer.meshes[first.Value()].meshParameterBinding.name.TryAssign("Particles.Rock"));
    auto made = PlumeMakeMeshRendererSettings(renderer, RendererIndex, FireEmitter, Label,
                                              scene.scene.env.names, settings);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(settings.meshes.IsEmpty());
    CHECK(settings.overrides.IsEmpty());
}

// 길이 0인 고정 축은 (0, 0, 1)과 경고 한 번이다(PUD240).
TEST(Plume_MeshSettingsZeroLockedAxis) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PrepScene scene;
    REQUIRE(scene.ready);
    PlumeMeshRendererProperties renderer(Alloc());
    renderer.lockedAxis = Vec3d(0.0, 0.0, 0.0);
    PlumeMeshRendererSettings settings(Alloc());
    REQUIRE(PlumeMakeMeshRendererSettings(renderer, RendererIndex, FireEmitter, Label,
                                          scene.scene.env.names, settings));
    CHECK(settings.lockedAxis == Vec3(0.0f, 0.0f, 1.0f));
    CHECK(logs.Count(ZeroAxisWarning) == 1);
    // UE SMALL_NUMBER: 길이 1e-4 이하는 0으로 본다. 그보다 길면 정규화한다.
    renderer.lockedAxis = Vec3d(5.0e-5, 0.0, 0.0);
    REQUIRE(PlumeMakeMeshRendererSettings(renderer, RendererIndex, FireEmitter, Label,
                                          scene.scene.env.names, settings));
    CHECK(settings.lockedAxis == Vec3(0.0f, 0.0f, 1.0f));
    CHECK(logs.Count(ZeroAxisWarning) == 2);
    renderer.lockedAxis = Vec3d(1.0e-3, 0.0, 0.0);
    REQUIRE(PlumeMakeMeshRendererSettings(renderer, RendererIndex, FireEmitter, Label,
                                          scene.scene.env.names, settings));
    CHECK(math::Abs(settings.lockedAxis.x - 1.0f) < 1.0e-5f);
    CHECK(logs.Count(ZeroAxisWarning) == 2);
    // 원소가 없으면 메시 없는 렌더러다.
    CHECK(settings.meshes.IsEmpty());
    CHECK(!PlumeMeshRendererHasMesh(settings));
}

// 메시 없음 판정: 빈 원소만 있으면 거짓, meshUser만 있어도 참이다.
TEST(Plume_MeshSettingsHasMesh) {
    PlumeMeshRendererSettings settings(Alloc());
    CHECK(!PlumeMeshRendererHasMesh(settings));
    AddMesh(settings, ObjectHandle{});
    CHECK(!PlumeMeshRendererHasMesh(settings));
    AddMesh(settings, ObjectHandle{}, "User.Rock");
    CHECK(PlumeMeshRendererHasMesh(settings));
    PlumeMeshRendererSettings explicitOnly(Alloc());
    AddMesh(explicitOnly, Fake(1));
    CHECK(PlumeMeshRendererHasMesh(explicitOnly));
}

// 리더 Build: 이름(대소문자 무시)·타입이 같은 선언만 이름을 갖고, 선언 없음·타입 다름은 경고,
// 빈 이름은 경고 없이 없음이다.
TEST(Plume_UserObjectReaderBuild) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const PlumeSimUserParameter users[] = {{"User.Rock", PlumeTypes::StaticMesh, {}},
                                           {"User.Glow", PlumeTypes::Material, {}},
                                           {"User.Count", PlumeTypes::Int, {}}};
    const PlumeUserObjectBinding bindings[] = {{"User.Rock", PlumeTypes::StaticMesh},
                                               {"user.rock", PlumeTypes::StaticMesh},
                                               {"User.Glow", PlumeTypes::StaticMesh},
                                               {"User.Missing", PlumeTypes::Material},
                                               {StringView(), PlumeTypes::Material}};
    PlumeUserObjectReader reader(Alloc());
    REQUIRE(reader.Build(bindings, users, Label));
    REQUIRE(reader.Count() == 5);
    CHECK(reader.NameAt(0) == "User.Rock");
    CHECK(reader.NameAt(1) == "User.Rock");
    CHECK(reader.NameAt(2).IsEmpty());
    CHECK(reader.NameAt(3).IsEmpty());
    CHECK(reader.NameAt(4).IsEmpty());
    CHECK(logs.Count(NotExposedWarning) == 2);

    // 다시 부르면 앞 결과를 지운다.
    REQUIRE(reader.Build(Span<const PlumeUserObjectBinding>(bindings, 1), users, Label));
    CHECK(reader.Count() == 1);
}

// 저장소 번호 풀기·읽기: 같은 이름·타입만 번호, 없으면 −1이고 읽으면 빈 handle, 저장소 layout이
// 바뀌면 다시 풀어 새 번호를 쓴다. ObjectAt은 객체 타입이 아니면 빈 handle이다.
TEST(Plume_UserObjectReaderResolveRead) {
    const PlumeSimUserParameter users[] = {{"User.Rock", PlumeTypes::StaticMesh, {}},
                                           {"User.Glow", PlumeTypes::Material, {}}};
    const PlumeUserObjectBinding bindings[] = {{"User.Rock", PlumeTypes::StaticMesh},
                                               {"User.Glow", PlumeTypes::Material}};
    PlumeUserObjectReader reader(Alloc());
    REQUIRE(reader.Build(bindings, users, Label));
    PlumeParameterStore store;
    REQUIRE(store.AddParameter("User.Count", PlumeTypes::Int));
    REQUIRE(store.AddParameter("User.Rock", PlumeTypes::StaticMesh));
    // 저장소의 Glow는 타입이 다르다.
    REQUIRE(store.AddParameter("User.Glow", PlumeTypes::Texture));
    REQUIRE(store.SetObject("User.Rock", Fake(4)));
    int32 indices[2] = {};
    reader.ResolveUsers(store, indices);
    CHECK(indices[0] == 1);
    CHECK(indices[1] == -1);
    CHECK(reader.Read(&store, indices, 0) == Fake(4));
    CHECK(reader.Read(&store, indices, 1).IsNull());
    CHECK(reader.Read(nullptr, indices, 0).IsNull());
    CHECK(store.ObjectAt(0).IsNull());
    CHECK(store.ObjectAt(1) == Fake(4));

    const uint32 version = store.LayoutVersion();
    REQUIRE(store.RemoveParameter("User.Count"));
    CHECK(store.LayoutVersion() != version);
    reader.ResolveUsers(store, indices);
    CHECK(indices[0] == 0);
    CHECK(reader.Read(&store, indices, 0) == Fake(4));
}

// 메시 고르기: User 메시가 먼저, User 객체가 찾아지지 않으면 explicit, 둘 다 없으면 빠짐. 찾지
// 못한 메시 경고(두 문구)는 같은 warned면 메시마다 한 번, warned가 없으면 부를 때마다다.
TEST(Plume_MeshResolvePick) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeMeshRendererSettings settings(Alloc());
    AddMesh(settings, Fake(2), "User.Rock"); // User Rock(1) Found → 1
    AddMesh(settings, Fake(3));              // explicit Found → 3
    AddMesh(settings, ObjectHandle{});       // 빠짐
    AddMesh(settings, Fake(4));              // NotFound → 빠짐·경고
    AddMesh(settings, Fake(5));              // NoRenderData → 빠짐·경고
    const FakeMesh meshes[] = {
        {Fake(1), PlumeMeshRenderInfoStatus::Found, MeshLodCount, 0, {}},
        {Fake(2), PlumeMeshRenderInfoStatus::Found, MeshLodCount, 0, {}},
        {Fake(3), PlumeMeshRenderInfoStatus::Found, MeshLodCount, 0, {}},
        {Fake(5), PlumeMeshRenderInfoStatus::NoRenderData, MeshLodCount, 0, {}}};
    const FakeLookup lookup(meshes, {});
    UserObjects users(settings);
    REQUIRE(users.ready);
    REQUIRE(users.store.SetObject("User.Rock", Fake(1)));
    PlumeMeshWarnedSet warned(Alloc());
    Array<PlumeMeshEntry> out(Alloc());
    for (int32 round = 0; round < 2; ++round) {
        REQUIRE(PlumeResolveMeshEntries(ResolveInput(settings, lookup, &warned, &users), out));
        REQUIRE(out.Size() == 2);
        CHECK(out[0].sourceIndex == 0 && out[0].mesh == Fake(1));
        CHECK(out[1].sourceIndex == 1 && out[1].mesh == Fake(3));
        CHECK(logs.Count(NotLiveWarning) == 1);
        CHECK(logs.Count(NoRenderDataWarning) == 1);
    }

    // User 객체가 살아 있는 메시가 아니면 경고 뒤 explicit 메시다.
    REQUIRE(users.store.SetObject("User.Rock", Fake(9)));
    REQUIRE(PlumeResolveMeshEntries(ResolveInput(settings, lookup, &warned, &users), out));
    REQUIRE(out.Size() == 2);
    CHECK(out[0].mesh == Fake(2));
    CHECK(logs.Count(NotLiveWarning) == 2);

    // 리더가 없으면 explicit 메시이고, warned가 없으면 같은 메시 경고가 또 난다.
    REQUIRE(PlumeResolveMeshEntries(ResolveInput(settings, lookup, nullptr), out));
    REQUIRE(out.Size() == 2);
    CHECK(out[0].mesh == Fake(2));
    CHECK(logs.Count(NotLiveWarning) == 3);
    CHECK(logs.Count(NoRenderDataWarning) == 2);
}

// 찾기 오류는 전파하고 out은 빈다. 메시가 하나도 풀리지 않으면 out이 빈다.
TEST(Plume_MeshResolveLookupError) {
    PlumeMeshRendererSettings settings(Alloc());
    AddMesh(settings, Fake(1));
    AddMesh(settings, Fake(2));
    const FakeMesh meshes[] = {{Fake(1), PlumeMeshRenderInfoStatus::Found, MeshLodCount, 0, {}},
                               {Fake(2), PlumeMeshRenderInfoStatus::Found, MeshLodCount, 0, {}}};
    FakeLookup lookup(meshes, {});
    lookup.failing = Fake(2);
    Array<PlumeMeshEntry> out(Alloc());
    auto resolved = PlumeResolveMeshEntries(ResolveInput(settings, lookup, nullptr), out);
    REQUIRE(!resolved);
    CHECK(resolved.Error() == ErrorCode::Busy);
    CHECK(out.IsEmpty());

    PlumeMeshRendererSettings none(Alloc());
    AddMesh(none, ObjectHandle{});
    REQUIRE(PlumeResolveMeshEntries(ResolveInput(none, lookup, nullptr), out));
    CHECK(out.IsEmpty());
}

// LOD 방식 다섯(10.17.6절 표): minLod, 음수 lodLevel·lodBias, n을 넘는 값, 범위 밖이면 lodCount 0
// (원소는 남음), PerParticle useLodRange의 min 끝과 열린 끝.
TEST(Plume_MeshResolveLod) {
    using Mode = PlumeMeshLodMode;
    using Selection = PlumeMeshLodSelection;
    struct Case {
        PlumeMeshEntrySettings entry;
        int32 minLod;
        Selection selection;
        int32 first;
        int32 count;
    };

    PlumeMeshEntrySettings ranged = LodEntry(Mode::PerParticle);
    ranged.useLodRange = true;
    ranged.lodRange = IntVec2(1, 3);
    PlumeMeshEntrySettings wide = LodEntry(Mode::PerParticle);
    wide.useLodRange = true;
    wide.lodRange = IntVec2(0, 10);
    PlumeMeshEntrySettings empty = LodEntry(Mode::PerParticle);
    empty.useLodRange = true;
    empty.lodRange = IntVec2(3, 2);
    Case cases[] = {
        {LodEntry(Mode::LodLevel, 0), 1, Selection::Fixed, 1, 1},
        {LodEntry(Mode::LodLevel, -1), 1, Selection::Fixed, 1, 1},
        {LodEntry(Mode::LodLevel, 3), 1, Selection::Fixed, 3, 1},
        {LodEntry(Mode::LodLevel, 4), 0, Selection::Fixed, 4, 0},
        {LodEntry(Mode::LodLevel, -2), -3, Selection::Fixed, -2, 0},
        {LodEntry(Mode::LodBias, 0, 1), 1, Selection::Fixed, 2, 1},
        {LodEntry(Mode::LodBias, 0, -5), 1, Selection::Fixed, 0, 1},
        {LodEntry(Mode::LodBias, 0, 3), 1, Selection::Fixed, 4, 0},
        {LodEntry(Mode::ByComponentBounds), 1, Selection::ObjectBounds, 1, 3},
        {LodEntry(Mode::ByComponentBounds), 5, Selection::ObjectBounds, 5, 0},
        {LodEntry(Mode::ComponentOrigin), 0, Selection::ObjectOrigin, 0, 4},
        {LodEntry(Mode::PerParticle), 1, Selection::PerParticle, 1, 3},
        {Move(ranged), 0, Selection::PerParticle, 1, 2},
        {Move(wide), 1, Selection::PerParticle, 1, 3},
        {Move(empty), 0, Selection::PerParticle, 3, 0},
    };
    for (const Case& test : cases) {
        const PlumeMeshEntry entry = ResolveOne(test.entry, MeshLodCount, test.minLod);
        CHECK(entry.lodSelection == test.selection);
        CHECK(entry.firstLod == test.first);
        CHECK(entry.lodCount == test.count);
        CHECK(entry.perParticleOpenEnds == (test.selection == Selection::PerParticle));
        // 구간 LOD마다 화면 크기를 복사한다(10.21.5절).
        const usize count = test.count > 0 ? static_cast<usize>(test.count) : 0;
        REQUIRE(entry.screenSizes.Size() == count);
        for (usize index = 0; index < count; ++index) {
            CHECK(entry.screenSizes[index] ==
                  FakeScreenSize(test.first + static_cast<int32>(index)));
        }
    }

    PlumeMeshEntrySettings far = LodEntry(Mode::ByComponentBounds);
    far.lodDistanceFactor = 2.5f;
    CHECK(ResolveOne(far, MeshLodCount, 0).lodDistanceFactor == 2.5f);
}

// 섹션 슬롯·덮어쓰기: 꺼지면 슬롯 머티리얼 그대로(쓰지 않는 슬롯·빈 슬롯은 빈 handle), 켜지면 User
// 머티리얼이 먼저, User 객체가 머티리얼이 아니면 경고 뒤 explicit, explicit이 비면 슬롯, 쓰지 않는
// 슬롯은 건너뜀, 슬롯보다 많은 덮어쓰기는 쓰지 않는다.
TEST(Plume_MeshResolveMaterials) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle slotMaterial = Fake(20);
    const ObjectHandle glow = Fake(21);
    const ObjectHandle explicitOne = Fake(22);
    const ObjectHandle explicitTwo = Fake(23);
    const ObjectHandle notMaterial = Fake(24);
    const PlumeMeshSlotMaterial slots[] = {{true, slotMaterial},
                                           {false, ObjectHandle{}},
                                           {true, ObjectHandle{}},
                                           {true, slotMaterial}};
    const FakeMesh meshes[] = {{Fake(1), PlumeMeshRenderInfoStatus::Found, 1, 0, slots}};
    const ObjectHandle materials[] = {slotMaterial, glow, explicitOne, explicitTwo};
    const FakeLookup lookup(meshes, materials);
    PlumeMeshRendererSettings settings(Alloc());
    AddMesh(settings, Fake(1));
    // 슬롯마다 덮어쓰기 하나다. User.Glow가 머티리얼이면 0·2·3이 glow, 머티리얼이 아니면 0은
    // explicitOne, 2는 explicitTwo, 3은 explicit이 비어 슬롯 머티리얼이다. 1은 쓰지 않는 슬롯이라
    // 그대로, 다섯째는 슬롯 밖이라 쓰지 않는다.
    AddOverride(settings, explicitOne, "User.Glow");
    AddOverride(settings, explicitTwo);
    AddOverride(settings, explicitTwo, "User.Glow");
    AddOverride(settings, ObjectHandle{}, "User.Glow");
    AddOverride(settings, explicitOne);
    UserObjects users(settings);
    REQUIRE(users.ready);
    REQUIRE(users.store.SetObject("User.Glow", glow));
    PlumeMeshWarnedSet warned(Alloc());
    Array<PlumeMeshEntry> out(Alloc());

    REQUIRE(PlumeResolveMeshEntries(ResolveInput(settings, lookup, &warned, &users), out));
    REQUIRE(out.Size() == 1);
    REQUIRE(out[0].materials.Size() == 4);
    CHECK(out[0].materials[0] == slotMaterial);
    CHECK(out[0].materials[1].IsNull());
    CHECK(out[0].materials[2].IsNull());
    CHECK(out[0].materials[3] == slotMaterial);

    settings.enableMaterialOverrides = true;
    REQUIRE(PlumeResolveMeshEntries(ResolveInput(settings, lookup, &warned, &users), out));
    REQUIRE(out[0].materials.Size() == 4);
    CHECK(out[0].materials[0] == glow);
    CHECK(out[0].materials[1].IsNull());
    CHECK(out[0].materials[2] == glow);
    CHECK(out[0].materials[3] == glow);
    CHECK(logs.Count(NotMaterialWarning) == 0);

    REQUIRE(users.store.SetObject("User.Glow", notMaterial));
    for (int32 round = 0; round < 2; ++round) {
        REQUIRE(PlumeResolveMeshEntries(ResolveInput(settings, lookup, &warned, &users), out));
        CHECK(out[0].materials[0] == explicitOne);
        CHECK(out[0].materials[2] == explicitTwo);
        CHECK(out[0].materials[3] == slotMaterial);
        // 같은 객체의 경고는 warned로 한 번이다.
        CHECK(logs.Count(NotMaterialWarning) == 1);
    }
}

// PU7e5b static bool 바꿈(10.21-Pu7eRenderConnection.ko.md 10.21.6절): 덮어쓰기를 푼 뒤 원본이
// 같은 슬롯만 바꾸고(User 덮어쓰기 머티리얼도 원본과 같으면 바뀜), 빈 슬롯·쌍에 없는 머티리얼은
// 그대로다. 같은 원본이 둘이면 앞 쌍이다.
TEST(Plume_MeshResolveStaticSwitches) {
    const ObjectHandle slotMaterial = Fake(30);
    const ObjectHandle other = Fake(31);
    const ObjectHandle glow = Fake(32);
    const ObjectHandle swapped = Fake(33);
    const ObjectHandle second = Fake(34);
    const ObjectHandle glowSwapped = Fake(35);
    const PlumeMeshSlotMaterial slots[] = {
        {true, slotMaterial}, {true, other}, {true, ObjectHandle{}}, {true, slotMaterial}};
    const FakeMesh meshes[] = {{Fake(1), PlumeMeshRenderInfoStatus::Found, 1, 0, slots}};
    const ObjectHandle materials[] = {slotMaterial, other, glow, swapped, second, glowSwapped};
    const FakeLookup lookup(meshes, materials);
    PlumeMeshRendererSettings settings(Alloc());
    AddMesh(settings, Fake(1));
    REQUIRE(
        settings.staticSwitchMaterials.TryPushBack(PlumeMeshMaterialSwap{slotMaterial, swapped}));
    REQUIRE(
        settings.staticSwitchMaterials.TryPushBack(PlumeMeshMaterialSwap{slotMaterial, second}));
    REQUIRE(settings.staticSwitchMaterials.TryPushBack(PlumeMeshMaterialSwap{glow, glowSwapped}));
    Array<PlumeMeshEntry> out(Alloc());

    REQUIRE(PlumeResolveMeshEntries(ResolveInput(settings, lookup, nullptr), out));
    REQUIRE(out.Size() == 1);
    REQUIRE(out[0].materials.Size() == 4);
    CHECK(out[0].materials[0] == swapped);
    CHECK(out[0].materials[1] == other);
    CHECK(out[0].materials[2].IsNull());
    CHECK(out[0].materials[3] == swapped);

    // 덮어쓰기 뒤에 바꾼다: 슬롯 3을 glow로 덮으면 glow의 쌍이 걸린다.
    settings.enableMaterialOverrides = true;
    AddOverride(settings, ObjectHandle{});
    AddOverride(settings, ObjectHandle{});
    AddOverride(settings, ObjectHandle{});
    AddOverride(settings, glow);
    REQUIRE(PlumeResolveMeshEntries(ResolveInput(settings, lookup, nullptr), out));
    REQUIRE(out[0].materials.Size() == 4);
    CHECK(out[0].materials[0] == swapped);
    CHECK(out[0].materials[3] == glowSwapped);
}

// Emitter 판정: 보이기 tag Value(같음·다름·음수의 부호 없는 비교)·Zero·Default, 메시 번호 Value·
// −1·−2·Zero·Default, binding이 없으면 참·−1이다.
TEST(Plume_MeshEmitterFilter) {
    PlumeMeshRendererProperties renderer(Alloc());
    // 입자 열이 아닌 binding(User)은 layout 매개변수다.
    REQUIRE(PlumeSetBindingName(renderer.rendererVisibilityTagBinding, "User.Tag",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(PlumeSetBindingName(renderer.meshIndexBinding, "User.Index",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    PlumeDataSetLayout particles;
    PlumeMeshLayout layout(Alloc());
    REQUIRE(layout.Build(renderer, particles, FireContext(false), Label));
    const Span<const PlumeRendererParameterBinding> bindings = layout.ParameterBindings();
    usize tagAt = bindings.Size();
    usize indexAt = bindings.Size();
    for (usize index = 0; index < bindings.Size(); ++index) {
        if (bindings[index].slot == PlumeMeshLayout::VisibilityTagParameterSlot) {
            tagAt = index;
        } else if (bindings[index].slot == PlumeMeshLayout::MeshIndexParameterSlot) {
            indexAt = index;
        }
    }

    REQUIRE(tagAt < bindings.Size() && indexAt < bindings.Size());
    Array<PlumeRendererParameterValue> values(Alloc());
    REQUIRE(values.TryResize(bindings.Size()));
    PlumeMeshRendererSettings settings(Alloc());
    using State = PlumeRendererParameterState;
    auto filter = [&](PlumeRendererParameterValue tag, PlumeRendererParameterValue mesh) {
        values[tagAt] = tag;
        values[indexAt] = mesh;
        return PlumeMeshEmitterFilter(settings, layout, values.View());
    };

    settings.rendererVisibility = 3;
    CHECK(filter(Value(State::Value, 3), Value(State::Value, 2)).visible);
    CHECK(filter(Value(State::Value, 3), Value(State::Value, 2)).meshIndex == 2);
    CHECK(!filter(Value(State::Value, 4), Value(State::Value, -1)).visible);
    CHECK(filter(Value(State::Value, 4), Value(State::Value, -1)).meshIndex == -1);
    CHECK(filter(Value(State::Value, 3), Value(State::Value, -2)).meshIndex == -2);
    // 원소 수 이상의 번호도 그대로다(sourceIndex와 같은 원소가 없어 아무것도 그리지 않는다).
    CHECK(filter(Value(State::Value, 3), Value(State::Value, 5)).meshIndex == 5);
    CHECK(!filter(Value(State::Zero, 0), Value(State::Zero, 0)).visible);
    CHECK(filter(Value(State::Zero, 0), Value(State::Zero, 0)).meshIndex == 0);
    CHECK(filter(Value(State::Default, 0), Value(State::Default, 0)).visible);
    CHECK(filter(Value(State::Default, 0), Value(State::Default, 0)).meshIndex == -1);
    settings.rendererVisibility = 0;
    CHECK(filter(Value(State::Zero, 0), Value(State::Default, 0)).visible);
    settings.rendererVisibility = 0xFFFFFFFFu;
    CHECK(filter(Value(State::Value, -1), Value(State::Default, 0)).visible);

    PlumeMeshRendererProperties plain(Alloc());
    PlumeMeshLayout none(Alloc());
    REQUIRE(none.Build(plain, particles, FireContext(false), Label));
    REQUIRE(none.ParameterBindings().IsEmpty());
    const PlumeMeshEmitterFilterResult open =
        PlumeMeshEmitterFilter(settings, none, Span<const PlumeRendererParameterValue>());
    CHECK(open.visible);
    CHECK(open.meshIndex == -1);
}

// pivot offset 공간 넷 × localSpace(UE PreparePerMeshData).
TEST(Plume_MeshPivotOffset) {
    const Transform toWorld(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::Pi<double> / 2.0),
                            Vec3d(100.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0));
    PlumeMeshEntry entry(Alloc());
    entry.pivotOffset = Vec3(1.0f, 0.0f, 0.0f);
    const Vec3 transformed = Vec3(toWorld.TransformVector(Vec3d(1.0, 0.0, 0.0)));
    struct Case {
        PlumeMeshPivotOffsetSpace space;
        bool localSpace;
        bool meshSpace;
        bool transformedOffset;
    };

    const Case cases[] = {
        {PlumeMeshPivotOffsetSpace::Mesh, false, true, false},
        {PlumeMeshPivotOffsetSpace::Mesh, true, true, false},
        {PlumeMeshPivotOffsetSpace::Local, false, false, true},
        {PlumeMeshPivotOffsetSpace::Local, true, false, true},
        {PlumeMeshPivotOffsetSpace::Simulation, true, false, true},
        {PlumeMeshPivotOffsetSpace::Simulation, false, false, false},
        {PlumeMeshPivotOffsetSpace::World, true, false, false},
        {PlumeMeshPivotOffsetSpace::World, false, false, false},
    };
    for (const Case& test : cases) {
        entry.pivotOffsetSpace = test.space;
        const PlumeMeshPivotOffsetResult pivot =
            PlumeMeshPivotOffset(entry, test.localSpace, toWorld);
        CHECK(pivot.meshSpace == test.meshSpace);
        CHECK(pivot.offset == (test.transformedOffset ? transformed : entry.pivotOffset));
    }

    // 회전 90°·배율 2: (1, 0, 0) → (0, 2, 0)(이동은 쓰지 않는다).
    CHECK(math::Abs(transformed.x) < 1.0e-5f);
    CHECK(math::Abs(transformed.y - 2.0f) < 1.0e-5f);
}

// 할당 실패: 풀이·설정 복사는 OutOfMemory와 빈 목록, 리더 Build는 OutOfMemory와 원소 0개다.
TEST(Plume_MeshPrepOutOfMemory) {
    PlumeMeshRendererSettings settings(Alloc());
    AddMesh(settings, Fake(1));
    const PlumeMeshSlotMaterial slots[] = {{true, Fake(20)}};
    const FakeMesh meshes[] = {{Fake(1), PlumeMeshRenderInfoStatus::Found, 1, 0, slots}};
    const FakeLookup lookup(meshes, {});
    test::NFailAllocator failing(Alloc());
    Array<PlumeMeshEntry> out(failing);
    failing.FailOnAttempt(1);
    auto resolved = PlumeResolveMeshEntries(ResolveInput(settings, lookup, nullptr), out);
    failing.DisableFailure();
    REQUIRE(!resolved);
    CHECK(resolved.Error() == ErrorCode::OutOfMemory);
    CHECK(out.IsEmpty());

    // LOD 값 복사(찾기 결과·원소 배열)까지 모든 할당 자리에서 실패를 전하고 out은 빈다. 입자마다
    // 고르기라 세 LOD를 모두 복사한다(기본 LodLevel은 한 LOD).
    settings.meshes[0].lodMode = PlumeMeshLodMode::PerParticle;
    const FakeMesh lodMeshes[] = {{Fake(1), PlumeMeshRenderInfoStatus::Found, 3, 0, slots}};
    const FakeLookup lodLookup(lodMeshes, {});
    bool succeeded = false;
    for (uint32 attempt = 1; attempt < 64 && !succeeded; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto again = PlumeResolveMeshEntries(ResolveInput(settings, lodLookup, nullptr), out);
        failing.DisableFailure();
        if (again) {
            succeeded = true;
            REQUIRE(out.Size() == 1);
            CHECK(out[0].screenSizes.Size() == 3);
            continue;
        }

        CHECK(again.Error() == ErrorCode::OutOfMemory);
        CHECK(out.IsEmpty());
    }

    CHECK(succeeded);

    PrepScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddEntry(ObjectHandle{}));
    REQUIRE(scene.renderer->meshes[0].meshParameterBinding.name.TryAssign("User.Rock"));
    PlumeMeshRendererSettings failingSettings(failing);
    failing.FailOnAttempt(1);
    auto made = PlumeMakeMeshRendererSettings(*scene.renderer, RendererIndex, FireEmitter, Label,
                                              scene.scene.env.names, failingSettings);
    failing.DisableFailure();
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::OutOfMemory);
    CHECK(failingSettings.meshes.IsEmpty());

    const PlumeSimUserParameter users[] = {{"User.Rock", PlumeTypes::StaticMesh, {}}};
    const PlumeUserObjectBinding bindings[] = {{"User.Rock", PlumeTypes::StaticMesh}};
    PlumeUserObjectReader reader(failing);
    failing.FailOnAttempt(1);
    auto built = reader.Build(bindings, users, Label);
    failing.DisableFailure();
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::OutOfMemory);
    CHECK(reader.Count() == 0);
}

} // namespace plume_mesh_prep_tests_file
