#include <World/CheatSystem.h>

#include "CheatConsoleText.h"
#include "ObjectConsoleResolver.h"

#include <Config/CVarCommand.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextLines.h>
#include <ReflectionText/TextUse.h>
#include <ReflectionText/TextValue.h>
#include <World/WorldLog.h>

// CheatSystem의 객체 콘솔 obj.list·obj.get·obj.set이다
// (Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.5절 CVR8c).
namespace rocks {

namespace {

using cheat_console::AppendConsoleDesignation;
using cheat_console::CheatsDisabledProblem;
using cheat_console::FindConsoleObject;
using cheat_console::IsSpace;
using cheat_console::ToView;
using cheat_console::WriteLine;
using reflection_text::AssignmentTarget;
using reflection_text::TextAssignment;
using reflection_text::TextCodecOptions;
using reflection_text::TextDiagnostic;
using reflection_text::TextDiagnostics;
using reflection_text::TextUse;

// 객체 콘솔 명령의 cvar.find 분류다.
constexpr StringView ObjectCategory = "object";
constexpr StringView ListCommand = "obj.list";
constexpr StringView GetCommand = "obj.get";
constexpr StringView SetCommand = "obj.set";
// 객체 콘솔 명령 수다(objectCommands_ 비트 순서 — 아래 테이블).
constexpr uint32 ObjectCommandCount = 3;
// Optional 비움 줄의 접두어다(ExportLines).
constexpr StringView UnsetPrefix = "--unset=";
constexpr StringView TooFewProblem = "has too few arguments";
constexpr StringView TooManyProblem = "has too many arguments";
constexpr StringView PathEqualsProblem = "path must not contain '='";
constexpr StringView PathUnclosedProblem = "path has an unclosed '[' or quote";

struct ObjectCommandSpec {
    StringView name;
    StringView help;
    StringView usage;
    bool cheat;
};

constexpr ObjectCommandSpec ObjectCommands[ObjectCommandCount] = {
    {ListCommand, "List live objects of a class in the cheat world", "<class>", false},
    {GetCommand, "Show reflected values of an object", "<object> <path>", false},
    {SetCommand, "Set a reflected value of an object", "<object> <path> <value>", true},
};

// arguments를 공백으로 Count개 낱말로 나누고 나머지(앞뒤 공백 제거)를 rest에 둔다. 낱말이
// 모자라면 false다.
template <usize Count>
bool SplitWords(StringView arguments, StringView (&words)[Count], StringView& rest) noexcept {
    const char* data = arguments.Data();
    const usize size = arguments.ByteCount();
    usize at = 0;
    for (usize index = 0; index < Count; ++index) {
        while (at < size && IsSpace(data[at])) {
            ++at;
        }

        const usize start = at;
        while (at < size && !IsSpace(data[at])) {
            ++at;
        }

        if (at == start) {
            return false;
        }

        words[index] = StringView(data + start, at - start);
    }

    rest = arguments.SliceBytes(at, size - at).TrimAscii();
    return true;
}

// 내보낸 줄과 요청 경로의 관계다.
enum class LineMatch : uint8 {
    None,
    // 줄의 경로가 요청 경로이거나 그 아래(`.`·`[`)다.
    Under,
    // 요청 경로가 이 줄에 묶인 컨테이너의 원소다(`values=1,2,3`과 `values[0]`).
    Packs,
};

// 줄의 경로(Optional 비움 줄은 `--unset=` 뒤)와 path의 관계다.
LineMatch MatchLine(StringView line, StringView path) noexcept {
    StringView key;
    if (line.ByteCount() >= UnsetPrefix.ByteCount() &&
        line.SliceBytes(0, UnsetPrefix.ByteCount()) == UnsetPrefix) {
        key = line.SliceBytes(UnsetPrefix.ByteCount(), line.ByteCount() - UnsetPrefix.ByteCount());
    } else {
        StringView value;
        if (!reflection_text::SplitTextAssignment(line, key, value)) {
            return LineMatch::None;
        }
    }

    const usize size = path.ByteCount();
    const usize keySize = key.ByteCount();
    if (keySize >= size) {
        if (key.SliceBytes(0, size) != path) {
            return LineMatch::None;
        }

        return keySize == size || key.Data()[size] == '.' || key.Data()[size] == '['
                   ? LineMatch::Under
                   : LineMatch::None;
    }

    return keySize != 0 && path.SliceBytes(0, keySize) == key && path.Data()[keySize] == '['
               ? LineMatch::Packs
               : LineMatch::None;
}

// path를 object 스키마의 정규 경로 텍스트(도구 이름·정규 key 표기)로 out에 둔다. 해석하지
// 못하면 path 그대로다(24.5절 경로 정규화 — 해석은 대소문자를 무시한다). 오류: 할당 실패.
Result<void> NormalizePath(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle object, StringView path, String& out) noexcept {
    PropertyPathBuffer parsed;
    auto resolved = ParsePropertyPath(registry, access, object, path, parsed);
    if (resolved) {
        auto formatted = FormatPropertyPath(registry, access, object, parsed.View(), out);
        if (formatted || formatted.Error() == ErrorCode::OutOfMemory) {
            return formatted;
        }
    } else if (resolved.Error() == ErrorCode::OutOfMemory) {
        return resolved;
    }

    out.Clear();
    return out.TryAppend(path);
}

// 인자 수 사유 줄과 usage 줄을 쓴다.
Result<void> WriteArgumentProblem(const cvar::CommandContext& context, Allocator& allocator,
                                  const ObjectCommandSpec& spec, StringView problem) noexcept {
    if (auto written = WriteLine(context, allocator, "{} {}", spec.name, problem); !written) {
        return written;
    }

    return WriteLine(context, allocator, "usage: {} {}", spec.name, spec.usage);
}

// 명령 실패 줄이다(할당 실패는 그대로 돌려준다).
Result<void> WriteFailure(const cvar::CommandContext& context, Allocator& allocator,
                          StringView command, ErrorCode error) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(error);
    }

    return WriteLine(context, allocator, "{} failed ({})", command, ErrorCodeName(error));
}

// 객체를 찾지 못한 줄이다(그 밖의 오류는 실패 줄).
Result<void> WriteMissingObject(const cvar::CommandContext& context, Allocator& allocator,
                                StringView command, StringView object, ErrorCode error) noexcept {
    if (error != ErrorCode::NotFound) {
        return WriteFailure(context, allocator, command, error);
    }

    return WriteLine(context, allocator, "{} {} not found", command, object);
}

} // namespace

Result<void> CheatSystem::AddObjectCommands() noexcept {
    for (uint32 index = 0; index < ObjectCommandCount; ++index) {
        const ObjectCommandSpec& spec = ObjectCommands[index];
        config::DynamicCommandDefinition definition;
        definition.name = spec.name;
        definition.help = spec.help;
        definition.category = ObjectCategory;
        definition.usage = spec.usage;
        definition.flags = spec.cheat ? static_cast<uint32>(cvar::VarFlags::Cheat) : 0u;
        definition.invoke = &CheatSystem::RunObject;
        auto added = config_->AddCommandHandler(definition, *this);
        if (!added) {
            if (added.Error() == ErrorCode::OutOfMemory) {
                return added;
            }

            Log::Warning(LogWorld,
                         "Object console command {Command} could not be added ({Error}); skipped",
                         spec.name, ErrorCodeName(added.Error()));
            continue;
        }

        objectCommands_ |= 1u << index;
    }

    return Result<void>::Success();
}

void CheatSystem::RemoveObjectCommands() noexcept {
    for (uint32 index = 0; index < ObjectCommandCount; ++index) {
        if ((objectCommands_ & (1u << index)) != 0) {
            static_cast<void>(config_->RemoveCommandHandler(ObjectCommands[index].name, *this));
        }
    }

    objectCommands_ = 0;
}

Result<void> CheatSystem::RunObject(cvar::CommandContext& context, StringView arguments) noexcept {
    CheatSystem* self = context.Target<CheatSystem>();
    if (self == nullptr || self->world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectAccessScope scope(self->world_->Access());
    const StringView name = context.Command();
    auto dispatch = [&]() noexcept -> Result<void> {
        if (name == ListCommand) {
            return self->ListObjects(context, arguments);
        }

        if (name == GetCommand) {
            return self->ShowObject(context, arguments);
        }

        if (name == SetCommand) {
            return self->SetObjectValue(context, arguments);
        }

        return WriteFailure(context, *self->allocator_, name, ErrorCode::NotFound);
    };
    // 실행 중 World가 끝나면 Release가 Fatal로 막는다(24.4절 실행 계약 — Notify hook 등).
    self->executing_ = true;
    auto executed = dispatch();
    self->executing_ = false;
    return executed;
}

Result<void> CheatSystem::ListObjects(cvar::CommandContext& context,
                                      StringView arguments) noexcept {
    Allocator& allocator = *allocator_;
    const ObjectCommandSpec& spec = ObjectCommands[0];
    StringView words[1];
    StringView rest;
    if (!SplitWords(arguments, words, rest)) {
        return WriteArgumentProblem(context, allocator, spec, TooFewProblem);
    }

    if (!rest.IsEmpty()) {
        return WriteArgumentProblem(context, allocator, spec, TooManyProblem);
    }

    const StringView className = words[0];
    ObjectRegistry& registry = world_->Objects();
    const ObjectAccessContext access = world_->Access();
    auto lease = registry.Types().AcquireByToolName(
        Span<const char>(className.Data(), className.ByteCount()));
    if (!lease) {
        if (lease.Error() == ErrorCode::NotFound || lease.Error() == ErrorCode::InvalidArgument) {
            return WriteLine(context, allocator, "{} {} is not a known class", spec.name,
                             className);
        }

        return WriteFailure(context, allocator, spec.name, lease.Error());
    }

    if (lease.Value().Kind() != TypeKind::Class) {
        return WriteLine(context, allocator, "{} {} is not a class", spec.name, className);
    }

    const TypeId classId = lease.Value().Id();
    Array<ObjectHandle> handles(allocator);
    if (auto collected = registry.CollectObjects(access, handles); !collected) {
        return WriteFailure(context, allocator, spec.name, collected.Error());
    }

    usize matched = 0;
    String designation(allocator);
    for (const ObjectHandle handle : handles) {
        // 모은 뒤 사라진 객체는 건너뛴다.
        auto type = registry.AcquireType(access, handle);
        if (!type || !type.Value().IsA(classId)) {
            continue;
        }

        ++matched;
        if (matched > ObjectConsoleMaxLines) {
            continue;
        }

        designation.Clear();
        if (auto named = AppendConsoleDesignation(registry, access, handle, allocator, designation);
            !named) {
            return named;
        }

        const TypeSchema& schema = type.Value().Schema();
        const StringView toolName =
            schema.toolName.Size() != 0 ? ToView(schema.toolName) : ToView(schema.name);
        if (auto written = WriteLine(context, allocator, "#{}:{} {} {}", handle.slot,
                                     handle.generation, toolName, designation.View());
            !written) {
            return written;
        }
    }

    if (matched > ObjectConsoleMaxLines) {
        return WriteLine(context, allocator, "... {} more", matched - ObjectConsoleMaxLines);
    }

    return Result<void>::Success();
}

Result<void> CheatSystem::ShowObject(cvar::CommandContext& context, StringView arguments) noexcept {
    Allocator& allocator = *allocator_;
    const ObjectCommandSpec& spec = ObjectCommands[1];
    StringView words[2];
    StringView rest;
    if (!SplitWords(arguments, words, rest)) {
        return WriteArgumentProblem(context, allocator, spec, TooFewProblem);
    }

    if (!rest.IsEmpty()) {
        return WriteArgumentProblem(context, allocator, spec, TooManyProblem);
    }

    auto found = FindConsoleObject(world_->Objects(), world_->Access(), words[0]);
    if (!found) {
        return WriteMissingObject(context, allocator, spec.name, words[0], found.Error());
    }

    auto written = WriteObjectValues(context, spec.name, found.Value(), words[1]);
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    if (!written.Value()) {
        return WriteLine(context, allocator, "{} {} has no value at {}", spec.name, words[0],
                         words[1]);
    }

    return Result<void>::Success();
}

Result<void> CheatSystem::SetObjectValue(cvar::CommandContext& context,
                                         StringView arguments) noexcept {
    Allocator& allocator = *allocator_;
    const ObjectCommandSpec& spec = ObjectCommands[2];
    StringView words[2];
    StringView value;
    if (!SplitWords(arguments, words, value) || value.IsEmpty()) {
        return WriteArgumentProblem(context, allocator, spec, TooFewProblem);
    }

    // 치트 판정(Global AND World 범위 — 24.4절 1단계와 같다).
    if (!config_->CheatsAllowed(world_->CVarScope())) {
        return WriteLine(context, allocator, "{} {}", spec.name, CheatsDisabledProblem);
    }

    ObjectRegistry& registry = world_->Objects();
    const ObjectAccessContext access = world_->Access();
    auto found = FindConsoleObject(registry, access, words[0]);
    if (!found) {
        return WriteMissingObject(context, allocator, spec.name, words[0], found.Error());
    }

    String text(allocator);
    Result<void> built = text.TryAppend(words[1]);
    if (built) {
        built = text.TryAppend("=");
    }

    if (built) {
        built = text.TryAppend(value);
    }

    if (!built) {
        return built;
    }

    // 붙인 `=`를 최상위에서 찾지 못하면 경로의 `[`·key 따옴표가 닫히지 않은 것이다. 경로 낱말 안의
    // `=`(`[...]`·key 따옴표 밖)는 대입을 다른 경로로 나누므로 거부한다.
    TextAssignment assignment;
    if (!reflection_text::MakeTextAssignment(text.View(), 0, assignment)) {
        return WriteLine(context, allocator, "{} {} {}: {}", spec.name, words[0], words[1],
                         PathUnclosedProblem);
    }

    if (assignment.path.ByteCount() != words[1].ByteCount()) {
        return WriteLine(context, allocator, "{} {} {}: {}", spec.name, words[0], words[1],
                         PathEqualsProblem);
    }

    ObjectConsoleResolver resolver(registry, access);
    TextCodecOptions options;
    options.names = registry.Names();
    options.resolver = &resolver;
    options.validateStructHooks = true;
    TextDiagnostics diagnostics(allocator);
    auto prepared = reflection_text::PrepareAssignments(
        AssignmentTarget::Live(registry, access, found.Value()),
        Span<const TextAssignment>(&assignment, 1), options, diagnostics);
    // 준비·게시 실패는 진단이 있으면 진단 줄, 없으면 실패 줄이다(struct 검증 hook은 게시 때 돌고
    // 같은 진단 목록에 남긴다).
    auto reportFailure = [&](ErrorCode error) noexcept -> Result<void> {
        if (diagnostics.Count() == 0) {
            return WriteFailure(context, allocator, spec.name, error);
        }

        for (usize index = 0; index < diagnostics.Count(); ++index) {
            const TextDiagnostic item = diagnostics.Get(index);
            const StringView path = item.path.IsEmpty() ? words[1] : item.path;
            if (auto written = WriteLine(context, allocator, "{} {} {}: {}", spec.name, words[0],
                                         path, item.message);
                !written) {
                return written;
            }
        }

        return Result<void>::Success();
    };
    if (!prepared) {
        return reportFailure(prepared.Error());
    }

    if (auto published = prepared.Value().Publish(); !published) {
        return reportFailure(published.Error());
    }

    // 게시 뒤 출력의 할당 실패는 값이 이미 바뀐 채 명령만 실패로 끝난다(24.5절).
    auto written = WriteObjectValues(context, spec.name, found.Value(), words[1]);
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    if (!written.Value()) {
        return WriteLine(context, allocator, "{} {} has no value at {}", spec.name, words[0],
                         words[1]);
    }

    return Result<void>::Success();
}

Result<bool> CheatSystem::WriteObjectValues(cvar::CommandContext& context, StringView command,
                                            ObjectHandle object, StringView path) noexcept {
    Allocator& allocator = *allocator_;
    ObjectRegistry& registry = world_->Objects();
    const ObjectAccessContext access = world_->Access();
    ObjectConsoleResolver resolver(registry, access);
    TextCodecOptions options;
    options.use = TextUse::Report;
    options.names = registry.Names();
    options.resolver = &resolver;
    String lines(allocator);
    auto exported = reflection_text::ExportLines(AssignmentTarget::Live(registry, access, object),
                                                 lines, options);
    if (!exported) {
        auto written = WriteFailure(context, allocator, command, exported.Error());
        return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
    }

    // 요청 경로를 정규 텍스트로 바꿔 고른다(24.5절 경로 정규화).
    String normalized(allocator);
    if (auto made = NormalizePath(registry, access, object, path, normalized); !made) {
        return Result<bool>::Failure(made.Error());
    }

    const StringView request = normalized.View();
    const StringView all = lines.View();
    // relation 관계의 줄을 쓴다(쓴 줄이 있는지를 돌려준다).
    auto writeMatching = [&](LineMatch relation) noexcept -> Result<bool> {
        bool any = false;
        usize start = 0;
        while (start < all.ByteCount()) {
            usize end = start;
            while (end < all.ByteCount() && all.Data()[end] != '\n') {
                ++end;
            }

            const StringView line = all.SliceBytes(start, end - start);
            start = end + 1;
            if (line.IsEmpty() || MatchLine(line, request) != relation) {
                continue;
            }

            any = true;
            if (auto written = WriteLine(context, allocator, "{}", line); !written) {
                return Result<bool>::Failure(written.Error());
            }
        }

        return Result<bool>::Success(any);
    };
    auto under = writeMatching(LineMatch::Under);
    if (!under || under.Value()) {
        return under;
    }

    // 경로 아래 줄이 없으면 그 원소를 묶은 컨테이너 줄이다(24.5절 obj.get 출력).
    return writeMatching(LineMatch::Packs);
}

} // namespace rocks
