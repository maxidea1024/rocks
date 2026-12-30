#include "DockLayoutFormat.h"

#include <ToolElements/Docking/DockWindowController.h>
#include <ToolElements/ToolElementsLog.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Base/NumericLimits.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>

// 떠 있는 창의 자리·크기·배치 기록이다(Docs/Design/UiToolkit 33.25절 — UE FTabManager의
// CollapsedDockAreas, PersistLayout, RestoreFrom).
namespace rocks::ui {

namespace dock_window_records_file {

namespace {

// 기록 안 배치 문서의 배치 버전이다. 집의 배치 버전은 바깥 문서가 확인한다.
constexpr uint32 RecordLayoutVersion = 0;

constexpr StringView PositionXKey = "x";
constexpr StringView PositionYKey = "y";
constexpr StringView WidthKey = "width";
constexpr StringView HeightKey = "height";
constexpr StringView MaximizedKey = "maximized";

StringView TextOf(const Array<uint8>& bytes) noexcept {
    return {reinterpret_cast<const char*>(bytes.Data()), bytes.Size()};
}

// 배치 나무에서 열린 탭(open) 또는 닫힌 탭의 id를 문서 순서로 visit에 넘긴다.
template <typename Visit>
Result<void> VisitTabs(JsonValue node, bool open, uint32 depth, Visit&& visit) noexcept {
    const JsonValue type = node.Find("type");
    if (depth > MaxDockTreeDepth || !type.IsString()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (type.GetString() != "stack") {
        auto visited = VisitTabs(node.Find("first"), open, depth + 1, visit);
        return visited ? VisitTabs(node.Find("second"), open, depth + 1, visit) : Move(visited);
    }

    if (open) {
        const JsonValue tabs = node.Find("tabs");
        if (!tabs.IsArray()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        for (usize index = 0; index < tabs.Size(); ++index) {
            const JsonValue id = tabs.At(index);
            if (!id.IsString()) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (auto visited = visit(id.GetString()); !visited) {
                return visited;
            }
        }
    }

    // 접거나 닫힌 탭이 없는 묶음은 키가 없다.
    const JsonValue hidden = node.Find(open ? "sidebar" : "closed");
    if (hidden.IsValid() && !hidden.IsArray()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (usize index = 0; index < hidden.Size(); ++index) {
        const JsonValue id = hidden.At(index).Find("tab");
        if (!id.IsString()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto visited = visit(id.GetString()); !visited) {
            return visited;
        }
    }

    return Result<void>::Success();
}

// 창 크기 칸이다: 유한한 양수여야 한다.
bool ReadExtent(JsonValue value, float& out) noexcept {
    if (!value.IsNumber()) {
        return false;
    }

    const auto parsed = TryParseFloat(value.RawNumber());
    if (!parsed || !math::IsFinite(parsed.Value()) || !(parsed.Value() > 0)) {
        return false;
    }

    // 창 크기는 int32 픽셀로 바뀐다. 손상된 값이 셈을 넘치지 않게 막는다.
    constexpr float MaxExtent = 65536.0f;
    out = parsed.Value();
    return out <= MaxExtent;
}

bool ReadCoordinate(JsonValue value, int32& out) noexcept {
    const auto parsed = value.TryGetInt64();
    if (!parsed || parsed.Value() < NumericLimits<int32>::Min() ||
        parsed.Value() > NumericLimits<int32>::Max()) {
        return false;
    }

    out = static_cast<int32>(parsed.Value());
    return true;
}

} // namespace

} // namespace dock_window_records_file

using namespace dock_window_records_file;

Result<UniquePtr<DockWindowController::WindowRecord>>
DockWindowController::MakeRecord(const Entry& entry) const noexcept {
    using Made = Result<UniquePtr<WindowRecord>>;
    auto made = UniquePtr<WindowRecord>::TryMake(allocator_, allocator_);
    if (!made) {
        return made;
    }

    WindowRecord& record = *made.Value();
    const DockManager& area = *entry.area;
    if (auto saved = area.SaveLayout(RecordLayoutVersion, record.layout); !saved) {
        return Made::Failure(saved.Error());
    }

    for (const bool open : {true, false}) {
        for (usize index = 0; index < area.RegisteredCount(); ++index) {
            const auto info = area.TabInfo(index);
            // 자리를 잃은 닫힌 탭은 이 창의 탭이 아니다(배치 문서에도 없다). 저장하지 않는 탭도
            // 문서에 없다(33.28절).
            if (!info || info.Value().open != open || !info.Value().persistent ||
                (!open && !area.KeepsPlace(info.Value().id))) {
                continue;
            }

            RecordedTab tab{.id = String(allocator_), .open = open};
            auto added = tab.id.TryAssign(info.Value().id);
            if (added) {
                added = record.tabs.TryPushBack(Move(tab));
            }

            if (!added) {
                return Made::Failure(added.Error());
            }
        }
    }

    platform::Window& window = entry.window->NativeWindow();
    record.placement.wholeWindow = true;
    if (auto placed = window.RestoredPlacement(); placed) {
        record.placement.size = placed.Value().size;
        record.placement.desktop = placed.Value().desktopPosition;
        record.placement.maximized = placed.Value().maximized;
    } else {
        if (placed.Error() != ErrorCode::Unsupported) {
            Log::Warning(LogToolElements,
                         "The place of a floating window could not be read ({Error}); the window "
                         "opens in the middle next time",
                         ErrorCodeName(placed.Error()));
        }

        // 창 자리를 모르는 플랫폼도 이 길이다. 크기만 지키고 가운데에 연다.
        record.placement.size =
            Vec2(static_cast<float>(window.Width()), static_cast<float>(window.Height())) /
            window.DpiScale();
        record.placement.centered = true;
    }

    record.placement.size.x = math::Max(record.placement.size.x, 1.0f);
    record.placement.size.y = math::Max(record.placement.size.y, 1.0f);
    return made;
}

Result<void> DockWindowController::RecordWindow(Entry& entry) noexcept {
    if (entry.area->RegisteredCount() == 0) {
        return Result<void>::Success();
    }

    auto made = MakeRecord(entry);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 되살릴 탭이 없는 창은 기록하지 않는다.
    if (made.Value()->tabs.IsEmpty()) {
        return Result<void>::Success();
    }

    // 탭 하나는 기록 하나에만 있다.
    Entry& home = *entry.home;
    for (usize at = 0; at < home.records.Size();) {
        Array<RecordedTab>& tabs = home.records[at]->tabs;
        for (const RecordedTab& recorded : made.Value()->tabs) {
            for (usize index = 0; index < tabs.Size(); ++index) {
                if (tabs[index].id.View() == recorded.id.View()) {
                    (void)tabs.TryRemoveAt(index);
                    break;
                }
            }
        }

        if (tabs.IsEmpty()) {
            (void)home.records.TryRemoveAt(at);
        } else {
            ++at;
        }
    }

    // 새 기록이 앞이다. 앞 기록의 배치 문서에는 방금 뺀 탭이 남아 있으므로, 저장한 문서를 읽을 때
    // 앞에 적힌 창이 이겨야 한다(EndRestore).
    return home.records.TryInsert(Move(made.Value()), 0);
}

bool DockWindowController::IsAwayFromHome(const Entry& home, StringView id) noexcept {
    return home.area->FindTabInfo(id).HasValue() && !home.area->KeepsPlace(id);
}

usize DockWindowController::FindRecord(const Entry& home, StringView id) const noexcept {
    if (!IsAwayFromHome(home, id)) {
        return MaxSize;
    }

    for (usize at = 0; at < home.records.Size(); ++at) {
        for (const RecordedTab& tab : home.records[at]->tabs) {
            if (tab.id.View() == id) {
                return at;
            }
        }
    }

    return MaxSize;
}

Result<void> DockWindowController::OpenRecord(Entry& home, usize index, StringView id) noexcept {
    // 창을 여는 동안 같은 기록을 다시 열지 않게 먼저 꺼낸다.
    UniquePtr<WindowRecord> record = Move(home.records[index]);
    (void)home.records.TryRemoveAt(index);

    // 제목은 여는 탭의 이름이다. 창을 통째로 되살릴 때는 첫 열린 탭이다.
    StringView title = id;
    for (const RecordedTab& tab : record->tabs) {
        if (title.IsEmpty() && tab.open && IsAwayFromHome(home, tab.id.View())) {
            title = tab.id.View();
        }
    }

    Entry* entry = nullptr;
    auto opened = OpenAreaWindow(home, title, record->placement);
    Result<void> result = opened ? Result<void>::Success() : Result<void>::Failure(opened.Error());
    if (opened) {
        entry = opened.Value();
        for (const RecordedTab& tab : record->tabs) {
            if (result && IsAwayFromHome(home, tab.id.View())) {
                result = home.area->TransferTabTo(tab.id.View(), *entry->area);
            }
        }
    }

    if (result) {
        result = entry->area->RestoreLayout(RecordLayoutVersion, record->layout.View());
        // 배치를 되살리지 못해도(탭 하나를 만들지 못했다) 부른 탭은 그 창에 연다.
        if (!result && !id.IsEmpty() && result.Error() != ErrorCode::OutOfMemory) {
            Log::Warning(LogToolElements,
                         "The layout of a floating window could not be restored ({Error}); only "
                         "the tab '{Tab}' opens",
                         ErrorCodeName(result.Error()), id);
            result = Result<void>::Success();
        }
    }

    if (result && !id.IsEmpty()) {
        result = entry->area->OpenTab(id);
    }

    if (result) {
        if (!id.IsEmpty()) {
            ShowWindow(*entry);
        }

        return result;
    }

    // 탭은 닫힌 채 집으로 돌아가고 창은 닫은 창으로 남는다(그 탭을 부르면 다시 시도한다).
    if (entry != nullptr) {
        CloseTabsOf(*entry);
        windows_.Remove(*entry->window);
    }

    for (RecordedTab& tab : record->tabs) {
        tab.open = false;
    }

    // 기록의 차례(새것이 앞)를 지킨다.
    const usize place = math::Min(index, home.records.Size());
    if (auto kept = home.records.TryInsert(Move(record), place); !kept) {
        Log::Warning(LogToolElements,
                     "The place of a floating window could not be kept ({Error}); its tabs open in "
                     "a new window next time",
                     ErrorCodeName(kept.Error()));
    }

    return result;
}

void DockWindowController::OpenRestoredWindows(Entry& home) noexcept {
    bool opened = false;
    for (usize at = 0; at < home.records.Size();) {
        bool wanted = false;
        for (const RecordedTab& tab : home.records[at]->tabs) {
            wanted = wanted || (tab.open && IsAwayFromHome(home, tab.id.View()));
        }

        if (!wanted) {
            ++at;
            continue;
        }

        // 연 기록은 목록에서 빠지고, 열지 못한 기록은 닫은 창이 되어 다시 고르지 않는다.
        if (auto restored = OpenRecord(home, at, {}); restored) {
            opened = true;
        } else {
            Log::Warning(LogToolElements,
                         "A floating window of the saved layout could not be opened ({Error}); its "
                         "tabs stay closed",
                         ErrorCodeName(restored.Error()));
        }

        at = 0;
    }

    // 새 창이 가져간 키보드 초점을 집 창에 돌려준다(떠 있는 창은 owner 위에 남는다).
    if (opened) {
        ShowWindow(home);
    }
}

Result<void> DockWindowController::WriteRecord(JsonWriter& writer,
                                               const WindowRecord& record) const noexcept {
    JsonDocument layout(allocator_);
    if (const JsonError parsed = layout.Parse(TextOf(record.layout)); !parsed.Succeeded()) {
        return Result<void>::Failure(parsed.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    // 쓰기 오류는 writer가 쥐고 Finish가 돌려준다.
    (void)writer.BeginObject();
    if (!record.placement.centered) {
        (void)writer.Key(PositionXKey);
        (void)writer.Int64(record.placement.desktop.x);
        (void)writer.Key(PositionYKey);
        (void)writer.Int64(record.placement.desktop.y);
    }

    (void)writer.Key(WidthKey);
    (void)writer.Float(record.placement.size.x);
    (void)writer.Key(HeightKey);
    (void)writer.Float(record.placement.size.y);
    (void)writer.Key(MaximizedKey);
    (void)writer.Bool(record.placement.maximized);
    (void)writer.Key(DockLayoutRootKey);
    (void)writer.Value(layout.Root().Find(DockLayoutRootKey));
    return writer.EndObject();
}

Result<UniquePtr<DockWindowController::WindowRecord>>
DockWindowController::ReadRecord(JsonValue value) const noexcept {
    using Made = Result<UniquePtr<WindowRecord>>;
    auto made = UniquePtr<WindowRecord>::TryMake(allocator_, allocator_);
    if (!made) {
        return made;
    }

    WindowRecord& record = *made.Value();
    TabWindowPlacement& placement = record.placement;
    const JsonValue x = value.Find(PositionXKey);
    const JsonValue y = value.Find(PositionYKey);
    const JsonValue maximized = value.Find(MaximizedKey);
    const JsonValue root = value.Find(DockLayoutRootKey);
    placement.wholeWindow = true;
    placement.centered = !x.IsValid() && !y.IsValid();
    if (!ReadExtent(value.Find(WidthKey), placement.size.x) ||
        !ReadExtent(value.Find(HeightKey), placement.size.y) ||
        (!placement.centered &&
         (!ReadCoordinate(x, placement.desktop.x) || !ReadCoordinate(y, placement.desktop.y))) ||
        !maximized.IsBool()) {
        return Made::Failure(ErrorCode::CorruptData);
    }

    placement.maximized = maximized.GetBool();
    for (const bool open : {true, false}) {
        auto visited = VisitTabs(root, open, 1, [&](StringView id) noexcept -> Result<void> {
            RecordedTab tab{.id = String(allocator_), .open = open};
            auto added = tab.id.TryAssign(id);
            return added ? record.tabs.TryPushBack(Move(tab)) : Move(added);
        });
        if (!visited) {
            return Made::Failure(visited.Error());
        }
    }

    StringBuilder<> text(allocator_);
    JsonWriter writer(text);
    (void)writer.BeginObject();
    (void)writer.Key(DockLayoutFormatKey);
    (void)writer.UInt64(DockLayoutJsonFormat);
    (void)writer.Key(DockLayoutVersionKey);
    (void)writer.UInt64(RecordLayoutVersion);
    (void)writer.Key(DockLayoutRootKey);
    (void)writer.Value(root);
    (void)writer.EndObject();
    auto written = writer.Finish();
    if (written) {
        written = record.layout.TryAppend(Span<const uint8>(
            reinterpret_cast<const uint8*>(text.View().Data()), text.View().ByteCount()));
    }

    return written ? Move(made) : Made::Failure(written.Error());
}

Result<void> DockWindowController::Entry::WriteFloatingWindows(const DockManager& saved,
                                                               JsonWriter& writer) noexcept {
    if (&saved != area.Get()) {
        return Result<void>::Success();
    }

    // 창이 하나라도 있을 때만 배열을 연다.
    bool any = false;
    const auto write = [&](const WindowRecord& record) noexcept -> Result<void> {
        if (!any) {
            any = true;
            (void)writer.Key(DockLayoutFloatingKey);
            (void)writer.BeginArray();
        }

        return owner.WriteRecord(writer, record);
    };
    for (const UniquePtr<Entry>& entry : owner.entries_) {
        if (entry->home != this || entry->IsHome() || entry->area->RegisteredCount() == 0) {
            continue;
        }

        auto record = owner.MakeRecord(*entry);
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        if (record.Value()->tabs.IsEmpty()) {
            continue;
        }

        if (auto written = write(*record.Value()); !written) {
            return written;
        }
    }

    for (const UniquePtr<WindowRecord>& record : records) {
        // 집에 자리가 생긴 탭만 남은 기록은 뜻이 없다. 등록하지 않은 탭의 기록은 그대로 둔다.
        bool used = false;
        for (const RecordedTab& tab : record->tabs) {
            used = used || !area->KeepsPlace(tab.id.View());
        }

        if (!used) {
            continue;
        }

        if (auto written = write(*record); !written) {
            return written;
        }
    }

    return any ? writer.EndArray() : Result<void>::Success();
}

Result<void> DockWindowController::Entry::BeginRestore(DockManager& restoring,
                                                       JsonValue floating) noexcept {
    if (&restoring != area.Get()) {
        return Result<void>::Success();
    }

    staged.Clear();
    if (floating.IsValid() && !floating.IsArray()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (usize index = 0; index < floating.Size(); ++index) {
        auto record = owner.ReadRecord(floating.At(index));
        Result<void> added = record ? staged.TryPushBack(Move(record.Value()))
                                    : Result<void>::Failure(record.Error());
        if (!added) {
            return added;
        }
    }

    // 확정하는 값이 창을 열거나 닫을 수 있어 자리 index로 걷는다.
    for (usize index = 0; index < owner.entries_.Size(); ++index) {
        Entry* entry = owner.entries_[index].Get();
        if (entry->home != this || entry->IsHome() || entry->area->RegisteredCount() == 0) {
            continue;
        }

        UiWindow& floatingWindow = *entry->window;
        const usize count = owner.entries_.Size();
        (void)floatingWindow.App().SetFocus(0, {});
        entry = owner.Find(floatingWindow);
        if (entry != nullptr) {
            if (auto recorded = owner.RecordWindow(*entry); !recorded) {
                return recorded;
            }

            owner.CloseTabsOf(*entry);
        }

        // 항목이 빠졌으면 뒤 항목이 앞으로 당겨졌다. 처음부터 다시 본다(거둔 창은 탭이 없다).
        if (owner.entries_.Size() < count) {
            index = MaxSize;
        }
    }

    return Result<void>::Success();
}

void DockWindowController::Entry::EndRestore(DockManager& restoring, bool restored) noexcept {
    if (&restoring != area.Get()) {
        return;
    }

    if (!restored) {
        // 거둔 창들은 열린 탭이 있는 기록이라 다음 프레임에 다시 열린다.
        staged.Clear();
        return;
    }

    records = Move(staged);
    staged.Clear();
    // 문서가 같은 탭을 두 곳에 적었으면 집 영역이 먼저고, 그다음은 앞에 적힌 창이다.
    for (usize at = 0; at < records.Size();) {
        Array<RecordedTab>& tabs = records[at]->tabs;
        for (usize index = 0; index < tabs.Size();) {
            const StringView id = tabs[index].id.View();
            bool taken = area->KeepsPlace(id);
            for (usize earlier = 0; !taken && earlier < at; ++earlier) {
                for (const RecordedTab& tab : records[earlier]->tabs) {
                    taken = taken || tab.id.View() == id;
                }
            }

            if (taken) {
                (void)tabs.TryRemoveAt(index);
            } else {
                ++index;
            }
        }

        if (tabs.IsEmpty()) {
            (void)records.TryRemoveAt(at);
        } else {
            ++at;
        }
    }
}

} // namespace rocks::ui
