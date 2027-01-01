#include <Base/Compiler.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeRendererInSystem.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/RendererInfoPortBase.generated.h>
#include <Plume/RendererInfoPortBase.h>
#include <PlumeCook/PlumeMakePortObjects.h>
#include <PlumeSchema/PlumePortDefaults.h>

#include "PlumeCookLog.h"

// 포트 객체 사본이다(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.6절).
namespace rocks {

namespace plume_make_port_objects {

namespace {

#if ROCKS_WITH_EDITOR_DATA

// 사본 이름 앞머리와 번호 자리 수 상한이다("PlumePort_" + uint32 10진).
constexpr StringView PortObjectPrefix = "PlumePort_";
constexpr usize PortObjectPrefixLength = 10;
constexpr usize PortObjectMaxDigits = 10;
constexpr uint32 DecimalBase = 10;

// 검사한 주인 하나의 표 원소다(빌림을 놓은 뒤에도 쓰려고 옮겨 둔다).
struct OwnerEntry {
    Guid node;
    ObjectHandle port;
    // 이 원소에 진단이 있다(복사하지 않는다).
    bool flagged = false;
};

// 검사한 주인 하나다.
struct Owner {
    explicit Owner(Allocator& allocator) noexcept : entries(allocator) {
    }

    PlumePortOwnerKind kind = PlumePortOwnerKind::None;
    int32 emitter = -1;
    AssetId script;
    Guid scriptVersion;
    ObjectHandle handle;
    Array<OwnerEntry> entries;
};

Result<void> MakeFail(ErrorCode error, const char* cause) noexcept {
    Log::Error(LogPlumeCook, "Plume port objects failed: {Cause} ({Error})", cause,
               ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// 근원 source의 origin 원소다(범위 밖이면 null).
const PlumeCompiledPortData* OriginOf(const PlumeCompiledSystemData& compiled,
                                      const PlumeCompiledPortSourceData& source) noexcept {
    const PlumeCompiledScriptData* script = PlumeCompiledScriptAt(compiled, source.script);
    if (script == nullptr || source.element < 0 ||
        static_cast<usize>(source.element) >= script->ports.Size()) {
        return nullptr;
    }

    return &script->ports[static_cast<usize>(source.element)];
}

// origin 원소의 주인이 owner인가.
bool SameOwner(const Owner& owner, const PlumeCompiledPortData& origin) noexcept {
    if (origin.owner != owner.kind) {
        return false;
    }

    switch (owner.kind) {
    case PlumePortOwnerKind::System:
        return true;
    case PlumePortOwnerKind::Emitter:
        return origin.emitter == owner.emitter;
    case PlumePortOwnerKind::Script:
        return origin.script == owner.script && origin.scriptVersion == owner.scriptVersion;
    default:
        return false;
    }
}

// owner 표를 빌려 검사하고 원소를 옮겨 둔다. 진단은 issues에 더한다.
template <class T>
Result<void> CheckOwner(ObjectRegistry& registry, const ObjectAccessContext& access, Owner& owner,
                        Array<PlumePortOwnerIssue>& issues) noexcept {
    auto borrowed = registry.Resolve<T>(access, owner.handle);
    if (!borrowed) {
        return MakeFail(borrowed.Error(), "a graph owner could not be borrowed");
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return MakeFail(value.Error(), "a graph owner could not be read");
    }

    const T& graphOwner = *value.Value();
    for (usize index = 0; index < graphOwner.portDefaults.Size(); ++index) {
        const PlumeGraphPortDefault& entry = graphOwner.portDefaults[index];
        if (!owner.entries.TryPushBack(OwnerEntry{entry.node, entry.port.Handle(), false})) {
            return MakeFail(ErrorCode::OutOfMemory, "the owner entries could not grow");
        }
    }

    Array<PlumePortDefaultIssue> found(owner.entries.GetAllocator());
    if (auto checked = PlumeCheckPortDefaults(graphOwner.graph, graphOwner.portDefaults, registry,
                                              access, owner.handle, found);
        !checked) {
        return MakeFail(checked.Error(), "a graph owner's port defaults could not be checked");
    }

    for (const PlumePortDefaultIssue& issue : found) {
        owner.entries[issue.index].flagged = true;
        PlumePortOwnerIssue line;
        line.owner = owner.kind;
        line.emitter = owner.emitter;
        line.script = owner.script;
        line.scriptVersion = owner.scriptVersion;
        line.issue = issue;
        if (!issues.TryPushBack(line)) {
            return MakeFail(ErrorCode::OutOfMemory, "the port default issues could not grow");
        }
    }

    return Result<void>::Success();
}

// owner를 찾아 owners에 더하고 검사한다.
Result<void> AddOwner(ObjectRegistry& registry, const ObjectAccessContext& access,
                      Array<Owner>& owners, Owner&& owner,
                      Array<PlumePortOwnerIssue>& issues) noexcept {
    if (!owners.TryPushBack(Move(owner))) {
        return MakeFail(ErrorCode::OutOfMemory, "the owner list could not grow");
    }

    Owner& added = owners[owners.Size() - 1];
    switch (added.kind) {
    case PlumePortOwnerKind::System:
        return CheckOwner<PlumeSystem>(registry, access, added, issues);
    case PlumePortOwnerKind::Emitter:
        return CheckOwner<PlumeEmitterVersion>(registry, access, added, issues);
    case PlumePortOwnerKind::Script:
        return CheckOwner<PlumeScriptVersion>(registry, access, added, issues);
    default:
        return MakeFail(ErrorCode::InvalidArgument, "a graph owner kind is not known");
    }
}

// 주인 셋(시스템, 활성 slot 이미터 판, Object 근원 origin이 가리킨 이미터 slot·스크립트 판 — 처리기
// 스크립트는 비활성 slot에도 있다)을 모으고 검사한다.
Result<void> CollectOwners(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const PlumeCompiledSystemData& compiled,
                           const PlumePortOwnerLookup& lookup, Array<Owner>& owners,
                           Array<PlumePortOwnerIssue>& issues) noexcept {
    Allocator& allocator = owners.GetAllocator();
    auto system = lookup.FindSystem();
    if (!system) {
        return MakeFail(system.Error(), "the system could not be found");
    }

    Owner systemOwner(allocator);
    systemOwner.kind = PlumePortOwnerKind::System;
    systemOwner.handle = system.Value();
    if (auto added = AddOwner(registry, access, owners, Move(systemOwner), issues); !added) {
        return added;
    }

    for (usize slot = 0; slot < compiled.emitters.Size(); ++slot) {
        if (!compiled.emitters[slot].enabled) {
            continue;
        }

        auto emitter = lookup.FindEmitter(static_cast<int32>(slot));
        if (!emitter) {
            return MakeFail(emitter.Error(), "an emitter version could not be found");
        }

        Owner emitterOwner(allocator);
        emitterOwner.kind = PlumePortOwnerKind::Emitter;
        emitterOwner.emitter = static_cast<int32>(slot);
        emitterOwner.handle = emitter.Value();
        if (auto added = AddOwner(registry, access, owners, Move(emitterOwner), issues); !added) {
            return added;
        }
    }

    for (const PlumeCompiledPortSourceData& source : compiled.portSources) {
        if (source.kind != PlumePortSourceKind::Object) {
            continue;
        }

        const PlumeCompiledPortData* origin = OriginOf(compiled, source);
        if (origin == nullptr) {
            return MakeFail(ErrorCode::InvalidArgument, "a port source origin is out of range");
        }

        bool listed = false;
        for (const Owner& owner : owners) {
            listed = listed || SameOwner(owner, *origin);
        }

        if (listed) {
            continue;
        }

        if (origin->owner == PlumePortOwnerKind::Emitter) {
            if (origin->emitter < 0 ||
                static_cast<usize>(origin->emitter) >= compiled.emitters.Size()) {
                return MakeFail(ErrorCode::InvalidArgument,
                                "a port source origin emitter is out of range");
            }

            auto emitter = lookup.FindEmitter(origin->emitter);
            if (!emitter) {
                return MakeFail(emitter.Error(), "an emitter version could not be found");
            }

            Owner emitterOwner(allocator);
            emitterOwner.kind = PlumePortOwnerKind::Emitter;
            emitterOwner.emitter = origin->emitter;
            emitterOwner.handle = emitter.Value();
            if (auto added = AddOwner(registry, access, owners, Move(emitterOwner), issues);
                !added) {
                return added;
            }

            continue;
        }

        if (origin->owner != PlumePortOwnerKind::Script) {
            return MakeFail(ErrorCode::InvalidArgument, "a port source origin has no graph owner");
        }

        auto script = lookup.FindScript(origin->script, origin->scriptVersion);
        if (!script) {
            return MakeFail(script.Error(), "a script version could not be found");
        }

        Owner scriptOwner(allocator);
        scriptOwner.kind = PlumePortOwnerKind::Script;
        scriptOwner.script = origin->script;
        scriptOwner.scriptVersion = origin->scriptVersion;
        scriptOwner.handle = script.Value();
        if (auto added = AddOwner(registry, access, owners, Move(scriptOwner), issues); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 진단마다 쓰이는 원소인지 정한다(어떤 Object 근원 origin이 그 주인의 그 노드다).
void MarkUsed(const PlumeCompiledSystemData& compiled, const Array<Owner>& owners,
              Array<PlumePortOwnerIssue>& issues) noexcept {
    for (PlumePortOwnerIssue& line : issues) {
        for (const PlumeCompiledPortSourceData& source : compiled.portSources) {
            const PlumeCompiledPortData* origin =
                source.kind == PlumePortSourceKind::Object ? OriginOf(compiled, source) : nullptr;
            if (origin == nullptr || origin->node != line.issue.node) {
                continue;
            }

            for (const Owner& owner : owners) {
                if (owner.kind == line.owner && owner.emitter == line.emitter &&
                    owner.script == line.script && owner.scriptVersion == line.scriptVersion &&
                    SameOwner(owner, *origin)) {
                    line.used = true;
                }
            }
        }
    }
}

// "PlumePort_" + number 10진을 buffer에 쓰고 길이를 돌려준다.
usize WriteObjectName(uint32 number,
                      char (&buffer)[PortObjectPrefixLength + PortObjectMaxDigits]) noexcept {
    for (usize index = 0; index < PortObjectPrefixLength; ++index) {
        buffer[index] = PortObjectPrefix.Data()[index];
    }

    char digits[PortObjectMaxDigits];
    usize count = 0;
    do {
        digits[count++] = static_cast<char>('0' + number % DecimalBase);
        number /= DecimalBase;
    } while (number != 0);

    for (usize index = 0; index < count; ++index) {
        buffer[PortObjectPrefixLength + index] = digits[count - 1 - index];
    }

    return PortObjectPrefixLength + count;
}

// Object 근원 하나의 사본을 만든다.
Result<RootRef<PlumeDataPort>> MakeCopy(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        const PlumeCompiledSystemData& compiled,
                                        const Array<Owner>& owners, ObjectHandle outer,
                                        uint32 number) noexcept {
    using Made = Result<RootRef<PlumeDataPort>>;
    const PlumeCompiledPortSourceData& source = compiled.portSources[number];
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(source.type);
    if (desc == nullptr) {
        (void)MakeFail(ErrorCode::InvalidArgument, "a port source type is not a port type");
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    const PlumeCompiledPortData* origin = OriginOf(compiled, source);
    if (origin == nullptr) {
        (void)MakeFail(ErrorCode::InvalidArgument, "a port source origin is out of range");
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    ObjectHandle original;
    bool owned = false;
    for (const Owner& owner : owners) {
        if (!SameOwner(owner, *origin)) {
            continue;
        }

        // 노드의 첫 원소만 본다(겹친 뒤 원소는 Duplicate 진단이다).
        owned = true;
        for (const OwnerEntry& entry : owner.entries) {
            if (entry.node == origin->node) {
                original = entry.flagged ? ObjectHandle{} : entry.port;
                break;
            }
        }

        break;
    }

    // CollectOwners가 모든 Object 근원 origin의 주인을 모으므로 없으면 compiled가 어긋난 것이다.
    if (!owned) {
        (void)MakeFail(ErrorCode::InvalidArgument, "a port source origin has no graph owner");
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    char name[PortObjectPrefixLength + PortObjectMaxDigits];
    const usize length = WriteObjectName(number, name);
    auto made = registry.NewObject<PlumeDataPort>(access, desc->objectType, outer,
                                                  StringView(name, length));
    if (!made) {
        (void)MakeFail(made.Error(), "a port object copy could not be created");
        return Made::Failure(made.Error());
    }

    if (!original.IsNull()) {
        if (auto copied = PlumeCopyPort(registry, access, original, made.Value().Handle());
            !copied) {
            const ObjectHandle handle = made.Value().Handle();
            made.Value().Reset();
            (void)registry.Discard(access, handle);
            (void)MakeFail(copied.Error(), "a port default could not be copied");
            return Made::Failure(copied.Error());
        }
    }

    return made;
}

// 렌더러 정보 포트 사본 copy의 참조 검사다(9.14.6절): 시스템 밖 렌더러면 issues에 더한다. 렌더러
// 정보 포트가 아니거나 빈 참조면 아무 일도 없다.
Result<void> CheckRenderer(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const PlumePortOwnerLookup& owners, ObjectHandle copy, uint32 source,
                           Array<PlumePortRendererIssue>& issues) noexcept {
    ObjectHandle renderer;
    {
        auto borrowed = registry.Resolve<RendererInfoPortBase>(access, copy);
        if (!borrowed) {
            if (borrowed.Error() == ErrorCode::TypeMismatch) {
                return Result<void>::Success();
            }

            return MakeFail(borrowed.Error(), "the port copy could not be read");
        }

        auto read = borrowed.Value().Get();
        if (!read) {
            if (read.Error() == ErrorCode::TypeMismatch) {
                return Result<void>::Success();
            }

            return MakeFail(read.Error(), "the port copy could not be read");
        }

        renderer = read.Value()->RendererHandle();
    }

    if (renderer.IsNull()) {
        return Result<void>::Success();
    }

    auto system = owners.FindSystem();
    if (!system) {
        return MakeFail(system.Error(), "the system could not be found");
    }

    auto inside = PlumeRendererInSystem(registry, access, system.Value(), renderer);
    if (!inside) {
        return MakeFail(inside.Error(), "the renderer reference could not be checked");
    }

    if (inside.Value()) {
        return Result<void>::Success();
    }

    if (!issues.TryPushBack(PlumePortRendererIssue{source})) {
        return MakeFail(ErrorCode::OutOfMemory, "the renderer issues could not grow");
    }

    return Result<void>::Success();
}

#endif

} // namespace

} // namespace plume_make_port_objects

Result<void> PlumeMakePortObjects(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  const PlumeCompiledSystemData& compiled,
                                  const PlumePortOwnerLookup& owners, ObjectHandle outer,
                                  PlumePortObjects& out) noexcept {
    out.objects.Clear();
    out.issues.Clear();
    out.rendererIssues.Clear();
#if ROCKS_WITH_EDITOR_DATA
    using namespace plume_make_port_objects;
    Array<Owner> listed(out.issues.GetAllocator());
    // 실패하면 만든 사본을 Discard하고 out을 비운다.
    auto fail = [&](Result<void> failed) noexcept {
        for (RootRef<PlumeDataPort>& object : out.objects) {
            const ObjectHandle handle = object.Handle();
            object.Reset();
            if (!handle.IsNull()) {
                (void)registry.Discard(access, handle);
            }
        }

        out.objects.Clear();
        out.issues.Clear();
        out.rendererIssues.Clear();
        return failed;
    };

    if (auto collected = CollectOwners(registry, access, compiled, owners, listed, out.issues);
        !collected) {
        return fail(Move(collected));
    }

    MarkUsed(compiled, listed, out.issues);
    for (usize index = 0; index < compiled.portSources.Size(); ++index) {
        // User·Collection 자리는 비어 있다(실행 객체는 인스턴스 userPorts·PU11a2 컬렉션 인스턴스가
        // 준다 — 12.11.6절).
        if (compiled.portSources[index].kind == PlumePortSourceKind::User ||
            compiled.portSources[index].kind == PlumePortSourceKind::Collection) {
            if (!out.objects.TryEmplaceBack()) {
                return fail(MakeFail(ErrorCode::OutOfMemory, "the port objects could not grow"));
            }

            continue;
        }

        auto made = MakeCopy(registry, access, compiled, listed, outer, static_cast<uint32>(index));
        if (!made) {
            return fail(Result<void>::Failure(made.Error()));
        }

        // 넣기가 실패하면 RootRef가 옮겨졌는지 알 수 없으므로 handle을 먼저 잡아 둔다.
        const ObjectHandle handle = made.Value().Handle();
        if (!out.objects.TryPushBack(Move(made.Value()))) {
            made.Value().Reset();
            (void)registry.Discard(access, handle);
            return fail(MakeFail(ErrorCode::OutOfMemory, "the port objects could not grow"));
        }

        if (auto checked = CheckRenderer(registry, access, owners, handle,
                                         static_cast<uint32>(index), out.rendererIssues);
            !checked) {
            return fail(Move(checked));
        }
    }

    return Result<void>::Success();
#else
    (void)registry;
    (void)access;
    (void)compiled;
    (void)owners;
    (void)outer;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks
