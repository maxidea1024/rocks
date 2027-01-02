#include <EditorBackend/Commands/EditCommands.h>

#include "CommandValidation.h"

#include <Core/Algorithms.h>
#include <Core/Guid.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/CodeTextId.h>
#include <Localization/Text.h>
#include <Localization/TextPattern.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ReflectionText/TextVisit.h>

// Text 쓰기 명령이다(Docs/Design/Localization 6.4절 "LZ5c1 구현 규칙" — 인스펙터 Text 편집기의
// 확정, UE STextPropertyEditableTextBox OnTextCommitted·HandleLocalizableCheckStateChanged). 값을
// 대상마다 정한다: 에셋 문구의 id는 같은 패키지 안에서 그 자리만 쓸 때 둔다.
namespace rocks::editor {

namespace {

// 명령이 여는 범위 이름이다(SetProperty의 "Set Property"와 같은 자리).
constexpr StringView SetTextTitle = "Set Text";

// 에셋 문구(Localized)의 id다(다른 형태면 거짓).
bool AssetTextId(const Text& text, TextId& out) noexcept {
    TextPersistentView view;
    if (!text.TryGetPersistentForm(view) || view.form != TextPersistentForm::Localized) {
        return false;
    }

    out = view.id;
    return true;
}

// 같은 패키지 안 에셋 문구 id 하나의 자리 수다(id 유지 판정 — 패키지마다 한 번 훑어 센다).
// 정렬 열쇠는 (package, id)이고 같은 열쇠가 여럿이면 BinarySearch가 고르는 첫 것만 쓴다.
struct TextIdSites {
    ObjectHandle package;
    TextId id;
    // 패키지 안에서 이 id를 쓰는 Text 자리 수다(대상 자리 포함).
    usize sites = 0;
    // 그 가운데 이번 명령이 고쳐 쓰는(Keep이 아닌) 대상 자리 수다.
    usize own = 0;
};

// Asset 요청 대상이 지금 쥔 id다(여러 대상이 같은 id면 대상 순서로 맨 앞 대상만 id를 둘 수
// 있다 — 패키지와 무관하게 id, 대상 번호 순으로 정렬해 고른다).
struct TextIdHolder {
    TextId id;
    uint32 target = 0;
};

bool TextIdHolderLess(const TextIdHolder& left, const TextIdHolder& right) noexcept {
    if (left.id != right.id) {
        return GuidLess(left.id, right.id);
    }

    return left.target < right.target;
}

bool TextIdSitesLess(const TextIdSites& left, const TextIdSites& right) noexcept {
    if (left.package != right.package) {
        return ObjectHandleLess(left.package, right.package);
    }

    return GuidLess(left.id, right.id);
}

// (package, id)의 첫 항목 위치다(없으면 algo::NotFound).
usize FindTextIdSites(Span<TextIdSites> entries, ObjectHandle package, TextId id) noexcept {
    TextIdSites key;
    key.package = package;
    key.id = id;
    return algo::BinarySearch(entries, key, &TextIdSitesLess);
}

// 패키지 하나의 객체 값을 훑으며 entries(그 패키지 항목만, id 순)의 id를 쓰는 Text 자리를 센다
// (Text가 아닌 값은 넘긴다).
class TextIdSiteCounter final : public reflection_text::ValueVisitor {
public:
    explicit TextIdSiteCounter(Span<TextIdSites> entries) noexcept : entries_(entries) {
    }

    Result<void> BeginStruct() noexcept override {
        return Result<void>::Success();
    }

    Result<void> EndStruct() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Field(StringView name, const FieldSchema& field, uint32 flags) noexcept override {
        (void)name;
        (void)field;
        (void)flags;
        return Result<void>::Success();
    }

    Result<void> Value(const FieldValue& value) noexcept override {
        Count(value);
        return Result<void>::Success();
    }

    Result<void> Absent() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Bytes(Span<const uint8> bytes) noexcept override {
        (void)bytes;
        return Result<void>::Success();
    }

    Result<void> BeginArray(usize count) noexcept override {
        (void)count;
        return Result<void>::Success();
    }

    Result<void> EndArray() noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginSet(usize count) noexcept override {
        (void)count;
        return Result<void>::Success();
    }

    Result<void> EndSet() noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginMap(usize count) noexcept override {
        (void)count;
        return Result<void>::Success();
    }

    Result<void> MapKey(const FieldValue& key) noexcept override {
        Count(key);
        return Result<void>::Success();
    }

    Result<void> EndMap() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Instanced(TypeId type, StringView toolName) noexcept override {
        (void)type;
        (void)toolName;
        return Result<void>::Success();
    }

private:
    void Count(const FieldValue& value) noexcept {
        TextId id;
        if (value.kind != ValueKind::Text || !AssetTextId(value.text, id)) {
            return;
        }

        const usize found = FindTextIdSites(entries_, entries_[0].package, id);
        if (found != algo::NotFound) {
            ++entries_[found].sites;
        }
    }

    Span<TextIdSites> entries_;
};

// entries(한 패키지의 항목, 비지 않음)의 자리 수를 센다: 패키지(outermost 객체와 그 안 객체 —
// 같은 에셋)를 한 번 훑는다.
Result<void> CountPackageSites(ObjectRegistry& registry, const ObjectAccessContext& access,
                               Allocator& allocator, Span<TextIdSites> entries) noexcept {
    Array<ObjectHandle> objects(allocator);
    if (auto pushed = objects.TryPushBack(entries[0].package); !pushed) {
        return pushed;
    }

    if (auto collected =
            registry.CollectInners(access, entries[0].package, InnerOrder::DepthFirst, objects);
        !collected) {
        return Result<void>::Failure(collected.Error());
    }

    reflection_text::TextCodecOptions options;
    options.use = reflection_text::TextUse::Report;
    options.names = registry.Names();
    options.skipFieldsWithoutText = true;
    TextIdSiteCounter counter(entries);
    for (const ObjectHandle inner : objects) {
        const auto target = reflection_text::AssignmentTarget::Live(registry, access, inner);
        if (auto visited = reflection_text::VisitValues(target, counter, options); !visited) {
            return Result<void>::Failure(visited.Error());
        }
    }

    return Result<void>::Success();
}

// 요청의 원문 검사다(Asset·Invariant): UTF-8과 한도, Asset이면 서식 문법(5.2절). 빈 원문은 빈
// Text라 검사하지 않는다.
Result<void> CheckTextSource(const TextEditRequest& request) noexcept {
    if (request.source.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto valid = request.source.ValidateUtf8(); !valid) {
        return valid;
    }

    // Asset은 에셋 문구 만들기 한도(TextCreateLimits — Text::Localized가 거부한다), Invariant는 값
    // 한도다.
    const usize limit = request.form == TextEditForm::Asset ? TextCreateLimits{}.maxSourceBytes
                                                            : MaxTextSourceBytes;
    if (request.source.ByteCount() > limit) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (request.form == TextEditForm::Asset && ValidateTextPattern(request.source).Failed()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// 대상 하나의 새 에셋 문구다(id는 부르는 쪽이 정한다).
Result<Text> MakeAssetText(TextId id, StringView source) noexcept {
    if (source.IsEmpty()) {
        return Result<Text>::Success(Text{});
    }

    return Text::Localized(id, CodeTextSourceRevision(source), source);
}

// 대상마다 쓸 값이다(EditObjects 쓰기·다름 판정 콜백이 objectIndex로 고른다).
struct TextWrite {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    PropertyPath path;
    Span<const FieldValue> values;
    Span<const bool> differs;
};

EditWrite WriteTextValue(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    auto& write = *static_cast<TextWrite*>(user);
    return WrittenOf(
        PathWrite(write.registry, write.access, object, write.path, write.values[objectIndex]));
}

bool TextValueDiffers(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)object;
    return static_cast<TextWrite*>(user)->differs[objectIndex];
}

} // namespace

CommandResult EditCommands::SetText(const CommandHeader& header, Span<const ObjectHandle> targets,
                                    PropertyPath path, Span<const TextEditRequest> requests,
                                    StringView title) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, true, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    if (!CheckValueTargets(*document, registry, access, targets, path, ToEditOrigin(header.origin),
                           result)) {
        return result;
    }

    if (path.steps.IsEmpty() || path.steps.Size() > MaxPropertyPathSteps) {
        Reject(result, CommandIssue::UnknownField, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    if (!CheckField(*document, registry, access, allocator_, targets, path,
                    ToEditOrigin(header.origin), result)) {
        return result;
    }

    // 요청은 하나(모든 대상)거나 대상마다 하나다.
    const bool shared = requests.Size() == 1;
    if (!shared && requests.Size() != targets.Size()) {
        Reject(result, CommandIssue::InvalidValue, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    // 요청 검사(대상과 무관한 것)다. Code는 지금 원문을 요청마다 한 번 찾는다.
    Array<Text> codes(allocator_);
    if (auto reserved = codes.TryReserve(requests.Size()); !reserved) {
        Fail(result, reserved.Error());
        return result;
    }

    for (uint32 index = 0; index < requests.Size(); ++index) {
        const TextEditRequest& request = requests[index];
        const uint32 reported = shared ? NoTargetIndex : index;
        Text code;
        switch (request.form) {
        case TextEditForm::Asset:
        case TextEditForm::Invariant:
            if (auto checked = CheckTextSource(request); !checked) {
                Reject(result, CommandIssue::InvalidValue, reported, checked.Error());
                return result;
            }

            break;
        case TextEditForm::Code: {
            auto found = Text::FindCodeText(request.key);
            if (!found) {
                Reject(result, CommandIssue::InvalidValue, reported, found.Error());
                return result;
            }

            code = Move(found.Value());
            break;
        }
        case TextEditForm::Keep:
            break;
        default:
            Reject(result, CommandIssue::InvalidValue, reported, ErrorCode::InvalidArgument);
            return result;
        }

        if (auto pushed = codes.TryPushBack(Move(code)); !pushed) {
            Fail(result, pushed.Error());
            return result;
        }
    }

    // 대상마다 지금 값을 읽는다.
    Array<FieldValue> currents(allocator_);
    if (auto reserved = currents.TryReserve(targets.Size()); !reserved) {
        Fail(result, reserved.Error());
        return result;
    }

    bool anyAsset = false;
    for (uint32 index = 0; index < targets.Size(); ++index) {
        FieldValue current(allocator_);
        if (auto read = PathRead(registry, access, targets[index], path, current); !read) {
            Reject(result, CommandIssue::UnknownField, index, read.Error());
            return result;
        }

        if (current.kind != ValueKind::Text) {
            Reject(result, CommandIssue::TypeMismatch, index, ErrorCode::TypeMismatch);
            return result;
        }

        anyAsset = anyAsset || requests[shared ? 0 : index].form == TextEditForm::Asset;
        // 용량을 위에서 잡았으므로 실패하지 않는다.
        (void)currents.TryPushBack(Move(current));
    }

    // 에셋 문구 id 유지 판정 준비다: Asset 요청 대상이 지금 쥔 id마다 패키지 안 자리 수(sites)와
    // 이번 명령이 고쳐 쓰는 자리 수(own)를 센다. 패키지마다 한 번만 훑는다.
    Array<ObjectHandle> packages(allocator_);
    Array<TextIdSites> idSites(allocator_);
    Array<TextIdHolder> holders(allocator_);
    Array<bool> firstHolders(allocator_);
    if (anyAsset) {
        if (auto reserved = packages.TryReserve(targets.Size()); !reserved) {
            Fail(result, reserved.Error());
            return result;
        }

        if (auto resized = firstHolders.TryResize(targets.Size()); !resized) {
            Fail(result, resized.Error());
            return result;
        }

        for (uint32 index = 0; index < targets.Size(); ++index) {
            auto package = registry.GetOutermost(access, targets[index]);
            if (!package) {
                Fail(result, package.Error());
                return result;
            }

            // 용량을 위에서 잡았으므로 실패하지 않는다.
            (void)packages.TryPushBack(package.Value());
        }

        for (uint32 index = 0; index < targets.Size(); ++index) {
            TextIdSites entry;
            if (requests[shared ? 0 : index].form != TextEditForm::Asset ||
                !AssetTextId(currents[index].text, entry.id)) {
                continue;
            }

            entry.package = packages[index];
            if (auto pushed = idSites.TryPushBack(entry); !pushed) {
                Fail(result, pushed.Error());
                return result;
            }

            if (auto pushed = holders.TryPushBack(TextIdHolder{.id = entry.id, .target = index});
                !pushed) {
                Fail(result, pushed.Error());
                return result;
            }
        }

        algo::Sort(holders.View(), &TextIdHolderLess);
        for (usize at = 0; at < holders.Size(); ++at) {
            firstHolders[holders[at].target] = at == 0 || holders[at - 1].id != holders[at].id;
        }

        algo::Sort(idSites.View(), &TextIdSitesLess);
        for (uint32 index = 0; index < targets.Size(); ++index) {
            TextId id;
            if (requests[shared ? 0 : index].form == TextEditForm::Keep ||
                !AssetTextId(currents[index].text, id)) {
                continue;
            }

            const usize found = FindTextIdSites(idSites.View(), packages[index], id);
            if (found != algo::NotFound) {
                ++idSites[found].own;
            }
        }

        for (usize begin = 0; begin < idSites.Size();) {
            usize end = begin + 1;
            while (end < idSites.Size() && idSites[end].package == idSites[begin].package) {
                ++end;
            }

            if (auto counted = CountPackageSites(registry, access, allocator_,
                                                 idSites.View().Slice(begin, end - begin));
                !counted) {
                Fail(result, counted.Error());
                return result;
            }

            begin = end;
        }
    }

    // 대상마다 새 값을 정한다.
    Array<FieldValue> values(allocator_);
    Array<bool> differs(allocator_);
    if (auto reserved = values.TryReserve(targets.Size()); !reserved) {
        Fail(result, reserved.Error());
        return result;
    }

    if (auto reserved = differs.TryReserve(targets.Size()); !reserved) {
        Fail(result, reserved.Error());
        return result;
    }

    bool anyDiffers = false;
    for (uint32 index = 0; index < targets.Size(); ++index) {
        const FieldValue& current = currents[index];
        const uint32 requestIndex = shared ? 0 : index;
        const TextEditRequest& request = requests[requestIndex];
        FieldValue next(allocator_);
        next.kind = ValueKind::Text;
        if (request.form == TextEditForm::Keep) {
            next.text = current.text.Clone();
        } else if (request.form == TextEditForm::Code) {
            next.text = codes[requestIndex].Clone();
        } else if (request.form == TextEditForm::Invariant) {
            next.text = request.source.IsEmpty() ? Text{} : Text::FromValue(request.source);
        } else {
            // 지금 id를 둘 수 있는지 본다: 그 id를 쥔 Asset 대상 가운데 맨 앞이고, 패키지 안의
            // 자리가 모두 이번 명령이 고쳐 쓰는 대상 자리여야 한다(Keep 대상·다른 자리가 쓰면 새
            // id).
            TextId id;
            bool keep = AssetTextId(current.text, id);
            if (keep) {
                const usize found = FindTextIdSites(idSites.View(), packages[index], id);
                keep = firstHolders[index] && found != algo::NotFound &&
                       idSites[found].sites <= idSites[found].own;
            }

            // 물려받은 id(Prefab 원형 값 — Docs/Design/Localization 6.4절 "LZ5c2b")면 둘 수 없다.
            if (keep) {
                auto inherited = document->InheritedTextId(targets[index], path);
                if (!inherited) {
                    Fail(result, inherited.Error());
                    return result;
                }

                keep = inherited.Value() != id;
            }

            if (!keep) {
                auto issued = TryNewGuid();
                if (!issued) {
                    Fail(result, issued.Error());
                    return result;
                }

                id = issued.Value();
            }

            auto made = MakeAssetText(id, request.source);
            if (!made) {
                Reject(result, CommandIssue::InvalidValue, shared ? NoTargetIndex : index,
                       made.Error());
                return result;
            }

            next.text = Move(made.Value());
        }

        PropertyPathFailure failure;
        if (auto valid = PathCheckWrite(registry, access, targets[index], path, next, &failure);
            !valid) {
            Reject(result, WriteCheckIssue(valid.Error(), failure), index, valid.Error());
            return result;
        }

        const bool changed = !current.text.IsIdentical(next.text);
        anyDiffers = anyDiffers || changed;
        // 용량을 위에서 잡았으므로 실패하지 않는다.
        (void)differs.TryPushBack(changed);
        (void)values.TryPushBack(Move(next));
    }

    for (uint32 index = 0; index < targets.Size(); ++index) {
        if (auto allowed = document->CheckEdit(Span<const ObjectHandle>(&targets[index], 1), path,
                                               values[index]);
            !allowed) {
            Reject(result, CommandIssue::DocumentRule, index, allowed.Error());
            return result;
        }
    }

    if (CheckRevision(header, *document, result)) {
        return result;
    }

    // 모든 대상이 이미 그 값이면 기록하지 않는다(SetProperty를 부르는 Inspector와 같다).
    if (!anyDiffers) {
        result.revision = document->Revision();
        return result;
    }

    auto begun = history.Begin(title.IsEmpty() ? SetTextTitle : title);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    TextWrite write{.registry = registry,
                    .access = access,
                    .path = path,
                    .values = values.View(),
                    .differs = differs.View()};
    const EditItem items[] = {{.path = path, .kind = EditChangeKind::Committed}};
    const EditRequest edit{
        .objects = targets, .items = items, .origin = ToEditOrigin(header.origin)};
    auto edited = EditObjects(registry, access, edit, WriteTextValue, &write, TextValueDiffers);
    if (!edited) {
        Fail(result, edited.Error());
    } else {
        result.outcome = edited.Value();
        if (result.outcome.failed + result.outcome.partial > 0) {
            Fail(result, result.outcome.firstError);
        }
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
