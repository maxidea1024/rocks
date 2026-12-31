#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <ReflectionTestFixtures/PropertyBagFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ValidateFixture.generated.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldNotifications.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include "GraphTestSupport.h"

// 클래스 기본값 되돌리기 시험이다(Docs/Design/RuntimeClassMetadata.ko.md 'A5b2 decode 명세',
// fixture ReflectionTestFixtures/ClassDefaultsFixture.h): 단일 값 각
// 종류(상속·EditorOnly·bitfield·Text· Name None·참조 null·InstancedStruct)를 되돌리면 그래프 저장이
// 레코드와 byte가 같음, NaN payload· -0.0 비트 그대로, struct 통째(비Atomic·Atomic·두 단계)와 멤버,
// Optional 단일 값·Optional<struct> (기준 set·unset), struct 안 bitfield, non-null ClassRef 기본값,
// ReadOnly 거부(아무것도 쓰지 않음), 1차 범위 밖(컨테이너·그것을 품은 struct)·원소 경로·Atomic
// 멤버·Transient·빈 경로·레코드 없는 타입의 오류, 계획의 연산 목록, 계획 할당 실패. 다른 객체
// Record를 기준으로 하는 PlanRevertTo(Docs/Design/Prefab 13.8.2절 — 컨테이너·key·참조 resolver)도
// 여기서 본다. PropertyBag 필드는 클래스 기본값이면 ClearPropertyBag으로 비우고(리플렉션 B9n4a),
// 다른 객체의 비지 않은 묶음이 기준이면 서술과 멤버를 재생한다(B9n5). 검증 hook이 있는 struct는
// 상자 하나에 재생하고 한 번 검증한다(B9n6).
using namespace rocks;
namespace class_defaults_revert_tests_file {

using reflection_fixture::DefaultsAbstractBase;
using reflection_fixture::DefaultsCounter;
using reflection_fixture::DefaultsHolder;
using reflection_fixture::DefaultsKindPick;
using reflection_fixture::DefaultsMode;
using reflection_fixture::DefaultsRevert;
using reflection_fixture::PropertyBagHolder;
using reflection_fixture::PropertyBagWeakPoint;
using reflection_fixture::ValidHolder;
using reflection_fixture::ValidRange;

namespace {

// -0.0(double)의 비트다.
constexpr uint64 NegativeZeroBits = uint64{1} << 63;
// 되돌리기 시험 묶음의 Count 서술 id다.
constexpr Guid RevertBagCountId{0x52564247, 1};
// 묶음 기준 시험의 나머지 서술 id다.
constexpr Guid RevertBagLabelId{0x52564247, 2};
constexpr Guid RevertBagSpeedsId{0x52564247, 3};
constexpr Guid RevertBagMarksId{0x52564247, 4};
constexpr Guid RevertBagCostsId{0x52564247, 5};
constexpr Guid RevertBagTargetId{0x52564247, 6};
constexpr Guid RevertBagPointId{0x52564247, 7};
constexpr Guid RevertBagRangeId{0x52564247, 8};
constexpr Guid RevertBagOldId{0x52564247, 9};
// 기준 묶음의 값이다(범위는 low를 먼저 쓰면 중간 값이 hook을 어긴다 — 마지막에만 검증한다).
constexpr int32 RevertBagCount = 12;
constexpr int32 RevertBagPointValue = 34;
constexpr int32 RevertBagRangeLow = 5;
constexpr int32 RevertBagRangeHigh = 10;
constexpr int32 RevertBagOldCount = 99;
constexpr const char* RevertBagLabel = "a baseline label long enough to live on the heap";

struct RevertFixture {
    explicit RevertFixture(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    ~RevertFixture() noexcept {
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    TypeLease Lease(TypeId type) noexcept {
        auto acquired = types.Acquire(type);
        if (!acquired) {
            platform::Fatal("test type lease failed");
        }

        return Move(acquired.Value());
    }

    // type 스키마로 해석한 경로다(해석 실패는 시험 오류).
    PropertyPathBuffer Path(TypeId type, StringView text) noexcept {
        const TypeLease lease = Lease(type);
        PropertyPathBuffer path;
        if (!ParsePropertyPath(lease, text, path)) {
            platform::Fatal("test path parse failed");
        }

        return path;
    }

    TypeRegistry types;
    ModuleRegistration registration;
};

// 노드 하나짜리 저장 그래프의 노드 Record다(NodeTable을 건너뛴다 — GraphTestSupport.h).
Span<const uint8> NodeRecord(Span<const uint8> graph) noexcept {
    return test::graph::NodeRecordAt(graph, 0);
}

// 객체 하나를 기본 정책(전부 — 기준 없음)으로 저장한 그래프다.
Array<uint8> SaveAll(Allocator& allocator, ObjectRegistry& objects, ObjectHandle handle) noexcept {
    auto saved = SaveObjectGraph(allocator, objects, objects.OwnerAccess(), handle, {});
    if (!saved) {
        platform::Fatal("test graph save failed");
    }

    return Move(saved.Value());
}

// 객체의 네이티브 값을 바로 읽고 고친다(edit에 T&).
template <class T, class Edit>
void EditNative(ObjectRegistry& objects, ObjectHandle handle, Edit&& edit) noexcept {
    auto borrowed = objects.Resolve<T>(objects.OwnerAccess(), handle);
    REQUIRE(borrowed);
    auto value = borrowed.Value().Get();
    REQUIRE(value);
    edit(*value.Value());
}

// 그 객체의 저장 Record가 클래스 기본값 editor 레코드와 byte가 같은지다.
bool MatchesDefaults(Allocator& allocator, RevertFixture& fixture, ObjectRegistry& objects,
                     ObjectHandle handle, TypeId type) noexcept {
    const TypeLease lease = fixture.Lease(type);
    auto defaults = AcquireClassDefaults(lease, allocator);
    if (!defaults) {
        return false;
    }

    const Array<uint8> graph = SaveAll(allocator, objects, handle);
    return test::graph::SameBytes(defaults.Value()->Record(ClassDefaultsConfiguration::Editor),
                                  NodeRecord(graph.View()));
}

Result<void> Revert(Allocator& allocator, RevertFixture& fixture, ObjectRegistry& objects,
                    ObjectHandle handle, TypeId type, StringView text) noexcept {
    const PropertyPathBuffer path = fixture.Path(type, text);
    return RevertToDefault(objects, objects.OwnerAccess(), handle, path, allocator);
}

// 기준 Record에서 path(필드 ID 사슬)의 값을 찾아 PlanRevertTo + ApplyRevert로 되돌린다(key가 있으면
// 마지막 단계를 그 key 단계로).
Result<void> RevertTo(Allocator& allocator, ObjectRegistry& objects, ObjectHandle handle,
                      Span<const uint8> record, Span<const Guid> fields,
                      RevertReferenceResolver resolve = nullptr, void* user = nullptr,
                      const PathKey* key = nullptr) noexcept {
    RecordUnit unit;
    bool found = false;
    if (auto read = FindRecordUnit(allocator, record, fields, unit, found); !read) {
        return read;
    }

    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < fields.Size(); ++index) {
        steps[index] = PathStep{fields[index]};
    }

    if (key != nullptr) {
        steps[fields.Size() - 1].selector = PathSelector::Key;
    }

    const PropertyPath path{Span<const PathStep>(steps, fields.Size()),
                            key != nullptr ? Span<const PathKey>(key, 1) : Span<const PathKey>()};
    RevertPlan plan(allocator);
    const RevertBaseline baseline{unit.wireType, unit.payload, resolve, user};
    if (auto planned =
            PlanRevertTo(objects, objects.OwnerAccess(), handle, path, baseline, allocator, plan);
        !planned) {
        return planned;
    }

    return ApplyRevert(objects, objects.OwnerAccess(), plan);
}

// 참조 번호 1을 user가 가리키는 handle로 푸는 resolver다(그 밖의 번호는 CorruptData).
Result<ObjectHandle> ResolveFirst(void* user, uint32 local) noexcept {
    if (local != 1) {
        return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    }

    return Result<ObjectHandle>::Success(*static_cast<const ObjectHandle*>(user));
}

// int32 key의 PathKey 정규형 byte(I64 little-endian)다.
struct Int32Key {
    explicit Int32Key(int32 value) noexcept {
        const uint64 bits = static_cast<uint64>(static_cast<int64>(value));
        for (usize index = 0; index < sizeof(bytes); ++index) {
            bytes[index] = static_cast<uint8>(bits >> (index * 8));
        }
    }

    PathKey Key() const noexcept {
        return PathKey{ValueKind::Int32, Span<const uint8>(bytes, sizeof(bytes))};
    }

    uint8 bytes[sizeof(int64)]{};
};

// 서술 하나를 목록 끝에 넣는다.
void PushBagDesc(Array<PropertyBagPropertyDesc>& descs, Allocator& allocator, Guid id,
                 StringView name, PropertyBagPropertyType type, TypeId typeId = TypeId{},
                 PropertyBagContainerType container = PropertyBagContainerType::None,
                 PropertyBagPropertyType keyType = PropertyBagPropertyType::None) noexcept {
    PropertyBagPropertyDesc desc(allocator);
    desc.id = id;
    desc.valueType = type;
    desc.valueTypeId = typeId;
    desc.container = container;
    desc.keyType = keyType;
    REQUIRE(desc.name.TryAssign(name));
    REQUIRE(descs.TryPushBack(Move(desc)));
}

FieldValue BagInt32(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

// 기준 묶음이다: 수·문자열·배열·Set·Map·weak Object·weak 멤버 struct·검증 hook struct. weak 둘은
// target을 가리킨다.
void FillBaselineBag(TypeRegistry& types, Allocator& allocator, PropertyBag& bag,
                     ObjectHandle target) noexcept {
    Array<PropertyBagPropertyDesc> descs(allocator);
    PushBagDesc(descs, allocator, RevertBagCountId, "Count", PropertyBagPropertyType::Int32);
    PushBagDesc(descs, allocator, RevertBagLabelId, "Label", PropertyBagPropertyType::String);
    PushBagDesc(descs, allocator, RevertBagSpeedsId, "Speeds", PropertyBagPropertyType::Int32,
                TypeId{}, PropertyBagContainerType::Array);
    PushBagDesc(descs, allocator, RevertBagMarksId, "Marks", PropertyBagPropertyType::Int32,
                TypeId{}, PropertyBagContainerType::Set);
    PushBagDesc(descs, allocator, RevertBagCostsId, "Costs", PropertyBagPropertyType::Int32,
                TypeId{}, PropertyBagContainerType::Map, PropertyBagPropertyType::Int32);
    PushBagDesc(descs, allocator, RevertBagTargetId, "Target", PropertyBagPropertyType::Object,
                TypeIdOf<PropertyBagHolder>());
    PushBagDesc(descs, allocator, RevertBagPointId, "Point", PropertyBagPropertyType::Struct,
                TypeIdOf<PropertyBagWeakPoint>());
    PushBagDesc(descs, allocator, RevertBagRangeId, "Range", PropertyBagPropertyType::Struct,
                TypeIdOf<ValidRange>());
    REQUIRE(bag.AddProperties(types, allocator, descs.View()));
    REQUIRE(bag.SetInt64("Count", RevertBagCount));
    REQUIRE(bag.SetString("Label", RevertBagLabel));
    auto speeds = bag.GetMutableArray("Speeds");
    auto marks = bag.GetMutableSet("Marks");
    auto costs = bag.GetMutableMap("Costs");
    REQUIRE(speeds && marks && costs);
    for (int32 number = 1; number <= 3; ++number) {
        REQUIRE(speeds.Value().AddValue(BagInt32(allocator, number)));
        REQUIRE(marks.Value().Add(BagInt32(allocator, number)));
        REQUIRE(costs.Value().Set(BagInt32(allocator, number), BagInt32(allocator, number * 10)));
    }

    FieldValue weak(allocator);
    weak.kind = ValueKind::WeakObjectReference;
    weak.reference = target;
    REQUIRE(bag.SetValue("Target", weak));
    PropertyBagWeakPoint point;
    point.target = WeakObjectRef<Object>(target);
    point.value = RevertBagPointValue;
    REQUIRE(bag.SetStruct("Point", TypeIdOf<PropertyBagWeakPoint>(), &point));
    ValidRange range;
    range.low = RevertBagRangeLow;
    range.high = RevertBagRangeHigh;
    REQUIRE(bag.SetStruct("Range", TypeIdOf<ValidRange>(), &range));
}

// 되돌리기 전의 다른 묶음이다: 같은 id의 다른 값과 기준에 없는 서술.
void FillOldBag(TypeRegistry& types, Allocator& allocator, PropertyBag& bag) noexcept {
    Array<PropertyBagPropertyDesc> descs(allocator);
    PushBagDesc(descs, allocator, RevertBagOldId, "Old", PropertyBagPropertyType::String);
    PushBagDesc(descs, allocator, RevertBagCountId, "Count", PropertyBagPropertyType::Int32);
    REQUIRE(bag.AddProperties(types, allocator, descs.View()));
    REQUIRE(bag.SetInt64("Count", RevertBagOldCount));
    REQUIRE(bag.SetString("Old", RevertBagLabel));
}

// Count 멤버의 값이다(없으면 -1).
int64 BagCountOf(const PropertyBag& bag) noexcept {
    auto count = bag.GetInt64("Count");
    return count ? count.Value() : -1;
}

RootRef<PropertyBagHolder> NewRevertBagHolder(ObjectRegistry& objects) noexcept {
    auto made =
        objects.NewObject<PropertyBagHolder>(objects.OwnerAccess(), TypeIdOf<PropertyBagHolder>());
    if (!made) {
        platform::Fatal("test object creation failed");
    }

    return Move(made.Value());
}

} // namespace

// 단일 값 각 종류(상속 필드·EditorOnly 필드·bitfield·enum·String·Optional 단일 값 set 기준·
// non-null로 바꾼 ClassRef·Text·Name None·강한·weak·Soft null·InstancedStruct)와 struct
// 통째(비Atomic·Atomic·두 단계·EditorOnly struct)를 되돌리면 그래프 저장 Record가 레코드와 byte가
// 같다. precise(-0.0)는 부호 비트까지 돌아온다.
TEST(ClassDefaultsRevert_SingleValuesAndStructs) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 1});
        const TypeId type = TypeIdOf<DefaultsHolder>();
        auto created = objects.NewObject<DefaultsHolder>(objects.OwnerAccess(), type);
        REQUIRE(created);
        const ObjectHandle handle = created.Value().Handle();
        EditNative<DefaultsHolder>(objects, handle, [](DefaultsHolder& holder) noexcept {
            holder.baseValue = 100;
            holder.count = -5;
            holder.scale = 0.25f;
            holder.precise = 0.0;
            holder.enabled = false;
            holder.mode = DefaultsMode::Third;
            CHECK(holder.label.TryAssign("changed"));
            holder.point.x = 30;
#if ROCKS_WITH_EDITOR_DATA
            holder.point.note = 40;
#endif
            holder.pair.u = 70;
            holder.nest.inner.y = 9.0f;
            holder.nest.depth = 20;
            holder.maybe.Reset();
            holder.kind = ClassRef<DefaultsAbstractBase>::Of<DefaultsHolder>();
#if ROCKS_WITH_EDITOR_DATA
            holder.editorValue = 110;
            holder.editorPoint.x = 33;
#endif
            holder.lit = 0;
            holder.dim = 1;
        });
        CHECK(!MatchesDefaults(allocator, fixture, objects, handle, type));
        // EditorOnly 필드(editorValue·editorPoint)는 에디터 데이터가 있는 조합에만 있다.
        const StringView paths[] = {"baseValue",   "count",      "scale",   "precise", "enabled",
                                    "mode",        "label",      "point",   "pair",    "nest",
                                    "maybe",       "caption",    "payload", "tag",     "kind",
                                    "link",        "weak",       "soft",    "lit",     "dim",
#if ROCKS_WITH_EDITOR_DATA
                                    "editorValue", "editorPoint"
#endif
        };
        for (StringView text : paths) {
            CHECK(Revert(allocator, fixture, objects, handle, type, text));
        }

        CHECK(MatchesDefaults(allocator, fixture, objects, handle, type));
        EditNative<DefaultsHolder>(objects, handle, [](DefaultsHolder& holder) noexcept {
            CHECK(platform::BitCast<uint64>(holder.precise) == NegativeZeroBits);
            CHECK(holder.maybe.HasValue() && holder.maybe.Value() == 9);
            CHECK(holder.kind.IsNull());
        });
        // 멤버 경로(두 단계 사슬 끝·EditorOnly 멤버)도 그 멤버만 되돌린다.
        EditNative<DefaultsHolder>(objects, handle, [](DefaultsHolder& holder) noexcept {
            holder.nest.inner.x = 50;
            holder.nest.depth = 21;
#if ROCKS_WITH_EDITOR_DATA
            holder.point.note = 41;
#endif
        });
        CHECK(Revert(allocator, fixture, objects, handle, type, "nest.inner.x"));
#if ROCKS_WITH_EDITOR_DATA
        CHECK(Revert(allocator, fixture, objects, handle, type, "point.note"));
#endif
        EditNative<DefaultsHolder>(objects, handle, [](DefaultsHolder& holder) noexcept {
            CHECK(holder.nest.inner.x == 3);
            CHECK(holder.nest.depth == 21);
#if ROCKS_WITH_EDITOR_DATA
            CHECK(holder.point.note == 4);
#endif
        });
        created.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// NaN payload(float)와 -0.0(double)은 비트 그대로 돌아온다(텍스트 왕복이 아니다). Optional<struct>:
// 기준 set(preview — x 13)은 unset이든 다른 값이든 기본 값 + 멤버로, 기준 unset(absent)은
// unset으로, Optional 단일 값 기준 unset(none)은 unset으로. struct 안 bitfield는 struct 통째와
// 멤버 하나로.
TEST(ClassDefaultsRevert_BitsOptionalsAndBitfields) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 2});
        const TypeId type = TypeIdOf<DefaultsRevert>();
        auto created = objects.NewObject<DefaultsRevert>(objects.OwnerAccess(), type);
        REQUIRE(created);
        const ObjectHandle handle = created.Value().Handle();
        EditNative<DefaultsRevert>(objects, handle, [](DefaultsRevert& value) noexcept {
            value.quiet = 1.0f;
            value.negative = 0.0;
            value.preview.Reset();
            value.absent.Emplace();
            value.absent.Value().y = 7.0f;
            value.none = Optional<int32>(5);
            value.bits.on = 0;
            value.bits.off = 1;
            value.bits.level = 0;
        });
        const StringView paths[] = {"quiet", "negative", "preview", "absent", "none", "bits"};
        for (StringView text : paths) {
            CHECK(Revert(allocator, fixture, objects, handle, type, text));
        }

        CHECK(MatchesDefaults(allocator, fixture, objects, handle, type));
        EditNative<DefaultsRevert>(objects, handle, [](DefaultsRevert& value) noexcept {
            CHECK(platform::BitCast<uint32>(value.quiet) == DefaultsRevert::QuietPayloadBits);
            CHECK(platform::BitCast<uint64>(value.negative) == NegativeZeroBits);
            CHECK(value.preview.HasValue() && value.preview.Value().x == 13);
            CHECK(!value.absent.HasValue());
            CHECK(!value.none.HasValue());
            CHECK(value.bits.on == 1 && value.bits.off == 0 && value.bits.level == 6);
            // set인 기준 위의 다른 값도 기본 값으로 바뀐다(이미 set이어도 Emplace가 기본 값).
            value.preview.Value().x = 99;
#if ROCKS_WITH_EDITOR_DATA
            value.preview.Value().note = 98;
#endif
            value.bits.off = 1;
            value.bits.level = 60;
        });
        CHECK(Revert(allocator, fixture, objects, handle, type, "preview"));
        CHECK(Revert(allocator, fixture, objects, handle, type, "bits.off"));
        EditNative<DefaultsRevert>(objects, handle, [](DefaultsRevert& value) noexcept {
            CHECK(value.preview.Value().x == 13);
#if ROCKS_WITH_EDITOR_DATA
            CHECK(value.preview.Value().note == 4);
#endif
            CHECK(value.bits.off == 0 && value.bits.level == 60);
        });
        created.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 다른 객체 Record를 기준으로 되돌린다(PlanRevertTo — 13.8.2절): 단일 값·struct·Optional·배열·
// Set·Map 통째(삽입 순서), Map key 있음(쓰기)·없음(지우기)·Set key 넣기, 참조는 resolver가 푼다
// (resolver 없으면 InvalidArgument). 정적 배열은 Unsupported. 실패한 계획은 아무것도 쓰지 않는다.
TEST(ClassDefaults_PlanRevertToBaselineRecord) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 9});
        const TypeId type = TypeIdOf<DefaultsHolder>();
        auto source = objects.NewObject<DefaultsHolder>(objects.OwnerAccess(), type);
        REQUIRE(source);
        auto target = objects.NewObject<DefaultsHolder>(objects.OwnerAccess(), type);
        REQUIRE(target);
        auto pointee = objects.NewObject<DefaultsHolder>(objects.OwnerAccess(), type);
        REQUIRE(pointee);
        const ObjectHandle sourceHandle = source.Value().Handle();
        const ObjectHandle targetHandle = target.Value().Handle();
        ObjectHandle pointeeHandle = pointee.Value().Handle();
        EditNative<DefaultsHolder>(objects, sourceHandle, [&](DefaultsHolder& value) noexcept {
            value.count = 77;
            value.point.x = 31;
            value.maybe = Optional<int32>(12);
            const int32 elements[] = {5, 6, 7};
            for (const int32 element : elements) {
                CHECK(value.values.TryPushBack(element));
            }

            CHECK(value.table.Insert(2, 20).IsOk());
            CHECK(value.table.Insert(1, 10).IsOk());
            CHECK(value.tags.Add(4).IsOk());
            CHECK(value.tags.Add(3).IsOk());
            value.fixed[0] = 9;
            CHECK(objects.SetReference(objects.OwnerAccess(), sourceHandle, value.link,
                                       sourceHandle));
        });
        EditNative<DefaultsHolder>(objects, targetHandle, [](DefaultsHolder& value) noexcept {
            CHECK(value.values.TryPushBack(1));
            CHECK(value.table.Insert(9, 9).IsOk());
            CHECK(value.table.Insert(1, 5).IsOk());
            CHECK(value.tags.Add(8).IsOk());
            value.maybe.Reset();
        });
        const Array<uint8> graph = SaveAll(allocator, objects, sourceHandle);
        const Span<const uint8> record = NodeRecord(graph.View());
        const TypeLease lease = fixture.Lease(type);
        auto field = [&](StringView text) noexcept {
            const PropertyPathBuffer path = fixture.Path(type, text);
            return path.steps[0].fieldId;
        };

        // 단일 값·struct 통째·멤버·Optional.
        const Guid count[] = {field("count")};
        const Guid point[] = {field("point")};
        const Guid maybe[] = {field("maybe")};
        CHECK(RevertTo(allocator, objects, targetHandle, record, count));
        CHECK(RevertTo(allocator, objects, targetHandle, record, point));
        CHECK(RevertTo(allocator, objects, targetHandle, record, maybe));
        // key 단계: table[9]는 기준에 없어 지우고, table[2]는 넣고, tags[3]은 넣는다.
        const Guid table[] = {field("table")};
        const Guid tags[] = {field("tags")};
        const Int32Key nine(9);
        const Int32Key two(2);
        const Int32Key three(3);
        const PathKey nineKey = nine.Key();
        const PathKey twoKey = two.Key();
        const PathKey threeKey = three.Key();
        CHECK(
            RevertTo(allocator, objects, targetHandle, record, table, nullptr, nullptr, &nineKey));
        CHECK(
            RevertTo(allocator, objects, targetHandle, record, table, nullptr, nullptr, &nineKey));
        CHECK(RevertTo(allocator, objects, targetHandle, record, table, nullptr, nullptr, &twoKey));
        CHECK(
            RevertTo(allocator, objects, targetHandle, record, tags, nullptr, nullptr, &threeKey));
        EditNative<DefaultsHolder>(objects, targetHandle, [](DefaultsHolder& value) noexcept {
            CHECK(value.count == 77);
            CHECK(value.point.x == 31);
            CHECK(value.maybe.HasValue() && value.maybe.Value() == 12);
            CHECK(!value.table.Contains(9));
            CHECK(value.table.Count() == 2);
            const int32* second = value.table.Find(2);
            CHECK(second != nullptr && *second == 20);
            const int32* first = value.table.Find(1);
            CHECK(first != nullptr && *first == 5);
            CHECK(value.tags.Contains(3) && value.tags.Contains(8));
        });
        // 컨테이너 통째: 배열·Set·Map은 기준과 같은 원소·삽입 순서다.
        const Guid values[] = {field("values")};
        CHECK(RevertTo(allocator, objects, targetHandle, record, values));
        CHECK(RevertTo(allocator, objects, targetHandle, record, table));
        CHECK(RevertTo(allocator, objects, targetHandle, record, tags));
        EditNative<DefaultsHolder>(objects, targetHandle, [](DefaultsHolder& value) noexcept {
            REQUIRE(value.values.Size() == 3);
            CHECK(value.values[0] == 5 && value.values[1] == 6 && value.values[2] == 7);
            int32 keys[2] = {};
            int32 mapped[2] = {};
            usize index = 0;
            value.table.ForEach([&](const int32& key, const int32& entry) noexcept {
                if (index < 2) {
                    keys[index] = key;
                    mapped[index] = entry;
                }

                ++index;
            });
            CHECK(index == 2 && keys[0] == 2 && mapped[0] == 20 && keys[1] == 1 && mapped[1] == 10);
            int32 elements[2] = {};
            usize count = 0;
            value.tags.ForEach([&](const int32& element) noexcept {
                if (count < 2) {
                    elements[count] = element;
                }

                ++count;
            });
            CHECK(count == 2 && elements[0] == 4 && elements[1] == 3);
        });
        // 참조: resolver 없으면 0 아닌 번호를 받지 않는다(아무것도 쓰지 않는다), 있으면 그 handle.
        const Guid link[] = {field("link")};
        auto unresolved = RevertTo(allocator, objects, targetHandle, record, link);
        REQUIRE(!unresolved);
        CHECK(unresolved.Error() == ErrorCode::InvalidArgument);
        CHECK(RevertTo(allocator, objects, targetHandle, record, link, &ResolveFirst,
                       &pointeeHandle));
        EditNative<DefaultsHolder>(objects, targetHandle, [&](DefaultsHolder& value) noexcept {
            CHECK(value.link.Handle() == pointeeHandle);
        });
        // 정적 배열은 재생하지 않는다.
        const Guid fixed[] = {field("fixed")};
        auto staticArray = RevertTo(allocator, objects, targetHandle, record, fixed);
        REQUIRE(!staticArray);
        CHECK(staticArray.Error() == ErrorCode::Unsupported);
        EditNative<DefaultsHolder>(objects, targetHandle, [](DefaultsHolder& value) noexcept {
            CHECK(value.fixed[0] == 1);
        });
        // 클래스 기본값 되돌리기는 컨테이너를 지금처럼 Unsupported로 둔다.
        const PropertyPathBuffer valuesPath = fixture.Path(type, "values");
        auto classDefault =
            RevertToDefault(objects, objects.OwnerAccess(), targetHandle, valuesPath, allocator);
        REQUIRE(!classDefault);
        CHECK(classDefault.Error() == ErrorCode::Unsupported);
        (void)lease;
        source.Value().Reset();
        target.Value().Reset();
        pointee.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 강한 참조 멤버(anchor)와 배열 멤버(items)를 함께 담은 비Atomic struct를 기준 Record로 통째
// 되돌린다: 컨테이너 재생은 items 자리만 상자에 담아 게시하므로 강한 참조가 상자 복사를 막지 않는다
// (Docs/Design/Prefab/10-Pf4Override.ko.md 13.8.2절 개정 24). 기준의 null 참조는 null로 쓴다.
TEST(ClassDefaults_PlanRevertToStructWithReferenceAndArray) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 10});
        const TypeId type = TypeIdOf<DefaultsRevert>();
        auto source = objects.NewObject<DefaultsRevert>(objects.OwnerAccess(), type);
        REQUIRE(source);
        auto target = objects.NewObject<DefaultsRevert>(objects.OwnerAccess(), type);
        REQUIRE(target);
        const ObjectHandle sourceHandle = source.Value().Handle();
        const ObjectHandle targetHandle = target.Value().Handle();
        EditNative<DefaultsRevert>(objects, sourceHandle, [](DefaultsRevert& value) noexcept {
            value.bag.size = 4;
            CHECK(value.bag.items.TryPushBack(8));
            CHECK(value.bag.items.TryPushBack(9));
        });
        EditNative<DefaultsRevert>(objects, targetHandle, [&](DefaultsRevert& value) noexcept {
            value.bag.size = 5;
            CHECK(value.bag.items.TryPushBack(1));
            CHECK(objects.SetReference(objects.OwnerAccess(), targetHandle, value.bag.anchor,
                                       sourceHandle));
        });
        const Array<uint8> graph = SaveAll(allocator, objects, sourceHandle);
        const Span<const uint8> record = NodeRecord(graph.View());
        const PropertyPathBuffer bagPath = fixture.Path(type, "bag");
        const Guid bag[] = {bagPath.steps[0].fieldId};
        CHECK(RevertTo(allocator, objects, targetHandle, record, bag));
        EditNative<DefaultsRevert>(objects, targetHandle, [](DefaultsRevert& value) noexcept {
            CHECK(value.bag.size == 4);
            REQUIRE(value.bag.items.Size() == 2);
            CHECK(value.bag.items[0] == 8 && value.bag.items[1] == 9);
            CHECK(value.bag.anchor.Handle().IsNull());
        });
        source.Value().Reset();
        target.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// non-null ClassRef 기본값은 지금 등록에서 다시 판정해 돌아온다.
TEST(ClassDefaultsRevert_NonNullClassReference) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 3});
        const TypeId type = TypeIdOf<DefaultsKindPick>();
        auto created = objects.NewObject<DefaultsKindPick>(objects.OwnerAccess(), type);
        REQUIRE(created);
        const ObjectHandle handle = created.Value().Handle();
        EditNative<DefaultsKindPick>(objects, handle, [](DefaultsKindPick& value) noexcept {
            value.pick = ClassRef<DefaultsAbstractBase>();
        });
        CHECK(Revert(allocator, fixture, objects, handle, type, "pick"));
        EditNative<DefaultsKindPick>(objects, handle, [](DefaultsKindPick& value) noexcept {
            CHECK(value.pick.Id() == TypeIdOf<DefaultsHolder>());
        });
        CHECK(MatchesDefaults(allocator, fixture, objects, handle, type));
        created.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 거부(사전 단계 — 아무것도 쓰지 않는다): ReadOnly 필드, ReadOnly 멤버가 있는 struct
// 통째(ReadOnly가 아닌 멤버도 그대로), 1차 범위 밖 컨테이너(Array·Map·Set·정적 배열)와 배열을 품은
// struct 통째 Unsupported. 그 struct의 단일 값 멤버·ReadOnly가 아닌 멤버 경로는 된다. 원소 경로
// Unsupported, Atomic 멤버 경로 InvalidArgument, Transient 필드(레코드에 없음) NotFound, 빈 경로
// InvalidArgument.
TEST(ClassDefaultsRevert_Rejections) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 4});
        const TypeId revertType = TypeIdOf<DefaultsRevert>();
        auto revert = objects.NewObject<DefaultsRevert>(objects.OwnerAccess(), revertType);
        REQUIRE(revert);
        const ObjectHandle revertHandle = revert.Value().Handle();
        EditNative<DefaultsRevert>(objects, revertHandle, [](DefaultsRevert& value) noexcept {
            value.sealed = 30;
            value.guarded.open = 10;
            value.guarded.locked = 20;
            value.bag.size = 5;
            CHECK(value.bag.items.TryPushBack(1));
        });
        const auto refused = [&](StringView text, ErrorCode error) noexcept {
            auto result = Revert(allocator, fixture, objects, revertHandle, revertType, text);
            return !result && result.Error() == error;
        };
        CHECK(refused("sealed", ErrorCode::Unsupported));
        CHECK(refused("guarded", ErrorCode::Unsupported));
        CHECK(refused("guarded.locked", ErrorCode::Unsupported));
        CHECK(refused("bag", ErrorCode::Unsupported));
        CHECK(refused("bag.items", ErrorCode::Unsupported));
        EditNative<DefaultsRevert>(objects, revertHandle, [](DefaultsRevert& value) noexcept {
            CHECK(value.sealed == 30 && value.guarded.open == 10 && value.guarded.locked == 20);
            CHECK(value.bag.size == 5 && value.bag.items.Size() == 1);
        });
        CHECK(Revert(allocator, fixture, objects, revertHandle, revertType, "guarded.open"));
        CHECK(Revert(allocator, fixture, objects, revertHandle, revertType, "bag.size"));
        EditNative<DefaultsRevert>(objects, revertHandle, [](DefaultsRevert& value) noexcept {
            CHECK(value.guarded.open == 1 && value.guarded.locked == 20);
            CHECK(value.bag.size == 1 && value.bag.items.Size() == 1);
        });

        const TypeId holderType = TypeIdOf<DefaultsHolder>();
        auto holder = objects.NewObject<DefaultsHolder>(objects.OwnerAccess(), holderType);
        REQUIRE(holder);
        const ObjectHandle holderHandle = holder.Value().Handle();
        const auto holderRefused = [&](StringView text, ErrorCode error) noexcept {
            auto result = Revert(allocator, fixture, objects, holderHandle, holderType, text);
            return !result && result.Error() == error;
        };
        CHECK(holderRefused("values", ErrorCode::Unsupported));
        CHECK(holderRefused("table", ErrorCode::Unsupported));
        CHECK(holderRefused("tags", ErrorCode::Unsupported));
        CHECK(holderRefused("fixed", ErrorCode::Unsupported));
        CHECK(holderRefused("values[0]", ErrorCode::Unsupported));
        CHECK(holderRefused("fixed[1]", ErrorCode::Unsupported));
        CHECK(holderRefused("pair.u", ErrorCode::InvalidArgument));
        CHECK(holderRefused("scratch", ErrorCode::NotFound));
        const PropertyPathBuffer empty{};
        auto none = RevertToDefault(objects, objects.OwnerAccess(), holderHandle, empty, allocator);
        CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
        holder.Value().Reset();
        revert.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 레코드 없는 타입(비결정 생성자)은 AcquireClassDefaults의 오류와 진단 이유 그대로다.
TEST(ClassDefaultsRevert_TypeWithoutRecord) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 5});
        const TypeId type = TypeIdOf<DefaultsCounter>();
        auto created = objects.NewObject<DefaultsCounter>(objects.OwnerAccess(), type);
        REQUIRE(created);
        const PropertyPathBuffer path = fixture.Path(type, "stable");
        ClassDefaultsDiagnostic why;
        auto result = RevertToDefault(objects, objects.OwnerAccess(), created.Value().Handle(),
                                      path, allocator, nullptr, &why);
        CHECK(!result && result.Error() == ErrorCode::InvalidArgument);
        CHECK(why.reason == ClassDefaultsReason::NonDeterministic);
        created.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// DefaultsPoint 멤버 Write 수다(x·y, 에디터 데이터가 있으면 EditorOnly note까지).
constexpr usize PreviewMemberWrites = ROCKS_WITH_EDITOR_DATA ? 3 : 2;

// 계획은 값을 바꾸지 않고 연산 목록을 만든다: 기준 set인 Optional<struct>는 EmplaceOptional 뒤 멤버
// Write 셋(x·y·EditorOnly note — Editor 레코드), 기준 unset은 ResetOptional 하나, InstancedStruct는
// ClearInstanced, 비Atomic struct는 잎 멤버 Write(경로는 필드 → 멤버). 실패한 계획은 비어 있다.
TEST(ClassDefaultsRevert_PlanOperations) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 6});
        const TypeId type = TypeIdOf<DefaultsRevert>();
        auto created = objects.NewObject<DefaultsRevert>(objects.OwnerAccess(), type);
        REQUIRE(created);
        const ObjectHandle handle = created.Value().Handle();
        EditNative<DefaultsRevert>(objects, handle,
                                   [](DefaultsRevert& value) noexcept { value.preview.Reset(); });
        RevertPlan plan(allocator);
        const PropertyPathBuffer preview = fixture.Path(type, "preview");
        REQUIRE(PlanRevert(objects, objects.OwnerAccess(), handle, preview, allocator, plan));
        CHECK(plan.object == handle);
        // 멤버 Write는 x·y와 EditorOnly note(에디터 데이터가 있는 조합에만 있다)다.
        REQUIRE(plan.operations.Size() == 1 + PreviewMemberWrites);
        CHECK(plan.operations[0].kind == RevertOperation::Kind::EmplaceOptional);
        CHECK(plan.operations[0].stepCount == 1);
        for (usize index = 1; index < plan.operations.Size(); ++index) {
            CHECK(plan.operations[index].kind == RevertOperation::Kind::Write);
            CHECK(plan.operations[index].stepCount == 2);
            CHECK(plan.operations[index].steps[0].fieldId == preview.steps[0].fieldId);
        }

        EditNative<DefaultsRevert>(objects, handle, [](DefaultsRevert& value) noexcept {
            CHECK(!value.preview.HasValue());
        });
        REQUIRE(ApplyRevert(objects, objects.OwnerAccess(), plan));
        EditNative<DefaultsRevert>(objects, handle, [](DefaultsRevert& value) noexcept {
            CHECK(value.preview.HasValue() && value.preview.Value().x == 13);
        });

        const PropertyPathBuffer absent = fixture.Path(type, "absent");
        REQUIRE(PlanRevert(objects, objects.OwnerAccess(), handle, absent, allocator, plan));
        REQUIRE(plan.operations.Size() == 1);
        CHECK(plan.operations[0].kind == RevertOperation::Kind::ResetOptional);

        const PropertyPathBuffer bits = fixture.Path(type, "bits");
        REQUIRE(PlanRevert(objects, objects.OwnerAccess(), handle, bits, allocator, plan));
        CHECK(plan.operations.Size() == 3);

        const PropertyPathBuffer guarded = fixture.Path(type, "guarded");
        auto refused = PlanRevert(objects, objects.OwnerAccess(), handle, guarded, allocator, plan);
        CHECK(!refused && refused.Error() == ErrorCode::Unsupported);
        CHECK(plan.operations.IsEmpty());
        created.Value().Reset();

        const TypeId holderType = TypeIdOf<DefaultsHolder>();
        auto holder = objects.NewObject<DefaultsHolder>(objects.OwnerAccess(), holderType);
        REQUIRE(holder);
        const PropertyPathBuffer payload = fixture.Path(holderType, "payload");
        REQUIRE(PlanRevert(objects, objects.OwnerAccess(), holder.Value().Handle(), payload,
                           allocator, plan));
        REQUIRE(plan.operations.Size() == 1);
        CHECK(plan.operations[0].kind == RevertOperation::Kind::ClearInstanced);
        holder.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// PropertyBag 필드(리플렉션 B9n4a — Docs/Design/ReflectionExtensions.ko.md 28.6절): 기준(클래스
// 기본값)은 빈 묶음이라 계획은 ClearPropertyBag 하나이고, 적용하면 서술까지 비며 다시 보면 바뀔
// 것이 없다. 다른 wire 기준은 TypeMismatch, ReadOnly 묶음은 Unsupported다.
TEST(ClassDefaultsRevert_PropertyBagClears) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 12});
        const TypeId type = TypeIdOf<PropertyBagHolder>();
        auto made = objects.NewObject<PropertyBagHolder>(objects.OwnerAccess(), type);
        REQUIRE(made);
        const ObjectHandle handle = made.Value().Handle();
        PropertyBagPropertyDesc desc(allocator);
        desc.id = RevertBagCountId;
        desc.valueType = PropertyBagPropertyType::Int32;
        REQUIRE(desc.name.TryAssign("Count"));
        EditNative<PropertyBagHolder>(objects, handle, [&](PropertyBagHolder& value) noexcept {
            REQUIRE(value.value.AddProperties(fixture.types, objects.ObjectAllocator(),
                                              Span<const PropertyBagPropertyDesc>(&desc, 1)));
        });

        RevertPlan plan(allocator);
        const PropertyPathBuffer path = fixture.Path(type, "value");
        REQUIRE(PlanRevert(objects, objects.OwnerAccess(), handle, path, allocator, plan));
        REQUIRE(plan.operations.Size() == 1);
        CHECK(plan.operations[0].kind == RevertOperation::Kind::ClearPropertyBag);
        CHECK(plan.operations[0].stepCount == 1);
#if ROCKS_WITH_EDITOR_DATA
        CHECK(detail::RevertWouldChange(objects, objects.OwnerAccess(), handle, plan));
#endif
        REQUIRE(ApplyRevert(objects, objects.OwnerAccess(), plan));
        EditNative<PropertyBagHolder>(objects, handle, [](PropertyBagHolder& value) noexcept {
            CHECK(value.value.Layout() == nullptr);
        });
#if ROCKS_WITH_EDITOR_DATA
        CHECK(!detail::RevertWouldChange(objects, objects.OwnerAccess(), handle, plan));
#endif
        CHECK(MatchesDefaults(allocator, fixture, objects, handle, type));

        // 묶음 자리에 다른 wire 기준은 TypeMismatch다(계획은 비어 있다).
        constexpr uint8 U32Payload[] = {7, 0, 0, 0};
        const RevertBaseline mismatched{static_cast<uint32>(WireType::U32),
                                        Span<const uint8>(U32Payload)};
        auto mismatch = PlanRevertTo(objects, objects.OwnerAccess(), handle, path.View(),
                                     mismatched, allocator, plan);
        CHECK(!mismatch && mismatch.Error() == ErrorCode::TypeMismatch);
        CHECK(plan.operations.IsEmpty());

        // ReadOnly 묶음(locked)은 되돌리지 않는다(Unsupported — 다른 ReadOnly 필드와 같다).
        const PropertyPathBuffer locked = fixture.Path(type, "locked");
        auto readOnly = PlanRevert(objects, objects.OwnerAccess(), handle, locked, allocator, plan);
        CHECK(!readOnly && readOnly.Error() == ErrorCode::Unsupported);
        made.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 비지 않은 묶음 기준(리플렉션 B9n5): 비우기 → 서술 → 멤버 순서의 계획이고, 적용하면 서술과 모든
// 멤버(수·문자열·배열·Set·Map·weak Object·struct 안 weak·검증 hook struct)가 기준과 같다. 기준에
// 없는 옛 서술은 남지 않고, 기준의 weak 참조 번호는 resolver가 푼다. struct 멤버 자리의 묶음과 그
// struct 통째도 같다. 다시 적용해도 같다.
TEST(ClassDefaultsRevert_PropertyBagBaseline) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 13});
        const TypeId type = TypeIdOf<PropertyBagHolder>();
        auto made = NewRevertBagHolder(objects);
        auto source = NewRevertBagHolder(objects);
        ObjectHandle handle = made.Handle();
        const ObjectHandle from = source.Handle();
        Allocator& storage = objects.ObjectAllocator();
        EditNative<PropertyBagHolder>(objects, from, [&](PropertyBagHolder& value) noexcept {
            FillBaselineBag(fixture.types, storage, value.value, from);
            FillBaselineBag(fixture.types, storage, value.host.bag, from);
            value.host.count = 8;
        });
        const auto spoil = [&]() noexcept {
            EditNative<PropertyBagHolder>(objects, handle, [&](PropertyBagHolder& value) noexcept {
                value.value.Reset();
                value.host.bag.Reset();
                FillOldBag(fixture.types, storage, value.value);
                FillOldBag(fixture.types, storage, value.host.bag);
                value.host.count = 1;
            });
        };
        spoil();
        const Array<uint8> graph = SaveAll(allocator, objects, from);
        const Span<const uint8> record = NodeRecord(graph.View());
        const Guid valueField[] = {fixture.Path(type, "value").steps[0].fieldId};
        const PropertyPathBuffer nested = fixture.Path(type, "host.bag");
        const Guid hostField[] = {nested.steps[0].fieldId};
        const Guid bagField[] = {nested.steps[0].fieldId, nested.steps[1].fieldId};

        // 계획의 앞 셋은 비우기·서술·첫 멤버(Count) 쓰기다.
        RecordUnit unit;
        bool found = false;
        REQUIRE(FindRecordUnit(allocator, record, valueField, unit, found));
        REQUIRE(found);
        const RevertBaseline baseline{unit.wireType, unit.payload, &ResolveFirst, &handle};
        RevertPlan plan(allocator);
        const PropertyPathBuffer path = fixture.Path(type, "value");
        REQUIRE(PlanRevertTo(objects, objects.OwnerAccess(), handle, path.View(), baseline,
                             allocator, plan));
        REQUIRE(plan.operations.Size() > 3);
        CHECK(plan.operations[0].kind == RevertOperation::Kind::ClearPropertyBag);
        CHECK(plan.operations[1].kind == RevertOperation::Kind::SetPropertyBagDescs);
        CHECK(plan.operations[1].descs.Size() == 8);
        CHECK(plan.operations[1].stepCount == 1);
        CHECK(plan.operations[2].kind == RevertOperation::Kind::Write);
        CHECK(plan.operations[2].stepCount == 2);
        CHECK(plan.operations[2].value.signedInteger == RevertBagCount);
#if ROCKS_WITH_EDITOR_DATA
        CHECK(detail::RevertWouldChange(objects, objects.OwnerAccess(), handle, plan));
#endif
        REQUIRE(ApplyRevert(objects, objects.OwnerAccess(), plan));
        REQUIRE(ApplyRevert(objects, objects.OwnerAccess(), plan));
        EditNative<PropertyBagHolder>(objects, handle, [&](PropertyBagHolder& value) noexcept {
            CHECK(BagCountOf(value.value) == RevertBagCount);
            CHECK(!value.value.GetString("Old"));
            FieldValue target(allocator);
            REQUIRE(value.value.GetValue("Target", target));
            CHECK(target.reference == handle);
            auto point = value.value.GetStruct("Point", TypeIdOf<PropertyBagWeakPoint>());
            REQUIRE(point);
            const auto* weak = static_cast<const PropertyBagWeakPoint*>(point.Value());
            CHECK(weak->target.Handle() == handle && weak->value == RevertBagPointValue);
            // 다른 필드는 그대로다.
            CHECK(value.host.count == 1);
        });

        // struct 멤버 자리의 묶음만 되돌리면 형제 멤버(count)는 그대로고, struct 통째면 함께
        // 되돌린다. 그 뒤 두 객체의 저장 Record가 같다(weak는 둘 다 자기 자신 — 참조 번호 1).
        REQUIRE(RevertTo(allocator, objects, handle, record, bagField, &ResolveFirst, &handle));
        EditNative<PropertyBagHolder>(objects, handle, [](PropertyBagHolder& value) noexcept {
            CHECK(value.host.count == 1);
            CHECK(BagCountOf(value.host.bag) == RevertBagCount);
        });
        REQUIRE(RevertTo(allocator, objects, handle, record, hostField, &ResolveFirst, &handle));
        const Array<uint8> restored = SaveAll(allocator, objects, handle);
        CHECK(test::graph::SameBytes(NodeRecord(restored.View()), record));

        // 비어 있는 묶음 기준은 비우기 하나다.
        auto empty = NewRevertBagHolder(objects);
        const Array<uint8> emptyGraph = SaveAll(allocator, objects, empty.Handle());
        REQUIRE(RevertTo(allocator, objects, handle, NodeRecord(emptyGraph.View()), valueField));
        EditNative<PropertyBagHolder>(objects, handle, [](PropertyBagHolder& value) noexcept {
            CHECK(value.value.IsEmpty());
        });
        empty.Reset();
        made.Reset();
        source.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 묶음 재생은 원자적이다(리플렉션 B9n5): 적용 중 할당이 어디서 실패하든, 기준의 struct 멤버가 검증
// hook에 걸리든 객체의 서술과 값이 그대로다(비우기·서술만 게시되지 않는다). 마지막 시도는
// 성공한다.
TEST(ClassDefaultsRevert_PropertyBagBaselineIsAtomic) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    test::NFailAllocator failing(allocator);
    {
        ObjectRegistry objects(failing, fixture.types, {0x5256, 14});
        const TypeId type = TypeIdOf<PropertyBagHolder>();
        auto made = NewRevertBagHolder(objects);
        auto source = NewRevertBagHolder(objects);
        ObjectHandle handle = made.Handle();
        const ObjectHandle from = source.Handle();
        Allocator& storage = objects.ObjectAllocator();
        EditNative<PropertyBagHolder>(objects, from, [&](PropertyBagHolder& value) noexcept {
            FillBaselineBag(fixture.types, storage, value.value, from);
            // 네이티브 대입은 hook을 부르지 않는다 — 지금 규칙을 어기는 기준이다.
            FillBaselineBag(fixture.types, storage, value.spare, from);
            ValidRange reversed;
            reversed.low = RevertBagRangeHigh;
            reversed.high = RevertBagRangeLow;
            REQUIRE(value.spare.SetStruct("Range", TypeIdOf<ValidRange>(), &reversed));
        });
        EditNative<PropertyBagHolder>(objects, handle, [&](PropertyBagHolder& value) noexcept {
            FillOldBag(fixture.types, storage, value.value);
            FillOldBag(fixture.types, storage, value.spare);
        });
        const Array<uint8> graph = SaveAll(allocator, objects, from);
        const Span<const uint8> record = NodeRecord(graph.View());
        const Array<uint8> before = SaveAll(allocator, objects, handle);

        const Guid spareField[] = {fixture.Path(type, "spare").steps[0].fieldId};
        auto rejected =
            RevertTo(allocator, objects, handle, record, spareField, &ResolveFirst, &handle);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        {
            const Array<uint8> after = SaveAll(allocator, objects, handle);
            CHECK(test::graph::SameBytes(after.View(), before.View()));
        }

        const PropertyPathBuffer path = fixture.Path(type, "value");
        const Guid valueField[] = {path.steps[0].fieldId};
        RecordUnit unit;
        bool found = false;
        REQUIRE(FindRecordUnit(allocator, record, valueField, unit, found));
        REQUIRE(found);
        const RevertBaseline baseline{unit.wireType, unit.payload, &ResolveFirst, &handle};
        RevertPlan plan(allocator);
        REQUIRE(PlanRevertTo(objects, objects.OwnerAccess(), handle, path.View(), baseline,
                             allocator, plan));
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto applied = ApplyRevert(objects, objects.OwnerAccess(), plan);
            const bool exhausted = failing.Attempts() < attempt;
            failing.DisableFailure();
            if (exhausted) {
                CHECK(applied);
                break;
            }

            REQUIRE(!applied);
            CHECK(applied.Error() == ErrorCode::OutOfMemory);
            const Array<uint8> after = SaveAll(allocator, objects, handle);
            CHECK(test::graph::SameBytes(after.View(), before.View()));
            ++failures;
        }

        CHECK(failures > 0);
        EditNative<PropertyBagHolder>(objects, handle, [](PropertyBagHolder& value) noexcept {
            CHECK(BagCountOf(value.value) == RevertBagCount);
            CHECK(BagCountOf(value.spare) == RevertBagOldCount);
        });
        made.Reset();
        source.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 재생하지 못하는 묶음 기준은 계획에서 거부하고 아무것도 쓰지 않는다(리플렉션 B9n5): struct 원소
// 배열 멤버 Unsupported, 잘린 payload CorruptData, resolver 없는 참조 번호 InvalidArgument. 계획은
// 모두 비어 있다.
TEST(ClassDefaultsRevert_PropertyBagBaselineRejections) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 15});
        const TypeId type = TypeIdOf<PropertyBagHolder>();
        auto made = NewRevertBagHolder(objects);
        auto source = NewRevertBagHolder(objects);
        ObjectHandle handle = made.Handle();
        const ObjectHandle from = source.Handle();
        Allocator& storage = objects.ObjectAllocator();
        EditNative<PropertyBagHolder>(objects, from, [&](PropertyBagHolder& value) noexcept {
            FillBaselineBag(fixture.types, storage, value.value, from);
            Array<PropertyBagPropertyDesc> descs(allocator);
            PushBagDesc(descs, allocator, RevertBagCountId, "Count",
                        PropertyBagPropertyType::Int32);
            PushBagDesc(descs, allocator, RevertBagRangeId, "Ranges",
                        PropertyBagPropertyType::Struct, TypeIdOf<ValidRange>(),
                        PropertyBagContainerType::Array);
            REQUIRE(value.spare.AddProperties(fixture.types, storage, descs.View()));
            auto ranges = value.spare.GetMutableArray("Ranges");
            REQUIRE(ranges);
            const ValidRange range;
            REQUIRE(ranges.Value().AddStruct(TypeIdOf<ValidRange>(), &range));
        });
        EditNative<PropertyBagHolder>(objects, handle, [&](PropertyBagHolder& value) noexcept {
            FillOldBag(fixture.types, storage, value.value);
            FillOldBag(fixture.types, storage, value.spare);
        });
        const Array<uint8> graph = SaveAll(allocator, objects, from);
        const Span<const uint8> record = NodeRecord(graph.View());
        const Array<uint8> before = SaveAll(allocator, objects, handle);
        const auto refused = [&](StringView text, usize cut, RevertReferenceResolver resolve,
                                 ErrorCode expected) noexcept {
            const PropertyPathBuffer path = fixture.Path(type, text);
            const Guid fields[] = {path.steps[0].fieldId};
            RecordUnit unit;
            bool found = false;
            REQUIRE(FindRecordUnit(allocator, record, fields, unit, found));
            REQUIRE(found);
            const RevertBaseline baseline{
                unit.wireType, unit.payload.Slice(0, unit.payload.Size() - cut), resolve, &handle};
            RevertPlan plan(allocator);
            auto planned = PlanRevertTo(objects, objects.OwnerAccess(), handle, path.View(),
                                        baseline, allocator, plan);
            CHECK(plan.operations.IsEmpty());
            CHECK(!planned && planned.Error() == expected);
        };
        refused("spare", 0, &ResolveFirst, ErrorCode::Unsupported);
        refused("value", 1, &ResolveFirst, ErrorCode::CorruptData);
        refused("value", 0, nullptr, ErrorCode::InvalidArgument);
        const Array<uint8> after = SaveAll(allocator, objects, handle);
        CHECK(test::graph::SameBytes(after.View(), before.View()));
        made.Reset();
        source.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 검증 hook이 있는 struct 안의 컨테이너(outer.list.values — hook은 list의 "3개까지")도 되돌린다:
// 컨테이너만 담은 상자로는 바깥 hook을 볼 수 없어 list 자리째 상자에 담아 재생하고 검증한다. 형제
// 멤버는 그대로다. 기준이 hook에 걸리면(4개) InvalidArgument이고 값은 그대로다.
TEST(ClassDefaultsRevert_ContainerInsideValidatedStruct) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 16});
        const TypeId type = TypeIdOf<ValidHolder>();
        auto made = objects.NewObject<ValidHolder>(objects.OwnerAccess(), type);
        auto source = objects.NewObject<ValidHolder>(objects.OwnerAccess(), type);
        REQUIRE(made && source);
        const ObjectHandle handle = made.Value().Handle();
        const auto fill = [&](ObjectHandle target, int32 first, int32 count, int32 mark) noexcept {
            EditNative<ValidHolder>(objects, target, [&](ValidHolder& value) noexcept {
                value.outer.list.values.Clear();
                for (int32 index = 0; index < count; ++index) {
                    REQUIRE(value.outer.list.values.TryPushBack(first + index));
                }

                REQUIRE(value.outer.list.map.Add(mark));
            });
        };
        fill(handle, 50, 1, 7);
        fill(source.Value().Handle(), 1, 3, 8);
        const PropertyPathBuffer path = fixture.Path(type, "outer.list.values");
        const Guid fields[] = {path.steps[0].fieldId, path.steps[1].fieldId, path.steps[2].fieldId};
        {
            const Array<uint8> graph = SaveAll(allocator, objects, source.Value().Handle());
            REQUIRE(RevertTo(allocator, objects, handle, NodeRecord(graph.View()), fields));
        }

        const auto expect = [&]() noexcept {
            EditNative<ValidHolder>(objects, handle, [](ValidHolder& value) noexcept {
                const Array<int32>& values = value.outer.list.values;
                REQUIRE(values.Size() == 3);
                CHECK(values[0] == 1 && values[1] == 2 && values[2] == 3);
                CHECK(value.outer.list.map.Count() == 1 && value.outer.list.map.Contains(7));
            });
        };
        expect();

        fill(source.Value().Handle(), 1, 4, 8);
        const Array<uint8> graph = SaveAll(allocator, objects, source.Value().Handle());
        auto rejected = RevertTo(allocator, objects, handle, NodeRecord(graph.View()), fields);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        expect();
        made.Value().Reset();
        source.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 계획의 scratch 할당 실패는 모두 OutOfMemory이고 계획은 비어 있으며 값은 그대로다(사전 단계라
// 아무것도 쓰지 않는다). 마지막 시도는 성공한다.
TEST(ClassDefaultsRevert_PlanAllocationFailures) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 7});
        const TypeId type = TypeIdOf<DefaultsHolder>();
        auto created = objects.NewObject<DefaultsHolder>(objects.OwnerAccess(), type);
        REQUIRE(created);
        const ObjectHandle handle = created.Value().Handle();
        EditNative<DefaultsHolder>(objects, handle, [](DefaultsHolder& holder) noexcept {
            CHECK(holder.label.TryAssign("changed"));
            holder.point.x = 30;
        });
        const StringView paths[] = {"label", "point"};
        for (StringView text : paths) {
            const PropertyPathBuffer path = fixture.Path(type, text);
            uint32 failures = 0;
            for (uint64 attempt = 1;; ++attempt) {
                test::NFailAllocator failing(allocator);
                failing.FailOnAttempt(attempt);
                RevertPlan plan(failing);
                auto planned =
                    PlanRevert(objects, objects.OwnerAccess(), handle, path, failing, plan);
                const bool exhausted = failing.Attempts() < attempt;
                failing.DisableFailure();
                if (exhausted) {
                    CHECK(planned);
                    break;
                }

                CHECK(!planned && planned.Error() == ErrorCode::OutOfMemory);
                CHECK(plan.operations.IsEmpty());
                ++failures;
            }

            CHECK(failures > 0);
        }

        EditNative<DefaultsHolder>(objects, handle, [](DefaultsHolder& holder) noexcept {
            CHECK(holder.label.View() == StringView("changed"));
            CHECK(holder.point.x == 30);
        });
        created.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 적용 단계의 할당(RuntimeClassMetadata 'A5b2 decode 명세' 원자성): 적용은 경로 쓰기뿐이라 자원
// 실패는 기준이 힙 값(비지 않은 String·Text 기본값 등)일 때만 생긴다. 이 fixture의 기준(빈 String·
// Text, 값 struct)은 객체 Registry allocator에서 하나도 할당하지 않고 기준 값이 된다.
TEST(ClassDefaultsRevert_ApplyDoesNotAllocateForInlineDefaults) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    const TypeId type = TypeIdOf<DefaultsHolder>();
    const PropertyPathBuffer paths[] = {fixture.Path(type, "label"), fixture.Path(type, "point"),
                                        fixture.Path(type, "caption")};
    test::NFailAllocator failing(allocator);
    {
        ObjectRegistry objects(failing, fixture.types, {0x5256, 8});
        auto created = objects.NewObject<DefaultsHolder>(objects.OwnerAccess(), type);
        REQUIRE(created);
        const ObjectHandle handle = created.Value().Handle();
        EditNative<DefaultsHolder>(objects, handle, [](DefaultsHolder& holder) noexcept {
            CHECK(holder.label.TryAssign("a label long enough to live on the heap"));
            holder.point.x = 30;
        });
        Array<RevertPlan> plans(allocator);
        for (const PropertyPathBuffer& path : paths) {
            RevertPlan plan(allocator);
            REQUIRE(PlanRevert(objects, objects.OwnerAccess(), handle, path, allocator, plan));
            REQUIRE(plans.TryPushBack(Move(plan)));
        }

        failing.FailOnAttempt(1);
        for (const RevertPlan& plan : plans) {
            CHECK(ApplyRevert(objects, objects.OwnerAccess(), plan));
        }

        CHECK(failing.Attempts() == 0);
        failing.DisableFailure();
        EditNative<DefaultsHolder>(objects, handle, [](DefaultsHolder& holder) noexcept {
            CHECK(holder.label.IsEmpty() && holder.point.x == 3);
        });
        CHECK(MatchesDefaults(allocator, fixture, objects, handle, type));
        created.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 최상위 setter 필드의 되돌리기(Docs/Design/ChangeNotification.ko.md CN-D14 — CN2b2)는 연산 전부를
// 그 필드 상자 하나에 적용하고 setter를 한 번 부른다: 문자열(Apply 한 번), struct 멤버 여럿(통지 한
// 번), ReadOnly setter 필드(거부하지 않는다), Optional<struct>(EmplaceOptional + 멤버),
// InstancedStruct (ClearInstanced). 계획은 throughSetter를 표시한다.
TEST(ClassDefaultsRevert_SetterFieldsRevertThroughSetter) {
    using reflection_fixture::NotifyWidget;
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 9});
        const TypeId type = TypeIdOf<NotifyWidget>();
        auto created = objects.NewObject<NotifyWidget>(objects.OwnerAccess(), type);
        REQUIRE(created);
        const ObjectHandle handle = created.Value().Handle();
        uint32 notified = 0;
        auto watched =
            objects.TrySubscribeAll(objects.OwnerAccess(), handle,
                                    FieldChangeDelegate::CreateLambda(
                                        [&notified](ObjectHandle, Guid) noexcept { ++notified; }));
        REQUIRE(watched);
        EditNative<NotifyWidget>(objects, handle, [](NotifyWidget& widget) noexcept {
            CHECK(widget.label.TryAssign("changed"));
            widget.style.size = 30.0f;
            CHECK(widget.style.font.TryAssign("Serif"));
            widget.locked = 7;
            widget.maybeSpan.Reset();
        });

        const char* paths[] = {"label", "style", "locked", "maybeSpan", "payload"};
        for (const char* text : paths) {
            const PropertyPathBuffer path = fixture.Path(type, StringView(text));
            RevertPlan plan(allocator);
            REQUIRE(PlanRevert(objects, objects.OwnerAccess(), handle, path, allocator, plan));
            CHECK(plan.throughSetter);
            REQUIRE(ApplyRevert(objects, objects.OwnerAccess(), plan));
        }

        EditNative<NotifyWidget>(objects, handle, [](NotifyWidget& widget) noexcept {
            CHECK(widget.label.IsEmpty() && widget.relayouts == 1);
            CHECK(widget.style.size == 0.0f && widget.style.font.IsEmpty());
            CHECK(widget.locked == 0);
            CHECK(widget.maybeSpan.HasValue() && widget.maybeSpan.Value().high == 3);
            CHECK(widget.payload.IsEmpty());
        });
        // 필드마다 한 번(payload는 비교할 수 없는 값이라 늘 다르다 — 한 번).
        CHECK(notified == 5);
        created.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 검증 hook이 있는 struct는 멤버를 모두 쓴 값으로 한 번 검증한다(리플렉션 B9n6 — 멤버마다 검증하면
// {0,0} → {5,10}이 {5,0}에서 거부된다): 양방향, 중첩 hook struct(range.high ≤ limit),
// Optional<struct>. 계획은 가장 바깥 hook struct의 단계 수를 적는다. 멤버 하나만 되돌려 최종 값이
// hook을 어기면 거부하고 값은 그대로다.
TEST(ClassDefaultsRevert_ValidatedStruct) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x5256, 17});
        const TypeId type = TypeIdOf<ValidHolder>();
        auto made = objects.NewObject<ValidHolder>(objects.OwnerAccess(), type);
        auto source = objects.NewObject<ValidHolder>(objects.OwnerAccess(), type);
        REQUIRE(made && source);
        const ObjectHandle handle = made.Value().Handle();
        const ObjectHandle from = source.Value().Handle();
        const auto set = [&](ObjectHandle target, int32 low, int32 high, int32 limit) noexcept {
            EditNative<ValidHolder>(objects, target, [&](ValidHolder& value) noexcept {
                value.box.range.low = low;
                value.box.range.high = high;
                value.box.limit = limit;
            });
        };
        const auto expect = [&](int32 low, int32 high, int32 limit) noexcept {
            EditNative<ValidHolder>(objects, handle, [&](ValidHolder& value) noexcept {
                CHECK(value.box.range.low == low);
                CHECK(value.box.range.high == high);
                CHECK(value.box.limit == limit);
            });
        };
        // source의 지금 값을 기준으로 text 위치를 되돌린다.
        const auto revert = [&](StringView text) noexcept {
            const PropertyPathBuffer path = fixture.Path(type, text);
            Guid fields[MaxPropertyPathSteps];
            for (usize step = 0; step < path.count; ++step) {
                fields[step] = path.steps[step].fieldId;
            }

            const Array<uint8> graph = SaveAll(allocator, objects, from);
            auto reverted = RevertTo(allocator, objects, handle, NodeRecord(graph.View()),
                                     Span<const Guid>(fields, path.count));
            return reverted ? ErrorCode::None : reverted.Error();
        };

        struct Pair {
            int32 low;
            int32 high;
        };

        const Pair pairs[] = {{5, 10}, {20, 30}, {5, 10}, {0, 0}, {-10, -5}, {0, 0}};
        for (const Pair& pair : pairs) {
            set(from, pair.low, pair.high, 100);
            CHECK(revert("box.range") == ErrorCode::None);
            expect(pair.low, pair.high, 100);
        }

        // 바깥 hook(range.high ≤ limit)도 다 쓴 값으로 본다: high를 쓸 때 limit은 아직 100이다.
        set(from, 150, 200, 300);
        CHECK(revert("box.range") == ErrorCode::InvalidArgument);
        expect(0, 0, 100);
        CHECK(revert("box") == ErrorCode::None);
        expect(150, 200, 300);

        // 멤버 하나만 되돌리면 그 결과를 검증한다.
        set(from, 5, 10, 300);
        set(handle, 0, 0, 300);
        CHECK(revert("box.range.low") == ErrorCode::InvalidArgument);
        expect(0, 0, 300);
        CHECK(revert("box.range.high") == ErrorCode::None);
        CHECK(revert("box.range.low") == ErrorCode::None);
        expect(5, 10, 300);

        // Optional<struct>: 만들기와 멤버 쓰기가 한 상자다.
        EditNative<ValidHolder>(objects, from, [](ValidHolder& value) noexcept {
            value.maybe.Emplace();
            value.maybe.Value().low = 5;
            value.maybe.Value().high = 10;
        });
        CHECK(revert("maybe") == ErrorCode::None);
        EditNative<ValidHolder>(objects, handle, [](ValidHolder& value) noexcept {
            REQUIRE(value.maybe.HasValue());
            CHECK(value.maybe.Value().low == 5 && value.maybe.Value().high == 10);
        });

        // 계획의 상자 단계 수: 가장 바깥 hook struct 자리, 없으면 0이다.
        const Array<uint8> graph = SaveAll(allocator, objects, from);
        const auto expectBox = [&](StringView text, usize boxSteps) noexcept {
            const PropertyPathBuffer path = fixture.Path(type, text);
            Guid fields[MaxPropertyPathSteps];
            for (usize step = 0; step < path.count; ++step) {
                fields[step] = path.steps[step].fieldId;
            }

            RecordUnit unit;
            bool found = false;
            REQUIRE(FindRecordUnit(allocator, NodeRecord(graph.View()),
                                   Span<const Guid>(fields, path.count), unit, found));
            REQUIRE(found);
            RevertPlan plan(allocator);
            REQUIRE(PlanRevertTo(objects, objects.OwnerAccess(), handle, path.View(),
                                 RevertBaseline{unit.wireType, unit.payload}, allocator, plan));
            REQUIRE(!plan.operations.IsEmpty());
            for (const RevertOperation& operation : plan.operations) {
                CHECK(operation.boxSteps == boxSteps);
            }
        };
        expectBox("box", 1);
        expectBox("box.range.low", 1);
        expectBox("maybe", 1);
        expectBox("outer", 2);
        expectBox("plain", 0);
        made.Value().Reset();
        source.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 검증 hook struct의 되돌리기는 원자적이다(리플렉션 B9n6): 기준 값이 hook을 어기거나 적용 중 할당이
// 어디서 실패하든 그 struct는 그대로다. 같은 계획에서 앞서 게시한 다른 struct는 남는다.
TEST(ClassDefaultsRevert_ValidatedStructIsAtomic) {
    SystemAllocator allocator;
    RevertFixture fixture(allocator);
    test::NFailAllocator failing(allocator);
    {
        ObjectRegistry objects(failing, fixture.types, {0x5256, 18});
        const TypeId type = TypeIdOf<ValidHolder>();
        auto made = objects.NewObject<ValidHolder>(objects.OwnerAccess(), type);
        auto source = objects.NewObject<ValidHolder>(objects.OwnerAccess(), type);
        REQUIRE(made && source);
        const ObjectHandle handle = made.Value().Handle();
        const ObjectHandle from = source.Value().Handle();
        EditNative<ValidHolder>(objects, from, [](ValidHolder& value) noexcept {
            // 네이티브 대입은 hook을 부르지 않는다 — box는 지금 규칙을 어기는 기준이다.
            value.box.range.low = 10;
            value.box.range.high = 5;
            value.derived.low = 5;
            value.derived.high = 10;
            value.derived.extra = 1;
            for (int32 number = 1; number <= 3; ++number) {
                REQUIRE(value.outer.list.values.TryPushBack(number));
            }

            REQUIRE(value.outer.list.map.Add(4));
        });
        const Array<uint8> graph = SaveAll(allocator, objects, from);
        const Array<uint8> before = SaveAll(allocator, objects, handle);
        const auto unchanged = [&]() noexcept {
            const Array<uint8> after = SaveAll(allocator, objects, handle);
            CHECK(test::graph::SameBytes(after.View(), before.View()));
        };
        // text 위치의 계획을 plan 끝에 잇는다.
        const auto append = [&](StringView text, RevertPlan& plan) noexcept {
            const PropertyPathBuffer path = fixture.Path(type, text);
            const Guid fields[] = {path.steps[0].fieldId};
            RecordUnit unit;
            bool found = false;
            REQUIRE(FindRecordUnit(allocator, NodeRecord(graph.View()), fields, unit, found));
            REQUIRE(found);
            RevertPlan part(allocator);
            REQUIRE(PlanRevertTo(objects, objects.OwnerAccess(), handle, path.View(),
                                 RevertBaseline{unit.wireType, unit.payload}, allocator, part));
            plan.object = part.object;
            for (RevertOperation& operation : part.operations) {
                REQUIRE(plan.operations.TryPushBack(Move(operation)));
            }
        };

        // 할당 실패: 비우기나 앞 원소만 게시되지 않는다.
        RevertPlan list(allocator);
        append("outer", list);
        REQUIRE(list.operations.Size() > 1);
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto applied = ApplyRevert(objects, objects.OwnerAccess(), list);
            const bool exhausted = failing.Attempts() < attempt;
            failing.DisableFailure();
            if (exhausted) {
                CHECK(applied);
                break;
            }

            REQUIRE(!applied);
            CHECK(applied.Error() == ErrorCode::OutOfMemory);
            unchanged();
            ++failures;
        }

        CHECK(failures > 0);
        EditNative<ValidHolder>(objects, handle, [](ValidHolder& value) noexcept {
            CHECK(value.outer.list.values.Size() == 3 && value.outer.list.map.Contains(4));
            value.outer.list.values.Clear();
            value.outer.list.map.Clear();
        });

        // 기준 값이 hook을 어긴다.
        RevertPlan invalid(allocator);
        append("box", invalid);
        PropertyPathFailure failure;
        auto rejected = ApplyRevert(objects, objects.OwnerAccess(), invalid, &failure);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.reason == PropertyPathError::StructValidation);
        unchanged();

        // 앞 struct(derived)는 게시된 채로 남고 거부된 struct(box)는 그대로다.
        RevertPlan both(allocator);
        append("derived", both);
        append("box", both);
        rejected = ApplyRevert(objects, objects.OwnerAccess(), both);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        EditNative<ValidHolder>(objects, handle, [](ValidHolder& value) noexcept {
            CHECK(value.derived.low == 5 && value.derived.high == 10 && value.derived.extra == 1);
            CHECK(value.box.range.low == 0 && value.box.range.high == 0);
        });
        made.Value().Reset();
        source.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}
} // namespace class_defaults_revert_tests_file
