#include "SettingsSession.h"

#include "SettingsEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Meta/TypeSchema.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextJson.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>

namespace rocks::editor {

namespace {

// 행 안내다(31.4 세부 6·14 c1). Layer는 층 이름(ConfigLayerName), Source는 출처 이름이다.
constexpr TextLiteral SettingsNotUserSettingText =
    Loc("SettingsEditor.NotUserSetting", "Not a user setting");
constexpr TextLiteral SettingsOverriddenByText =
    Loc("SettingsEditor.OverriddenBy", "Overridden by {Layer} ({Source})",
        {.note = "Layer is a settings layer name such as Session; Source is a file path or "
                 "a command line source."});

// 설정 세션 대리 Registry의 문맥 ID다(다른 Registry와 겹치지 않는 고정 값 — "SETTPRXY").
constexpr ContextId SettingsProxyContext{0x5345545450525859, 1};

// 맨 위 멤버 값 하나의 compact JSON 글자 예상 크기다(작은 값은 할당 없이 쓴다).
constexpr usize SettingsValueTextBytes = 128;

// 대리·config 값 내보내기 글자 예상 크기다.
constexpr usize SettingsExportTextBytes = 1024;

StringView SettingsToolName(const FieldSchema& field) noexcept {
    const Span<const char> name = EffectiveToolName(field);
    return StringView(name.Data(), name.Size());
}

// schema에서 member의 설정 지정자 비트(SettingsFieldFlags)다(없으면 0).
uint32 SettingsFlagsOf(const SettingsSchema& schema, Guid member) noexcept {
    for (const SettingsFieldSchema& field : schema.fields) {
        if (field.field == member) {
            return field.flags;
        }
    }

    return 0;
}

// container 대상 층에 쓸 멤버인지다(Editor Preferences는 UserConfig 멤버만 — 31.4 세부 6).
bool SettingsWritesMember(const SettingsDocument::Proxy& proxy, Guid member) noexcept {
    return proxy.container != SettingsContainer::EditorPreferences ||
           HasFlag(SettingsFlagsOf(*proxy.schema, member), SettingsFieldFlags::UserConfig);
}

config::ConfigLayer SettingsLayerOf(SettingsContainer container) noexcept {
    return container == SettingsContainer::EditorPreferences ? config::ConfigLayer::User
                                                             : config::ConfigLayer::Project;
}

const FieldSchema* SettingsFindMember(const SettingsDocument::Proxy& proxy, Guid member) noexcept {
    for (const FieldSchema& field : proxy.lease.Schema().fields) {
        if (field.id == member) {
            return &field;
        }
    }

    return nullptr;
}

// value(proxy 형의 값)를 Edit 용도 JSON으로 내보내 document에 읽는다.
Result<void> SettingsExportValue(ObjectRegistry& objects, const SettingsDocument::Proxy& proxy,
                                 NamePool* names, const void* value,
                                 JsonDocument& document) noexcept {
    StringBuilder<SettingsExportTextBytes> text(objects.ObjectAllocator());
    JsonWriter writer(text);
    reflection_text::TextCodecOptions options;
    options.names = names;
    // 내보내기는 경로 읽기만 한다(값을 바꾸지 않는다) — config 값의 const를 떼어도 된다.
    if (auto exported =
            reflection_text::ExportJson(reflection_text::AssignmentTarget::Value(
                                            objects, objects.OwnerAccess(), proxy.lease,
                                            const_cast<void*>(value), objects.ObjectAllocator()),
                                        writer, options);
        !exported) {
        return exported;
    }

    if (auto finished = writer.Finish(); !finished) {
        return finished;
    }

    if (!document.Parse(text.View()).Succeeded()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace

SettingsSession::SettingsSession(Allocator& allocator, config::ConfigContext& config,
                                 TypeRegistry& types, platform::FileSystem& files,
                                 const SettingsSections& overrides) noexcept
    : allocator_(allocator), config_(config), types_(types), overrides_(overrides),
      target_(allocator, config, files), catalog_(allocator), pendingReload_(allocator),
      shadowSource_(allocator), baselines_(allocator) {
}

SettingsSession::~SettingsSession() noexcept {
    Stop();
}

Result<void> SettingsSession::Start() noexcept {
    if (IsStarted()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    NamePool* names = config_.Names();
    if (names == nullptr) {
        Log::Error(LogSettingsEditor,
                   "The settings session needs the config context name pool, but it has none");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto started = [&]() noexcept -> Result<void> {
        if (auto prepared = target_.Prepare(); !prepared) {
            return prepared;
        }

        if (auto built = catalog_.Build(config_, types_, overrides_); !built) {
            return built;
        }

        RegistryOptions options;
        options.names = names;
        auto objects = UniquePtr<ObjectRegistry>::TryMake(allocator_, allocator_, types_,
                                                          SettingsProxyContext, options);
        if (!objects) {
            return Result<void>::Failure(objects.Error());
        }

        objects_ = Move(objects.Value());
        auto document = UniquePtr<SettingsDocument>::TryMake(allocator_, allocator_, *objects_);
        if (!document) {
            return Result<void>::Failure(document.Error());
        }

        document_ = Move(document.Value());
        if (auto begun = document_->Start(); !begun) {
            return begun;
        }

        auto documents = UniquePtr<EditDocuments>::TryMake(allocator_, allocator_);
        if (!documents) {
            return Result<void>::Failure(documents.Error());
        }

        documents_ = Move(documents.Value());
        if (auto registered = documents_->Register(*document_); !registered) {
            return Result<void>::Failure(registered.Error());
        }

        auto commands = UniquePtr<EditCommands>::TryMake(allocator_, allocator_, *documents_);
        if (!commands) {
            return Result<void>::Failure(commands.Error());
        }

        commands_ = Move(commands.Value());
        if (auto added = document_->History().AddListener(*this); !added) {
            return added;
        }

        listening_ = true;
        auto handle = config_.OnSynced().TryAddLambda(
            [this](const config::SyncChanges& changes) noexcept { OnConfigSynced(changes); });
        if (!handle) {
            return Result<void>::Failure(handle.Error());
        }

        synced_ = handle.Value();
        return Result<void>::Success();
    }();
    if (!started) {
        Stop();
    }

    return started;
}

void SettingsSession::Stop() noexcept {
    if (synced_.IsValid()) {
        (void)config_.OnSynced().Remove(synced_);
        synced_ = DelegateHandle{};
    }

    if (listening_) {
        document_->History().RemoveListener(*this);
        listening_ = false;
    }

    // 명령(열린 끌기를 되돌린다) → 문서 등록 해제 → 문서(대리 root를 놓는다) → Registry 순이다.
    commands_ = nullptr;
    if (documents_ != nullptr && document_ != nullptr) {
        documents_->Unregister(*document_);
    }

    documents_ = nullptr;
    document_ = nullptr;
    if (objects_ != nullptr) {
        if (auto shut = objects_->Shutdown(objects_->OwnerAccess()); !shut) {
            Log::Error(LogSettingsEditor, "The settings proxy registry did not shut down ({Error})",
                       ErrorCodeName(shut.Error()));
        }

        objects_ = nullptr;
    }

    pendingReload_.Clear();
    baselines_.Clear();
    clearHistory_ = false;
}

Result<ObjectHandle> SettingsSession::Open(TypeId type) noexcept {
    if (!IsStarted()) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    const SettingsCatalogSection* section = catalog_.Find(type);
    const void* value = config_.FindSettings(type);
    if (section == nullptr || !section->available || value == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    auto opened = document_->Open(*section, value, target_.CanWrite(section->container));
    if (!opened) {
        Log::Warning(LogSettingsEditor, "Settings {Branch}.{Section} could not be shown ({Error})",
                     section->branch, section->section, ErrorCodeName(opened.Error()));
    }

    return opened;
}

Result<void> SettingsSession::ExportConfigValue(TypeId type, JsonDocument& out) noexcept {
    if (!IsStarted()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const SettingsDocument::Proxy* proxy = document_->FindType(type);
    const void* value = config_.FindSettings(type);
    if (proxy == nullptr || value == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return SettingsExportValue(*objects_, *proxy, config_.Names(), value, out);
}

void SettingsSession::OnTransactionEvent(const TransactionEvent& event) noexcept {
    switch (event.kind) {
    case TransactionEventKind::Finalized:
    case TransactionEventKind::UndoApplied:
    case TransactionEventKind::RedoApplied:
        break;
    case TransactionEventKind::Canceled:
        if (!event.contentChanged) {
            return;
        }

        break;
    default:
        return;
    }

    // 바깥 변경을 다시 읽기 전이면 편집 값을 쓰지 않는다(바깥 값이 이긴다 — 31.4 세부 10). 버린
    // 편집은 대기한 절이 아닌 다른 절에 있을 수 있으므로 쓸 수 있는 대리 객체를 모두 다시 읽는다
    // (남겨 두면 다음 편집 때 버린 값이 함께 쓰인다).
    if (!pendingReload_.IsEmpty()) {
        Log::Warning(
            LogSettingsEditor,
            "Settings edits were discarded because the settings changed outside the editor");
        for (const SettingsDocument::Proxy& proxy : document_->Proxies()) {
            if (proxy.writable) {
                QueueReload(proxy.type);
            }
        }

        return;
    }

    WriteChanged();
}

void SettingsSession::WriteChanged() noexcept {
    for (const SettingsDocument::Proxy& proxy : document_->Proxies()) {
        if (proxy.writable) {
            WriteProxy(proxy);
        }
    }
}

void SettingsSession::WriteProxy(const SettingsDocument::Proxy& proxy) noexcept {
    const void* configValue = config_.FindSettings(proxy.type);
    Borrow<SettingsSectionObject> borrow;
    auto proxyValue = document_->ValueOf(proxy, borrow);
    // 견주지 못하면 편집을 버린다(대리 값을 되돌리고 Fail 알림 — 조용히 어긋나게 두지 않는다).
    const auto compareFailed = [&](ErrorCode error) noexcept {
        Log::Error(LogSettingsEditor, "Settings {Branch}.{Section} could not be compared ({Error})",
                   proxy.branch, proxy.section, ErrorCodeName(error));
        AbandonWrite(proxy, error);
    };
    if (configValue == nullptr || !proxyValue) {
        compareFailed(proxyValue ? ErrorCode::NotFound : proxyValue.Error());
        return;
    }

    JsonDocument before(allocator_);
    JsonDocument after(allocator_);
    // 쓰기 전 config 값이다(자기 쓰기 Sync에 함께 든 바깥 변경을 가린다 — CheckOutsideChanges).
    JsonDocument configBefore(allocator_);
    if (auto exported =
            SettingsExportValue(*objects_, proxy, config_.Names(), configValue, configBefore);
        !exported) {
        compareFailed(exported.Error());
        return;
    }

    // 기준은 마지막으로 반영한 대리 값, 없으면(처음·다시 읽은 뒤) config 값이다.
    const String* baseline = FindBaseline(proxy.type);
    if (baseline != nullptr && !before.Parse(baseline->View()).Succeeded()) {
        compareFailed(ErrorCode::CorruptData);
        return;
    }

    if (auto exported = baseline != nullptr ? Result<void>::Success()
                                            : SettingsExportValue(*objects_, proxy, config_.Names(),
                                                                  configValue, before);
        !exported) {
        compareFailed(exported.Error());
        return;
    }

    if (auto exported =
            SettingsExportValue(*objects_, proxy, config_.Names(), proxyValue.Value(), after);
        !exported) {
        compareFailed(exported.Error());
        return;
    }

    borrow = Borrow<SettingsSectionObject>{};

    // 대상 층 아래 값이다. 확정 값이 이 값과 같아진 필드는 쓰지 않고 대상 층에서 지운다(31장
    // STD132 개정 23 — 되돌리기 화살표가 값 비교와 맞는다, UE도 아래 설정과 같은 키는 남기지
    // 않는다).
    String lowerText(allocator_);
    JsonDocument lower(allocator_);
    if (auto exported = config_.ExportBelowLayer(SettingsLayerOf(proxy.container), proxy.branch,
                                                 proxy.section, lowerText);
        !exported || !lower.Parse(lowerText.View()).Succeeded()) {
        compareFailed(exported ? ErrorCode::CorruptData : exported.Error());
        return;
    }

    // 다른 맨 위 멤버의 값 글자를 values 한 곳에 모으고 범위를 적어 둔다(글자 view가 흔들리지
    // 않게 다 모은 뒤 SettingsFieldText를 만든다).
    struct Changed {
        StringView field;
        usize begin;
        usize end;
    };

    StringBuilder<SettingsExportTextBytes> values(allocator_);
    Array<Changed> changed(allocator_);
    Array<StringView> restored(allocator_);
    for (const FieldSchema& field : proxy.lease.Schema().fields) {
        if (!SettingsWritesMember(proxy, field.id)) {
            continue;
        }

        const StringView tool = SettingsToolName(field);
        const JsonValue now = after.Root().Find(tool);
        const JsonValue old = before.Root().Find(tool);
        if (!now.IsValid() || (old.IsValid() && JsonEquals(old, now))) {
            continue;
        }

        const JsonValue base = lower.Root().Find(tool);
        if (base.IsValid() && JsonEquals(base, now)) {
            if (!restored.TryPushBack(tool)) {
                Log::Error(LogSettingsEditor,
                           "Settings {Branch}.{Section} could not be written ({Error})",
                           proxy.branch, proxy.section, ErrorCodeName(ErrorCode::OutOfMemory));
                AbandonWrite(proxy, ErrorCode::OutOfMemory);
                return;
            }

            continue;
        }

        StringBuilder<SettingsValueTextBytes> text(allocator_);
        JsonWriter writer(text,
                          JsonWriterOptions{.mode = JsonNumberMode::Preserve, .compact = true});
        const usize begin = values.ByteCount();
        if (auto written = writer.Value(now);
            !written || !values.TryAppend(text.View()) ||
            !changed.TryPushBack({tool, begin, values.ByteCount()})) {
            Log::Error(LogSettingsEditor,
                       "Settings {Branch}.{Section} could not be written ({Error})", proxy.branch,
                       proxy.section, ErrorCodeName(ErrorCode::OutOfMemory));
            AbandonWrite(proxy, ErrorCode::OutOfMemory);
            return;
        }
    }

    // 이 편집이 고치는 멤버 모두다. 쓰기와 지우기가 함께면 두 검사 모두 둘을 자기 변경으로 본다.
    Array<StringView> own(allocator_);
    if (!own.TryReserve(changed.Size() + restored.Size())) {
        Log::Error(LogSettingsEditor, "Settings {Branch}.{Section} could not be written ({Error})",
                   proxy.branch, proxy.section, ErrorCodeName(ErrorCode::OutOfMemory));
        AbandonWrite(proxy, ErrorCode::OutOfMemory);
        return;
    }

    for (const Changed& item : changed) {
        (void)own.TryPushBack(item.field);
    }

    for (const StringView name : restored) {
        (void)own.TryPushBack(name);
    }

    // 바뀐 필드를 쓰고, 아래 층 값으로 돌아온 필드를 지운다(둘 다면 쓰기 다음 지우기 — 알림도 둘).
    if (!changed.IsEmpty()) {
        Array<SettingsFieldText> fields(allocator_);
        Array<StringView> names(allocator_);
        if (!fields.TryReserve(changed.Size()) || !names.TryReserve(changed.Size())) {
            Log::Error(LogSettingsEditor,
                       "Settings {Branch}.{Section} could not be written ({Error})", proxy.branch,
                       proxy.section, ErrorCodeName(ErrorCode::OutOfMemory));
            AbandonWrite(proxy, ErrorCode::OutOfMemory);
            return;
        }

        for (const Changed& item : changed) {
            (void)fields.TryPushBack(SettingsFieldText{
                .field = item.field,
                .value = values.View().SliceBytes(item.begin, item.end - item.begin)});
            (void)names.TryPushBack(item.field);
        }

        const uint32 restartsBefore = CountPendingRestarts();
        writing_ = true;
        writingType_ = proxy.type;
        auto written = target_.Write(proxy.container, proxy.branch, proxy.section, fields.View());
        writing_ = false;
        writingType_ = TypeId{};
        if (!written) {
            // 층 입력 거부·파일 쓰기 실패: config 값은 그대로다 — 대리 값을 되돌린다
            // (SettingsTarget이 원인을 기록했다).
            QueueReload(proxy.type);
            FinishWrite(proxy, written.Error(), {}, names.View(), restartsBefore, false);
            return;
        }

        SetBaseline(proxy.type, after);
        CheckOutsideChanges(proxy, configBefore, own.View());
        FinishWrite(proxy, ErrorCode::None, written.Value(), names.View(), restartsBefore, false);
    }

    if (restored.IsEmpty()) {
        return;
    }

    const uint32 restartsBefore = CountPendingRestarts();
    writing_ = true;
    writingType_ = proxy.type;
    auto cleared = target_.Clear(proxy.container, proxy.branch, proxy.section, restored.View());
    writing_ = false;
    writingType_ = TypeId{};
    if (!cleared) {
        QueueReload(proxy.type);
        FinishWrite(proxy, cleared.Error(), {}, restored.View(), restartsBefore, true);
        return;
    }

    SetBaseline(proxy.type, after);
    CheckOutsideChanges(proxy, configBefore, own.View());
    FinishWrite(proxy, ErrorCode::None, {}, restored.View(), restartsBefore, true);
}

void SettingsSession::AbandonWrite(const SettingsDocument::Proxy& proxy, ErrorCode error) noexcept {
    QueueReload(proxy.type);
    const uint32 restarts = CountPendingRestarts();
    FinishWrite(proxy, error, {}, {}, restarts, false);
}

void SettingsSession::CheckOutsideChanges(const SettingsDocument::Proxy& proxy,
                                          const JsonDocument& configBefore,
                                          Span<const StringView> written) noexcept {
    const void* configValue = config_.FindSettings(proxy.type);
    JsonDocument configAfter(allocator_);
    if (configValue == nullptr) {
        QueueReload(proxy.type);
        return;
    }

    if (auto exported =
            SettingsExportValue(*objects_, proxy, config_.Names(), configValue, configAfter);
        !exported) {
        // 견주지 못하면 다시 읽는다(바깥 변경을 놓치지 않게 — 편집 기록은 비워진다).
        Log::Warning(LogSettingsEditor,
                     "Settings {Branch}.{Section} could not be checked for outside changes "
                     "({Error}); the section is reloaded",
                     proxy.branch, proxy.section, ErrorCodeName(exported.Error()));
        QueueReload(proxy.type);
        return;
    }

    for (const FieldSchema& field : proxy.lease.Schema().fields) {
        const StringView tool = SettingsToolName(field);
        bool wrote = false;
        for (const StringView name : written) {
            wrote = wrote || name == tool;
        }

        if (wrote) {
            continue;
        }

        const JsonValue old = configBefore.Root().Find(tool);
        const JsonValue now = configAfter.Root().Find(tool);
        if (old.IsValid() != now.IsValid() || (old.IsValid() && !JsonEquals(old, now))) {
            Log::Info(LogSettingsEditor,
                      "Settings {Branch}.{Section} also changed outside the editor; the section is "
                      "reloaded",
                      proxy.branch, proxy.section);
            QueueReload(proxy.type);
            return;
        }
    }
}

const String* SettingsSession::FindBaseline(TypeId type) const noexcept {
    for (const Baseline& baseline : baselines_) {
        if (baseline.type == type) {
            return &baseline.json;
        }
    }

    return nullptr;
}

void SettingsSession::SetBaseline(TypeId type, const JsonDocument& value) noexcept {
    StringBuilder<SettingsExportTextBytes> text(allocator_);
    JsonWriter writer(text, JsonWriterOptions{.mode = JsonNumberMode::Preserve, .compact = true});
    Result<void> made = writer.Value(value.Root());
    if (made) {
        made = writer.Finish();
    }

    String* slot = nullptr;
    for (Baseline& baseline : baselines_) {
        if (baseline.type == type) {
            slot = &baseline.json;
            break;
        }
    }

    if (made && slot == nullptr) {
        made = baselines_.TryPushBack(Baseline{.type = type, .json = String(allocator_)});
        slot = made ? &baselines_[baselines_.Size() - 1].json : nullptr;
    }

    if (made) {
        made = slot->TryAssign(text.View());
    }

    // 기준을 남기지 못하면 다음 쓰기가 config 값과 견준다(같은 필드를 한 번 더 쓸 수 있다).
    if (!made) {
        Log::Warning(LogSettingsEditor, "The written settings value could not be kept ({Error})",
                     ErrorCodeName(made.Error()));
        DropBaseline(type);
    }
}

void SettingsSession::DropBaseline(TypeId type) noexcept {
    for (usize index = 0; index < baselines_.Size(); ++index) {
        if (baselines_[index].type == type) {
            (void)baselines_.TryRemoveAtSwap(index);
            return;
        }
    }
}

uint32 SettingsSession::CountPendingRestarts() noexcept {
    Array<config::ConfigPendingRestart> restarts(allocator_);
    if (auto listed = config_.GetPendingRestarts(restarts); !listed) {
        Log::Warning(LogSettingsEditor, "The pending restarts could not be read ({Error})",
                     ErrorCodeName(listed.Error()));
        return 0;
    }

    return static_cast<uint32>(restarts.Size());
}

void SettingsSession::FinishWrite(const SettingsDocument::Proxy& proxy, ErrorCode error,
                                  const SettingsWriteResult& result, Span<const StringView> fields,
                                  uint32 restartsBefore, bool cleared) noexcept {
    const uint32 restarts = error == ErrorCode::None ? CountPendingRestarts() : restartsBefore;
    last_ = {.error = error,
             .shadowed = error == ErrorCode::None ? result.shadowed : 0,
             .saveError = error == ErrorCode::None ? result.saveError : ErrorCode::None,
             .writes = last_.writes + 1,
             .type = proxy.type,
             .container = proxy.container,
             .branch = proxy.branch,
             .section = proxy.section,
             .pendingRestarts = restarts,
             .restartAdded = restarts > restartsBefore,
             .cleared = cleared};
    shadowSource_.Clear();
    // 가린 필드는 출처 스택 맨 위가 대상 층보다 강한 첫 필드다(세부 6과 같은 판정).
    if (last_.shadowed != 0) {
        const config::ConfigLayer layer = SettingsLayerOf(proxy.container);
        Array<config::ConfigSourceRef> sources(allocator_);
        for (const StringView field : fields) {
            sources.Clear();
            if (!config_.GetSources(proxy.branch, proxy.section, field, sources) ||
                sources.IsEmpty()) {
                continue;
            }

            const config::ConfigSourceRef& top = sources[sources.Size() - 1];
            if (top.layer <= layer) {
                continue;
            }

            if (!shadowSource_.TryAssign(top.sourceName)) {
                Log::Warning(LogSettingsEditor,
                             "The overriding source of {Field} could not be kept ({Error})", field,
                             ErrorCodeName(ErrorCode::OutOfMemory));
            }

            last_.shadowField = field;
            last_.shadowLayer = top.layer;
            last_.shadowSource = shadowSource_.View();
            break;
        }
    }

    if (onWritten_.IsBound()) {
        onWritten_.Execute(last_);
    }
}

void SettingsSession::OnConfigSynced(const config::SyncChanges& changes) noexcept {
    if (!IsStarted()) {
        return;
    }

    for (const TypeId type : changes.settings) {
        if (writing_ && type == writingType_) {
            continue;
        }

        if (document_->FindType(type) != nullptr) {
            QueueReload(type);
        }
    }

    if (!writing_) {
        Flush();
    }
}

void SettingsSession::QueueReload(TypeId type) noexcept {
    clearHistory_ = true;
    for (const TypeId queued : pendingReload_) {
        if (queued == type) {
            return;
        }
    }

    if (!pendingReload_.TryPushBack(type)) {
        Log::Error(LogSettingsEditor, "A settings reload could not be queued ({Error})",
                   ErrorCodeName(ErrorCode::OutOfMemory));
    }
}

void SettingsSession::Flush() noexcept {
    if (!IsStarted() || !HasPending()) {
        return;
    }

    TransactionHistory& history = document_->History();
    if (!history.CheckIdle() || document_->OpenDrags() != 0) {
        return;
    }

    for (const TypeId type : pendingReload_) {
        // 다시 읽으면 대리 값이 config 값이 되므로 쓰기 기준도 config로 돌아간다.
        DropBaseline(type);
        const SettingsDocument::Proxy* proxy = document_->FindType(type);
        const void* value = config_.FindSettings(type);
        if (proxy == nullptr || value == nullptr) {
            continue;
        }

        if (auto reloaded = document_->Reload(*proxy, value); !reloaded) {
            Log::Error(LogSettingsEditor,
                       "Settings {Branch}.{Section} could not be reloaded ({Error})", proxy->branch,
                       proxy->section, ErrorCodeName(reloaded.Error()));
        }
    }

    pendingReload_.Clear();
    clearHistory_ = false;
    if (auto reset = history.Reset(); !reset) {
        Log::Error(LogSettingsEditor, "The settings edit history could not be cleared ({Error})",
                   ErrorCodeName(reset.Error()));
    }

    history.NoteUnrecorded();
}

Result<void> SettingsSession::ClearMember(const SettingsDocument::Proxy& proxy,
                                          Guid member) noexcept {
    if (!proxy.writable || !SettingsWritesMember(proxy, member)) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    const FieldSchema* field = SettingsFindMember(proxy, member);
    if (field == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const StringView tool = SettingsToolName(*field);
    const uint32 restartsBefore = CountPendingRestarts();
    writing_ = true;
    writingType_ = proxy.type;
    auto cleared = target_.Clear(proxy.container, proxy.branch, proxy.section,
                                 Span<const StringView>(&tool, 1));
    writing_ = false;
    writingType_ = TypeId{};
    QueueReload(proxy.type);
    FinishWrite(proxy, cleared ? ErrorCode::None : cleared.Error(), {},
                Span<const StringView>(&tool, 1), restartsBefore, true);
    return cleared;
}

Result<void> SettingsSession::ResetSection(TypeId type) noexcept {
    const SettingsDocument::Proxy* proxy = IsStarted() ? document_->FindType(type) : nullptr;
    if (proxy == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!proxy->writable) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    Array<StringView> tools(allocator_);
    for (const FieldSchema& field : proxy->lease.Schema().fields) {
        if (SettingsWritesMember(*proxy, field.id) && !tools.TryPushBack(SettingsToolName(field))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const uint32 restartsBefore = CountPendingRestarts();
    writing_ = true;
    writingType_ = proxy->type;
    auto cleared = target_.Clear(proxy->container, proxy->branch, proxy->section, tools.View());
    writing_ = false;
    writingType_ = TypeId{};
    QueueReload(proxy->type);
    FinishWrite(*proxy, cleared ? ErrorCode::None : cleared.Error(), {}, tools.View(),
                restartsBefore, true);
    Flush();
    return cleared;
}

bool SettingsSession::Differs(ObjectHandle target, const PropertyPath& path) noexcept {
    const SettingsDocument::Proxy* proxy = IsStarted() ? document_->Find(target) : nullptr;
    if (proxy == nullptr || path.steps.Size() < 2) {
        return false;
    }

    const FieldSchema* field = SettingsFindMember(*proxy, path.steps[1].fieldId);
    if (field == nullptr) {
        return false;
    }

    Array<config::ConfigSourceRef> sources(allocator_);
    if (auto found =
            config_.GetSources(proxy->branch, proxy->section, SettingsToolName(*field), sources);
        !found) {
        return false;
    }

    const config::ConfigLayer layer = SettingsLayerOf(proxy->container);
    for (const config::ConfigSourceRef& source : sources) {
        if (source.layer == layer) {
            return true;
        }
    }

    return false;
}

Result<void> SettingsSession::Reset(Span<const ObjectHandle> targets,
                                    const PropertyPath& path) noexcept {
    if (!IsStarted() || path.steps.Size() < 2) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> result = Result<void>::Success();
    for (const ObjectHandle target : targets) {
        const SettingsDocument::Proxy* proxy = document_->Find(target);
        if (proxy == nullptr) {
            result = Result<void>::Failure(ErrorCode::InvalidArgument);
            continue;
        }

        if (auto cleared = ClearMember(*proxy, path.steps[1].fieldId); !cleared && result) {
            result = Move(cleared);
        }
    }

    Flush();
    return result;
}

InspectorEditState SettingsSession::EditState(ObjectHandle target,
                                              const PropertyPath& path) noexcept {
    const SettingsDocument::Proxy* proxy = IsStarted() ? document_->Find(target) : nullptr;
    if (proxy == nullptr || path.steps.Size() < 2) {
        return {};
    }

    const FieldSchema* field = SettingsFindMember(*proxy, path.steps[1].fieldId);
    if (field == nullptr) {
        return {};
    }

    if (!SettingsWritesMember(*proxy, field->id)) {
        return {.readOnly = true, .note = Text(SettingsNotUserSettingText)};
    }

    // 출처 스택 맨 위가 대상 층보다 강하면 쓴 값이 가려진다(세부 6 — 쓸 수는 있다).
    Array<config::ConfigSourceRef> sources(allocator_);
    if (auto found =
            config_.GetSources(proxy->branch, proxy->section, SettingsToolName(*field), sources);
        !found) {
        Log::Warning(LogSettingsEditor,
                     "The sources of {Section}.{Field} could not be read ({Error})", proxy->section,
                     SettingsToolName(*field), ErrorCodeName(found.Error()));
        return {};
    }

    if (sources.IsEmpty()) {
        return {};
    }

    const config::ConfigSourceRef& top = sources[sources.Size() - 1];
    if (top.layer <= SettingsLayerOf(proxy->container)) {
        return {};
    }

    return {.note = Text::Format(SettingsOverriddenByText,
                                 {{"Layer", Text::FromValue(config::ConfigLayerName(top.layer))},
                                  {"Source", Text::FromValue(top.sourceName)}})};
}

} // namespace rocks::editor
