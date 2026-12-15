// 지형 component의 등록 규칙과 편집 원천 소유(Docs/Design/Terrain 2.2절 TN2b 세부·2.3절 — UE
// ULandscapeComponent 생성자 L/Private/Landscape.cpp:302–347, 위치 검사 PostLoad :1353–1395).
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSizing.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Object/NativeEditData.h>
#include <World/World.h>

namespace rocks {

namespace {

// UE ULandscapeComponent 생성자의 TranslucencySortPriority다.
constexpr int32 TerrainComponentTranslucencySortPriority = -1;

// 등록 검사에 쓰는 주인 값이다(World::With 범위 밖으로 옮긴다).
struct TerrainComponentOwnerValues {
    ObjectHandle root;
    IntVec2 sectionBase{};
    int32 componentSizeQuads = 0;
    int32 subsectionSizeQuads = 0;
    int32 numSubsections = 0;
    TerrainSharedRenderSettings renderSettings;
};

// 회전 0인지다. q와 −q는 같은 회전이므로 −항등도 받는다.
bool TerrainComponentIsIdentityRotation(const Quatd& rotation) noexcept {
    const Quatd negatedIdentity(0.0, 0.0, 0.0, -1.0);
    return rotation == Quatd::Identity() || rotation == negatedIdentity;
}

bool TerrainComponentHasExpectedTransform(const Transform& current,
                                          const Transform& expected) noexcept {
    return current.translation == expected.translation &&
           TerrainComponentIsIdentityRotation(current.rotation) && current.scale == expected.scale;
}

} // namespace

TerrainComponent::TerrainComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator), weightmapLayerAllocations(allocator),
      mipToMipMaxDeltas(allocator) {
    // UE 생성자와 같다(충돌 profile NoCollision은 충돌을 들이는 TN3이 정한다).
    SetMobility(ComponentMobility::Static);
    useAsOccluder_ = true;
    allowCullDistanceVolume_ = false;
    translucencySortPriority_ = TerrainComponentTranslucencySortPriority;
    generateOverlapEvents_ = false;
}

TerrainComponent::~TerrainComponent() noexcept = default;

Vec3d TerrainComponent::ExpectedRelativeLocation(IntVec2 sectionBase,
                                                 IntVec2 proxySectionBase) noexcept {
    return Vec3d(static_cast<double>(sectionBase.x - proxySectionBase.x),
                 static_cast<double>(sectionBase.y - proxySectionBase.y), 0.0);
}

Result<void> TerrainComponent::OnRegister() noexcept {
    World& world = GetWorld();
    auto owner = world.With<TerrainProxy>(GetOwner(), [](TerrainProxy& proxy) noexcept {
        TerrainComponentOwnerValues values;
        values.root = proxy.SceneRootHandle();
        values.sectionBase = proxy.sectionBase;
        values.componentSizeQuads = proxy.componentSizeQuads;
        values.subsectionSizeQuads = proxy.subsectionSizeQuads;
        values.numSubsections = proxy.numSubsections;
        values.renderSettings = proxy.SharedRenderSettings();
        return values;
    });
    if (!owner) {
        if (owner.Error() == ErrorCode::TypeMismatch) {
            Log::Error(terrain::LogTerrain,
                       "Terrain component at section ({X}, {Y}) rejected: its owner actor is not a "
                       "terrain proxy",
                       sectionBase.x, sectionBase.y);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) rejected: its owner actor could not "
                   "be read: {Error}",
                   sectionBase.x, sectionBase.y, ErrorCodeName(owner.Error()));
        return Result<void>::Failure(owner.Error());
    }

    const TerrainComponentOwnerValues& values = owner.Value();
    const bool validSize = TerrainSizing::IsValidSubsectionSizeQuads(subsectionSizeQuads) &&
                           TerrainSizing::IsValidNumSubsections(numSubsections) &&
                           componentSizeQuads == subsectionSizeQuads * numSubsections;
    const bool sameSize = componentSizeQuads == values.componentSizeQuads &&
                          subsectionSizeQuads == values.subsectionSizeQuads &&
                          numSubsections == values.numSubsections;
    if (!validSize || !sameSize) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) rejected: size {Component}/"
                   "{Subsection}/{Count} is invalid or differs from its terrain proxy "
                   "({OwnerComponent}/{OwnerSubsection}/{OwnerCount})",
                   sectionBase.x, sectionBase.y, componentSizeQuads, subsectionSizeQuads,
                   numSubsections, values.componentSizeQuads, values.subsectionSizeQuads,
                   values.numSubsections);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 붙지 않았으면 주인 root에 붙인다(UE는 만드는 쪽이 SetupAttachment로 root에 붙인다). 다른
    // 부모에 붙어 있으면 sectionBase 자리를 뜻할 수 없으므로 거부한다.
    if (values.root.IsNull()) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) rejected: its terrain proxy has no "
                   "root component",
                   sectionBase.x, sectionBase.y);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Parent().IsNull()) {
        if (auto attached = AttachTo(values.root); !attached) {
            Log::Error(terrain::LogTerrain,
                       "Terrain component at section ({X}, {Y}) rejected: it could not be "
                       "attached to its terrain proxy root: {Error}",
                       sectionBase.x, sectionBase.y, ErrorCodeName(attached.Error()));
            return attached;
        }
    } else if (Parent() != values.root) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) rejected: it is attached to another "
                   "component instead of its terrain proxy root",
                   sectionBase.x, sectionBase.y);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE는 위치에서 SectionBase를 거꾸로 고치는 검사도 하지만(Landscape.cpp:1369–1380) Rocks는
    // sectionBase를 원본으로 하는 한 방향만 둔다(:1383–1395). UE 에디터는 X·Y만 허용 오차로 보지만
    // Rocks는 Z·회전·scale까지 정확히 맞춘다(2.2절).
    const Transform expected(
        Quatd::Identity(), ExpectedRelativeLocation(sectionBase, values.sectionBase), Vec3d::One());
    const Transform current = RelativeTransform();
    if (!TerrainComponentHasExpectedTransform(current, expected)) {
        Log::Warning(terrain::LogTerrain,
                     "Terrain component at section ({X}, {Y}) had relative location ({OldX}, "
                     "{OldY}, {OldZ}) that disagrees with its section base; moved to ({NewX}, "
                     "{NewY}, 0)",
                     sectionBase.x, sectionBase.y, current.translation.x, current.translation.y,
                     current.translation.z, expected.translation.x, expected.translation.y);
        if (auto moved = SetRelativeTransform(expected); !moved) {
            Log::Error(terrain::LogTerrain,
                       "Terrain component at section ({X}, {Y}) rejected: its relative transform "
                       "could not be corrected: {Error}",
                       sectionBase.x, sectionBase.y, ErrorCodeName(moved.Error()));
            return moved;
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    // 렌더 값 하나가 거부돼도 등록은 막지 않는다(UE는 대입이라 실패가 없다 — 나머지 값은 들어간다).
    if (auto applied = values.renderSettings.ApplyTo(*this); !applied) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) kept some previous render values: "
                   "the render settings of its terrain proxy were rejected: {Error}",
                   sectionBase.x, sectionBase.y, ErrorCodeName(applied.Error()));
    }
#endif

    auto registered = PrimitiveComponent::OnRegister();
    if (!registered) {
        return registered;
    }

    if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->RegisterComponent(*this);
    }

    return registered;
}

void TerrainComponent::OnUnregister() noexcept {
    if (HasWorld()) {
        if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->UnregisterComponent(*this);
        }
    }

    PrimitiveComponent::OnUnregister();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> TerrainComponent::SetEditData(TerrainComponentEditData&& data) noexcept {
    if (data.componentSizeQuads != componentSizeQuads) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<TerrainComponentEditData>::TryMake(TerrainAllocator(), Move(data));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    editData_ = Move(made.Value());
    NotifyEditDataReplaced();
    return Result<void>::Success();
}

void TerrainComponent::ResetEditData() noexcept {
    editData_.Reset();
    NotifyEditDataReplaced();
}

Result<void> TerrainComponent::WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
    if (!editData_) {
        return Result<void>::Success();
    }

    Array<uint8> bytes(TerrainAllocator());
    if (auto written = TerrainEditDataFormat::TryWrite(*editData_, bytes); !written) {
        return written;
    }

    return out.Write(bytes.View());
}

Result<void> TerrainComponent::ReadNativeEditData(NativeEditDataReader& in) noexcept {
    const Span<const uint8> bytes = in.Bytes();
    if (bytes.Size() == 0) {
        ResetEditData();
        return Result<void>::Success();
    }

    auto read = TerrainEditDataFormat::TryRead(bytes);
    if (!read) {
        ResetEditData();
        return Result<void>::Failure(read.Error());
    }

    if (auto set = SetEditData(Move(read.Value())); !set) {
        ResetEditData();
        return set;
    }

    return Result<void>::Success();
}

void TerrainComponent::NotifyEditDataReplaced() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->ComponentEditDataReplaced(*this);
    }
}
#endif

} // namespace rocks
