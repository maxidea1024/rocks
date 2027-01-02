#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/NetApplyContext.h>
#include <Object/NetContainers.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefMap.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Object/StructRefArray.h>
#include <ReflectionTestFixtures/ReplicatedSeal.h>

// 복제 지정자의 시험 대상이다(Docs/Design/GameNetworking 6.2·6.16절): 지정자마다 필드 하나, 값
// 지정자가 있는 struct, 필드를 더하는 파생, 복제할 수 없는 필드가 있는 클래스를 둔다.
// 등록(ReplicatedFieldTests)과 복제 schema(NetTypeSchemaTests)가 쓴다. ReplicatedWriter와
// ReplicatedLinks는 쓰기 경로마다 변경 표시가 서는지(NetDirtyTests·NetStateTests), 강한 참조와
// Registry 컨테이너가 받는 쪽에 쓰이는지(NetStrongReferenceTests) 본다.
// ReplicatedReferences는 상대가 아는 번호로 바꿔 싣는 값을 둔다(NetReferenceTests).
// ReplicatedBulk는 크기를 정한 레코드를 만든다. ReplicatedInventory는 원소 단위로 복제하는
// 컨테이너를 둔다(NetContainersTests). ReplicatedListener는 받은 값을 듣는 함수가 불린 것을 시험에
// 넘긴다(NetApplyOrderTests).
namespace rocks::reflection_fixture {

ROCKS_ENUM()
enum class ReplicatedStance : uint8 {
    Stand,
    Crouch,
    Prone
};

ROCKS_STRUCT()
struct ReplicatedHit {
    ROCKS_GENERATED_BODY()

    explicit ReplicatedHit(Allocator& allocator) noexcept : bones(allocator) {
    }

    ROCKS_PROPERTY(NetPrecision = 0.5) Vec3 point;
    ROCKS_PROPERTY(NetRange = "0..1000") int32 damage = 0;
    ROCKS_PROPERTY(NetMaxCount = 4) Array<uint8> bones;
#if ROCKS_WITH_EDITOR_DATA
    // 에디터 데이터가 없는 빌드와 배치가 같아야 하므로 복제하지 않는다.
    ROCKS_PROPERTY(EditorOnly) int32 note = 0;
#endif
};

// 필드 이름의 가나다순과 선언 순서가 다르다. 복제 번호는 선언 순서다.
ROCKS_CLASS()
class ReplicatedModel : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedModel(Allocator& allocator) noexcept
        : title(allocator), scores(allocator), tags(allocator), names(allocator),
          lastHit(allocator), splitHit(allocator), hits(allocator) {
    }

    ROCKS_PROPERTY(Replicated, OnReplicated = "OnHealth", NetRange = "0..200") int32 health = 100;
    ROCKS_PROPERTY() int32 local = 0;
    ROCKS_PROPERTY(Replicated, OnReplicated = "OnAmmo", NetCondition = "OwnerOnly")
    uint16 ammo = 0;
    ROCKS_PROPERTY(Replicated, NetCondition = "InitialOnly") int32 team = 0;
    ROCKS_PROPERTY(Replicated, NetGroup = "Allies", NetRange = "0..1", NetPrecision = 0.01)
    float alertness = 0.0f;
    ROCKS_PROPERTY(Replicated, OnReplicated = "OnTitle", NetMaxCount = 32) String title;
    ROCKS_PROPERTY(Replicated) ReplicatedStance stance = ReplicatedStance::Stand;
    ROCKS_PROPERTY(Replicated, Predicted, NetPrecision = 0.01) Vec3d velocity;
    ROCKS_PROPERTY(Replicated, NetCondition = "SkipOwner", NetQuantize = "Direction", NetBits = 10)
    Vec3 aim = Vec3(1.0f, 0.0f, 0.0f);
    ROCKS_PROPERTY(Replicated) Quat facing;
    ROCKS_PROPERTY(Replicated) Rotator<double> look;
    ROCKS_PROPERTY(Replicated, NetPrecision = 0.01, NetBits = 12) Transform placement;
    ROCKS_PROPERTY(Replicated, NetMaxCount = 8, NetRange = "-10..10") Array<int32> scores;
    ROCKS_PROPERTY(Replicated, MaxElements = 16) OrderedSet<int32> tags;
    ROCKS_PROPERTY(Replicated, NetMaxCount = 4, NetMaxElementBytes = 24)
    OrderedMap<ReplicatedStance, String> names;
    ROCKS_PROPERTY(Replicated) Optional<Vec3> marker;
    ROCKS_PROPERTY(Replicated) uint8 slots[3] = {};
    ROCKS_PROPERTY(Replicated) ReplicatedHit lastHit;
    ROCKS_PROPERTY(Replicated, NetSplit) ReplicatedHit splitHit;
    ROCKS_PROPERTY(Replicated, NetMaxCount = 2) Array<ReplicatedHit> hits;
    ROCKS_PROPERTY(Replicated) Text caption;
    ROCKS_PROPERTY(Replicated, Transient) WeakObjectRef<ReplicatedModel> partner;

    ROCKS_NATIVE() int32 healthCalls = 0;
    ROCKS_NATIVE() int32 previousAmmo = -1;
    ROCKS_NATIVE() usize previousTitleBytes = 0;

private:
    void OnHealth() noexcept {
        ++healthCalls;
    }

    void OnAmmo(uint16 previous) noexcept {
        previousAmmo = previous;
    }

    void OnTitle(const String& previous) noexcept {
        previousTitleBytes = previous.ByteCount();
    }
};

ROCKS_CLASS()
class ReplicatedModelChild : public ReplicatedModel {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedModelChild(Allocator& allocator) noexcept : ReplicatedModel(allocator) {
    }

    ROCKS_PROPERTY(Replicated, OnReplicated = "OnShield") int32 shield = 0;
    ROCKS_PROPERTY(Replicated) bool armored = false;

    ROCKS_NATIVE() int32 previousShield = -1;

    void OnShield(int32 previous) noexcept {
        previousShield = previous;
    }
};

// 다른 복제 타입의 강한 참조를 둔다.
ROCKS_CLASS()
class ReplicatedOwner : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY(Replicated) int32 count = 0;
    ROCKS_PROPERTY(Replicated) ObjectRef<ReplicatedModel> model;
};

// 단위는 넷이다: 작은 둘(mode·crouched), location, facing, label.
ROCKS_STRUCT()
struct ReplicatedPose {
    ROCKS_GENERATED_BODY()

    explicit ReplicatedPose(Allocator& allocator) noexcept : label(allocator) {
    }

    ROCKS_PROPERTY(NetRange = "0..7") uint8 mode = 0;
    ROCKS_PROPERTY(NetPrecision = 0.1) Vec3d location;
    ROCKS_PROPERTY(NetBits = 10) Quatd facing;
    ROCKS_PROPERTY() bool crouched = false;
    ROCKS_PROPERTY(NetMaxCount = 16) String label;
};

// 단위는 둘이다. 문자열이 없어 작업으로 나눠 양자화한다.
ROCKS_STRUCT()
struct ReplicatedStep {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(NetPrecision = 0.1) Vec3d place;
    ROCKS_PROPERTY() int32 count = 0;
};

// 바뀐 멤버만 싣는 필드를 둔다(NetDelta, 7.72절).
ROCKS_CLASS()
class ReplicatedMover : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedMover(Allocator& allocator) noexcept : pose(allocator) {
    }

    ROCKS_PROPERTY(Replicated, NetDelta) ReplicatedPose pose;
    ROCKS_PROPERTY(Replicated, NetDelta) ReplicatedStep step;
    ROCKS_PROPERTY(Replicated) int32 turns = 0;
};

// 조종하는 쪽이 예측하는 값을 둔다.
ROCKS_CLASS()
class ReplicatedRunner : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedRunner(Allocator& allocator) noexcept : note(allocator) {
    }

    ROCKS_PROPERTY(Replicated, Predicted, Notify, NetPrecision = 0.01) Vec3d speed;
    ROCKS_PROPERTY(Replicated, Predicted, Notify, OnReplicated = "OnStamina") int32 stamina = 100;
    ROCKS_PROPERTY(Replicated, Predicted, NetMaxCount = 32) String note;
    ROCKS_PROPERTY(Replicated, Predicted, Transient) WeakObjectRef<Object> ground;
    ROCKS_PROPERTY(Replicated, Notify) int32 score = 0;

    ROCKS_NATIVE() int32 staminaCalls = 0;
    ROCKS_NATIVE() int32 previousStamina = -1;

private:
    void OnStamina(int32 previous) noexcept {
        ++staminaCalls;
        previousStamina = previous;
    }
};

// 보는 시각에 맞춰 쓰는 값을 둔다.
ROCKS_CLASS()
class ReplicatedShown : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedShown(Allocator& allocator) noexcept : pose(allocator), hit(allocator) {
    }

    ROCKS_PROPERTY(Replicated, NetAtViewTime, Notify, OnReplicated = "OnShots") int32 shots = 0;
    ROCKS_PROPERTY(Replicated, NetAtViewTime, NetMaxCount = 32) String pose;
    ROCKS_PROPERTY(Replicated, NetAtViewTime, NetDelta) ReplicatedHit hit;
    ROCKS_PROPERTY(Replicated, NetAtViewTime, Transient) WeakObjectRef<Object> aim;
    ROCKS_PROPERTY(Replicated, NetAtViewTime, Predicted) int32 charge = 0;
    ROCKS_PROPERTY(Replicated) int32 score = 0;

    ROCKS_NATIVE() int32 shotCalls = 0;
    ROCKS_NATIVE() int32 previousShots = -1;

private:
    void OnShots(int32 previous) noexcept {
        ++shotCalls;
        previousShots = previous;
    }
};

// bit 멤버는 주소가 없어 복제할 수 없다.
ROCKS_STRUCT()
struct ReplicatedBits {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint8 open : 1 = 0;
};

ROCKS_CLASS()
class ReplicatedSwitch : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY(Replicated) ReplicatedBits bits;
};

ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API ReplicatedWriter : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedWriter(Allocator& allocator) noexcept
        : title(allocator), marks(allocator), hit(allocator) {
    }

    ROCKS_PROPERTY(Replicated) int32 speed = 0;
    ROCKS_PROPERTY(Replicated, Notify) int32 gold = 0;
    ROCKS_PROPERTY(Replicated, NetAtViewTime, Notify) int32 rank = 0;
    ROCKS_PROPERTY(Replicated, Apply = "Settle") int32 height = 0;
    ROCKS_PROPERTY(Replicated, NetMaxCount = 8) String title;
    ROCKS_PROPERTY(Replicated) Array<int32> marks;
    ROCKS_PROPERTY(Replicated, NetSplit) ReplicatedHit hit;
    ROCKS_PROPERTY() int32 local = 0;
    ROCKS_PROPERTY(Notify) int32 watched = 0;

    ROCKS_SETTER(SetSpeed, speed)
    ROCKS_SETTER(SetGold, gold)
    ROCKS_SETTER(SetHeight, height)
    ROCKS_SETTER(SetLocal, local)

    ROCKS_NATIVE() bool destroyOnSettle = false;

    // 생성 헤더가 필요한 함수라 ReplicatedFixture.cpp에 있다.
    Result<bool> PutRank(int32 next) noexcept;
    Result<void> TouchRank() noexcept;
    Result<void> TouchWatched() noexcept;
    Result<void> AddMark(int32 mark) noexcept;

private:
    void Settle() noexcept {
        if (destroyOnSettle) {
            (void)Destroy();
        }
    }
};

ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API ReplicatedWriterChild : public ReplicatedWriter {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedWriterChild(Allocator& allocator) noexcept : ReplicatedWriter(allocator) {
    }

    ROCKS_PROPERTY(Replicated) int32 bonus = 0;

    void AddBonus(int32 amount) noexcept;
    void AddSpeed(int32 amount) noexcept;
};

ROCKS_STRUCT()
struct ReplicatedSlot {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() ObjectRef<ReplicatedWriter> item;
    ROCKS_PROPERTY() int32 count = 0;
};

ROCKS_CLASS()
class ReplicatedLinks : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedLinks(Allocator& allocator) noexcept
        : members(allocator), named(allocator), slots(allocator), byKind(allocator) {
    }

    ROCKS_PROPERTY(Replicated) ObjectRef<ReplicatedWriter> target;
    ROCKS_PROPERTY(Replicated, Notify) ObjectRefArray<ReplicatedWriter> members;
    ROCKS_PROPERTY(Replicated) ObjectRefMap<int32, ReplicatedWriter> named;
    ROCKS_PROPERTY(Replicated, Notify) StructRefArray<ReplicatedSlot> slots;
    ROCKS_PROPERTY(Replicated) ObjectRef<ReplicatedWriter> pair[2];
    ROCKS_PROPERTY(Replicated) ReplicatedSlot spare;
    ROCKS_PROPERTY() ObjectRef<ReplicatedWriter> hidden;
    ROCKS_PROPERTY(Replicated) ObjectRefMap<ClassRef<ReplicatedModel>, ReplicatedWriter> byKind;
};

// 복제 필드를 더하지 않는다. 시험의 schema 표에도 없다(NetServerReplication::AddSubobject의 as).
ROCKS_CLASS()
class ReplicatedLinksChild : public ReplicatedLinks {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedLinksChild(Allocator& allocator) noexcept : ReplicatedLinks(allocator) {
    }

    ROCKS_PROPERTY() int32 weight = 0;
};

ROCKS_CLASS()
class ReplicatedInventory : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedInventory(Allocator& allocator) noexcept
        : hits(allocator), order(allocator), labels(allocator), tags(allocator), bytes(allocator),
          wounds(allocator) {
    }

    ROCKS_PROPERTY(Replicated, NetMaxCount = 32) NetArray<ReplicatedHit> hits;
    ROCKS_PROPERTY(Replicated, NetRange = "0..1000") NetList<int32> order;
    ROCKS_PROPERTY(Replicated, NetMaxElementBytes = 16) NetMap<int32, String> labels;
    ROCKS_PROPERTY(Replicated) NetSet<int32> tags;
    ROCKS_PROPERTY(Replicated) NetArray<uint8> bytes;
    ROCKS_PROPERTY(Replicated) int32 coins = 0;
    ROCKS_PROPERTY(Replicated, NetMaxCount = 8) NetMap<int32, ReplicatedHit> wounds;
};

// 레코드의 크기를 byte 단위로 정한다(NetSendLineTests).
ROCKS_CLASS()
class ReplicatedBulk : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedBulk(Allocator& allocator) noexcept : load(allocator) {
    }

    ROCKS_PROPERTY(Replicated) int32 stamp = 0;
    ROCKS_PROPERTY(Replicated, NetMaxCount = 2000) Array<uint8> load;
    // 주인이 아니면 바뀌어도 보낼 것이 없다.
    ROCKS_PROPERTY(Replicated, NetCondition = "OwnerOnly") int32 secret = 0;
};

// 이 프로세스에서만 뜻이 있는 값들이다: 약한 참조, 이름, 에셋, 클래스(NetReferenceTests).
ROCKS_CLASS()
class ReplicatedReferences : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedReferences(Allocator& allocator) noexcept
        : members(allocator), named(allocator), tags(allocator), history(allocator),
          icon(allocator) {
    }

    ROCKS_PROPERTY(Replicated, Transient) WeakObjectRef<Object> target;
    ROCKS_PROPERTY(Replicated, Transient, NetMaxCount = 8) Array<WeakObjectRef<Object>> members;
    ROCKS_PROPERTY(Replicated, Transient) NetMap<int32, WeakObjectRef<Object>> named;
    ROCKS_PROPERTY(Replicated) Name title;
    ROCKS_PROPERTY(Replicated) OrderedSet<Name> tags;
    ROCKS_PROPERTY(Replicated) NetList<Name> history;
    ROCKS_PROPERTY(Replicated) SoftObjectRef<> icon;
    ROCKS_PROPERTY(Replicated) ClassRef<ReplicatedModel> kind;
    ROCKS_PROPERTY(Replicated) int32 count = 0;
};

// 붙은 자리다. 나눠 보내면 앞의 것을 잃은 동안 새 부모와 옛 값이 섞이므로 한 필드로 간다.
ROCKS_STRUCT()
struct ReplicatedSpot {
    ROCKS_GENERATED_BODY()

    explicit ReplicatedSpot(Allocator& allocator) noexcept : parents(allocator) {
    }

    // 부모와, 그 객체의 부분에 붙었으면 그 부분이다. 비어 있는 참조는 아직 오지 않은 것이다.
    ROCKS_PROPERTY(NetMaxCount = 2) Array<WeakObjectRef<Object>> parents;
    ROCKS_PROPERTY() int32 count = 0;
};

// target을 spot에 둔다. target이 비어 있으면 자기를 가진 객체의 자리다.
ROCKS_CLASS()
class ReplicatedPlace : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedPlace(Allocator& allocator) noexcept : spot(allocator) {
    }

    ROCKS_PROPERTY(Replicated, Transient) WeakObjectRef<Object> target;
    ROCKS_PROPERTY(Replicated, Transient, NetDelta) ReplicatedSpot spot;
};

// 없어질 때 게임 코드가 도는 원소다. 받은 값을 쓰는 동안 옛 원소가 없어진다.
ROCKS_STRUCT()
struct ReplicatedSpark {
    ROCKS_GENERATED_BODY()

    ReplicatedSpark() noexcept = default;
    ~ReplicatedSpark() {
        if (onDestroy != nullptr) {
            onDestroy(user);
        }
    }

    ReplicatedSpark(const ReplicatedSpark&) noexcept = default;
    ReplicatedSpark& operator=(const ReplicatedSpark&) noexcept = default;

    ROCKS_PROPERTY() int32 heat = 0;

    ROCKS_NATIVE() void (*onDestroy)(void* user) noexcept = nullptr;
    ROCKS_NATIVE() void* user = nullptr;
};

// 이전 값을 복사하지 못할 수 있는 값이다.
ROCKS_STRUCT()
struct ReplicatedCargo {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 weight = 0;

    ROCKS_NATIVE() ReplicatedSeal seal;
};

// ReplicatedListener의 함수 하나가 불린 것이다. 그 함수가 받지 않는 것은 비어 있다.
struct ReplicatedCall {
    StringView name; // "Apply.power", "On.charge"
    int32 previous = 0;
    const NetElementChanges<NetList<int32>>* items = nullptr;
    const NetElementChanges<NetMap<int32, int32>>* counts = nullptr;
    const NetElementChanges<NetArray<ReplicatedCargo>>* crates = nullptr;
};

ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API ReplicatedListener : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ReplicatedListener(Allocator& allocator) noexcept
        : items(allocator), counts(allocator), hit(allocator), sparks(allocator), ranks(allocator),
          links(allocator), crates(allocator) {
    }

    ROCKS_PROPERTY(Replicated, Notify, Apply = "ApplyPower", OnReplicated = "OnPower")
    int32 power = 0;
    ROCKS_PROPERTY(Replicated, Notify, OnReplicated = "OnCharge") int32 charge = 0;
    ROCKS_PROPERTY(Replicated, Notify, OnReplicated = "OnItems") NetList<int32> items;
    ROCKS_PROPERTY(Replicated, OnReplicated = "OnCounts") NetMap<int32, int32> counts;
    ROCKS_PROPERTY(Replicated, NetSplit, OnReplicated = "OnHit") ReplicatedHit hit;
    ROCKS_PROPERTY(Replicated, OnReplicated = "OnPair") ObjectRef<ReplicatedWriter> pair[2];
    ROCKS_PROPERTY(Replicated, Transient, OnReplicated = "OnLeader") WeakObjectRef<Object> leader;
    ROCKS_PROPERTY(Replicated) int32 quiet = 0;
    ROCKS_PROPERTY(Replicated) Array<ReplicatedSpark> sparks;
    // 구독자만 듣는다.
    ROCKS_PROPERTY(Replicated, Notify) NetSet<int32> ranks;
    // 원소마다 할당하며 쓰므로 중간에 멈출 수 있다.
    ROCKS_PROPERTY(Replicated, Notify, OnReplicated = "OnLinks")
    ObjectRefMap<int32, ReplicatedWriter> links;
    ROCKS_PROPERTY(Replicated, Notify, OnReplicated = "OnCargo") ReplicatedCargo cargo;
    ROCKS_PROPERTY(Replicated, Notify, OnReplicated = "OnCrates") NetArray<ReplicatedCargo> crates;

    ROCKS_SETTER(SetPower, power)
    ROCKS_SETTER(SetCharge, charge)

    // 함수가 불릴 때마다 부른다.
    ROCKS_NATIVE()
    void (*onCall)(void* user, ReplicatedListener& self,
                   const ReplicatedCall& call) noexcept = nullptr;
    ROCKS_NATIVE() void* user = nullptr;

private:
    void Tell(const ReplicatedCall& call) noexcept {
        if (onCall != nullptr) {
            onCall(user, *this, call);
        }
    }

    void ApplyPower() noexcept {
        Tell({.name = "Apply.power"});
    }

    void OnPower() noexcept {
        Tell({.name = "On.power"});
    }

    void OnCharge(int32 previous) noexcept {
        Tell({.name = "On.charge", .previous = previous});
    }

    void OnItems(const NetElementChanges<NetList<int32>>& changes) noexcept {
        Tell({.name = "On.items", .items = &changes});
    }

    void OnCounts(const NetElementChanges<NetMap<int32, int32>>& changes) noexcept {
        Tell({.name = "On.counts", .counts = &changes});
    }

    void OnHit() noexcept {
        Tell({.name = "On.hit"});
    }

    void OnPair() noexcept {
        Tell({.name = "On.pair"});
    }

    void OnLinks() noexcept {
        Tell({.name = "On.links"});
    }

    void OnCargo(const ReplicatedCargo& previous) noexcept {
        Tell({.name = "On.cargo", .previous = previous.weight});
    }

    void OnCrates(const NetElementChanges<NetArray<ReplicatedCargo>>& changes) noexcept {
        Tell({.name = "On.crates", .crates = &changes});
    }

    void OnLeader() noexcept {
        Tell({.name = "On.leader"});
    }
};

} // namespace rocks::reflection_fixture
