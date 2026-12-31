#include "DockLayoutFormat.h"

#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabGroup.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/ScopeExit.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>
#include <ToolElements/Drawers/DrawerOverlay.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogDockLayout{"ToolElements.DockManager"};

// 저장 형식의 탭 묶음 한 항목 최소 크기(byte)다.
constexpr uint32 MinTabRecordBytes = 5;
// 읽는 JSON 배치 문서의 옛 형식 버전이다(지금 형식은 DockLayoutFormat.h).
constexpr uint64 SidebarLayoutJsonFormat = 2;
constexpr uint64 OldestDockLayoutJsonFormat = 1;
// 숨은 탭(접었거나 닫힌 탭)의 줄 순서·묶음 순번 상한이다(손상된 문서의 큰 값을 거른다).
constexpr uint64 MaxHiddenPosition = 0xFFFF;
constexpr StringView SidebarLeftName = "left";
constexpr StringView SidebarRightName = "right";

// 파일 형식 버전과 에디터가 지정한 배치 버전을 따로 검사한다.
constexpr uint32 DockLayoutMagic = 0x4b434f44;
constexpr uint32 DockLayoutFormat = 1;

// 복원에서 뺀 모르는 탭 ID를 Warning에 이름으로 적는 최대 개수다(나머지는 개수로 적는다).
constexpr usize MaxReportedUnknownTabs = 8;
// Warning에 적는 모르는 탭 ID 하나의 최대 byte 수다(넘으면 잘라 "..."를 붙인다).
constexpr usize MaxReportedTabIdBytes = 64;

// 모르는 탭 ID를 로그에 적는다. 손상된 파일의 ID가 로그 줄을 망치지 않게 앞
// MaxReportedTabIdBytes byte까지, 잘못된 UTF-8 앞까지만 적고(잘랐으면 "..."), 제어 문자는 '?'로
// 바꾼다.
Result<void> AppendReportedTabId(StringBuilderBase& out, StringView id) noexcept {
    usize shown = id.FindInvalidUtf8();
    bool cut = shown != IndexNone;
    if (!cut) {
        shown = id.ByteCount();
    }

    if (shown > MaxReportedTabIdBytes) {
        shown = MaxReportedTabIdBytes;
        // UTF-8 문자 중간에서 자르지 않는다(continuation byte는 10xxxxxx).
        while (shown > 0 && (static_cast<uint8>(id.Data()[shown]) & 0xC0u) == 0x80u) {
            --shown;
        }

        cut = true;
    }

    usize start = 0;
    for (usize i = 0; i < shown; ++i) {
        const auto byte = static_cast<uint8>(id.Data()[i]);
        if (byte < 0x20u || byte == 0x7Fu) {
            auto run = out.TryAppend(StringView{id.Data() + start, i - start});
            if (!run) {
                return run;
            }

            auto mark = out.TryAppend("?");
            if (!mark) {
                return mark;
            }

            start = i + 1;
        }
    }

    auto rest = out.TryAppend(StringView{id.Data() + start, shown - start});
    if (!rest || !cut) {
        return rest;
    }

    return out.TryAppend("...");
}

// 복원에서 뺀 모르는 탭을 Warning 하나로 알린다(6.2절). restored가 거짓이면 남은 탭이 없어 기존
// 배치를 둔 경우다. 이름 목록을 만들지 못해도 개수는 남긴다.
void ReportUnknownTabs(Allocator& allocator, Span<const StringView> unknown,
                       bool restored) noexcept {
    const usize count = unknown.Size();
    const usize listed = math::Min(count, MaxReportedUnknownTabs);
    StringBuilder<> names(allocator);
    auto joined = Result<void>::Success();
    for (usize i = 0; i < listed && joined; ++i) {
        if (i != 0) {
            joined = names.TryAppend(", ");
        }

        if (joined) {
            joined = AppendReportedTabId(names, unknown[i]);
        }
    }

    if (joined && listed < count) {
        joined = names.TryAppendFormat(" and {} more", count - listed);
    }

    if (!joined) {
        Log::Warning(LogDockLayout,
                     "Layout restore met {Count} unregistered tab(s) (restored: {Restored}); "
                     "their names could not be listed: {Error}",
                     count, restored, ErrorCodeName(joined.Error()));
    } else if (restored) {
        Log::Warning(LogDockLayout, "Layout restore skipped {Count} unregistered tab(s): {Tabs}",
                     count, names.View());
    } else {
        Log::Warning(LogDockLayout,
                     "Layout restore kept the current layout because the saved layout has only "
                     "{Count} unregistered tab(s): {Tabs}",
                     count, names.View());
    }
}

} // namespace

Result<void> DockManager::SaveLayout(uint32 version, Array<uint8>& output) const noexcept {
    StringBuilder<> text(output.GetAllocator());
    JsonWriter writer(text);
    (void)writer.BeginObject();
    (void)writer.Key(DockLayoutFormatKey);
    (void)writer.UInt64(DockLayoutJsonFormat);
    (void)writer.Key(DockLayoutVersionKey);
    (void)writer.UInt64(version);
    (void)writer.Key(DockLayoutRootKey);

    // 묶음의 접은 탭을 줄 순서로 쓴다. 순서는 줄 전체에서 센 값이다.
    const auto writeSidebar = [&](SlotHandle stack, DockSidebarSide side,
                                  StringView name) noexcept {
        uint64 order = 0;
        for (usize i = NextSidebarTab(side, MaxSize); i != MaxSize;
             i = NextSidebarTab(side, i), ++order) {
            const Tab& tab = tabs_[i];
            if (tab.stack != stack || !tab.persistent) {
                continue;
            }

            (void)writer.BeginObject();
            (void)writer.Key("tab");
            (void)writer.String(tab.id.View());
            (void)writer.Key("side");
            (void)writer.String(name);
            (void)writer.Key("order");
            (void)writer.UInt64(order);
            (void)writer.Key("index");
            (void)writer.UInt64(PersistentPlace(stack, tab.hiddenPlace));
            (void)writer.Key("fraction");
            (void)writer.Float(
                math::Clamp(tab.drawer->TargetFraction(), MinDockShare, MaxDockShare));
            (void)writer.Key("pinned");
            (void)writer.Bool(tab.sidebarPinned);
            (void)writer.EndObject();
        }
    };
    // 묶음에서 닫힌 탭을 등록 순서로 쓴다(33.19절 1). 다음 실행에서도 닫은 자리에 다시 열린다.
    const auto writeClosed = [&](SlotHandle stack) noexcept {
        for (const Tab& tab : tabs_) {
            if (tab.closedStack != stack || !tab.persistent) {
                continue;
            }

            (void)writer.BeginObject();
            (void)writer.Key("tab");
            (void)writer.String(tab.id.View());
            (void)writer.Key("index");
            (void)writer.UInt64(PersistentPlace(stack, tab.hiddenPlace));
            (void)writer.EndObject();
        }
    };
    auto writeNode = [&](auto&& self, SlotHandle handle) noexcept -> void {
        if (handle.IsNull()) {
            (void)writer.Null();
            return;
        }

        const Node& node = nodes_[handle];
        // 저장하지 않는 탭만 있는 쪽은 적지 않는다. 옆 가지가 분할 자리를 차지한다(RestoreSplit과
        // 같다).
        if (node.kind != Kind::Stack && HasPersistent(node.first) != HasPersistent(node.second)) {
            self(self, HasPersistent(node.first) ? node.first : node.second);
            return;
        }

        (void)writer.BeginObject();
        (void)writer.Key("type");
        if (node.kind == Kind::Stack) {
            (void)writer.String("stack");
            (void)writer.Key("activeTab");
            const usize active = ActivePersistent(node);
            if (active == MaxSize) {
                // 저장하는 탭을 모두 접었거나 닫은 묶음이다.
                (void)writer.Null();
            } else {
                (void)writer.String(tabs_[active].id.View());
            }

            (void)writer.Key("tabs");
            (void)writer.BeginArray();
            for (usize index : node.tabs) {
                if (tabs_[index].persistent) {
                    (void)writer.String(tabs_[index].id.View());
                }
            }

            (void)writer.EndArray();
            // 숨긴 묶음만 선택 키를 쓴다(판을 올리지 않는다 — 옛 배치는 키가 없어 보인다, 33.20절).
            if (node.hideTabWell || node.hidesWhenAlone) {
                (void)writer.Key("hideTabWell");
                (void)writer.Bool(true);
            }

            if (HasPersistentHidden(handle, true)) {
                (void)writer.Key("sidebar");
                (void)writer.BeginArray();
                writeSidebar(handle, DockSidebarSide::Left, SidebarLeftName);
                writeSidebar(handle, DockSidebarSide::Right, SidebarRightName);
                (void)writer.EndArray();
            }

            if (HasPersistentHidden(handle, false)) {
                (void)writer.Key("closed");
                (void)writer.BeginArray();
                writeClosed(handle);
                (void)writer.EndArray();
            }
        } else {
            (void)writer.String(node.kind == Kind::Horizontal ? "horizontal" : "vertical");
            (void)writer.Key("fraction");
            (void)writer.Float(node.fraction);
            (void)writer.Key("first");
            self(self, node.first);
            (void)writer.Key("second");
            self(self, node.second);
        }

        (void)writer.EndObject();
    };
    writeNode(writeNode, HasPersistent(root_) ? root_ : SlotHandle{});
    if (group_ != nullptr) {
        if (auto floating = group_->WriteFloatingWindows(*this, writer); !floating) {
            return floating;
        }
    }

    (void)writer.EndObject();
    auto written = writer.Finish();
    if (!written) {
        return written;
    }

    Array<uint8> bytes(output.GetAllocator());
    auto copied = bytes.TryAppend(Span<const uint8>(
        reinterpret_cast<const uint8*>(text.View().Data()), text.View().ByteCount()));
    if (copied) {
        output = Move(bytes);
    }

    return copied;
}

DockManager::RestoreState::RestoreState(Allocator& allocator) noexcept
    : nodes(allocator), locations(allocator), unknown(allocator), sidebar(allocator),
      closed(allocator) {
}

Result<usize> DockManager::ClaimTab(RestoreState& state, StringView id,
                                    SlotHandle handle) noexcept {
    const usize tab = FindTab(id);
    if (tab == MaxSize) {
        // 등록하지 않은 탭은 빼고 이어 간다(6.2절). 같은 ID가 두 번 나오면 손상이다.
        for (StringView seen : state.unknown) {
            if (seen == id) {
                return Result<usize>::Failure(ErrorCode::CorruptData);
            }
        }

        auto noted = state.unknown.TryPushBack(id);
        return noted ? Result<usize>::Success(MaxSize) : Result<usize>::Failure(noted.Error());
    }

    if (!state.locations[tab].IsNull()) {
        return Result<usize>::Failure(ErrorCode::CorruptData);
    }

    state.locations[tab] = handle;
    return Result<usize>::Success(tab);
}

Result<SlotHandle> DockManager::RestoreStack(RestoreState& state, Span<const StringView> ids,
                                             usize selected, Span<const SavedSidebarTab> sidebar,
                                             Span<const SavedClosedTab> closed) noexcept {
    auto slot = state.nodes.TryEmplace(allocator_);
    if (!slot) {
        return slot;
    }

    const SlotHandle handle = slot.Value();
    Node& stack = state.nodes[handle];
    // 접은 탭의 자리도 확보한다(되살리지 못하면 탭 줄에 둔다 — RestoreSidebar).
    auto reserved = stack.tabs.TryReserve(ids.Size() + sidebar.Size());
    if (!reserved) {
        return Result<SlotHandle>::Failure(reserved.Error());
    }

    // 저장된 자리는 묶음의 탭 모두를 센 순번이다. 뺀 탭이 그 앞에 있었으면 그만큼 당긴다.
    const auto isHiddenAt = [&](usize place) noexcept {
        bool hidden = false;
        for (const SavedSidebarTab& saved : sidebar) {
            hidden = hidden || saved.place == place;
        }

        for (const SavedClosedTab& saved : closed) {
            hidden = hidden || saved.place == place;
        }

        return hidden;
    };
    const auto knownPlace = [&](usize place) noexcept {
        usize skipped = 0;
        for (const SavedSidebarTab& saved : sidebar) {
            skipped += saved.place < place && FindTab(saved.id) == MaxSize ? 1u : 0u;
        }

        for (const SavedClosedTab& saved : closed) {
            skipped += saved.place < place && FindTab(saved.id) == MaxSize ? 1u : 0u;
        }

        // 열린 탭은 접거나 닫힌 탭이 비운 순번을 차례로 쓴다.
        usize at = 0;
        for (const StringView id : ids) {
            while (isHiddenAt(at)) {
                ++at;
            }

            if (at >= place) {
                break;
            }

            skipped += FindTab(id) == MaxSize ? 1u : 0u;
            ++at;
        }

        return place - math::Min(skipped, place);
    };

    stack.selected = MaxSize;
    for (usize i = 0; i < ids.Size(); ++i) {
        const auto tab = ClaimTab(state, ids[i], handle);
        if (!tab) {
            return Result<SlotHandle>::Failure(tab.Error());
        }

        if (tab.Value() == MaxSize) {
            state.lostShown = true;
            continue;
        }

        state.hasShown = true;
        // 위에서 ids 수만큼 확보했으므로 실패하지 않는다.
        (void)stack.tabs.TryPushBack(tab.Value());
        if (i == selected) {
            stack.selected = stack.tabs.Size() - 1;
        }
    }

    usize folded = 0;
    for (const SavedSidebarTab& saved : sidebar) {
        const auto tab = ClaimTab(state, saved.id, handle);
        if (!tab) {
            return Result<SlotHandle>::Failure(tab.Error());
        }

        if (tab.Value() == MaxSize) {
            state.lostShown = true;
            continue;
        }

        state.hasShown = true;
        SavedSidebarTab known = saved;
        known.tab = tab.Value();
        known.place = knownPlace(saved.place);
        if (auto added = state.sidebar.TryPushBack(known); !added) {
            return Result<SlotHandle>::Failure(added.Error());
        }

        ++folded;
    }

    usize hidden = folded;
    for (const SavedClosedTab& saved : closed) {
        const auto tab = ClaimTab(state, saved.id, handle);
        if (!tab) {
            return Result<SlotHandle>::Failure(tab.Error());
        }

        if (tab.Value() == MaxSize) {
            continue;
        }

        if (auto added = state.closed.TryPushBack(
                {.tab = tab.Value(), .stack = handle, .place = knownPlace(saved.place)});
            !added) {
            return Result<SlotHandle>::Failure(added.Error());
        }

        ++hidden;
    }

    if (stack.tabs.IsEmpty() && hidden == 0) {
        // 방금 만든 칸이라 지우기는 실패하지 않는다.
        (void)state.nodes.TryRemove(handle);
        return Result<SlotHandle>::Success(SlotHandle{});
    }

    // 활성 탭이 빠졌으면 UE처럼 마지막으로 연(남은 마지막) 탭이 앞에 온다.
    if (stack.selected == MaxSize) {
        stack.selected = stack.tabs.IsEmpty() ? 0 : stack.tabs.Size() - 1;
    }

    return slot;
}

Result<SlotHandle> DockManager::RestoreSplit(RestoreState& state, Kind kind, float fraction,
                                             SlotHandle first, SlotHandle second) noexcept {
    // 빈 쪽은 없애고 남은 쪽이 분할 자리를 차지한다(비율은 버린다).
    if (first.IsNull()) {
        return Result<SlotHandle>::Success(second);
    }

    if (second.IsNull()) {
        return Result<SlotHandle>::Success(first);
    }

    auto slot = state.nodes.TryEmplace(allocator_);
    if (!slot) {
        return slot;
    }

    const SlotHandle handle = slot.Value();
    Node& split = state.nodes[handle];
    split.kind = kind;
    split.fraction = fraction;
    split.first = first;
    split.second = second;
    state.nodes[first].parent = handle;
    state.nodes[second].parent = handle;
    return slot;
}

Result<void> DockManager::RestoreLayout(uint32 version, Span<const uint8> bytes) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    JsonDocument document(allocator_);
    auto parsed = document.Parse({reinterpret_cast<const char*>(bytes.Data()), bytes.Size()});
    if (!parsed.Succeeded()) {
        return Result<void>::Failure(parsed.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    const auto top = document.Root();
    const auto format = top.Find(DockLayoutFormatKey).TryGetUInt64();
    const auto layout = top.Find(DockLayoutVersionKey).TryGetUInt64();
    const auto rootValue = top.Find(DockLayoutRootKey);
    if (!format || !layout || !rootValue.IsValid()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // 다른 형식·배치 버전은 손상이 아니라 지원하지 않는 변형이다(기존 배치를 유지한다).
    if (format.Value() < OldestDockLayoutJsonFormat || format.Value() > DockLayoutJsonFormat ||
        layout.Value() != version) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 집 영역이면 떠 있는 창들의 탭을 거둔다(33.25절 4). 실패하면 묶음이 그 창들을 되살린다.
    DockTabGroup* const group = group_;
    bool restored = false;
    ROCKS_ON_SCOPE_EXIT {
        if (group != nullptr) {
            group->EndRestore(*this, restored);
        }
    };
    if (group != nullptr) {
        const JsonValue floating =
            format.Value() >= DockLayoutJsonFormat ? top.Find(DockLayoutFloatingKey) : JsonValue();
        if (auto begun = group->BeginRestore(*this, floating); !begun) {
            return begun;
        }
    }

    RestoreState state(allocator_);
    auto sized = state.locations.TryResize(tabs_.Size());
    if (!sized) {
        return sized;
    }

    // 묶음 하나의 탭 ID와 접은 탭, 닫힌 탭이다. 묶음은 잎이라 재귀 사이에 다시 쓴다.
    Array<StringView> ids(allocator_);
    Array<SavedSidebarTab> sidebar(allocator_);
    Array<SavedClosedTab> closed(allocator_);
    // 쪽마다 고정한 탭은 하나다.
    bool pinnedSides[2] = {};
    const auto readSidebar = [&](JsonValue value) noexcept -> Result<void> {
        sidebar.Clear();
        if (format.Value() < SidebarLayoutJsonFormat || !value.IsValid()) {
            return Result<void>::Success();
        }

        if (!value.IsArray()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        for (usize i = 0; i < value.Size(); ++i) {
            const auto entry = value.At(i);
            const auto tab = entry.Find("tab");
            const auto side = entry.Find("side");
            const auto order = entry.Find("order").TryGetUInt64();
            const auto place = entry.Find("index").TryGetUInt64();
            const auto ratio = entry.Find("fraction");
            const auto pinned = entry.Find("pinned");
            if (!tab.IsString() || !side.IsString() || !order || !place || !ratio.IsNumber() ||
                !pinned.IsBool() || order.Value() > MaxHiddenPosition ||
                place.Value() > MaxHiddenPosition) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            const bool left = side.GetString() == SidebarLeftName;
            const auto fraction = TryParseFloat(ratio.RawNumber());
            if ((!left && side.GetString() != SidebarRightName) || !fraction ||
                !(fraction.Value() > 0 && fraction.Value() < 1)) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            SavedSidebarTab saved{.id = tab.GetString(),
                                  .side = left ? DockSidebarSide::Left : DockSidebarSide::Right,
                                  .order = static_cast<uint32>(order.Value()),
                                  .place = static_cast<usize>(place.Value()),
                                  .fraction = fraction.Value(),
                                  .pinned = pinned.GetBool()};
            if (saved.pinned) {
                bool& taken = pinnedSides[SidebarIndex(saved.side)];
                if (taken) {
                    return Result<void>::Failure(ErrorCode::CorruptData);
                }

                taken = true;
            }

            if (auto added = sidebar.TryPushBack(saved); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };
    const auto readClosed = [&](JsonValue value) noexcept -> Result<void> {
        closed.Clear();
        if (format.Value() < DockLayoutJsonFormat || !value.IsValid()) {
            return Result<void>::Success();
        }

        if (!value.IsArray()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        for (usize i = 0; i < value.Size(); ++i) {
            const auto entry = value.At(i);
            const auto tab = entry.Find("tab");
            const auto place = entry.Find("index").TryGetUInt64();
            if (!tab.IsString() || !place || place.Value() > MaxHiddenPosition) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (auto added = closed.TryPushBack(
                    {.id = tab.GetString(), .place = static_cast<usize>(place.Value())});
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };
    auto readNode = [&](auto&& self, JsonValue value, uint32 depth) noexcept -> Result<SlotHandle> {
        const auto type = value.Find("type");
        if (depth > MaxDockTreeDepth || !type.IsString()) {
            return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
        }

        const auto kind = type.GetString();
        if (kind == "stack") {
            const auto tabs = value.Find("tabs");
            const auto active = value.Find("activeTab");
            if (auto read = readSidebar(value.Find("sidebar")); !read) {
                return Result<SlotHandle>::Failure(read.Error());
            }

            if (auto read = readClosed(value.Find("closed")); !read) {
                return Result<SlotHandle>::Failure(read.Error());
            }

            // 탭을 모두 접었거나 닫은 묶음은 tabs가 비고 activeTab이 null이다.
            const bool hidden =
                tabs.IsArray() && !tabs.Size() && (!sidebar.IsEmpty() || !closed.IsEmpty());
            if (!tabs.IsArray() || (hidden ? !active.IsNull() : !active.IsString()) ||
                (!hidden && !tabs.Size())) {
                return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
            }

            ids.Clear();
            usize selected = MaxSize;
            for (usize i = 0; i < tabs.Size(); ++i) {
                const auto id = tabs.At(i);
                if (!id.IsString()) {
                    return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
                }

                auto added = ids.TryPushBack(id.GetString());
                if (!added) {
                    return Result<SlotHandle>::Failure(added.Error());
                }

                if (id.GetString() == active.GetString()) {
                    selected = i;
                }
            }

            if (selected == MaxSize && !hidden) {
                return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
            }

            // 선택 키다: 없으면 보이고, 있으면 bool이어야 한다. 숨길 수 없는 묶음(탭 둘 이상)의
            // 참은 RebuildChildren이 끈다(33.20절).
            const auto hide = value.Find("hideTabWell");
            if (hide.IsValid() && !hide.IsBool()) {
                return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
            }

            auto stack = RestoreStack(state, ids.View(), selected, sidebar.View(), closed.View());
            if (stack && !stack.Value().IsNull() && hide.IsValid() && hide.GetBool()) {
                state.nodes[stack.Value()].hideTabWell = true;
            }

            return stack;
        }

        const auto ratio = value.Find("fraction");
        if ((kind != "horizontal" && kind != "vertical") || !ratio.IsNumber()) {
            return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
        }

        const auto fraction = TryParseFloat(ratio.RawNumber());
        if (!fraction || !(fraction.Value() > 0 && fraction.Value() < 1)) {
            return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
        }

        auto first = self(self, value.Find("first"), depth + 1);
        if (!first) {
            return first;
        }

        auto second = self(self, value.Find("second"), depth + 1);
        if (!second) {
            return second;
        }

        return RestoreSplit(state, kind == "horizontal" ? Kind::Horizontal : Kind::Vertical,
                            fraction.Value(), first.Value(), second.Value());
    };

    SlotHandle root;
    if (!rootValue.IsNull()) {
        auto loaded = readNode(readNode, rootValue, 1);
        if (!loaded) {
            return Result<void>::Failure(loaded.Error());
        }

        root = loaded.Value();
    }

    // 보이던 탭이 하나도 남지 않으면 빈 창으로 굳히지 않고 기존 배치를 둔다(6.2절 — UE도 주 영역을
    // 비우지 않는다). 닫힌 탭의 자리만 남아도 같다. 호출자는 저장 배치를 거부한 것처럼 다룬다.
    // 떠 있는 창은 부른 탭을 바로 이어서 열므로 닫힌 자리만 남아도 된다(33.25절 2).
    if (!IsFloatingWindow() && WouldBeEmpty(state, root)) {
        ReportUnknownTabs(allocator_, state.unknown.View(), false);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto applied = ApplyLayout(Move(state), root);
    restored = applied.IsOk();
    return applied;
}

Result<void> DockManager::RestoreLegacyLayout(uint32 version, Span<const uint8> bytes) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ByteReader reader(bytes);
    const uint32 magic = reader.ReadU32LE();
    const uint32 format = reader.ReadU32LE();
    const uint32 stored = reader.ReadU32LE();
    if (reader.Failed() || magic != DockLayoutMagic) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (format != DockLayoutFormat || stored != version) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const uint8 hasRoot = reader.ReadU8();
    if (reader.Failed() || hasRoot > 1) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    RestoreState state(allocator_);
    auto sized = state.locations.TryResize(tabs_.Size());
    if (!sized) {
        return sized;
    }

    // 묶음 하나의 탭 ID다. 묶음은 잎이라 재귀 사이에 다시 쓴다.
    Array<StringView> ids(allocator_);
    auto read = [&](auto&& self, uint32 depth) noexcept -> Result<SlotHandle> {
        if (depth > MaxDockTreeDepth || reader.AtEnd()) {
            return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
        }

        const uint8 tag = reader.ReadU8();
        if (tag > static_cast<uint8>(Kind::Vertical) || reader.Failed()) {
            return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
        }

        if (tag != static_cast<uint8>(Kind::Stack)) {
            const float fraction = reader.ReadF32LE();
            if (reader.Failed() || !math::IsFinite(fraction) || fraction <= 0 || fraction >= 1) {
                return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
            }

            auto first = self(self, depth + 1);
            if (!first) {
                return first;
            }

            auto second = self(self, depth + 1);
            if (!second) {
                return second;
            }

            return RestoreSplit(state, static_cast<Kind>(tag), fraction, first.Value(),
                                second.Value());
        }

        const uint32 count = reader.ReadU32LE();
        const uint32 selected = reader.ReadU32LE();
        // 모르는 탭이 섞일 수 있어 등록 탭 수가 아니라 남은 byte로 상한을 둔다.
        if (reader.Failed() || count == 0 || selected >= count ||
            count > reader.Remaining() / MinTabRecordBytes) {
            return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
        }

        ids.Clear();
        auto reserve = ids.TryReserve(count);
        if (!reserve) {
            return Result<SlotHandle>::Failure(reserve.Error());
        }

        for (uint32 i = 0; i < count; ++i) {
            const uint32 length = reader.ReadU32LE();
            const auto raw = reader.Take(length);
            if (reader.Failed() || length == 0) {
                return Result<SlotHandle>::Failure(ErrorCode::CorruptData);
            }

            // 위에서 count만큼 확보했으므로 실패하지 않는다.
            (void)ids.TryPushBack(
                StringView{reinterpret_cast<const char*>(raw.Data()), raw.Size()});
        }

        return RestoreStack(state, ids.View(), selected, {}, {});
    };

    SlotHandle root;
    if (hasRoot) {
        auto loaded = read(read, 1);
        if (!loaded) {
            return Result<void>::Failure(loaded.Error());
        }

        root = loaded.Value();
    }

    if (!reader.AtEnd()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // 보이던 탭이 하나도 남지 않으면 빈 창으로 굳히지 않고 기존 배치를 둔다(6.2절 — UE도 주 영역을
    // 비우지 않는다). 닫힌 탭의 자리만 남아도 같다. 호출자는 저장 배치를 거부한 것처럼 다룬다.
    if (WouldBeEmpty(state, root)) {
        ReportUnknownTabs(allocator_, state.unknown.View(), false);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ApplyLayout(Move(state), root);
}

bool DockManager::WouldBeEmpty(const RestoreState& state, SlotHandle root) noexcept {
    return (root.IsNull() && !state.unknown.IsEmpty()) || (state.lostShown && !state.hasShown);
}

Result<void> DockManager::ApplyLayout(RestoreState&& state, SlotHandle root) noexcept {
    Array<SlotHandle>& locations = state.locations;
    // 여기부터 locations는 열린 탭(접은 탭 포함)의 묶음이다.
    for (const RestoredClosedTab& closed : state.closed) {
        locations[closed.tab] = {};
    }

    // 파싱이 모두 끝난 뒤 실제로 열릴 탭만 생성한다. 생성 실패 시 새 뷰만 해제한다.
    Array<usize> created(allocator_);
    for (usize i = 0; i < tabs_.Size(); ++i) {
        if (!locations[i].IsNull() && !tabs_[i].header) {
            auto tracked = created.TryPushBack(i);
            if (!tracked) {
                for (usize j : created) {
                    DropViews(j);
                }

                return tracked;
            }

            auto opened = EnsureViews(i);
            if (!opened) {
                for (usize j : created) {
                    DropViews(j);
                }

                return opened;
            }
        }
    }

    EndDrag();
    for (usize i = 0; i < tabs_.Size(); ++i) {
        LeaveSidebar(i);
    }

    nodes_ = Move(state.nodes);
    root_ = root;
    for (usize i = 0; i < tabs_.Size(); ++i) {
        tabs_[i].stack = locations[i];
        tabs_[i].closedStack = {};
        tabs_[i].hiddenPlace = 0;
    }

    for (const RestoredClosedTab& closed : state.closed) {
        tabs_[closed.tab].closedStack = closed.stack;
        tabs_[closed.tab].hiddenPlace = closed.place;
    }

    RestoreSidebar(state.sidebar.View());
    summonInstantly_ = true;
    RebuildChildren();
    summonInstantly_ = false;
    for (usize i = 0; i < tabs_.Size(); ++i) {
        if (locations[i].IsNull()) {
            DropViews(i);
        }
    }

    if (!state.unknown.IsEmpty()) {
        ReportUnknownTabs(allocator_, state.unknown.View(), true);
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
