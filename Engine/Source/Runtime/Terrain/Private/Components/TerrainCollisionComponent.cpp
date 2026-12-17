// 지형 충돌 component(Docs/Design/Terrain 4.6절 1–3 — UE ULandscapeHeightfieldCollisionComponent,
// L/Private/LandscapeCollision.cpp).
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainSharedCollisionSettings.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"
#include "TerrainPartPlacement.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/PhysicsScene.h>
#include <World/World.h>
#include <World/WorldLog.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Object/NativeEditData.h>
#include <Terrain/Components/TerrainCollisionDataFormat.h>
#endif

namespace rocks {

namespace {

// 단순·복잡 원소 번호다(BuildBodyGeometry가 더하는 순서).
constexpr usize TerrainCollisionComplexElement = 0;
constexpr usize TerrainCollisionSimpleElement = 1;
constexpr usize TerrainCollisionElementCount = 2;

// 로그의 component 이름이다.
constexpr const char* TerrainCollisionKind = "Terrain collision component";

// 등록 검사에 쓰는 주인 값이다(World::With 범위 밖으로 옮긴다).
struct TerrainCollisionOwnerValues {
    ObjectHandle root;
    IntVec2 sectionBase{};
#if ROCKS_WITH_EDITOR_DATA
    Result<TerrainSharedCollisionSettings> settings =
        Result<TerrainSharedCollisionSettings>::Failure(ErrorCode::InvalidArgument);
#endif
};

// 한 변 sizeQuads 칸 원소의 원천을 만든다(heights는 (sizeQuads + 1)², cells는 sizeQuads²).
Result<SharedPtr<HeightfieldData>> MakeTerrainCollisionShape(int32 sizeQuads, double spacing,
                                                             Span<const uint16> heights,
                                                             Span<const uint8> cells) noexcept {
    using MakeResult = Result<SharedPtr<HeightfieldData>>;
    Allocator& allocator = TerrainAllocator();
    auto made = SharedPtr<HeightfieldData>::TryMake(allocator, allocator);
    if (!made) {
        return MakeResult::Failure(made.Error());
    }

    HeightfieldData& shape = *made.Value();
    shape.sampleCount = static_cast<uint32>(sizeQuads) + 1;
    // 높이 표본 한 단위의 로컬 높이다(UE LANDSCAPE_ZSCALE — 2.1절).
    shape.sampleScale =
        Vec3d(spacing, spacing, static_cast<double>(TerrainHeightCodec::HeightScale));
    if (!shape.heights.TryResize(heights.Size()) || !shape.cellMaterials.TryResize(cells.Size())) {
        return MakeResult::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < heights.Size(); ++index) {
        shape.heights[index] = heights[index];
    }

    for (usize index = 0; index < cells.Size(); ++index) {
        shape.cellMaterials[index] = cells[index];
    }

    return MakeResult::Success(Move(made.Value()));
}

// 두 원천이 같은 표본·칸 재질인지다(둘 다 null이면 같다).
bool TerrainCollisionSameShape(const SharedPtr<HeightfieldData>& left,
                               const SharedPtr<HeightfieldData>& right) noexcept {
    if (!left || !right) {
        return !left && !right;
    }

    if (left->sampleCount != right->sampleCount || !(left->sampleScale == right->sampleScale) ||
        left->heights.Size() != right->heights.Size() ||
        left->cellMaterials.Size() != right->cellMaterials.Size()) {
        return false;
    }

    for (usize index = 0; index < left->heights.Size(); ++index) {
        if (left->heights[index] != right->heights[index]) {
            return false;
        }
    }

    for (usize index = 0; index < left->cellMaterials.Size(); ++index) {
        if (left->cellMaterials[index] != right->cellMaterials[index]) {
            return false;
        }
    }

    return true;
}

// 두 원천의 원소 구성(있음·표본 수)이 같은지다.
bool TerrainCollisionSameLayout(const SharedPtr<HeightfieldData>& left,
                                const SharedPtr<HeightfieldData>& right) noexcept {
    if (!left || !right) {
        return !left && !right;
    }

    return left->sampleCount == right->sampleCount;
}

bool TerrainCollisionSameMaterials(const Array<BodyMaterial>* left,
                                   const Array<BodyMaterial>* right) noexcept {
    const usize leftSize = left != nullptr ? left->Size() : 0;
    const usize rightSize = right != nullptr ? right->Size() : 0;
    if (leftSize != rightSize) {
        return false;
    }

    for (usize index = 0; index < leftSize; ++index) {
        if (!((*left)[index] == (*right)[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

TerrainCollisionComponent::TerrainCollisionComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator) {
    // UE 생성자와 같다(LandscapeCollision.cpp:2496–2503 — profile BlockAll은 기반 기본).
    SetMobility(ComponentMobility::Static);
    generateOverlapEvents_ = false;
    castShadow_ = false;
    canEverAffectNavigation_ = true;
    useAsOccluder_ = true;
    allowCullDistanceVolume_ = false;
}

TerrainCollisionComponent::~TerrainCollisionComponent() noexcept = default;

Result<void> TerrainCollisionComponent::OnRegister() noexcept {
    World& world = GetWorld();
    auto owner = world.With<TerrainProxy>(GetOwner(), [](TerrainProxy& proxy) noexcept {
        TerrainCollisionOwnerValues values;
        values.root = proxy.SceneRootHandle();
        values.sectionBase = proxy.sectionBase;
#if ROCKS_WITH_EDITOR_DATA
        values.settings = proxy.SharedCollisionSettings();
#endif
        return values;
    });
    if (!owner) {
        if (owner.Error() == ErrorCode::TypeMismatch) {
            Log::Error(terrain::LogTerrain,
                       "Terrain collision component at section ({X}, {Y}) rejected: its owner "
                       "actor is not a terrain proxy",
                       sectionBase.x, sectionBase.y);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Log::Error(terrain::LogTerrain,
                   "Terrain collision component at section ({X}, {Y}) rejected: its owner actor "
                   "could not be read: {Error}",
                   sectionBase.x, sectionBase.y, ErrorCodeName(owner.Error()));
        return Result<void>::Failure(owner.Error());
    }

    const TerrainCollisionOwnerValues& values = owner.Value();
    if (auto placed = terrain::PlaceTerrainPart(*this, TerrainCollisionKind, values.root,
                                                sectionBase, values.sectionBase);
        !placed) {
        return placed;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 충돌 값 하나가 거부돼도 등록은 막지 않는다(UE는 body 값을 읽어 쓰므로 실패가 없다).
    Result<void> applied = values.settings ? ApplySharedCollisionSettings(values.settings.Value())
                                           : Result<void>::Failure(values.settings.Error());
    if (!applied) {
        Log::Error(terrain::LogTerrain,
                   "Terrain collision component at section ({X}, {Y}) kept some previous "
                   "collision values: the collision settings of its terrain proxy were rejected: "
                   "{Error}",
                   sectionBase.x, sectionBase.y, ErrorCodeName(applied.Error()));
    }
#endif

    auto registered = PrimitiveComponent::OnRegister();
    if (!registered) {
        return registered;
    }

    if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->RegisterCollisionComponent(*this);
    }

    return registered;
}

void TerrainCollisionComponent::OnUnregister() noexcept {
    if (HasWorld()) {
        if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->UnregisterCollisionComponent(*this);
        }
    }

    PrimitiveComponent::OnUnregister();
}

Result<void> TerrainCollisionComponent::ApplySharedCollisionSettings(
    const TerrainSharedCollisionSettings& settings) noexcept {
    return settings.ApplyTo(*this);
}

Result<TerrainCollisionComponent::Shapes>
TerrainCollisionComponent::MakeShapes(const TerrainCollisionData& data) noexcept {
    using ShapesResult = Result<Shapes>;
    const Span<const uint8> cells = data.cellMaterials.View();
    const usize complexCells = data.ComplexCellCount();
    Shapes shapes;
    // 복잡 원소: 표본 간격 collisionScale(UE 형상 transform의 CollisionScale — :388).
    auto complex =
        MakeTerrainCollisionShape(data.collisionSizeQuads, static_cast<double>(data.collisionScale),
                                  data.heights.View(), cells.Slice(0, complexCells));
    if (!complex) {
        return ShapesResult::Failure(complex.Error());
    }

    shapes.complex = Move(complex.Value());
    if (data.simpleCollisionSizeQuads > 0) {
        // 단순 원소: collisionScale × collisionSizeQuads / simpleCollisionSizeQuads(UE :385).
        const double spacing = static_cast<double>(data.collisionScale) *
                               static_cast<double>(data.collisionSizeQuads) /
                               static_cast<double>(data.simpleCollisionSizeQuads);
        auto simple = MakeTerrainCollisionShape(data.simpleCollisionSizeQuads, spacing,
                                                data.simpleHeights.View(),
                                                cells.Slice(complexCells, data.SimpleCellCount()));
        if (!simple) {
            return ShapesResult::Failure(simple.Error());
        }

        shapes.simple = Move(simple.Value());
    }

    return ShapesResult::Success(Move(shapes));
}

Result<void> TerrainCollisionComponent::SetCollisionData(TerrainCollisionData&& data) noexcept {
    if (auto valid = data.Validate(); !valid) {
        return valid;
    }

    auto shapes = MakeShapes(data);
    if (!shapes) {
        return Result<void>::Failure(shapes.Error());
    }

    auto made = UniquePtr<TerrainCollisionData>::TryMake(TerrainAllocator(), Move(data));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 반영이 비교할 앞 값이다(앞 데이터는 반영이 끝날 때까지 살려 둔다).
    UniquePtr<TerrainCollisionData> previousData = Move(data_);
    Shapes previous;
    previous.complex = Move(complexShape_);
    previous.simple = Move(simpleShape_);
    data_ = Move(made.Value());
    complexShape_ = Move(shapes.Value().complex);
    simpleShape_ = Move(shapes.Value().simple);
    InvalidateBounds();
    ApplyToPhysics(previous, previousData ? &previousData->materials : nullptr);
    return Result<void>::Success();
}

void TerrainCollisionComponent::ResetCollisionData() noexcept {
    const bool hadData = static_cast<bool>(data_);
    data_.Reset();
    complexShape_.Reset();
    simpleShape_.Reset();
    InvalidateBounds();
    if (hadData && IsRegistered()) {
        (void)RecreateSystemStateNow(SystemStateKind::Physics);
        UpdateOverlaps();
        NotifyNavigationDataChanged();
    }
}

void TerrainCollisionComponent::ApplyToPhysics(
    const Shapes& previous, const Array<BodyMaterial>* previousMaterials) noexcept {
    if (!IsRegistered()) {
        return;
    }

    const bool sameLayout = TerrainCollisionSameLayout(previous.complex, complexShape_) &&
                            TerrainCollisionSameLayout(previous.simple, simpleShape_);
    // 데이터 바꾸기는 에디터 데이터 빌드의 병합 갱신 길이다(Release는 Unsupported — 4.6절 3).
#if ROCKS_WITH_EDITOR_DATA
    const bool canReplace = sameLayout && !BodyHandle().IsNull() && !IsWelded();
#else
    const bool canReplace = false;
    (void)sameLayout;
#endif
    if (canReplace && ReplaceShapes(previous)) {
        if (!TerrainCollisionSameMaterials(previousMaterials, &data_->materials)) {
            RefreshBodyContactMaterial();
        }
    } else if (auto recreated = RecreateSystemStateNow(SystemStateKind::Physics);
               !recreated && recreated.Error() == ErrorCode::Busy) {
        // 다른 실패는 기반이 Warning(SystemStateRecreateFailed)을 남긴다. 물리 상태를 만들거나
        // 지우는 중에 다시 들어온 반영만 여기서 알린다.
        Log::Warning(terrain::LogTerrain,
                     "Terrain collision component at section ({X}, {Y}) could not recreate "
                     "its physics state while that state was being created or destroyed; "
                     "the next collision update applies the new data ({Code})",
                     sectionBase.x, sectionBase.y, DiagSystemStateRecreateFailed);
    }

    UpdateOverlaps();
    NotifyNavigationDataChanged();
}

bool TerrainCollisionComponent::ReplaceShapes(const Shapes& previous) noexcept {
    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return false;
    }

    const SharedPtr<HeightfieldData>* next[TerrainCollisionElementCount] = {&complexShape_,
                                                                            &simpleShape_};
    const SharedPtr<HeightfieldData>* before[TerrainCollisionElementCount] = {&previous.complex,
                                                                              &previous.simple};
    const usize elements[TerrainCollisionElementCount] = {TerrainCollisionComplexElement,
                                                          TerrainCollisionSimpleElement};
    for (usize index = 0; index < TerrainCollisionElementCount; ++index) {
        if (!*next[index] || TerrainCollisionSameShape(*before[index], *next[index])) {
            continue;
        }

        // 루트 부분(null)의 원소다 — weld된 component는 이 길에 오지 않는다.
        if (auto replaced = scene->ReplaceHeightfield(BodyHandle(), ObjectHandle{}, elements[index],
                                                      *next[index]);
            !replaced) {
            Log::Warning(terrain::LogTerrain,
                         "Terrain collision component at section ({X}, {Y}) could not replace its "
                         "heightfield in place ({Error}); recreating its physics state ({Code})",
                         sectionBase.x, sectionBase.y, ErrorCodeName(replaced.Error()),
                         DiagBodyShapeUpdateFailed);
            return false;
        }
    }

    return true;
}

Result<void> TerrainCollisionComponent::BuildBodyGeometry(BodyGeometry& geometry) const noexcept {
    if (!data_ || !complexShape_) {
        return Result<void>::Success();
    }

    // 단순 형상을 따로 두지 않으면 원소 하나가 두 질의 역할을 모두 갖는다(UE :418–450).
    BodyShapeElement complex = BodyShapeElement::Heightfield(complexShape_);
    complex.simpleQuery = !simpleShape_;
    complex.complexQuery = true;
    if (auto added = geometry.Add(complex); !added) {
        return added;
    }

    if (!simpleShape_) {
        return Result<void>::Success();
    }

    BodyShapeElement simple = BodyShapeElement::Heightfield(simpleShape_);
    simple.simpleQuery = true;
    simple.complexQuery = false;
    return geometry.Add(simple);
}

Result<void>
TerrainCollisionComponent::BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept {
    // override 재질과 관계없이 데이터의 표다(UE SetMaterials :425·:447 — 지형 칸 재질은 override를
    // 쓰지 않는다).
    if (!data_) {
        return Result<void>::Success();
    }

    if (auto reserved = out.TryEnsureCapacity(out.Size() + data_->materials.Size()); !reserved) {
        return reserved;
    }

    for (const BodyMaterial& material : data_->materials) {
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(material);
    }

    return Result<void>::Success();
}

bool TerrainCollisionComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    if (!data_) {
        return false;
    }

    const Vector3<double> extent = data_->cachedLocalBox.HalfExtents();
    local = ComponentBounds{};
    local.origin = data_->cachedLocalBox.Center();
    local.boxExtent = extent;
    local.sphereRadius = extent.Length();
    return true;
}

#if ROCKS_WITH_EDITOR_DATA
Result<void>
TerrainCollisionComponent::WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
    if (!data_) {
        return Result<void>::Success();
    }

    Array<uint8> bytes(TerrainAllocator());
    if (auto written = TerrainCollisionDataFormat::TryWrite(*data_, bytes); !written) {
        return written;
    }

    return out.Write(bytes.View());
}

Result<void> TerrainCollisionComponent::ReadNativeEditData(NativeEditDataReader& in) noexcept {
    const Span<const uint8> bytes = in.Bytes();
    if (bytes.Size() == 0) {
        ResetCollisionData();
        return Result<void>::Success();
    }

    auto read = TerrainCollisionDataFormat::TryRead(bytes, TerrainAllocator());
    if (!read) {
        ResetCollisionData();
        return Result<void>::Failure(read.Error());
    }

    if (auto set = SetCollisionData(Move(read.Value())); !set) {
        ResetCollisionData();
        return set;
    }

    return Result<void>::Success();
}
#endif

} // namespace rocks
