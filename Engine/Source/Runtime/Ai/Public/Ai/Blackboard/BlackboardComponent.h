#pragma once

#include <Ai/Blackboard/BlackboardData.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/ClassRef.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Gameplay/Ai/AiBlackboardBase.h>

namespace rocks {

class Actor;
class BlackboardComponent;
struct ComponentAssetReady;

// key 값이 바뀌었을 때 부르는 관찰자다(UE FOnBlackboardChangeNotification). RemoveObserver를
// 돌려주면 등록이 풀린다.
using BlackboardObserver =
    Delegate<BlackboardNotificationResult(const BlackboardComponent&, BlackboardKey)>;

// 관찰자 등록 식별자다(0은 없음 — UE FDelegateHandle).
using BlackboardObserverHandle = uint64;
inline constexpr BlackboardObserverHandle InvalidBlackboardObserverHandle = 0;

namespace blackboard {
struct ValueContext;
} // namespace blackboard

// AI의 기억 저장소다(UE UBlackboardComponent — Docs/Design/AiRuntime 2.5절). blackboard 에셋의
// 실행 사본(BlackboardLayout)으로 초기화해 key마다 값을 가진다. 값을 쓰면 그 key 관찰자에
// 통지하고, 동기(instanceSynced) key는 같은 에셋 사슬을 쓰는 다른 blackboard에 퍼진다(AiSystem
// 필요 — AID9). Tick하지 않는다.
//
// 사용 예:
//   auto layout = BuildBlackboardLayout(assets, access, blackboardAsset, allocator);
//   (void)blackboard.InitializeBlackboard(Move(layout.Value()));
//   (void)blackboard.SetValueAsObject(targetKey, enemy);
//   auto handle = blackboard.RegisterObserver(targetKey, this, BlackboardObserver::CreateRaw(
//       this, &Brain::OnTargetChanged));
//
// 값 key는 번호판과 Name판이 있다. 읽기는 에셋 없음·key 없음·종류 다름이면 그 종류의 무효 값이다
// (false·0·None·빈 문자열·AiInvalidLocation·AiInvalidRotation·null·0 TypeId). 쓰기 오류(AID6):
// 종류 다름 TypeMismatch, 에셋 없음·key 없음 NotFound, String 할당 실패 그 오류.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Blackboard", Category = "AI")
class ROCKS_AI_API BlackboardComponent : public AiBlackboardBase {
    ROCKS_GENERATED_BODY()

public:
    explicit BlackboardComponent(Allocator& allocator) noexcept;
    ~BlackboardComponent() noexcept override;

    // --- 초기화 ---

    // layout으로 값을 만든다(UE InitializeBlackboard). null이면 InvalidArgument. 같은 에셋(Asset()
    // handle)이면 아무것도 하지 않고 성공이다(모은 값을 지킨다). 다른 에셋이면 동기 등록을 풀고 옛
    // 값을 소멸한 뒤 key 번호 순으로 기본값을 만든다. 동기 key가 있으면 AiSystem에 등록하고 같은
    // 에셋 사슬을 쓰는 다른 blackboard 중 처음으로 동기할 것에서 자기 에셋 key의 동기 값을
    // 복사한다(통지 없음). 오류(값을 소멸하고 에셋 없음 상태): 할당 실패, 동기 key인데 AiSystem이
    // 없으면 Error 로그 뒤 NotReady. 맵이 AI를 껐으면(IsAiSystemEnabled 거짓) NotReady이고 지금
    // 값은 그대로다.
    Result<void> InitializeBlackboard(SharedPtr<const BlackboardLayout> layout) noexcept;

    bool HasValidAsset() const noexcept {
        return static_cast<bool>(layout_);
    }

    // AiController 몫(6.7절): 사본이 있는지, SelfActor Object key에 actor를 넣는다(key가 없으면
    // 무동작, 쓰기 실패는 Warning).
    bool HasBlackboardAsset() const noexcept override {
        return HasValidAsset();
    }

    void SetSelfActor(ObjectHandle actor) noexcept override;

    // 동기 판단(2.6절): 자기 사본이 layout·상대 사본과 관련됐는지다(UE IsRelatedTo). 어느 쪽이든
    // 에셋이 없으면 거짓이다.
    bool IsRelatedToLayout(const BlackboardLayout& layout) const noexcept override;

    bool IsBlackboardRelatedTo(const AiBlackboardBase& other) const noexcept override;

    // 실행 사본이다(에셋 없음이면 null).
    const SharedPtr<const BlackboardLayout>& Layout() const noexcept {
        return layout_;
    }

    // 동기 판단에 쓰는 brain component handle이다(UE BrainComp — 등록 때 주인 Actor에서 찾는다).
    ObjectHandle Brain() const noexcept {
        return brain_;
    }

    // brain을 지정한다(UE CacheBrainComponent — brain이 나중에 붙을 때).
    void CacheBrainComponent(ObjectHandle brain) noexcept {
        brain_ = brain;
    }

    // --- 기본 에셋(UE DefaultBlackboardAsset — 2.11.2절) ---

    // 등록 때 사본이 없으면 로드해 넣을 blackboard 에셋이다(soft 참조 — null이면 없음).
    const SoftObjectRef<BlackboardData>& DefaultBlackboardAsset() const noexcept {
        return defaultBlackboardAsset_;
    }

    // 기본 에셋을 바꾼다. 다음 등록에서 쓴다(UE도 초기화 때 한 번 읽는다). 오류: 할당 실패(그대로).
    //
    // 사용 예:
    //   SoftObjectRef<BlackboardData> asset(allocator);
    //   (void)asset.TryAssign(guardBlackboardId, {});
    //   (void)blackboard.SetDefaultBlackboardAsset(asset);
    Result<void> SetDefaultBlackboardAsset(const SoftObjectRef<BlackboardData>& asset) noexcept;

    // 기본 에셋 로드를 기다리는지다(그동안 IsReadyToStart가 거짓 — 주인 Actor 시작을 미룬다).
    bool IsDefaultBlackboardLoadPending() const noexcept;

    // --- key 정보(UE 같은 이름 — 에셋 없음이면 무효·0·null) ---

    BlackboardKey KeyId(Name name) const noexcept;
    // 문자열 이름의 key 번호다. 스크립트가 준 이름처럼 Name이 아닌 것에 쓴다.
    BlackboardKey KeyIdByText(StringView name) const noexcept;
    Name KeyName(BlackboardKey key) const noexcept;
    const BlackboardKeyType* KeyType(BlackboardKey key) const noexcept;
    uint32 NumKeys() const noexcept;
    bool IsValidKey(BlackboardKey key) const noexcept;
    bool IsKeyInstanceSynced(BlackboardKey key) const noexcept;

    // key가 kind인지다(UE IsKeyOfType<T>).
    bool IsKeyOfKind(BlackboardKey key, BlackboardKeyKind kind) const noexcept;

    // test 사본과 함께 쓸 수 있는지다(UE IsCompatibleWith): 내 사슬에 test의 자식 에셋이 있거나,
    // 내 사슬 에셋 하나의 key 목록이 test 자식 에셋의 key 목록과 같다(이름·종류가 차례로 같음 —
    // UE FBlackboardEntry::operator==).
    bool IsCompatibleWith(const BlackboardLayout& test) const noexcept;

    // --- 읽기 ---

    bool GetValueAsBool(BlackboardKey key) const noexcept;
    bool GetValueAsBool(Name name) const noexcept;
    int32 GetValueAsInt(BlackboardKey key) const noexcept;
    int32 GetValueAsInt(Name name) const noexcept;
    float GetValueAsFloat(BlackboardKey key) const noexcept;
    float GetValueAsFloat(Name name) const noexcept;
    uint8 GetValueAsEnum(BlackboardKey key) const noexcept;
    uint8 GetValueAsEnum(Name name) const noexcept;
    Name GetValueAsName(BlackboardKey key) const noexcept;
    Name GetValueAsName(Name name) const noexcept;
    // 다음 쓰기·지우기·재초기화까지 유효하다.
    StringView GetValueAsString(BlackboardKey key) const noexcept;
    StringView GetValueAsString(Name name) const noexcept;
    Vec3d GetValueAsVector(BlackboardKey key) const noexcept;
    Vec3d GetValueAsVector(Name name) const noexcept;
    Rotator<double> GetValueAsRotator(BlackboardKey key) const noexcept;
    Rotator<double> GetValueAsRotator(Name name) const noexcept;
    // 저장한 객체가 죽었으면(파괴 대기 포함) null이다(UE weak Get()).
    ObjectHandle GetValueAsObject(BlackboardKey key) const noexcept;
    ObjectHandle GetValueAsObject(Name name) const noexcept;
    // TypeId다(0이면 없음 — AID5).
    Guid GetValueAsClass(BlackboardKey key) const noexcept;
    Guid GetValueAsClass(Name name) const noexcept;

    // Struct key 값이다(2.11.1절 — UE GetValue<UBlackboardKeyType_Struct>). structType이 key의
    // struct 형식과 다르거나 에셋·key 없음·종류 다름이면 null이다. 포인터는 그 key의 다음 쓰기·
    // 지우기·재초기화까지 유효하다.
    //
    // 사용 예:
    //   if (const PatrolPoint* point = blackboard.GetValueAsStruct<PatrolPoint>(pointKey)) { ... }
    const void* GetValueAsStruct(BlackboardKey key, const TypeId& structType) const noexcept;
    const void* GetValueAsStruct(Name name, const TypeId& structType) const noexcept;

    template <class S>
    const S* GetValueAsStruct(BlackboardKey key) const noexcept {
        return static_cast<const S*>(GetValueAsStruct(key, GeneratedType<S>::Id()));
    }

    template <class S>
    const S* GetValueAsStruct(Name name) const noexcept {
        return static_cast<const S*>(GetValueAsStruct(name, GeneratedType<S>::Id()));
    }

    // Struct key의 struct 형식이다(빈 Struct key·다른 종류·없는 key는 0).
    TypeId KeyStructType(BlackboardKey key) const noexcept;

    // --- 쓰기(AID6) ---
    //
    // 값이 바뀌었으면 그 key 관찰자에 통지하고, 동기 key면 같은 에셋 사슬을 쓰고 동기할 다른
    // blackboard에 같은 값을 쓰고 그쪽 관찰자에 통지한다(바뀜 판정 없이 — UE). 다른 blackboard의
    // String 할당 실패는 Error 로그 뒤 그 오류다(자기 값은 이미 바뀌었다).

    Result<void> SetValueAsBool(BlackboardKey key, bool value) noexcept;
    Result<void> SetValueAsBool(Name name, bool value) noexcept;
    Result<void> SetValueAsInt(BlackboardKey key, int32 value) noexcept;
    Result<void> SetValueAsInt(Name name, int32 value) noexcept;
    Result<void> SetValueAsFloat(BlackboardKey key, float value) noexcept;
    Result<void> SetValueAsFloat(Name name, float value) noexcept;
    Result<void> SetValueAsEnum(BlackboardKey key, uint8 value) noexcept;
    Result<void> SetValueAsEnum(Name name, uint8 value) noexcept;
    Result<void> SetValueAsName(BlackboardKey key, Name value) noexcept;
    Result<void> SetValueAsName(Name name, Name value) noexcept;
    Result<void> SetValueAsString(BlackboardKey key, StringView value) noexcept;
    Result<void> SetValueAsString(Name name, StringView value) noexcept;
    Result<void> SetValueAsVector(BlackboardKey key, const Vec3d& value) noexcept;
    Result<void> SetValueAsVector(Name name, const Vec3d& value) noexcept;
    Result<void> SetValueAsRotator(BlackboardKey key, const Rotator<double>& value) noexcept;
    Result<void> SetValueAsRotator(Name name, const Rotator<double>& value) noexcept;
    // Object 값은 이 World의 객체 handle이다. baseClass 검사는 하지 않는다(UE와 같다).
    Result<void> SetValueAsObject(BlackboardKey key, ObjectHandle value) noexcept;
    Result<void> SetValueAsObject(Name name, ObjectHandle value) noexcept;
    Result<void> SetValueAsClass(BlackboardKey key, const Guid& value) noexcept;
    Result<void> SetValueAsClass(Name name, const Guid& value) noexcept;

    // Struct key에 structType 형식의 value(그 struct의 살아 있는 값)를 복사한다(2.11.1절 — UE
    // SetValue<UBlackboardKeyType_Struct>). 바뀜 판정 없이 늘 통지하고 동기 key면 퍼뜨린다(UE).
    // 오류: 형식이 key의 struct 형식과 다름(빈 key 포함) TypeMismatch, null value InvalidArgument,
    // 그 밖은 위 쓰기 오류와 복사 실패(값 그대로).
    //
    // 사용 예:
    //   PatrolPoint point(allocator);
    //   point.radius = 300.0f;
    //   (void)blackboard.SetValueAsStruct(pointKey, point);
    Result<void> SetValueAsStruct(BlackboardKey key, const TypeId& structType,
                                  const void* value) noexcept;
    Result<void> SetValueAsStruct(Name name, const TypeId& structType, const void* value) noexcept;

    template <class S>
    Result<void> SetValueAsStruct(BlackboardKey key, const S& value) noexcept {
        return SetValueAsStruct(key, GeneratedType<S>::Id(), &value);
    }

    template <class S>
    Result<void> SetValueAsStruct(Name name, const S& value) noexcept {
        return SetValueAsStruct(name, GeneratedType<S>::Id(), &value);
    }

    // Vector key 값이 유효한 위치인지다(UE IsVectorValueSet — Vector key가 아니면 거짓).
    bool IsVectorValueSet(BlackboardKey key) const noexcept;
    bool IsVectorValueSet(Name name) const noexcept;

    // key 값에서 위치·회전을 뽑는다(UE GetLocationFromEntry·GetRotationFromEntry): Vector·Rotator는
    // 유효할 때 그 값, Object는 살아 있는 Actor의 위치·회전. 못 뽑으면 거짓이고 out은 그대로다.
    bool GetLocationFromEntry(BlackboardKey key, Vec3d& out) const noexcept;
    bool GetRotationFromEntry(BlackboardKey key, Rotator<double>& out) const noexcept;

    // 값이 비어 있지 않으면 지운 뒤 통지하고, 동기 key면 다른 blackboard 값도 지우고 통지한다(UE
    // ClearValue). 에셋 없음·key 없음이면 아무것도 하지 않는다.
    void ClearValue(BlackboardKey key) noexcept;
    void ClearValue(Name name) noexcept;

    // source 값을 destination에 복사한다(UE CopyKeyValue — 통지 없음). 두 key 종류가 다르거나 key가
    // 없으면 거짓이다. 오류: String 할당 실패.
    Result<bool> CopyKeyValue(BlackboardKey source, BlackboardKey destination) noexcept;

    // 두 key 값을 비교한다(UE CompareKeyValues — 2.1절 규칙). 종류가 다르거나 key가 없으면
    // NotEqual.
    BlackboardCompare CompareKeyValues(BlackboardKey keyA, BlackboardKey keyB) const noexcept;

    // --- decorator 시험(UE UBlackboardKeyType::Wrapped*Operation — 종류가 시험 종류와 맞지 않거나
    // key가 없으면 거짓) ---

    bool TestBasicOperation(BlackboardKey key, BasicKeyOperation operation) const noexcept;
    bool TestArithmeticOperation(BlackboardKey key, ArithmeticKeyOperation operation,
                                 int32 intValue, float floatValue) const noexcept;
    bool TestTextOperation(BlackboardKey key, TextKeyOperation operation,
                           StringView text) const noexcept;

    // key가 받는 시험 종류다(UE GetTestOperation — key가 없으면 Basic).
    BlackboardKeyOperation KeyTestOperation(BlackboardKey key) const noexcept;

    // 수 시험 인자 설명을 out 끝에 붙인다(UE DescribeArithmeticParam — Int %d, Float %f, Enum
    // 열거자 이름). 오류: 할당 실패.
    Result<void> DescribeArithmeticParam(BlackboardKey key, int32 intValue, float floatValue,
                                         String& out) const noexcept;

    // --- 관찰자(UE RegisterObserver 계열) ---

    // key 관찰자를 등록한다. 등록 순서대로 통지한다. owner는 UnregisterObserversFrom용 표지다(null
    // 가능). 같은 delegate 중복 등록을 거르지 않는다. 오류: 에셋 없음·key 없음 NotFound, 빈
    // delegate InvalidArgument, 할당 실패.
    Result<BlackboardObserverHandle> RegisterObserver(BlackboardKey key, const void* owner,
                                                      BlackboardObserver observer) noexcept;

    // 등록을 푼다. 통지 중이면 표시만 하고 가장 바깥 통지가 끝날 때 지운다.
    void UnregisterObserver(BlackboardKey key, BlackboardObserverHandle handle) noexcept;
    void UnregisterObserversFrom(const void* owner) noexcept;

    // 통지를 멈춘다. 멈춤 중 바뀐 key는(관찰자가 있으면) 한 번씩 대기 목록에 쌓인다.
    void PauseObserverNotifications() noexcept;

    // 멈춤을 풀고 sendQueued면 대기 key를 차례로 통지한다(아니면 버린다).
    void ResumeObserverNotifications(bool sendQueued) noexcept;

    bool AreObserverNotificationsPaused() const noexcept {
        return paused_;
    }

    // --- 동기 ---

    // other와 동기할지다(UE ShouldSyncWithBlackboard): other가 자기가 아니고, (자기 brain이 없거나
    // brain의 AI 주인이 있고 그것이 ShouldSyncBlackboardWith(other)) 또는 (other의 brain이 없거나
    // 그 AI 주인이 있고 ShouldSyncBlackboardWith(this))다.
    bool ShouldSyncWithBlackboard(const BlackboardComponent& other) const noexcept;

    // --- 설명(디버그) ---

    // key 값을 out 끝에 붙인다(UE DescribeKeyValue): OnlyValue `값`, KeyWithValue `이름: 값`, 그 밖
    // `이름 [종류]: 값`. key가 없으면 아무것도 붙이지 않는다. 오류: 할당 실패.
    Result<void> DescribeKeyValue(BlackboardKey key, BlackboardDescription mode,
                                  String& out) const noexcept;

    // 전체 설명을 out 끝에 붙인다(UE GetDebugInfoString): 머리 줄 `Blackboard (asset: 이름)`,
    // 대소문자 무시 정렬한 key 줄, Full이면 관찰 key 목록 또는 `NONE`. 오류: 할당 실패.
    Result<void> DebugInfoString(BlackboardDescription mode, String& out) const noexcept;

    // --- Sparks(UE BlueprintCallable — Docs/Design/AiRuntime 14.9절 AI7c4) ---
    //
    // key를 문자열 이름으로 고른다(대소문자를 가리지 않는다). 읽기는 위 읽기와 같은 무효 값을 준다.
    // 쓰기 오류도 위와 같다. Sparks 이름은 Script를 뺀 것이다.
    //
    // 사용 예(Sparks — board는 BlackboardComponent):
    //   if (let enemy = board.ValueAsActor("Target")) { ... }
    //   try board.SetValueAsInt("Ammo", 12);

    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ValueAsObject")
    WeakObjectRef<Object> ScriptValueAsObject(StringView key) const noexcept;
    // Actor가 아닌 객체면 비었다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ValueAsActor")
    WeakObjectRef<Actor> ScriptValueAsActor(StringView key) const noexcept;
    // Actor 파생 클래스가 아니면 비었다(Sparks에 모든 클래스를 뜻하는 형식이 없다 — AID112).
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ValueAsClass")
    ClassRef<Actor> ScriptValueAsClass(StringView key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ValueAsEnum")
    uint8 ScriptValueAsEnum(StringView key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ValueAsInt")
    int32 ScriptValueAsInt(StringView key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ValueAsFloat")
    float ScriptValueAsFloat(StringView key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ValueAsBool")
    bool ScriptValueAsBool(StringView key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ValueAsVector")
    Vec3d ScriptValueAsVector(StringView key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ValueAsRotator")
    Rotator<double> ScriptValueAsRotator(StringView key) const noexcept;
    // 값의 사본이다. 오류: 할당 실패.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ValueAsString")
    Result<String> ScriptValueAsString(StringView key) const noexcept;
    // Name 값의 글자다(None은 빈 문자열). 오류: 할당 실패.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ValueAsName")
    Result<String> ScriptValueAsName(StringView key) const noexcept;

    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetValueAsObject")
    Result<void> ScriptSetValueAsObject(StringView key, WeakObjectRef<Object> value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetValueAsClass")
    Result<void> ScriptSetValueAsClass(StringView key, ClassRef<Actor> value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetValueAsEnum")
    Result<void> ScriptSetValueAsEnum(StringView key, uint8 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetValueAsInt")
    Result<void> ScriptSetValueAsInt(StringView key, int32 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetValueAsFloat")
    Result<void> ScriptSetValueAsFloat(StringView key, float value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetValueAsBool")
    Result<void> ScriptSetValueAsBool(StringView key, bool value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetValueAsVector")
    Result<void> ScriptSetValueAsVector(StringView key, Vec3d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetValueAsRotator")
    Result<void> ScriptSetValueAsRotator(StringView key, Rotator<double> value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetValueAsString")
    Result<void> ScriptSetValueAsString(StringView key, StringView value) noexcept;
    // 빈 문자열은 None이다. 오류에 이름 pool의 것이 더해진다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetValueAsName")
    Result<void> ScriptSetValueAsName(StringView key, StringView value) noexcept;

    // Vector key에 유효한 위치가 있는지다(UE IsVectorValueSet).
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "IsVectorValueSet")
    bool ScriptIsVectorValueSet(StringView key) const noexcept;
    // key 값에서 뽑은 위치·회전이다(UE GetLocationFromEntry·GetRotationFromEntry). 뽑을 수 없으면
    // NotFound다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "LocationFromEntry")
    Result<Vec3d> ScriptLocationFromEntry(StringView key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RotationFromEntry")
    Result<Rotator<double>> ScriptRotationFromEntry(StringView key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ClearValue")
    void ScriptClearValue(StringView key) noexcept;

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    // 주인 Actor의 BrainComponent를 찾아 두고, 사본이 없으면 기본 에셋 로드를 요청한다(UE
    // InitializeComponent — 2.11.2절).
    Result<void> OnRegister() noexcept override;
    // 기본 에셋 로드를 놓고 동기 등록을 풀고 값을 소멸한다(UE UninitializeComponent).
    void OnUnregister() noexcept override;
    // 기본 에셋 로드를 기다리는 동안 거짓이다(EngineRuntime 33.4절).
    bool IsReadyToStart() const noexcept override;

private:
    struct ObserverEntry {
        explicit ObserverEntry(BlackboardObserver&& callback) noexcept : observer(Move(callback)) {
        }

        BlackboardObserver observer;
        const void* owner = nullptr;
        BlackboardObserverHandle handle = InvalidBlackboardObserverHandle;
        BlackboardKey key = InvalidBlackboardKey;
        // 통지 중 해제 표시다(가장 바깥 통지 끝에 지운다).
        bool removed = false;
    };

    blackboard::ValueContext Context() const noexcept;
    void* ValuePointer(BlackboardKey key) const noexcept;
    // key가 kind면 그 값 위치, 아니면 null이다.
    void* TypedValue(BlackboardKey key, BlackboardKeyKind kind) const noexcept;
    // 쓰기 공통이다(source는 kind의 C++ 값, Struct는 structType의 값).
    Result<void> SetValue(BlackboardKey key, BlackboardKeyKind kind, const void* source,
                          const TypeId& structType = TypeId{}) noexcept;
    Result<void> SetValueByName(Name name, BlackboardKeyKind kind, const void* source) noexcept;
    // 기본 에셋 로드(2.11.2절).
    static void OnDefaultBlackboardReady(const ComponentAssetReady& ready) noexcept;
    void RequestDefaultBlackboard() noexcept;
    void ReleaseDefaultBlackboard() noexcept;
    void ApplyLoadedDefaultBlackboard(const AssetId& requested,
                                      SharedPtr<const BlackboardLayout> layout) noexcept;
    void LogIgnoredDefaultBlackboard() const noexcept;
    // 동기 key 값을 다른 blackboard에 퍼뜨린다(clear면 지운다).
    Result<void> PropagateSyncedValue(BlackboardKey key) noexcept;
    Result<void> PopulateSynchronizedKeys() noexcept;
    void UnregisterFromAiSystem() noexcept;
    void DestroyValues() noexcept;
    void NotifyObservers(BlackboardKey key) noexcept;
    void SweepRemovedObservers() noexcept;
    bool HasObserverFor(BlackboardKey key) const noexcept;

    // 등록 때 사본이 없으면 로드해 넣을 에셋이다(UE DefaultBlackboardAsset — 2.11.2절).
    ROCKS_PROPERTY(Name = "defaultBlackboardAsset", Edit, Category = "AI")
    SoftObjectRef<BlackboardData> defaultBlackboardAsset_;
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() SharedPtr<const BlackboardLayout> layout_;
    // key 값 블록이다(layout_ ValueBytes·ValueAlignment).
    ROCKS_NATIVE() void* values_ = nullptr;
    ROCKS_NATIVE() ObjectHandle brain_;
    ROCKS_NATIVE() Array<UniquePtr<ObserverEntry>> observers_;
    ROCKS_NATIVE() Array<BlackboardKey> queuedUpdates_;
    ROCKS_NATIVE() BlackboardObserverHandle nextObserverHandle_ = 1;
    ROCKS_NATIVE() uint32 notifyDepth_ = 0;
    ROCKS_NATIVE() bool paused_ = false;
    ROCKS_NATIVE() bool pendingRemoval_ = false;
    // AiSystem에 등록했는지다(동기 key가 있는 사본).
    ROCKS_NATIVE() bool registeredWithAiSystem_ = false;
};

} // namespace rocks
