#include "InputAssetScene.h"

#include <AssetTestFixtures/CombinationAssets.generated.h>
#include <AssetTestFixtures/CombinationAssets.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <InputActions/Haptics/HapticAttenuation.generated.h>
#include <InputActions/Haptics/HapticAttenuation.h>
#include <InputActions/Haptics/HapticPlayer.h>
#include <InputActions/InputAssetAccess.h>
#include <InputActions/InputContextCollect.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>

// 입력 에셋 타입 시험이다(Docs/Design/InputActions 2.8절 — IA6a): Asset 기반과 필드, 쿠킹 패키지
// 로드와 lease로 모으기(Hard 참조 액션 함께 로드·하위 객체 액션·source에서 모은 bundle과 같음),
// 실효 id(대표 에셋은 AssetId), 도우미 오류(TypeMismatch·무효·회수 lease·다른 스레드·할당 실패마다
// — 출력 그대로), 진동 효과 사본과 lease 재생.
using namespace rocks;
using namespace rocks::input;
using namespace rocks::input_asset_test;
namespace input_asset_tests_file {

namespace {

constexpr uint64 JumpPackage = 1;
constexpr uint64 MovePackage = 2;
constexpr uint64 ContextPackage = 3;
constexpr uint64 HapticPackage = 4;
constexpr uint64 IgnoredLow = 10;
constexpr uint64 FireLow = 12;
constexpr uint64 UntouchedLow = 99;
constexpr float EffectSeconds = 0.5f;
constexpr float HoldSeconds = 0.4f;
constexpr float DeadZoneLower = 0.2f;
constexpr float DeadZoneUpper = 0.9f;
constexpr float CurveMiddle = 0.25f;
constexpr double TickSeconds = 0.1;
constexpr uint32 MaxAllocationAttempts = 512;

// owner(Owner)의 curveAssets에 커브 에셋 참조를 더한다(owner Borrow를 쥔다 — 2.9절 IA9).
template <class Owner>
bool AddCurveRef(ObjectRegistry& source, ObjectHandle owner, ObjectHandle curve) noexcept {
    return asset_test::WithBorrow<Owner>(source, owner, [&](Owner& value) {
        return source.AddReference(source.OwnerAccess(), owner, value.curveAssets, curve).IsOk();
    });
}

bool AddTrigger(Array<InputTrigger>& triggers, InputTriggerType type) noexcept {
    InputTrigger trigger;
    trigger.type = type;
    trigger.holdTime = HoldSeconds;
    return triggers.TryPushBack(trigger).IsOk();
}

bool AddModifier(Array<InputModifier>& modifiers, Allocator& allocator,
                 InputModifierKind kind) noexcept {
    InputModifier modifier(allocator);
    modifier.kind = kind;
    modifier.lowerThreshold = DeadZoneLower;
    modifier.upperThreshold = DeadZoneUpper;
    modifier.negateX = false;
    if (kind == InputModifierKind::ResponseCurveUser) {
        if (!modifier.responseX.TryAddKey(0.0f, 0.0f) ||
            !modifier.responseX.TryAddKey(0.5f, CurveMiddle) ||
            !modifier.responseX.TryAddKey(1.0f, 1.0f)) {
            return false;
        }
    }

    return modifiers.TryPushBack(Move(modifier)).IsOk();
}

// Jump 매핑 metadata(ComboPoint) 값이다.
constexpr int32 MetadataX = 7;
constexpr const char* MetadataLabel = "Bar";

bool SetMapping(Optional<PlayerMappingSettings>& out, Allocator& allocator,
                const char* name) noexcept {
    PlayerMappingSettings mapping(allocator);
    String profile(allocator);
    if (!mapping.name.TryAssign(name) || !profile.TryAssign("Default") ||
        !mapping.supportedProfiles.TryPushBack(Move(profile))) {
        return false;
    }

    (void)out.Emplace(Move(mapping));
    return true;
}

// 대표 에셋의 적힌 id를 무시했다는 경고 수를 센다.
class IgnoredIdCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        ignored += event.message.Contains("(InputAssetIdIgnored)") ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 ignored = 0;
};

// 시험 하나 동안 경고를 IgnoredIdCounter로 모은다.
struct IgnoredIdLogs {
    IgnoredIdLogs() noexcept : system(allocator, Config()), installed(system) {
        started = system.Start().IsOk() && system.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    // 지금까지 모은 경고 수다.
    uint32 Pump() noexcept {
        (void)system.Pump();
        return counter.ignored;
    }

    SystemAllocator allocator;
    IgnoredIdCounter counter;
    LogSystem system;
    LogInstallScope installed;
    bool started = false;
};

// 액션 둘(다른 패키지 — 트리거·모디파이어·매핑 설정을 채운다)과 컨텍스트 패키지 안 하위 액션,
// 그것을 쓰는 컨텍스트(바인딩 트리거·모디파이어·매핑 설정·프로필 override·등록 횟수 세기), 진동
// 효과 에셋을 만든다. fireId는 하위 액션의 id다.
bool BuildScene(InputAssetScene& scene, Allocator& allocator, const Guid& fireId) noexcept {
    ObjectRegistry& source = scene.Source();
    const ObjectHandle jump = scene.AddAction(JumpPackage, InputValueType::Boolean);
    const ObjectHandle move = scene.AddAction(MovePackage, InputValueType::Axis2D);
    const ObjectHandle context = scene.AddContext(ContextPackage);
    const ObjectHandle fire =
        scene.AddInnerAction(ContextPackage, "Fire", fireId, InputValueType::Boolean);
    if (jump.IsNull() || move.IsNull() || context.IsNull() || fire.IsNull()) {
        return false;
    }

    InputAction* jumpValue = asset_test::Pointer<InputAction>(source, jump);
    InputAction* moveValue = asset_test::Pointer<InputAction>(source, move);
    InputContext* contextValue = asset_test::Pointer<InputContext>(source, context);
    if (jumpValue == nullptr || moveValue == nullptr || contextValue == nullptr) {
        return false;
    }

    jumpValue->settings.consumeInput = false;
    jumpValue->settings.triggerWhenPaused = true;
    moveValue->settings.accumulation = ActionAccumulation::Cumulative;
    if (!AddTrigger(jumpValue->settings.triggers, InputTriggerType::Hold) ||
        !SetMapping(jumpValue->settings.mappingSettings, allocator, "Jump") ||
        !AddModifier(moveValue->settings.modifiers, allocator, InputModifierKind::DeadZone) ||
        !AddModifier(moveValue->settings.modifiers, allocator,
                     InputModifierKind::ResponseCurveUser)) {
        return false;
    }

    // 매핑 metadata(IA11 — 2.5절)도 쿠킹을 지나 같은 값이다.
    InstancedStruct<>& metadata = jumpValue->settings.mappingSettings->metadata;
    if (!metadata.Emplace<asset_fixture::ComboPoint>(source.Types(), allocator)) {
        return false;
    }

    asset_fixture::ComboPoint* point = metadata.Get<asset_fixture::ComboPoint>();
    if (point == nullptr || !point->label.TryAssign(StringView(MetadataLabel))) {
        return false;
    }

    point->x = MetadataX;

    // 바인딩은 액션의 실효 id를 적는다(대표 에셋이면 AssetId).
    if (!scene.LinkAction(context, jump) || !scene.LinkAction(context, move) ||
        !scene.LinkAction(context, fire) ||
        !scene.AddBinding(context, AssetGuid(JumpPackage), "SpaceBar") ||
        !scene.AddBinding(context, AssetGuid(MovePackage), "Gamepad_Left2D") ||
        !scene.AddBinding(context, fireId, "LeftMouseButton")) {
        return false;
    }

    InputContextData& data = contextValue->data;
    data.registrationTracking = ContextRegistrationTracking::CountRegistrations;
    if (!AddTrigger(data.bindings[0].triggers, InputTriggerType::Pressed) ||
        !AddModifier(data.bindings[1].modifiers, allocator, InputModifierKind::Negate) ||
        !SetMapping(data.bindings[1].mappingSettings, allocator, "MoveStick")) {
        return false;
    }

    InputProfileBindings southpaw(allocator);
    InputBinding right(allocator);
    right.action = AssetGuid(MovePackage);
    if (!southpaw.profile.TryAssign("Southpaw") || !right.key.TryAssign("Gamepad_Right2D") ||
        !southpaw.bindings.TryPushBack(Move(right)) ||
        !data.profileOverrides.TryPushBack(Move(southpaw))) {
        return false;
    }

    return !scene.AddHaptic(HapticPackage, EffectSeconds).IsNull();
}

bool SameTriggers(Span<const InputTrigger> left, Span<const InputTrigger> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].type != right[index].type ||
            left[index].holdTime != right[index].holdTime ||
            left[index].actuationThreshold != right[index].actuationThreshold) {
            return false;
        }
    }

    return true;
}

bool SameModifiers(Span<const InputModifier> left, Span<const InputModifier> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const InputModifier& a = left[index];
        const InputModifier& b = right[index];
        if (a.kind != b.kind || a.lowerThreshold != b.lowerThreshold ||
            a.upperThreshold != b.upperThreshold || a.negateX != b.negateX ||
            a.responseX.KeyCount() != b.responseX.KeyCount() ||
            a.responseX.Evaluate(0.5f) != b.responseX.Evaluate(0.5f)) {
            return false;
        }
    }

    return true;
}

// 매핑 metadata가 같은지다(시험은 ComboPoint만 담는다 — 그 밖의 형은 다르다고 본다).
bool SameMetadata(const InstancedStruct<>& left, const InstancedStruct<>& right) noexcept {
    if (left.IsEmpty() || right.IsEmpty()) {
        return left.IsEmpty() == right.IsEmpty();
    }

    const asset_fixture::ComboPoint* a = left.Get<asset_fixture::ComboPoint>();
    const asset_fixture::ComboPoint* b = right.Get<asset_fixture::ComboPoint>();
    return a != nullptr && b != nullptr && a->x == b->x && a->label.View() == b->label.View();
}

bool SameMapping(const Optional<PlayerMappingSettings>& left,
                 const Optional<PlayerMappingSettings>& right) noexcept {
    if (left.HasValue() != right.HasValue()) {
        return false;
    }

    if (!left.HasValue()) {
        return true;
    }

    if (left->name.View() != right->name.View() ||
        left->supportedProfiles.Size() != right->supportedProfiles.Size()) {
        return false;
    }

    for (usize index = 0; index < left->supportedProfiles.Size(); ++index) {
        if (left->supportedProfiles[index].View() != right->supportedProfiles[index].View()) {
            return false;
        }
    }

    return SameMetadata(left->metadata, right->metadata);
}

bool SameBindings(Span<const InputBinding> left, Span<const InputBinding> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const InputBinding& a = left[index];
        const InputBinding& b = right[index];
        if (a.action != b.action || a.key.View() != b.key.View() ||
            !SameTriggers(a.triggers.View(), b.triggers.View()) ||
            !SameModifiers(a.modifiers.View(), b.modifiers.View()) ||
            !SameMapping(a.mappingSettings, b.mappingSettings)) {
            return false;
        }
    }

    return true;
}

const InputActionData* FindAction(const InputContextBundle& bundle, const Guid& id) noexcept {
    for (const InputActionData& action : bundle.actions) {
        if (action.id == id) {
            return &action;
        }
    }

    return nullptr;
}

// 두 bundle이 채운 필드(컨텍스트·액션·바인딩·프로필 override·등록 방식)에서 같은지다. 액션은 id로
// 짝짓는다.
bool SameBundle(const InputContextBundle& left, const InputContextBundle& right) noexcept {
    if (left.id != right.id || left.actions.Size() != right.actions.Size() ||
        left.data.registrationTracking != right.data.registrationTracking ||
        !SameBindings(left.data.bindings.View(), right.data.bindings.View()) ||
        left.data.profileOverrides.Size() != right.data.profileOverrides.Size()) {
        return false;
    }

    for (usize index = 0; index < left.data.profileOverrides.Size(); ++index) {
        const InputProfileBindings& a = left.data.profileOverrides[index];
        const InputProfileBindings& b = right.data.profileOverrides[index];
        if (a.profile.View() != b.profile.View() ||
            !SameBindings(a.bindings.View(), b.bindings.View())) {
            return false;
        }
    }

    for (const InputActionData& action : left.actions) {
        const InputActionData* other = FindAction(right, action.id);
        if (other == nullptr) {
            return false;
        }

        const InputActionSettings& a = action.settings;
        const InputActionSettings& b = other->settings;
        if (a.valueType != b.valueType || a.consumeInput != b.consumeInput ||
            a.triggerWhenPaused != b.triggerWhenPaused || a.accumulation != b.accumulation ||
            !SameTriggers(a.triggers.View(), b.triggers.View()) ||
            !SameModifiers(a.modifiers.View(), b.modifiers.View()) ||
            !SameMapping(a.mappingSettings, b.mappingSettings)) {
            return false;
        }
    }

    return true;
}

// type 스키마의 필드(기반 필드가 앞에 온다) 중 name이 있으면 그 flags를, 없으면 Max를 돌려준다.
// count에 필드 수를 쓴다.
uint32 SchemaFieldFlags(TypeRegistry& types, TypeId type, StringView name, usize& count) noexcept {
    auto lease = types.Acquire(type);
    if (!lease) {
        return NumericLimits<uint32>::Max();
    }

    const TypeSchema& schema = lease.Value().Schema();
    count = schema.fields.Size();
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.flags;
        }
    }

    return NumericLimits<uint32>::Max();
}

struct OtherThreadCollect {
    InputAssetScene* scene = nullptr;
    const AssetLease* lease = nullptr;
    InputContextBundle* bundle = nullptr;
    ErrorCode error = ErrorCode::None;
};

void CollectOnOtherThread(void* context) noexcept {
    auto* call = static_cast<OtherThreadCollect*>(context);
    auto collected = CollectInputContext(*call->scene->manager, *call->lease, *call->bundle);
    call->error = collected ? ErrorCode::None : collected.Error();
}

} // namespace

// 2.8절: 입력 에셋 클래스는 Asset 파생이다. 필드는 기반 Asset의 assetId_(Transient) 하나에 자기
// 필드(InputAction id·settings·curveAssets, InputContext id·actions·data·curveAssets,
// HapticEffectAsset effect·curveAssets)를 더한
// 것이다. 코드로 만든 객체는 assetId가 null이라 실효 id가 id 그대로다.
TEST(InputAssets_ReflectionShape) {
    asset_test::AssetEnv env;
    InputAssetScene scene(env);
    REQUIRE(scene.Ready());
    const TypeId asset = GeneratedType<Asset>::Id();
    for (const TypeId type :
         {TypeIdOf<InputAction>(), TypeIdOf<InputContext>(), TypeIdOf<HapticEffectAsset>()}) {
        auto derived = env.types.IsA(type, asset);
        CHECK(derived && derived.Value());
    }

    constexpr uint32 Missing = NumericLimits<uint32>::Max();
    usize count = 0;
    CHECK(SchemaFieldFlags(env.types, TypeIdOf<HapticEffectAsset>(), "effect", count) != Missing);
    CHECK(SchemaFieldFlags(env.types, TypeIdOf<HapticEffectAsset>(), "curveAssets", count) !=
          Missing);
    CHECK(count == 3);
    CHECK(SchemaFieldFlags(env.types, TypeIdOf<InputAction>(), "id", count) != Missing);
    CHECK(SchemaFieldFlags(env.types, TypeIdOf<InputAction>(), "settings", count) != Missing);
    CHECK(SchemaFieldFlags(env.types, TypeIdOf<InputAction>(), "curveAssets", count) != Missing);
    CHECK(count == 4);
    CHECK(SchemaFieldFlags(env.types, TypeIdOf<InputContext>(), "actions", count) != Missing);
    CHECK(SchemaFieldFlags(env.types, TypeIdOf<InputContext>(), "data", count) != Missing);
    CHECK(SchemaFieldFlags(env.types, TypeIdOf<InputContext>(), "curveAssets", count) != Missing);
    CHECK(count == 5);
    // ChordBlocker는 데이터에 있을 수 있지만 고르기 목록과 텍스트 입력에는 없다(9.6절). 나머지
    // 종류는 고를 수 있다.
    auto triggers = env.types.AcquireValueType(TypeIdOf<InputTriggerType>(), TypeKind::Enum);
    REQUIRE(triggers.IsOk());
    uint32 hidden = 0;
    for (const EnumeratorSchema& enumerator : triggers.Value().Enum().values) {
        if ((enumerator.flags & static_cast<uint32>(EnumeratorFlags::Hidden)) != 0) {
            ++hidden;
            CHECK(enumerator.value == static_cast<int64>(InputTriggerType::ChordBlocker));
        }
    }

    CHECK(hidden == 1);

    const uint32 assetIdFlags = SchemaFieldFlags(env.types, asset, "assetId_", count);
    REQUIRE(assetIdFlags != Missing);
    CHECK(count == 1);
    CHECK((assetIdFlags & static_cast<uint32>(FieldFlags::Transient)) != 0);

    InputAction action(env.allocator);
    action.id = Id(FireLow);
    CHECK(action.Id() == AssetId{});
    CHECK(action.EffectiveId() == Id(FireLow));
    action.id = Guid{};
    CHECK(action.EffectiveId() == Guid{});
}

// 쿠킹 패키지: 컨텍스트를 로드하면 Hard 참조 액션 패키지도 함께 로드되고, lease로 모은 bundle은
// source Registry에서 모은 bundle과 같다(트리거·모디파이어 커브·매핑 설정·프로필 override·등록
// 방식·하위 객체 액션까지). 로드한 대표 에셋은 assetId를 받는다.
TEST(InputAssets_CookedContextMatchesSource) {
    asset_test::AssetEnv env;
    InputAssetScene scene(env);
    REQUIRE(scene.Ready());
    REQUIRE(BuildScene(scene, env.allocator, Id(FireLow)));
    REQUIRE(scene.Start());
    ObjectRegistry& source = scene.Source();
    {
        auto lease = scene.Load(ContextPackage);
        REQUIRE(lease);
        CHECK(scene.IsLoaded(JumpPackage) && scene.IsLoaded(MovePackage));
        InputContextBundle bundle(env.allocator);
        REQUIRE(CollectInputContext(*scene.manager, lease.Value(), bundle));
        CHECK(ValidateInputContextBundle(bundle));
        CHECK(bundle.id == AssetGuid(ContextPackage));
        REQUIRE(bundle.actions.Size() == 3);
        CHECK(FindAction(bundle, Id(FireLow)) != nullptr);
        REQUIRE(bundle.data.bindings.Size() == 3);
        CHECK(bundle.data.bindings[0].key.View() == "SpaceBar");
        CHECK(bundle.data.registrationTracking == ContextRegistrationTracking::CountRegistrations);

        // source에서 모은 bundle(쿠킹 전 같은 객체)과 같다.
        const ObjectHandle sourceContext = scene.SourceAsset(ContextPackage);
        REQUIRE(!sourceContext.IsNull());
        InputContextBundle expected(env.allocator);
        REQUIRE(CollectInputContext(source, source.OwnerAccess(), sourceContext, expected));
        CHECK(SameBundle(expected, bundle));
        // 비교가 헛되지 않게: 쿠킹한 Jump 매핑 metadata가 담긴 값이다(IA11).
        const InputActionData* jumpData = FindAction(bundle, AssetGuid(JumpPackage));
        REQUIRE(jumpData != nullptr && jumpData->settings.mappingSettings.HasValue());
        const asset_fixture::ComboPoint* point =
            jumpData->settings.mappingSettings->metadata.Get<asset_fixture::ComboPoint>();
        REQUIRE(point != nullptr);
        CHECK(point->x == MetadataX && point->label.View() == StringView(MetadataLabel));

        bool identified = false;
        REQUIRE(scene.manager->With(lease.Value(), [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = scene.manager->Registry();
            InputContext* context = asset_test::Pointer<InputContext>(registry, object);
            identified = context != nullptr && context->Id() == asset_test::FixedId(ContextPackage);
        }));
        CHECK(identified);
    }
}

// 실효 id(IAD20): 대표 에셋은 적힌 id를 쓰지 않고 언제나 AssetId를 쓴다. 적힌 id마다 Warning을
// 낸다. 하위 객체 액션은 적은 id가 실효 id이고 Warning이 없다.
TEST(InputAssets_RepresentativeIgnoresWrittenId) {
    asset_test::AssetEnv env;
    InputAssetScene scene(env);
    REQUIRE(scene.Ready());
    REQUIRE(BuildScene(scene, env.allocator, Id(FireLow)));
    ObjectRegistry& source = scene.Source();
    {
        InputAction* jump =
            asset_test::Pointer<InputAction>(source, scene.SourceAsset(JumpPackage));
        InputContext* context =
            asset_test::Pointer<InputContext>(source, scene.SourceAsset(ContextPackage));
        HapticEffectAsset* haptic =
            asset_test::Pointer<HapticEffectAsset>(source, scene.SourceAsset(HapticPackage));
        REQUIRE(jump != nullptr && context != nullptr && haptic != nullptr);
        jump->id = Id(IgnoredLow);
        context->id = Id(IgnoredLow);
        haptic->effect.id = Id(IgnoredLow);
        CHECK(jump->EffectiveId() == AssetGuid(JumpPackage));
        CHECK(context->EffectiveId() == AssetGuid(ContextPackage));
        CHECK(haptic->EffectiveId() == AssetGuid(HapticPackage));
    }

    REQUIRE(scene.Start());
    IgnoredIdLogs logs;
    REQUIRE(logs.started);
    {
        auto context = scene.Load(ContextPackage);
        auto haptic = scene.Load(HapticPackage);
        REQUIRE(context && haptic);
        InputContextBundle bundle(env.allocator);
        REQUIRE(CollectInputContext(*scene.manager, context.Value(), bundle));
        CHECK(bundle.id == AssetGuid(ContextPackage));
        CHECK(FindAction(bundle, AssetGuid(JumpPackage)) != nullptr);
        CHECK(FindAction(bundle, AssetGuid(MovePackage)) != nullptr);
        CHECK(FindAction(bundle, Id(FireLow)) != nullptr);
        CHECK(ValidateInputContextBundle(bundle));
        // 컨텍스트와 Jump다. Move는 적힌 id가 없고 Fire는 하위 객체다.
        CHECK(logs.Pump() == 2);

        HapticEffect effect(env.allocator);
        REQUIRE(CopyHapticEffect(*scene.manager, haptic.Value(), effect));
        CHECK(effect.id == AssetGuid(HapticPackage));
        CHECK(logs.Pump() == 3);
    }
}

// 하위 객체 액션은 대표 에셋이 아니라 AssetId가 없다. id를 0으로 두면 실효 id도 0이라 검증이
// ActionIdMissing으로 거부한다(2.8절 — 하위 액션은 id를 직접 적는다).
TEST(InputAssets_InnerActionNeedsExplicitId) {
    asset_test::AssetEnv env;
    InputAssetScene scene(env);
    REQUIRE(scene.Ready());
    REQUIRE(BuildScene(scene, env.allocator, Guid{}));
    REQUIRE(scene.Start());
    {
        auto context = scene.Load(ContextPackage);
        REQUIRE(context);
        InputContextBundle bundle(env.allocator);
        REQUIRE(CollectInputContext(*scene.manager, context.Value(), bundle));
        CHECK(FindAction(bundle, Guid{}) != nullptr);
        InputDataDiagnostic diagnostic;
        CHECK(ValidateInputContextBundle(bundle, &diagnostic).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(diagnostic.issue == InputDataIssue::ActionIdMissing);
    }
}

// 도우미 오류: 대표 에셋 타입이 다르면 TypeMismatch, 빈·회수 lease는 StaleHandle, 다른 스레드는
// WrongThread이고 모두 출력이 그대로다.
TEST(InputAssets_HelperErrorsKeepOutput) {
    asset_test::AssetEnv env;
    InputAssetScene scene(env);
    REQUIRE(scene.Ready());
    REQUIRE(BuildScene(scene, env.allocator, Id(FireLow)));
    REQUIRE(scene.Start());
    {
        auto action = scene.Load(JumpPackage);
        auto context = scene.Load(ContextPackage);
        REQUIRE(action && context);

        InputContextBundle bundle(env.allocator);
        bundle.id = Id(UntouchedLow);
        CHECK(CollectInputContext(*scene.manager, action.Value(), bundle).Error() ==
              ErrorCode::TypeMismatch);
        CHECK(bundle.id == Id(UntouchedLow) && bundle.actions.IsEmpty());

        HapticEffect effect(env.allocator);
        effect.id = Id(UntouchedLow);
        CHECK(CopyHapticEffect(*scene.manager, context.Value(), effect).Error() ==
              ErrorCode::TypeMismatch);
        CHECK(effect.id == Id(UntouchedLow) && effect.channels.IsEmpty());

        const AssetLease empty;
        CHECK(CollectInputContext(*scene.manager, empty, bundle).Error() == ErrorCode::StaleHandle);
        CHECK(CopyHapticEffect(*scene.manager, empty, effect).Error() == ErrorCode::StaleHandle);
        CHECK(bundle.id == Id(UntouchedLow) && effect.id == Id(UntouchedLow));

        // 회수된 lease(scope Revoke).
        auto scope = scene.manager->CreateScope();
        REQUIRE(scope);
        AssetRequest request;
        request.id = asset_test::FixedId(HapticPackage);
        request.scope = &scope.Value();
        auto scoped = scene.manager->LoadBlocking(request, "InputAssetTests.Scoped");
        REQUIRE(scoped);
        REQUIRE(scope.Value().Revoke());
        CHECK(!scoped.Value().IsValid());
        CHECK(CopyHapticEffect(*scene.manager, scoped.Value(), effect).Error() ==
              ErrorCode::StaleHandle);
        CHECK(effect.id == Id(UntouchedLow));

        // 다른 스레드(만들고 Join — 결정적).
        OtherThreadCollect call{&scene, &context.Value(), &bundle};
        platform::Thread thread;
        REQUIRE(thread.Start(CollectOnOtherThread, &call) == platform::ThreadStatus::Success);
        REQUIRE(thread.Join() == platform::ThreadStatus::Success);
        CHECK(call.error == ErrorCode::WrongThread);
        CHECK(bundle.id == Id(UntouchedLow) && bundle.actions.IsEmpty());
    }
}

// 할당 실패: 출력 allocator의 N번째 할당을 실패시키며 N을 1부터 늘린다. 실패마다 OutOfMemory이고
// 출력은 그대로이며, 실패가 끝나면 성공한다.
TEST(InputAssets_AllocationFailuresKeepOutput) {
    asset_test::AssetEnv env;
    InputAssetScene scene(env);
    REQUIRE(scene.Ready());
    REQUIRE(BuildScene(scene, env.allocator, Id(FireLow)));
    REQUIRE(scene.Start());
    {
        auto context = scene.Load(ContextPackage);
        auto haptic = scene.Load(HapticPackage);
        REQUIRE(context && haptic);
        bool collected = false;
        uint32 collectFailures = 0;
        for (uint32 attempt = 1; attempt <= MaxAllocationAttempts && !collected; ++attempt) {
            test::NFailAllocator failing(env.allocator);
            failing.FailOnAttempt(attempt);
            InputContextBundle bundle(failing);
            bundle.id = Id(UntouchedLow);
            auto result = CollectInputContext(*scene.manager, context.Value(), bundle);
            if (result) {
                collected = true;
                CHECK(bundle.id == AssetGuid(ContextPackage));
            } else {
                ++collectFailures;
                CHECK(result.Error() == ErrorCode::OutOfMemory);
                CHECK(bundle.id == Id(UntouchedLow) && bundle.actions.IsEmpty() &&
                      bundle.data.bindings.IsEmpty());
            }
        }

        CHECK(collected && collectFailures > 0);

        bool copied = false;
        uint32 copyFailures = 0;
        for (uint32 attempt = 1; attempt <= MaxAllocationAttempts && !copied; ++attempt) {
            test::NFailAllocator failing(env.allocator);
            failing.FailOnAttempt(attempt);
            HapticEffect effect(failing);
            effect.id = Id(UntouchedLow);
            auto result = CopyHapticEffect(*scene.manager, haptic.Value(), effect);
            if (result) {
                copied = true;
                CHECK(effect.id == AssetGuid(HapticPackage) && effect.channels.Size() == 1);
            } else {
                ++copyFailures;
                CHECK(result.Error() == ErrorCode::OutOfMemory);
                CHECK(effect.id == Id(UntouchedLow) && effect.channels.IsEmpty());
            }
        }

        CHECK(copied && copyFailures > 0);
    }
}

// 진동 효과: 사본은 원본과 같다. lease 재생의 실패(빈 lease StaleHandle·다른 타입 TypeMismatch)는
// 재생 목록을 바꾸지 않는다. 성공한 재생은 lease를 놓고 패키지가 Discard된 뒤에도 사본으로 돈다.
TEST(InputAssets_HapticCopyAndPlay) {
    asset_test::AssetEnv env;
    InputAssetScene scene(env);
    REQUIRE(scene.Ready());
    REQUIRE(BuildScene(scene, env.allocator, Id(FireLow)));
    REQUIRE(scene.Start());
    HapticPlayer player(env.allocator);
    {
        auto lease = scene.Load(HapticPackage);
        auto context = scene.Load(ContextPackage);
        REQUIRE(lease && context);
        HapticEffect effect(env.allocator);
        REQUIRE(CopyHapticEffect(*scene.manager, lease.Value(), effect));
        CHECK(effect.id == AssetGuid(HapticPackage));
        REQUIRE(effect.channels.Size() == 1);
        CHECK(effect.Duration() == EffectSeconds);

        CHECK(player.PlayHapticEffect(*scene.manager, AssetLease(), HapticParams{}).Error() ==
              ErrorCode::StaleHandle);
        CHECK(player.PlayHapticEffect(*scene.manager, context.Value(), HapticParams{}).Error() ==
              ErrorCode::TypeMismatch);
        CHECK(player.ActiveEffectCount() == 0);

        REQUIRE(player.PlayHapticEffect(*scene.manager, lease.Value(), HapticParams{}));
        CHECK(player.ActiveEffectCount() == 1);
        CHECK(scene.Leases(HapticPackage) == 1);
    }

    // lease를 놓고 Pump하면 패키지가 Discard된다 — 재생은 사본으로 계속 돈다.
    CHECK(scene.LeasesAfterPump(HapticPackage) == 0);
    CHECK(!scene.IsLoaded(HapticPackage));
    HapticUpdateContext tick;
    tick.deltaSeconds = TickSeconds;
    tick.unscaledDeltaSeconds = TickSeconds;
    const MotorValues motors = player.Update(tick);
    CHECK(motors.leftLarge > 0.0f && motors.rightSmall > 0.0f);
}

// 2.9절 IA9: 커브 에셋 slot은 쿠킹 로드 뒤 모으기·진동 사본이 평탄화한다(액션 설정·기본 바인딩·
// 프로필 override 모디파이어, 진동 채널). 평탄화한 값은 slot이 비고 검증·재생을 통과한다. 커브 에셋
// 패키지는 소유 에셋의 Hard 참조라 함께 로드된다.
TEST(InputAssets_CurveAssetSlotsFlatten) {
    asset_test::AssetEnv env;
    InputAssetScene scene(env);
    REQUIRE(scene.Ready());
    constexpr uint64 CurvePackage = 1;
    constexpr uint64 ActionPackage = 2;
    constexpr uint64 CurveContextPackage = 3;
    constexpr uint64 CurveHapticPackage = 4;
    ObjectRegistry& source = scene.Source();
    const ObjectHandle curve = scene.AddAsset<FloatCurveAsset>(CurvePackage);
    REQUIRE(!curve.IsNull());
    FloatCurveAsset* curveValue = asset_test::Pointer<FloatCurveAsset>(source, curve);
    REQUIRE(curveValue != nullptr);
    REQUIRE(curveValue->curve.TryAddKey(0.0f, 0.0f));
    REQUIRE(curveValue->curve.TryAddKey(1.0f, 0.5f));
    REQUIRE(curveValue->curve.TryAddKey(2.0f, 3.0f));

    // 액션: 설정 모디파이어 X 축 slot 0 → 액션의 curveAssets[0].
    const ObjectHandle action = scene.AddAction(ActionPackage, InputValueType::Axis2D);
    REQUIRE(!action.IsNull());
    REQUIRE(AddCurveRef<InputAction>(source, action, curve));
    {
        InputAction* value = asset_test::Pointer<InputAction>(source, action);
        REQUIRE(value != nullptr);
        InputModifier modifier(env.allocator);
        modifier.kind = InputModifierKind::ResponseCurveUser;
        modifier.responseXAsset = 0;
        REQUIRE(value->settings.modifiers.TryPushBack(Move(modifier)));
    }

    // 컨텍스트: 기본 바인딩과 프로필 override 바인딩의 모디파이어 Y 축 slot 0.
    const ObjectHandle context = scene.AddContext(CurveContextPackage);
    REQUIRE(!context.IsNull());
    REQUIRE(scene.LinkAction(context, action));
    REQUIRE(scene.AddBinding(context, AssetGuid(ActionPackage), "Gamepad_Left2D"));
    REQUIRE(AddCurveRef<InputContext>(source, context, curve));
    {
        InputContext* value = asset_test::Pointer<InputContext>(source, context);
        REQUIRE(value != nullptr);
        InputModifier modifier(env.allocator);
        modifier.kind = InputModifierKind::ResponseCurveUser;
        modifier.responseYAsset = 0;
        InputModifier copy(env.allocator);
        REQUIRE(copy.TryCopyFrom(modifier));
        REQUIRE(value->data.bindings[0].modifiers.TryPushBack(Move(modifier)));
        InputProfileBindings profile(env.allocator);
        REQUIRE(profile.profile.TryAssign("Arcade"));
        InputBinding binding(env.allocator);
        binding.action = AssetGuid(ActionPackage);
        REQUIRE(binding.key.TryAssign("Gamepad_Right2D"));
        REQUIRE(binding.modifiers.TryPushBack(Move(copy)));
        REQUIRE(profile.bindings.TryPushBack(Move(binding)));
        REQUIRE(value->data.profileOverrides.TryPushBack(Move(profile)));
    }

    // 진동: 채널 slot 0(인라인 커브는 남지만 에셋이 이긴다).
    const ObjectHandle haptic = scene.AddHaptic(CurveHapticPackage, 5.0f);
    REQUIRE(!haptic.IsNull());
    REQUIRE(AddCurveRef<HapticEffectAsset>(source, haptic, curve));
    asset_test::Pointer<HapticEffectAsset>(source, haptic)->effect.channels[0].curveAsset = 0;
    REQUIRE(scene.Start());

    auto expectCurve = [&](const TangentCurve& value) noexcept {
        return value.KeyCount() == 3 && value.Evaluate(2.0f) == 3.0f &&
               value.Evaluate(1.0f) == 0.5f;
    };

    auto contextLease = scene.Load(CurveContextPackage);
    auto hapticLease = scene.Load(CurveHapticPackage);
    REQUIRE(contextLease && hapticLease);
    // 커브 에셋 패키지는 Hard 참조로 함께 로드되었다.
    CHECK(scene.IsLoaded(CurvePackage));
    InputContextBundle bundle(env.allocator);
    REQUIRE(CollectInputContext(*scene.manager, contextLease.Value(), bundle));
    REQUIRE(bundle.actions.Size() == 1 && bundle.actions[0].settings.modifiers.Size() == 1);
    const InputModifier& actionModifier = bundle.actions[0].settings.modifiers[0];
    CHECK(actionModifier.responseXAsset == NoCurveAssetSlot &&
          expectCurve(actionModifier.responseX));
    REQUIRE(bundle.data.bindings.Size() == 1 && bundle.data.bindings[0].modifiers.Size() == 1);
    const InputModifier& bindingModifier = bundle.data.bindings[0].modifiers[0];
    CHECK(bindingModifier.responseYAsset == NoCurveAssetSlot &&
          expectCurve(bindingModifier.responseY));
    REQUIRE(bundle.data.profileOverrides.Size() == 1);
    const InputModifier& profileModifier = bundle.data.profileOverrides[0].bindings[0].modifiers[0];
    CHECK(profileModifier.responseYAsset == NoCurveAssetSlot &&
          expectCurve(profileModifier.responseY));
    CHECK(ValidateInputContextBundle(bundle));

    HapticEffect effect(env.allocator);
    REQUIRE(CopyHapticEffect(*scene.manager, hapticLease.Value(), effect));
    REQUIRE(effect.channels.Size() == 1);
    CHECK(effect.channels[0].curveAsset == NoCurveAssetSlot &&
          expectCurve(effect.channels[0].curve));
    HapticPlayer player(env.allocator);
    CHECK(player.PlayHapticEffect(effect, HapticParams{}));

    // 평탄화되지 않은 slot은 검증·재생이 거부한다(코드로 만든 값이 번호를 적은 경우).
    InputContextBundle raw(env.allocator);
    REQUIRE(CollectInputContext(*scene.manager, contextLease.Value(), raw));
    raw.data.bindings[0].modifiers[0].responseZAsset = 3;
    InputDataDiagnostic diagnostic;
    CHECK(ValidateInputContextBundle(raw, &diagnostic).Error() == ErrorCode::InvalidArgument);
    CHECK(diagnostic.issue == InputDataIssue::UnresolvedCurveAsset);
    effect.channels[0].curveAsset = 0;
    CHECK(player.PlayHapticEffect(effect, HapticParams{}).Error() == ErrorCode::InvalidArgument);
}

// 2.9절: 진동 사본의 커브 slot이 범위 밖이면 CopyHapticEffect가 InvalidArgument이고 out은
// 그대로다(채널 수·커브·id).
TEST(InputAssets_HapticCurveSlotErrorKeepsOutput) {
    asset_test::AssetEnv env;
    InputAssetScene scene(env);
    REQUIRE(scene.Ready());
    constexpr uint64 BadHapticPackage = 1;
    const ObjectHandle haptic = scene.AddHaptic(BadHapticPackage, 5.0f);
    REQUIRE(!haptic.IsNull());
    asset_test::Pointer<HapticEffectAsset>(scene.Source(), haptic)->effect.channels[0].curveAsset =
        2;
    REQUIRE(scene.Start());
    auto lease = scene.Load(BadHapticPackage);
    REQUIRE(lease);
    HapticEffect out(env.allocator);
    out.id = Id(UntouchedLow);
    CHECK(CopyHapticEffect(*scene.manager, lease.Value(), out).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(out.id == Id(UntouchedLow) && out.channels.Size() == 0);
}

// 10.2절: 감쇠 사본은 커브 에셋을 펼친다. 잘못된 값과 다른 형식은 거부하고 출력은 그대로다.
TEST(InputAssets_HapticAttenuationCopy) {
    asset_test::AssetEnv env;
    InputAssetScene scene(env);
    REQUIRE(scene.Ready());
    constexpr uint64 CurvePackage = 1;
    constexpr uint64 InlinePackage = 2;
    constexpr uint64 CurvedPackage = 3;
    constexpr uint64 BadPackage = 4;
    constexpr uint64 OtherPackage = 5;
    ObjectRegistry& source = scene.Source();
    const ObjectHandle curve = scene.AddAsset<FloatCurveAsset>(CurvePackage);
    const ObjectHandle plain = scene.AddAsset<HapticAttenuation>(InlinePackage);
    const ObjectHandle curved = scene.AddAsset<HapticAttenuation>(CurvedPackage);
    const ObjectHandle bad = scene.AddAsset<HapticAttenuation>(BadPackage);
    REQUIRE((!curve.IsNull() && !plain.IsNull() && !curved.IsNull() && !bad.IsNull()));
    REQUIRE(!scene.AddHaptic(OtherPackage, 1.0f).IsNull());
    FloatCurveAsset* const curveValue = asset_test::Pointer<FloatCurveAsset>(source, curve);
    REQUIRE(curveValue->curve.TryAddKey(0.0f, 1.0f));
    REQUIRE(curveValue->curve.TryAddKey(1.0f, 0.25f));
    for (const ObjectHandle asset : {plain, curved}) {
        ShapeAttenuationSettings& values =
            asset_test::Pointer<HapticAttenuation>(source, asset)->attenuation;
        values.model = AttenuationModel::Custom;
        values.falloffDistance = 750.0f;
        REQUIRE(values.customCurve.TryAddKey(0.0f, 0.5f));
    }

    REQUIRE(
        asset_test::WithBorrow<HapticAttenuation>(source, curved, [&](HapticAttenuation& value) {
            return source.SetReference(source.OwnerAccess(), curved, value.customCurveAsset, curve)
                .IsOk();
        }));
    asset_test::Pointer<HapticAttenuation>(source, bad)->attenuation.coneOffset = -1.0f;
    REQUIRE(scene.Start());
    {
        ShapeAttenuationSettings out(env.allocator);
        auto plainLease = scene.Load(InlinePackage);
        auto curvedLease = scene.Load(CurvedPackage);
        auto badLease = scene.Load(BadPackage);
        auto otherLease = scene.Load(OtherPackage);
        REQUIRE((plainLease && curvedLease && badLease && otherLease));
        REQUIRE(CopyHapticAttenuation(*scene.manager, plainLease.Value(), out));
        CHECK(out.model == AttenuationModel::Custom && out.falloffDistance == 750.0f);
        CHECK(out.customCurve.KeyCount() == 1);
        REQUIRE(CopyHapticAttenuation(*scene.manager, curvedLease.Value(), out));
        CHECK(out.customCurve.KeyCount() == 2 && out.customCurve.Evaluate(1.0f) == 0.25f);

        CHECK(CopyHapticAttenuation(*scene.manager, badLease.Value(), out).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(CopyHapticAttenuation(*scene.manager, otherLease.Value(), out).Error() ==
              ErrorCode::TypeMismatch);
        CHECK(CopyHapticAttenuation(*scene.manager, AssetLease{}, out).Error() ==
              ErrorCode::StaleHandle);
        CHECK(out.falloffDistance == 750.0f && out.customCurve.KeyCount() == 2);
    }
}

} // namespace input_asset_tests_file
