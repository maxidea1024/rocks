#include "ConfigState.h"

#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>

// CVar 핸들·동적 변수 등록과 번호다(Docs/Design/CVarSystem/README.ko.md 5절 — CVR1, 동적 변수
// CVR7). 핸들은 독립 콘솔 설정과 같은 저장소(ConsoleSettingState)에 들어가 대기 값·층·출처·콘솔
// 경로를 그대로 쓴다. 번호는 프로세스 전체에서 한 번 정해진다(조각 snapshot의 칸 번호 — CVR2).
// 프리셋 묶음(CVarGroup — CVR5)은 int32 변수로 같은 길을 가고, 등급 테이블을 묶음
// 상태(GroupState)로 더 둔다(펼침은 다음 Sync — 11절). 동적 명령의 처리기 쌓기(AddCommandHandler
// — 24.3절, CVR8a)도 여기다.
namespace rocks::config {

namespace detail {

uint32 ConsoleFlagsOfDefinition(const cvar::detail::VarDefinition& definition) noexcept {
    uint32 flags = 0;
    if (definition.kind == cvar::HandleKind::Boot) {
        flags |= static_cast<uint32>(ConsoleSettingFlags::StartupOnly);
    }

    if (cvar::HasFlag(definition.flags, cvar::VarFlags::Cheat)) {
        flags |= static_cast<uint32>(ConsoleSettingFlags::DevelopmentOnly);
    }

    if (cvar::HasFlag(definition.flags, cvar::VarFlags::UserSetting)) {
        flags |= static_cast<uint32>(ConsoleSettingFlags::UserConfig);
    }

    if (cvar::HasFlag(definition.flags, cvar::VarFlags::ConsoleReadOnly)) {
        flags |= static_cast<uint32>(ConsoleSettingFlags::ConsoleReadOnly);
    }

    return flags;
}

// 이름의 첫 마디가 등록된 영역인지다.
bool HasKnownRegion(const ConfigState& state, StringView name) noexcept {
    StringView region;
    StringView rest;
    if (!name.Split(".", region, rest, StringComparison::CaseSensitive)) {
        return false;
    }

    for (const String& candidate : state.regions) {
        if (candidate.View() == region) {
            return true;
        }
    }

    return false;
}

} // namespace detail

namespace {

using cvar::HandleKind;
using cvar::VarFlags;
using cvar::detail::VarDefinition;
using detail::ConfigState;
using detail::ConsoleSettingState;

// 다음에 줄 핸들 번호다(프로세스 전체 — 상수 초기화, 전역 생성자 없음). 여러 문맥이 다른 스레드에서
// 동시에 등록해도 공유하는 가변 상태는 이 카운터와 핸들의 번호 칸뿐이다(10.1절).
uint32 NextHandleIndex = 0;

// 핸들에 번호가 없으면 하나를 준다(첫 Register — CAS 한 번). 두 문맥이 같은 핸들을 동시에 처음
// 등록하면 진 쪽이 받은 번호는 버려진다(칸 하나가 빈다 — 번호의 뜻은 바뀌지 않는다).
void AssignIndex(const VarDefinition& definition) noexcept {
    uint32* slot = &definition.index;
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(slot) != cvar::Index::None) {
        return;
    }

    const uint32 fresh =
        platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&NextHandleIndex, 1u);
    if (fresh == cvar::Index::None) {
        platform::Fatal("CVar handle index space exhausted");
    }

    uint32 expected = cvar::Index::None;
    static_cast<void>(platform::AtomicCompareExchangeStrong<platform::MemoryOrder::Relaxed,
                                                            platform::MemoryOrder::Relaxed>(
        slot, expected, fresh));
}

// 같은 이름의 기존 설정과 정의가 같은 타입인지다(enum은 열거자 스키마까지 같아야 한다).
// 설정 struct 필드의 콘솔 설정은 type 칸을 쓰지 않으므로 값 종류(kind)로 비교한다. enum은 등록된
// 스키마 ID가 같으면 같은 enum이고, ID가 없는 enum(ADL 이름 테이블)은 스키마 주소로 비교한다.
bool SameType(const ConsoleSettingState& setting, const VarDefinition& definition) noexcept {
    if (setting.kind != ConsoleValueKind(definition.type)) {
        return false;
    }

    if (setting.kind != ValueKind::Enum) {
        return true;
    }

    const EnumSchema& schema = definition.enumSchema();
    return schema.id != TypeId{} ? setting.enumSchema->id == schema.id
                                 : setting.enumSchema == &schema;
}

// 정의 둘이 같은 타입인지다.
bool SameType(const VarDefinition& left, const VarDefinition& right) noexcept {
    return left.type == right.type &&
           (left.type != ConsoleValueType::Enum || left.enumSchema == right.enumSchema);
}

// 기본값을 setting.defaultValue에 쓴다. Name은 문맥의 NamePool에 intern해야 하므로 값 표기로
// 읽는다.
Result<void> FillDefault(ConfigState& state, const VarDefinition& definition,
                         ConsoleSettingState& setting) noexcept {
    FieldValue& value = setting.defaultValue;
    value.kind = setting.kind;
    switch (definition.type) {
    case ConsoleValueType::Bool:
        value.boolean = definition.defaultValue.boolean;
        return Result<void>::Success();
    case ConsoleValueType::Int32:
    case ConsoleValueType::Int64:
        value.signedInteger = definition.defaultValue.integer;
        return Result<void>::Success();
    case ConsoleValueType::Float:
        value.float32 = static_cast<float>(definition.defaultValue.real);
        return Result<void>::Success();
    case ConsoleValueType::Double:
        value.float64 = definition.defaultValue.real;
        return Result<void>::Success();
    case ConsoleValueType::String:
        return value.string.TryAssign(definition.defaultValue.text);
    case ConsoleValueType::Enum:
        value.signedInteger = definition.defaultValue.integer;
        value.type = setting.enumSchema->id;
        return Result<void>::Success();
    case ConsoleValueType::Name:
        break;
    }

    ConfigDiagnosticCode code = ConfigDiagnosticCode::InvalidSetting;
    FieldValue parsed(state.allocator);
    auto checked = detail::CheckConsoleValue(state, setting, ConfigLayer::CodeDefault,
                                             definition.defaultValue.text, parsed, code, false);
    if (!checked) {
        return Result<void>::Failure(checked.Error());
    }

    // Name 기본값의 문법(출력 가능한 ASCII·길이)은 컴파일 때 검사했으므로 여기서 거부되는 경우는
    // 문맥 Registry에 NamePool이 없을 때다(pool 자체의 오류는 위 Failure로 온다).
    if (!checked.Value().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return detail::CopyFieldValue(parsed, value);
}

// 정의 하나의 콘솔 설정 상태(이름·도움말·기본값)를 만든다. 대기 값은 넘기지 않는다(진단을 남기므로
// 모든 검사가 끝난 뒤 RegisterHandles가 넘긴다).
Result<void> MakeSetting(ConfigState& state, const VarDefinition& definition,
                         UniquePtr<ConsoleSettingState>& out) noexcept {
    auto made = UniquePtr<ConsoleSettingState>::TryMake(state.allocator, state.allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ConsoleSettingState& setting = *made.Value();
    setting.definition = &definition;
    setting.type = definition.type;
    setting.kind = ConsoleValueKind(definition.type);
    setting.flags = detail::ConsoleFlagsOfDefinition(definition);
    if (definition.type == ConsoleValueType::Enum) {
        setting.enumSchema = &definition.enumSchema();
    }

    Result<void> filled = setting.name.TryAssign(definition.name);
    if (filled) {
        filled = setting.help.TryAssign(definition.help);
    }

    if (filled) {
        filled = FillDefault(state, definition, setting);
    }

    if (!filled) {
        return filled;
    }

    out = Move(made.Value());
    return Result<void>::Success();
}

// 등록을 바로 보이게 게시한다: 새 칸(writes)과 봉인 뒤 부팅 칸(bootWrites)을 더하고, 아직 넣지
// 않은 새 설정·명령도 그 게시의 콘솔 이름 색인에 든다(VD17).
Result<void> PublishRegistration(ConfigState& state,
                                 Span<const UniquePtr<ConsoleSettingState>> settings,
                                 Span<const UniquePtr<detail::ConsoleCommandState>> commands,
                                 Span<const detail::SlotWrite> writes,
                                 Span<const detail::SlotWrite> bootWrites) noexcept {
    state.namesChanged = true;
    state.registeringSettings = settings;
    state.registeringCommands = commands;
    auto published = detail::PublishSnapshot(state, nullptr, writes, bootWrites);
    state.registeringSettings = {};
    state.registeringCommands = {};
    return published;
}

// 동적 변수가 받는 성질 비트다(Range·Clamp는 정의의 범위 칸이고 Clamp는 없다).
constexpr uint32 DynamicVarFlags =
    static_cast<uint32>(VarFlags::Cheat) | static_cast<uint32>(VarFlags::Replicated) |
    static_cast<uint32>(VarFlags::UserSetting) | static_cast<uint32>(VarFlags::ConsoleReadOnly);

// 부팅 동적 변수가 받는 성질 비트다(BootVarBuilder와 같다).
constexpr uint32 DynamicBootFlags = static_cast<uint32>(VarFlags::UserSetting);

// int32 범위 끝으로 받는 double 값의 경계다(정확히 표현된다).
constexpr double Int32RangeMinimum = -2147483648.0;
constexpr double Int32RangeMaximum = 2147483647.0;

// int64 범위 끝으로 받는 double 값의 경계다: [-2^63, 2^63). 2^63은 int64로 표현되지 않으므로 상한은
// 그보다 작아야 한다(double → int64 변환의 미정의 동작을 막는다).
constexpr double Int64RangeMinimum = -9223372036854775808.0;
constexpr double Int64RangeLimit = 9223372036854775808.0;

// value가 정수 타입 type의 범위 끝으로 쓸 수 있는 값(정수이고 그 타입의 표현 범위 안)인지다.
bool IsIntegerBound(ConsoleValueType type, double value) noexcept {
    const bool inRange = type == ConsoleValueType::Int32
                             ? value >= Int32RangeMinimum && value <= Int32RangeMaximum
                             : value >= Int64RangeMinimum && value < Int64RangeLimit;
    // 범위 안의 값만 정수로 바꿔 본다(바꾼 값이 같아야 정수다).
    return inRange && static_cast<double>(static_cast<int64>(value)) == value;
}

// 동적 정의의 범위 칸이 그 타입에 맞는지다: 수 타입이고, 끝이 유한하며 minimum <= maximum이고,
// 정수 타입이면 두 끝이 정수이고 그 타입의 표현 범위 안이다(검사 값과 설명 값이 같다).
bool IsValidDynamicRange(const DynamicVarDefinition& definition) noexcept {
    if (!definition.hasRange) {
        return true;
    }

    constexpr double Largest = NumericLimits<double>::Max();
    const bool finite = definition.minimum >= -Largest && definition.minimum <= Largest &&
                        definition.maximum >= -Largest && definition.maximum <= Largest;
    if (!finite || !(definition.minimum <= definition.maximum)) {
        return false;
    }

    switch (definition.type) {
    case ConsoleValueType::Float:
    case ConsoleValueType::Double:
        return true;
    case ConsoleValueType::Int32:
    case ConsoleValueType::Int64:
        return IsIntegerBound(definition.type, definition.minimum) &&
               IsIntegerBound(definition.type, definition.maximum);
    default:
        return false;
    }
}

// 동적 정의의 규칙(이름·도움말·성질·범위·enum 타입)을 본다.
bool IsValidDynamic(const ConfigState& state, const DynamicVarDefinition& definition) noexcept {
    const ValueKind kind = ConsoleValueKind(definition.type);
    const uint32 allowed = definition.boot ? DynamicBootFlags : DynamicVarFlags;
    return IsConsoleSettingName(definition.name) && HasKnownRegion(state, definition.name) &&
           !definition.help.IsEmpty() && kind != ValueKind::Opaque &&
           (definition.flags & ~allowed) == 0 && IsValidDynamicRange(definition) &&
           (definition.enumType != TypeId{}) == (kind == ValueKind::Enum);
}

// 동적 정의의 사본(이름·도움말·분류·기본값 표기와 그 view를 가진 VarDefinition)을 만든다.
Result<void> MakeDynamicDefinition(ConfigState& state, const DynamicVarDefinition& source,
                                   UniquePtr<detail::DynamicVarState>& out) noexcept {
    auto made = UniquePtr<detail::DynamicVarState>::TryMake(state.allocator, state.allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    detail::DynamicVarState& dynamic = *made.Value();
    Result<void> filled = dynamic.name.TryAssign(source.name);
    if (filled) {
        filled = dynamic.help.TryAssign(source.help);
    }

    if (filled) {
        filled = dynamic.category.TryAssign(source.category);
    }

    if (filled) {
        filled = dynamic.defaultText.TryAssign(source.defaultValue);
    }

    if (!filled) {
        return filled;
    }

    VarDefinition& definition = dynamic.definition;
    definition.name = dynamic.name.View();
    definition.help = dynamic.help.View();
    definition.category = dynamic.category.View();
    definition.type = source.type;
    definition.kind = source.boot ? HandleKind::Boot : HandleKind::Var;
    definition.flags = source.flags;
    definition.defaultValue.text = dynamic.defaultText.View();
    if (source.hasRange) {
        definition.flags |= static_cast<uint32>(VarFlags::HasRange);
        const bool real =
            source.type == ConsoleValueType::Float || source.type == ConsoleValueType::Double;
        if (real) {
            definition.minimum.real = source.minimum;
            definition.maximum.real = source.maximum;
        } else {
            definition.minimum.integer = static_cast<int64>(source.minimum);
            definition.maximum.integer = static_cast<int64>(source.maximum);
        }
    }

    out = Move(made.Value());
    return Result<void>::Success();
}

// 동적 변수의 콘솔 설정 상태(이름·도움말·범위·enum·기본값)를 만든다. 기본값 표기는 그 변수의 규칙에
// 맞아야 한다(아니면 InvalidArgument).
Result<void> MakeDynamicSetting(ConfigState& state, ObjectRegistry& objects,
                                const DynamicVarDefinition& source, const VarDefinition& definition,
                                UniquePtr<ConsoleSettingState>& out) noexcept {
    auto made = UniquePtr<ConsoleSettingState>::TryMake(state.allocator, state.allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ConsoleSettingState& setting = *made.Value();
    setting.definition = &definition;
    setting.type = source.type;
    setting.kind = ConsoleValueKind(source.type);
    setting.flags = detail::ConsoleFlagsOfDefinition(definition);
    setting.hasRange = source.hasRange;
    setting.minimum = source.minimum;
    setting.maximum = source.maximum;
    if (setting.kind == ValueKind::Enum) {
        auto lease = objects.Types().AcquireValueType(source.enumType, TypeKind::Enum);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        setting.enumLease = Move(lease.Value());
        setting.enumSchema = &setting.enumLease.Enum();
    }

    Result<void> filled = setting.name.TryAssign(source.name);
    if (filled) {
        filled = setting.help.TryAssign(source.help);
    }

    if (!filled) {
        return filled;
    }

    // 기본값: 표기가 있으면 그 값(범위·enum에 맞아야 한다), 없으면 타입의 0 값·enum 첫 열거자.
    setting.defaultValue.kind = setting.kind;
    if (setting.enumSchema != nullptr) {
        setting.defaultValue.type = setting.enumSchema->id;
        setting.defaultValue.signedInteger = EnumReplacementValue(*setting.enumSchema, 0);
    }

    if (!source.defaultValue.IsEmpty()) {
        ConfigDiagnosticCode code = ConfigDiagnosticCode::InvalidSetting;
        FieldValue parsed(state.allocator);
        auto checked = detail::CheckConsoleValue(state, setting, ConfigLayer::CodeDefault,
                                                 source.defaultValue, parsed, code, false);
        if (!checked) {
            return Result<void>::Failure(checked.Error());
        }

        if (!checked.Value().IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto copied = detail::CopyFieldValue(parsed, setting.defaultValue); !copied) {
            return copied;
        }
    }

    out = Move(made.Value());
    return Result<void>::Success();
}

// 동적 명령이 받는 성질 비트다(24.3절).
constexpr uint32 DynamicCommandFlags = static_cast<uint32>(VarFlags::Cheat);

// 처리기 더하기·빼기를 게임 lane 밖에서 부를 때의 Fatal 문구다(24.3절 — 사망 시험이 같은 문구를
// 본다).
constexpr const char* HandlerThreadMessage =
    "ConfigContext::AddCommandHandler/RemoveCommandHandler called from a thread other than the "
    "context owner";

// 동적 명령 정의의 규칙(이름·도움말·텍스트·성질·실행 함수)을 본다(cvar::Command의 consteval 검사와
// 같은 규칙 — usage는 도움말 한도).
bool IsValidDynamicCommand(const ConfigState& state,
                           const DynamicCommandDefinition& definition) noexcept {
    return IsConsoleSettingName(definition.name) && HasKnownRegion(state, definition.name) &&
           !definition.help.IsEmpty() && definition.name.ByteCount() <= cvar::MaxVarNameBytes &&
           definition.help.ByteCount() <= cvar::MaxVarHelpBytes &&
           definition.category.ByteCount() <= cvar::MaxVarCategoryBytes &&
           definition.usage.ByteCount() <= cvar::MaxVarHelpBytes &&
           cvar::detail::IsDefinitionText(definition.help) &&
           cvar::detail::IsDefinitionText(definition.category) &&
           cvar::detail::IsDefinitionText(definition.usage) &&
           (definition.flags & ~DynamicCommandFlags) == 0 && definition.invoke != nullptr;
}

// 등록된 동적 명령의 정의가 definition과 같은지다(같은 이름 다시 더하기 — 24.3절).
bool SameDynamicCommand(const detail::DynamicCommandState& dynamic,
                        const DynamicCommandDefinition& definition) noexcept {
    return dynamic.help.View() == definition.help &&
           dynamic.category.View() == definition.category &&
           dynamic.usage.View() == definition.usage &&
           dynamic.definition.flags == definition.flags && dynamic.invoke == definition.invoke;
}

// 동적 명령 상태(정의 사본·첫 처리기)를 만든다.
Result<void> MakeDynamicCommand(ConfigState& state, const DynamicCommandDefinition& source,
                                const detail::CommandHandler& handler,
                                UniquePtr<detail::ConsoleCommandState>& out) noexcept {
    auto made = UniquePtr<detail::ConsoleCommandState>::TryMake(state.allocator, state.allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    auto dynamic =
        UniquePtr<detail::DynamicCommandState>::TryMake(state.allocator, state.allocator);
    if (!dynamic) {
        return Result<void>::Failure(dynamic.Error());
    }

    detail::DynamicCommandState& owned = *dynamic.Value();
    Result<void> filled = owned.name.TryAssign(source.name);
    if (filled) {
        filled = owned.help.TryAssign(source.help);
    }

    if (filled) {
        filled = owned.category.TryAssign(source.category);
    }

    if (filled) {
        filled = owned.usage.TryAssign(source.usage);
    }

    if (filled) {
        filled = owned.handlers.TryPushBack(handler);
    }

    detail::ConsoleCommandState& command = *made.Value();
    if (filled) {
        filled = command.name.TryAssign(source.name);
    }

    if (filled) {
        filled = command.help.TryAssign(source.help);
    }

    if (!filled) {
        return filled;
    }

    cvar::detail::CommandDefinition& definition = owned.definition;
    definition.name = owned.name.View();
    definition.help = owned.help.View();
    definition.category = owned.category.View();
    definition.kind = HandleKind::Command;
    definition.flags = source.flags;
    owned.invoke = source.invoke;
    command.definition = &owned.definition;
    command.dynamic = Move(dynamic.Value());
    out = Move(made.Value());
    return Result<void>::Success();
}

} // namespace

Result<void> ConfigContext::AddCommandHandlerTarget(const DynamicCommandDefinition& definition,
                                                    void* target, const void* targetType) noexcept {
    ConfigState* state = state_.Get();
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 처리기 더하기·빼기는 게임 lane 전용이다(BindCommand와 같다 — 대상의 파괴도 게임 lane에서
    // 한다).
    if (platform::CurrentThreadId() != state->owner) {
        platform::Fatal(HandlerThreadMessage);
    }

    // 출시 빌드·출시 규칙의 Cheat 명령은 등록하지 않는다(RegisterDynamic과 같다 — 24.6절).
    if ((IsReleaseBuild || state->releaseRules) &&
        cvar::HasFlag(definition.flags, VarFlags::Cheat)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!IsValidDynamicCommand(*state, definition) || target == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const detail::CommandHandler handler{target, targetType};
    if (const usize existing = state->FindCommand(definition.name); existing != IndexNone) {
        detail::ConsoleCommandState& command = *state->commands[existing];
        if (!command.dynamic || !SameDynamicCommand(*command.dynamic, definition)) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        for (const detail::CommandHandler& present : command.dynamic->handlers) {
            if (present.target == target) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }

        // 처리기만 바뀌면 이름 공간이 그대로라 게시하지 않는다.
        return command.dynamic->handlers.TryPushBack(handler);
    }

    if (state->FindSetting(definition.name) != IndexNone) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    UniquePtr<detail::ConsoleCommandState> made;
    if (auto filled = MakeDynamicCommand(*state, definition, handler, made); !filled) {
        return filled;
    }

    if (auto reserved = state->commands.TryReserve(state->commands.Size() + 1); !reserved) {
        return reserved;
    }

    // 등록은 바로 보인다(VD17 — 게시하는 snapshot의 콘솔 이름 색인에 새 이름이 든다).
    UniquePtr<detail::ConsoleCommandState> registering[] = {Move(made)};
    if (auto published = PublishRegistration(
            *state, {}, Span<const UniquePtr<detail::ConsoleCommandState>>(registering, 1), {}, {});
        !published) {
        return published;
    }

    static_cast<void>(state->commands.TryPushBack(Move(registering[0]))); // 예약했다
    return Result<void>::Success();
}

Result<void> ConfigContext::RemoveCommandHandlerTarget(StringView name, void* target) noexcept {
    ConfigState* state = state_.Get();
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (platform::CurrentThreadId() != state->owner) {
        platform::Fatal(HandlerThreadMessage);
    }

    const usize existing = state->FindCommand(name);
    if (existing == IndexNone || !state->commands[existing]->dynamic) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<detail::CommandHandler>& handlers = state->commands[existing]->dynamic->handlers;
    for (usize index = 0; index < handlers.Size(); ++index) {
        if (handlers[index].target == target) {
            return handlers.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

bool ConfigContext::CheatsAllowed(cvar::CVarScopeId scope) const noexcept {
    const ConfigState* state = state_.Get();
    if (state == nullptr) {
        return true;
    }

    if (platform::CurrentThreadId() != state->owner) {
        platform::Fatal("ConfigContext::CheatsAllowed called from a thread other than the context "
                        "owner");
    }

    SharedPtr<const ConfigSnapshot> current;
    {
        platform::LockGuard lock(state->channel->mutex);
        current = state->channel->current;
    }

    return detail::SnapshotCheatsAllowed(current.Get(), scope.value);
}

bool ConfigContext::HasCheatFlag(StringView name) const noexcept {
    const ConfigState* state = state_.Get();
    if (state == nullptr) {
        return false;
    }

    if (platform::CurrentThreadId() != state->owner) {
        platform::Fatal("ConfigContext::HasCheatFlag called from a thread other than the context "
                        "owner");
    }

    const cvar::detail::VarDefinition* definition = nullptr;
    if (const usize setting = state->FindSetting(name); setting != IndexNone) {
        definition = state->settings[setting]->definition;
    } else if (const usize command = state->FindCommand(name); command != IndexNone) {
        definition = state->commands[command]->definition;
    }

    return definition != nullptr && cvar::HasFlag(definition->flags, cvar::VarFlags::Cheat);
}

Result<cvar::Index>
ConfigContext::RegisterDynamic(const DynamicVarDefinition& definition) noexcept {
    ConfigState* state = state_.Get();
    if (state == nullptr) {
        return Result<cvar::Index>::Failure(ErrorCode::InvalidArgument);
    }

    if (platform::CurrentThreadId() != state->owner) {
        return Result<cvar::Index>::Failure(ErrorCode::WrongThread);
    }

    // 출시 빌드의 Cheat 변수는 등록하지 않는다(핸들과 같다 — 13.1절).
    if constexpr (IsReleaseBuild) {
        if (cvar::HasFlag(definition.flags, VarFlags::Cheat)) {
            return Result<cvar::Index>::Failure(ErrorCode::Unsupported);
        }
    }

    if (!IsValidDynamic(*state, definition)) {
        return Result<cvar::Index>::Failure(ErrorCode::InvalidArgument);
    }

    // 1단계: 이름 충돌을 보고 정의·상태를 만든다(여기까지는 문맥을 바꾸지 않는다).
    if (state->FindCommand(definition.name) != IndexNone) {
        return Result<cvar::Index>::Failure(ErrorCode::AlreadyExists);
    }

    UniquePtr<detail::DynamicVarState> dynamic;
    if (auto made = MakeDynamicDefinition(*state, definition, dynamic); !made) {
        return Result<cvar::Index>::Failure(made.Error());
    }

    UniquePtr<ConsoleSettingState> setting;
    if (auto made = MakeDynamicSetting(*state, *objects_, definition, dynamic->definition, setting);
        !made) {
        return Result<cvar::Index>::Failure(made.Error());
    }

    if (const usize existing = state->FindSetting(definition.name); existing != IndexNone) {
        const ConsoleSettingState& other = *state->settings[existing];
        const bool same = other.kind == setting->kind && (setting->kind != ValueKind::Enum ||
                                                          other.enumSchema == setting->enumSchema);
        return Result<cvar::Index>::Failure(same ? ErrorCode::AlreadyExists
                                                 : ErrorCode::TypeMismatch);
    }

    if (auto reserved = state->settings.TryReserve(state->settings.Size() + 1); !reserved) {
        return Result<cvar::Index>::Failure(reserved.Error());
    }

    if (auto reserved = state->dynamicVars.TryReserve(state->dynamicVars.Size() + 1); !reserved) {
        return Result<cvar::Index>::Failure(reserved.Error());
    }

    // 2단계: 이미 들어온 층 입력(대기 값)을 넘긴다. 실패하면 이번 호출의 진단을 되돌린다.
    const ConfigDiagnosticsMark mark = state->diagnostics.Mark();
    if (auto adopted = detail::AdoptPendingValues(*state, *setting); !adopted) {
        state->diagnostics.Rewind(mark);
        return Result<cvar::Index>::Failure(adopted.Error());
    }

    // 3단계: 번호를 주고 새 칸을 더한 snapshot을 바로 게시한다(봉인 뒤의 부팅 변수는 부팅 블록에도
    // 굳힌다 — 9절).
    AssignIndex(dynamic->definition);
    detail::SlotWrite write;
    write.index = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&dynamic->definition.index);
    write.value = &setting->value;
    const bool sealedBoot = state->startupComplete && definition.boot;
    const UniquePtr<ConsoleSettingState>* added = &setting;
    if (auto published =
            PublishRegistration(*state, Span<const UniquePtr<ConsoleSettingState>>(added, 1), {},
                                Span<const detail::SlotWrite>(&write, 1),
                                sealedBoot ? Span<const detail::SlotWrite>(&write, 1)
                                           : Span<const detail::SlotWrite>());
        !published) {
        state->diagnostics.Rewind(mark);
        return Result<cvar::Index>::Failure(published.Error());
    }

    // 4단계: 넣는다(자리를 확보했으므로 실패하지 않는다).
    const cvar::Index index{write.index};
    if (!state->settings.TryPushBack(Move(setting)) ||
        !state->dynamicVars.TryPushBack(Move(dynamic))) {
        platform::Fatal("Dynamic CVar registration lost its reserved capacity");
    }

    return Result<cvar::Index>::Success(index);
}

Result<void> ConfigContext::RegisterHandles(Span<const VarDefinition* const> definitions) noexcept {
    ConfigState* state = state_.Get();
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (platform::CurrentThreadId() != state->owner) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    // 1단계: 모두 검사하고 설정 상태(기본값 포함)를 만든다. 여기까지는 문맥을 바꾸지
    // 않는다(하나라도 거부하면 아무것도 등록하지 않는다). added는 새로 등록할 변수 정의, commands는
    // 새로 등록할 명령 정의다.
    Array<const VarDefinition*> added(*allocator_);
    Array<const VarDefinition*> commands(*allocator_);
    // 핸들은 정적 저장 기간이어야 한다(번호·주소가 정체성이고 문맥보다 오래 살아야 한다). 이
    // 스레드의 스택 범위를 한 번 구해 모든 정의에 쓴다.
    [[maybe_unused]] platform::ThreadStackRange stack;
    if constexpr (!IsReleaseBuild) {
        stack = platform::CurrentThreadStackRange();
    }

    for (const VarDefinition* definition : definitions) {
        if constexpr (IsReleaseBuild) {
            if (cvar::HasFlag(definition->flags, VarFlags::Cheat)) {
                continue;
            }
        } else if (stack.Contains(definition)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 개발 빌드의 출시 규칙도 치트 명령을 등록하지 않는다(AddCommandHandler와 같다 — 24.6절).
        // 콘솔을 켠 출시 문맥(allowConsoleInRelease)에서 명령이 보이지도 실행되지도 않게 한다. 치트
        // 변수는 숨긴 칸으로 등록한다(13.1절 — Get이 기본값을 읽는다).
        if (state->releaseRules && definition->kind == HandleKind::Command &&
            cvar::HasFlag(definition->flags, VarFlags::Cheat)) {
            continue;
        }

        if (!HasKnownRegion(*state, definition->name)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 콘솔 명령(ConsoleCommand)은 값 칸이 없고 명령 테이블에 든다(CVar 13·15절).
        if (definition->kind == HandleKind::Command) {
            const usize existingCommand = state->FindCommand(definition->name);
            if (existingCommand != IndexNone &&
                state->commands[existingCommand]->definition == definition) {
                continue;
            }

            if (existingCommand != IndexNone || state->FindSetting(definition->name) != IndexNone) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }

            bool repeatedCommand = false;
            for (const VarDefinition* other : commands) {
                if (other == definition) {
                    repeatedCommand = true;
                } else if (other->name == definition->name) {
                    return Result<void>::Failure(ErrorCode::AlreadyExists);
                }
            }

            if (!repeatedCommand) {
                if (auto pushed = commands.TryPushBack(definition); !pushed) {
                    return pushed;
                }
            }

            continue;
        }

        const usize existing = state->FindSetting(definition->name);
        if (existing != IndexNone) {
            const ConsoleSettingState& setting = *state->settings[existing];
            if (setting.definition == definition) {
                continue;
            }

            return Result<void>::Failure(SameType(setting, *definition) ? ErrorCode::AlreadyExists
                                                                        : ErrorCode::TypeMismatch);
        }

        if (state->FindCommand(definition->name) != IndexNone) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        bool repeated = false;
        for (const VarDefinition* other : added) {
            if (other == definition) {
                repeated = true;
            } else if (other->name == definition->name) {
                return Result<void>::Failure(SameType(*other, *definition)
                                                 ? ErrorCode::AlreadyExists
                                                 : ErrorCode::TypeMismatch);
            }
        }

        if (!repeated) {
            if (auto pushed = added.TryPushBack(definition); !pushed) {
                return pushed;
            }
        }
    }

    for (const VarDefinition* command : commands) {
        for (const VarDefinition* variable : added) {
            if (variable->name == command->name) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    // 명령 상태를 만들어 둔다(넣기는 실패하지 않는 마지막 단계).
    Array<UniquePtr<detail::ConsoleCommandState>> madeCommands(*allocator_);
    for (const VarDefinition* definition : commands) {
        auto made = UniquePtr<detail::ConsoleCommandState>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        made.Value()->definition = static_cast<const cvar::detail::CommandDefinition*>(definition);
        Result<void> filled = made.Value()->name.TryAssign(definition->name);
        if (filled) {
            filled = made.Value()->help.TryAssign(definition->help);
        }

        if (filled) {
            filled = madeCommands.TryPushBack(Move(made.Value()));
        }

        if (!filled) {
            return filled;
        }
    }

    if (auto reserved = state->commands.TryReserve(state->commands.Size() + madeCommands.Size());
        !reserved) {
        return reserved;
    }

    // 명령을 넣는다(실패하지 않는다).
    auto commitCommands = [&]() noexcept {
        for (UniquePtr<detail::ConsoleCommandState>& command : madeCommands) {
            static_cast<void>(state->commands.TryPushBack(Move(command))); // 예약했다
        }
    };

    // 등록은 바로 보인다: 게시하는 snapshot의 콘솔 이름 색인에 아직 넣지 않은 새 이름도 든다.
    auto publishNames = [&](Span<const UniquePtr<ConsoleSettingState>> settings,
                            Span<const detail::SlotWrite> writes,
                            Span<const detail::SlotWrite> bootWrites) noexcept {
        return PublishRegistration(*state, settings, madeCommands.View(), writes, bootWrites);
    };

    if (added.IsEmpty()) {
        if (auto published = publishNames({}, {}, {}); !published) {
            return published;
        }

        commitCommands();
        return Result<void>::Success();
    }

    // 프리셋 묶음끼리의 규칙(항목 겹침 금지·묶음의 묶음 DAG)이다. 이 거부만 진단을 남긴다(순환
    // 경로·두 묶음 이름 — CVar 11절).
    if (auto checked = detail::CheckGroupGraph(*state, added.View()); !checked) {
        return checked;
    }

    Array<UniquePtr<ConsoleSettingState>> made(*allocator_);
    if (auto reserved = made.TryReserve(added.Size()); !reserved) {
        return reserved;
    }

    for (const VarDefinition* definition : added) {
        UniquePtr<ConsoleSettingState> setting;
        if (auto created = MakeSetting(*state, *definition, setting); !created) {
            return created;
        }

        if (auto pushed = made.TryPushBack(Move(setting)); !pushed) {
            return pushed;
        }
    }

    if (auto reserved = state->settings.TryReserve(state->settings.Size() + made.Size());
        !reserved) {
        return reserved;
    }

    // 프리셋 묶음의 등급 테이블(항목 코드 값의 콘솔 표기)을 만든다.
    Array<UniquePtr<detail::GroupState>> groups(*allocator_);
    for (const VarDefinition* definition : added) {
        if (definition->kind != HandleKind::Group) {
            continue;
        }

        UniquePtr<detail::GroupState> group;
        if (auto created = detail::MakeGroupState(
                *state, static_cast<const cvar::detail::GroupDefinition&>(*definition), group);
            !created) {
            return created;
        }

        if (auto pushed = groups.TryPushBack(Move(group)); !pushed) {
            return pushed;
        }
    }

    if (auto reserved = state->groups.TryReserve(state->groups.Size() + groups.Size()); !reserved) {
        return reserved;
    }

    // 2단계: 이미 들어온 층 입력(대기 값)을 넘긴다. 거부한 값은 진단을 남기는데, 넘기다
    // 실패하면(할당 실패) 이번 호출이 남긴 진단을 되돌려 실패한 등록이 진단을 남기지 않게 한다.
    const ConfigDiagnosticsMark mark = state->diagnostics.Mark();
    for (UniquePtr<ConsoleSettingState>& setting : made) {
        if (auto adopted = detail::AdoptPendingValues(*state, *setting); !adopted) {
            state->diagnostics.Rewind(mark);
            return adopted;
        }
    }

    // 3단계: 번호를 주고(첫 등록 — 프로세스 전체) 새 칸만 더한 snapshot을 바로 게시한다(VD17 — 기존
    // 칸은 그대로다. 게시가 실패하면 등록하지 않는다 — 받은 번호는 핸들에 남는다).
    // 봉인 뒤에 등록한 부팅 변수는 등록 때 값으로 부팅 블록에 굳힌다(9절).
    Array<detail::SlotWrite> writes(*allocator_);
    Array<detail::SlotWrite> bootWrites(*allocator_);
    if (auto reserved = writes.TryReserve(made.Size()); !reserved) {
        state->diagnostics.Rewind(mark);
        return reserved;
    }

    if (auto reserved = bootWrites.TryReserve(made.Size()); !reserved) {
        state->diagnostics.Rewind(mark);
        return reserved;
    }

    for (UniquePtr<ConsoleSettingState>& setting : made) {
        AssignIndex(*setting->definition);
        detail::SlotWrite write;
        write.index =
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&setting->definition->index);
        write.value = &setting->value;
        static_cast<void>(writes.TryPushBack(write)); // 예약했다
        if (state->startupComplete && setting->definition->kind == HandleKind::Boot) {
            static_cast<void>(bootWrites.TryPushBack(write)); // 예약했다
        }
    }

    if (auto published = publishNames(made.View(), writes.View(), bootWrites.View()); !published) {
        state->diagnostics.Rewind(mark);
        return published;
    }

    // 4단계: 넣는다(자리를 확보했으므로 실패하지 않는다). 묶음은 다음 Sync가 펼친다(값은 sync
    // 지점에서만 바뀐다 — 항목 변수의 지금 값은 그대로다).
    for (UniquePtr<ConsoleSettingState>& setting : made) {
        if (auto pushed = state->settings.TryPushBack(Move(setting)); !pushed) {
            platform::Fatal("CVar registration lost its reserved capacity");
        }
    }

    for (UniquePtr<detail::GroupState>& group : groups) {
        if (auto pushed = state->groups.TryPushBack(Move(group)); !pushed) {
            platform::Fatal("CVar registration lost its reserved capacity");
        }

        state->dirty = true;
    }

    commitCommands();

    // 묶음과 항목 변수가 둘 다 등록된 코드 프리셋 값을 검사한다(진단만 — 등록은 이미 끝났으므로
    // 진단을 남기지 못해도 등록은 성공이다).
    static_cast<void>(detail::CheckPresetValues(*state, added.View()));

    return Result<void>::Success();
}

} // namespace rocks::config
