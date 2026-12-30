#include "../AiLog.h"

#include <Ai/AiTypes.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Ai/Eqs/EnvQueryContextData.h>
#include <Ai/Eqs/Items/EnvQueryItemType.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActor.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActorBase.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeDirection.h>
#include <Ai/Eqs/Items/EnvQueryItemTypePoint.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Core/Math/Quaternion.h>
#include <Platform/Memory.h>
#include <Core/Text/StringBuilder.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// EQS item 형식 서술자다(UE UEnvQueryItemType_* — Docs/Design/AiRuntime 11.4절, AID65).
namespace rocks {

namespace {

// 설명 한 줄의 글자 수 상한이다(위치·회전 세 성분).
constexpr usize EqsItemDescriptionBytes = 128;

// T 값을 raw에서 읽는다(정렬을 가정하지 않는다).
template <class T>
T ReadEqsItemValue(const uint8* raw) noexcept {
    T value{};
    platform::MemoryCopy(&value, raw, sizeof(T));
    return value;
}

template <class T>
void WriteEqsItemValue(uint8* raw, const T& value) noexcept {
    platform::MemoryCopy(raw, &value, sizeof(T));
}

template <class... Args>
Result<void> AppendEqsFormatted(String& out, StringView format, const Args&... args) noexcept {
    char storage[EqsItemDescriptionBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat(format, args...); !formatted) {
        return formatted;
    }

    return out.TryAppend(text.View());
}

// 값 count개 자리를 잡는다. 실패하면 자료를 비운다.
template <class T>
Result<uint8*> PrepareEqsContextValues(EnvQueryContextData& data, const EnvQueryItemType& type,
                                       usize count) noexcept {
    data.valueType = nullptr;
    data.numValues = 0;
    data.rawData.Clear();
    if (auto sized = data.rawData.TryResize(sizeof(T) * count); !sized) {
        return Result<uint8*>::Failure(sized.Error());
    }

    data.valueType = &type;
    data.numValues = static_cast<int32>(count);
    return Result<uint8*>::Success(data.rawData.Data());
}

// Actor 뿌리 회전이다(UE GetActorRotation — 뿌리가 없으면 0, Actor가 아니면 빈 값).
Optional<Rotator<double>> EqsActorRotation(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return {};
    }

    if (root.Value().IsNull()) {
        return Optional<Rotator<double>>(Rotator<double>());
    }

    auto quaternion = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
    if (!quaternion) {
        return Optional<Rotator<double>>(Rotator<double>());
    }

    auto rotator = Rotator<double>::TryFromQuaternion(quaternion.Value());
    return Optional<Rotator<double>>(rotator ? rotator.Value() : Rotator<double>());
}

} // namespace

// --- 기반 ---

const EnvQueryItemType& EnvQueryItemType::Get() noexcept {
    static const EnvQueryItemType root("Item", 0, nullptr);
    return root;
}

bool EnvQueryItemType::IsChildOf(const EnvQueryItemType& other) const noexcept {
    for (const EnvQueryItemType* type = this; type != nullptr; type = type->parent_) {
        if (type == &other) {
            return true;
        }
    }

    return false;
}

Result<void> EnvQueryItemType::AppendDescription(World& world, const uint8* raw,
                                                 String& out) const noexcept {
    (void)world;
    (void)raw;
    return out.TryAppend("item");
}

bool EnvQueryItemType::StoreInBlackboard(World& world, BlackboardComponent& blackboard,
                                         BlackboardKey key, const uint8* raw) const noexcept {
    (void)world;
    (void)blackboard;
    (void)key;
    (void)raw;
    return false;
}

// --- VectorBase ---

const EnvQueryItemTypeVectorBase& EnvQueryItemTypeVectorBase::Get() noexcept {
    static const EnvQueryItemTypeVectorBase vectors("VectorBase", 0, &EnvQueryItemType::Get());
    return vectors;
}

Vec3d EnvQueryItemTypeVectorBase::ItemLocation(World& world, const uint8* raw) const noexcept {
    (void)world;
    (void)raw;
    return Vec3d();
}

Rotator<double> EnvQueryItemTypeVectorBase::ItemRotation(World& world,
                                                         const uint8* raw) const noexcept {
    (void)world;
    (void)raw;
    return Rotator<double>();
}

Result<void> EnvQueryItemTypeVectorBase::AppendDescription(World& world, const uint8* raw,
                                                           String& out) const noexcept {
    const Vec3d location = ItemLocation(world, raw);
    return AppendEqsFormatted(out, "(X={:.0f},Y={:.0f},Z={:.0f})", location.x, location.y,
                              location.z);
}

bool EnvQueryItemTypeVectorBase::StoreInBlackboard(World& world, BlackboardComponent& blackboard,
                                                   BlackboardKey key,
                                                   const uint8* raw) const noexcept {
    if (!blackboard.IsKeyOfKind(key, BlackboardKeyKind::Vector)) {
        return false;
    }

    if (auto written = blackboard.SetValueAsVector(key, ItemLocation(world, raw)); !written) {
        Log::Error(LogEqs, "EQS item location can't be stored in the blackboard: {Error}",
                   ErrorCodeName(written.Error()));
        return false;
    }

    return true;
}

// --- ActorBase ---

const EnvQueryItemTypeActorBase& EnvQueryItemTypeActorBase::Get() noexcept {
    static const EnvQueryItemTypeActorBase actors("ActorBase", 0,
                                                  &EnvQueryItemTypeVectorBase::Get());
    return actors;
}

ObjectHandle EnvQueryItemTypeActorBase::ItemActor(const uint8* raw) const noexcept {
    (void)raw;
    return ObjectHandle();
}

Result<void> EnvQueryItemTypeActorBase::AppendDescription(World& world, const uint8* raw,
                                                          String& out) const noexcept {
    const ObjectHandle actor = ItemActor(raw);
    const usize before = out.ByteCount();
    if (!actor.IsNull() && world.Objects().GetName(world.Access(), actor, out) &&
        out.ByteCount() != before) {
        return Result<void>::Success();
    }

    return out.TryAppend("None");
}

bool EnvQueryItemTypeActorBase::StoreInBlackboard(World& world, BlackboardComponent& blackboard,
                                                  BlackboardKey key,
                                                  const uint8* raw) const noexcept {
    if (EnvQueryItemTypeVectorBase::StoreInBlackboard(world, blackboard, key, raw)) {
        return true;
    }

    if (!blackboard.IsKeyOfKind(key, BlackboardKeyKind::Object)) {
        return false;
    }

    if (auto written = blackboard.SetValueAsObject(key, ItemActor(raw)); !written) {
        Log::Error(LogEqs, "EQS item actor can't be stored in the blackboard: {Error}",
                   ErrorCodeName(written.Error()));
        return false;
    }

    return true;
}

// --- Point ---

EnvQueryItemTypePoint::EnvQueryItemTypePoint() noexcept
    : EnvQueryItemTypeVectorBase("Point", sizeof(NavLocation), &EnvQueryItemTypeVectorBase::Get()) {
}

const EnvQueryItemTypePoint& EnvQueryItemTypePoint::Get() noexcept {
    static const EnvQueryItemTypePoint points;
    return points;
}

NavLocation EnvQueryItemTypePoint::Value(const uint8* raw) noexcept {
    return ReadEqsItemValue<NavLocation>(raw);
}

void EnvQueryItemTypePoint::SetValue(uint8* raw, const NavLocation& value) noexcept {
    WriteEqsItemValue(raw, value);
}

Result<void> EnvQueryItemTypePoint::SetContextHelper(EnvQueryContextData& data,
                                                     const Vec3d& point) noexcept {
    return SetContextHelper(data, Span<const Vec3d>(&point, 1));
}

Result<void> EnvQueryItemTypePoint::SetContextHelper(EnvQueryContextData& data,
                                                     Span<const Vec3d> points) noexcept {
    auto slots = PrepareEqsContextValues<NavLocation>(data, Get(), points.Size());
    if (!slots) {
        return Result<void>::Failure(slots.Error());
    }

    uint8* raw = slots.Value();
    for (const Vec3d& point : points) {
        SetValue(raw, NavLocation{point, InvalidNavPolyRef});
        raw += sizeof(NavLocation);
    }

    return Result<void>::Success();
}

Vec3d EnvQueryItemTypePoint::ItemLocation(World& world, const uint8* raw) const noexcept {
    (void)world;
    return Value(raw).location;
}

// --- Direction ---

EnvQueryItemTypeDirection::EnvQueryItemTypeDirection() noexcept
    : EnvQueryItemTypeVectorBase("Direction", sizeof(Vec3d), &EnvQueryItemTypeVectorBase::Get()) {
}

const EnvQueryItemTypeDirection& EnvQueryItemTypeDirection::Get() noexcept {
    static const EnvQueryItemTypeDirection directions;
    return directions;
}

Vec3d EnvQueryItemTypeDirection::Value(const uint8* raw) noexcept {
    return ReadEqsItemValue<Vec3d>(raw);
}

void EnvQueryItemTypeDirection::SetValue(uint8* raw, const Vec3d& value) noexcept {
    WriteEqsItemValue(raw, value);
}

Result<void> EnvQueryItemTypeDirection::SetContextHelper(EnvQueryContextData& data,
                                                         const Vec3d& direction) noexcept {
    return SetContextHelper(data, Span<const Vec3d>(&direction, 1));
}

Result<void> EnvQueryItemTypeDirection::SetContextHelper(EnvQueryContextData& data,
                                                         const Rotator<double>& rotation) noexcept {
    return SetContextHelper(data, Span<const Rotator<double>>(&rotation, 1));
}

Result<void> EnvQueryItemTypeDirection::SetContextHelper(EnvQueryContextData& data,
                                                         Span<const Vec3d> directions) noexcept {
    auto slots = PrepareEqsContextValues<Vec3d>(data, Get(), directions.Size());
    if (!slots) {
        return Result<void>::Failure(slots.Error());
    }

    uint8* raw = slots.Value();
    for (const Vec3d& direction : directions) {
        SetValue(raw, direction);
        raw += sizeof(Vec3d);
    }

    return Result<void>::Success();
}

Result<void>
EnvQueryItemTypeDirection::SetContextHelper(EnvQueryContextData& data,
                                            Span<const Rotator<double>> rotations) noexcept {
    auto slots = PrepareEqsContextValues<Vec3d>(data, Get(), rotations.Size());
    if (!slots) {
        return Result<void>::Failure(slots.Error());
    }

    uint8* raw = slots.Value();
    for (const Rotator<double>& rotation : rotations) {
        SetValue(raw, rotation.Vector());
        raw += sizeof(Vec3d);
    }

    return Result<void>::Success();
}

Rotator<double> EnvQueryItemTypeDirection::ItemRotation(World& world,
                                                        const uint8* raw) const noexcept {
    (void)world;
    return Rotator<double>::FromDirection(Value(raw));
}

Result<void> EnvQueryItemTypeDirection::AppendDescription(World& world, const uint8* raw,
                                                          String& out) const noexcept {
    const Rotator<double> rotation = ItemRotation(world, raw);
    return AppendEqsFormatted(out, "(P={:.0f},Y={:.0f},R={:.0f})", rotation.pitch, rotation.yaw,
                              rotation.roll);
}

// --- Actor ---

EnvQueryItemTypeActor::EnvQueryItemTypeActor() noexcept
    : EnvQueryItemTypeActorBase("Actor", sizeof(ObjectHandle), &EnvQueryItemTypeActorBase::Get()) {
}

const EnvQueryItemTypeActor& EnvQueryItemTypeActor::Get() noexcept {
    static const EnvQueryItemTypeActor actors;
    return actors;
}

ObjectHandle EnvQueryItemTypeActor::Value(const uint8* raw) noexcept {
    return ReadEqsItemValue<ObjectHandle>(raw);
}

void EnvQueryItemTypeActor::SetValue(uint8* raw, ObjectHandle value) noexcept {
    WriteEqsItemValue(raw, value);
}

Result<void> EnvQueryItemTypeActor::SetContextHelper(EnvQueryContextData& data,
                                                     ObjectHandle actor) noexcept {
    return SetContextHelper(data, Span<const ObjectHandle>(&actor, 1));
}

Result<void> EnvQueryItemTypeActor::SetContextHelper(EnvQueryContextData& data,
                                                     Span<const ObjectHandle> actors) noexcept {
    auto slots = PrepareEqsContextValues<ObjectHandle>(data, Get(), actors.Size());
    if (!slots) {
        return Result<void>::Failure(slots.Error());
    }

    uint8* raw = slots.Value();
    for (const ObjectHandle actor : actors) {
        SetValue(raw, actor);
        raw += sizeof(ObjectHandle);
    }

    return Result<void>::Success();
}

Vec3d EnvQueryItemTypeActor::ItemLocation(World& world, const uint8* raw) const noexcept {
    const ObjectHandle actor = Value(raw);
    if (actor.IsNull()) {
        return AiInvalidLocation;
    }

    auto location =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.ActorLocation(); });
    return location ? location.Value() : AiInvalidLocation;
}

Rotator<double> EnvQueryItemTypeActor::ItemRotation(World& world, const uint8* raw) const noexcept {
    const ObjectHandle actor = Value(raw);
    if (actor.IsNull()) {
        return AiInvalidRotation;
    }

    const Optional<Rotator<double>> rotation = EqsActorRotation(world, actor);
    return rotation.HasValue() ? rotation.Value() : AiInvalidRotation;
}

ObjectHandle EnvQueryItemTypeActor::ItemActor(const uint8* raw) const noexcept {
    return Value(raw);
}

} // namespace rocks
