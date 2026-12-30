#include <ScriptModules/ScriptModulesSubsystem.h>

#include <Config/ConfigContext.h>
#include <Core/Error.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Platform/Atomics.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptModules/ScriptModuleSignature.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include "ScriptModulesLog.h"
#include "ScriptModulesSettings.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScriptModulesSubsystem)

// 외부 모듈을 넣고 빼는 엔진 Subsystem이다(Docs/Design/SparksRelease.ko.md 7.3–7.7절).
namespace rocks {

namespace {

// 등록된 신뢰 키다(SetModuleTrust). 가리키는 값은 등록 전에 다 만들어져 있다.
const ScriptModuleTrust* ModuleTrustSource = nullptr;

// Stuck 로그에 적는 클래스 수의 상한이다.
constexpr usize MaxReportedClasses = 8;
constexpr usize ReasonInlineBytes = 256;

// 거부된 내리기를 다시 요청하기까지 쉬는 프레임 수다. 그사이 다른 모듈이 나아간다.
constexpr uint32 RefusedRetryFrames = 30;

StringView PathOf(const sparks::BytecodeModule& module) noexcept {
    return module.String(module.path);
}

const sparks::BytecodeModule* FindIn(const ScriptProgram& program, StringView path) noexcept {
    for (const sparks::BytecodeModule* const module : program.Modules()) {
        if (PathOf(*module) == path) {
            return module;
        }
    }

    return nullptr;
}

bool SameInterface(const sparks::BytecodeModule& module, const ContentHash& expected) noexcept {
    static_assert(sizeof(module.interfaceHash) == sizeof(expected.bytes));
    bool same = true;
    for (usize at = 0; at < sizeof(expected.bytes); ++at) {
        same = same && module.interfaceHash[at] == expected.bytes[at];
    }

    return same;
}

} // namespace

struct ScriptModulesSubsystem::Entry {
    explicit Entry(Allocator& allocator) noexcept : name(allocator), reason(allocator) {
    }

    const ScriptProgram& Program() const noexcept {
        return module.package->Program();
    }

    String name;
    String reason;
    // Failed면 꾸러미가 없다.
    OpenedScriptModule module;
    ScriptModuleState state = ScriptModuleState::Loading;
    // 마지막으로 요청한 프로그램에 들어 있는지다.
    bool placed = false;
    // 권한을 보았는지다.
    bool checked = false;
    // 내리는 reload가 거부됐는지다.
    bool refused = false;
    // 내리려고 끝낸 객체의 회수를 World에 요청했는지다.
    bool collecting = false;
    uint32 unloadFrames = 0;
};

const char* ScriptModuleStateName(ScriptModuleState state) noexcept {
    switch (state) {
    case ScriptModuleState::Loading:
        return "Loading";
    case ScriptModuleState::Loaded:
        return "Loaded";
    case ScriptModuleState::Unloading:
        return "Unloading";
    case ScriptModuleState::Stuck:
        return "Stuck";
    case ScriptModuleState::Failed:
        return "Failed";
    }

    return "Unknown";
}

EngineSubsystemType ScriptModulesSubsystem::Type() noexcept {
    static const SubsystemKey required[] = {SubsystemKeyOf<ScriptGameSubsystem>()};
    EngineSubsystemType type;
    type.key = SubsystemKeyOf<ScriptModulesSubsystem>();
    type.name = "ScriptModules";
    type.dependencies = required;
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
        auto created = UniquePtr<ScriptModulesSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<EngineSubsystem>>::Success(
            UniquePtr<EngineSubsystem>(Move(created.Value())));
    };
    return type;
}

void ScriptModulesSubsystem::SetModuleTrust(const ScriptModuleTrust* trust) noexcept {
    platform::AtomicStore<platform::MemoryOrder::Release>(&ModuleTrustSource, trust);
}

ScriptModulesSubsystem::ScriptModulesSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), modules_(allocator) {
}

ScriptModulesSubsystem::~ScriptModulesSubsystem() = default;

Result<void> ScriptModulesSubsystem::Initialize(Engine& engine) noexcept {
    // 필수 의존이라 언제나 있고, 설정 문맥도 그것이 요구한다.
    host_ = &engine.GetSubsystem<ScriptGameSubsystem>()->ProgramHost();
    enabled_ = script_modules_detail::EnabledVar.Get();
    if (enabled_ &&
        build::CurrentScriptPolicy().externalModules == build::ExternalScriptAccess::None) {
        Log::Error(LogScriptModules,
                   "sparks.modules.enabled is on, but this executable was built without external "
                   "script modules (TargetRules.ExternalModules)");
    }

    host_->SetGameReloadGate(&AllowGameReload, this);
    host_->Session().SetModuleStandingSource({&FindStanding, this});
    boundSettings_ = engine.Settings();
    for (const cvar::ConsoleCommand* const command : script_modules_detail::Commands()) {
        if (auto bound = boundSettings_->BindCommand(*command, *this); !bound) {
            Log::Warning(LogScriptModules,
                         "A sparks.modules console command could not be bound ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    return Result<void>::Success();
}

void ScriptModulesSubsystem::Deinitialize(Engine&) noexcept {
    for (const cvar::ConsoleCommand* const command : script_modules_detail::Commands()) {
        (void)boundSettings_->UnbindCommand(*command, *this);
    }

    host_->Session().SetModuleStandingSource({});
    host_->SetGameReloadGate(nullptr, nullptr);
    changing_ = nullptr;
    modules_.Clear();
    host_ = nullptr;
}

ScriptModulesSubsystem::Entry* ScriptModulesSubsystem::Find(StringView name) const noexcept {
    for (const UniquePtr<Entry>& entry : modules_) {
        if (entry->name.View() == name) {
            return entry.Get();
        }
    }

    return nullptr;
}

void ScriptModulesSubsystem::Remove(const Entry& entry) noexcept {
    for (usize at = 0; at < modules_.Size(); ++at) {
        if (modules_[at].Get() == &entry) {
            static_cast<void>(modules_.TryRemoveAt(at)); // 줄이기는 실패하지 않는다
            return;
        }
    }
}

ScriptModuleStatus ScriptModulesSubsystem::Module(usize index) const noexcept {
    const Entry& entry = *modules_[index];
    ScriptModuleStatus status;
    status.name = entry.name.View();
    status.state = entry.state;
    status.reason = entry.reason.View();
    status.contentVersion = entry.module.contentVersion;
    status.permissions = entry.module.permissions;
    status.isSigned = entry.module.isSigned;
    return status;
}

bool ScriptModulesSubsystem::FindModule(StringView name, ScriptModuleStatus& out) const noexcept {
    for (usize at = 0; at < modules_.Size(); ++at) {
        if (modules_[at]->name.View() == name) {
            out = Module(at);
            return true;
        }
    }

    return false;
}

Result<void> ScriptModulesSubsystem::CheckInterfaces(const OpenedScriptModule& module, bool queued,
                                                     StringBuilderBase& reason) const noexcept {
    const ScriptProgram& requested = *host_->RequestedProgram();
    for (const ScriptModuleDependency& needed : module.package->Dependencies()) {
        const StringView path = needed.path.View();
        const Entry* provider = nullptr;
        for (const UniquePtr<Entry>& entry : modules_) {
            if ((entry->placed || (queued && entry->state == ScriptModuleState::Loading)) &&
                FindIn(entry->Program(), path) != nullptr) {
                provider = entry.Get();
            }
        }

        if (provider != nullptr && (provider->state == ScriptModuleState::Unloading ||
                                    provider->state == ScriptModuleState::Stuck)) {
            reason.AppendFormat("it uses the script module '{}' of the external module '{}', "
                                "which is being unloaded",
                                path, provider->name.View());
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const sparks::BytecodeModule* const found =
            FindIn(provider != nullptr ? provider->Program() : requested, path);
        if (found == nullptr) {
            reason.AppendFormat("it uses the script module '{}', which this game does not have",
                                path);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (!SameInterface(*found, needed.interfaceHash)) {
            reason.AppendFormat("it was built with another version of the script module '{}'; "
                                "build it again with this version of the game",
                                path);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        // 권한이 더 많은 외부 모듈을 거쳐 자기에게 없는 기능을 쓰지 못한다.
        if (provider != nullptr &&
            !HoldsScriptPermissions(module.permissions, provider->module.permissions)) {
            reason.AppendFormat("it uses the external module '{}', which has permissions that this "
                                "module does not have",
                                provider->name.View());
            return Result<void>::Failure(ErrorCode::PermissionDenied);
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptModulesSubsystem::CheckProgram(const OpenedScriptModule& module, bool queued,
                                                  StringBuilderBase& reason) const noexcept {
    const ScriptModulePackage& package = *module.package;
    const sparks::CodeStrip strip = package.Program().Strip();
    if (!sparks::CodeStripRuns(strip, ROCKS_WITH_SERVER_CODE != 0, ROCKS_WITH_CLIENT_CODE != 0)) {
        reason.AppendFormat("it was built without {} code, which this executable runs",
                            sparks::CodeStripName(strip));
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 겹치는 경로와 다른 strip은 합쳐 보면 안다(모듈 객체를 함께 쥐므로 싸다).
    Array<const ScriptProgram*> programs(allocator_);
    if (auto added = programs.TryPushBack(host_->RequestedProgram()); !added) {
        return added;
    }

    for (const UniquePtr<Entry>& entry : modules_) {
        if (queued && !entry->placed && entry->state == ScriptModuleState::Loading) {
            if (auto added = programs.TryPushBack(&entry->Program()); !added) {
                return added;
            }
        }
    }

    if (auto added = programs.TryPushBack(&package.Program()); !added) {
        return added;
    }

    if (auto merged = ScriptProgram::Merge(programs.View(), reason); !merged) {
        return Result<void>::Failure(merged.Error());
    }

    return CheckInterfaces(module, queued, reason);
}

Result<void> ScriptModulesSubsystem::CheckAccess(const OpenedScriptModule& module,
                                                 StringBuilderBase& reason) const noexcept {
    ScriptHost& script = host_->Session().Runtime()->Host();
    for (const sparks::BytecodeModule* const code : module.package->Program().Modules()) {
        if (auto allowed = script.CheckModuleAccess(*code, module.permissions, reason); !allowed) {
            return allowed;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptModulesSubsystem::Load(StringView name, Span<const uint8> bytes,
                                          StringBuilderBase& reason) noexcept {
    if (!enabled_) {
        reason.Append("external script modules are off in this game (sparks.modules.enabled)");
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    auto opened = OpenScriptModuleFile(
        name, bytes, build::CurrentScriptPolicy().externalModules,
        platform::AtomicLoad<platform::MemoryOrder::Acquire>(&ModuleTrustSource), reason);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const Entry* const known = Find(name);
    if (known != nullptr && known->state != ScriptModuleState::Failed) {
        reason.AppendFormat("the external module '{}' is already here ({}); unload it first", name,
                            ScriptModuleStateName(known->state));
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto fits = CheckProgram(opened.Value(), true, reason); !fits) {
        return fits;
    }

    // 권한은 엔진 함수의 타입 등록이 있어야 본다. World가 묶여 있지 않으면(첫 World 전, World
    // 사이) 묶인 뒤에 본다(StepLoad).
    const bool checked = host_->Session().BoundWorld() != nullptr;
    if (checked) {
        if (auto allowed = CheckAccess(opened.Value(), reason); !allowed) {
            return allowed;
        }
    }

    auto entry = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    Entry& added = *entry.Value();
    if (auto named = added.name.TryAssign(name); !named) {
        return named;
    }

    added.module = Move(opened.Value());
    added.checked = checked;
    if (auto kept = modules_.TryPushBack(Move(entry.Value())); !kept) {
        return kept;
    }

    if (known != nullptr) {
        Remove(*known);
    }

    return Result<void>::Success();
}

Result<void> ScriptModulesSubsystem::LoadFile(StringView path, StringBuilderBase& reason) noexcept {
    if (!enabled_) {
        return Load({}, {}, reason);
    }

    auto name = Path::BaseFileName(path);
    if (!name) {
        reason.AppendFormat("'{}' is not a file path", path);
        return Result<void>::Failure(name.Error());
    }

    Array<uint8> bytes(allocator_);
    bool existed = false;
    auto read = ReadWholeFile(platform::PhysicalFileSystem(), path, ScriptModuleEnvelopeMaxBytes,
                              bytes, existed);
    if (!read || !existed) {
        const ErrorCode error = read ? ErrorCode::NotFound : read.Error();
        reason.AppendFormat("the module file {} could not be read ({})", path,
                            ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    return Load(name.Value(), bytes.View(), reason);
}

Result<void> ScriptModulesSubsystem::Unload(StringView name, StringBuilderBase& reason) noexcept {
    Entry* const entry = Find(name);
    if (entry == nullptr) {
        reason.AppendFormat("there is no external module '{}'", name);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (entry->state == ScriptModuleState::Unloading) {
        return Result<void>::Success();
    }

    if (entry->state == ScriptModuleState::Failed) {
        Remove(*entry);
        return Result<void>::Success();
    }

    if (entry == changing_) {
        reason.AppendFormat("the external module '{}' is still being loaded", name);
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (const UniquePtr<Entry>& other : modules_) {
        if (other.Get() == entry || other->state == ScriptModuleState::Failed) {
            continue;
        }

        for (const ScriptModuleDependency& needed : other->module.package->Dependencies()) {
            if (FindIn(entry->Program(), needed.path.View()) != nullptr) {
                reason.AppendFormat("the external module '{}' uses '{}'; unload it first",
                                    other->name.View(), name);
                return Result<void>::Failure(ErrorCode::Busy);
            }
        }
    }

    if (!entry->placed) {
        Remove(*entry);
        return Result<void>::Success();
    }

    entry->state = ScriptModuleState::Unloading;
    entry->unloadFrames = 0;
    entry->refused = false;
    entry->collecting = false;
    entry->reason.Clear();
    return Result<void>::Success();
}

Result<void> ScriptModulesSubsystem::Request(const Entry* with, const Entry* without,
                                             StringBuilderBase& reason) noexcept {
    Array<const ScriptProgram*> externals(allocator_);
    for (const UniquePtr<Entry>& entry : modules_) {
        if ((entry->placed && entry.Get() != without) || entry.Get() == with) {
            if (auto added = externals.TryPushBack(&entry->Program()); !added) {
                return added;
            }
        }
    }

    return host_->RequestExternal(externals.View(), reason);
}

void ScriptModulesSubsystem::Fail(Entry& entry, StringView reason) noexcept {
    // 글자를 담지 못해도 상태는 바뀐다. 로그가 사유를 남긴다.
    static_cast<void>(entry.reason.TryAssign(reason));
    entry.state = ScriptModuleState::Failed;
    entry.placed = false;
    entry.module.package.Reset();
    Log::Error(LogScriptModules, "The external script module {Module} was not loaded: {Reason}",
               entry.name.View(), reason);
}

void ScriptModulesSubsystem::Settle() noexcept {
    if (changing_ == nullptr) {
        return;
    }

    Entry& entry = *changing_;
    changing_ = nullptr;
    // 다른 reload가 우리 요청의 칸을 덮었어도 그 프로그램에 우리 변경이 들어 있다. 그래서 적용된
    // 프로그램만 본다.
    const bool present =
        FindIn(*host_->RequestedProgram(), PathOf(entry.Program().Module(0))) != nullptr;
    const StringView refused = host_->Session().LastReload().reason;
    if (entry.state == ScriptModuleState::Loading) {
        if (!present) {
            Fail(entry, refused);
            return;
        }

        entry.state = ScriptModuleState::Loaded;
        Log::Info(LogScriptModules, "The external script module {Module} was loaded",
                  entry.name.View());
        return;
    }

    if (present) {
        static_cast<void>(entry.reason.TryAssign(refused));
        entry.refused = true;
        if (entry.unloadFrames >= UnloadFrameLimit) {
            MarkStuck(entry);
        }

        return;
    }

    Log::Info(LogScriptModules, "The external script module {Module} was unloaded",
              entry.name.View());
    Remove(entry);
}

bool ScriptModulesSubsystem::StepLoad(Entry& entry) noexcept {
    // World 사이에는 더하지 않는다. 등록은 World가 묶여야 하고, 그때 실패하면 사유를 돌려줄 곳이
    // 없다.
    if (host_->Session().BoundWorld() == nullptr) {
        return false;
    }

    StringBuilder<ReasonInlineBytes> reason(allocator_);
    if (!entry.checked) {
        if (auto allowed = CheckAccess(entry.module, reason); !allowed) {
            Fail(entry, reason.View().IsEmpty() ? StringView(ErrorCodeName(allowed.Error()))
                                                : reason.View());
            return false;
        }

        entry.checked = true;
    }

    // Load가 본 뒤에 게임 프로그램이 바뀌었거나 기다리던 모듈이 실패했을 수 있다.
    auto requested = CheckProgram(entry.module, false, reason);
    if (requested) {
        requested = Request(&entry, nullptr, reason);
    }

    if (!requested) {
        Fail(entry, reason.View().IsEmpty() ? StringView(ErrorCodeName(requested.Error()))
                                            : reason.View());
        return false;
    }

    entry.placed = true;
    changing_ = &entry;
    return true;
}

usize ScriptModulesSubsystem::EndObjects(const Entry& entry) noexcept {
    World* const world = host_->Session().BoundWorld();
    auto* const scripts = world != nullptr ? world->GetSubsystem<ScriptWorldSubsystem>() : nullptr;
    if (scripts == nullptr) {
        return 0;
    }

    Array<StringView> paths(allocator_);
    for (const sparks::BytecodeModule* const module : entry.Program().Modules()) {
        if (!paths.TryPushBack(PathOf(*module))) {
            return 1;
        }
    }

    auto left = scripts->EndModuleInstances(paths.View());
    return left ? left.Value() : 1;
}

bool ScriptModulesSubsystem::ObjectsReclaimed(Entry& entry) noexcept {
    World* const world = host_->Session().BoundWorld();
    if (world == nullptr) {
        return true;
    }

    if (!entry.collecting) {
        entry.collecting = true;
        world->RequestFullCollection();
        return false;
    }

    return world->IsFullCollectionSettled();
}

bool ScriptModulesSubsystem::StepUnload(Entry& entry) noexcept {
    // 요청이 거부되는 모듈도 한도에 걸리도록 요청보다 먼저 센다.
    ++entry.unloadFrames;
    const bool resting = entry.refused && entry.unloadFrames % RefusedRetryFrames != 0;
    if (EndObjects(entry) == 0 && ObjectsReclaimed(entry) && !resting) {
        StringBuilder<ReasonInlineBytes> reason(allocator_);
        if (Request(nullptr, &entry, reason)) {
            changing_ = &entry;
            return true;
        }

        static_cast<void>(entry.reason.TryAssign(reason.View()));
    }

    if (entry.unloadFrames >= UnloadFrameLimit) {
        MarkStuck(entry);
    }

    return false;
}

void ScriptModulesSubsystem::MarkStuck(Entry& entry) noexcept {
    // 남은 객체를 클래스마다 센다.
    struct Remaining {
        TypeId type;
        StringView name{};
        usize count = 0;
    };

    Remaining classes[MaxReportedClasses];
    usize classCount = 0;
    usize total = 0;
    Array<ObjectHandle> objects(allocator_);
    World* const world = host_->Session().BoundWorld();
    const ScriptRuntime* const runtime = host_->Session().Runtime();
    if (world != nullptr && runtime != nullptr) {
        for (const sparks::BytecodeModule* const module : entry.Program().Modules()) {
            static_cast<void>(runtime->ModuleInstances(PathOf(*module), objects));
        }
    }

    total = objects.Size();
    for (const ObjectHandle object : objects) {
        auto type = world->Objects().AcquireType(world->Access(), object);
        if (!type) {
            continue;
        }

        const TypeSchema& schema = type.Value().Schema();
        usize at = 0;
        while (at < classCount && classes[at].type != schema.id) {
            ++at;
        }

        if (at == MaxReportedClasses) {
            continue;
        }

        if (at == classCount) {
            classes[classCount++] =
                Remaining{schema.id, StringView(schema.name.Data(), schema.name.Size()), 0};
        }

        ++classes[at].count;
    }

    StringBuilder<ReasonInlineBytes> text(allocator_);
    if (total != 0) {
        text.AppendFormat("{} objects are still alive:", total);
        for (usize at = 0; at < classCount; ++at) {
            text.AppendFormat("{} {} x{}", at == 0 ? "" : ",", classes[at].name, classes[at].count);
        }
    } else {
        text.Append(entry.reason.IsEmpty() ? StringView("the script program did not accept it")
                                           : entry.reason.View());
    }

    static_cast<void>(entry.reason.TryAssign(text.View()));
    entry.state = ScriptModuleState::Stuck;
    Log::Error(LogScriptModules,
               "The external script module {Module} could not be unloaded in {Frames} frames: "
               "{Reason}. It is tried again when the World changes",
               entry.name.View(), UnloadFrameLimit, text.View());
}

void ScriptModulesSubsystem::OnFrameEnd(Engine&) noexcept {
    // reload 요청은 한 칸이다. 적용을 기다리는 동안에는 새로 요청하지 않는다. ScriptGameSubsystem이
    // 먼저 세대를 정리했으므로 RequestedProgram은 적용된 프로그램이다.
    if (modules_.IsEmpty() || host_->Session().ReloadPending()) {
        return;
    }

    Settle();
    // StepLoad와 StepUnload는 목록의 원소를 빼지 않는다.
    for (const UniquePtr<Entry>& entry : modules_) {
        if ((entry->state == ScriptModuleState::Unloading && StepUnload(*entry)) ||
            (entry->state == ScriptModuleState::Loading && StepLoad(*entry))) {
            return;
        }
    }
}

void ScriptModulesSubsystem::OnWorldDestroyed(Engine&, World&) noexcept {
    // 남아 있던 객체가 World와 함께 사라졌다.
    for (const UniquePtr<Entry>& entry : modules_) {
        if (entry->state == ScriptModuleState::Stuck) {
            entry->state = ScriptModuleState::Unloading;
            entry->unloadFrames = 0;
            entry->refused = false;
        }

        // 다음 World에서 끝낸 객체는 그 World가 다시 회수한다.
        entry->collecting = false;
    }
}

Result<void> ScriptModulesSubsystem::AllowGameReload(void* context, const ScriptProgram& next,
                                                     StringBuilderBase& reason) noexcept {
    const auto& self = *static_cast<const ScriptModulesSubsystem*>(context);
    for (const UniquePtr<Entry>& entry : self.modules_) {
        if (!entry->placed) {
            continue;
        }

        for (const ScriptModuleDependency& needed : entry->module.package->Dependencies()) {
            const StringView path = needed.path.View();
            bool external = false;
            for (const UniquePtr<Entry>& other : self.modules_) {
                external = external || (other->placed && FindIn(other->Program(), path) != nullptr);
            }

            const sparks::BytecodeModule* const found = FindIn(next, path);
            if (external || (found != nullptr && SameInterface(*found, needed.interfaceHash))) {
                continue;
            }

            reason.AppendFormat("the new program {} the script module '{}' that the external "
                                "module '{}' uses; unload '{}' first",
                                found == nullptr ? "does not have" : "changes the interface of",
                                path, entry->name.View(), entry->name.View());
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    return Result<void>::Success();
}

ScriptModuleStanding ScriptModulesSubsystem::FindStanding(void* context, StringView path) noexcept {
    const auto& self = *static_cast<const ScriptModulesSubsystem*>(context);
    for (const UniquePtr<Entry>& entry : self.modules_) {
        if (entry->placed && FindIn(entry->Program(), path) != nullptr) {
            return entry->state == ScriptModuleState::Unloading ||
                           entry->state == ScriptModuleState::Stuck
                       ? ScriptModuleStanding::Closing
                       : ScriptModuleStanding::External;
        }
    }

    return ScriptModuleStanding::Game;
}

} // namespace rocks
