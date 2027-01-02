#include "PlumeSpritesSystems.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeEngineScriptIds.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeScriptVersion.h>
#include <Plume/PlumeSortMode.h>
#include <Plume/PlumeSpriteFacing.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <PlumeTools/PlumeEmitterGraphNodes.h>
#include <PlumeTools/PlumeGraphBuilder.h>
#include <PlumeTools/PlumeGraphChain.h>
#include <PlumeTools/PlumeGraphPinSpec.h>
#include <PlumeTools/PlumeSystemAssembly.h>
#include <PlumeTools/PlumeSystemGraphNodes.h>

namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogPlumeSprites{"Sandbox.PlumeSprites"};

// 버전·슬롯·그래프 id 위 값이다("PLSPVERS"·"PLSPSLOT"·"PLSPGRPH"). 아래 값은 시스템 번호 × 16 +
// 이미터 번호다(시스템 그래프는 이미터 번호 15).
constexpr uint64 SpritesVersionHigh = 0x504c535056455253ull;
constexpr uint64 SpritesSlotHigh = 0x504c5350534c4f54ull;
constexpr uint64 SpritesGraphHigh = 0x504c535047525048ull;
constexpr uint64 SpritesSystemGraphLow = 15;
constexpr uint64 SpritesEmitterStride = 16;
// 그래프 노드 id 위 값의 앞부분이다(뒤 16 bit에 그래프 번호).
constexpr uint64 SpritesNodeHigh = 0x504c53504e000000ull;

constexpr StringView SpritesVersionName = "V1";
constexpr StringView SpritesRendererName = "Sprite";
// 결정적 이미터의 시드다(08.21절 — 결정적 이미터는 인스턴스 시드를 0으로 쓴다).
constexpr int32 SpritesSeed = 20261231;

// 모듈 호출 이름(UE 스택 이름 — 입력 덮기 `<이름>.<입력>`의 앞)이다.
constexpr StringView CallSystemState = "SystemState";
constexpr StringView CallEmitterState = "EmitterState";
constexpr StringView CallSpawnRate = "SpawnRate";
constexpr StringView CallSpawnBurst = "SpawnBurst_Instantaneous";
constexpr StringView CallInitialize = "InitializeParticle";
constexpr StringView CallShape = "ShapeLocation";
constexpr StringView CallVelocity = "AddVelocity";
constexpr StringView CallSolve = "SolveForcesAndVelocity";
constexpr StringView CallParticleState = "ParticleState";
constexpr StringView CallGravity = "GravityForce";
constexpr StringView CallDrag = "Drag";
constexpr StringView CallScaleColor = "ScaleColor";
constexpr StringView CallScaleSize = "ScaleSpriteSize";
constexpr StringView CallRotationRate = "SpriteRotationRate";
constexpr StringView CallSubUv = "SubUVAnimation";

// 모듈 static enum 값이다(PlumeLibraryEnums.cpp 차례 — UE enum 차례).
constexpr int32 SizeUniform = 1;          // PlumeSizeScaleMode Uniform
constexpr int32 SizeRandomUniform = 2;    // PlumeSizeScaleMode RandomUniform
constexpr int32 ShapeCylinder = 1;        // PlumeLocationShapes Cylinder
constexpr int32 ShapeBoxPlane = 2;        // PlumeLocationShapes BoxPlane
constexpr int32 LoopDurationInfinite = 1; // PlumeInfiniteLoopDuration Infinite
constexpr int32 LifeCycleSelf = 1;        // PlumeEmitterLifeCycleMode Self
constexpr int32 LoopBehaviorOnce = 1;     // PlumeEmitterStateOptions Once
// SubUV Animation의 Define SubUV Setup Manually Manual 값이다(PlumeAutomaticManual — UE 차례).
constexpr int32 SubUvSetupManual = 1;
// VM bool 참이다(모든 bit — 7장).
constexpr int32 SpritesVmTrue = -1;
constexpr int32 OffsetModeDefault = 0; // PlumeOffsetMode Default(기본값 None은 Offset을 읽지 않음)
constexpr int32 LifetimeRandom = 1;    // PlumeLifetimeMode Random
constexpr int32 SpriteRotationRandom = 1; // PlumeSpriteRotationMode Random
constexpr int32 VelocityFromPoint = 1;    // PlumeVelocityMode FromPoint
constexpr int32 VelocityInCone = 2;       // PlumeVelocityMode InCone
// PlumeScaleSpriteSizeMode Uniform이다(기본 Uniform Curve는 PU8 전 컴파일되지 않는다).
constexpr int32 ScaleSizeUniform = 0;
constexpr StringView NormalizedAgeName = "Particles.NormalizedAge";

constexpr usize ColorChannels = 4;
constexpr usize Vec3Channels = 3;

// 렌더러 머티리얼 번호와 경로다(10.20절 장면 기본 반투명, 10.22절 둥근 반투명·가산, 10.22.4절
// 불꽃 flipbook 가산).
constexpr uint32 SpritesMaterialScene = 0;
constexpr uint32 SpritesMaterialSoft = 1;
constexpr uint32 SpritesMaterialAdditive = 2;
constexpr uint32 SpritesMaterialFlame = 3;
constexpr usize SpritesMaterialCount = 4;
constexpr StringView SpritesMaterialPaths[SpritesMaterialCount] = {
    "/Game/Materials/M_ParticleTranslucent", "/Game/Materials/M_ParticleSoft",
    "/Game/Materials/M_ParticleSoftAdditive", "/Game/Materials/M_ParticleFlameAdditive"};

// 이미터 하나의 모양이다(10.20.3절 표).
struct SpritesEmitter {
    StringView name;
    // 초당 생성 수(0이면 burst)와 burst 수다.
    float spawnRate = 0.0f;
    int32 burstCount = 0;
    float lifetime = 2.0f;
    float color[ColorChannels] = {1.0f, 1.0f, 1.0f, 1.0f};
    // 균일 크기(cm)다. sizeMax가 0보다 크면 [size, sizeMax] 무작위다.
    float size = 20.0f;
    float sizeMax = 0.0f;
    // 상자 위치 크기(cm)다(0이면 ShapeLocation 없음).
    float box[Vec3Channels] = {0.0f, 0.0f, 0.0f};
    // 더할 속도(cm/s)다(모두 0이면 AddVelocity 없음).
    float velocity[Vec3Channels] = {0.0f, 0.0f, 0.0f};
    // 깊이 정렬 장면: 생성마다 앞·뒤 묶음을 고르고 색과 위치 오프셋을 정한다.
    bool twoClusters = false;
    PlumeSortMode sortMode = PlumeSortMode::None;
    int32 sortOrderHint = 0;

    // 아래는 불 장면(10.22절)만 쓰는 값이다. 기본값이면 그 모듈을 두지 않는다(10.20절 그래프
    // 그대로).
    //
    // 0보다 크면 수명이 [lifetime, lifetimeMax] 무작위다.
    float lifetimeMax = 0.0f;
    // 생성 위치 오프셋(cm — Shape Location Offset)이다.
    float offset[Vec3Channels] = {0.0f, 0.0f, 0.0f};
    // 0보다 크면 Add Velocity를 원뿔(축 +Z, 이 각도 — 도)로 두고 속력은 speed다.
    float coneAngle = 0.0f;
    float speed = 0.0f;
    // coneAngle이 0이고 speed가 0이 아니면 Add Velocity를 From Point(점 = 이미터 원점 +
    // pointOffset, 속력 speed — 음수면 그 점으로 모인다)로 둔다.
    float pointOffset[Vec3Channels] = {0.0f, 0.0f, 0.0f};
    // 0보다 크면 생성 위치가 상자 대신 원기둥(반지름 cylinderRadius, 높이 cylinderHeight)이다.
    float cylinderRadius = 0.0f;
    float cylinderHeight = 0.0f;
    // Gravity Force(cm/s²)·Drag 값이다(모두 0이면 그 모듈 없음).
    float gravity[Vec3Channels] = {0.0f, 0.0f, 0.0f};
    float drag = 0.0f;
    // 회전을 무작위로 시작하고 초당 rotationRate도 돈다(0이면 Sprite Rotation Rate 없음).
    bool randomRotation = false;
    float rotationRate = 0.0f;
    // 수명 끝에 알파를 0으로 줄이고 RGB 배율을 colorEnd로 바꾼다(Scale Color — fade 거짓이면 없음).
    bool fade = false;
    float colorEnd[Vec3Channels] = {1.0f, 1.0f, 1.0f};
    // 0보다 크면 수명 끝의 크기 배율이다(Scale Sprite Size Uniform).
    float sizeEnd = 0.0f;
    // 0보다 크면 SubUV 칸 수(가로, 세로)다: 렌더러 subImageSize와 SubUV Animation(Linear·Manual —
    // 수명 동안 한 번 재생, 10.22.4절)을 둔다.
    float subImages[2] = {0.0f, 0.0f};
    // 렌더러 pivot(UV 공간 — 왼쪽 위 (0, 0))이다.
    float pivot[2] = {0.5f, 0.5f};
    // 렌더러 머티리얼 번호다(SpritesContext::materials — 0은 장면 기본 머티리얼).
    uint32 material = 0;
};

// 깊이 정렬 장면의 앞(카메라 쪽 −X)·뒤 묶음이다(불투명도 0.5).
constexpr float DepthFrontColor[ColorChannels] = {1.0f, 0.0f, 0.0f, 0.5f};
constexpr float DepthBackColor[ColorChannels] = {0.0f, 0.0f, 1.0f, 0.5f};
constexpr float DepthFrontOffset[Vec3Channels] = {-60.0f, 0.0f, 0.0f};
constexpr float DepthBackOffset[Vec3Channels] = {60.0f, 0.0f, 0.0f};
constexpr StringView DepthFrontColorName = "Transient.PlumeFrontColor";
constexpr StringView DepthBackColorName = "Transient.PlumeBackColor";
constexpr StringView DepthFrontOffsetName = "Transient.PlumeFrontOffset";
constexpr StringView DepthBackOffsetName = "Transient.PlumeBackOffset";

constexpr SpritesEmitter BasicEmitters[] = {
    {.name = "Fountain",
     .spawnRate = 40.0f,
     .lifetime = 2.0f,
     .color = {1.0f, 0.6f, 0.1f, 1.0f},
     .size = 20.0f,
     .velocity = {0.0f, 0.0f, 60.0f}},
};

constexpr SpritesEmitter DepthEmitters[] = {
    {.name = "Clusters",
     .spawnRate = 60.0f,
     .lifetime = 4.0f,
     .size = 40.0f,
     .box = {40.0f, 120.0f, 120.0f},
     .twoClusters = true,
     .sortMode = PlumeSortMode::ViewDepth},
};

constexpr SpritesEmitter OrderEmitters[] = {
    {.name = "Red",
     .spawnRate = 30.0f,
     .lifetime = 4.0f,
     .color = {1.0f, 0.0f, 0.0f, 0.5f},
     .size = 60.0f,
     .box = {80.0f, 80.0f, 80.0f},
     .sortOrderHint = 0},
    {.name = "Blue",
     .spawnRate = 30.0f,
     .lifetime = 4.0f,
     .color = {0.0f, 0.0f, 1.0f, 0.5f},
     .size = 60.0f,
     .box = {80.0f, 80.0f, 80.0f},
     .sortOrderHint = 1},
};

constexpr SpritesEmitter ManyEmitters[] = {
    {.name = "Cloud",
     .burstCount = 10000,
     .lifetime = 1000.0f,
     // 어두운 초록: 밝은 색은 노출 EV100 0에서 벽처럼 흰색 가까이 눌려 구별되지 않는다(PUD550).
     .color = {0.0f, 0.35f, 0.0f, 0.8f},
     .size = 4.0f,
     .sizeMax = 12.0f,
     .box = {300.0f, 300.0f, 300.0f},
     .sortMode = PlumeSortMode::ViewDistance},
};

constexpr Span<const SpritesEmitter> SpritesEmitterSets[] = {
    Span<const SpritesEmitter>(BasicEmitters), Span<const SpritesEmitter>(DepthEmitters),
    Span<const SpritesEmitter>(OrderEmitters), Span<const SpritesEmitter>(ManyEmitters)};

static_assert(PlumeSpritesSystemCount ==
              sizeof(SpritesEmitterSets) / sizeof(SpritesEmitterSets[0]));
// 이미터마다 Sprite 렌더러 하나다(준비 gate의 묶음 수 — PlumeSpritesScene.h).
static_assert(PlumeSpritesSystems[PlumeSpritesBasic].spriteRenderers ==
              sizeof(BasicEmitters) / sizeof(BasicEmitters[0]));
static_assert(PlumeSpritesSystems[PlumeSpritesDepthSort].spriteRenderers ==
              sizeof(DepthEmitters) / sizeof(DepthEmitters[0]));
static_assert(PlumeSpritesSystems[PlumeSpritesOrderHint].spriteRenderers ==
              sizeof(OrderEmitters) / sizeof(OrderEmitters[0]));
static_assert(PlumeSpritesSystems[PlumeSpritesMany].spriteRenderers ==
              sizeof(ManyEmitters) / sizeof(ManyEmitters[0]));

// 불 장면(10.22절 표)의 이미터 셋이다. 연기를 먼저 그리고(sortOrderHint 0) 가산 불꽃·불티를 위에
// 그린다.
constexpr SpritesEmitter CampfireEmitters[] = {
    {.name = "Smoke",
     .spawnRate = 10.0f,
     .lifetime = 3.0f,
     .color = {0.07f, 0.065f, 0.06f, 0.25f},
     .size = 40.0f,
     .sizeMax = 60.0f,
     .box = {40.0f, 40.0f, 10.0f},
     .sortMode = PlumeSortMode::ViewDepth,
     .sortOrderHint = 0,
     .lifetimeMax = 4.5f,
     .offset = {0.0f, 0.0f, 110.0f},
     .coneAngle = 20.0f,
     .speed = 70.0f,
     .gravity = {0.0f, 0.0f, 15.0f},
     .drag = 0.4f,
     .randomRotation = true,
     .rotationRate = 25.0f,
     .fade = true,
     .sizeEnd = 4.5f,
     .material = SpritesMaterialSoft},
    {.name = "Flames",
     .spawnRate = 40.0f,
     .lifetime = 0.7f,
     .color = {1.0f, 0.42f, 0.1f, 0.32f},
     .size = 70.0f,
     .sizeMax = 110.0f,
     .sortOrderHint = 1,
     .lifetimeMax = 1.1f,
     .speed = -70.0f,
     .pointOffset = {0.0f, 0.0f, 140.0f},
     .cylinderRadius = 22.0f,
     .cylinderHeight = 4.0f,
     .gravity = {0.0f, 0.0f, 40.0f},
     .drag = 0.8f,
     .fade = true,
     .colorEnd = {0.9f, 0.15f, 0.02f},
     .sizeEnd = 0.6f,
     .subImages = {8.0f, 8.0f},
     .pivot = {0.5f, 0.96f},
     .material = SpritesMaterialFlame},
    {.name = "Embers",
     .spawnRate = 35.0f,
     .lifetime = 1.0f,
     .color = {1.0f, 0.7f, 0.3f, 1.0f},
     .size = 3.0f,
     .sizeMax = 6.0f,
     .box = {40.0f, 40.0f, 10.0f},
     .sortOrderHint = 1,
     .lifetimeMax = 2.0f,
     .coneAngle = 35.0f,
     .speed = 380.0f,
     .gravity = {0.0f, 0.0f, -250.0f},
     .drag = 0.8f,
     .fade = true,
     .colorEnd = {1.0f, 0.3f, 0.05f},
     .material = SpritesMaterialAdditive},
};
static_assert(PlumeFireSystem.spriteRenderers ==
              sizeof(CampfireEmitters) / sizeof(CampfireEmitters[0]));
// 불 장면 시스템의 그래프 번호다(10.20절 시스템 1–4 다음).
constexpr uint64 CampfireSystemNumber = PlumeSpritesSystemCount + 1;

// 실패를 Error로 남기고 그 오류를 돌려준다.
Result<void> SpritesFail(StringView what, StringView subject, ErrorCode error) noexcept {
    Log::Error(LogPlumeSprites, "Plume sprites: {What} ({Subject}): {Error}", what, subject,
               ErrorCodeName(error));
    return Result<void>::Failure(error);
}

template <class T>
Result<void> SpritesFailOf(const Result<T>& failed, StringView what, StringView subject) noexcept {
    return SpritesFail(what, subject, failed.Error());
}

// 저장 문맥이다(모두 빌림).
struct SpritesContext {
    Allocator& allocator;
    EditorPackageSet& packages;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    // 렌더러 머티리얼이다(SpritesEmitter::material 번호 — 장면이 쓰는 것만 연다).
    ObjectHandle materials[SpritesMaterialCount] = {};
};

// 패키지의 대표 에셋이다.
Result<ObjectHandle> SpritesRepresentative(SpritesContext& context, ObjectHandle package) noexcept {
    return context.registry.FindChild(context.access, package, StringView());
}

// 엔진 모듈 entry를 부르는 호출 노드를 만든다. 핀은 엔진 모듈 패키지의 노출 버전 그래프에서 얻는다.
Result<Guid> SpritesCallModule(SpritesContext& context, PlumeGraphBuilder& graph, StringView name,
                               const PlumeEngineScriptEntry& entry) noexcept {
    AssetDiagnostic failure;
    auto package = context.packages.Open(entry.id, nullptr, &failure);
    if (!package) {
        (void)SpritesFailOf(package, "the engine module package did not open", entry.packagePath);
        return Result<Guid>::Failure(package.Error());
    }

    auto script = SpritesRepresentative(context, package.Value());
    if (!script) {
        return Result<Guid>::Failure(script.Error());
    }

    auto borrowed = context.registry.Resolve<PlumeScript>(context.access, script.Value());
    if (!borrowed) {
        return Result<Guid>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<Guid>::Failure(value.Error());
    }

    for (const ObjectHandle versionHandle : value.Value()->versions.View()) {
        auto version = context.registry.Resolve<PlumeScriptVersion>(context.access, versionHandle);
        if (!version) {
            return Result<Guid>::Failure(version.Error());
        }

        auto versionValue = version.Value().Get();
        if (!versionValue) {
            return Result<Guid>::Failure(versionValue.Error());
        }

        if (versionValue.Value()->version.id == entry.versionId) {
            return graph.CallModuleFor(name, entry.id, entry.versionId,
                                       versionValue.Value()->graph);
        }
    }

    Log::Error(LogPlumeSprites, "Plume sprites: {Module} has no version the scene calls",
               entry.packagePath);
    return Result<Guid>::Failure(ErrorCode::NotFound);
}

// 정수 static 핀 값이다.
Result<void> SpritesStatic(PlumeGraphBuilder& graph, Guid call, StringView pin,
                           int32 value) noexcept {
    const int32 values[] = {value};
    return graph.SetInts(call, pin, Span<const int32>(values));
}

// `<call>.<input>` 이름이다.
struct SpritesInputName {
    char text[96] = {};
    usize length = 0;

    SpritesInputName(StringView call, StringView input) noexcept {
        Append(call);
        Append(".");
        Append(input);
    }

    void Append(StringView part) noexcept {
        for (usize index = 0; index < part.ByteCount() && length + 1 < sizeof(text); ++index) {
            text[length++] = part.Data()[index];
        }
    }

    // 잘리지 않았는지다(잘리면 이름이 틀리므로 실패로 다룬다).
    bool Fits(StringView call, StringView input) const noexcept {
        return length == call.ByteCount() + 1 + input.ByteCount();
    }

    StringView View() const noexcept {
        return StringView(text, length);
    }
};

// chain에 `<call>.<input>`(type) 값을 쓴다.
Result<void> SpritesWrite(PlumeGraphChain& chain, StringView call, StringView input,
                          StringView type, Span<const float> values) noexcept {
    const SpritesInputName name(call, input);
    if (!name.Fits(call, input)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto written = chain.WriteFloats(name.View(), type, values);
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

Result<void> SpritesWriteInt(PlumeGraphChain& chain, StringView call, StringView input,
                             StringView type, int32 value) noexcept {
    const SpritesInputName name(call, input);
    if (!name.Fits(call, input)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const int32 values[] = {value};
    auto written = chain.WriteInts(name.View(), type, Span<const int32>(values));
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

bool SpritesAnyNonZero(const float (&values)[Vec3Channels]) noexcept {
    return values[0] != 0.0f || values[1] != 0.0f || values[2] != 0.0f;
}

// 고정 id 표의 줄이다(없으면 장면 코드 결함 — NotFound와 Error).
const PlumeEngineScriptEntry* SpritesEntry(AssetId id) noexcept {
    for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
        if (entry.id == id) {
            return &entry;
        }
    }

    return nullptr;
}

// chain 앞에 엔진 모듈 호출을 잇고 그 노드를 돌려준다.
Result<Guid> SpritesThen(SpritesContext& context, PlumeGraphBuilder& graph, PlumeGraphChain& chain,
                         StringView name, AssetId script) noexcept {
    const PlumeEngineScriptEntry* entry = SpritesEntry(script);
    if (entry == nullptr) {
        Log::Error(LogPlumeSprites, "Plume sprites: module {Module} is not an engine script", name);
        return Result<Guid>::Failure(ErrorCode::NotFound);
    }

    auto call = SpritesCallModule(context, graph, name, *entry);
    if (!call) {
        return call;
    }

    if (auto linked = chain.Then(call.Value()); !linked) {
        return Result<Guid>::Failure(linked.Error());
    }

    return call;
}

// 이미터 갱신: Emitter State → Spawn Rate 또는 Spawn Burst Instantaneous.
Result<void> SpritesEmitterUpdate(SpritesContext& context, PlumeGraphBuilder& graph,
                                  const PlumeEmitterGraphNodes& nodes,
                                  const SpritesEmitter& emitter) noexcept {
    PlumeGraphChain chain(graph, nodes.map, "Output");
    auto state =
        SpritesThen(context, graph, chain, CallEmitterState, PlumeEngineScriptEmitterStateId);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    if (emitter.burstCount > 0) {
        // 한 번만 터뜨린다: 수명 주기를 자기(Self)로 두어 반복 설정을 이미터가 정하고(System이면
        // System State의 5초 반복을 따라 다시 터진다), 반복을 한 번(Once)으로, 그 길이를 무한으로
        // 두어 Emitter.LoopedAge가 0을 다시 지나지 않는다(Loop Duration Mode는 Once 가지에서만
        // 읽힌다 — 기본 Infinite 반복은 Loop Duration 5초마다 다시 터진다).
        const struct {
            StringView pin;
            int32 value;
        } loop[] = {{"Life Cycle Mode", LifeCycleSelf},
                    {"Loop Behavior", LoopBehaviorOnce},
                    {"Loop Duration Mode", LoopDurationInfinite}};
        for (const auto& value : loop) {
            if (auto set = SpritesStatic(graph, state.Value(), value.pin, value.value); !set) {
                return set;
            }
        }

        if (auto written =
                SpritesWriteInt(chain, CallSpawnBurst, "Spawn Count", "int", emitter.burstCount);
            !written) {
            return written;
        }

        auto burst = SpritesThen(context, graph, chain, CallSpawnBurst,
                                 PlumeEngineScriptSpawnBurst_InstantaneousId);
        if (!burst) {
            return Result<void>::Failure(burst.Error());
        }
    } else {
        const float rate[] = {emitter.spawnRate};
        if (auto written =
                SpritesWrite(chain, CallSpawnRate, "SpawnRate", "float", Span<const float>(rate));
            !written) {
            return written;
        }

        auto spawn =
            SpritesThen(context, graph, chain, CallSpawnRate, PlumeEngineScriptSpawnRateId);
        if (!spawn) {
            return Result<void>::Failure(spawn.Error());
        }
    }

    return chain.End(nodes.emitterUpdate);
}

// 깊이 정렬 장면: 생성마다 Round(Random Float)로 앞·뒤 묶음을 골라 색(Initialize Particle
// 입력)과 위치 오프셋(Shape Location 입력)을 Lerp로 정한다(결정적 이미터라 난수는 시드로 정해진다).
Result<void> SpritesTwoClusters(PlumeGraphBuilder& graph, PlumeGraphChain& chain) noexcept {
    if (auto written =
            chain.WriteFloats(DepthFrontColorName, "color", Span<const float>(DepthFrontColor));
        !written) {
        return Result<void>::Failure(written.Error());
    }

    if (auto written =
            chain.WriteFloats(DepthBackColorName, "color", Span<const float>(DepthBackColor));
        !written) {
        return Result<void>::Failure(written.Error());
    }

    if (auto written =
            chain.WriteFloats(DepthFrontOffsetName, "vec3", Span<const float>(DepthFrontOffset));
        !written) {
        return Result<void>::Failure(written.Error());
    }

    if (auto written =
            chain.WriteFloats(DepthBackOffsetName, "vec3", Span<const float>(DepthBackOffset));
        !written) {
        return Result<void>::Failure(written.Error());
    }

    const PlumeGraphPinSpec reads[] = {{DepthFrontColorName, "color"},
                                       {DepthBackColorName, "color"},
                                       {DepthFrontOffsetName, "vec3"},
                                       {DepthBackOffsetName, "vec3"}};
    auto get = graph.MapGet(Span<const PlumeGraphPinSpec>(reads));
    // Max는 잇지 않는 숫자 핀이라 타입(float)과 값(1)을 둔다(타입을 정한 핀은 표의 기본값을 쓰지
    // 않는다 — PlumeGraphBuilder::Op).
    const PlumeGraphPinSpec randomTypes[] = {{"Max", "float"}};
    auto random = graph.Op("Numeric::Rand Float", Span<const PlumeGraphPinSpec>(randomTypes));
    auto pick = graph.Op("Numeric::Round");
    auto color = graph.Op("Numeric::Lerp");
    auto offset = graph.Op("Numeric::Lerp");
    if (!get || !random || !pick || !color || !offset) {
        return Result<void>::Failure(!get      ? get.Error()
                                     : !random ? random.Error()
                                     : !pick   ? pick.Error()
                                     : !color  ? color.Error()
                                               : offset.Error());
    }

    const struct {
        Guid from;
        StringView fromPin;
        Guid to;
        StringView toPin;
    } edges[] = {{chain.Front(), chain.FrontPin(), get.Value(), "Source"},
                 {random.Value(), "Result", pick.Value(), "A"},
                 {get.Value(), DepthBackColorName, color.Value(), "A"},
                 {get.Value(), DepthFrontColorName, color.Value(), "B"},
                 {pick.Value(), "Result", color.Value(), "C"},
                 {get.Value(), DepthBackOffsetName, offset.Value(), "A"},
                 {get.Value(), DepthFrontOffsetName, offset.Value(), "B"},
                 {pick.Value(), "Result", offset.Value(), "C"}};
    for (const auto& edge : edges) {
        if (auto linked = graph.Connect(edge.from, edge.fromPin, edge.to, edge.toPin); !linked) {
            return linked;
        }
    }

    const float randomMax[] = {1.0f};
    if (auto set = graph.SetFloats(random.Value(), "Max", Span<const float>(randomMax)); !set) {
        return set;
    }

    const SpritesInputName colorName(CallInitialize, "Color");
    const SpritesInputName offsetName(CallShape, "Offset");
    if (auto stored = chain.Store(color.Value(), "Result", colorName.View(), "color"); !stored) {
        return Result<void>::Failure(stored.Error());
    }

    auto stored = chain.Store(offset.Value(), "Result", offsetName.View(), "vec3");
    return stored ? Result<void>::Success() : Result<void>::Failure(stored.Error());
}

// Add Velocity를 원뿔 모드(축 +Z, emitter.coneAngle도, 속력 emitter.speed)로 잇는다(10.22절).
Result<void> SpritesConeVelocity(SpritesContext& context, PlumeGraphBuilder& graph,
                                 PlumeGraphChain& chain, const SpritesEmitter& emitter) noexcept {
    const float axis[] = {0.0f, 0.0f, 1.0f};
    const float angle[] = {emitter.coneAngle};
    const float speed[] = {emitter.speed};
    const struct {
        StringView input;
        StringView type;
        Span<const float> values;
    } inputs[] = {{"Cone Axis", "vec3", Span<const float>(axis)},
                  {"Cone Angle", "float", Span<const float>(angle)},
                  {"Velocity Speed", "float", Span<const float>(speed)}};
    for (const auto& input : inputs) {
        if (auto written = SpritesWrite(chain, CallVelocity, input.input, input.type, input.values);
            !written) {
            return written;
        }
    }

    auto velocity =
        SpritesThen(context, graph, chain, CallVelocity, PlumeEngineScriptAddVelocityId);
    if (!velocity) {
        return Result<void>::Failure(velocity.Error());
    }

    return SpritesStatic(graph, velocity.Value(), "Velocity Mode", VelocityInCone);
}

// Add Velocity를 From Point 모드(점 = 이미터 원점 + emitter.pointOffset, 속력 emitter.speed)로
// 잇는다(10.22절 PUD554 — 음의 속력이면 그 점으로 모인다).
Result<void> SpritesPointVelocity(SpritesContext& context, PlumeGraphBuilder& graph,
                                  PlumeGraphChain& chain, const SpritesEmitter& emitter) noexcept {
    const float speed[] = {emitter.speed};
    if (auto written = SpritesWrite(chain, CallVelocity, "Origin Offset", "vec3",
                                    Span<const float>(emitter.pointOffset));
        !written) {
        return written;
    }

    if (auto written =
            SpritesWrite(chain, CallVelocity, "Velocity Speed", "float", Span<const float>(speed));
        !written) {
        return written;
    }

    auto velocity =
        SpritesThen(context, graph, chain, CallVelocity, PlumeEngineScriptAddVelocityId);
    if (!velocity) {
        return Result<void>::Failure(velocity.Error());
    }

    return SpritesStatic(graph, velocity.Value(), "Velocity Mode", VelocityFromPoint);
}

// `<call>.<input>`(type)에 수명 비율 값 Lerp(start, end, Particles.NormalizedAge)를 쓴다(커브 대신
// — 10.22절 PUD552). start·end는 type의 성분 수다.
Result<void> SpritesOverLife(PlumeGraphBuilder& graph, PlumeGraphChain& chain, StringView call,
                             StringView input, StringView type, Span<const float> start,
                             Span<const float> end) noexcept {
    const PlumeGraphPinSpec reads[] = {{NormalizedAgeName, "float"}};
    auto get = graph.MapGet(Span<const PlumeGraphPinSpec>(reads));
    // A·B는 잇지 않는 숫자 핀이라 타입과 값을 둔다(PlumeGraphBuilder::Op).
    const PlumeGraphPinSpec types[] = {{"A", type}, {"B", type}};
    auto lerp = graph.Op("Numeric::Lerp", Span<const PlumeGraphPinSpec>(types));
    if (!get || !lerp) {
        return Result<void>::Failure(!get ? get.Error() : lerp.Error());
    }

    if (auto linked = graph.Connect(chain.Front(), chain.FrontPin(), get.Value(), "Source");
        !linked) {
        return linked;
    }

    if (auto linked = graph.Connect(get.Value(), NormalizedAgeName, lerp.Value(), "C"); !linked) {
        return linked;
    }

    if (auto set = graph.SetFloats(lerp.Value(), "A", start); !set) {
        return set;
    }

    if (auto set = graph.SetFloats(lerp.Value(), "B", end); !set) {
        return set;
    }

    const SpritesInputName name(call, input);
    if (!name.Fits(call, input)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto stored = chain.Store(lerp.Value(), "Result", name.View(), type);
    return stored ? Result<void>::Success() : Result<void>::Failure(stored.Error());
}

// 입자 생성: (두 묶음 고르기) → Initialize Particle → (Shape Location) → (Add Velocity).
Result<void> SpritesParticleSpawn(SpritesContext& context, PlumeGraphBuilder& graph,
                                  const PlumeEmitterGraphNodes& nodes,
                                  const SpritesEmitter& emitter) noexcept {
    PlumeGraphChain chain(graph, nodes.map, "Output");
    if (emitter.twoClusters) {
        if (auto picked = SpritesTwoClusters(graph, chain); !picked) {
            return picked;
        }
    } else if (auto written = SpritesWrite(chain, CallInitialize, "Color", "color",
                                           Span<const float>(emitter.color));
               !written) {
        return written;
    }

    const bool randomLifetime = emitter.lifetimeMax > 0.0f;
    const float lifetime[] = {emitter.lifetime};
    const float lifetimeMax[] = {emitter.lifetimeMax};
    if (auto written =
            SpritesWrite(chain, CallInitialize,
                         randomLifetime ? StringView("Lifetime Min") : StringView("Lifetime"),
                         "float", Span<const float>(lifetime));
        !written) {
        return written;
    }

    if (randomLifetime) {
        if (auto written = SpritesWrite(chain, CallInitialize, "Lifetime Max", "float",
                                        Span<const float>(lifetimeMax));
            !written) {
            return written;
        }
    }

    const bool randomSize = emitter.sizeMax > 0.0f;
    const float size[] = {emitter.size};
    const float sizeMax[] = {emitter.sizeMax};
    if (auto written = SpritesWrite(chain, CallInitialize,
                                    randomSize ? StringView("Uniform Sprite Size Min")
                                               : StringView("Uniform Sprite Size"),
                                    "float", Span<const float>(size));
        !written) {
        return written;
    }

    if (randomSize) {
        if (auto written = SpritesWrite(chain, CallInitialize, "Uniform Sprite Size Max", "float",
                                        Span<const float>(sizeMax));
            !written) {
            return written;
        }
    }

    auto initialize =
        SpritesThen(context, graph, chain, CallInitialize, PlumeEngineScriptInitializeParticleId);
    if (!initialize) {
        return Result<void>::Failure(initialize.Error());
    }

    // Lifetime Mode(DirectSet)·Color Mode(DirectSet)는 callee 기본값이라 무작위일 때만 둔다.
    if (auto set = SpritesStatic(graph, initialize.Value(), "Sprite Size Mode",
                                 randomSize ? SizeRandomUniform : SizeUniform);
        !set) {
        return set;
    }

    if (randomLifetime) {
        if (auto set = SpritesStatic(graph, initialize.Value(), "Lifetime Mode", LifetimeRandom);
            !set) {
            return set;
        }
    }

    // 무작위 회전은 Sprite Rotation Angle Min·Max 기본값(0–360도)을 쓴다.
    if (emitter.randomRotation) {
        if (auto set = SpritesStatic(graph, initialize.Value(), "Sprite Rotation Mode",
                                     SpriteRotationRandom);
            !set) {
            return set;
        }
    }

    const bool cylinder = emitter.cylinderRadius > 0.0f;
    if (cylinder || SpritesAnyNonZero(emitter.box)) {
        if (cylinder) {
            const float radius[] = {emitter.cylinderRadius};
            const float height[] = {emitter.cylinderHeight};
            if (auto written = SpritesWrite(chain, CallShape, "Cylinder Radius", "float",
                                            Span<const float>(radius));
                !written) {
                return written;
            }

            if (auto written = SpritesWrite(chain, CallShape, "Cylinder Height", "float",
                                            Span<const float>(height));
                !written) {
                return written;
            }
        } else if (auto written = SpritesWrite(chain, CallShape, "Box Size", "vec3",
                                               Span<const float>(emitter.box));
                   !written) {
            return written;
        }

        // 위치 오프셋이다(Offset Mode Default 가지만 읽는다 — 아래 static).
        const bool offset = SpritesAnyNonZero(emitter.offset);
        if (offset) {
            if (auto written = SpritesWrite(chain, CallShape, "Offset", "vec3",
                                            Span<const float>(emitter.offset));
                !written) {
                return written;
            }
        }

        auto shape =
            SpritesThen(context, graph, chain, CallShape, PlumeEngineScriptShapeLocationId);
        if (!shape) {
            return Result<void>::Failure(shape.Error());
        }

        if (auto set = SpritesStatic(graph, shape.Value(), "Shape Primitive",
                                     cylinder ? ShapeCylinder : ShapeBoxPlane);
            !set) {
            return set;
        }

        if (emitter.twoClusters || offset) {
            if (auto set = SpritesStatic(graph, shape.Value(), "Offset Mode", OffsetModeDefault);
                !set) {
                return set;
            }
        }
    }

    if (emitter.coneAngle > 0.0f) {
        if (auto cone = SpritesConeVelocity(context, graph, chain, emitter); !cone) {
            return cone;
        }
    } else if (emitter.speed != 0.0f) {
        if (auto point = SpritesPointVelocity(context, graph, chain, emitter); !point) {
            return point;
        }
    } else if (SpritesAnyNonZero(emitter.velocity)) {
        if (auto written = SpritesWrite(chain, CallVelocity, "Velocity", "vec3",
                                        Span<const float>(emitter.velocity));
            !written) {
            return written;
        }

        auto velocity =
            SpritesThen(context, graph, chain, CallVelocity, PlumeEngineScriptAddVelocityId);
        if (!velocity) {
            return Result<void>::Failure(velocity.Error());
        }
    }

    return chain.End(nodes.particleSpawn);
}

// 입자 갱신: (Gravity Force → Drag) → Solve Forces and Velocity → (Scale Color → Scale Sprite
// Size → Sprite Rotation Rate) → Particle State(수명이 끝나면 죽임). 괄호 안은 그 값을 정한
// 이미터만 둔다(10.22절).
Result<void> SpritesParticleUpdate(SpritesContext& context, PlumeGraphBuilder& graph,
                                   const PlumeEmitterGraphNodes& nodes,
                                   const SpritesEmitter& emitter) noexcept {
    PlumeGraphChain chain(graph, nodes.map, "Output");
    if (SpritesAnyNonZero(emitter.gravity)) {
        if (auto written = SpritesWrite(chain, CallGravity, "Gravity", "vec3",
                                        Span<const float>(emitter.gravity));
            !written) {
            return written;
        }

        auto gravity =
            SpritesThen(context, graph, chain, CallGravity, PlumeEngineScriptGravityForceId);
        if (!gravity) {
            return Result<void>::Failure(gravity.Error());
        }
    }

    if (emitter.drag > 0.0f) {
        const float drag[] = {emitter.drag};
        if (auto written = SpritesWrite(chain, CallDrag, "Drag", "float", Span<const float>(drag));
            !written) {
            return written;
        }

        auto dragged = SpritesThen(context, graph, chain, CallDrag, PlumeEngineScriptDragId);
        if (!dragged) {
            return Result<void>::Failure(dragged.Error());
        }
    }

    auto solve =
        SpritesThen(context, graph, chain, CallSolve, PlumeEngineScriptSolveForcesAndVelocityId);
    if (!solve) {
        return Result<void>::Failure(solve.Error());
    }

    if (emitter.fade) {
        const float one[] = {1.0f};
        const float zero[] = {0.0f};
        const float white[] = {1.0f, 1.0f, 1.0f};
        if (auto alpha = SpritesOverLife(graph, chain, CallScaleColor, "Scale Alpha", "float",
                                         Span<const float>(one), Span<const float>(zero));
            !alpha) {
            return alpha;
        }

        if (auto rgb =
                SpritesOverLife(graph, chain, CallScaleColor, "Scale RGB", "vec3",
                                Span<const float>(white), Span<const float>(emitter.colorEnd));
            !rgb) {
            return rgb;
        }

        // Scale Mode 0(RGB and Alpha Separately)·토글 셋 참은 callee 기본값이다.
        auto scaled =
            SpritesThen(context, graph, chain, CallScaleColor, PlumeEngineScriptScaleColorId);
        if (!scaled) {
            return Result<void>::Failure(scaled.Error());
        }
    }

    if (emitter.sizeEnd > 0.0f) {
        const float one[] = {1.0f};
        const float end[] = {emitter.sizeEnd};
        if (auto factor = SpritesOverLife(graph, chain, CallScaleSize, "Uniform Scale Factor",
                                          "float", Span<const float>(one), Span<const float>(end));
            !factor) {
            return factor;
        }

        auto sized =
            SpritesThen(context, graph, chain, CallScaleSize, PlumeEngineScriptScaleSpriteSizeId);
        if (!sized) {
            return Result<void>::Failure(sized.Error());
        }

        if (auto set =
                SpritesStatic(graph, sized.Value(), "Scale Sprite Size Mode", ScaleSizeUniform);
            !set) {
            return set;
        }
    }

    if (emitter.rotationRate != 0.0f) {
        const float rate[] = {emitter.rotationRate};
        if (auto written = SpritesWrite(chain, CallRotationRate, "Rotation Rate", "float",
                                        Span<const float>(rate));
            !written) {
            return written;
        }

        auto rotated = SpritesThen(context, graph, chain, CallRotationRate,
                                   PlumeEngineScriptSpriteRotationRateId);
        if (!rotated) {
            return Result<void>::Failure(rotated.Error());
        }
    }

    if (emitter.subImages[0] > 0.0f) {
        const float size[] = {emitter.subImages[0], emitter.subImages[1]};
        if (auto written = SpritesWrite(chain, CallSubUv, "Manual SubImage Size", "vec2",
                                        Span<const float>(size));
            !written) {
            return written;
        }

        // 렌더러가 이웃 칸을 섞는다(subImageBlend 참 — 마지막 칸 범위가 그에 맞다).
        if (auto written = SpritesWriteInt(
                chain, CallSubUv, "Is SubUV Blending Enabled On Renderer", "bool", SpritesVmTrue);
            !written) {
            return written;
        }

        // SubUV Animation Mode Linear(0)은 callee 기본값이다(색인 = Particles.NormalizedAge).
        auto animated =
            SpritesThen(context, graph, chain, CallSubUv, PlumeEngineScriptSubUVAnimationId);
        if (!animated) {
            return Result<void>::Failure(animated.Error());
        }

        if (auto set = SpritesStatic(graph, animated.Value(), "Define SubUV Setup Manually",
                                     SubUvSetupManual);
            !set) {
            return set;
        }
    }

    auto state =
        SpritesThen(context, graph, chain, CallParticleState, PlumeEngineScriptParticleStateId);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    return chain.End(nodes.particleUpdate);
}

// 이미터 그래프 문서 하나를 만든다.
Result<void> SpritesEmitterGraph(SpritesContext& context, nodegraph::GraphDocument& document,
                                 uint64 graphNumber, const SpritesEmitter& emitter) noexcept {
    PlumeGraphBuilder graph(context.allocator, document, *context.registry.Names(),
                            context.registry, context.access, SpritesNodeHigh | graphNumber);
    if (auto begun = graph.Begin(Guid{SpritesGraphHigh, graphNumber}); !begun) {
        return begun;
    }

    auto nodes = AddPlumeEmitterStages(graph);
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    if (auto passed =
            PlumeGraphChain(graph, nodes.Value().map, "Output").End(nodes.Value().emitterSpawn);
        !passed) {
        return passed;
    }

    if (auto update = SpritesEmitterUpdate(context, graph, nodes.Value(), emitter); !update) {
        return update;
    }

    if (auto spawn = SpritesParticleSpawn(context, graph, nodes.Value(), emitter); !spawn) {
        return spawn;
    }

    if (auto update = SpritesParticleUpdate(context, graph, nodes.Value(), emitter); !update) {
        return update;
    }

    return graph.Canonicalize();
}

// 이미터 하나(inner 이미터·버전·그래프·sprite 렌더러)를 둔다.
Result<PlumeEmitterObjects> SpritesEmitterObjects(SpritesContext& context, ObjectHandle system,
                                                  uint64 graphNumber,
                                                  const SpritesEmitter& emitter) noexcept {
    const Guid versionId{SpritesVersionHigh, graphNumber};
    auto objects = EnsurePlumeInnerEmitter(context.registry, context.access, system, emitter.name,
                                           SpritesVersionName, versionId);
    if (!objects) {
        return objects;
    }

    nodegraph::GraphDocument document(context.allocator);
    if (auto built = SpritesEmitterGraph(context, document, graphNumber, emitter); !built) {
        return Result<PlumeEmitterObjects>::Failure(built.Error());
    }

    const ObjectHandle version = objects.Value().version;
    auto renderer =
        EnsurePlumeRenderer(context.registry, context.access, version,
                            TypeIdOf<PlumeSpriteRendererProperties>(), SpritesRendererName);
    if (!renderer) {
        return Result<PlumeEmitterObjects>::Failure(renderer.Error());
    }

    auto sprite = context.registry.ResolveForWrite<PlumeSpriteRendererProperties>(context.access,
                                                                                  renderer.Value());
    if (!sprite) {
        return Result<PlumeEmitterObjects>::Failure(sprite.Error());
    }

    auto spriteValue = sprite.Value().Get();
    if (!spriteValue) {
        return Result<PlumeEmitterObjects>::Failure(spriteValue.Error());
    }

    PlumeSpriteRendererProperties& properties = *spriteValue.Value();
    properties.enabled = true;
    properties.facing = PlumeSpriteFacing::FaceCamera;
    properties.sortMode = emitter.sortMode;
    properties.sortOnlyWhenTranslucent = true;
    properties.sortOrderHint = emitter.sortOrderHint;
    properties.pivotInUvSpace = Vec2d(emitter.pivot[0], emitter.pivot[1]);
    if (emitter.subImages[0] > 0.0f) {
        properties.subImageSize = Vec2d(emitter.subImages[0], emitter.subImages[1]);
        properties.subImageBlend = true;
    }
    const ObjectHandle material = emitter.material < SpritesMaterialCount
                                      ? context.materials[emitter.material]
                                      : ObjectHandle{};
    if (material.IsNull()) {
        Log::Error(LogPlumeSprites, "Plume sprites: the emitter {Emitter} has no material",
                   emitter.name);
        return Result<PlumeEmitterObjects>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto set = context.registry.SetReference(context.access, renderer.Value(),
                                                 properties.material, material);
        !set) {
        return Result<PlumeEmitterObjects>::Failure(set.Error());
    }

    const ObjectHandle renderers[] = {renderer.Value()};
    if (auto assigned = AssignPlumeRenderers(context.registry, context.access, version,
                                             Span<const ObjectHandle>(renderers));
        !assigned) {
        return Result<PlumeEmitterObjects>::Failure(assigned.Error());
    }

    auto borrowed = context.registry.ResolveForWrite<PlumeEmitterVersion>(context.access, version);
    if (!borrowed) {
        return Result<PlumeEmitterObjects>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<PlumeEmitterObjects>::Failure(value.Error());
    }

    value.Value()->determinism = true;
    value.Value()->randomSeed = SpritesSeed + static_cast<int32>(graphNumber);
    value.Value()->graph = Move(document);
    return objects;
}

// 시스템 패키지를 열거나(있으면) 만든다.
Result<ObjectHandle> SpritesOpenSystem(SpritesContext& context,
                                       const PlumeSpritesSystem& system) noexcept {
    AssetDiagnostic failure;
    auto opened = context.packages.Open(system.id, nullptr, &failure);
    if (opened) {
        return opened;
    }

    if (opened.Error() != ErrorCode::NotFound || failure.code != AssetDiagnosticCode::None) {
        (void)SpritesFailOf(opened, "the system package did not open", system.path);
        return opened;
    }

    auto path = ParseLogicalPath(context.allocator, system.path);
    if (!path) {
        return Result<ObjectHandle>::Failure(path.Error());
    }

    auto created =
        context.packages.Create(path.Value(), TypeIdOf<PlumeSystem>(), system.id, &failure);
    if (!created) {
        (void)SpritesFailOf(created, "the system package could not be created", system.path);
    }

    return created;
}

// 시스템 하나를 조립하고 저장한다. systemNumber는 그래프·버전·슬롯 id 번호다(1부터 — 장면마다
// 다르다).
Result<void> SpritesSaveSystem(SpritesContext& context, const AssetDatabaseLock& lock,
                               const PlumeSpritesSystem& spec, Span<const SpritesEmitter> emitters,
                               uint64 systemNumber) noexcept {
    auto package = SpritesOpenSystem(context, spec);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto system = SpritesRepresentative(context, package.Value());
    if (!system) {
        return SpritesFailOf(system, "the system asset is missing", spec.path);
    }

    PlumeEmitterSlotSpec slots[PlumeSystemGraphMaxEmitters];
    Guid slotIds[PlumeSystemGraphMaxEmitters];
    if (emitters.Size() > PlumeSystemGraphMaxEmitters) {
        return SpritesFail("the system has too many emitters", spec.path,
                           ErrorCode::CapacityExceeded);
    }

    const uint64 systemBase = systemNumber * SpritesEmitterStride;
    for (usize index = 0; index < emitters.Size(); ++index) {
        const uint64 graphNumber = systemBase + index;
        auto objects = SpritesEmitterObjects(context, system.Value(), graphNumber, emitters[index]);
        if (!objects) {
            return SpritesFailOf(objects, "the emitter could not be assembled",
                                 emitters[index].name);
        }

        slotIds[index] = Guid{SpritesSlotHigh, graphNumber};
        slots[index] =
            PlumeEmitterSlotSpec{slotIds[index], emitters[index].name, objects.Value().emitter,
                                 Guid{SpritesVersionHigh, graphNumber}};
    }

    nodegraph::GraphDocument document(context.allocator);
    {
        const uint64 graphNumber = systemBase + SpritesSystemGraphLow;
        PlumeGraphBuilder graph(context.allocator, document, *context.registry.Names(),
                                context.registry, context.access, SpritesNodeHigh | graphNumber);
        if (auto begun = graph.Begin(Guid{SpritesGraphHigh, graphNumber}); !begun) {
            return SpritesFailOf(begun, "the system graph did not start", spec.path);
        }

        // 시스템 갱신의 System State(UE 기본 시스템 템플릿 — PUD549). 없으면 System 수명 주기
        // 이미터의 나이가 늘 0이라 Spawn Burst가 터지지 않는다.
        const PlumeEngineScriptEntry* stateEntry = SpritesEntry(PlumeEngineScriptSystemStateId);
        if (stateEntry == nullptr) {
            return SpritesFail("the System State module is not an engine script", spec.path,
                               ErrorCode::NotFound);
        }

        auto systemState = SpritesCallModule(context, graph, CallSystemState, *stateEntry);
        if (!systemState) {
            return SpritesFailOf(systemState, "the System State call could not be made", spec.path);
        }

        auto stages = AddPlumeSystemStages(graph, Span<const Guid>(slotIds, emitters.Size()),
                                           systemState.Value());
        if (!stages) {
            return SpritesFailOf(stages, "the system graph could not be built", spec.path);
        }

        if (auto canonical = graph.Canonicalize(); !canonical) {
            return SpritesFailOf(canonical, "the system graph could not be ordered", spec.path);
        }
    }

    if (auto assigned = AssignPlumeEmitterSlots(
            context.registry, context.access, *context.registry.Names(), system.Value(),
            Span<const PlumeEmitterSlotSpec>(slots, emitters.Size()));
        !assigned) {
        return SpritesFailOf(assigned, "the emitter slots could not be set", spec.path);
    }

    {
        auto borrowed =
            context.registry.ResolveForWrite<PlumeSystem>(context.access, system.Value());
        if (!borrowed) {
            return SpritesFailOf(borrowed, "the system asset could not be written", spec.path);
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return SpritesFailOf(value, "the system asset could not be written", spec.path);
        }

        value.Value()->determinism = true;
        value.Value()->randomSeed = SpritesSeed;
        value.Value()->graph = Move(document);
    }

    if (auto dirty = context.packages.MarkDirty(spec.id); !dirty) {
        return SpritesFailOf(dirty, "the system package could not be marked", spec.path);
    }

    AssetDiagnostic failure;
    if (auto saved = context.packages.Save(spec.id, lock, EditorSaveOptions{}, nullptr, &failure);
        !saved) {
        Log::Error(LogPlumeSprites, "Plume sprites: {Path} was not saved: {Code} ({Error})",
                   spec.path, AssetDiagnosticName(failure.code), ErrorCodeName(saved.Error()));
        return saved;
    }

    Log::Info(LogPlumeSprites, "Plume sprites: saved {Path} ({Emitters} emitters)", spec.path,
              emitters.Size());
    return Result<void>::Success();
}

// 장면이 쓰는 머티리얼(needed의 번호)을 열어 context에 둔다.
Result<void> SpritesOpenMaterials(SpritesContext& context, Span<const uint32> needed) noexcept {
    for (const uint32 number : needed) {
        const StringView materialPath = SpritesMaterialPaths[number];
        auto path = ParseLogicalPath(context.allocator, materialPath);
        if (!path) {
            return SpritesFailOf(path, "the material path is not valid", materialPath);
        }

        AssetDiagnostic failure;
        auto materialPackage = context.packages.Open(path.Value(), nullptr, &failure);
        if (!materialPackage) {
            return SpritesFailOf(materialPackage, "the particle material did not open",
                                 materialPath);
        }

        auto material = SpritesRepresentative(context, materialPackage.Value());
        if (!material) {
            return SpritesFailOf(material, "the particle material asset is missing", materialPath);
        }

        context.materials[number] = material.Value();
    }

    return Result<void>::Success();
}

} // namespace

Result<void> SavePlumeSpritesSystems(Allocator& allocator, EditorPackageSet& packages,
                                     const AssetDatabaseLock& lock) noexcept {
    SpritesContext context{allocator, packages, packages.Registry(), packages.Access()};
    if (context.registry.Names() == nullptr) {
        return SpritesFail("the project has no name pool", "", ErrorCode::InvalidArgument);
    }

    const uint32 needed[] = {SpritesMaterialScene};
    if (auto opened = SpritesOpenMaterials(context, Span<const uint32>(needed)); !opened) {
        return opened;
    }

    for (usize index = 0; index < PlumeSpritesSystemCount; ++index) {
        if (auto saved = SpritesSaveSystem(context, lock, PlumeSpritesSystems[index],
                                           SpritesEmitterSets[index], index + 1);
            !saved) {
            return saved;
        }
    }

    return Result<void>::Success();
}

Result<void> SavePlumeFireSystems(Allocator& allocator, EditorPackageSet& packages,
                                  const AssetDatabaseLock& lock) noexcept {
    SpritesContext context{allocator, packages, packages.Registry(), packages.Access()};
    if (context.registry.Names() == nullptr) {
        return SpritesFail("the project has no name pool", "", ErrorCode::InvalidArgument);
    }

    const uint32 needed[] = {SpritesMaterialSoft, SpritesMaterialAdditive, SpritesMaterialFlame};
    if (auto opened = SpritesOpenMaterials(context, Span<const uint32>(needed)); !opened) {
        return opened;
    }

    return SpritesSaveSystem(context, lock, PlumeFireSystem,
                             Span<const SpritesEmitter>(CampfireEmitters), CampfireSystemNumber);
}

} // namespace sandbox
