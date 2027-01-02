#include "AgentViewQueue.h"

#include "AgentPicture.h"
#include "EditorAgentLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/WorldEditing/LevelSelectionFocusBox.h>
#include <RasterCodec/RasterDecode.h>
#include <World/World.h>

namespace rocks::editor {

bool AgentViewQueue::Add(const Ask& ask) noexcept {
    return static_cast<bool>(asks_.TryPushBack(Entry{.ask = ask}));
}

void AgentViewQueue::Cancel(uint64 ticket, AgentViewPainter* painter) noexcept {
    for (usize index = 0; index < asks_.Size(); ++index) {
        if (asks_[index].ask.ticket == ticket) {
            if (asks_[index].stage == Stage::Drawing && painter != nullptr) {
                painter->Stop();
            }

            static_cast<void>(asks_.TryRemoveAt(index));
            return;
        }
    }
}

void AgentViewQueue::CloseLevel(AgentViewPainter* painter) noexcept {
    for (Entry& entry : asks_) {
        if (entry.stage == Stage::Drawing && painter != nullptr) {
            painter->Stop();
        }

        entry.stage = Stage::Closed;
    }
}

bool AgentViewQueue::Step(uint64 now, World* world, AgentViewPainter* painter,
                          Answer& answer) noexcept {
    if (asks_.IsEmpty()) {
        return false;
    }

    answer.connection = asks_[0].ask.connection;
    answer.ticket = asks_[0].ask.ticket;
    answer.failed = false;
    answer.text.Clear();
    answer.png.Clear();
    if (!Advance(asks_[0], now, world, painter, answer)) {
        return false;
    }

    static_cast<void>(asks_.TryRemoveAt(0));
    return true;
}

bool AgentViewQueue::Advance(Entry& entry, uint64 now, World* world, AgentViewPainter* painter,
                             Answer& answer) noexcept {
    if (entry.stage == Stage::Closed || world == nullptr) {
        if (entry.stage == Stage::Drawing && painter != nullptr) {
            painter->Stop();
        }

        return Fail(answer, "The level was closed before the picture was taken.");
    }

    if (painter == nullptr) {
        return Fail(answer, "The editor cannot draw pictures now.");
    }

    if (entry.ask.isGame) {
        return ReadGame(entry, *painter, answer);
    }

    if (entry.stage == Stage::Waiting) {
        return Begin(entry, now, *world, *painter, answer);
    }

    const AgentViewProgress progress = painter->Progress();
    if (progress == AgentViewProgress::Ready) {
        return Finish(entry, true, *painter, answer);
    }

    if (now - entry.started < MaxWaitMilliseconds) {
        return false;
    }

    if (progress == AgentViewProgress::Partial) {
        return Finish(entry, false, *painter, answer);
    }

    painter->Stop();
    return Fail(answer, "The editor did not draw the level in time. Its window may be minimized.");
}

bool AgentViewQueue::Begin(Entry& entry, uint64 now, World& world, AgentViewPainter& painter,
                           Answer& answer) noexcept {
    AgentViewWish wish = entry.ask.wish;
    wish.side = static_cast<int32>(entry.ask.side);
    if (!entry.ask.focus.IsNull()) {
        const ObjectHandle focus[] = {entry.ask.focus};
        const auto box = LevelSelectionFocusBox(world, focus, allocator_);
        if (!box || !box.Value().HasValue()) {
            return Fail(answer, "That object has no place in the level.");
        }

        wish.focus = box.Value();
    }

    const auto shot = MakeAgentViewShot(wish, painter.UserCamera());
    if (!shot) {
        return Fail(answer, "The view is out of range.");
    }

    entry.shot = shot.Value();
    if (auto started = painter.Start(world, entry.shot.camera, entry.shot.size); !started) {
        Log::Warning(LogEditorAgent, "The level could not be drawn for an agent ({Error})",
                     ErrorCodeName(started.Error()));
        return Fail(answer, "The editor cannot draw pictures now.");
    }

    entry.started = now;
    entry.stage = Stage::Drawing;
    return false;
}

bool AgentViewQueue::ReadGame(const Entry& entry, AgentViewPainter& painter,
                              Answer& answer) noexcept {
    raster::RasterImage image(allocator_);
    const auto camera = painter.ReadShown(image);
    if (!camera) {
        return Fail(answer, "The game shows nothing yet.");
    }

    raster::RasterImage small(allocator_);
    if (!ShrinkAgentPicture(allocator_, image, entry.ask.side, small) ||
        !WriteAgentPicture(allocator_, small, entry.ask.side, answer.png)) {
        return Fail(answer, "The picture could not be made.");
    }

    answer.text.Append("the running game, ");
    WriteAgentView(camera.Value(),
                   IntVec2(static_cast<int32>(small.width), static_cast<int32>(small.height)),
                   answer.text);
    answer.text.Append("\n");
    return true;
}

bool AgentViewQueue::Finish(const Entry& entry, bool isComplete, AgentViewPainter& painter,
                            Answer& answer) noexcept {
    raster::RasterImage image(allocator_);
    Result<void> made = painter.Read(image);
    painter.Stop();
    if (made) {
        made = WriteAgentPicture(allocator_, image, entry.ask.side, answer.png);
    }

    if (!made) {
        Log::Warning(LogEditorAgent, "The picture for an agent could not be made ({Error})",
                     ErrorCodeName(made.Error()));
        return Fail(answer, "The picture could not be made.");
    }

    WriteAgentView(entry.shot, answer.text);
    if (isComplete && IsBlackAgentPicture(image)) {
        // 까만 그림만 받으면 고장인지 어두운 것인지 알 수 없다. 덜 읽었으면 아직 모른다.
        answer.text.Append("\nThe picture is black: nothing lit is in view.");
    }

    answer.text.Append(isComplete ? "\n" : "\nSome content is still loading and may be missing.\n");
    return true;
}

bool AgentViewQueue::Fail(Answer& answer, StringView why) noexcept {
    answer.failed = true;
    answer.png.Clear();
    answer.text.Clear();
    answer.text.Append(why);
    return true;
}

} // namespace rocks::editor
