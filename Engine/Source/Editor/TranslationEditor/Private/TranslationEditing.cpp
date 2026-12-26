#include "TranslationEditing.h"

#include "TranslationEditorLog.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextContext.h>
#include <Localization/TextSort.h>
#include <Platform/Fatal.h>
#include <ToolElements/Filtering/TextFilterCompare.h>

namespace rocks::editor {

namespace {

// 찾기 식의 비교 키다(대소문자를 가리지 않는다).
constexpr StringView TranslationFilterKey = "Key";
constexpr StringView TranslationFilterSource = "Source";
constexpr StringView TranslationFilterTranslation = "Translation";
constexpr StringView TranslationFilterNote = "Note";
constexpr StringView TranslationFilterArea = "Area";
constexpr StringView TranslationFilterState = "State";

// 화면에서 고른 문구의 키만 보이는 찾기 식의 조각이다(`Key=+A OR Key=+B`).
constexpr StringView TranslationRevealSeparator = " OR ";
constexpr StringView TranslationRevealExact = "=+";
constexpr usize TranslationRevealSearchBytes = 512;

constexpr usize TranslationPercentWhole = 100;

// 원문 언어 파일의 경로에 있는 부분이다(`<루트>/en/…`).
constexpr StringView TranslationSourceFolder = "/en/";

TranslationTab TranslationTabOf(TextSourceState state) noexcept {
    switch (state) {
    case TextSourceState::New:
        return TranslationTab::Untranslated;
    case TextSourceState::NeedsReview:
    case TextSourceState::Stale:
    case TextSourceState::Unaccepted:
    case TextSourceState::Rejected:
        return TranslationTab::NeedsReview;
    case TextSourceState::Translated:
    case TextSourceState::Reviewed:
        return TranslationTab::Completed;
    }

    platform::Fatal("TranslationEditing got a state outside TextSourceState");
}

// 상태 열의 순서다: 할 일이 먼저다.
uint64 TranslationStateRank(TextSourceState state) noexcept {
    constexpr TextSourceState Order[] = {TextSourceState::Rejected,   TextSourceState::Stale,
                                         TextSourceState::Unaccepted, TextSourceState::NeedsReview,
                                         TextSourceState::New,        TextSourceState::Translated,
                                         TextSourceState::Reviewed};
    static_assert(sizeof(Order) / sizeof(Order[0]) == TextSourceStateCount);
    uint64 rank = 0;
    while (Order[rank] != state) {
        ++rank;
    }

    return rank;
}

bool IsTranslationStored(const Result<TranslationWriteResult>& written) noexcept {
    return written && (written.Value() == TranslationWriteResult::Written ||
                       written.Value() == TranslationWriteResult::Unchanged);
}

} // namespace

class TranslationEditing::RowTarget final : public ui::TextFilterTarget {
public:
    RowTarget(const TranslationEditing& editing, usize row) noexcept
        : editing_(editing), row_(row), source_(editing.workspace_.Inspection().sources[row]) {
    }

    bool TestText(StringView value, ui::TextFilterTextMode mode) const noexcept override {
        return ui::TextFilterCompareText(source_.key, value, mode) ||
               ui::TextFilterCompareText(source_.source, value, mode) ||
               ui::TextFilterCompareText(editing_.EditedText(row_), value, mode) ||
               ui::TextFilterCompareText(source_.note, value, mode);
    }

    bool TestKey(StringView key, StringView value, ui::TextFilterComparison comparison,
                 ui::TextFilterTextMode mode) const noexcept override {
        const TranslationWorkspace& workspace = editing_.workspace_;
        const TranslationRow& row = workspace.Rows()[row_];
        const struct {
            StringView name;
            StringView field;
        } fields[] = {
            {TranslationFilterKey, source_.key},
            {TranslationFilterSource, source_.source},
            {TranslationFilterTranslation, editing_.EditedText(row_)},
            {TranslationFilterNote, source_.note},
            {TranslationFilterArea, workspace.Areas()[row.area].View()},
            {TranslationFilterState, TextSourceStateName(row.state)},
        };
        for (const auto& field : fields) {
            if (ui::TextFilterCompareText(field.name, key, ui::TextFilterTextMode::Exact)) {
                return ui::TextFilterCompareValue(field.field, value, comparison, mode);
            }
        }

        return false;
    }

private:
    const TranslationEditing& editing_;
    usize row_;
    const TextSourceInspection& source_;
};

TranslationEditing::TranslationEditing(Allocator& allocator, platform::FileSystem& files) noexcept
    : allocator_(allocator), workspace_(files), drafts_(allocator), area_(allocator),
      search_(allocator), filter_(allocator), shown_(allocator), selected_(allocator),
      place_(allocator) {
}

Result<void> TranslationEditing::Start(StringView engineDirectory, StringView projectDirectory,
                                       StringView preferredCulture) noexcept {
    if (auto set = workspace_.SetDirectories(engineDirectory, projectDirectory); !set) {
        return set;
    }

    if (auto found = workspace_.RefreshCultures(); !found) {
        return found;
    }

    const Span<const CultureTag> cultures = workspace_.Cultures();
    if (cultures.IsEmpty()) {
        // 앞에서 읽은 행은 없는 언어의 것이다. 초안은 폴더가 돌아올 때를 위해 남긴다.
        workspace_.Close();
        pinned_ = false;
        return AfterRead();
    }

    const usize preferred = FindShownCulture(preferredCulture);
    CultureTag chosen = cultures[preferred == IndexNone ? 0 : preferred];
    for (const CultureTag& culture : cultures) {
        if (culture == workspace_.Culture()) {
            chosen = culture;
        }
    }

    return OpenCulture(chosen);
}

usize TranslationEditing::FindShownCulture(StringView culture) const noexcept {
    const auto tag = CultureTag::Parse(culture);
    if (!tag) {
        return IndexNone;
    }

    // 언어 표에 없는 태그면 맞는 폴더가 없는 것과 같다.
    const auto order = SelectCultureFolders(tag.Value(), workspace_.Cultures());
    return order && order.Value().count != 0 ? order.Value().folders[0] : IndexNone;
}

Result<void> TranslationEditing::OpenCulture(const CultureTag& culture) noexcept {
    // Cultures()의 원소를 받았을 수 있다. 열면 그 목록이 바뀐다.
    const CultureTag opened = culture;
    const bool changed = !(opened == workspace_.Culture());
    RememberPlace();
    if (auto read = workspace_.Open(opened); !read) {
        return read;
    }

    pinned_ = !changed;
    return AfterRead();
}

Result<void> TranslationEditing::Reload() noexcept {
    RememberPlace();
    if (auto read = workspace_.Reload(); !read) {
        return read;
    }

    pinned_ = true;
    return AfterRead();
}

usize TranslationEditing::TabCount(TranslationTab tab) const noexcept {
    if (tab == TranslationTab::All) {
        return workspace_.Rows().Size();
    }

    usize count = 0;
    for (usize index = 0; index < TextSourceStateCount; ++index) {
        const auto state = static_cast<TextSourceState>(index);
        count += TranslationTabOf(state) == tab ? workspace_.Count(state) : 0;
    }

    return count;
}

uint32 TranslationEditing::CompletedPercent() const noexcept {
    const usize all = workspace_.Rows().Size();
    return static_cast<uint32>(all == 0 ? TranslationPercentWhole
                                        : TabCount(TranslationTab::Completed) *
                                              TranslationPercentWhole / all);
}

Result<void> TranslationEditing::SetTab(TranslationTab tab) noexcept {
    tab_ = tab;
    return Refilter();
}

Result<void> TranslationEditing::SetArea(StringView area) noexcept {
    String chosen(allocator_);
    for (const String& name : workspace_.Areas()) {
        if (name.View() == area) {
            if (auto assigned = chosen.TryAssign(area); !assigned) {
                return assigned;
            }

            break;
        }
    }

    area_ = Move(chosen);
    return Refilter();
}

Result<void> TranslationEditing::SetSearch(StringView text) noexcept {
    String search(allocator_);
    if (auto assigned = search.TryAssign(text); !assigned) {
        return assigned;
    }

    if (auto parsed = filter_.Parse(text); !parsed) {
        // 앞 식은 이미 해석한 적이 있다. 다시 해석하지 못하면 메모리가 없는 것이다.
        if (auto restored = filter_.Parse(search_.View()); !restored) {
            return restored;
        }

        return parsed;
    }

    search_ = Move(search);
    return Refilter();
}

Result<void> TranslationEditing::SetSortOrder(TranslationSortOrder order) noexcept {
    order_ = order;
    return RefreshOrder();
}

Result<void> TranslationEditing::RefreshOrder() noexcept {
    // 고른 행은 초안이 찾기 식에 맞지 않게 됐어도 남고, 자리는 새 순서를 따른다.
    pinned_ = pinned_ || SelectedRow() != IndexNone;
    place_.known = false;
    return UpdateShown();
}

Result<void> TranslationEditing::Select(usize row) noexcept {
    const usize previous = SelectedRow();
    if (row == previous) {
        return Result<void>::Success();
    }

    if (row == IndexNone) {
        selected_.Clear();
    } else {
        RequireRow(row);
        if (auto assigned = selected_.TryAssign(KeyOf(row)); !assigned) {
            return assigned;
        }
    }

    // 저장한 뒤 제자리에 남겨 둔 행은 고름이 떠나면 목록에서 빼거나 정렬한 자리로 보낸다.
    const bool kept =
        pinned_ && previous != IndexNone &&
        (!Matches(previous) || (place_.known && order_.column != TranslationColumn::Key));
    pinned_ = false;
    return kept ? UpdateShown() : Result<void>::Success();
}

Result<void> TranslationEditing::FindRows(Span<const StringView> keys,
                                          Array<usize>& rows) const noexcept {
    rows.Clear();
    for (const StringView key : keys) {
        const usize row = workspace_.Find(key);
        bool known = row == IndexNone;
        for (const usize found : rows) {
            known = known || found == row;
        }

        if (!known) {
            if (auto pushed = rows.TryPushBack(row); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<usize> TranslationEditing::Reveal(Span<const StringView> keys, StringView culture) noexcept {
    if (workspace_.Cultures().IsEmpty()) {
        return Result<usize>::Success(0);
    }

    const usize shownCulture = FindShownCulture(culture);
    if (shownCulture != IndexNone &&
        !(workspace_.Cultures()[shownCulture] == workspace_.Culture())) {
        // 여는 동안 목록이 바뀌므로 태그를 복사한다.
        const CultureTag wanted = workspace_.Cultures()[shownCulture];
        if (auto opened = OpenCulture(wanted); !opened) {
            return Result<usize>::Failure(opened.Error());
        }
    }

    Array<usize> rows(allocator_);
    Result<void> done = FindRows(keys, rows);
    if (done && rows.IsEmpty()) {
        // 읽은 뒤 text-sync가 문구를 더했을 수 있다.
        done = Reload();
        if (done) {
            done = FindRows(keys, rows);
        }
    }

    if (!done) {
        return Result<usize>::Failure(done.Error());
    }

    if (rows.IsEmpty()) {
        return Result<usize>::Success(0);
    }

    StringBuilder<TranslationRevealSearchBytes> search(allocator_);
    if (rows.Size() > 1) {
        for (const usize row : rows) {
            search.Append(search.View().IsEmpty() ? StringView() : TranslationRevealSeparator)
                .Append(TranslationFilterKey)
                .Append(TranslationRevealExact)
                .Append(KeyOf(row));
        }

        if (!search.Status()) {
            return Result<usize>::Failure(search.Status().Error());
        }
    }

    bool listed = false;
    for (const usize row : shown_) {
        listed = listed || row == rows[0];
    }

    if (rows.Size() > 1 || !listed) {
        tab_ = TranslationTab::All;
        area_.Clear();
        done = SetSearch(search.View());
    }

    if (done) {
        done = Select(rows[0]);
    }

    return done ? Result<usize>::Success(rows.Size()) : Result<usize>::Failure(done.Error());
}

usize TranslationEditing::SelectedRow() const noexcept {
    return selected_.IsEmpty() ? IndexNone : workspace_.Find(selected_.View());
}

usize TranslationEditing::NextShown() const noexcept {
    const usize selected = SelectedRow();
    for (usize index = 0; index + 1 < shown_.Size(); ++index) {
        if (shown_[index] == selected) {
            return shown_[index + 1];
        }
    }

    return IndexNone;
}

void TranslationEditing::RequireRow(usize row) const noexcept {
    if (row >= workspace_.Rows().Size()) {
        platform::Fatal("TranslationEditing got a row outside TranslationWorkspace::Rows");
    }
}

StringView TranslationEditing::KeyOf(usize row) const noexcept {
    return workspace_.Inspection().sources[row].key;
}

usize TranslationEditing::FindDraft(StringView key) const noexcept {
    for (usize index = 0; index < drafts_.Size(); ++index) {
        if (drafts_[index].culture == workspace_.Culture() && drafts_[index].key.View() == key) {
            return index;
        }
    }

    return IndexNone;
}

void TranslationEditing::RemoveDraft(StringView key) noexcept {
    if (const usize index = FindDraft(key); index != IndexNone) {
        (void)drafts_.TryRemoveAt(index);
    }
}

bool TranslationEditing::IsSourceUnreadable(StringView key) const noexcept {
    const TextCatalogInspection& inspection = workspace_.Inspection();
    for (const StringView rejected : inspection.rejectedSources) {
        if (rejected == key) {
            return true;
        }
    }

    // 통째로 거부된 파일에 어떤 키가 있었는지는 모른다.
    for (const usize file : inspection.rejectedFiles) {
        if (inspection.files[file].View().Contains(TranslationSourceFolder,
                                                   StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

void TranslationEditing::RememberPlace() noexcept {
    const usize selected = SelectedRow();
    place_.known = false;
    for (usize index = 0; selected != IndexNone && index < shown_.Size(); ++index) {
        if (shown_[index] == selected) {
            place_.known = static_cast<bool>(
                place_.previousKey.TryAssign(index == 0 ? StringView() : KeyOf(shown_[index - 1])));
            return;
        }
    }
}

void TranslationEditing::RestorePlace(Span<usize> shown) const noexcept {
    const usize selected = SelectedRow();
    const bool first = place_.previousKey.IsEmpty();
    const usize previous = first ? IndexNone : workspace_.Find(place_.previousKey.View());
    usize from = IndexNone;
    usize after = IndexNone;
    for (usize index = 0; index < shown.Size(); ++index) {
        from = shown[index] == selected ? index : from;
        after = previous != IndexNone && shown[index] == previous ? index : after;
    }

    if (from == IndexNone || (!first && after == IndexNone)) {
        return;
    }

    usize to = 0;
    if (!first) {
        to = after < from ? after + 1 : after;
    }

    for (; from > to; --from) {
        shown[from] = shown[from - 1];
    }

    for (; from < to; ++from) {
        shown[from] = shown[from + 1];
    }

    shown[to] = selected;
}

StringView TranslationEditing::SavedText(usize row) const noexcept {
    RequireRow(row);
    const usize entry = workspace_.Rows()[row].entry;
    return entry == IndexNone ? StringView() : workspace_.Inspection().entries[entry].text;
}

StringView TranslationEditing::EditedText(usize row) const noexcept {
    RequireRow(row);
    const usize draft = FindDraft(KeyOf(row));
    return draft == IndexNone ? SavedText(row) : drafts_[draft].text.View();
}

bool TranslationEditing::HasDraft(usize row) const noexcept {
    RequireRow(row);
    return FindDraft(KeyOf(row)) != IndexNone;
}

bool TranslationEditing::IsWritable(usize row) const noexcept {
    RequireRow(row);
    const TranslationRow& shown = workspace_.Rows()[row];
    return !shown.blocked && !shown.noCultureFolder;
}

Result<void> TranslationEditing::SetDraft(usize row, StringView text) noexcept {
    if (!IsWritable(row)) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    const StringView key = KeyOf(row);
    if (text == SavedText(row)) {
        RemoveDraft(key);
        return Result<void>::Success();
    }

    Draft draft(allocator_);
    draft.culture = workspace_.Culture();
    if (auto assigned = draft.key.TryAssign(key); !assigned) {
        return assigned;
    }

    if (auto assigned = draft.text.TryAssign(text); !assigned) {
        return assigned;
    }

    if (const usize index = FindDraft(key); index != IndexNone) {
        drafts_[index].text = Move(draft.text);
        return Result<void>::Success();
    }

    const StringView source = workspace_.Inspection().sources[row].source;
    Result<void> based = draft.started.Assign(SavedText(row), source);
    if (based) {
        based = draft.seen.Assign(SavedText(row), source);
    }

    return based ? drafts_.TryPushBack(Move(draft)) : Move(based);
}

void TranslationEditing::RevertDraft(usize row) noexcept {
    RequireRow(row);
    RemoveDraft(KeyOf(row));
}

Result<void> TranslationEditing::Basis::Assign(StringView newText, StringView newSource) noexcept {
    auto assigned = text.TryAssign(newText);
    return assigned ? source.TryAssign(newSource) : Move(assigned);
}

bool TranslationEditing::SavedTextChanged(usize row) const noexcept {
    RequireRow(row);
    const usize draft = FindDraft(KeyOf(row));
    return draft != IndexNone && drafts_[draft].started.text.View() != SavedText(row);
}

bool TranslationEditing::SourceChanged(usize row) const noexcept {
    return DraftSource(row) != workspace_.Inspection().sources[row].source;
}

StringView TranslationEditing::DraftSource(usize row) const noexcept {
    RequireRow(row);
    const usize draft = FindDraft(KeyOf(row));
    return draft == IndexNone ? workspace_.Inspection().sources[row].source
                              : drafts_[draft].started.source.View();
}

Result<void> TranslationEditing::MarkDraftSeen(usize row) noexcept {
    RequireRow(row);
    const usize draft = FindDraft(KeyOf(row));
    if (draft == IndexNone) {
        return Result<void>::Success();
    }

    // 하나만 바뀐 채 실패하지 않게 새로 만들어 바꾼다.
    Basis seen(allocator_);
    auto assigned = seen.Assign(SavedText(row), workspace_.Inspection().sources[row].source);
    if (assigned) {
        drafts_[draft].seen = Move(seen);
    }

    return assigned;
}

usize TranslationEditing::TakeDroppedDrafts() noexcept {
    const usize dropped = dropped_;
    dropped_ = 0;
    return dropped;
}

usize TranslationEditing::OpenDraftCount() const noexcept {
    usize count = 0;
    for (const Draft& draft : drafts_) {
        count += draft.culture == workspace_.Culture() ? 1 : 0;
    }

    return count;
}

Result<void> TranslationEditing::Check(usize row) noexcept {
    return workspace_.Check(row, EditedText(row), TranslationReview::Translated);
}

Result<void> TranslationEditing::AfterRead() noexcept {
    for (usize index = drafts_.Size(); index-- > 0;) {
        const Draft& draft = drafts_[index];
        if (!(draft.culture == workspace_.Culture())) {
            continue;
        }

        const usize row = workspace_.Find(draft.key.View());
        if (row == IndexNone && IsSourceUnreadable(draft.key.View())) {
            continue;
        }

        if (row == IndexNone) {
            ++dropped_;
            Log::Warning(LogTranslationEditor,
                         "The unsaved {Culture} translation of {Key} was dropped because its "
                         "source text is gone: {Text}",
                         draft.culture.View(), draft.key.View(), draft.text.View());
        }

        if (row == IndexNone || draft.text.View() == SavedText(row)) {
            (void)drafts_.TryRemoveAt(index);
        }
    }

    bool areaKnown = false;
    for (const String& name : workspace_.Areas()) {
        areaKnown = areaKnown || name.View() == area_.View();
    }

    if (!areaKnown) {
        area_.Clear();
    }

    if (SelectedRow() == IndexNone) {
        selected_.Clear();
    }

    return pinned_ ? UpdateShown() : Refilter();
}

bool TranslationEditing::Matches(usize row) const noexcept {
    const TranslationRow& shown = workspace_.Rows()[row];
    if (tab_ != TranslationTab::All && TranslationTabOf(shown.state) != tab_) {
        return false;
    }

    if (!area_.IsEmpty() && workspace_.Areas()[shown.area].View() != area_.View()) {
        return false;
    }

    return filter_.IsEmpty() || filter_.Matches(RowTarget(*this, row));
}

Result<void> TranslationEditing::Refilter() noexcept {
    pinned_ = false;
    if (const usize selected = SelectedRow(); selected != IndexNone && !Matches(selected)) {
        selected_.Clear();
    }

    return UpdateShown();
}

Result<void> TranslationEditing::UpdateShown() noexcept {
    Array<usize> shown(allocator_);
    const usize selected = SelectedRow();
    for (usize row = 0; row < workspace_.Rows().Size(); ++row) {
        if ((pinned_ && row == selected) || Matches(row)) {
            if (auto pushed = shown.TryPushBack(row); !pushed) {
                return pushed;
            }
        }
    }

    // 행 번호가 곧 키의 byte 순이라 키 열은 이미 정렬돼 있다.
    if (order_.column != TranslationColumn::Key) {
        const TranslationEditing& self = *this;
        auto sorted = SortByShownText(
            shown.View(), CurrentTextContext(),
            [&self](const usize& row, ShownTextKey& key) noexcept {
                Result<void> added = Result<void>::Success();
                if (self.order_.column == TranslationColumn::State) {
                    added =
                        key.AppendNumber(TranslationStateRank(self.workspace_.Rows()[row].state));
                } else if (self.order_.column == TranslationColumn::Source) {
                    added = key.Append(self.workspace_.Inspection().sources[row].source);
                } else {
                    added = key.Append(self.EditedText(row));
                }

                return added ? key.AppendNumber(row) : Move(added);
            });
        if (!sorted) {
            return sorted;
        }
    }

    if (order_.descending) {
        for (usize left = 0, right = shown.Size(); left + 1 < right; ++left) {
            --right;
            const usize moved = shown[left];
            shown[left] = shown[right];
            shown[right] = moved;
        }
    }

    if (pinned_ && place_.known) {
        RestorePlace(shown.View());
    }

    shown_ = Move(shown);
    ++shownRevision_;
    return Result<void>::Success();
}

Result<TranslationWriteResult>
TranslationEditing::AfterWrite(StringView key, Result<TranslationWriteResult>&& written) noexcept {
    if (IsTranslationStored(written)) {
        RemoveDraft(key);
    } else if (written && written.Value() == TranslationWriteResult::Changed) {
        // 새 내용을 보여 주고 초안은 그대로 둔다. 본 뒤 다시 저장하면 새 내용 위에 쓴다.
        if (auto read = workspace_.Reload(); !read) {
            written = Result<TranslationWriteResult>::Failure(read.Error());
        }
    }

    // 다음 읽기나 쓰기가 Problem을 바꾸므로 여기서 남긴다. 썼는데 까닭이 있으면 디스크에 남았는지
    // 확인하지 못한 것이다.
    if (!written) {
        Log::Warning(LogTranslationEditor,
                     "The {Culture} translation of {Key} could not be written ({Error}): {Text}",
                     workspace_.Culture().View(), key, ErrorCodeName(written.Error()),
                     workspace_.Problem());
    } else if (written.Value() == TranslationWriteResult::Written &&
               !workspace_.Problem().IsEmpty()) {
        Log::Warning(LogTranslationEditor, "The {Culture} translation of {Key} was written: {Text}",
                     workspace_.Culture().View(), key, workspace_.Problem());
    }

    return Move(written);
}

Result<TranslationWriteResult> TranslationEditing::SaveRow(usize row,
                                                           TranslationReview review) noexcept {
    String key(allocator_);
    if (auto assigned = key.TryAssign(KeyOf(row)); !assigned) {
        return Result<TranslationWriteResult>::Failure(assigned.Error());
    }

    // 고치는 동안 바뀐 원문이나 번역을 아직 보지 않았으면 덮어쓰지 않는다. 작업 모델의 Changed는
    // 마지막 읽기와만 견주므로 다른 행의 저장이 다시 읽은 뒤에는 이것만 안다.
    if (const usize draft = FindDraft(key.View());
        draft != IndexNone &&
        (drafts_[draft].seen.text.View() != SavedText(row) ||
         drafts_[draft].seen.source.View() != workspace_.Inspection().sources[row].source)) {
        return Result<TranslationWriteResult>::Success(TranslationWriteResult::Changed);
    }

    return AfterWrite(key.View(), workspace_.Save(row, EditedText(row), review));
}

Result<TranslationWriteResult> TranslationEditing::Save(usize row,
                                                        TranslationReview review) noexcept {
    RequireRow(row);
    RememberPlace();
    auto saved = SaveRow(row, review);
    if (!saved) {
        return saved;
    }

    pinned_ = true;
    if (auto cleaned = AfterRead(); !cleaned) {
        return Result<TranslationWriteResult>::Failure(cleaned.Error());
    }

    return saved;
}

Result<TranslationWriteResult> TranslationEditing::Clear(usize row) noexcept {
    RequireRow(row);
    String key(allocator_);
    if (auto assigned = key.TryAssign(KeyOf(row)); !assigned) {
        return Result<TranslationWriteResult>::Failure(assigned.Error());
    }

    RememberPlace();
    auto cleared = AfterWrite(key.View(), workspace_.Clear(row));
    if (!cleared) {
        return cleared;
    }

    pinned_ = true;
    if (auto cleaned = AfterRead(); !cleaned) {
        return Result<TranslationWriteResult>::Failure(cleaned.Error());
    }

    return cleared;
}

Result<TranslationSaveSummary> TranslationEditing::SaveDrafts() noexcept {
    using Outcome = Result<TranslationSaveSummary>;
    Array<String> keys(allocator_);
    for (const Draft& draft : drafts_) {
        if (!(draft.culture == workspace_.Culture())) {
            continue;
        }

        String key(allocator_);
        if (auto assigned = key.TryAssign(draft.key.View()); !assigned) {
            return Outcome::Failure(assigned.Error());
        }

        if (auto pushed = keys.TryPushBack(Move(key)); !pushed) {
            return Outcome::Failure(pushed.Error());
        }
    }

    algo::Sort(keys.View(), [](const String& left, const String& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });
    TranslationSaveSummary summary;
    usize firstLeft = IndexNone;
    for (usize index = 0; index < keys.Size(); ++index) {
        // 원문이 사라졌거나 읽지 못했다. 그 초안은 AfterRead가 정리하거나 남기고 아래에서 센다.
        const usize row = workspace_.Find(keys[index].View());
        if (row == IndexNone) {
            continue;
        }

        const auto saved = SaveRow(row, TranslationReview::Translated);
        if (IsTranslationStored(saved)) {
            ++summary.saved;
            continue;
        }

        if (++summary.left == 1) {
            firstLeft = index;
            if (saved) {
                summary.firstLeft = saved.Value();
            } else {
                summary.problem = Text::FromValue(workspace_.Problem());
            }
        }
    }

    if (firstLeft != IndexNone) {
        selected_ = Move(keys[firstLeft]);
    }

    pinned_ = true;
    place_.known = false;
    if (auto cleaned = AfterRead(); !cleaned) {
        return Outcome::Failure(cleaned.Error());
    }

    for (const Draft& draft : drafts_) {
        summary.unreadable +=
            draft.culture == workspace_.Culture() && workspace_.Find(draft.key.View()) == IndexNone
                ? 1
                : 0;
    }

    summary.left += summary.unreadable;
    return Outcome::Success(Move(summary));
}

Result<TranslationSaveSummary> TranslationEditing::SaveAllDrafts() noexcept {
    using Outcome = Result<TranslationSaveSummary>;
    // 아직 저장하지 못한 언어를 하나씩 연다. 저장하면 초안이 줄고, 남으면 멈추므로 끝난다.
    const CultureTag original = workspace_.Culture();
    TranslationSaveSummary total;
    while (!drafts_.IsEmpty()) {
        if (OpenDraftCount() == 0) {
            const CultureTag next = drafts_[0].culture;
            if (auto opened = OpenCulture(next); !opened) {
                return Outcome::Failure(opened.Error());
            }
        }

        auto saved = SaveDrafts();
        if (!saved) {
            return saved;
        }

        total.saved += saved.Value().saved;
        if (saved.Value().left != 0) {
            const usize written = total.saved;
            total = Move(saved.Value());
            total.saved = written;
            return Outcome::Success(Move(total));
        }
    }

    if (!original.IsEmpty() && !(workspace_.Culture() == original)) {
        if (auto opened = OpenCulture(original); !opened) {
            Log::Warning(LogTranslationEditor,
                         "The translations were saved, but {Culture} could not be opened again "
                         "({Error}): {Text}",
                         original.View(), ErrorCodeName(opened.Error()), workspace_.Problem());
        }
    }

    return Outcome::Success(Move(total));
}

} // namespace rocks::editor
