#include <EnginePlume/PlumeSystemRuntimeData.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/PlumeRegistryMeshBoundsLookup.h>
#include <EnginePlume/PlumeUserPortObject.h>
#include <Object/ObjectRegistry.h>
#include <Object/StructRefArray.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Plume/PlumeCollectionOverrides.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeLightGather.h>
#include <Plume/PlumeLightRendererProperties.h>
#include <Plume/PlumeMakePortRuntime.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeMeshRendererSetup.h>
#include <Plume/PlumeParameterArchive.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeRendererBindingContext.h>
#include <Plume/PlumeRendererBoundsInput.h>
#include <Plume/PlumeRendererBoundsNames.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeRibbonGeneration.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>

#include "EnginePlumeLog.h"
#include "PlumeRendererMaterialCopy.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PlumeSystemRuntimeData)

namespace rocks {

PlumeSystemRuntimeData::PlumeSystemRuntimeData(Allocator& allocator) noexcept
    : name(allocator), emitters(allocator), userParameters(allocator), userNames(allocator),
      userBytes(allocator), boundsCalculators(allocator), boundsNames(allocator),
      spriteRenderers(allocator), ribbonRenderers(allocator), meshRenderers(allocator),
      lightRenderers(allocator), rendererDrawOrder(allocator), portRuntimes(allocator),
      portTable(allocator), userPortRuntimes(allocator), userPorts(allocator),
      collectionOverrides(allocator) {
}

PlumeSystemRuntimeData::~PlumeSystemRuntimeData() = default;

namespace {

using MakeResult = Result<SharedPtr<PlumeSystemRuntimeData>>;

// 렌더러 경고 이름(시스템.이미터)의 구분자다.
constexpr StringView RuntimeLabelSeparator = ".";
// Ribbon UV 채널 번호다(경고 문구의 UV0·UV1).
constexpr uint32 FirstUvChannel = 0;
constexpr uint32 SecondUvChannel = 1;

// 자산 경계(Optional<Box<double>>)를 설정 경계로 바꾼다(값이 없으면 무효 경계). 값이 있으면
// IsWellFormed여야 한다 — 아니면 InvalidArgument(로그는 부르는 쪽이 낸다).
Result<PlumeBounds> RuntimeBounds(const Optional<Box<double>>& stored) noexcept {
    if (!stored.HasValue()) {
        return Result<PlumeBounds>::Success(PlumeBounds{});
    }

    const PlumeBounds bounds = PlumeBounds::FromMinMax(stored.Value().min, stored.Value().max);
    if (!bounds.IsWellFormed()) {
        return Result<PlumeBounds>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<PlumeBounds>::Success(bounds);
}

// 시스템 실행 필드(고정 tick·warmup)를 검사한다(8.20.2·8.20.3절 — 묶음이 같은 조건으로 거부하는
// 값을 자산 오류로 먼저 알린다).
Result<void> CheckSystemTiming(const PlumeSystem& system, StringView systemName) noexcept {
    if (system.fixedTick.HasValue() && !math::IsFinite(system.fixedTick.Value())) {
        Log::Error(LogEnginePlume, "Plume system {System} fixed tick is not finite", systemName);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (system.warmup.tickCount < 0 || !math::IsFinite(system.warmup.tickDelta)) {
        Log::Error(
            LogEnginePlume,
            "Plume system {System} warmup has tick count {Count} and tick delta {Delta}; the "
            "count must not be negative and the delta must be finite",
            systemName, system.warmup.tickCount, system.warmup.tickDelta);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// 이미터 판 하나를 이미터 설정으로 옮긴다(8.22.4절 — 같은 이름 칸, estimate는 World 기록).
Result<PlumeEmitterSimSettings> RuntimeEmitter(const PlumeEmitterVersion& version,
                                               StringView systemName, usize slot) noexcept {
    PlumeEmitterSimSettings emitter;
    emitter.simTarget = version.simTarget;
    emitter.localSpace = version.localSpace;
    emitter.determinism = version.determinism;
    emitter.randomSeed = version.randomSeed;
    emitter.interpolatedSpawn = version.interpolatedSpawn;
    emitter.allocation = version.allocation;
    emitter.preAllocationCount = version.preAllocationCount;
    emitter.boundsMode = version.boundsMode;
    auto bounds = RuntimeBounds(version.fixedBounds);
    if (!bounds) {
        Log::Error(
            LogEnginePlume,
            "Plume system {System} emitter slot {Slot} fixed bounds are not finite or min > max",
            systemName, slot);
        return Result<PlumeEmitterSimSettings>::Failure(bounds.Error());
    }

    emitter.fixedBounds = bounds.Value();
    return Result<PlumeEmitterSimSettings>::Success(emitter);
}

// User 매개변수를 검사하고 매개변수마다 이름·타입·값 byte 사본을 out에 둔다(8.22.11절). Object
// 타입은 값 byte 없이 userParameterObjects의 같은 차례 handle을 기본 객체로 두고, DataPort는 선언만
// 둔다(PU7d3a — 10.17.4절). 검사는 빈 저장소에 LoadPlumeParameters를 해 보아 한다(실행 저장소와
// 같은 오류 코드).
Result<void> RuntimeUsers(const PlumeSystem& system, NamePool& names, StringView systemName,
                          PlumeSystemRuntimeData& out) noexcept {
    const Span<const ObjectHandle> objects = system.userParameterObjects.View();
    {
        PlumeParameterStore check;
        if (auto loaded = LoadPlumeParameters(system.userParameters.View(), objects, names, check);
            !loaded) {
            Log::Error(LogEnginePlume,
                       "Plume system {System} user parameters are not usable ({Error})", systemName,
                       ErrorCodeName(loaded.Error()));
            return loaded;
        }
    }

    const usize count = system.userParameters.Size();
    Array<usize> offsets(out.userBytes.GetAllocator());
    if (auto reserved = out.userNames.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = out.userParameters.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = offsets.TryReserve(count); !reserved) {
        return reserved;
    }

    usize nextObject = 0;
    for (const PlumeStoredParameter& stored : system.userParameters) {
        // LoadPlumeParameters가 이름·타입을 이미 읽었으므로 실패는 없다.
        auto name = names.Acquire(stored.name);
        auto typeName = names.Acquire(stored.type);
        if (!name || !typeName) {
            return Result<void>::Failure(!name ? name.Error() : typeName.Error());
        }

        const PlumeTypeId type = PlumeTypeRegistry::Find(typeName.Value().View()).Value();
        const PlumeTypeClass typeClass = PlumeTypeRegistry::Layout(type)->typeClass;
        PlumeSimUserParameter parameter;
        parameter.type = type;
        if (typeClass == PlumeTypeClass::Object) {
            parameter.object = objects[nextObject++];
        } else if (typeClass == PlumeTypeClass::DataPort) {
            // 기본 객체는 User 포트 실행 객체가 된다(RuntimePorts — 9.10.7절).
            ++nextObject;
        }

        auto added = out.userNames.TryEmplaceBack(out.userBytes.GetAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto assigned = added.Value()->TryAssign(name.Value().View()); !assigned) {
            return assigned;
        }

        // 객체·포트 매개변수의 저장 값 byte는 비어 있다(LoadPlumeParameters가 확인).
        (void)offsets.TryPushBack(out.userBytes.Size());
        if (auto appended = out.userBytes.TryAppend(stored.value.View()); !appended) {
            return appended;
        }

        (void)out.userParameters.TryPushBack(parameter);
    }

    // 원본 배열이 다 찬 뒤에 가리킨다(늘어나며 옮겨지지 않게).
    for (usize index = 0; index < out.userParameters.Size(); ++index) {
        const usize begin = offsets[index];
        const usize end = index + 1 < offsets.Size() ? offsets[index + 1] : out.userBytes.Size();
        out.userParameters[index].name = out.userNames[index].View();
        out.userParameters[index].value =
            Span<const uint8>(out.userBytes.Data() + begin, end - begin);
    }

    return Result<void>::Success();
}

// emitterRenderers가 slot과 맞는지 본다(10.12.5절). 비어 있으면 모든 판에 렌더러가 없어야 하고,
// 아니면 수가 slot 수이고 null이 없어야 한다.
Result<void> CheckSlotRenderers(const PlumeSystemRuntimeInput& input) noexcept {
    const usize slots = input.emitterVersions.Size();
    if (input.emitterRenderers.IsEmpty()) {
        for (usize slot = 0; slot < slots; ++slot) {
            const PlumeEmitterVersion* version = input.emitterVersions[slot];
            if (version != nullptr && !version->renderers.IsEmpty()) {
                Log::Error(LogEnginePlume,
                           "Plume system {System} emitter slot {Slot} has renderers but the "
                           "runtime input resolved none",
                           input.name, slot);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        return Result<void>::Success();
    }

    if (input.emitterRenderers.Size() != slots) {
        Log::Error(LogEnginePlume,
                   "Plume system {System} has {Slots} emitter slots and {Lists} renderer lists",
                   input.name, slots, input.emitterRenderers.Size());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize slot = 0; slot < slots; ++slot) {
        for (const PlumeRendererProperties* renderer : input.emitterRenderers[slot].renderers) {
            if (renderer == nullptr) {
                Log::Error(LogEnginePlume,
                           "Plume system {System} emitter slot {Slot} has a null resolved renderer",
                           input.name, slot);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

// SubUV 축 하나의 프레임 수다(10.13.1절 규칙 — 비유한·int32 밖이면 거짓, 1보다 작으면 1).
bool RuntimeSubImagesOf(double value, int32& frames) noexcept {
    if (!math::IsFinite(value) || !math::TryTruncToInt32(value, frames)) {
        return false;
    }

    frames = math::Max(frames, 1);
    return true;
}

// Sprite 그리기 설정을 복사한다(10.18.5절 — 저장 값 그대로, SubUV 수와 프레임당 cutout 정점 수는
// 정해 둠). 오류(Error 로그 하나와 함께 — PUD434): SubUV 수 비유한·int32 밖 InvalidArgument, cutout
// 정점 수가 프레임마다 0·4·8로 나뉘지 않음 CorruptData, OutOfMemory.
Result<void> RuntimeSpriteDraw(const PlumeSpriteRendererProperties& sprite, StringView label,
                               PlumeSpriteDrawSettings& out) noexcept {
    out.sourceMode = sprite.sourceMode;
    out.alignment = sprite.alignment;
    out.facing = sprite.facing;
    out.pivotInUvSpace = sprite.pivotInUvSpace;
    out.macroUvRadius = sprite.macroUvRadius;
    out.removeHmdRollInVr = sprite.removeHmdRollInVr;
    out.castShadows = sprite.castShadows;
#if ROCKS_WITH_EDITOR_DATA
    out.includeInHitProxy = sprite.includeInHitProxy;
#endif
    out.pixelCoverageMode = sprite.pixelCoverageMode;
    out.pixelCoverageBlend = sprite.pixelCoverageBlend;
    out.minFacingCameraBlendDistance = sprite.minFacingCameraBlendDistance;
    out.maxFacingCameraBlendDistance = sprite.maxFacingCameraBlendDistance;
    out.sortMode = sprite.sortMode;
    out.sortOnlyWhenTranslucent = sprite.sortOnlyWhenTranslucent;
    out.sortPrecision = sprite.sortPrecision;
    out.subImageBlend = sprite.subImageBlend;
    out.enableCameraDistanceCulling = sprite.enableCameraDistanceCulling;
    out.minCameraDistance = sprite.minCameraDistance;
    out.maxCameraDistance = sprite.maxCameraDistance;
    out.rendererVisibility = sprite.rendererVisibility;
    out.motionVectorSetting = sprite.motionVectorSetting;
    if (!RuntimeSubImagesOf(sprite.subImageSize.x, out.subImagesX) ||
        !RuntimeSubImagesOf(sprite.subImageSize.y, out.subImagesY)) {
        Log::Error(LogEnginePlume,
                   "Plume sprite renderer {Renderer} SubUV size ({X}, {Y}) is not finite or does "
                   "not fit int32",
                   label, sprite.subImageSize.x, sprite.subImageSize.y);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize frames = static_cast<usize>(out.subImagesX) * static_cast<usize>(out.subImagesY);
    const usize vertices = sprite.cutoutVertices.Size();
    const usize perFrame = vertices / frames;
    if (vertices % frames != 0 || (perFrame != 0 && perFrame != 4 && perFrame != 8)) {
        Log::Error(LogEnginePlume,
                   "Plume sprite renderer {Renderer} has {Vertices} cutout vertices for {Frames} "
                   "SubUV frames; expected 0, 4 or 8 per frame",
                   label, vertices, frames);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.cutoutVertexCount = static_cast<uint32>(perFrame);
    out.cutoutVertices.Clear();
    if (auto reserved = out.cutoutVertices.TryReserve(vertices); !reserved) {
        return reserved;
    }

    for (const Vec2& vertex : sprite.cutoutVertices) {
        (void)out.cutoutVertices.TryPushBack(vertex);
    }

    return Result<void>::Success();
}

// Sprite 렌더러 하나를 푼다: layout(RuntimeLayout과 같음) 다음 그리기 설정·머티리얼 사본이다
// (10.18.5·10.18.6절). 오류: layout 오류, RuntimeSpriteDraw 오류, PlumeCopyRendererMaterial 오류.
Result<void> RuntimeSprite(const PlumeSpriteRendererProperties& sprite, usize slot, usize index,
                           const PlumeCompiledEmitterData& compiled,
                           const PlumeRendererBindingContext& context, StringView label,
                           NamePool& names, Array<PlumeRuntimeSpriteRenderer>& list) noexcept {
    PlumeRuntimeSpriteRenderer runtime(list.GetAllocator());
    runtime.emitter = static_cast<uint32>(slot);
    runtime.renderer = static_cast<uint32>(index);
    runtime.sortOrderHint = sprite.sortOrderHint;
    if (auto built = runtime.layout.Build(sprite, compiled.particleLayout, context, label);
        !built) {
        return built;
    }

    if (auto copied = RuntimeSpriteDraw(sprite, label, runtime.settings); !copied) {
        return copied;
    }

    if (auto copied = PlumeCopyRendererMaterial(
            PlumeRendererKind::Sprite, sprite.material.Handle(),
            sprite.materialUserParamBinding.name, sprite.materialParameters,
            context.sourceEmitterName, label, names, runtime.material);
        !copied) {
        return copied;
    }

    return list.TryPushBack(Move(runtime));
}

// UV 채널이 tiling 길이를 쓰는 분포인가(10.15.6절 — 두 Tiled 모드).
bool RuntimeUvTiles(const PlumeRibbonUvSettings& uv) noexcept {
    return uv.distributionMode == PlumeRibbonUvDistributionMode::TiledOverRibbonLength ||
           uv.distributionMode == PlumeRibbonUvDistributionMode::TiledFromStartOverRibbonLength;
}

// tiling 길이가 0인 채널을 경고한다(PUD227 — 덮어쓰기 열이 있으면 U를 계산하지 않아 경고 없음).
void RuntimeWarnUvTiling(const PlumeRibbonUvSettings& uv, bool custom, uint32 channel,
                         StringView label) noexcept {
    if (!custom && RuntimeUvTiles(uv) && uv.tilingLength == 0.0f) {
        Log::Warning(LogEnginePlume,
                     "Plume ribbon renderer {Renderer} UV{Channel} tiling length is 0; the channel "
                     "uses a U scale of 1",
                     label, channel);
    }
}

// Ribbon 그리기 설정을 복사한다(10.21.2절 — 저장 값 그대로).
void RuntimeRibbonDraw(const PlumeRibbonRendererProperties& ribbon,
                       PlumeRibbonDrawSettings& out) noexcept {
    out.facingMode = ribbon.facingMode;
    out.drawDirection = ribbon.drawDirection;
    out.castShadows = ribbon.castShadows;
#if ROCKS_WITH_EDITOR_DATA
    out.includeInHitProxy = ribbon.includeInHitProxy;
#else
    out.includeInHitProxy = true;
#endif
    out.useGeometryNormals = ribbon.useGeometryNormals;
    out.motionVectorSetting = ribbon.motionVectorSetting;
}

// Ribbon layout의 입자가 아닌 binding을 알린다(PUD466 — UE 리본은 parameter store를 읽지 않아
// 말없이 기본값을 쓴다. Plume은 binding마다 Warning 한 번 뒤 같은 동작이다).
void RuntimeWarnRibbonParameters(const PlumeRuntimeRibbonRenderer& runtime, usize index,
                                 StringView label) noexcept {
    for (const PlumeRendererParameterBinding& binding : runtime.layout.ParameterBindings()) {
        Log::Warning(LogEnginePlume,
                     "Plume ribbon renderer {Index} of {Label} binds slot {Slot} to non-particle "
                     "{Name}; ribbons read particle attributes only and the binding is ignored",
                     index, label, binding.slot, binding.name.View());
    }
}

// Ribbon 렌더러 하나를 푼다(10.15.8·10.21.2절): layout 다음 단면·나눔 설정·정점 자료 설정·UV
// 설정·그리기 설정·머티리얼 사본이다. Custom 정점이 많아 Plane으로 그리거나 tiling 길이가 0인
// 채널, 입자가 아닌 binding은 경고한다. enabled·머티리얼 리더는 User 목록이 선 뒤
// RuntimeRibbonReaders가 만든다.
// 오류: layout 오류(RuntimeLayout과 같음), PlumeCopyRendererMaterial 오류, OutOfMemory(단면·목록).
Result<void> RuntimeRibbon(const PlumeRibbonRendererProperties& ribbon, usize slot, usize index,
                           const PlumeCompiledEmitterData& compiled,
                           const PlumeRendererBindingContext& context, StringView label,
                           NamePool& names, Array<PlumeRuntimeRibbonRenderer>& list) noexcept {
    PlumeRuntimeRibbonRenderer runtime(list.GetAllocator());
    runtime.emitter = static_cast<uint32>(slot);
    runtime.renderer = static_cast<uint32>(index);
    runtime.sortOrderHint = ribbon.sortOrderHint;
    if (auto built = runtime.layout.Build(ribbon, compiled.particleLayout, context, label);
        !built) {
        return built;
    }

    auto shaped = PlumeBuildRibbonShape(ribbon, runtime.shape);
    if (!shaped) {
        return Result<void>::Failure(shaped.Error());
    }

    if (shaped.Value()) {
        Log::Warning(LogEnginePlume,
                     "Plume ribbon renderer {Renderer} has {Count} custom vertices, more than "
                     "{Max}; the renderer draws a plane",
                     label, ribbon.customVertices.Size(), PlumeRibbonMaxSlicePairs);
    }

    runtime.tessellation = PlumeMakeRibbonTessellationSettings(ribbon);
    runtime.generation = PlumeMakeRibbonGenerationConfig(ribbon, runtime.layout);
    runtime.uv0 = ribbon.uv0Settings;
    runtime.uv1 = ribbon.uv1Settings;
    RuntimeWarnUvTiling(runtime.uv0, runtime.generation.hasCustomU0, FirstUvChannel, label);
    RuntimeWarnUvTiling(runtime.uv1, runtime.generation.hasCustomU1, SecondUvChannel, label);
    RuntimeRibbonDraw(ribbon, runtime.draw);
    RuntimeWarnRibbonParameters(runtime, index, label);
    if (auto copied = PlumeCopyRendererMaterial(
            PlumeRendererKind::Ribbon, ribbon.material.Handle(),
            ribbon.materialUserParamBinding.name, ribbon.materialParameters,
            context.sourceEmitterName, label, names, runtime.material);
        !copied) {
        return copied;
    }

    return list.TryPushBack(Move(runtime));
}

// Light 렌더러 하나를 푼다(10.16.5절): layout 다음 모으기 설정 복사다. 리더는 User 목록이 선 뒤
// RuntimeLightReaders가 만든다. 오류: layout 오류(RuntimeLayout과 같음), OutOfMemory(목록).
Result<void> RuntimeLight(const PlumeLightRendererProperties& light, usize slot, usize index,
                          const PlumeCompiledEmitterData& compiled,
                          const PlumeRendererBindingContext& context, StringView label,
                          Array<PlumeRuntimeLightRenderer>& list) noexcept {
    PlumeRuntimeLightRenderer runtime(list.GetAllocator());
    runtime.emitter = static_cast<uint32>(slot);
    runtime.renderer = static_cast<uint32>(index);
    runtime.sortOrderHint = light.sortOrderHint;
    if (auto built = runtime.layout.Build(light, compiled.particleLayout, context, label); !built) {
        return built;
    }

    runtime.gather = PlumeMakeLightGatherSettings(light, context.renderDefaults);
    return list.TryPushBack(Move(runtime));
}

// Mesh 렌더러 하나를 푼다(10.17.5·10.21.2절): layout 다음 설정·머티리얼 덮어쓰기 사본이다(Mesh는
// material·User binding이 없다). mesh나 meshUser가 있는 원소가 없으면
// Warning 뒤 목록에 넣지 않는다(UE CreateEmitterRenderer — PUD236, 렌더러 번호는 그대로). 리더는
// User 목록이 선 뒤 RuntimeMeshReaders가 만든다.
// 오류: layout 오류(RuntimeLayout과 같음), 설정 복사 오류(PlumeMakeMeshRendererSettings),
// PlumeCopyRendererMaterial 오류, OutOfMemory(목록).
Result<void> RuntimeMesh(const PlumeMeshRendererProperties& mesh, usize slot, usize index,
                         const PlumeCompiledEmitterData& compiled,
                         const PlumeRendererBindingContext& context, StringView label,
                         NamePool& names, Array<PlumeRuntimeMeshRenderer>& list) noexcept {
    PlumeRuntimeMeshRenderer runtime(list.GetAllocator());
    runtime.emitter = static_cast<uint32>(slot);
    runtime.renderer = static_cast<uint32>(index);
    runtime.sortOrderHint = mesh.sortOrderHint;
    if (auto built = runtime.layout.Build(mesh, compiled.particleLayout, context, label); !built) {
        return built;
    }

    if (auto made = PlumeMakeMeshRendererSettings(mesh, runtime.renderer, context.sourceEmitterName,
                                                  label, names, runtime.settings);
        !made) {
        return made;
    }

    if (!PlumeMeshRendererHasMesh(runtime.settings)) {
        Log::Warning(LogEnginePlume,
                     "Plume mesh renderer {Index} of {Label} has no mesh; it is not created", index,
                     label);
        return Result<void>::Success();
    }

    if (auto copied = PlumeCopyRendererMaterial(PlumeRendererKind::Mesh, ObjectHandle(), Name(),
                                                mesh.materialParameters, context.sourceEmitterName,
                                                label, names, runtime.material);
        !copied) {
        return copied;
    }

    return list.TryPushBack(Move(runtime));
}

// enabled binding 리더를 만든다(enabled 정책 — binding이 없으면 원소 0개). 오류: OutOfMemory.
Result<void> RuntimeEnabledReader(const PlumeRendererParameterBinding& enabled,
                                  const PlumeDataSetLayout& instanceLayout,
                                  Span<const PlumeSimUserParameter> users,
                                  PlumeRendererParameterReader& out) noexcept {
    const usize enabledCount = enabled.name.IsEmpty() ? 0 : 1;
    return out.Build(Span<const PlumeRendererParameterBinding>(&enabled, enabledCount),
                     PlumeRendererParameterPolicy::Enabled, instanceLayout, users);
}

// Ribbon 렌더러마다 enabled·머티리얼 binding 리더를 만든다(10.21.2절 — Sprite와 같은 규칙). label은
// 머티리얼 User 경고에 쓰는 시스템 이름이다. 오류: OutOfMemory, 엔진 타입 등록 오류.
Result<void> RuntimeRibbonReaders(const PlumeDataSetLayout& instanceLayout,
                                  Span<const PlumeSimUserParameter> users, StringView label,
                                  Array<PlumeRuntimeRibbonRenderer>& ribbons) noexcept {
    for (PlumeRuntimeRibbonRenderer& ribbon : ribbons) {
        if (auto built = RuntimeEnabledReader(ribbon.layout.EnabledBinding(), instanceLayout, users,
                                              ribbon.enabled);
            !built) {
            return built;
        }

        if (auto built =
                PlumeBuildRendererMaterialReaders(instanceLayout, users, label, ribbon.material);
            !built) {
            return built;
        }
    }

    return Result<void>::Success();
}

// Mesh 렌더러마다 매개변수 리더(속성 정책)·User 객체 리더·enabled 리더·머티리얼 리더를
// 만든다(10.17.5·10.21.2절 — 인스턴스 layout과 노출 User 선언으로 근원을 정한다). 리더 경고 이름은
// "시스템.이미터"다. 오류: OutOfMemory, 엔진 타입 등록 오류.
Result<void> RuntimeMeshReaders(const PlumeCompiledSystemData& compiled, StringView systemName,
                                Span<const PlumeSimUserParameter> users,
                                Array<PlumeRuntimeMeshRenderer>& meshes) noexcept {
    Allocator& allocator = meshes.GetAllocator();
    for (PlumeRuntimeMeshRenderer& mesh : meshes) {
        if (auto built = mesh.parameters.Build(mesh.layout.ParameterBindings(),
                                               PlumeRendererParameterPolicy::Attribute,
                                               compiled.instanceLayout, users);
            !built) {
            return built;
        }

        StringBuilder<> label(allocator);
        if (!label.TryAppend(systemName) || !label.TryAppend(RuntimeLabelSeparator) ||
            !label.TryAppend(compiled.emitters[mesh.emitter].name.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Array<PlumeUserObjectBinding> bindings(allocator);
        if (auto listed = PlumeMeshUserObjectBindings(mesh.settings, bindings); !listed) {
            return listed;
        }

        if (auto built = mesh.userObjects.Build(bindings.View(), users, label.View()); !built) {
            return built;
        }

        if (auto built = RuntimeEnabledReader(mesh.layout.EnabledBinding(), compiled.instanceLayout,
                                              users, mesh.enabled);
            !built) {
            return built;
        }

        if (auto built = PlumeBuildRendererMaterialReaders(compiled.instanceLayout, users,
                                                           systemName, mesh.material);
            !built) {
            return built;
        }
    }

    return Result<void>::Success();
}

// 포트 근원 하나의 실행 객체를 만든다(9.10.7절). 객체 없음·class 다름은 CorruptData다. 렌더러 정보
// 포트가 메시 경계를 읽도록 렌더러 경계와 같은 찾기를, 경고 이름으로 "{시스템} port {번호}"를
// 넘긴다 (09.14절 9.14.3 — warnedMeshes는 실행 설정 읽기 하나의 포트 경고 묶음).
Result<UniquePtr<PlumePortRuntime>> RuntimePort(const PlumeSystemRuntimeInput& input,
                                                const PlumeCompiledPortSourceData& source,
                                                usize index, ObjectHandle object,
                                                Array<ObjectHandle>& warnedMeshes) noexcept {
    using PortResult = Result<UniquePtr<PlumePortRuntime>>;
    ErrorCode error = ErrorCode::CorruptData;
    if (!object.IsNull()) {
        StringBuilder<> label(warnedMeshes.GetAllocator());
        if (!label.TryAppendFormat("{} port {}", input.name, index)) {
            return PortResult::Failure(ErrorCode::OutOfMemory);
        }

        PlumePortRuntimeSource portSource;
        portSource.registry = input.registry;
        portSource.access = input.access;
        portSource.meshBounds = input.meshBounds;
        portSource.warnedMeshes = &warnedMeshes;
        portSource.label = label.View();
        auto made = PlumeMakePortRuntime(portSource, object, source.type);
        if (made) {
            return made;
        }

        error = made.Error() == ErrorCode::TypeMismatch ? ErrorCode::CorruptData : made.Error();
    }

    Log::Error(LogEnginePlume,
               "Plume system {System} port {Index} ({Name}) has no usable runtime object ({Error})",
               input.name, index, source.name.View(), ErrorCodeName(error));
    return PortResult::Failure(error);
}

// 쿠킹한 컬렉션 표와 시스템 override를 본다(12.12.5절). parameterCollections는 쿠킹이 채우므로
// 에디터 객체에서는 비어 있고 그때는 보지 않는다. 있으면 수·id(패키지 id)가 형식 표와 같아야
// 한다(a1 쿠킹 검사의 런타임 짝).
Result<void> RuntimeCollections(const PlumeSystem& system, const PlumeCompiledSystemData& compiled,
                                const PlumeSystemRuntimeInput& input,
                                PlumeSystemRuntimeData& data) noexcept {
    const bool cooked = !system.parameterCollections.IsEmpty();
    const bool overrides = !system.parameterCollectionOverrides.IsEmpty();
    if ((cooked || overrides) && (input.registry == nullptr || input.access == nullptr)) {
        Log::Error(LogEnginePlume,
                   "Plume system {System} has parameter collections but no registry to read them",
                   input.name);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (cooked) {
        bool same = system.parameterCollections.Size() == compiled.collections.Size();
        for (usize index = 0; same && index < compiled.collections.Size(); ++index) {
            auto id = OutermostPackageId(*input.registry, *input.access,
                                         system.parameterCollections[index]);
            if (!id) {
                return Result<void>::Failure(id.Error());
            }

            same = id.Value() == compiled.collections[index].asset;
        }

        if (!same) {
            Log::Error(LogEnginePlume,
                       "Plume system {System} parameter collections differ from its compiled "
                       "collection table; recook the system",
                       input.name);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    if (!overrides) {
        if (auto resized = data.collectionOverrides.TryResize(compiled.collections.Size());
            !resized) {
            return resized;
        }

        for (AssetId& chosen : data.collectionOverrides) {
            chosen = AssetId{};
        }

        return Result<void>::Success();
    }

    return PlumeCheckCollectionOverrides(
        *input.registry, *input.access, *input.names, system.parameterCollectionOverrides.View(),
        compiled.collections.View(), input.name, data.collectionOverrides, nullptr);
}

// 포트 근원마다 실행 객체를 만들어 portRuntimes·portTable(근원 차례 — User 자리 null)과
// userPortRuntimes·userPorts(User 근원 차례)에 둔다(9.10.7절). Object 근원은 쿠킹 portObjects의
// 같은 차례 객체, User 근원은 같은 이름 DataPort User 매개변수의 기본 객체로 만든다. Collection
// 근원 자리는 비어 있다(인스턴스가 묶은 저장소가 준다 — 12.12.6절).
Result<void> RuntimePorts(const PlumeSystem& system, const PlumeCompiledSystemData& compiled,
                          const PlumeSystemRuntimeInput& input,
                          PlumeSystemRuntimeData& out) noexcept {
    const usize count = compiled.portSources.Size();
    if (count == 0) {
        return Result<void>::Success();
    }

    if (input.registry == nullptr || input.access == nullptr) {
        Log::Error(LogEnginePlume,
                   "Plume system {System} has data ports but no object registry to read them",
                   input.name);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const ObjectHandle> objects = system.portObjects.View();
    if (objects.Size() != count) {
        Log::Error(LogEnginePlume,
                   "Plume system {System} has {Objects} port objects for {Sources} port sources",
                   input.name, objects.Size(), count);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = out.portRuntimes.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = out.portTable.TryReserve(count); !reserved) {
        return reserved;
    }

    Array<ObjectHandle> warnedMeshes(out.portRuntimes.GetAllocator());
    for (usize index = 0; index < count; ++index) {
        const PlumeCompiledPortSourceData& source = compiled.portSources[index];
        if (source.kind == PlumePortSourceKind::Object) {
            auto made = RuntimePort(input, source, index, objects[index], warnedMeshes);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            (void)out.portTable.TryPushBack(made.Value().Get());
            (void)out.portRuntimes.TryPushBack(Move(made.Value()));
            continue;
        }

        // 컬렉션 포트의 실행 객체는 인스턴스가 묶은 컬렉션 저장소가 준다(Docs/Design/Plume/
        // 12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.6절): 공유 표 자리는
        // 비어 있고 쿠킹한 객체도 없다.
        if (source.kind == PlumePortSourceKind::Collection) {
            if (!objects[index].IsNull()) {
                Log::Error(LogEnginePlume,
                           "Plume system {System} port {Index} ({Name}) reads a parameter "
                           "collection but has a port object",
                           input.name, index, source.name.View());
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            (void)out.portTable.TryPushBack(nullptr);
            (void)out.portRuntimes.TryPushBack(UniquePtr<PlumePortRuntime>());
            continue;
        }

        if (source.kind != PlumePortSourceKind::User) {
            Log::Error(LogEnginePlume,
                       "Plume system {System} port {Index} ({Name}) has an unknown "
                       "source kind",
                       input.name, index, source.name.View());
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (!objects[index].IsNull()) {
            Log::Error(LogEnginePlume,
                       "Plume system {System} port {Index} ({Name}) is a user port but has a port "
                       "object",
                       input.name, index, source.name.View());
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto object = PlumeUserPortObject(system, *input.names, source.name.View());
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        auto made = RuntimePort(input, source, index, object.Value(), warnedMeshes);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto pushed = out.userPorts.TryPushBack(made.Value().Get()); !pushed) {
            return pushed;
        }

        if (auto pushed = out.userPortRuntimes.TryPushBack(Move(made.Value())); !pushed) {
            return pushed;
        }

        (void)out.portTable.TryPushBack(nullptr);
        (void)out.portRuntimes.TryPushBack(UniquePtr<PlumePortRuntime>());
    }

    return Result<void>::Success();
}

// Light 렌더러마다 매개변수·enabled binding 리더를 만든다(10.16.5절 — 인스턴스 layout과 노출 User
// 선언으로 근원을 정한다). 오류: OutOfMemory.
Result<void> RuntimeLightReaders(const PlumeDataSetLayout& instanceLayout,
                                 Span<const PlumeSimUserParameter> users,
                                 Array<PlumeRuntimeLightRenderer>& lights) noexcept {
    for (PlumeRuntimeLightRenderer& light : lights) {
        if (auto built = light.parameters.Build(light.layout.ParameterBindings(),
                                                PlumeRendererParameterPolicy::Attribute,
                                                instanceLayout, users);
            !built) {
            return built;
        }

        if (auto built = RuntimeEnabledReader(light.layout.EnabledBinding(), instanceLayout, users,
                                              light.enabled);
            !built) {
            return built;
        }
    }

    return Result<void>::Success();
}

// Sprite 렌더러마다 매개변수·enabled·보이기 tag·머티리얼 binding 리더를 만든다(10.18.5·10.18.6절 —
// Light와 같은 규칙, 보이기 tag는 속성 정책). label은 머티리얼 User 경고에 쓰는 시스템 이름이다.
// 오류: OutOfMemory, 엔진 타입 등록 오류.
Result<void> RuntimeSpriteReaders(const PlumeDataSetLayout& instanceLayout,
                                  Span<const PlumeSimUserParameter> users, StringView label,
                                  Array<PlumeRuntimeSpriteRenderer>& sprites) noexcept {
    for (PlumeRuntimeSpriteRenderer& sprite : sprites) {
        if (auto built = sprite.parameters.Build(sprite.layout.ParameterBindings(),
                                                 PlumeRendererParameterPolicy::Attribute,
                                                 instanceLayout, users);
            !built) {
            return built;
        }

        if (auto built = RuntimeEnabledReader(sprite.layout.EnabledBinding(), instanceLayout, users,
                                              sprite.enabled);
            !built) {
            return built;
        }

        const PlumeRendererParameterBinding& tag = sprite.layout.VisibilityTagBinding();
        const usize tagCount = tag.name.IsEmpty() ? 0 : 1;
        if (auto built = sprite.visibilityTag.Build(
                Span<const PlumeRendererParameterBinding>(&tag, tagCount),
                PlumeRendererParameterPolicy::Attribute, instanceLayout, users);
            !built) {
            return built;
        }

        if (auto built =
                PlumeBuildRendererMaterialReaders(instanceLayout, users, label, sprite.material);
            !built) {
            return built;
        }
    }

    return Result<void>::Success();
}

// 종류별 목록의 렌더러를 그리기 순서 목록에 더한다(index는 그 종류 목록 안 번호).
template <class Runtime>
Result<void> RuntimeDrawSlots(const Array<Runtime>& list, PlumeRendererKind kind,
                              Array<PlumeRendererDrawSlot>& order) noexcept {
    for (usize index = 0; index < list.Size(); ++index) {
        const Runtime& runtime = list[index];
        PlumeRendererDrawSlot slot;
        slot.emitter = runtime.emitter;
        slot.renderer = runtime.renderer;
        slot.sortOrderHint = runtime.sortOrderHint;
        slot.kind = kind;
        slot.index = static_cast<uint32>(index);
        if (auto pushed = order.TryPushBack(slot); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 시스템 그리기 순서를 만들고 Sprite 원소에 자리를 적는다(10.18.5절, PUD425 — sortOrderHint
// 오름차순, 같으면 emitter·renderer 순이라 순서가 늘 정해진다). 오류: OutOfMemory.
Result<void> RuntimeDrawOrder(PlumeSystemRuntimeData& data) noexcept {
    Array<PlumeRendererDrawSlot>& order = data.rendererDrawOrder;
    order.Clear();
    if (auto reserved = order.TryReserve(data.spriteRenderers.Size() + data.ribbonRenderers.Size() +
                                         data.meshRenderers.Size() + data.lightRenderers.Size());
        !reserved) {
        return reserved;
    }

    (void)RuntimeDrawSlots(data.spriteRenderers, PlumeRendererKind::Sprite, order);
    (void)RuntimeDrawSlots(data.ribbonRenderers, PlumeRendererKind::Ribbon, order);
    (void)RuntimeDrawSlots(data.meshRenderers, PlumeRendererKind::Mesh, order);
    (void)RuntimeDrawSlots(data.lightRenderers, PlumeRendererKind::Light, order);
    algo::Sort(order.View(),
               [](const PlumeRendererDrawSlot& a, const PlumeRendererDrawSlot& b) noexcept {
                   if (a.sortOrderHint != b.sortOrderHint) {
                       return a.sortOrderHint < b.sortOrderHint;
                   }

                   if (a.emitter != b.emitter) {
                       return a.emitter < b.emitter;
                   }

                   return a.renderer < b.renderer;
               });
    for (usize index = 0; index < order.Size(); ++index) {
        if (order[index].kind == PlumeRendererKind::Sprite) {
            data.spriteRenderers[order[index].index].drawOrder = static_cast<uint32>(index);
        }
    }

    return Result<void>::Success();
}

// 이미터 slot 하나의 렌더러를 푼다(10.12.5·10.14.5·10.14.6절 — UE CacheFromCompiledData·
// CreateBoundsCalculator). Dynamic 경계면 켜진 렌더러의 경계 서술과 그 이름을 calculators·names에,
// 켜진 이미터의 켜진 Sprite·Ribbon·Mesh·Light 렌더러는 layout을 풀어 data의 종류별 목록에 더한다.
// warnedMeshes는 읽기 하나에서 찾지 못한 메시 경고를 한 번만 내려고 모은다.
// 오류: 경계 서술 오류(InvalidArgument — 메시 경계 찾기 없음), OutOfMemory.
Result<void>
RuntimeRenderers(const PlumeSystemRuntimeInput& input, usize slot,
                 const PlumeEmitterSimSettings& emitter, const PlumeCompiledEmitterData& compiled,
                 Array<PlumeBoundsCalculator>& calculators, Array<PlumeRendererBoundsNames>& names,
                 Array<ObjectHandle>& warnedMeshes, PlumeSystemRuntimeData& data) noexcept {
    if (input.emitterRenderers.IsEmpty()) {
        return Result<void>::Success();
    }

    // 컴파일 결과 이름이 이미터 고유 이름이다(Emitter. 이름공간이 이 이름으로 바뀐다).
    const StringView emitterName = compiled.name.View();
    StringBuilder<> label(data.spriteRenderers.GetAllocator());
    if (!label.TryAppend(input.name) || !label.TryAppend(RuntimeLabelSeparator) ||
        !label.TryAppend(emitterName)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    PlumeRendererBindingContext context;
    context.sourceEmitterName = emitterName;
    context.renderDefaults = input.renderDefaults;
    const Span<const PlumeRendererProperties* const> renderers =
        input.emitterRenderers[slot].renderers;
    for (usize index = 0; index < renderers.Size(); ++index) {
        const PlumeRendererProperties& renderer = *renderers[index];
        if (!renderer.enabled) {
            continue;
        }

        if (emitter.boundsMode == PlumeBoundsMode::Dynamic) {
            PlumeRendererBoundsInput boundsInput;
            boundsInput.context = context;
            boundsInput.localSpace = emitter.localSpace;
            boundsInput.meshBounds = input.meshBounds;
            boundsInput.label = label.View();
            boundsInput.warnedMeshes = &warnedMeshes;
            PlumeBoundsCalculator calculator;
            PlumeRendererBoundsNames calculatorNames(names.GetAllocator());
            auto made = renderer.MakeBoundsCalculator(boundsInput, calculator, calculatorNames);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (made.Value()) {
                if (auto pushed = calculators.TryPushBack(calculator); !pushed) {
                    return pushed;
                }

                if (auto pushed = names.TryPushBack(Move(calculatorNames)); !pushed) {
                    return pushed;
                }
            }
        }

        if (!compiled.enabled) {
            continue;
        }

        Result<void> built = Result<void>::Success();
        if (const PlumeSpriteRendererProperties* sprite = renderer.AsSprite()) {
            built = RuntimeSprite(*sprite, slot, index, compiled, context, label.View(),
                                  *input.names, data.spriteRenderers);
        } else if (const PlumeRibbonRendererProperties* ribbon = renderer.AsRibbon()) {
            built = RuntimeRibbon(*ribbon, slot, index, compiled, context, label.View(),
                                  *input.names, data.ribbonRenderers);
        } else if (const PlumeMeshRendererProperties* mesh = renderer.AsMesh()) {
            built = RuntimeMesh(*mesh, slot, index, compiled, context, label.View(), *input.names,
                                data.meshRenderers);
        } else if (const PlumeLightRendererProperties* light = renderer.AsLight()) {
            built = RuntimeLight(*light, slot, index, compiled, context, label.View(),
                                 data.lightRenderers);
        }

        if (!built) {
            return built;
        }
    }

    return Result<void>::Success();
}

} // namespace

MakeResult MakePlumeSystemRuntimeData(PlumeCompiledSystemData&& compiled,
                                      const PlumeSystemRuntimeInput& input,
                                      Allocator& allocator) noexcept {
    PlumeCompiledSystemData consumed = Move(compiled);
    if (input.system == nullptr || input.names == nullptr) {
        Log::Error(LogEnginePlume,
                   "Plume system {System} runtime data needs the system and a name pool",
                   input.name);
        return MakeResult::Failure(ErrorCode::InvalidArgument);
    }

    const PlumeSystem& system = *input.system;
    const usize slots = input.emitterVersions.Size();
    if (consumed.emitters.Size() != slots) {
        Log::Error(
            LogEnginePlume,
            "Plume system {System} has {Slots} emitter slots and {Compiled} compiled emitters",
            input.name, slots, consumed.emitters.Size());
        return MakeResult::Failure(ErrorCode::CorruptData);
    }

    auto made = SharedPtr<PlumeSystemRuntimeData>::TryMake(allocator, allocator);
    if (!made) {
        return MakeResult::Failure(made.Error());
    }

    PlumeSystemRuntimeData& data = *made.Value();
    if (auto assigned = data.name.TryAssign(input.name); !assigned) {
        return MakeResult::Failure(assigned.Error());
    }

    data.renderOverrides = system.renderOverrides;
    auto systemBounds = RuntimeBounds(system.fixedBounds);
    if (!systemBounds) {
        Log::Error(LogEnginePlume, "Plume system {System} fixed bounds are not finite or min > max",
                   input.name);
        return MakeResult::Failure(systemBounds.Error());
    }

    if (auto timing = CheckSystemTiming(system, input.name); !timing) {
        return MakeResult::Failure(timing.Error());
    }

    if (auto rendered = CheckSlotRenderers(input); !rendered) {
        return MakeResult::Failure(rendered.Error());
    }

    if (auto reserved = data.emitters.TryReserve(slots); !reserved) {
        return MakeResult::Failure(reserved.Error());
    }

    if (auto reserved = data.boundsCalculators.TryReserve(slots); !reserved) {
        return MakeResult::Failure(reserved.Error());
    }

    if (auto reserved = data.boundsNames.TryReserve(slots); !reserved) {
        return MakeResult::Failure(reserved.Error());
    }

    Array<ObjectHandle> warnedMeshes(allocator);
    usize dynamicWithoutCalculators = 0;
    for (usize slot = 0; slot < slots; ++slot) {
        const PlumeEmitterVersion* version = input.emitterVersions[slot];
        if (version == nullptr) {
            Log::Error(
                LogEnginePlume,
                "Plume system {System} emitter slot {Slot} version was not found in its emitter",
                input.name, slot);
            return MakeResult::Failure(ErrorCode::CorruptData);
        }

        auto emitter = RuntimeEmitter(*version, input.name, slot);
        if (!emitter) {
            return MakeResult::Failure(emitter.Error());
        }

        Array<PlumeBoundsCalculator> calculators(allocator);
        Array<PlumeRendererBoundsNames> calculatorNames(allocator);
        if (auto rendered = RuntimeRenderers(input, slot, emitter.Value(), consumed.emitters[slot],
                                             calculators, calculatorNames, warnedMeshes, data);
            !rendered) {
            return MakeResult::Failure(rendered.Error());
        }

        // 켜진 렌더러가 경계 서술을 하나도 내지 않은 Dynamic 이미터는 경계가 무효다(컬링하지 않음).
        dynamicWithoutCalculators +=
            emitter.Value().boundsMode == PlumeBoundsMode::Dynamic && calculators.IsEmpty() ? 1 : 0;
        (void)data.emitters.TryPushBack(emitter.Value());
        (void)data.boundsCalculators.TryPushBack(Move(calculators));
        (void)data.boundsNames.TryPushBack(Move(calculatorNames));
    }

    // 원본 배열이 다 찬 뒤에 가리킨다(이름 문자열도 옮겨졌으므로 서술의 이름 view를 다시 가리킨다).
    for (usize slot = 0; slot < slots; ++slot) {
        Array<PlumeBoundsCalculator>& calculators = data.boundsCalculators[slot];
        const Array<PlumeRendererBoundsNames>& names = data.boundsNames[slot];
        for (usize index = 0; index < calculators.Size(); ++index) {
            names[index].Apply(calculators[index]);
        }

        data.emitters[slot].boundsCalculators = calculators.View();
    }

    if (auto users = RuntimeUsers(system, *input.names, input.name, data); !users) {
        return MakeResult::Failure(users.Error());
    }

    if (auto ports = RuntimePorts(system, consumed, input, data); !ports) {
        return MakeResult::Failure(ports.Error());
    }

    if (auto collections = RuntimeCollections(system, consumed, input, data); !collections) {
        return MakeResult::Failure(collections.Error());
    }

    if (auto readers = RuntimeLightReaders(consumed.instanceLayout, data.userParameters.View(),
                                           data.lightRenderers);
        !readers) {
        return MakeResult::Failure(readers.Error());
    }

    if (auto readers = RuntimeMeshReaders(consumed, input.name, data.userParameters.View(),
                                          data.meshRenderers);
        !readers) {
        return MakeResult::Failure(readers.Error());
    }

    if (auto readers = RuntimeSpriteReaders(consumed.instanceLayout, data.userParameters.View(),
                                            input.name, data.spriteRenderers);
        !readers) {
        return MakeResult::Failure(readers.Error());
    }

    if (auto readers = RuntimeRibbonReaders(consumed.instanceLayout, data.userParameters.View(),
                                            input.name, data.ribbonRenderers);
        !readers) {
        return MakeResult::Failure(readers.Error());
    }

    if (auto ordered = RuntimeDrawOrder(data); !ordered) {
        return MakeResult::Failure(ordered.Error());
    }

    data.compiled = Move(consumed);
    data.requireCurrentFrameData = system.requireCurrentFrameData;
    PlumeSystemSimSettings& settings = data.settings;
    settings.compiled = &data.compiled;
    settings.determinism = system.determinism;
    settings.randomSeed = system.randomSeed;
    settings.userParameters = data.userParameters.View();
    settings.emitters = data.emitters.View();
    settings.ports = data.portTable.View();
    settings.name = data.name.View();
    settings.supportLargeWorld = system.supportLargeWorld && input.projectSupportLargeWorld;
    settings.lwcTileUpdateMode = system.lwcTileUpdateMode.HasValue()
                                     ? system.lwcTileUpdateMode.Value()
                                     : input.projectLwcTileUpdateMode;
    settings.initialOwnerVelocityFromActor = system.initialOwnerVelocityFromActor;
    settings.fixedBounds = systemBounds.Value();
    settings.fixedTick = system.fixedTick;
    settings.warmupTickCount = system.warmup.tickCount;
    settings.warmupTickDelta = system.warmup.tickDelta;
    if (dynamicWithoutCalculators != 0) {
        Log::Warning(
            LogEnginePlume,
            "Plume system {System} has {Count} dynamic bounds emitters whose enabled renderers "
            "give no bounds calculators; their bounds stay invalid",
            input.name, dynamicWithoutCalculators);
    }

    return MakeResult::Success(Move(made.Value()));
}

namespace {

using ReadResult = Result<SharedPtr<const PlumeSystemRuntimeData>>;

// 읽기 실패 하나를 Error 로그로 남기고 그 코드를 돌려준다.
ErrorCode ReadFailure(AssetId asset, const char* step, ErrorCode error) noexcept {
    Log::Error(LogEnginePlume, "Plume system {Asset} runtime data was not read: {Step} ({Error})",
               asset, step, ErrorCodeName(error));
    return error;
}

// 객체 하나를 Borrow로 열어 값 포인터를 얻는다(Borrow는 kept에 남긴다).
template <class T>
Result<const T*> ReadBorrow(ObjectRegistry& registry, ObjectHandle handle,
                            Borrow<T>& kept) noexcept {
    auto borrowed = registry.Resolve<T>(registry.OwnerAccess(), handle);
    if (!borrowed) {
        return Result<const T*>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<const T*>::Failure(value.Error());
    }

    kept = Move(borrowed.Value());
    return Result<const T*>::Success(value.Value());
}

// slot이 쓰는 이미터 판을 찾는다(빈 Guid면 노출 버전 — PlumeSlotEmitterVersionId). 찾으면 판의
// Borrow를 versions에, 포인터를 pointers에 붙이고, 이미터에 그 판이 없으면 nullptr을 붙인다(변환이
// CorruptData로 알린다). 객체 열기 오류는 그 코드로 돌려준다.
Result<void> FindEmitterVersion(ObjectRegistry& registry, AssetId asset,
                                const PlumeEmitterSlot& slot,
                                Array<Borrow<PlumeEmitterVersion>>& versions,
                                Array<const PlumeEmitterVersion*>& pointers) noexcept {
    Borrow<PlumeEmitter> emitterBorrow;
    auto emitter = ReadBorrow(registry, slot.emitter.Handle(), emitterBorrow);
    if (!emitter) {
        return Result<void>::Failure(ReadFailure(asset, "slot emitter", emitter.Error()));
    }

    const Guid wanted = PlumeSlotEmitterVersionId(slot, *emitter.Value());
    const PlumeEmitterVersion* found = nullptr;
    Borrow<PlumeEmitterVersion> kept;
    for (ObjectHandle handle : emitter.Value()->versions.View()) {
        Borrow<PlumeEmitterVersion> versionBorrow;
        auto version = ReadBorrow(registry, handle, versionBorrow);
        if (!version) {
            return Result<void>::Failure(ReadFailure(asset, "emitter version", version.Error()));
        }

        if (version.Value()->version.id == wanted) {
            found = version.Value();
            kept = Move(versionBorrow);
            break;
        }
    }

    if (auto pushed = pointers.TryPushBack(found); !pushed) {
        return pushed;
    }

    return versions.TryPushBack(Move(kept));
}

} // namespace

ReadResult ReadPlumeSystemRuntimeData(const ComponentAssetReady& ready) noexcept {
    if (ready.error != ErrorCode::None) {
        return ReadResult::Failure(ReadFailure(ready.asset, "load failed", ready.error));
    }

    if (ready.manager == nullptr || ready.lease == nullptr || ready.loader == nullptr) {
        return ReadResult::Failure(
            ReadFailure(ready.asset, "the ready notice has no lease", ErrorCode::InvalidArgument));
    }

    if (SharedPtr<const PlumeSystemRuntimeData> found =
            ready.loader->FindShared<PlumeSystemRuntimeData>(ready)) {
        return ReadResult::Success(Move(found));
    }

    ErrorCode error = ErrorCode::None;
    MakeResult made = MakeResult::Failure(ErrorCode::InvalidArgument);
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        Borrow<PlumeSystem> systemBorrow;
        auto system = ReadBorrow(registry, object, systemBorrow);
        if (!system) {
            error = ReadFailure(ready.asset, "system object", system.Error());
            return;
        }

        auto outermost = registry.GetOutermost(registry.OwnerAccess(), object);
        if (!outermost) {
            error = ReadFailure(ready.asset, "outermost package", outermost.Error());
            return;
        }

        Borrow<Package> packageBorrow;
        auto package = ReadBorrow(registry, outermost.Value(), packageBorrow);
        if (!package) {
            error = ReadFailure(ready.asset, "package object", package.Error());
            return;
        }

        auto bytes = package.Value()->BulkBytes(system.Value()->compiled);
        if (!bytes) {
            error = ReadFailure(ready.asset, "compiled bulk", bytes.Error());
            return;
        }

        // ReadPlumeCompiledSystemData는 형식 오류마다 Error 로그를 낸다.
        PlumeCompiledSystemData compiled;
        if (auto read = ReadPlumeCompiledSystemData(bytes.Value(), compiled); !read) {
            error = read.Error();
            return;
        }

        Array<Borrow<PlumeEmitterVersion>> versions(*ready.allocator);
        Array<const PlumeEmitterVersion*> pointers(*ready.allocator);
        const StructRefArray<PlumeEmitterSlot>& slots = system.Value()->emitters;
        for (usize slot = 0; slot < slots.Size(); ++slot) {
            if (auto searched =
                    FindEmitterVersion(registry, ready.asset, slots[slot], versions, pointers);
                !searched) {
                error = searched.Error();
                return;
            }
        }

        Array<Borrow<PlumeRendererProperties>> rendererBorrows(*ready.allocator);
        Array<const PlumeRendererProperties*> rendererPointers(*ready.allocator);
        Array<usize> rendererStarts(*ready.allocator);
        for (const PlumeEmitterVersion* version : pointers) {
            if (auto pushed = rendererStarts.TryPushBack(rendererPointers.Size()); !pushed) {
                error = ReadFailure(ready.asset, "renderer lists", pushed.Error());
                return;
            }

            if (version == nullptr) {
                continue;
            }

            for (ObjectHandle handle : version->renderers.View()) {
                Borrow<PlumeRendererProperties> rendererBorrow;
                auto renderer = ReadBorrow(registry, handle, rendererBorrow);
                if (!renderer) {
                    error = ReadFailure(ready.asset, "renderer", renderer.Error());
                    return;
                }

                if (!rendererPointers.TryPushBack(renderer.Value()) ||
                    !rendererBorrows.TryPushBack(Move(rendererBorrow))) {
                    error = ReadFailure(ready.asset, "renderers", ErrorCode::OutOfMemory);
                    return;
                }
            }
        }

        // 포인터 배열이 다 찬 뒤에 slot마다 가리킨다.
        Array<PlumeSlotRenderers> slotRenderers(*ready.allocator);
        for (usize slot = 0; slot < rendererStarts.Size(); ++slot) {
            const usize begin = rendererStarts[slot];
            const usize end = slot + 1 < rendererStarts.Size() ? rendererStarts[slot + 1]
                                                               : rendererPointers.Size();
            PlumeSlotRenderers list;
            list.renderers = Span<const PlumeRendererProperties* const>(
                rendererPointers.Data() + begin, end - begin);
            if (auto pushed = slotRenderers.TryPushBack(list); !pushed) {
                error = ReadFailure(ready.asset, "renderer lists", pushed.Error());
                return;
            }
        }

        String name(*ready.allocator);
        if (auto named = registry.GetName(registry.OwnerAccess(), object, name); !named) {
            error = ReadFailure(ready.asset, "system name", named.Error());
            return;
        }

        PlumeRegistryMeshBoundsLookup meshBounds(registry);
        PlumeSystemRuntimeInput input;
        input.name = name.View();
        input.meshBounds = &meshBounds;
        input.system = system.Value();
        input.emitterVersions = pointers.View();
        input.emitterRenderers = slotRenderers.View();
        input.names = registry.Names();
        const ObjectAccessContext access = registry.OwnerAccess();
        input.registry = &registry;
        input.access = &access;
        made = MakePlumeSystemRuntimeData(Move(compiled), input, *ready.allocator);
    });
    if (!opened) {
        return ReadResult::Failure(ReadFailure(ready.asset, "asset scope", opened.Error()));
    }

    if (error != ErrorCode::None) {
        return ReadResult::Failure(error);
    }

    if (!made) {
        return ReadResult::Failure(made.Error());
    }

    if (auto added = ready.loader->AddShared(ready, made.Value()); !added) {
        Log::Warning(LogEnginePlume, "Plume system {Asset} runtime data is not shared ({Error})",
                     ready.asset, ErrorCodeName(added.Error()));
    }

    return ReadResult::Success(SharedPtr<const PlumeSystemRuntimeData>(Move(made.Value())));
}

} // namespace rocks
