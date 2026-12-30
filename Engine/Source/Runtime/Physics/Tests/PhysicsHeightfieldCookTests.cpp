// Physics 모듈 PH13d 쿠킹 heightfield 시험이다(Docs/Design/PhysicsModule 12.5절): 쿠킹과 형식(같은
// byte·해시, margin을 보지 않음, 슬롯 테이블 비움, 입력 거부), 복원 질의 = 소스
// 질의(높이·법선·구멍·칸 재질, scale을 바꿔 다시 만들기), 형식 불일치(개발 구성은 소스로, 소스
// 없음·Release는 거부), 손상·종류·슬롯 테이블·변환 거부, 데이터 바꾸기, 표면 꺼내기.
// 장면(JoltPhysicsScene)을 직접 쓰므로 Monolithic 시험(EngineTests)에서만 돈다. 쿠킹 형상만 가진
// 원소는 모든 구성에서 복원된다.
#include "../Private/JoltPhysicsScene.h"
#include "../Private/JoltRuntime.h"

#include <Collision/BodyMaterial.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsElementSurface.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/PhysicsShapeCook.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/CookedShape.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>

namespace physics_heightfield_cook_tests_file {

using namespace rocks;

namespace {

// 실행 중 heightfield를 만드는 구성인지다(12.3절 — Release는 쿠킹 형상만 복원한다).
constexpr bool RuntimeShapes = ROCKS_BUILD_RELEASE == 0;

// 시험 격자: 9×9 표본, 간격 1 m, x·y로 다르게 기운다(전치 오류를 드러낸다). 칸 [3, 5]²는 구멍이고
// 나머지 칸의 슬롯은 (x + y) % 2다.
constexpr uint32 FieldSamples = 9;
constexpr double FieldSpacing = 100.0;
constexpr double HeightUnit = 1.0 / 128.0;
constexpr uint32 HoleFirstCell = 3;
constexpr uint32 HoleLastCell = 5;
constexpr uint32 SlopeX = 300;
constexpr uint32 SlopeY = 500;
constexpr double FieldBase = 20.0;
constexpr double RaisedBase = 150.0;
constexpr uint32 SlotCount = 2;
constexpr double TraceTop = 1000.0;
// 기대 높이와의 허용 오차(cm — 물리 라이브러리 높이 양자화)와 같은 형상 byte로 만든 두 형상의
// 허용 오차다.
constexpr double HeightTolerance = 0.05;
constexpr double SameTolerance = 1.0e-6;
constexpr double DoubleZ = 2.0;
constexpr double Spacing = 2000.0;
constexpr double PlacedLift = 10.0;
constexpr double QuarterTurnSine = 0.70710678118654752;
constexpr double HullHalf = 10.0;
constexpr float OtherMarginFraction = 0.25f;
constexpr usize CubeCorners = 8;
constexpr usize CorruptKinds = 4;
constexpr usize InvalidKinds = 2;
constexpr usize IndicesPerCell = 6;
constexpr uint32 SmallestSamples = HeightfieldMinSampleCount;
constexpr double StretchX = 1.5;
constexpr double SquashY = 0.5;
constexpr double MirrorX = -1.0;

constexpr uint32 SceneMaxBodies = 32;
constexpr uint32 SceneMaxBodyPairs = 64;
constexpr uint32 SceneMaxContacts = 64;
constexpr uint32 SceneTempBytes = 1024u * 1024u;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;

constexpr AssetId SlotZeroAsset{Guid{0x4846434f4f4b0000ull, 1}};
constexpr AssetId SlotOneAsset{Guid{0x4846434f4f4b0000ull, 2}};
constexpr AssetId PartAsset{Guid{0x4846434f4f4b0000ull, 3}};

Allocator& FieldAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

PhysicsSettings SceneSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = SceneMaxBodies;
    settings.maxBodyPairs = SceneMaxBodyPairs;
    settings.maxContactConstraints = SceneMaxContacts;
    settings.tempAllocatorBytes = SceneTempBytes;
    return settings;
}

bool IsHoleCell(uint32 x, uint32 y) noexcept {
    return x >= HoleFirstCell && x <= HoleLastCell && y >= HoleFirstCell && y <= HoleLastCell;
}

// 표본 단위 (x, y)의 높이(cm)다(평면이라 칸 안 어디서나 선형이다).
double ExpectedHeight(double base, double x, double y) noexcept {
    return base + (SlopeX * x + SlopeY * y) * HeightUnit;
}

// 기울어진 격자다. holes면 가운데 칸들이 구멍이고, cellMaterials가 false면 칸 재질을 비운다(모든
// 칸 슬롯 0).
SharedPtr<HeightfieldData> MakeField(double base = FieldBase, uint32 samples = FieldSamples,
                                     bool holes = true, bool cellMaterials = true) noexcept {
    auto made = SharedPtr<HeightfieldData>::TryMake(FieldAllocator(), FieldAllocator());
    if (!made) {
        return {};
    }

    HeightfieldData& data = *made.Value();
    data.sampleCount = samples;
    data.sampleScale = Vec3d(FieldSpacing, FieldSpacing, HeightUnit);
    const uint32 cells = samples - 1;
    if (!data.heights.TryResize(static_cast<usize>(samples) * samples)) {
        return {};
    }

    const uint32 origin = static_cast<uint32>(HeightfieldZeroHeight + base / HeightUnit);
    for (uint32 y = 0; y < samples; ++y) {
        for (uint32 x = 0; x < samples; ++x) {
            data.heights[static_cast<usize>(y) * samples + x] =
                static_cast<uint16>(origin + SlopeX * x + SlopeY * y);
        }
    }

    if (!cellMaterials) {
        return Move(made.Value());
    }

    if (!data.cellMaterials.TryResize(static_cast<usize>(cells) * cells)) {
        return {};
    }

    for (uint32 y = 0; y < cells; ++y) {
        for (uint32 x = 0; x < cells; ++x) {
            data.cellMaterials[static_cast<usize>(y) * cells + x] =
                holes && IsHoleCell(x, y) ? HeightfieldHoleMaterial
                                          : static_cast<uint8>((x + y) % SlotCount);
        }
    }

    return Move(made.Value());
}

SharedPtr<CookedShape> CookField(const HeightfieldData& data,
                                 const PhysicsSettings& settings = SceneSettings()) noexcept {
    auto cooked = SharedPtr<CookedShape>::TryMake(FieldAllocator(), FieldAllocator());
    if (!cooked || !CookHeightfieldShape(data, settings, *cooked.Value())) {
        return {};
    }

    return Move(cooked.Value());
}

// 쿠킹 형상 사본이다(byte·형식·슬롯 테이블을 바꿔 쓴다).
SharedPtr<CookedShape> CopyCooked(const CookedShape& source) noexcept {
    auto copy = SharedPtr<CookedShape>::TryMake(FieldAllocator(), FieldAllocator());
    if (!copy || !copy.Value()->bytes.TryAppend(source.bytes.View())) {
        return {};
    }

    copy.Value()->format = source.format;
    copy.Value()->hash = source.hash;
    return Move(copy.Value());
}

void Rehash(CookedShape& cooked) noexcept {
    cooked.hash = ContentHasher::Hash(cooked.bytes.View());
}

bool SameBytes(const CookedShape& left, const CookedShape& right) noexcept {
    return left.bytes.Size() == right.bytes.Size() &&
           platform::MemoryEquals(left.bytes.Data(), right.bytes.Data(), left.bytes.Size());
}

// 형식의 한 필드를 바꾼다(CookedShapeFormatMismatch 비교 순서 — 뒤의 둘은 margin 칸이다).
constexpr usize FormatFieldCount = 8;

bool IsMarginField(usize index) noexcept {
    return index >= FormatFieldCount - 2;
}

void ChangeFormatField(CookedShapeFormat& format, usize index) noexcept {
    switch (index) {
    case 0:
        ++format.libraryVersion;
        break;
    case 1:
        ++format.libraryCommit;
        break;
    case 2:
        ++format.libraryPatch;
        break;
    case 3:
        ++format.schema;
        break;
    case 4:
        ++format.axisMapping;
        break;
    case 5:
        ++format.unitConversion;
        break;
    case 6:
        format.collisionMarginFraction += 0.5f;
        break;
    default:
        format.collisionMarginMax += 1.0f;
        break;
    }
}

// heightfield Warning을 센다(거부와 형식 불일치).
class HeightfieldCookWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level != LogLevel::Warning) {
            return Result<void>::Success();
        }

        const StringView message(event.message);
        if (message.Contains("format differs", StringComparison::CaseSensitive)) {
            ++mismatches;
        } else if (message.Contains("Heightfield collision element rejected",
                                    StringComparison::CaseSensitive)) {
            ++rejections;
        }

        return Result<void>::Success();
    }

    uint32 mismatches = 0;
    uint32 rejections = 0;
};

// 시험 범위 Manual 로그다(Pump 뒤 수를 본다).
struct HeightfieldCookLogs {
    HeightfieldCookLogs() noexcept : logs(allocator, MakeConfig()) {
        started = logs.Start().IsOk() && logs.AddSink(warnings).IsOk();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    HeightfieldCookWarnings& Pumped() noexcept {
        (void)logs.Pump();
        return warnings;
    }

    SystemAllocator allocator;
    HeightfieldCookWarnings warnings;
    LogSystem logs;
    bool started = false;
};

BodyMaterial SlotMaterial(AssetId asset) noexcept {
    BodyMaterial material;
    material.source = asset;
    return material;
}

// 정적 heightfield body를 두는 장면이다(슬롯 테이블 {SlotZeroAsset, SlotOneAsset}, 부분 재질
// PartAsset — 칸 재질을 hit 재질로 가른다).
struct FieldScene {
    explicit FieldScene(const PhysicsSettings& physics = SceneSettings()) noexcept {
        auto created = physics::JoltPhysicsScene::Create(allocator, physics, nullptr);
        if (created) {
            scene = Move(created.Value());
        }
    }

    Result<PhysicsBodyHandle> TryAdd(Span<const BodyShapeElement> elements,
                                     const Vec3d& at = Vec3d::Zero(),
                                     BodyMotion motion = BodyMotion::Static,
                                     const Vec3d& scale = Vec3d::One()) noexcept {
        const BodyMaterial table[] = {SlotMaterial(SlotZeroAsset), SlotMaterial(SlotOneAsset)};
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = elements;
        desc.worldTransform.translation = at;
        desc.worldTransform.scale = scale;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        desc.material = SlotMaterial(PartAsset);
        desc.triangleMaterials = Span<const BodyMaterial>(table, SlotCount);
        return scene->CreateBody(desc);
    }

    PhysicsBodyHandle Add(Span<const BodyShapeElement> elements,
                          const Vec3d& at = Vec3d::Zero()) noexcept {
        auto created = TryAdd(elements, at);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    // (x, y)에서 아래로 쏜 complex trace다(hit 재질을 싣는다).
    bool TraceDown(double x, double y, HitResult& hit) const noexcept {
        QueryParams params;
        params.traceComplex = true;
        params.returnPhysicalMaterial = true;
        const QueryFilter filter =
            QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
        auto traced = scene->TraceLine(Vec3d(x, y, TraceTop), Vec3d(x, y, -TraceTop), filter,
                                       params, TraceMode::First, &hit, nullptr);
        return traced && traced.Value();
    }

    SystemAllocator allocator;
    UniquePtr<physics::JoltPhysicsScene> scene;
    BodySettings settings{allocator};
    uint32 tags = 0;
};

// 칸마다 두 삼각형 안의 탐침(표본 단위 칸 안 자리)이다.
constexpr double ProbeInside[] = {0.25, 0.75};

// 원점의 지형이 기대 값인지다: 구멍 칸은 맞지 않고, 나머지는 높이(× scaleZ)·위쪽 법선·칸 슬롯
// 재질이다.
bool MatchesExpected(const FieldScene& scene, double base, double scaleZ) noexcept {
    for (uint32 y = 0; y + 1 < FieldSamples; ++y) {
        for (uint32 x = 0; x + 1 < FieldSamples; ++x) {
            for (const double inside : ProbeInside) {
                const double u = x + inside;
                const double v = y + 1.0 - inside;
                HitResult hit;
                const bool traced = scene.TraceDown(u * FieldSpacing, v * FieldSpacing, hit);
                if (IsHoleCell(x, y)) {
                    if (traced) {
                        return false;
                    }

                    continue;
                }

                const AssetId slot = (x + y) % SlotCount == 0 ? SlotZeroAsset : SlotOneAsset;
                const bool same =
                    traced &&
                    math::Abs(hit.impactPoint.z - scaleZ * ExpectedHeight(base, u, v)) <=
                        HeightTolerance &&
                    hit.impactNormal.z > 0.0 && hit.physicalMaterial == slot;
                if (!same) {
                    return false;
                }
            }
        }
    }

    return true;
}

// 두 장면의 원점 지형을 같은 탐침으로 견준다(맞음·높이·법선·칸 재질).
bool SameGround(const FieldScene& first, const FieldScene& second) noexcept {
    for (uint32 y = 0; y + 1 < FieldSamples; ++y) {
        for (uint32 x = 0; x + 1 < FieldSamples; ++x) {
            for (const double inside : ProbeInside) {
                const double px = (x + inside) * FieldSpacing;
                const double py = (y + 1.0 - inside) * FieldSpacing;
                HitResult one;
                HitResult other;
                const bool hit = first.TraceDown(px, py, one);
                if (hit != second.TraceDown(px, py, other)) {
                    return false;
                }

                if (!hit) {
                    continue;
                }

                const bool same =
                    math::Abs(one.impactPoint.z - other.impactPoint.z) <= SameTolerance &&
                    (one.impactNormal - other.impactNormal).Length() <= SameTolerance &&
                    one.physicalMaterial == other.physicalMaterial;
                if (!same) {
                    return false;
                }
            }
        }
    }

    return true;
}

// 표면 삼각형이 모두 위를 보는지다(기하 앞면 순서 — 소스는 +Z 앞면).
bool AllFaceUp(const Array<Vec3d>& vertices, const Array<uint32>& indices) noexcept {
    for (usize first = 0; first + 2 < indices.Size(); first += 3) {
        const Vec3d a = vertices[indices[first]];
        const Vec3d b = vertices[indices[first + 1]];
        const Vec3d c = vertices[indices[first + 2]];
        if (Cross(b - a, c - a).z <= 0.0) {
            return false;
        }
    }

    return true;
}

// 삼각형 무게 중심이다.
Vec3d Centroid(const Array<Vec3d>& vertices, const Array<uint32>& indices, usize first) noexcept {
    return (vertices[indices[first]] + vertices[indices[first + 1]] +
            vertices[indices[first + 2]]) *
           (1.0 / 3.0);
}

// cooked의 삼각형마다 source에 무게 중심이 같은 삼각형이 있는지다(삼각형 수는 부르는 쪽이 본다).
bool SameTriangles(const Array<Vec3d>& sourceVertices, const Array<uint32>& sourceIndices,
                   const Array<Vec3d>& cookedVertices,
                   const Array<uint32>& cookedIndices) noexcept {
    for (usize first = 0; first + 2 < cookedIndices.Size(); first += 3) {
        const Vec3d centroid = Centroid(cookedVertices, cookedIndices, first);
        bool found = false;
        for (usize other = 0; other + 2 < sourceIndices.Size() && !found; other += 3) {
            found = (Centroid(sourceVertices, sourceIndices, other) - centroid).Length() <=
                    HeightTolerance;
        }

        if (!found) {
            return false;
        }
    }

    return true;
}

} // namespace

// 쿠킹: 같은 격자는 같은 byte·해시이고 형식은 이 실행 파일 값이다. margin 설정이 달라도 byte는
// 같다(heightfield는 radius가 없다 — 형식 비교는 margin을 보지 않는다). 받는 쪽의 옛 슬롯 테이블은
// 비운다. 높이 수·칸 재질 수·sampleScale이 틀리면 InvalidArgument와 거부 Warning이다.
TEST(PhysicsHeightfieldCook_CookAndFormat) {
    HeightfieldCookLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    const uint64 baseline = physics::JoltLiveAllocations();
    {
        const SharedPtr<HeightfieldData> field = MakeField();
        REQUIRE(field);
        const SharedPtr<CookedShape> first = CookField(*field);
        const SharedPtr<CookedShape> again = CookField(*field);
        REQUIRE(first && again);
        const PhysicsSettings settings = SceneSettings();
        const CookedShapeFormat current =
            CurrentCookedShapeFormat(settings.collisionMarginFraction, settings.collisionMarginMax);
        CHECK(CookedShapeFormatMismatch(first->format, current, true) == nullptr);
        CHECK(!first->bytes.IsEmpty() && first->materialSlots.IsEmpty());
        CHECK(first->hash == ContentHasher::Hash(first->bytes.View()));
        CHECK(SameBytes(*first, *again) && first->hash == again->hash);

        PhysicsSettings other = settings;
        other.collisionMarginFraction = OtherMarginFraction;
        const SharedPtr<CookedShape> otherMargin = CookField(*field, other);
        REQUIRE(otherMargin);
        CHECK(SameBytes(*first, *otherMargin));
        CHECK(CookedShapeFormatMismatch(otherMargin->format, current, false) == nullptr);
        CHECK(CookedShapeFormatMismatch(otherMargin->format, current, true) != nullptr);

        CookedShape reused(FieldAllocator());
        REQUIRE(reused.materialSlots.TryPushBack(uint16{7}));
        REQUIRE(CookHeightfieldShape(*field, settings, reused));
        CHECK(reused.materialSlots.IsEmpty() && SameBytes(*first, reused));

        const SharedPtr<HeightfieldData> shortHeights = MakeField();
        const SharedPtr<HeightfieldData> shortCells = MakeField();
        const SharedPtr<HeightfieldData> flatScale = MakeField();
        REQUIRE(shortHeights && shortCells && flatScale);
        REQUIRE(shortHeights->heights.TryPopBack());
        REQUIRE(shortCells->cellMaterials.TryPopBack());
        flatScale->sampleScale.z = 0.0;
        const uint32 rejections = logs.Pumped().rejections;
        const HeightfieldData* const broken[] = {shortHeights.Get(), shortCells.Get(),
                                                 flatScale.Get()};
        for (const HeightfieldData* data : broken) {
            CookedShape rejected(FieldAllocator());
            auto made = CookHeightfieldShape(*data, settings, rejected);
            CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
        }

        CHECK(logs.Pumped().rejections == rejections + 3);
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

// 복원 질의 = 소스 질의: 쿠킹 형상만 가진 원소(모든 구성)와 소스를 함께 가진 원소는 높이·위쪽
// 법선·구멍·칸 슬롯 재질이 기대 값이고, 개발 구성에서는 소스로 만든 지형과 hit가 같다. body
// scale을 바꾸면 쿠킹 byte로 다시 만든다. Static이 아닌 body는 거부된다(12.2절).
TEST(PhysicsHeightfieldCook_RestoreMatchesSource) {
    const uint64 baseline = physics::JoltLiveAllocations();
    {
        const SharedPtr<HeightfieldData> field = MakeField();
        REQUIRE(field);
        const SharedPtr<CookedShape> cooked = CookField(*field);
        REQUIRE(cooked);

        FieldScene onlyScene;
        FieldScene bothScene;
        REQUIRE(onlyScene.scene && bothScene.scene);
        const BodyShapeElement only[] = {BodyShapeElement::CookedHeightfield(cooked)};
        BodyShapeElement withSource = BodyShapeElement::Heightfield(field);
        withSource.cooked = cooked;
        const BodyShapeElement both[] = {withSource};
        const PhysicsBodyHandle onlyBody = onlyScene.Add(only);
        const PhysicsBodyHandle bothBody = bothScene.Add(both);
        REQUIRE(!onlyBody.IsNull() && !bothBody.IsNull());
        CHECK(MatchesExpected(onlyScene, FieldBase, 1.0));
        CHECK(MatchesExpected(bothScene, FieldBase, 1.0));

        Transform scaled = Transform::Identity();
        scaled.scale = Vec3d(1.0, 1.0, DoubleZ);
        if constexpr (RuntimeShapes) {
            FieldScene sourceScene;
            REQUIRE(sourceScene.scene);
            const BodyShapeElement source[] = {BodyShapeElement::Heightfield(field)};
            const PhysicsBodyHandle sourceBody = sourceScene.Add(source);
            REQUIRE(!sourceBody.IsNull());
            CHECK(SameGround(onlyScene, sourceScene));
            CHECK(SameGround(bothScene, sourceScene));
            sourceScene.scene->SetBodyTransform(sourceBody, scaled, TeleportMode::None);
            onlyScene.scene->SetBodyTransform(onlyBody, scaled, TeleportMode::None);
            CHECK(SameGround(onlyScene, sourceScene));
        } else {
            onlyScene.scene->SetBodyTransform(onlyBody, scaled, TeleportMode::None);
        }

        CHECK(MatchesExpected(onlyScene, FieldBase, DoubleZ));

        auto moving = onlyScene.TryAdd(only, Vec3d(Spacing, 0.0, 0.0), BodyMotion::Dynamic);
        CHECK(!moving && moving.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

// 형식 불일치: margin이 아닌 필드마다 소스를 함께 가진 원소는 개발 구성에서 소스로 만들고
// Release에서 거부되며, 쿠킹 형상만 가진 원소는 모든 구성에서 Unsupported다. 불일치 Warning은
// 쿠킹 형상마다 장면에서 한 번이다. margin 칸만 다르면 둘 다 복원된다. 장면 margin 설정이 쿠킹
// 값과 달라도 복원된다.
TEST(PhysicsHeightfieldCook_FormatMismatch) {
    HeightfieldCookLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    const uint64 baseline = physics::JoltLiveAllocations();
    {
        const SharedPtr<HeightfieldData> field = MakeField();
        REQUIRE(field);
        const SharedPtr<CookedShape> cooked = CookField(*field);
        REQUIRE(cooked);
        FieldScene scene;
        REQUIRE(scene.scene);
        for (usize index = 0; index < FormatFieldCount; ++index) {
            const SharedPtr<CookedShape> changed = CopyCooked(*cooked);
            REQUIRE(changed);
            ChangeFormatField(changed->format, index);
            BodyShapeElement withSource = BodyShapeElement::Heightfield(field);
            withSource.cooked = changed;
            const BodyShapeElement sourced[] = {withSource};
            const BodyShapeElement only[] = {BodyShapeElement::CookedHeightfield(changed)};
            const Vec3d at(Spacing * static_cast<double>(index + 1), 0.0, 0.0);
            const uint32 mismatches = logs.Pumped().mismatches;
            const uint32 rejections = logs.Pumped().rejections;
            auto fallback = scene.TryAdd(sourced, at);
            auto onlyCreated = scene.TryAdd(only, at + Vec3d(0.0, Spacing, 0.0));
            if (IsMarginField(index)) {
                CHECK(fallback && onlyCreated);
                CHECK(logs.Pumped().mismatches == mismatches);
                continue;
            }

            CHECK(static_cast<bool>(fallback) == RuntimeShapes);
            CHECK(!onlyCreated && onlyCreated.Error() == ErrorCode::Unsupported);
            CHECK(logs.Pumped().mismatches == mismatches + 1);
            CHECK(logs.Pumped().rejections == rejections + (RuntimeShapes ? 1u : 2u));
        }

        // 개발 구성의 대체 형상은 소스 지형과 같다.
        const SharedPtr<CookedShape> stale = CopyCooked(*cooked);
        REQUIRE(stale);
        ++stale->format.libraryCommit;
        FieldScene fallbackScene;
        REQUIRE(fallbackScene.scene);
        BodyShapeElement withSource = BodyShapeElement::Heightfield(field);
        withSource.cooked = stale;
        const BodyShapeElement sourced[] = {withSource};
        auto fallback = fallbackScene.TryAdd(sourced);
        CHECK(static_cast<bool>(fallback) == RuntimeShapes);
        if (fallback) {
            CHECK(MatchesExpected(fallbackScene, FieldBase, 1.0));
        }
    }

    {
        PhysicsSettings other = SceneSettings();
        other.collisionMarginFraction = OtherMarginFraction;
        FieldScene otherScene(other);
        REQUIRE(otherScene.scene);
        const SharedPtr<HeightfieldData> field = MakeField();
        REQUIRE(field);
        const SharedPtr<CookedShape> cooked = CookField(*field);
        REQUIRE(cooked);
        const BodyShapeElement only[] = {BodyShapeElement::CookedHeightfield(cooked)};
        CHECK(otherScene.TryAdd(only));
        CHECK(MatchesExpected(otherScene, FieldBase, 1.0));
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

// 거부: 해시가 맞지 않는 byte, 해시를 다시 맞춘 잘린 byte, hull byte, 슬롯 테이블을 가진 쿠킹
// 형상은 CorruptData다(소스가 있어도 대체하지 않는다). center나 rotation이 있는 쿠킹 원소는
// InvalidArgument다. 모두 거부 Warning을 남긴다. 데이터 바꾸기는 쿠킹 형상만 가진 원소를
// InvalidArgument로 거부하고, 소스를 함께 가진 원소는 쿠킹 형상을 떼고 새 소스로 만든다(12.4절 —
// Release는 Unsupported).
TEST(PhysicsHeightfieldCook_InvalidRejected) {
    HeightfieldCookLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    const uint64 baseline = physics::JoltLiveAllocations();
    {
        const SharedPtr<HeightfieldData> field = MakeField();
        REQUIRE(field);
        const SharedPtr<CookedShape> cooked = CookField(*field);
        REQUIRE(cooked);
        const Vec3d cube[CubeCorners] = {
            Vec3d(-HullHalf, -HullHalf, -HullHalf), Vec3d(HullHalf, -HullHalf, -HullHalf),
            Vec3d(-HullHalf, HullHalf, -HullHalf),  Vec3d(HullHalf, HullHalf, -HullHalf),
            Vec3d(-HullHalf, -HullHalf, HullHalf),  Vec3d(HullHalf, -HullHalf, HullHalf),
            Vec3d(-HullHalf, HullHalf, HullHalf),   Vec3d(HullHalf, HullHalf, HullHalf)};
        auto hull = SharedPtr<CookedShape>::TryMake(FieldAllocator(), FieldAllocator());
        REQUIRE(hull);
        REQUIRE(
            CookConvexShape(Span<const Vec3d>(cube, CubeCorners), SceneSettings(), *hull.Value()));

        const SharedPtr<CookedShape> changedByte = CopyCooked(*cooked);
        const SharedPtr<CookedShape> truncated = CopyCooked(*cooked);
        const SharedPtr<CookedShape> slotted = CopyCooked(*cooked);
        REQUIRE(changedByte && truncated && slotted);
        uint8& middle = changedByte->bytes[changedByte->bytes.Size() / 2];
        middle = static_cast<uint8>(~middle);
        REQUIRE(truncated->bytes.TryResize(truncated->bytes.Size() - 1));
        Rehash(*truncated);
        REQUIRE(slotted->materialSlots.TryPushBack(uint16{0}));

        FieldScene scene;
        REQUIRE(scene.scene);
        const SharedPtr<CookedShape> corrupt[CorruptKinds] = {changedByte, truncated, slotted,
                                                              Move(hull.Value())};
        double x = 0.0;
        for (const SharedPtr<CookedShape>& bytes : corrupt) {
            const BodyShapeElement only[] = {BodyShapeElement::CookedHeightfield(bytes)};
            BodyShapeElement withSource = BodyShapeElement::Heightfield(field);
            withSource.cooked = bytes;
            const BodyShapeElement sourced[] = {withSource};
            x += Spacing;
            auto onlyCreated = scene.TryAdd(only, Vec3d(x, 0.0, 0.0));
            auto sourcedCreated = scene.TryAdd(sourced, Vec3d(x, Spacing, 0.0));
            CHECK(!onlyCreated && onlyCreated.Error() == ErrorCode::CorruptData);
            CHECK(!sourcedCreated && sourcedCreated.Error() == ErrorCode::CorruptData);
        }

        BodyShapeElement placed = BodyShapeElement::CookedHeightfield(cooked);
        placed.center = Vec3d(0.0, 0.0, PlacedLift);
        BodyShapeElement turned = BodyShapeElement::CookedHeightfield(cooked);
        turned.rotation = Quatd(0.0, 0.0, QuarterTurnSine, QuarterTurnSine);
        const BodyShapeElement invalid[InvalidKinds] = {placed, turned};
        for (const BodyShapeElement& element : invalid) {
            const BodyShapeElement alone[] = {element};
            auto created = scene.TryAdd(alone, Vec3d(0.0, -Spacing, 0.0));
            CHECK(!created && created.Error() == ErrorCode::InvalidArgument);
        }

        // 손상 byte 종류마다 쿠킹 형상만·소스와 함께 두 body, 변환이 있는 원소마다 하나다.
        CHECK(logs.Pumped().rejections == CorruptKinds * 2 + InvalidKinds);
        CHECK(logs.Pumped().mismatches == 0);

        // 데이터 바꾸기(두 body 모두 원점 — 같은 지형이다).
        FieldScene replaceScene;
        REQUIRE(replaceScene.scene);
        const BodyShapeElement only[] = {BodyShapeElement::CookedHeightfield(cooked)};
        BodyShapeElement withSource = BodyShapeElement::Heightfield(field);
        withSource.cooked = cooked;
        const BodyShapeElement sourced[] = {withSource};
        const PhysicsBodyHandle onlyBody = replaceScene.Add(only);
        const PhysicsBodyHandle sourcedBody = replaceScene.Add(sourced);
        REQUIRE(!onlyBody.IsNull() && !sourcedBody.IsNull());
        auto onlyReplaced =
            replaceScene.scene->ReplaceHeightfield(onlyBody, ObjectHandle{}, 0, MakeField());
        if constexpr (RuntimeShapes) {
            CHECK(!onlyReplaced && onlyReplaced.Error() == ErrorCode::InvalidArgument);
        } else {
            CHECK(!onlyReplaced && onlyReplaced.Error() == ErrorCode::Unsupported);
        }

        CHECK(MatchesExpected(replaceScene, FieldBase, 1.0));
        replaceScene.scene->DestroyBody(onlyBody);
        auto sourcedReplaced = replaceScene.scene->ReplaceHeightfield(sourcedBody, ObjectHandle{},
                                                                      0, MakeField(RaisedBase));
        CHECK(static_cast<bool>(sourcedReplaced) == RuntimeShapes);
        CHECK(MatchesExpected(replaceScene, RuntimeShapes ? RaisedBase : FieldBase, 1.0));
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

// 표면 꺼내기: 쿠킹 형상만 가진 원소의 삼각형은 소스 표면과 수가 같고(구멍 칸이 빠진다) 무게
// 중심이 소스 삼각형과 맞으며 모두 위를 본다. 형식이 다르면 소스를 함께 가진 원소는 개발
// 구성에서 소스 표면 그대로이고 Release에서 거부되며, 쿠킹 형상만 가진 원소는 거부된다(배열은
// 그대로다).
TEST(PhysicsHeightfieldCook_SurfaceMatchesSource) {
    const uint64 baseline = physics::JoltLiveAllocations();
    {
        SystemAllocator allocator;
        const SharedPtr<HeightfieldData> field = MakeField();
        REQUIRE(field);
        const SharedPtr<CookedShape> cooked = CookField(*field);
        REQUIRE(cooked);
        const PhysicsSettings settings = SceneSettings();

        Array<Vec3d> sourceVertices(allocator);
        Array<uint32> sourceIndices(allocator);
        REQUIRE(ExtractBodyElementSurface(BodyShapeElement::Heightfield(field), settings,
                                          sourceVertices, sourceIndices));
        Array<Vec3d> cookedVertices(allocator);
        Array<uint32> cookedIndices(allocator);
        REQUIRE(ExtractBodyElementSurface(BodyShapeElement::CookedHeightfield(cooked), settings,
                                          cookedVertices, cookedIndices));
        const usize cells = static_cast<usize>(FieldSamples - 1) * (FieldSamples - 1);
        const usize holes = static_cast<usize>(HoleLastCell - HoleFirstCell + 1) *
                            (HoleLastCell - HoleFirstCell + 1);
        CHECK(sourceIndices.Size() == IndicesPerCell * (cells - holes));
        CHECK(cookedIndices.Size() == sourceIndices.Size());
        CHECK(AllFaceUp(sourceVertices, sourceIndices));
        CHECK(AllFaceUp(cookedVertices, cookedIndices));
        CHECK(SameTriangles(sourceVertices, sourceIndices, cookedVertices, cookedIndices));

        const SharedPtr<CookedShape> stale = CopyCooked(*cooked);
        REQUIRE(stale);
        ++stale->format.schema;
        BodyShapeElement withSource = BodyShapeElement::Heightfield(field);
        withSource.cooked = stale;
        Array<Vec3d> fallbackVertices(allocator);
        Array<uint32> fallbackIndices(allocator);
        auto fallback =
            ExtractBodyElementSurface(withSource, settings, fallbackVertices, fallbackIndices);
        if constexpr (RuntimeShapes) {
            REQUIRE(fallback);
            CHECK(fallbackVertices.Size() == sourceVertices.Size());
            CHECK(fallbackIndices.Size() == sourceIndices.Size());
            CHECK(SameTriangles(sourceVertices, sourceIndices, fallbackVertices, fallbackIndices));
        } else {
            CHECK(!fallback && fallback.Error() == ErrorCode::Unsupported);
        }

        const usize before = cookedVertices.Size();
        auto rejected = ExtractBodyElementSurface(BodyShapeElement::CookedHeightfield(stale),
                                                  settings, cookedVertices, cookedIndices);
        CHECK(!rejected && rejected.Error() == ErrorCode::Unsupported);
        CHECK(cookedVertices.Size() == before);
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

// 격자 변형: 가장 작은 격자(표본 2 — 라이브러리가 3으로 늘린 표본은 충돌하지 않는다), 구멍 없는
// 격자(구멍 번호 없음), 칸 재질이 빈 격자(모든 칸 슬롯 0)마다 쿠킹 형상의 표면이 소스 표면과 같고
// 장면 hit도 같다. 처음부터 비균일 scale·거울 scale로 만든 body도 소스 body와 만들기 성패와
// hit가 같다.
TEST(PhysicsHeightfieldCook_Variants) {
    const uint64 baseline = physics::JoltLiveAllocations();
    {
        SystemAllocator allocator;
        const PhysicsSettings settings = SceneSettings();
        const SharedPtr<HeightfieldData> fields[] = {
            MakeField(FieldBase, SmallestSamples, false, true),
            MakeField(FieldBase, FieldSamples, false, true),
            MakeField(FieldBase, FieldSamples, true, false)};
        for (const SharedPtr<HeightfieldData>& field : fields) {
            REQUIRE(field);
            const SharedPtr<CookedShape> cooked = CookField(*field);
            REQUIRE(cooked);

            Array<Vec3d> sourceVertices(allocator);
            Array<uint32> sourceIndices(allocator);
            REQUIRE(ExtractBodyElementSurface(BodyShapeElement::Heightfield(field), settings,
                                              sourceVertices, sourceIndices));
            Array<Vec3d> cookedVertices(allocator);
            Array<uint32> cookedIndices(allocator);
            REQUIRE(ExtractBodyElementSurface(BodyShapeElement::CookedHeightfield(cooked), settings,
                                              cookedVertices, cookedIndices));
            const usize cells =
                static_cast<usize>(field->sampleCount - 1) * (field->sampleCount - 1);
            CHECK(sourceIndices.Size() == IndicesPerCell * cells);
            CHECK(cookedIndices.Size() == sourceIndices.Size());
            CHECK(AllFaceUp(cookedVertices, cookedIndices));
            CHECK(SameTriangles(sourceVertices, sourceIndices, cookedVertices, cookedIndices));

            FieldScene sourceScene;
            FieldScene cookedScene;
            REQUIRE(sourceScene.scene && cookedScene.scene);
            const BodyShapeElement sourced[] = {BodyShapeElement::Heightfield(field)};
            const BodyShapeElement only[] = {BodyShapeElement::CookedHeightfield(cooked)};
            sourceScene.Add(sourced);
            cookedScene.Add(only);
            CHECK(SameGround(sourceScene, cookedScene));
        }

        const SharedPtr<HeightfieldData> field = MakeField();
        REQUIRE(field);
        const SharedPtr<CookedShape> cooked = CookField(*field);
        REQUIRE(cooked);
        const Vec3d scales[] = {Vec3d(StretchX, SquashY, DoubleZ), Vec3d(MirrorX, 1.0, 1.0)};
        for (const Vec3d& scale : scales) {
            FieldScene sourceScene;
            FieldScene cookedScene;
            REQUIRE(sourceScene.scene && cookedScene.scene);
            const BodyShapeElement sourced[] = {BodyShapeElement::Heightfield(field)};
            const BodyShapeElement only[] = {BodyShapeElement::CookedHeightfield(cooked)};
            // 거울 body는 탐침 범위(양의 x)를 덮게 격자 폭만큼 옮긴다.
            const Vec3d at(scale.x < 0.0 ? (FieldSamples - 1) * FieldSpacing : 0.0, 0.0, 0.0);
            auto sourceCreated = sourceScene.TryAdd(sourced, at, BodyMotion::Static, scale);
            auto cookedCreated = cookedScene.TryAdd(only, at, BodyMotion::Static, scale);
            CHECK(static_cast<bool>(sourceCreated) == static_cast<bool>(cookedCreated));
            if (sourceCreated && cookedCreated) {
                CHECK(SameGround(sourceScene, cookedScene));
            }
        }
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

} // namespace physics_heightfield_cook_tests_file
