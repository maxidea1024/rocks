#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#include "PlumeScriptSourcePortDefaults.h"

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/AssetImporter.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortDefaultObjects.generated.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumePortDefaults.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextJson.h>

#include "PlumeCookLog.h"

// 스크립트 원본 version.portDefaults 읽기·쓰기다(Docs/Design/Plume/09-DataPorts/
// 09.11-Pu8eCurvePorts.ko.md 9.11.8절 — PU8e2).
namespace rocks {

namespace {

// portDefaults 원소의 키다(properties는 생략할 수 있다 — 클래스 기본값).
constexpr StringView PortDefaultSourceKeys[] = {"node", "class", "properties"};
// 원본에 쓰지 않는 유도 칸이다(커브 포트 lut — 9.11.6절, 대소문자 무시).
constexpr StringView PortDefaultSourceDerivedField = "lut";

// portDefaults 형식 오류다(영어 Log와 InvalidSource).
Result<void> PortDefaultSourceFail(AssetImportContext& context, StringView reason,
                                   uint64 detail) noexcept {
    Log::Error(LogPlumeCook,
               "Plume script source {Path} port default {Detail} is invalid: {Reason}",
               context.Sources()[0].path, detail, reason);
    return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, detail);
}

// 원본과 무관한 단계 실패다(할당 실패 밖은 영어 Log, 진단 code 없음).
Result<void> PortDefaultSourceStepFail(AssetImportContext& context, StringView step,
                                       ErrorCode error) noexcept {
    if (error != ErrorCode::OutOfMemory) {
        Log::Error(LogPlumeCook, "Plume script source {Path}: {Step} failed ({Error})",
                   context.Sources()[0].path, step, ErrorCodeName(error));
    }

    return context.Fail(AssetDiagnosticCode::None, error, 0);
}

bool PortDefaultSourceKnownKeys(const JsonValue& object) noexcept {
    for (usize index = 0; index < object.Size(); ++index) {
        bool known = false;
        for (const StringView key : PortDefaultSourceKeys) {
            known = known || object.KeyAt(index) == key;
        }

        if (!known) {
            return false;
        }
    }

    return true;
}

// 테이블 진단 종류의 영어 이름이다(로그용).
StringView PortDefaultSourceIssueName(PlumePortDefaultIssueKind kind) noexcept {
    switch (kind) {
    case PlumePortDefaultIssueKind::NodeMissing:
        return "the graph has no node with this id";
    case PlumePortDefaultIssueKind::NotInput:
        return "the node is not an input node";
    case PlumePortDefaultIssueKind::NotPortType:
        return "the input type is not a registered port type";
    case PlumePortDefaultIssueKind::Duplicate:
        return "the node has an earlier entry";
    case PlumePortDefaultIssueKind::Null:
        return "the port object is missing";
    case PlumePortDefaultIssueKind::ClassMismatch:
        return "the port class does not match the input type";
    case PlumePortDefaultIssueKind::OutsideHolder:
        return "the port object is not under the port default holder";
    }

    return "unknown issue";
}

// 원소 하나를 읽는다(모양·class·lut 키).
Result<void> PortDefaultSourceReadEntry(AssetImportContext& context, const JsonValue& element,
                                        uint64 detail, PlumeScriptSourcePortDefault& out) noexcept {
    if (!element.IsObject() || !PortDefaultSourceKnownKeys(element)) {
        return PortDefaultSourceFail(
            context, "an entry must be an object with node, class and properties", detail);
    }

    const JsonValue node = element.Find("node");
    const JsonValue portClass = element.Find("class");
    const JsonValue properties = element.Find("properties");
    auto id = node.IsString() ? TryParseGuid(node.GetString())
                              : Result<Guid>::Failure(ErrorCode::InvalidArgument);
    if (!id || !portClass.IsString() || (properties.IsValid() && !properties.IsObject())) {
        return PortDefaultSourceFail(
            context, "node must be a guid, class a string and properties an object", detail);
    }

    // class는 등록된 포트 타입 이름이다(엔진 포트는 처음 찾을 때 등록된다 — 9.11.7절).
    auto type = PlumeTypeRegistry::Find(portClass.GetString());
    if (!type) {
        if (type.Error() == ErrorCode::NotFound) {
            return PortDefaultSourceFail(context, "the class is not a known type", detail);
        }

        return PortDefaultSourceStepFail(context, "finding the port class", type.Error());
    }

    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type.Value());
    if (desc == nullptr) {
        return PortDefaultSourceFail(context, "the class is not a data port class", detail);
    }

    if (properties.IsValid()) {
        for (usize index = 0; index < properties.Size(); ++index) {
            if (EqualsIgnoringAsciiCase(properties.KeyAt(index), PortDefaultSourceDerivedField)) {
                return PortDefaultSourceFail(context, "lut is derived data and cannot be written",
                                             detail);
            }
        }
    }

    out.node = id.Value();
    out.portClass = desc->objectType;
    out.properties = properties;
    out.detail = detail;
    return Result<void>::Success();
}

// version 쓰기 빌림으로 fn(PlumeScriptVersion&)를 부른다.
template <class Fn>
Result<void> PortDefaultSourceWithVersion(AssetImportContext& context, ObjectHandle version,
                                          StringView step, Fn&& fn) noexcept {
    auto borrowed =
        context.Registry().ResolveForWrite<PlumeScriptVersion>(context.Access(), version);
    if (!borrowed) {
        return PortDefaultSourceStepFail(context, step, borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return PortDefaultSourceStepFail(context, step, pointer.Error());
    }

    return fn(*pointer.Value());
}

// 테이블 원소를 모두 뗀다(비어 있으면 아무것도 하지 않는다).
Result<void> PortDefaultSourceClearTable(AssetImportContext& context,
                                         ObjectHandle version) noexcept {
    ObjectRegistry& registry = context.Registry();
    const ObjectAccessContext& access = context.Access();
    constexpr StringView clearStep = "clearing the port defaults";
    return PortDefaultSourceWithVersion(
        context, version, clearStep, [&](PlumeScriptVersion& value) noexcept -> Result<void> {
            if (value.portDefaults.Size() == 0) {
                return Result<void>::Success();
            }

            if (auto done = registry.ClearElements(access, version, value.portDefaults); !done) {
                return PortDefaultSourceStepFail(context, clearStep, done.Error());
            }

            return Result<void>::Success();
        });
}

// 테이블을 비우고 holder 아래 옛 객체를 모두 지운다(9.11.8절 임포트 차례 1 — 테이블이 먼저라 지울
// 객체를 가리키는 원소가 남지 않는다). holder가 없으면 지울 것이 없다.
Result<void> PortDefaultSourceClear(AssetImportContext& context, ObjectHandle version) noexcept {
    ObjectRegistry& registry = context.Registry();
    const ObjectAccessContext& access = context.Access();
    if (auto cleared = PortDefaultSourceClearTable(context, version); !cleared) {
        return cleared;
    }

    auto holder = registry.FindChild(access, version, PlumePortDefaultHolderName);
    if (!holder) {
        if (holder.Error() == ErrorCode::NotFound) {
            return Result<void>::Success();
        }

        return PortDefaultSourceStepFail(context, "finding the port default holder",
                                         holder.Error());
    }

    Array<ObjectHandle> inners(registry.ObjectAllocator());
    if (auto collected = registry.CollectInners(access, holder.Value(), InnerOrder::Direct, inners);
        !collected) {
        return PortDefaultSourceStepFail(context, "listing the old port defaults",
                                         collected.Error());
    }

    for (const ObjectHandle inner : inners) {
        if (auto discarded = registry.Discard(access, inner); !discarded) {
            return PortDefaultSourceStepFail(context, "discarding an old port default",
                                             discarded.Error());
        }
    }

    return Result<void>::Success();
}

// 대입 실패를 보고한다. 진단이 있으면 원본 오류(첫 진단 property 로그 + InvalidSource — Prepare의
// 칸·종류 오류와 Publish의 구조체 검증 hook 거부), 없으면 단계 실패(OutOfMemory·Busy 등)다.
Result<void>
PortDefaultSourceAssignFail(AssetImportContext& context, const PlumeScriptSourcePortDefault& entry,
                            StringView step, ErrorCode error,
                            const reflection_text::TextDiagnostics& diagnostics) noexcept {
    if (error != ErrorCode::InvalidArgument || diagnostics.Count() == 0) {
        return PortDefaultSourceStepFail(context, step, error);
    }

    const reflection_text::TextDiagnostic diagnostic = diagnostics.Get(0);
    Log::Error(LogPlumeCook,
               "Plume script source {Path} port default {Detail} property {Property}: {Message}",
               context.Sources()[0].path, entry.detail, diagnostic.path, diagnostic.message);
    return PortDefaultSourceFail(context, "a property does not apply", entry.detail);
}

// entry의 객체를 만들고 속성을 대입한다(9.11.8절 임포트 차례 2·3 — holder는 PlumeNewPortDefault가
// 만든다). 전제: created에 원소 하나를 넣을 자리가 있다(호출자가 미리 잡는다).
Result<ObjectHandle> PortDefaultSourceMake(AssetImportContext& context, ObjectHandle version,
                                           const PlumeScriptSourcePortDefault& entry,
                                           Array<ObjectHandle>& created) noexcept {
    ObjectRegistry& registry = context.Registry();
    ObjectHandle handle{};
    {
        auto port =
            PlumeNewPortDefault(registry, context.Access(), version, entry.node, entry.portClass);
        if (!port) {
            return Result<ObjectHandle>::Failure(
                PortDefaultSourceStepFail(context, "creating a port default", port.Error())
                    .Error());
        }

        handle = port.Value().Handle();
    }

    if (auto pushed = created.TryPushBack(handle); !pushed) {
        return Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
    }

    if (!entry.properties.IsValid() || entry.properties.Size() == 0) {
        return Result<ObjectHandle>::Success(handle);
    }

    reflection_text::TextCodecOptions codec;
    reflection_text::TextDiagnostics diagnostics(registry.ObjectAllocator());
    auto prepared = reflection_text::ImportJson(
        entry.properties,
        reflection_text::AssignmentTarget::Live(registry, context.Access(), handle), codec,
        diagnostics);
    if (!prepared) {
        return Result<ObjectHandle>::Failure(
            PortDefaultSourceAssignFail(context, entry, "preparing the port default properties",
                                        prepared.Error(), diagnostics)
                .Error());
    }

    if (auto published = prepared.Value().Publish(); !published) {
        return Result<ObjectHandle>::Failure(
            PortDefaultSourceAssignFail(context, entry, "publishing the port default properties",
                                        published.Error(), diagnostics)
                .Error());
    }

    return Result<ObjectHandle>::Success(handle);
}

// 테이블에 {node, port}를 더한다.
Result<void> PortDefaultSourceAdd(AssetImportContext& context, ObjectHandle version, Guid node,
                                  ObjectHandle port) noexcept {
    ObjectRegistry& registry = context.Registry();
    const ObjectAccessContext& access = context.Access();
    constexpr StringView addStep = "adding a port default";
    return PortDefaultSourceWithVersion(
        context, version, addStep, [&](PlumeScriptVersion& value) noexcept -> Result<void> {
            auto added = registry.AddElement(access, version, value.portDefaults);
            if (!added) {
                return PortDefaultSourceStepFail(context, addStep, added.Error());
            }

            PlumeGraphPortDefault& entry = value.portDefaults[added.Value()];
            entry.node = node;
            if (auto set = registry.SetElementReference(access, version, value.portDefaults,
                                                        added.Value(), entry.port, port);
                !set) {
                return PortDefaultSourceStepFail(context, addStep, set.Error());
            }

            return Result<void>::Success();
        });
}

// 테이블 진단을 돌린다(9.11.8절 임포트 차례 4). 첫 진단 원소의 detail로 실패한다(테이블은
// entries 차례로 만들었으니 진단 index가 entries 번호다).
Result<void> PortDefaultSourceCheck(AssetImportContext& context, ObjectHandle version,
                                    Span<const PlumeScriptSourcePortDefault> entries) noexcept {
    ObjectRegistry& registry = context.Registry();
    const ObjectAccessContext& access = context.Access();
    constexpr StringView checkStep = "checking the port defaults";
    auto borrowed = registry.Resolve<PlumeScriptVersion>(access, version);
    if (!borrowed) {
        return PortDefaultSourceStepFail(context, checkStep, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return PortDefaultSourceStepFail(context, checkStep, value.Error());
    }

    Array<PlumePortDefaultIssue> issues(registry.ObjectAllocator());
    if (auto checked = PlumeCheckPortDefaults(value.Value()->graph, value.Value()->portDefaults,
                                              registry, access, version, issues);
        !checked) {
        return PortDefaultSourceStepFail(context, checkStep, checked.Error());
    }

    if (issues.IsEmpty()) {
        return Result<void>::Success();
    }

    const PlumePortDefaultIssue& first = issues[0];
    if (first.index >= entries.Size()) {
        return PortDefaultSourceStepFail(context, checkStep, ErrorCode::Unsupported);
    }

    return PortDefaultSourceFail(context, PortDefaultSourceIssueName(first.kind),
                                 entries[first.index].detail);
}

} // namespace

Result<void> PlumeScriptSourceReadPortDefaults(AssetImportContext& context,
                                               const JsonValue& entries, uint64 firstDetail,
                                               Array<PlumeScriptSourcePortDefault>& out) noexcept {
    if (!entries.IsValid()) {
        return Result<void>::Success();
    }

    if (!entries.IsArray()) {
        return PortDefaultSourceFail(context, "version.portDefaults must be an array", 0);
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        PlumeScriptSourcePortDefault entry;
        const uint64 detail = firstDetail + index;
        if (auto read = PortDefaultSourceReadEntry(context, entries.At(index), detail, entry);
            !read) {
            return read;
        }

        for (const PlumeScriptSourcePortDefault& earlier : out) {
            if (earlier.node == entry.node) {
                return PortDefaultSourceFail(context, "the node has an earlier entry", detail);
            }
        }

        if (auto pushed = out.TryPushBack(entry); !pushed) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeScriptSourceApplyPortDefaults(AssetImportContext& context, ObjectHandle version,
                                                Span<const PlumeScriptSourcePortDefault> entries,
                                                Array<ObjectHandle>& created) noexcept {
    // 만든 객체를 기록하지 못해 놓치는 일이 없게 자리를 먼저 잡는다.
    if (auto reserved = created.TryReserve(created.Size() + entries.Size()); !reserved) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto cleared = PortDefaultSourceClear(context, version); !cleared) {
        return cleared;
    }

    for (const PlumeScriptSourcePortDefault& entry : entries) {
        auto port = PortDefaultSourceMake(context, version, entry, created);
        if (!port) {
            return Result<void>::Failure(port.Error());
        }

        if (auto added = PortDefaultSourceAdd(context, version, entry.node, port.Value()); !added) {
            return added;
        }
    }

    return PortDefaultSourceCheck(context, version, entries);
}

void PlumeScriptSourceDiscardPorts(AssetImportContext& context, ObjectHandle version,
                                   Span<const ObjectHandle> created) noexcept {
    // 테이블을 먼저 비운다(지울 객체를 가리키는 원소가 남지 않는다 — 다시 가져온 판은 빈 테이블로
    // 남는다). 이미 처음 오류로 실패하는 중이라 Fail을 부르지 않고 로그만 남긴다(진단을 덮지
    // 않는다).
    const auto logClearFailure = [&context](ErrorCode error) noexcept {
        Log::Error(LogPlumeCook,
                   "Plume script source {Path}: the port default table of a failed import could "
                   "not be cleared ({Error})",
                   context.Sources()[0].path, ErrorCodeName(error));
    };
    {
        auto borrowed =
            context.Registry().ResolveForWrite<PlumeScriptVersion>(context.Access(), version);
        if (!borrowed) {
            logClearFailure(borrowed.Error());
        } else if (auto pointer = borrowed.Value().Get(); !pointer) {
            logClearFailure(pointer.Error());
        } else if (pointer.Value()->portDefaults.Size() > 0) {
            if (auto done = context.Registry().ClearElements(context.Access(), version,
                                                             pointer.Value()->portDefaults);
                !done) {
                logClearFailure(done.Error());
            }
        }
    }

    // 이 가져오기가 만든 객체부터 지운다(자리를 미리 잡은 목록이라 할당이 없다).
    ObjectRegistry& registry = context.Registry();
    const ObjectAccessContext& access = context.Access();
    const auto logDiscardFailure = [&context](ErrorCode error) noexcept {
        Log::Error(LogPlumeCook,
                   "Plume script source {Path}: a port default of a failed import could not be "
                   "discarded ({Error})",
                   context.Sources()[0].path, ErrorCodeName(error));
    };
    for (const ObjectHandle handle : created) {
        if (auto discarded = registry.Discard(access, handle); !discarded) {
            logDiscardFailure(discarded.Error());
        }
    }

    // 옛 객체 지우기(임포트 차례 1)가 중간에 실패했으면 테이블에 없는 옛 객체가 holder 아래 남는다.
    // 그것도 지워 holder를 비운다(holder가 없으면 지울 것이 없다).
    auto holder = registry.FindChild(access, version, PlumePortDefaultHolderName);
    if (!holder) {
        if (holder.Error() != ErrorCode::NotFound) {
            logDiscardFailure(holder.Error());
        }

        return;
    }

    Array<ObjectHandle> inners(registry.ObjectAllocator());
    if (auto collected = registry.CollectInners(access, holder.Value(), InnerOrder::Direct, inners);
        !collected) {
        logDiscardFailure(collected.Error());
        return;
    }

    for (const ObjectHandle inner : inners) {
        if (auto discarded = registry.Discard(access, inner); !discarded) {
            logDiscardFailure(discarded.Error());
        }
    }
}

} // namespace rocks

#endif
