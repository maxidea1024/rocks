#include "ScreenCanvasFonts.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/PrebakedFontReading.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

constexpr LogCategory LogScreenCanvasFonts{"ScreenCanvas"};

} // namespace

ScreenCanvasFonts::ScreenCanvasFonts(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

ScreenCanvasFonts::~ScreenCanvasFonts() noexcept = default;

void ScreenCanvasFonts::Begin(AssetManager* manager) noexcept {
    if (manager != manager_) {
        Clear();
        manager_ = manager;
    }

    for (usize index = entries_.Size(); index > 0; --index) {
        Entry& entry = *entries_[index - 1];
        if (++entry.idle > IdleFrames) {
            (void)entries_.TryRemoveAt(index - 1);
        } else {
            Update(entry);
        }
    }
}

Result<ScreenCanvasFont*> ScreenCanvasFonts::Use(AssetId font) noexcept {
    using Used = Result<ScreenCanvasFont*>;
    if (manager_ == nullptr) {
        return Used::Success(nullptr);
    }

    for (const auto& entry : entries_) {
        if (entry->key == font) {
            entry->idle = 0;
            return Used::Success(&entry->font);
        }
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Used::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    entry.key = font;
    // 메모리에 있는 글꼴은 첫 프레임부터 보인다.
    Result<void> started = Result<void>::Success();
    if (auto resident = manager_->AcquireResidentLease(font)) {
        entry.asset = resident.Value().Asset();
        entry.watch.Note(*manager_, entry.asset);
        started = Adopt(entry, resident.Value());
    } else {
        started = StartLoad(entry);
    }

    if (!started) {
        if (started.Error() == ErrorCode::OutOfMemory) {
            return Used::Failure(started.Error());
        }

        Fail(entry, started.Error());
    }

    if (auto added = entries_.TryPushBack(Move(made.Value())); !added) {
        return Used::Failure(added.Error());
    }

    return Used::Success(&entry.font);
}

void ScreenCanvasFonts::Clear() noexcept {
    entries_.Clear();
}

bool ScreenCanvasFonts::NeedsLoad(const Entry& entry) const noexcept {
    const auto asset = manager_->ResolveLocalizedAsset(entry.key);
    return (asset && !(asset.Value() == entry.asset)) ||
           entry.watch.NeedsRequest(*manager_, entry.asset, entry.failed && !entry.load);
}

Result<void> ScreenCanvasFonts::StartLoad(Entry& entry) noexcept {
    // 버린 읽기의 통지는 그 읽기의 Load에만 닿는다.
    entry.ticket = LoadTicket();
    entry.load.Reset();
    // 도중에 실패하면 비어 있는 채로 남는다.
    entry.asset = AssetId{};
    entry.failed = false;
    const auto asset = manager_->ResolveLocalizedAsset(entry.key);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto load = SharedPtr<Load>::TryMake(allocator_);
    if (!load) {
        return Result<void>::Failure(load.Error());
    }

    auto callback = AssetReadyCallback::TryCreate(
        allocator_,
        [load = load.Value()](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            load->done = true;
            if (lease) {
                load->lease = Move(lease.Value());
            } else {
                load->error = lease.Error();
            }
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    entry.watch.Note(*manager_, asset.Value());
    AssetRequest request;
    request.id = entry.key;
    request.expectedType = GeneratedType<Font>::Id();
    auto ticket = manager_->RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    if (auto listening = manager_->OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
        !listening) {
        return listening;
    }

    entry.asset = asset.Value();
    entry.ticket = Move(ticket.Value());
    entry.load = Move(load.Value());
    return Result<void>::Success();
}

Result<void> ScreenCanvasFonts::Adopt(Entry& entry, AssetLease& lease) noexcept {
    ScreenCanvasFont next(allocator_);
    const char* problem = nullptr;
    Result<void> read = Result<void>::Success();
    auto opened = manager_->With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager_->Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        const auto cacheType = ReadFontCacheType(registry, access, object);
        if (!cacheType) {
            read = Result<void>::Failure(cacheType.Error());
            return;
        }

        if (cacheType.Value() == FontCacheType::OnDemand) {
            next.state = ScreenCanvasFontState::OnDemand;
            return;
        }

        auto metrics = ReadPrebakedFontMetrics(registry, access, object, allocator_, next.metrics);
        if (!metrics) {
            read = Result<void>::Failure(metrics.Error());
            return;
        }

        problem = metrics.Value();
        next.state =
            problem == nullptr ? ScreenCanvasFontState::Prebaked : ScreenCanvasFontState::Failed;
        if (problem == nullptr) {
            read = ReadPrebakedFontPages(registry, access, object, next.pages);
        }
    });
    if (!opened || !read) {
        return Result<void>::Failure(opened ? read.Error() : opened.Error());
    }

    if (problem != nullptr) {
        Log::Warning(LogScreenCanvasFonts,
                     "Font {Asset} is not drawn on the screen canvas: {Reason}", entry.key,
                     problem);
    }

    entry.font = Move(next);
    entry.lease = Move(lease);
    entry.failed = false;
    return Result<void>::Success();
}

void ScreenCanvasFonts::Fail(Entry& entry, ErrorCode error) noexcept {
    entry.ticket = LoadTicket();
    entry.load.Reset();
    entry.failed = true;
    // 요청하지 못한 것도 에셋이 바뀔 때만 다시 한다.
    if (entry.asset.IsNull()) {
        if (const auto asset = manager_->ResolveLocalizedAsset(entry.key)) {
            entry.asset = asset.Value();
        }
    }

    Log::Warning(LogScreenCanvasFonts,
                 "Font {Asset} could not be loaded for the screen canvas: {Error}", entry.key,
                 ErrorCodeName(error));
    // 새 판을 읽지 못했으면 지금 판을 그대로 쓴다.
    if (entry.font.state == ScreenCanvasFontState::Loading) {
        entry.font.state = ScreenCanvasFontState::Failed;
    }
}

void ScreenCanvasFonts::Update(Entry& entry) noexcept {
    // 이미 지난 읽기는 끝났어도 쓰지 않는다.
    if (NeedsLoad(entry)) {
        if (auto started = StartLoad(entry); !started) {
            // 메모리가 모자랐으면 asset이 비어 있어 다음 Begin이 다시 요청한다.
            if (started.Error() != ErrorCode::OutOfMemory) {
                Fail(entry, started.Error());
            }

            return;
        }
    }

    if (!entry.load || !entry.load->done) {
        return;
    }

    if (entry.load->error != ErrorCode::None) {
        Fail(entry, entry.load->error);
        return;
    }

    if (auto adopted = Adopt(entry, entry.load->lease); !adopted) {
        // 메모리가 모자랐으면 읽은 것을 두고 다음 Begin이 다시 푼다.
        if (adopted.Error() != ErrorCode::OutOfMemory) {
            Fail(entry, adopted.Error());
        }

        return;
    }

    entry.ticket = LoadTicket();
    entry.load.Reset();
}

} // namespace rocks
